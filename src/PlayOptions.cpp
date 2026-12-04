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

#include "PlayOptions.h"
#include "GamePatch.h"
#include "Logger.h"
#include "PreferencesFile.h"
#include "SC4Version.h"

#include <cIGZApp.h>
#include <cIGZCmdLine.h>
#include <cIGZFrameWork.h>
#include <cISC4App.h>
#include <cRZAutoRefCount.h>
#include <cRZBaseString.h>
#include <cRZCOMDllDirector.h>

#include <windows.h>
#include <ctype.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>

namespace optionsapi
{
	//// Types

	namespace
	{
		// The game's switch for its crash handler (0x91DF5C), a __thiscall on the handler
		// taking whether to turn it on (ret 4). Declared __fastcall with an unused second
		// register, which lays the call out the same way.
		using SetCrashHandlerFunction = uint32_t (__fastcall*)(void* crashHandler, void* edx, bool isOn);
	}

	//// Constants

	namespace
	{
		// The version the addresses below were found in
		constexpr uint16_t SUPPORTED_GAME_VERSION = 641;

		// Where the choices are saved in SC4OptionsAPI Preferences.ini, in the words the
		// game's own launch options use
		constexpr char const* PLAY_SECTION = "Play";
		constexpr char const* SKIP_INTRO_KEY = "SkipIntro";
		constexpr char const* PAUSE_WHEN_UNFOCUSED_KEY = "PauseWhenUnfocused";
		constexpr char const* SYSTEM_CRASH_HANDLER_KEY = "UseOSCrashHandler";
		constexpr char const* ON_VALUE = "on";
		constexpr char const* OFF_VALUE = "off";
		constexpr size_t VALUE_TEXT_CAPACITY = 8;

		// The launch options, read as the game reads them. The intro is asked for by name
		// as the region screen is built (0x4E1060), and only the value off skips it. The
		// pause is the one-letter switch g with a value starting with p (0x44F3DC), so -gp.
		// The crash handler is asked for by name (0x44EF7C), and any value decides it.
		constexpr char const* INTRO_SWITCH = "intro";
		constexpr char const* SKIPPED_INTRO_ARGUMENT = "-Intro:off";
		constexpr char const* PAUSE_SWITCH = "g";
		constexpr char PAUSE_VALUE_LETTER = 'p';
		constexpr char const* CRASH_HANDLER_SWITCH = "ExceptionHandling";

		// The game's crash handler and its switch, which installs the game's unhandled
		// exception filter or puts back the one before it. The app's constructor turns it
		// on (0x44B356) before any plugin loads, and the command line only changes it when
		// the switch is given.
		constexpr uintptr_t GAME_SET_CRASH_HANDLER = 0x0091DF5C;

		// The app keeps the handler 0x1E8 bytes in (0x44F029), and its cISC4App interface
		// 0xC bytes in (0x44CE60), which is what QueryInterface hands out. The tables at
		// both places say whether the app is laid out as it was found.
		constexpr size_t APP_INTERFACE_OFFSET = 0xC;
		constexpr size_t CRASH_HANDLER_OFFSET = 0x1E8;
		constexpr uintptr_t APP_TABLE = 0x00A86C2C;
		constexpr uintptr_t APP_INTERFACE_TABLE = 0x00A86AF0;

		// The handler's own flag, 0x120 bytes in, which its switch sets while the game's
		// filter is installed and clears once the previous one is back (0x91DF66)
		constexpr size_t CRASH_HANDLER_INSTALLED_OFFSET = 0x120;
	}

	//// State

	namespace
	{
		PlayChoices savedChoices = DEFAULT_PLAY_CHOICES;

		// Which of the three this launch's options decide. The command line does not change
		// while the game runs, past the intro switch the plugin adds itself.
		bool hasIntroSwitch = false;
		bool hasPauseSwitch = false;
		bool hasCrashHandlerSwitch = false;

		bool isInstalled = false;
	}

	//// Private Functions

	namespace
	{
		/** Reads one choice, or its default when the file has none or an unknown value. */
		bool LoadChoice(char const* path, char const* key, bool defaultValue)
		{
			char text[VALUE_TEXT_CAPACITY] = {};
			GetPrivateProfileStringA(PLAY_SECTION, key, "", text, static_cast<DWORD>(sizeof(text)), path);
			if (_stricmp(text, ON_VALUE) == 0)
			{
				return true;
			}

			if (_stricmp(text, OFF_VALUE) == 0)
			{
				return false;
			}

			return defaultValue;
		}

		/** Writes one choice. Returns false when the file could not be written. */
		bool SaveChoice(char const* path, char const* key, bool value)
		{
			return WritePrivateProfileStringA(PLAY_SECTION, key, value ? ON_VALUE : OFF_VALUE, path) != FALSE;
		}

		/** Reads which of the three this launch's options decide. */
		void ReadSwitches(cIGZCmdLine& commandLine)
		{
			cRZBaseString value;
			hasIntroSwitch = commandLine.IsSwitchPresent(cRZBaseString(INTRO_SWITCH), value, true);

			// Another value after -g asks for nothing, as the game reads it
			hasPauseSwitch = commandLine.IsSwitchPresent(cRZBaseString(PAUSE_SWITCH), value, true) && value.Strlen() > 0 && tolower(static_cast<unsigned char>(value.ToChar()[0])) == PAUSE_VALUE_LETTER;

			hasCrashHandlerSwitch = commandLine.IsSwitchPresent(cRZBaseString(CRASH_HANDLER_SWITCH), value, true);
		}

		/**
		 * Adds -Intro:off to the command line, which the game reads only as it builds the
		 * region screen (0x4E1060), long after the plugins load.
		 */
		void SkipIntro(cIGZCmdLine& commandLine)
		{
			if (!commandLine.InsertArgument(cRZBaseString(SKIPPED_INTRO_ARGUMENT), static_cast<int32_t>(commandLine.argc())))
			{
				LogWarn("The intro could not be skipped: the command line took no %s.", SKIPPED_INTRO_ARGUMENT);
				return;
			}

			// Read it back the way the game will, so a command line that keeps its switches
			// some other way shows in the log
			cRZBaseString value;
			if (!commandLine.IsSwitchPresent(cRZBaseString(INTRO_SWITCH), value, true) || _stricmp(value.ToChar(), OFF_VALUE) != 0)
			{
				LogWarn("%s was added to the command line, but the game does not read it there, so the intro videos play.", SKIPPED_INTRO_ARGUMENT);
				return;
			}

			LogInfo("The intro videos are skipped, as Play Options says.");
		}

		/**
		 * The game's crash handler inside the app, or null on another build of the game or an
		 * app laid out otherwise.
		 */
		void* FindCrashHandler(cISC4App& application)
		{
			if (GetGameVersion() != SUPPORTED_GAME_VERSION)
			{
				return nullptr;
			}

			// The app object starts a fixed distance before the interface QueryInterface gave
			// out. The interface is a live pointer into it, so both tables can be read
			// straight away; they are compared as numbers, since they are addresses of the
			// game's image in this 32-bit process.
			uint8_t* const interfaceAddress = reinterpret_cast<uint8_t*>(&application);
			uint8_t* const appAddress = interfaceAddress - APP_INTERFACE_OFFSET;
			uintptr_t appTable = 0;
			uintptr_t interfaceTable = 0;
			memcpy(&appTable, appAddress, sizeof(appTable));
			memcpy(&interfaceTable, interfaceAddress, sizeof(interfaceTable));
			if (appTable != reinterpret_cast<uintptr_t>(ResolveGameAddress(APP_TABLE)) || interfaceTable != reinterpret_cast<uintptr_t>(ResolveGameAddress(APP_INTERFACE_TABLE)))
			{
				return nullptr;
			}

			return appAddress + CRASH_HANDLER_OFFSET;
		}

		/**
		 * Turns the game's crash handler on or off. Returns false when it could not be found,
		 * or did not end up as asked.
		 */
		bool SetCrashHandler(cISC4App& application, bool isOn)
		{
			// Bytes, so its flag can be read at its offset
			uint8_t* const crashHandler = static_cast<uint8_t*>(FindCrashHandler(application));
			if (crashHandler == nullptr)
			{
				return false;
			}

			// The game's function, at its address in this process. A function's address fits
			// a pointer in this 32-bit process, so it converts to the function type exactly.
			auto const gameFunction = reinterpret_cast<SetCrashHandlerFunction>(ResolveGameAddress(GAME_SET_CRASH_HANDLER));
			gameFunction(crashHandler, nullptr, isOn);

			// Read the handler's flag back, so the log says what the game did rather than
			// what it was asked
			return (crashHandler[CRASH_HANDLER_INSTALLED_OFFSET] != 0) == isOn;
		}
	}

	//// Public API

	void InstallPlayOptions(void)
	{
		if (isInstalled)
		{
			return;
		}

		isInstalled = true;

		// Read the saved choices. A missing file leaves the defaults, as on a first start.
		char path[MAX_PATH] = {};
		if (PreferencesFilePath(path, sizeof(path)))
		{
			savedChoices.shouldSkipIntro = LoadChoice(path, SKIP_INTRO_KEY, DEFAULT_PLAY_CHOICES.shouldSkipIntro);
			savedChoices.shouldPauseWhenUnfocused = LoadChoice(path, PAUSE_WHEN_UNFOCUSED_KEY, DEFAULT_PLAY_CHOICES.shouldPauseWhenUnfocused);
			savedChoices.shouldUseSystemCrashHandler = LoadChoice(path, SYSTEM_CRASH_HANDLER_KEY, DEFAULT_PLAY_CHOICES.shouldUseSystemCrashHandler);
		}
		else
		{
			LogWarn("The game's folder is not known yet, so Play Options starts from its defaults.");
		}

		cIGZCmdLine* const commandLine = RZGetFrameWork()->CommandLine();
		if (commandLine == nullptr)
		{
			LogWarn("The game has no command line, so the intro plays.");
		}
		else
		{
			// Which launch options decide what shows in a debug log, Steam's own among them
			cRZBaseString commandLineText;
			if (commandLine->GetCommandLineText(commandLineText))
			{
				LogDebug("Command line: %s", commandLineText.ToChar());
			}

			ReadSwitches(*commandLine);
			if (hasIntroSwitch)
			{
				LogInfo("This launch's -Intro decides the intro.");
			}
			else if (savedChoices.shouldSkipIntro)
			{
				SkipIntro(*commandLine);
			}
		}

		ApplyPlayChoices(savedChoices);
	}

	PlayChoices GetPlayChoices(void)
	{
		return savedChoices;
	}

	bool SavePlayChoices(PlayChoices const& choices)
	{
		char path[MAX_PATH] = {};
		if (!PreferencesFilePath(path, sizeof(path)))
		{
			return false;
		}

		// Each one is written on its own, so all three are tried even when one fails
		bool const isIntroSaved = SaveChoice(path, SKIP_INTRO_KEY, choices.shouldSkipIntro);
		bool const isPauseSaved = SaveChoice(path, PAUSE_WHEN_UNFOCUSED_KEY, choices.shouldPauseWhenUnfocused);
		bool const isCrashHandlerSaved = SaveChoice(path, SYSTEM_CRASH_HANDLER_KEY, choices.shouldUseSystemCrashHandler);
		if (!isIntroSaved || !isPauseSaved || !isCrashHandlerSaved)
		{
			return false;
		}

		savedChoices = choices;
		return true;
	}

	void ApplyPlayChoices(PlayChoices const& choices)
	{
		cIGZApp* const gzApplication = RZGetFrameWork()->Application();
		cRZAutoRefCount<cISC4App> application;
		if (gzApplication == nullptr || !gzApplication->QueryInterface(GZIID_cISC4App, application.AsPPVoid()))
		{
			LogWarn("The game's app is not up yet, so the pause and crash handler were left as they were.");
			return;
		}

		// The app's own setter saves the choice in the preferences, which the game applies
		// from at startup and whenever they change (0x44CE40), and sets the app's flag at once
		// (0x449320)
		if (hasPauseSwitch)
		{
			LogInfo("This launch's -gp pauses the game when it loses focus.");
		}
		else
		{
			application->EnableFullGamePauseOnAppFocusLoss(choices.shouldPauseWhenUnfocused);
			LogInfo("The game %s when it loses focus.", choices.shouldPauseWhenUnfocused ? "pauses" : "keeps running");
		}

		if (hasCrashHandlerSwitch)
		{
			LogInfo("This launch's -ExceptionHandling decides the game's crash handler.");
		}
		else if (SetCrashHandler(*application, !choices.shouldUseSystemCrashHandler))
		{
			LogInfo(choices.shouldUseSystemCrashHandler ? "Crashes go to Windows: the game's crash handler is off." : "The game's crash handler is on.");
		}
		else
		{
			LogWarn("The game's crash handler could not be turned %s: it is only known in version %u, laid out as it was found there.", choices.shouldUseSystemCrashHandler ? "off" : "on", SUPPORTED_GAME_VERSION);
		}
	}
}
