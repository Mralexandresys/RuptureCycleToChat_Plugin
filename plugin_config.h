#pragma once

#include "plugin_interface.h"

namespace RuptureCycleToChatConfig
{
	static constexpr const char* kPluginName = "RuptureCycleToChat_Plugin";

	static const ConfigEntry CONFIG_ENTRIES[] = {
		{
			"General",
			"Enabled",
			ConfigValueType::Boolean,
			"0",
			"Enable or disable rupture cycle chat broadcasts on dedicated servers."
		},
		{
			"Chat",
			"MessagePrefix",
			ConfigValueType::String,
			"[RUPTURE_CYCLE]",
			"Prefix added to every structured chat payload."
		},
		{
			"Chat",
			"PollIntervalMs",
			ConfigValueType::Integer,
			"1000",
			"Polling interval in milliseconds while the ChimeraMain world is running."
		},
		{
			"Chat",
			"ReannounceOnPlayerJoin",
			ConfigValueType::Boolean,
			"1",
			"Re-broadcast the latest rupture cycle state when a player joins."
		},
		{
			"Chat",
			"JoinInitialDelayMs",
			ConfigValueType::Integer,
			"10000",
			"Delay before the first join-triggered rupture cycle chat announcement."
		},
		{
			"Chat",
			"JoinRepeatIntervalMs",
			ConfigValueType::Integer,
			"5000",
			"Repeat interval for join-triggered rupture cycle chat announcements."
		},
		{
			"Chat",
			"JoinRepeatDurationMs",
			ConfigValueType::Integer,
			"45000",
			"How long to keep repeating rupture cycle chat announcements after a player joins."
		},
		{
			"Diagnostics",
			"VerboseLogs",
			ConfigValueType::Boolean,
			"0",
			"Enable verbose lifecycle and broadcast logs."
		}
	};

	static const ConfigSchema SCHEMA = {
		CONFIG_ENTRIES,
		static_cast<int>(sizeof(CONFIG_ENTRIES) / sizeof(ConfigEntry))
	};

	class Config
	{
	public:
		static void Initialize(IPluginConfig* config)
		{
			s_config = config;
			if (s_config)
			{
				s_config->InitializeFromSchema(kPluginName, &SCHEMA);
			}
		}

		static bool IsEnabled()
		{
			return s_config ? s_config->ReadBool(kPluginName, "General", "Enabled", false) : false;
		}

		static const char* MessagePrefix()
		{
			static char buffer[128];
			if (s_config && s_config->ReadString(kPluginName, "Chat", "MessagePrefix", buffer, sizeof(buffer), "[RUPTURE_CYCLE]"))
			{
				return buffer;
			}
			return "[RUPTURE_CYCLE]";
		}

		static int PollIntervalMs()
		{
			int interval = s_config ? s_config->ReadInt(kPluginName, "Chat", "PollIntervalMs", 1000) : 1000;
			if (interval < 100)
			{
				interval = 100;
			}
			if (interval > 60000)
			{
				interval = 60000;
			}
			return interval;
		}

		static bool ReannounceOnPlayerJoin()
		{
			return s_config ? s_config->ReadBool(kPluginName, "Chat", "ReannounceOnPlayerJoin", true) : true;
		}

		static int JoinInitialDelayMs()
		{
			int value = s_config ? s_config->ReadInt(kPluginName, "Chat", "JoinInitialDelayMs", 10000) : 10000;
			if (value < 0)
			{
				value = 0;
			}
			if (value > 300000)
			{
				value = 300000;
			}
			return value;
		}

		static int JoinRepeatIntervalMs()
		{
			int value = s_config ? s_config->ReadInt(kPluginName, "Chat", "JoinRepeatIntervalMs", 5000) : 5000;
			if (value < 250)
			{
				value = 250;
			}
			if (value > 60000)
			{
				value = 60000;
			}
			return value;
		}

		static int JoinRepeatDurationMs()
		{
			int value = s_config ? s_config->ReadInt(kPluginName, "Chat", "JoinRepeatDurationMs", 45000) : 45000;
			if (value < 0)
			{
				value = 0;
			}
			if (value > 300000)
			{
				value = 300000;
			}
			return value;
		}

		static bool VerboseLogs()
		{
			return s_config ? s_config->ReadBool(kPluginName, "Diagnostics", "VerboseLogs", false) : false;
		}

	private:
		static IPluginConfig* s_config;
	};
}
