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

#include "ColourDepth.h"
#include "GamePatch.h"
#include "Logger.h"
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

#include <stdio.h>

namespace optionsapi
{
	//// Constants

	namespace
	{
		// The version the address below was found in
		constexpr uint16_t SUPPORTED_GAME_VERSION = 641;

		// The DirectX 7 driver's context setup (0x8876C0) pushes the depth for the display
		// mode as a constant, push 16, among the arguments of its context's creation
		// (0x88C5F0). The context keeps it and hands it to IDirectDraw7::SetDisplayMode,
		// only when it is fullscreen (0x88BFC0); a window takes the desktop's depth. So the
		// push's value becomes 32.
		constexpr uintptr_t DIRECTX7_DISPLAY_DEPTH_PUSH = 0x00887737;
		constexpr uint8_t PUSH_BYTE = 0x6A;
		constexpr uint8_t DIRECTX7_ORIGINAL_DEPTH = 16;

		// The game's launch option for its screen, -rWIDTHxHEIGHTxDEPTH, and the way it reads
		// the value (0x44F1C6): its own switch letter, then three numbers, of which the depth
		// may be left out
		constexpr char SCREEN_SWITCH = 'r';
		constexpr char const* SCREEN_SWITCH_FORMAT = "%ux%ux%u";
		constexpr int SCREEN_SWITCH_VALUE_COUNT = 3;

		// The one depth other than 32 a launch may keep: the game's other one
		constexpr uint32_t LAUNCH_COLOUR_DEPTH = 16;
	}

	//// State

	namespace
	{
		uint32_t colourDepth = COLOUR_DEPTH;
		GamePatch directX7DepthPatch;
		bool isPatchWritten = false;
	}

	//// Private Functions

	namespace
	{
		/** Whether the game was started with -r asking for 16-bit colour. */
		bool IsSixteenBitsLaunched(void)
		{
			cIGZCmdLine* const commandLine = RZGetFrameWork()->CommandLine();
			cRZBaseString value;
			if (commandLine == nullptr || !commandLine->IsSwitchPresent(SCREEN_SWITCH, value, true))
			{
				return false;
			}

			// Read as the game reads it, so -r1920x1080x16 and nothing else counts. A value
			// it would not take whole, such as -r1920x1080 or -rx16, asks for no depth.
			unsigned int width = 0;
			unsigned int height = 0;
			unsigned int depth = 0;
			return sscanf(value.ToChar(), SCREEN_SWITCH_FORMAT, &width, &height, &depth) == SCREEN_SWITCH_VALUE_COUNT && depth == LAUNCH_COLOUR_DEPTH;
		}

		/** The video preferences the game loaded, or null before its app is up. */
		SC4VideoPreferences* GetLoadedVideoPreferences(void)
		{
			cIGZApp* const gzApplication = RZGetFrameWork()->Application();
			cRZAutoRefCount<cISC4App> application;
			if (gzApplication == nullptr || !gzApplication->QueryInterface(GZIID_cISC4App, application.AsPPVoid()))
			{
				return nullptr;
			}

			// The preferences live in the app object, which outlives the reference let go here
			SC4Preferences* const preferences = application->GetPreferences();
			return (preferences != nullptr) ? &preferences->videoPreferences : nullptr;
		}

		/**
		 * Warns when a 16-bit fullscreen start asks for a mode Windows does not list. The
		 * game's fullscreen needs the exact size and depth among its renderer's modes
		 * (0x98E1F0), and otherwise steps the size down until the start fails (0x98E290),
		 * closing the game before any window shows. The software driver lists only the
		 * desktop's depth, and the DirectX 7 driver what DirectDraw lists, so neither has a
		 * 16-bit mode that Windows does not offer. A window takes the desktop's depth, so
		 * 16 bits ask nothing of it.
		 */
		void WarnOfMissingSixteenBitMode(SC4VideoPreferences const& video)
		{
			if (video.bFullScreen == 0 || IsDisplayModeListed({ video.width, video.height }, LAUNCH_COLOUR_DEPTH))
			{
				return;
			}

			LogWarn("Windows lists no 16-bit mode at %ux%u, so the game's DirectX 7 and Software renderers may not start fullscreen and close without a message. Leave the depth out of -r, or add -w, to start.", video.width, video.height);
		}

		/** Makes the DirectX 7 driver's fullscreen display mode 32-bit. */
		bool PatchDirectX7Depth(void)
		{
			if (isPatchWritten)
			{
				return true;
			}

			uint16_t const gameVersion = GetGameVersion();
			if (gameVersion != SUPPORTED_GAME_VERSION)
			{
				LogWarn("DirectX 7 fullscreen left at 16-bit colour: its driver is only known in version %u, not %u.", SUPPORTED_GAME_VERSION, gameVersion);
				return false;
			}

			// The push's opcode is checked with its value, so a byte that only happens to be 16
			// is never changed, and one another plugin changed first leaves the patch out.
			// sc4-graphics-options patches the same value, but only from its PreFrameWorkInit,
			// which GraphicsOptionsGuard keeps from running. The push takes a single byte,
			// which 32 fits.
			directX7DepthPatch = GamePatch::Bytes(DIRECTX7_DISPLAY_DEPTH_PUSH, { PUSH_BYTE, DIRECTX7_ORIGINAL_DEPTH }, { PUSH_BYTE, static_cast<uint8_t>(COLOUR_DEPTH) });
			if (!directX7DepthPatch.IsOriginal())
			{
				LogWarn("DirectX 7 fullscreen left as it is: something else already changed its colour depth at 0x%08lX.", directX7DepthPatch.GameAddress());
				return false;
			}

			if (!directX7DepthPatch.Write())
			{
				LogWarn("DirectX 7 fullscreen left at 16-bit colour: its driver could not be changed at 0x%08lX.", directX7DepthPatch.GameAddress());
				return false;
			}

			isPatchWritten = true;
			return true;
		}
	}

	//// Public API

	uint32_t GetColourDepth(void)
	{
		return colourDepth;
	}

	void KeepColourDepth(SC4VideoPreferences& video)
	{
		if (video.bitDepth == colourDepth)
		{
			return;
		}

		LogInfo("The colour depth goes from %u to %u bits.", video.bitDepth, colourDepth);
		video.bitDepth = colourDepth;
	}

	bool InstallColourDepth(void)
	{
		// Only for this start: the saves keep 32 bits over the depth -r set (LaunchOptions.h),
		// and a 16 that the stock menu saved goes back to 32 here
		colourDepth = IsSixteenBitsLaunched() ? LAUNCH_COLOUR_DEPTH : COLOUR_DEPTH;
		if (colourDepth == LAUNCH_COLOUR_DEPTH)
		{
			LogInfo("-r asks for 16-bit colour, so this start keeps it.");
		}

		// Both run, so a failed patch still leaves the preferences at their depth
		SC4VideoPreferences* const video = GetLoadedVideoPreferences();
		if (video == nullptr)
		{
			LogWarn("The game's preferences are not up yet, so the colour depth was left as SimCity 4.cfg has it.");
		}
		else
		{
			KeepColourDepth(*video);
			if (colourDepth == LAUNCH_COLOUR_DEPTH)
			{
				WarnOfMissingSixteenBitMode(*video);
			}
		}

		// The DirectX 7 driver already makes a 16-bit fullscreen, so a 16-bit start needs no
		// patch
		bool const isPatched = colourDepth != COLOUR_DEPTH || PatchDirectX7Depth();
		return video != nullptr && isPatched;
	}
}
