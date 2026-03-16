#include "plugin.h"

#include "plugin_config.h"
#include "plugin_helpers.h"

#include "Chimera_classes.hpp"
#include "Chimera_structs.hpp"
#include "Engine_classes.hpp"

#include <cstdint>
#include <cstring>
#include <cwchar>
#include <sstream>
#include <string>

static IPluginLogger* g_logger = nullptr;
static IPluginConfig* g_config = nullptr;
static IPluginScanner* g_scanner = nullptr;
static IPluginHooks* g_hooks = nullptr;

IPluginLogger* GetLogger() { return g_logger; }
IPluginConfig* GetConfig() { return g_config; }
IPluginScanner* GetScanner() { return g_scanner; }
IPluginHooks* GetHooks() { return g_hooks; }

#ifndef MODLOADER_BUILD_TAG
#define MODLOADER_BUILD_TAG "dev"
#endif

static PluginInfo s_pluginInfo = {
	"RuptureCycleToChat_Plugin",
	MODLOADER_BUILD_TAG,
	"OpenAI",
	"Dedicated-server plugin that broadcasts structured rupture cycle state through in-game chat",
	PLUGIN_INTERFACE_VERSION
};

namespace
{
	struct RuptureCycleState final
	{
		SDK::EEnviroWave Type = SDK::EEnviroWave::None;
		SDK::EEnviroWaveStage Stage = SDK::EEnviroWaveStage::None;
		SDK::EEnviroWavePreWaveSubstage PreWaveSubstage = SDK::EEnviroWavePreWaveSubstage::None;
		SDK::EEnviroWaveFadeoutSubstage FadeoutSubstage = SDK::EEnviroWaveFadeoutSubstage::None;
		SDK::EEnviroWaveGrowbackSubstage GrowbackSubstage = SDK::EEnviroWaveGrowbackSubstage::None;
		double TimeSinceLastWaveStarted = 0.0;
	};

	bool CaptureRuptureCycleState(SDK::UWorld* world, RuptureCycleState& outState);

	SDK::UWorld* g_chimeraWorld = nullptr;
	bool g_worldReady = false;
	bool g_forceBroadcast = false;
	bool g_waitingForSenderLogged = false;
	float g_tickAccumulatorSeconds = 0.0f;
	bool g_joinReannounceActive = false;
	bool g_joinReannounceFirstBroadcastPending = false;
	float g_joinReannounceDelayRemainingSeconds = 0.0f;
	float g_joinReannounceWindowRemainingSeconds = 0.0f;
	float g_joinReannounceRepeatAccumulatorSeconds = 0.0f;
	uint64_t g_messageSequence = 0;
	std::string g_lastBroadcastSignature;

	bool ShouldLogVerbose()
	{
		return RuptureCycleToChatConfig::Config::VerboseLogs();
	}

	bool IsServerBinary()
	{
		wchar_t path[MAX_PATH] = {};
		if (GetModuleFileNameW(nullptr, path, MAX_PATH) == 0)
		{
			return false;
		}

		wchar_t* filename = wcsrchr(path, L'\\');
		if (!filename)
		{
			filename = wcsrchr(path, L'/');
		}

		const wchar_t* exeName = filename ? (filename + 1) : path;
		return _wcsicmp(exeName, L"StarRuptureServerEOS-Win64-Shipping.exe") == 0;
	}

	float GetPollIntervalSeconds()
	{
		return static_cast<float>(RuptureCycleToChatConfig::Config::PollIntervalMs()) / 1000.0f;
	}

	float GetJoinInitialDelaySeconds()
	{
		return static_cast<float>(RuptureCycleToChatConfig::Config::JoinInitialDelayMs()) / 1000.0f;
	}

	float GetJoinRepeatIntervalSeconds()
	{
		return static_cast<float>(RuptureCycleToChatConfig::Config::JoinRepeatIntervalMs()) / 1000.0f;
	}

	float GetJoinRepeatDurationSeconds()
	{
		return static_cast<float>(RuptureCycleToChatConfig::Config::JoinRepeatDurationMs()) / 1000.0f;
	}

	bool IsChimeraWorldName(const char* worldName)
	{
		return worldName != nullptr && std::strstr(worldName, "ChimeraMain") != nullptr;
	}

	bool IsMenuWorldName(const char* worldName)
	{
		return worldName != nullptr && std::strstr(worldName, "MainMenu") != nullptr;
	}

	bool TryBootstrapCurrentWorld(const char* reason)
	{
		SDK::UWorld* world = SDK::UWorld::GetWorld();
		if (!world)
		{
			return false;
		}

		const std::string worldName = world->GetName();
		if (!IsChimeraWorldName(worldName.c_str()))
		{
			return false;
		}

		if (g_chimeraWorld != world)
		{
			g_chimeraWorld = world;
			g_forceBroadcast = true;
			g_tickAccumulatorSeconds = 0.0f;
			g_lastBroadcastSignature.clear();
			if (ShouldLogVerbose())
			{
				LOG_INFO(
					"Bootstrapped ChimeraMain world=%p via %s",
					static_cast<void*>(world),
					reason ? reason : "unknown");
			}
		}

		RuptureCycleState probeState{};
		if (!g_worldReady && CaptureRuptureCycleState(world, probeState))
		{
			g_worldReady = true;
			g_forceBroadcast = true;
			if (ShouldLogVerbose())
			{
				LOG_INFO(
					"Bootstrapped ChimeraMain readiness via %s",
					reason ? reason : "unknown");
			}
		}

		return g_chimeraWorld != nullptr;
	}

	void ResetRuntimeState()
	{
		g_chimeraWorld = nullptr;
		g_worldReady = false;
		g_forceBroadcast = false;
		g_waitingForSenderLogged = false;
		g_tickAccumulatorSeconds = 0.0f;
		g_joinReannounceActive = false;
		g_joinReannounceFirstBroadcastPending = false;
		g_joinReannounceDelayRemainingSeconds = 0.0f;
		g_joinReannounceWindowRemainingSeconds = 0.0f;
		g_joinReannounceRepeatAccumulatorSeconds = 0.0f;
		g_messageSequence = 0;
		g_lastBroadcastSignature.clear();
	}

	void StartJoinReannounceWindow(const char* reason)
	{
		if (!RuptureCycleToChatConfig::Config::ReannounceOnPlayerJoin())
		{
			return;
		}

		g_joinReannounceActive = true;
		g_joinReannounceFirstBroadcastPending = true;
		g_joinReannounceDelayRemainingSeconds = GetJoinInitialDelaySeconds();
		g_joinReannounceWindowRemainingSeconds = GetJoinRepeatDurationSeconds();
		g_joinReannounceRepeatAccumulatorSeconds = 0.0f;

		if (ShouldLogVerbose())
		{
			LOG_INFO(
				"Scheduled join reannounce window via %s (delay=%.3fs interval=%.3fs duration=%.3fs)",
				reason ? reason : "unknown",
				g_joinReannounceDelayRemainingSeconds,
				GetJoinRepeatIntervalSeconds(),
				g_joinReannounceWindowRemainingSeconds);
		}
	}

	void UpdateJoinReannounceState(float deltaSeconds)
	{
		if (!g_joinReannounceActive)
		{
			return;
		}

		float safeDeltaSeconds = deltaSeconds;
		if (safeDeltaSeconds <= 0.0f || safeDeltaSeconds > 5.0f)
		{
			safeDeltaSeconds = GetPollIntervalSeconds();
		}

		if (g_joinReannounceWindowRemainingSeconds > 0.0f)
		{
			g_joinReannounceWindowRemainingSeconds -= safeDeltaSeconds;
		}

		if (g_joinReannounceDelayRemainingSeconds > 0.0f)
		{
			g_joinReannounceDelayRemainingSeconds -= safeDeltaSeconds;
			if (g_joinReannounceDelayRemainingSeconds > 0.0f)
			{
				return;
			}

			g_forceBroadcast = true;
			g_joinReannounceFirstBroadcastPending = false;
			g_joinReannounceRepeatAccumulatorSeconds = 0.0f;
			return;
		}

		if (g_joinReannounceFirstBroadcastPending)
		{
			g_forceBroadcast = true;
			g_joinReannounceFirstBroadcastPending = false;
			g_joinReannounceRepeatAccumulatorSeconds = 0.0f;
			return;
		}

		if (g_joinReannounceWindowRemainingSeconds <= 0.0f)
		{
			g_joinReannounceActive = false;
			return;
		}

		g_joinReannounceRepeatAccumulatorSeconds += safeDeltaSeconds;
		if (g_joinReannounceRepeatAccumulatorSeconds >= GetJoinRepeatIntervalSeconds())
		{
			g_forceBroadcast = true;
			g_joinReannounceRepeatAccumulatorSeconds = 0.0f;
		}
	}


	const char* EnviroWaveToString(SDK::EEnviroWave wave)
	{
		switch (wave)
		{
		case SDK::EEnviroWave::None:
			return "None";
		case SDK::EEnviroWave::Heat:
			return "Heat";
		case SDK::EEnviroWave::Cold:
			return "Cold";
		default:
			return "Unknown";
		}
	}

	const char* EnviroWaveStageToString(SDK::EEnviroWaveStage stage)
	{
		switch (stage)
		{
		case SDK::EEnviroWaveStage::None:
			return "None";
		case SDK::EEnviroWaveStage::PreWave:
			return "PreWave";
		case SDK::EEnviroWaveStage::Moving:
			return "Moving";
		case SDK::EEnviroWaveStage::Fadeout:
			return "Fadeout";
		case SDK::EEnviroWaveStage::Growback:
			return "Growback";
		default:
			return "Unknown";
		}
	}

	const char* PreWaveSubstageToString(SDK::EEnviroWavePreWaveSubstage substage)
	{
		switch (substage)
		{
		case SDK::EEnviroWavePreWaveSubstage::None:
			return "None";
		case SDK::EEnviroWavePreWaveSubstage::BeforeExplosion:
			return "BeforeExplosion";
		case SDK::EEnviroWavePreWaveSubstage::AfterExplosion:
			return "AfterExplosion";
		default:
			return "Unknown";
		}
	}

	const char* FadeoutSubstageToString(SDK::EEnviroWaveFadeoutSubstage substage)
	{
		switch (substage)
		{
		case SDK::EEnviroWaveFadeoutSubstage::None:
			return "None";
		case SDK::EEnviroWaveFadeoutSubstage::FireWave:
			return "FireWave";
		case SDK::EEnviroWaveFadeoutSubstage::Burning:
			return "Burning";
		case SDK::EEnviroWaveFadeoutSubstage::Fading:
			return "Fading";
		default:
			return "Unknown";
		}
	}

	const char* GrowbackSubstageToString(SDK::EEnviroWaveGrowbackSubstage substage)
	{
		switch (substage)
		{
		case SDK::EEnviroWaveGrowbackSubstage::None:
			return "None";
		case SDK::EEnviroWaveGrowbackSubstage::MoonPhase:
			return "MoonPhase";
		case SDK::EEnviroWaveGrowbackSubstage::RegrowthStart:
			return "RegrowthStart";
		case SDK::EEnviroWaveGrowbackSubstage::Regrowth:
			return "Regrowth";
		default:
			return "Unknown";
		}
	}

	const char* EnviroWaveStepToString(const RuptureCycleState& state)
	{
		if (state.PreWaveSubstage != SDK::EEnviroWavePreWaveSubstage::None)
		{
			return PreWaveSubstageToString(state.PreWaveSubstage);
		}
		if (state.FadeoutSubstage != SDK::EEnviroWaveFadeoutSubstage::None)
		{
			return FadeoutSubstageToString(state.FadeoutSubstage);
		}
		if (state.GrowbackSubstage != SDK::EEnviroWaveGrowbackSubstage::None)
		{
			return GrowbackSubstageToString(state.GrowbackSubstage);
		}
		return "None";
	}

	template <typename TSubsystem>
	TSubsystem* TryGetWorldSubsystem(SDK::UWorld* world, SDK::UClass* subsystemClass)
	{
		if (!world || !subsystemClass)
		{
			return nullptr;
		}

		return static_cast<TSubsystem*>(
			SDK::USubsystemBlueprintLibrary::GetWorldSubsystem(world, subsystemClass));
	}

	SDK::ACrGameStateBase* TryGetGameState(SDK::UWorld* world)
	{
		if (!world)
		{
			return nullptr;
		}

		SDK::AGameStateBase* gameStateBase = SDK::UGameplayStatics::GetGameState(world);
		return static_cast<SDK::ACrGameStateBase*>(gameStateBase);
	}

	SDK::ACrPlayerStateBase* FindChatSender(SDK::ACrGameStateBase* gameState)
	{
		if (!gameState)
		{
			return nullptr;
		}

		for (int index = 0; index < gameState->PlayerArray.Num(); ++index)
		{
			SDK::APlayerState* playerState = gameState->PlayerArray[index];
			if (playerState)
			{
				return static_cast<SDK::ACrPlayerStateBase*>(playerState);
			}
		}

		return nullptr;
	}


	bool CaptureRuptureCycleState(SDK::UWorld* world, RuptureCycleState& outState)
	{
		SDK::ACrGameStateBase* gameState = TryGetGameState(world);
		if (!gameState || !gameState->bIsDedicatedServer)
		{
			return false;
		}

		SDK::UCrEnviroWaveSubsystem* waveSubsystem =
			TryGetWorldSubsystem<SDK::UCrEnviroWaveSubsystem>(
				world,
				SDK::UCrEnviroWaveSubsystem::StaticClass());
		if (!waveSubsystem)
		{
			return false;
		}

		outState.Type = waveSubsystem->GetCurrentType();
		outState.Stage = waveSubsystem->GetCurrentStage();
		outState.PreWaveSubstage = waveSubsystem->CurrentPreWaveSubstage;
		outState.FadeoutSubstage = waveSubsystem->CurrentFadeoutSubstage;
		outState.GrowbackSubstage = waveSubsystem->CurrentGrowbackSubstage;
		outState.TimeSinceLastWaveStarted = waveSubsystem->GetTimeSinceLastWaveStarted();

		return true;
	}

	std::string BuildBroadcastSignature(const RuptureCycleState& state)
	{
		std::ostringstream oss;
		oss
			<< static_cast<int>(state.Type) << '|'
			<< static_cast<int>(state.Stage) << '|'
			<< static_cast<int>(state.PreWaveSubstage) << '|'
			<< static_cast<int>(state.FadeoutSubstage) << '|'
			<< static_cast<int>(state.GrowbackSubstage);
		return oss.str();
	}

	std::wstring AsciiToWide(const std::string& input)
	{
		return std::wstring(input.begin(), input.end());
	}

	std::string BuildChatPayload(const RuptureCycleState& state)
	{
		std::ostringstream oss;
		oss.setf(std::ios::fixed);
		oss.precision(3);
		oss
			<< "<Default>"
			<< RuptureCycleToChatConfig::Config::MessagePrefix()
			<< " seq=" << (g_messageSequence + 1)
			<< " wave=" << EnviroWaveToString(state.Type)
			<< " stage=" << EnviroWaveStageToString(state.Stage)
			<< " step=" << EnviroWaveStepToString(state)
			<< " elapsed=" << state.TimeSinceLastWaveStarted;
		return oss.str();
	}

	bool BroadcastCycleStateToChat(
		SDK::UWorld* world,
		const RuptureCycleState& state,
		SDK::ACrPlayerStateBase* senderOverride = nullptr)
	{
		SDK::ACrGameStateBase* gameState = TryGetGameState(world);
		if (!gameState)
		{
			return false;
		}

		SDK::ACrPlayerStateBase* sender = senderOverride ? senderOverride : FindChatSender(gameState);
		if (!sender)
		{
			if (ShouldLogVerbose() && !g_waitingForSenderLogged)
			{
				LOG_INFO("Skipping rupture cycle chat broadcast: no player sender available yet");
			}
			g_waitingForSenderLogged = true;
			return false;
		}

		const std::string payload = BuildChatPayload(state);
		const std::wstring payloadWide = AsciiToWide(payload);
		SDK::FString chatText(payloadWide.c_str());

		gameState->MulticastClientChatCommit(sender, chatText);
		++g_messageSequence;
		g_waitingForSenderLogged = false;

		if (ShouldLogVerbose())
		{
			LOG_INFO("Broadcasted rupture cycle chat payload: %s", payload.c_str());
		}

		return true;
	}

	void MarkWorldReady(const char* reason)
	{
		if (!g_chimeraWorld)
		{
			return;
		}

		g_worldReady = true;
		g_forceBroadcast = true;
		if (ShouldLogVerbose())
		{
			LOG_INFO("ChimeraMain world marked ready by %s", reason ? reason : "unknown");
		}
	}

	void OnAnyWorldBeginPlay(SDK::UWorld* world, const char* worldName)
	{
		if (IsChimeraWorldName(worldName))
		{
			g_chimeraWorld = world;
			g_worldReady = false;
			g_forceBroadcast = true;
			g_tickAccumulatorSeconds = 0.0f;
			g_lastBroadcastSignature.clear();
			if (ShouldLogVerbose())
			{
				LOG_INFO("Tracking ChimeraMain world=%p", static_cast<void*>(world));
			}
			return;
		}

		if (IsMenuWorldName(worldName))
		{
			if (ShouldLogVerbose())
			{
				LOG_INFO("Clearing tracked world on menu transition: %s", worldName ? worldName : "(null)");
			}
			ResetRuntimeState();
		}
	}

	void OnSaveLoaded()
	{
		MarkWorldReady("SaveLoaded");
	}

	void OnExperienceLoadComplete()
	{
		MarkWorldReady("ExperienceLoadComplete");
	}

	void OnPlayerJoined(void* playerController)
	{
		if (RuptureCycleToChatConfig::Config::ReannounceOnPlayerJoin())
		{
			if (ShouldLogVerbose())
			{
				LOG_INFO("Player joined: scheduling rupture cycle re-broadcast window");
			}

			TryBootstrapCurrentWorld("PlayerJoined");
			StartJoinReannounceWindow("PlayerJoined");
		}
	}

	void OnEngineTick(float deltaSeconds)
	{
		if (!g_chimeraWorld || !g_worldReady)
		{
			TryBootstrapCurrentWorld("EngineTick");
		}

		if (!g_chimeraWorld || !g_worldReady)
		{
			return;
		}

		UpdateJoinReannounceState(deltaSeconds);

		const float interval = GetPollIntervalSeconds();
		if (deltaSeconds <= 0.0f || deltaSeconds > 5.0f)
		{
			g_tickAccumulatorSeconds = interval;
		}
		else
		{
			g_tickAccumulatorSeconds += deltaSeconds;
		}

		if (g_tickAccumulatorSeconds < interval)
		{
			return;
		}

		g_tickAccumulatorSeconds = 0.0f;

		RuptureCycleState state{};
		if (!CaptureRuptureCycleState(g_chimeraWorld, state))
		{
			return;
		}

		const std::string currentSignature = BuildBroadcastSignature(state);
		if (!g_forceBroadcast && currentSignature == g_lastBroadcastSignature)
		{
			return;
		}

		if (BroadcastCycleStateToChat(g_chimeraWorld, state))
		{
			g_lastBroadcastSignature = currentSignature;
			g_forceBroadcast = false;
		}
	}

	void OnEngineShutdown()
	{
		ResetRuntimeState();
	}
}

extern "C" {

__declspec(dllexport) PluginInfo* GetPluginInfo()
{
	return &s_pluginInfo;
}

__declspec(dllexport) bool PluginInit(IPluginLogger* logger, IPluginConfig* config, IPluginScanner* scanner, IPluginHooks* hooks)
{
	g_logger = logger;
	g_config = config;
	g_scanner = scanner;
	g_hooks = hooks;

	LOG_INFO("Plugin initializing...");

	RuptureCycleToChatConfig::Config::Initialize(config);
	if (!RuptureCycleToChatConfig::Config::IsEnabled())
	{
		LOG_INFO("Plugin is disabled in config");
		return true;
	}

	if (!IsServerBinary())
	{
		LOG_WARN("This plugin is intended for dedicated server use only - skipping initialization");
		return true;
	}

	if (!hooks || !hooks->Engine || !hooks->World)
	{
		LOG_ERROR("Required hook interfaces are unavailable");
		return false;
	}

	hooks->Engine->RegisterOnShutdown(OnEngineShutdown);
	hooks->Engine->RegisterOnTick(OnEngineTick);
	hooks->World->RegisterOnAnyWorldBeginPlay(OnAnyWorldBeginPlay);
	hooks->World->RegisterOnSaveLoaded(OnSaveLoaded);
	hooks->World->RegisterOnExperienceLoadComplete(OnExperienceLoadComplete);
	if (hooks->Players)
	{
		hooks->Players->RegisterOnPlayerJoined(OnPlayerJoined);
	}

	LOG_INFO("Rupture cycle chat broadcasting is active");
	return true;
}

__declspec(dllexport) void PluginShutdown()
{
	if (g_hooks)
	{
		if (g_hooks->Players)
		{
			g_hooks->Players->UnregisterOnPlayerJoined(OnPlayerJoined);
		}
		if (g_hooks->World)
		{
			g_hooks->World->UnregisterOnAnyWorldBeginPlay(OnAnyWorldBeginPlay);
			g_hooks->World->UnregisterOnSaveLoaded(OnSaveLoaded);
			g_hooks->World->UnregisterOnExperienceLoadComplete(OnExperienceLoadComplete);
		}
		if (g_hooks->Engine)
		{
			g_hooks->Engine->UnregisterOnShutdown(OnEngineShutdown);
			g_hooks->Engine->UnregisterOnTick(OnEngineTick);
		}
	}

	ResetRuntimeState();
	LOG_INFO("Plugin shutting down");

	g_hooks = nullptr;
	g_scanner = nullptr;
	g_config = nullptr;
	g_logger = nullptr;
}

} // extern "C"
