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

#pragma once

//// Dependencies

#include <stddef.h>
#include <stdint.h>

namespace optionsapi
{
	//// Types

	/**
	 * How much goes into the log, most to least. A level writes its own messages and every
	 * more severe one. The names are the ones LogLevel in SC4OptionsAPI.ini takes.
	 *
	 *   debug  diagnostics: every render property and preference the game holds
	 *   info   what the plugin is doing: the game version, the options it applied
	 *   warn   something was skipped or worked around, and the game carries on
	 *   error  something failed and an option is lost
	 *   off    no log file
	 */
	enum LogLevel : uint32_t
	{
		LOG_LEVEL_DEBUG,
		LOG_LEVEL_INFO,
		LOG_LEVEL_WARN,
		LOG_LEVEL_ERROR,
		LOG_LEVEL_OFF,
	};

	//// Public API

	/**
	 * Opens SC4OptionsAPI.log next to the DLL, emptied, and lets through messages at this
	 * level and above. Safe to call more than once: only the first call opens the file, so
	 * a second one cannot wipe what the first already wrote.
	 */
	void LogOpen(LogLevel level);

	/**
	 * Changes the level of a log opened at this start, at once (docs/mod-options.md 6.4, the
	 * Mod Options page's LogLevel): off stops every line and keeps the file open, so a level
	 * that logs again later goes on in the same file. False, changing nothing, when the log
	 * was not opened this session: opening it now would empty SC4OptionsAPI.log, or create it
	 * in a Plugins folder while the game runs, so such a change waits for the next start.
	 */
	bool LogSetLevel(LogLevel level);

	/** Whether the log was opened at this start, whatever its level is now. */
	bool IsLogOpen(void);

	/** The level the log lets through now: the one LogOpen was given, or LogSetLevel's since. */
	LogLevel GetLogLevel(void);

	/** A level's name as LogLevel in SC4OptionsAPI.ini spells it: "debug" to "off". */
	char const* GetLogLevelName(LogLevel level);

	/** Directory the DLL sits in, with a trailing separator. False when it does not fit. */
	bool ModuleDirectory(char* outDirectory, size_t capacity);

	/** Reads a level by its name, in any case. False for a name that is not a level. */
	bool ParseLogLevel(char const* name, LogLevel* outLevel);

	/** Whether messages at this level reach the log. */
	bool IsLogged(LogLevel level);

	/** Write a printf-style line at their level, when the log level lets it through. */
	void LogDebug(char const* format, ...);
	void LogInfo(char const* format, ...);
	void LogWarn(char const* format, ...);
	void LogError(char const* format, ...);
}
