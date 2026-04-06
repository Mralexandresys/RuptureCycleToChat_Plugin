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

		static bool VerboseLogs()
		{
			return s_config ? s_config->ReadBool(kPluginName, "Diagnostics", "VerboseLogs", false) : false;
		}

	private:
		static IPluginConfig* s_config;
	};
}
