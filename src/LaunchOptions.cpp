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

#include "LaunchOptions.h"
#include "ColourDepth.h"
#include "GamePatch.h"
#include "Logger.h"
#include "PreferencesReload.h"
#include "RendererChoice.h"
#include "SC4Version.h"
#include "ScreenOptions.h"

#include <cIGZApp.h>
#include <cIGZCmdLine.h>
#include <cIGZFrameWork.h>
#include <cISC4App.h>
#include <cRZAutoRefCount.h>
#include <cRZBaseString.h>
#include <cRZCOMDllDirector.h>
#include <SC4Preferences.h>

#include <stdint.h>

namespace optionsapi
{
	//// Types

	namespace
	{
		// The game's SavePreferences, a __thiscall on its cISC4App interface with no
		// arguments. A __fastcall function with an unused second register receives the
		// interface the same way.
		using SavePreferencesFunction = bool (__fastcall*)(cISC4App* application, void* edx);
	}

	//// Constants

	namespace
	{
		// The version the addresses below were found in
		constexpr uint16_t SUPPORTED_GAME_VERSION = 641;

		// SavePreferences (0x44BDB0) writes the whole preferences block to SimCity 4.cfg. It
		// is slot 17 of the app's cISC4App interface table (0xA86AF0), and nothing calls it
		// directly: that slot is the only place its address is found, so every save, the
		// first start's (0x44C52C) among them, goes through it.
		constexpr uintptr_t SAVE_PREFERENCES_SLOT = 0x00A86B34;
		constexpr uintptr_t GAME_SAVE_PREFERENCES = 0x0044BDB0;

		// The launch options, read the way the game reads them (0x44EED0): -r by its letter
		// with a value, -f and -w by name with no value, where -w is read last and wins, and
		// -d by name with the renderer's as its value. MSVC lays out a class's overloads of
		// one name together and in reverse, so the slots the game calls (+0x28, +0x2C and
		// +0x20) are the cIGZCmdLine methods called here.
		constexpr char SCREEN_SWITCH = 'r';
		constexpr char const* FULLSCREEN_SWITCH = "f";
		constexpr char const* WINDOW_SWITCH = "w";
		constexpr char const* DRIVER_SWITCH = "d";
	}

	//// State

	namespace
	{
		// SimCity 4.cfg's own video preferences, before the launch options went on top
		SC4VideoPreferences fileVideo{};

		// Which options this launch has. They are read once, since the command line does
		// not change while the game runs.
		bool hasScreenSwitch = false;
		bool hasFullscreenSwitch = false;
		bool hasWindowSwitch = false;
		bool hasDriverSwitch = false;
		bool areSwitchesRead = false;

		// Set once the player chose a screen in Graphic Options, which then is saved
		bool wasScreenChosen = false;

		GamePatch savePreferencesPatch;
		bool isInstallDone = false;
		bool isEverySaveKept = false;
	}

	//// Private Functions

	namespace
	{
		/** Reads which screen and renderer options the game was launched with. */
		void ReadSwitches(void)
		{
			if (areSwitchesRead)
			{
				return;
			}

			areSwitchesRead = true;
			cIGZCmdLine* const commandLine = RZGetFrameWork()->CommandLine();
			if (commandLine == nullptr)
			{
				return;
			}

			cRZBaseString screenValue;
			cRZBaseString driverValue;
			hasScreenSwitch = commandLine->IsSwitchPresent(SCREEN_SWITCH, screenValue, true);
			hasFullscreenSwitch = commandLine->GetIndexOfSwitch(cRZBaseString(FULLSCREEN_SWITCH), 0) >= 0;
			hasWindowSwitch = commandLine->GetIndexOfSwitch(cRZBaseString(WINDOW_SWITCH), 0) >= 0;
			hasDriverSwitch = commandLine->IsSwitchPresent(cRZBaseString(DRIVER_SWITCH), driverValue, true);
		}

		/** The video preferences the game loaded, or null before its app is up. */
		SC4VideoPreferences const* GetLoadedVideoPreferences(void)
		{
			cIGZApp* const gzApplication = RZGetFrameWork()->Application();
			cRZAutoRefCount<cISC4App> application;
			if (gzApplication == nullptr || !gzApplication->QueryInterface(GZIID_cISC4App, application.AsPPVoid()))
			{
				return nullptr;
			}

			// The preferences live in the app object, which outlives the reference let go here
			SC4Preferences const* const preferences = application->GetPreferences();
			return (preferences != nullptr) ? &preferences->videoPreferences : nullptr;
		}

		/** Puts SimCity 4.cfg's own values back over those this launch's options set. */
		void PutFileValues(SC4VideoPreferences& video)
		{
			// The screen, until the player chose one. A -r that the game could not read
			// changed nothing, and putting the file's size back then changes nothing either.
			if (!wasScreenChosen)
			{
				if (hasScreenSwitch)
				{
					video.width = fileVideo.width;
					video.height = fileVideo.height;
				}

				if (hasFullscreenSwitch || hasWindowSwitch)
				{
					video.bFullScreen = fileVideo.bFullScreen;
				}
			}

			// The saved depth is 32 whatever the file held (ColourDepth.h), and only -r sets
			// another. The window does not choose the depth, so a screen chosen there leaves
			// it as the file has it.
			if (hasScreenSwitch)
			{
				video.bitDepth = COLOUR_DEPTH;
			}

			// The renderer is the plugin's own choice (RendererChoice.h), the one the next
			// start asks for, which the window may have changed since the file was read
			if (hasDriverSwitch)
			{
				OptionsAPIRenderer const chosen = GetChosenRenderer();
				video.driverType = (chosen != OptionsAPIRenderer::None) ? RendererDriverType(chosen) : fileVideo.driverType;
			}
		}

		/** Saves SimCity 4.cfg with its own values for the launch options, then puts them back. */
		bool __fastcall OnSavePreferences(cISC4App* application, void* edx)
		{
			// The game's own function at its address in this process. A function's address
			// fits a pointer in this 32-bit process, so it converts to the function type
			// exactly.
			SavePreferencesFunction const save = reinterpret_cast<SavePreferencesFunction>(ResolveGameAddress(GAME_SAVE_PREFERENCES));
			SC4Preferences* const preferences = application->GetPreferences();
			if (preferences == nullptr)
			{
				return save(application, edx);
			}

			// The game goes on with the launch's values once the file is written. The save
			// only writes the block and its own fields outside the video preferences
			// (0x44BDB0), so the whole video part goes back as it was.
			SC4VideoPreferences& video = preferences->videoPreferences;
			SC4VideoPreferences const launched = video;
			PutFileValues(video);

			bool const isChanged = video.width != launched.width || video.height != launched.height || video.bitDepth != launched.bitDepth || video.bFullScreen != launched.bFullScreen || video.driverType != launched.driverType;
			if (isChanged)
			{
				LogInfo("Saving SimCity 4.cfg with its own %ux%u, %u-bit, %s, renderer %u, over this launch's %ux%u, %u-bit, %s, renderer %u.", video.width, video.height, video.bitDepth, (video.bFullScreen != 0) ? "fullscreen" : "windowed", video.driverType, launched.width, launched.height, launched.bitDepth, (launched.bFullScreen != 0) ? "fullscreen" : "windowed", launched.driverType);
			}

			// The game's own result is whatever its last Release left in eax (0x44BDB0), so
			// it is only handed on, as the caller would have had it
			bool const isSaved = save(application, edx);
			video = launched;
			return isSaved;
		}
	}

	//// Public API

	bool InstallLaunchOptions(void)
	{
		if (isInstallDone)
		{
			return isEverySaveKept;
		}

		isInstallDone = true;
		ReadSwitches();
		if (!hasScreenSwitch && !hasFullscreenSwitch && !hasWindowSwitch && !hasDriverSwitch)
		{
			isEverySaveKept = true;
			return true;
		}

		LogInfo("Launch options for this start only:%s%s%s%s.", hasScreenSwitch ? " -r" : "", hasFullscreenSwitch ? " -f" : "", hasWindowSwitch ? " -w" : "", hasDriverSwitch ? " -d" : "");

		// Without a file there is nothing of the player's to keep: a first start saves what
		// it starts with (0x44C52C), as the game does without this plugin
		if (!GetFileVideoPreferences(fileVideo))
		{
			LogInfo("No SimCity 4.cfg was read, so this start saves the screen and renderer the launch options asked for.");
			return false;
		}

		uint16_t const gameVersion = GetGameVersion();
		if (gameVersion != SUPPORTED_GAME_VERSION)
		{
			LogWarn("The launch options will be saved as the game's own: its saving is only known in version %u, not %u.", SUPPORTED_GAME_VERSION, gameVersion);
			return false;
		}

		savePreferencesPatch = GamePatch::Pointer(SAVE_PREFERENCES_SLOT, GAME_SAVE_PREFERENCES, &OnSavePreferences);
		if (!savePreferencesPatch.IsOriginal())
		{
			LogWarn("The launch options will be saved as the game's own: something else already replaced its saving at 0x%08lX.", savePreferencesPatch.GameAddress());
			return false;
		}

		if (!savePreferencesPatch.Write())
		{
			LogWarn("The launch options will be saved as the game's own: its saving could not be changed at 0x%08lX.", savePreferencesPatch.GameAddress());
			return false;
		}

		isEverySaveKept = true;
		return true;
	}

	bool IsExclusiveFullscreenLaunched(void)
	{
		if (wasScreenChosen)
		{
			return false;
		}

		if (hasFullscreenSwitch)
		{
			return true;
		}

		SC4VideoPreferences const* const video = GetLoadedVideoPreferences();
		if (!hasScreenSwitch || video == nullptr)
		{
			return false;
		}

		// The size the game runs at, which -r set, against the one a borderless window covers
		ScreenSize const desktop = DesktopScreenSize();
		return video->width != desktop.width || video->height != desktop.height;
	}

	void KeepChosenScreen(void)
	{
		if (wasScreenChosen)
		{
			return;
		}

		wasScreenChosen = true;
		if (hasScreenSwitch || hasFullscreenSwitch || hasWindowSwitch)
		{
			LogInfo("The screen chosen in Graphic Options is saved from now on, over the launch options'.");
		}
	}

	bool HasDriverLaunchOption(void)
	{
		// Renderers may ask before the plugin's own start has read them
		ReadSwitches();
		return hasDriverSwitch;
	}

	bool HasScreenLaunchOption(void)
	{
		ReadSwitches();
		return hasScreenSwitch || hasFullscreenSwitch || hasWindowSwitch;
	}
}
