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

#include "PreferencesReload.h"
#include "GamePatch.h"
#include "Logger.h"
#include "SC4Version.h"
#include "WindowsText.h"

#include <cIGZApp.h>
#include <cIGZFrameWork.h>
#include <cISC4App.h>
#include <cRZAutoRefCount.h>
#include <cRZBaseString.h>
#include <cRZCOMDllDirector.h>
#include <SC4Preferences.h>

#include <windows.h>
#include <stdint.h>

namespace optionsapi
{
	//// Types

	namespace
	{
		// A method of the game's app object with no arguments, called as the game calls it:
		// the object in ecx and nothing on the stack, which __fastcall with an unused edx
		// lays out the same way
		using AppMethod = void (__fastcall*)(void* application, void* edx);
	}

	//// Constants

	namespace
	{
		// The version the addresses below were found in
		constexpr uint16_t SUPPORTED_GAME_VERSION = 641;

		// The app object's own virtual table. Its QueryInterface (0x449250) hands out the
		// cISC4App interface 0xC bytes into the object.
		constexpr uintptr_t APP_VIRTUAL_TABLE = 0x00A86C2C;
		constexpr size_t APP_INTERFACE_OFFSET = 0xC;

		// The slots the game's PreFrameWorkInit (0x452360) calls one after the other: load the
		// preferences (0x44BC50, at 0x452653) and read the launch options (0x44EED0, at
		// 0x45265A), which is where -UserDir is taken
		constexpr size_t LOAD_PREFERENCES_SLOT = 6;
		constexpr size_t READ_LAUNCH_OPTIONS_SLOT = 7;
	}

	//// State

	namespace
	{
		// The file's own video preferences, from the one reload a start makes
		SC4VideoPreferences fileVideoPreferences{};
		bool wasReloaded = false;
		bool isReloadDone = false;
	}

	//// Private Functions

	namespace
	{
		/**
		 * Whether a file is there to read, at a path the game gave. The game keeps paths in
		 * UTF-8 (WindowsText.h, GameTextToUtf8), so an ANSI call would miss a cfg in a user
		 * folder with letters outside ASCII, and the reload would be skipped as though there
		 * were none; the wide call reads the path as the game does.
		 */
		bool IsFilePresent(char const* path)
		{
			DWORD const attributes = GetFileAttributesW(WidenUtf8(GameTextToUtf8(path)).c_str());
			return attributes != INVALID_FILE_ATTRIBUTES && (attributes & FILE_ATTRIBUTE_DIRECTORY) == 0;
		}
	}

	//// Public API

	bool ReloadPreferences(void)
	{
		// A second load would undo whatever changed the preferences since the first
		if (isReloadDone)
		{
			return wasReloaded;
		}

		isReloadDone = true;
		if (GetGameVersion() != SUPPORTED_GAME_VERSION)
		{
			return false;
		}

		cIGZApp* const gzApplication = RZGetFrameWork()->Application();
		cRZAutoRefCount<cISC4App> application;
		if (gzApplication == nullptr || !gzApplication->QueryInterface(GZIID_cISC4App, application.AsPPVoid()))
		{
			LogWarn("The game's app is not up yet, so SimCity 4.cfg was not read again.");
			return false;
		}

		// The game's own load reads this path, which follows -UserDir now that it was read.
		// A new folder has no cfg yet, and then the game keeps what it already loaded, as it
		// would without this plugin. Without -UserDir it is the file the game read at its
		// start, so the load only brings back what the launch options changed.
		//
		// The call fills the path in but returns false all the same (seen in game,
		// 2026-11-24), so only the path itself counts.
		cRZBaseString path;
		application->GetAppPreferencesFilePath(path);
		if (path.Strlen() == 0)
		{
			LogWarn("The game did not say where SimCity 4.cfg is, so it was not read again.");
			return false;
		}

		if (!IsFilePresent(path.ToChar()))
		{
			LogInfo("No SimCity 4.cfg at %s yet, so the game keeps the preferences it started with.", path.ToChar());
			return false;
		}

		// Find the app object behind the interface, and make sure it is the one the
		// addresses were found on before calling into it. The interface sits at a fixed
		// offset in the object (0x4492B6), so stepping back from it gives the object itself.
		uint8_t* const object = reinterpret_cast<uint8_t*>(static_cast<cISC4App*>(application)) - APP_INTERFACE_OFFSET;
		void** const virtualTable = *reinterpret_cast<void***>(object);
		if (reinterpret_cast<uint8_t*>(virtualTable) != ResolveGameAddress(APP_VIRTUAL_TABLE))
		{
			LogWarn("The game's app is not laid out as expected, so SimCity 4.cfg was not read again.");
			return false;
		}

		SC4Preferences const* const preferences = application->GetPreferences();
		if (preferences == nullptr)
		{
			LogWarn("The game has no preferences yet, so SimCity 4.cfg was not read again.");
			return false;
		}

		// Load the preferences, keep the file's own video preferences, then put the launch
		// options back over them as the game's start does. The load replaces every
		// preference with the file's, -r, -w and -f among them; reading the launch options
		// again only sets values, so doing it twice leaves nothing behind twice (0x44EED0).
		// A file the load cannot read leaves the preferences as they were (0x44BC50), and
		// the copy kept is then what the game started with, launch options and all.
		//
		// The slots hold the game's functions at their addresses in this process, and a
		// function's address fits a pointer in this 32-bit process, so they convert to the
		// function type exactly.
		reinterpret_cast<AppMethod>(virtualTable[LOAD_PREFERENCES_SLOT])(object, nullptr);
		fileVideoPreferences = preferences->videoPreferences;
		reinterpret_cast<AppMethod>(virtualTable[READ_LAUNCH_OPTIONS_SLOT])(object, nullptr);
		wasReloaded = true;

		SC4VideoPreferences const& file = fileVideoPreferences;
		SC4VideoPreferences const& video = preferences->videoPreferences;
		LogInfo("Read SimCity 4.cfg again from %s, with the launch options back on top.", path.ToChar());
		LogInfo("Video preferences: %ux%u, %s in the file; %ux%u, %s with the launch options, first-time flag %u.", file.width, file.height, (file.bFullScreen != 0) ? "fullscreen" : "windowed", video.width, video.height, (video.bFullScreen != 0) ? "fullscreen" : "windowed", video.field0_0x0);
		return true;
	}

	bool GetFileVideoPreferences(SC4VideoPreferences& video)
	{
		if (!wasReloaded)
		{
			return false;
		}

		video = fileVideoPreferences;
		return true;
	}
}
