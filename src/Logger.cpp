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

#include "Logger.h"

#include <windows.h>
#include <share.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>

namespace optionsapi
{
	//// Constants

	namespace
	{
		constexpr char const* LOG_FILE_NAME = "SC4OptionsAPI.log";

		// Each level's name, in the enum's order, as the ini takes it and the log prints it.
		constexpr char const* LEVEL_NAMES[] = { "debug", "info", "warn", "error", "off" };

		// Long enough for any one message the plugin writes. A longer one is cut short by
		// vsnprintf rather than overrunning the buffer.
		constexpr size_t LINE_CAPACITY = 1024;
	}

	//// State

	namespace
	{
		FILE* logFile = nullptr;
		LogLevel loggedLevel = LOG_LEVEL_OFF;
		bool wasLogOpened = false;
	}

	//// Private Functions

	namespace
	{
		/** Writes one line with the time and its level, then flushes it. */
		void WriteLine(LogLevel level, char const* format, va_list arguments)
		{
			if (logFile == nullptr || level < loggedLevel)
			{
				return;
			}

			char message[LINE_CAPACITY];
			vsnprintf(message, sizeof(message), format, arguments);

			// Stamp the line with the local time
			//
			// scvk's log has no times, which made it impossible to tell which of two plugins
			// patched the game first. Milliseconds are enough to order the lifecycle hooks.
			SYSTEMTIME now{};
			GetLocalTime(&now);

			fprintf(logFile, "%02u:%02u:%02u.%03u %-5s %s\n", now.wHour, now.wMinute, now.wSecond, now.wMilliseconds, LEVEL_NAMES[level], message);

			// Flushed line by line, so a crash a moment later still leaves the line behind
			fflush(logFile);
		}
	}

	//// Public API

	void LogOpen(LogLevel level)
	{
		if (wasLogOpened)
		{
			return;
		}

		wasLogOpened = true;
		loggedLevel = level;

		if (level == LOG_LEVEL_OFF)
		{
			return;
		}

		// Open the log beside the DLL, emptied, so it only ever holds the latest launch
		char path[MAX_PATH];
		if (!ModuleDirectory(path, sizeof(path)) || strlen(path) + strlen(LOG_FILE_NAME) >= sizeof(path))
		{
			return;
		}

		strcat_s(path, sizeof(path), LOG_FILE_NAME);

		// Shared for reading, so the player can open it in a text editor while the game
		// runs, but not for writing, so a second copy of the plugin cannot interleave lines.
		logFile = _fsopen(path, "w", _SH_DENYWR);
	}

	bool LogSetLevel(LogLevel level)
	{
		// Only a log this start opened takes a new level. Opening one now would empty
		// SC4OptionsAPI.log, or create it in a Plugins folder while the game runs, which the
		// game's folder watcher hears (docs/mod-options.md 6.3), so such a change waits for
		// the next start, which reads it from SC4OptionsAPI.ini.
		if (logFile == nullptr)
		{
			return false;
		}

		// A number past off names no level. WriteLine prints a line's own level by its name,
		// never this one, so such a level could not overrun LEVEL_NAMES, but it would mean
		// nothing the ini can say either.
		if (level > LOG_LEVEL_OFF)
		{
			return false;
		}

		// Off keeps the file open and only filters: every level is below it, so WriteLine
		// writes nothing, and a later level logs on in the same file
		loggedLevel = level;
		return true;
	}

	bool IsLogOpen(void)
	{
		// A level of off at the start never opens the file, so it counts as not open, as
		// does a file that could not be opened
		return logFile != nullptr;
	}

	LogLevel GetLogLevel(void)
	{
		// Off until LogOpen, which the director calls first thing at OnStart: nothing is
		// written before it, which is what off says. A log that could not be opened keeps the
		// level it was given, as that is what the start asked for and what the next start,
		// reading the same ini, opens it at.
		return loggedLevel;
	}

	char const* GetLogLevelName(LogLevel level)
	{
		// A number past off names no level. LogOpen takes any number, and one past off lets
		// no line through, as every line's own level is below it (WriteLine), so it is named
		// for what it does rather than read past the end of LEVEL_NAMES.
		if (level > LOG_LEVEL_OFF)
		{
			return LEVEL_NAMES[LOG_LEVEL_OFF];
		}

		return LEVEL_NAMES[level];
	}

	bool ModuleDirectory(char* outDirectory, size_t capacity)
	{
		// Find this DLL from an address inside it
		//
		// The lookup takes any address in the module as a string pointer, so the address of
		// this function stands in for one. The DLL stays loaded until the game exits, so its
		// reference count is left alone.
		HMODULE module = nullptr;
		DWORD const flags = GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT;
		if (!GetModuleHandleExA(flags, reinterpret_cast<LPCSTR>(&ModuleDirectory), &module))
		{
			return false;
		}

		// Get its path and cut it after the last separator
		char path[MAX_PATH];
		DWORD const length = GetModuleFileNameA(module, path, MAX_PATH);
		if (length == 0 || length >= MAX_PATH)
		{
			return false;
		}

		char* const lastSeparator = strrchr(path, '\\');
		if (lastSeparator == nullptr)
		{
			return false;
		}

		lastSeparator[1] = '\0';
		return strcpy_s(outDirectory, capacity, path) == 0;
	}

	bool ParseLogLevel(char const* name, LogLevel* outLevel)
	{
		for (uint32_t index = 0; index < sizeof(LEVEL_NAMES) / sizeof(LEVEL_NAMES[0]); ++index)
		{
			if (_stricmp(name, LEVEL_NAMES[index]) == 0)
			{
				// The names are listed in the enum's order, so the index is the level
				*outLevel = static_cast<LogLevel>(index);
				return true;
			}
		}

		return false;
	}

	bool IsLogged(LogLevel level)
	{
		return logFile != nullptr && level >= loggedLevel;
	}

	void LogDebug(char const* format, ...)
	{
		va_list arguments;
		va_start(arguments, format);
		WriteLine(LOG_LEVEL_DEBUG, format, arguments);
		va_end(arguments);
	}

	void LogInfo(char const* format, ...)
	{
		va_list arguments;
		va_start(arguments, format);
		WriteLine(LOG_LEVEL_INFO, format, arguments);
		va_end(arguments);
	}

	void LogWarn(char const* format, ...)
	{
		va_list arguments;
		va_start(arguments, format);
		WriteLine(LOG_LEVEL_WARN, format, arguments);
		va_end(arguments);
	}

	void LogError(char const* format, ...)
	{
		va_list arguments;
		va_start(arguments, format);
		WriteLine(LOG_LEVEL_ERROR, format, arguments);
		va_end(arguments);
	}
}
