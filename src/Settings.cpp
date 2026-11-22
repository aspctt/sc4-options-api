/*
 * SC4 Options API - modern graphics, play and mod options for SimCity 4
 *
 * Copyright (C) 2026 aspctt
 *
 * This library is free software; you can redistribute it and/or
 * modify it under the terms of the GNU Lesser General Public
 * License as published by the Free Software Foundation, under
 * version 2.1 of the License, or (at your option) any later version.
 *
 * This library is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the GNU
 * Lesser General Public License for more details.
 *
 * You should have received a copy of the GNU Lesser General Public
 * License along with this library; if not, see <https://www.gnu.org/licenses/>.
 */

//// Dependencies

#include "Settings.h"

#include <windows.h>
#include <string.h>

namespace optionsapi
{
	//// Constants

	namespace
	{
		constexpr char const* SETTINGS_FILE_NAME = "SC4OptionsAPI.ini";

		constexpr char const* LOGGING_SECTION   = "Logging";
		constexpr char const* LOG_LEVEL_KEY     = "LogLevel";
		constexpr LogLevel    DEFAULT_LOG_LEVEL = LOG_LEVEL_INFO;

		// Long enough for any value this file takes. GetPrivateProfileStringA cuts a longer
		// one short, which then fails to parse and falls back to the default.
		constexpr DWORD VALUE_CAPACITY = 64;
	}

	//// Public API

	Settings LoadSettings(void)
	{
		Settings settings{ DEFAULT_LOG_LEVEL };

		// Find the file beside the DLL
		char path[MAX_PATH];
		if (!ModuleDirectory(path, sizeof(path)) || strcat_s(path, sizeof(path), SETTINGS_FILE_NAME) != 0)
		{
			return settings;
		}

		// Read the log level
		//
		// The log is not open yet, since its level comes from here, so a bad value cannot be
		// reported. The default keeps the log useful for a bug report either way.
		char value[VALUE_CAPACITY];
		GetPrivateProfileStringA(LOGGING_SECTION, LOG_LEVEL_KEY, "", value, VALUE_CAPACITY, path);

		LogLevel level = DEFAULT_LOG_LEVEL;
		if (ParseLogLevel(value, &level))
		{
			settings.logLevel = level;
		}

		return settings;
	}
}
