#include "plugin.h"

#include "plugin_config.h"
#include "plugin_helpers.h"

#include "Chimera_classes.hpp"
#include "Chimera_parameters.hpp"
#include "Chimera_structs.hpp"
#include "CoreUObject_classes.hpp"
#include "Engine_classes.hpp"

#include <algorithm>
#include <cctype>
#include <chrono>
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

#ifndef MODLOADER_BUILD_AUTHOR
#define MODLOADER_BUILD_AUTHOR "Mralexandresys"
#endif

static PluginInfo s_pluginInfo = {
	"RuptureCycleToChat_Plugin",
	MODLOADER_BUILD_TAG,
	MODLOADER_BUILD_AUTHOR,
	"Dedicated-server plugin that responds to rupture cycle chat requests",
	PLUGIN_INTERFACE_VERSION
};

namespace
{
	using ProcessEventFn = void (*)(const SDK::UObject* context, SDK::UFunction* function, void* parms);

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
	bool TryFlushPendingRuptureInfoResponse(
		SDK::UWorld* world,
		const char* reason,
		SDK::ACrPlayerStateBase* senderOverride = nullptr);

	SDK::UWorld* g_chimeraWorld = nullptr;
	bool g_worldReady = false;
	uint64_t g_messageSequence = 0;
	bool g_pendingRuptureInfoResponse = false;
	int64_t g_pendingRuptureInfoQueuedAtUnixMs = 0;
	int64_t g_pendingRuptureInfoLastAttemptAtUnixMs = 0;
	int g_pendingRuptureInfoAttemptCount = 0;
	HookHandle g_processEventHookHandle = nullptr;
	ProcessEventFn g_originalProcessEvent = nullptr;

	constexpr const char* kRuptureInfoRequestCommand = "get info arcadia";
	constexpr int64_t kPendingRuptureInfoRetryMs = 1000;
	constexpr int64_t kPendingRuptureInfoTimeoutMs = 45000;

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
		g_messageSequence = 0;
		g_pendingRuptureInfoResponse = false;
		g_pendingRuptureInfoQueuedAtUnixMs = 0;
		g_pendingRuptureInfoLastAttemptAtUnixMs = 0;
		g_pendingRuptureInfoAttemptCount = 0;
	}

	int64_t GetCurrentUnixTimeMilliseconds()
	{
		using namespace std::chrono;
		return duration_cast<milliseconds>(system_clock::now().time_since_epoch()).count();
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

	bool TryIsObjectOfClass(SDK::UObject* object, SDK::UClass* expectedClass)
	{
		if (!object || !expectedClass)
		{
			return false;
		}

		__try
		{
			return object->IsA(expectedClass);
		}
		__except (EXCEPTION_EXECUTE_HANDLER)
		{
			return false;
		}
	}

	template <typename TSubsystem>
	TSubsystem* TryGetWorldSubsystem(SDK::UWorld* world, SDK::UClass* subsystemClass)
	{
		if (!world || !subsystemClass)
		{
			return nullptr;
		}

		auto* subsystem = SDK::USubsystemBlueprintLibrary::GetWorldSubsystem(world, subsystemClass);
		if (!TryIsObjectOfClass(subsystem, subsystemClass))
		{
			return nullptr;
		}

		return static_cast<TSubsystem*>(subsystem);
	}

	SDK::ACrGameStateBase* TryGetGameState(SDK::UWorld* world)
	{
		if (!world)
		{
			return nullptr;
		}
		if (!TryIsObjectOfClass(static_cast<SDK::UObject*>(world), SDK::UWorld::StaticClass()))
		{
			return nullptr;
		}

		SDK::AGameStateBase* gameStateBase = SDK::UGameplayStatics::GetGameState(world);
		if (!TryIsObjectOfClass(
				static_cast<SDK::UObject*>(gameStateBase),
				SDK::ACrGameStateBase::StaticClass()))
		{
			return nullptr;
		}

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
			if (TryIsObjectOfClass(
					static_cast<SDK::UObject*>(playerState),
					SDK::ACrPlayerStateBase::StaticClass()))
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

	std::wstring AsciiToWide(const std::string& input)
	{
		return std::wstring(input.begin(), input.end());
	}

	std::string NormalizeChatCommand(const std::string& input)
	{
		size_t start = 0;
		while (start < input.size() && std::isspace(static_cast<unsigned char>(input[start])) != 0)
		{
			++start;
		}

		size_t end = input.size();
		while (end > start && std::isspace(static_cast<unsigned char>(input[end - 1])) != 0)
		{
			--end;
		}

		std::string normalized = input.substr(start, end - start);
		std::transform(
			normalized.begin(),
			normalized.end(),
			normalized.begin(),
			[](unsigned char ch)
			{
				return static_cast<char>(std::tolower(ch));
			});
		return normalized;
	}

	bool IsRuptureInfoRequest(const std::string& chatText)
	{
		return NormalizeChatCommand(chatText) == kRuptureInfoRequestCommand;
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
			if (ShouldLogVerbose())
			{
				LOG_INFO("Skipping rupture cycle chat response: no player sender available");
			}
			return false;
		}

		const std::string payload = BuildChatPayload(state);
		const std::wstring payloadWide = AsciiToWide(payload);
		SDK::FString chatText(payloadWide.c_str());

		gameState->MulticastClientChatCommit(sender, chatText);
		++g_messageSequence;

		if (ShouldLogVerbose())
		{
			LOG_INFO("Broadcasted rupture cycle chat response: %s", payload.c_str());
		}

		return true;
	}

	void QueuePendingRuptureInfoResponse(const char* reason)
	{
		const int64_t nowUnixMs = GetCurrentUnixTimeMilliseconds();
		if (!g_pendingRuptureInfoResponse)
		{
			g_pendingRuptureInfoQueuedAtUnixMs = nowUnixMs;
			g_pendingRuptureInfoLastAttemptAtUnixMs = 0;
			g_pendingRuptureInfoAttemptCount = 0;
		}

		g_pendingRuptureInfoResponse = true;
		if (ShouldLogVerbose())
		{
			LOG_INFO(
				"Queued rupture info response pending a valid chat sender via %s",
				reason ? reason : "unknown");
		}
	}

	void ClearPendingRuptureInfoResponse()
	{
		g_pendingRuptureInfoResponse = false;
		g_pendingRuptureInfoQueuedAtUnixMs = 0;
		g_pendingRuptureInfoLastAttemptAtUnixMs = 0;
		g_pendingRuptureInfoAttemptCount = 0;
	}

	bool TryFlushPendingRuptureInfoResponse(
		SDK::UWorld* world,
		const char* reason,
		SDK::ACrPlayerStateBase* senderOverride)
	{
		if (!g_pendingRuptureInfoResponse)
		{
			return false;
		}

		if (!world)
		{
			TryBootstrapCurrentWorld(reason);
			world = g_chimeraWorld;
		}
		if (!world)
		{
			return false;
		}

		const int64_t nowUnixMs = GetCurrentUnixTimeMilliseconds();
		if (g_pendingRuptureInfoQueuedAtUnixMs > 0
			&& nowUnixMs - g_pendingRuptureInfoQueuedAtUnixMs > kPendingRuptureInfoTimeoutMs)
		{
			LOG_WARN(
				"Dropping pending rupture info response after %lld ms without a valid chat sender",
				static_cast<long long>(nowUnixMs - g_pendingRuptureInfoQueuedAtUnixMs));
			ClearPendingRuptureInfoResponse();
			return false;
		}

		if (!senderOverride
			&& g_pendingRuptureInfoLastAttemptAtUnixMs > 0
			&& nowUnixMs - g_pendingRuptureInfoLastAttemptAtUnixMs < kPendingRuptureInfoRetryMs)
		{
			return false;
		}

		RuptureCycleState state{};
		if (!CaptureRuptureCycleState(world, state))
		{
			return false;
		}

		if (BroadcastCycleStateToChat(world, state, senderOverride))
		{
			ClearPendingRuptureInfoResponse();
			return true;
		}

		g_pendingRuptureInfoLastAttemptAtUnixMs = nowUnixMs;
		++g_pendingRuptureInfoAttemptCount;
		if (ShouldLogVerbose())
		{
			LOG_INFO(
				"Pending rupture info response still waiting for sender (%s, attempt=%d)",
				reason ? reason : "unknown",
				g_pendingRuptureInfoAttemptCount);
		}
		return false;
	}

	void MarkWorldReady(const char* reason)
	{
		if (!g_chimeraWorld)
		{
			return;
		}

		g_worldReady = true;
		if (ShouldLogVerbose())
		{
			LOG_INFO("ChimeraMain world marked ready by %s", reason ? reason : "unknown");
		}
		TryFlushPendingRuptureInfoResponse(g_chimeraWorld, reason);
	}

	void OnEngineTick(float deltaSeconds)
	{
		(void)deltaSeconds;
		TryFlushPendingRuptureInfoResponse(g_chimeraWorld, "EngineTick");
	}

	void OnAnyWorldBeginPlay(SDK::UWorld* world, const char* worldName)
	{
		if (IsChimeraWorldName(worldName))
		{
			g_chimeraWorld = world;
			g_worldReady = false;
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
		if (!playerController)
		{
			return;
		}
		if (!TryIsObjectOfClass(
				static_cast<SDK::UObject*>(static_cast<SDK::APlayerController*>(playerController)),
				SDK::ACrPlayerControllerBase::StaticClass()))
		{
			if (ShouldLogVerbose())
			{
				LOG_WARN("Ignoring PlayerJoined callback with unexpected controller type");
			}
			return;
		}

		SDK::ACrPlayerControllerBase* crPlayerController =
			static_cast<SDK::ACrPlayerControllerBase*>(playerController);
		SDK::ACrPlayerStateBase* sender =
			crPlayerController->PlayerState
				&& TryIsObjectOfClass(
					static_cast<SDK::UObject*>(crPlayerController->PlayerState),
					SDK::ACrPlayerStateBase::StaticClass())
				? static_cast<SDK::ACrPlayerStateBase*>(crPlayerController->PlayerState)
				: nullptr;
		TryFlushPendingRuptureInfoResponse(g_chimeraWorld, "PlayerJoined", sender);
	}

	bool HandleRuptureInfoRequest(SDK::ACrPlayerControllerBase* playerController, const std::string& chatText)
	{
		if (!playerController || !IsRuptureInfoRequest(chatText))
		{
			return false;
		}

		SDK::UWorld* world = SDK::UWorld::GetWorld();
		if (!world)
		{
			if (ShouldLogVerbose())
			{
				LOG_WARN("Ignoring rupture info request: no active world");
			}
			return true;
		}

		if (!TryBootstrapCurrentWorld("ChatRequest"))
		{
			g_chimeraWorld = world;
		}

		RuptureCycleState state{};
		if (!CaptureRuptureCycleState(world, state))
		{
			LOG_WARN("Unable to answer rupture info request: rupture state is unavailable");
			return true;
		}

		SDK::ACrPlayerStateBase* sender =
			playerController->PlayerState
				&& TryIsObjectOfClass(
					static_cast<SDK::UObject*>(playerController->PlayerState),
					SDK::ACrPlayerStateBase::StaticClass())
				? static_cast<SDK::ACrPlayerStateBase*>(playerController->PlayerState)
				: nullptr;
		if (!BroadcastCycleStateToChat(world, state, sender))
		{
			QueuePendingRuptureInfoResponse("ChatRequest");
			LOG_WARN("Chat sender unavailable; queued rupture info response for retry");
		}
		return true;
	}

	void Hook_ProcessEvent(const SDK::UObject* context, SDK::UFunction* function, void* parms)
	{
		bool suppressOriginal = false;
		if (context
			&& function
			&& parms
			&& context->IsA(SDK::ACrPlayerControllerBase::StaticClass())
			&& function->GetName() == "ServerChatCommit")
		{
			const auto* chatParms =
				reinterpret_cast<const SDK::Params::CrPlayerControllerBase_ServerChatCommit*>(parms);
			suppressOriginal = HandleRuptureInfoRequest(
				static_cast<SDK::ACrPlayerControllerBase*>(const_cast<SDK::UObject*>(context)),
				chatParms->Text.ToString());
		}

		if (!suppressOriginal && g_originalProcessEvent)
		{
			g_originalProcessEvent(context, function, parms);
		}
	}

	bool InstallProcessEventHook()
	{
		if (!g_hooks || !g_hooks->Hooks)
		{
			LOG_ERROR("ProcessEvent hook interface is unavailable");
			return false;
		}
		if (g_processEventHookHandle)
		{
			return true;
		}

		const uintptr_t processEventAddress =
			SDK::InSDKUtils::GetImageBase() + SDK::Offsets::ProcessEvent;
		g_processEventHookHandle = g_hooks->Hooks->Install(
			processEventAddress,
			reinterpret_cast<void*>(&Hook_ProcessEvent),
			reinterpret_cast<void**>(&g_originalProcessEvent));
		if (!g_processEventHookHandle)
		{
			LOG_ERROR("Failed to install ProcessEvent hook");
			return false;
		}

		if (ShouldLogVerbose())
		{
			LOG_INFO("Installed ProcessEvent hook at 0x%llX", static_cast<unsigned long long>(processEventAddress));
		}
		return true;
	}

	void RemoveProcessEventHook()
	{
		if (!g_processEventHookHandle || !g_hooks || !g_hooks->Hooks)
		{
			g_processEventHookHandle = nullptr;
			g_originalProcessEvent = nullptr;
			return;
		}

		g_hooks->Hooks->Remove(g_processEventHookHandle);
		g_processEventHookHandle = nullptr;
		g_originalProcessEvent = nullptr;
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
	if (!InstallProcessEventHook())
	{
		return false;
	}

	LOG_INFO("Rupture cycle chat responder is active");
	return true;
}

__declspec(dllexport) void PluginShutdown()
{
	RemoveProcessEventHook();
	if (g_hooks)
	{
		if (g_hooks->World)
		{
			g_hooks->World->UnregisterOnAnyWorldBeginPlay(OnAnyWorldBeginPlay);
			g_hooks->World->UnregisterOnSaveLoaded(OnSaveLoaded);
			g_hooks->World->UnregisterOnExperienceLoadComplete(OnExperienceLoadComplete);
		}
		if (g_hooks->Players)
		{
			g_hooks->Players->UnregisterOnPlayerJoined(OnPlayerJoined);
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
