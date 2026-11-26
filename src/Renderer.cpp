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

#include "Renderer.h"
#include "GamePatch.h"
#include "GraphicSystem.h"
#include "Logger.h"
#include "SC4Version.h"

#include <cIGZFrameWork.h>
#include <cIGZUnknown.h>
#include <cRZAutoRefCount.h>
#include <cRZCOMDllDirector.h>

#include <windows.h>

#include <stdint.h>
#include <string.h>

namespace optionsapi
{
	//// Constants

	namespace
	{
		// The version the address below was found in
		constexpr uint16_t SUPPORTED_GAME_VERSION = 641;

		// The virtual table of the game's DirectX 7 driver, as the graphic system holds it.
		// Its factory (0x886700) hands out the object at +0xC, which is also what the object
		// gives for cIGZGDriver (0x882A47), and its constructor (0x885F90) puts this table
		// there. A plugin's driver in the same slot, or the game's DirectX 7 that scvk hands
		// the slot to, is told apart by this alone.
		constexpr uintptr_t DIRECTX7_DRIVER_TABLE = 0x00AC4660;

		// What a DirectX wrapper puts beside the game's executable. Windows looks there for
		// a DLL before its own folders, and ddraw.dll is not one it always takes from them.
		constexpr char const* DIRECTX_WRAPPER_FILE = "ddraw.dll";

		// The size to fall back to when the display lists none the renderer starts at: the
		// game's own default
		constexpr ScreenSize FALLBACK_SCREEN_SIZE = { 1024, 768 };
	}

	//// State

	namespace
	{
		// The renderer stays the same while the game runs, so the answer is worked out once
		// the graphic system has a driver
		bool isLimitKnown = false;
		bool isLimited = false;

		// Whether a wrapper sits beside the game, looked for once, since the game has loaded
		// it or not by the time anything asks
		bool isWrapperKnown = false;
		bool hasWrapper = false;
	}

	//// Private Functions

	namespace
	{
		/** Whether a driver is the game's own DirectX 7 one. */
		bool IsGameDirectX7Driver(cIGZUnknown* driver)
		{
			if (GetGameVersion() != SUPPORTED_GAME_VERSION)
			{
				return false;
			}

			// The object's first field is its virtual table, read as an address
			uintptr_t table = 0;
			return ReadGameMemory(driver, table) && table == reinterpret_cast<uintptr_t>(ResolveGameAddress(DIRECTX7_DRIVER_TABLE));
		}

		/** Whether a DirectX wrapper's ddraw.dll sits beside the game's executable. */
		bool FindDirectXWrapper(void)
		{
			char path[MAX_PATH];
			DWORD const length = GetModuleFileNameA(nullptr, path, MAX_PATH);
			if (length == 0 || length >= MAX_PATH)
			{
				return false;
			}

			// Swap the executable's name for the wrapper's, keeping its folder
			char* const lastSeparator = strrchr(path, '\\');
			if (lastSeparator == nullptr)
			{
				return false;
			}

			lastSeparator[1] = '\0';
			if (strlen(path) + strlen(DIRECTX_WRAPPER_FILE) >= sizeof(path))
			{
				return false;
			}

			strcat(path, DIRECTX_WRAPPER_FILE);
			DWORD const attributes = GetFileAttributesA(path);
			return attributes != INVALID_FILE_ATTRIBUTES && (attributes & FILE_ATTRIBUTE_DIRECTORY) == 0;
		}

		/** FindDirectXWrapper's answer, looked for once. */
		bool HasDirectXWrapper(void)
		{
			if (!isWrapperKnown)
			{
				isWrapperKnown = true;
				hasWrapper = FindDirectXWrapper();
			}

			return hasWrapper;
		}

		/** Whether a size is within the game's DirectX 7 limit on both sides. */
		bool FitsDirectX7(ScreenSize size)
		{
			return size.width <= DIRECTX7_LARGEST_SIDE && size.height <= DIRECTX7_LARGEST_SIDE;
		}

		/** Whether a has fewer pixels than b. */
		bool HasFewerPixels(ScreenSize a, ScreenSize b)
		{
			// In 64 bits, since the sides come from Windows and their product is not checked
			return static_cast<uint64_t>(a.width) * a.height < static_cast<uint64_t>(b.width) * b.height;
		}

		/** Whether two sizes have the same shape, so one shows the other's picture unstretched. */
		bool IsSameShape(ScreenSize a, ScreenSize b)
		{
			return static_cast<uint64_t>(a.width) * b.height == static_cast<uint64_t>(b.width) * a.height;
		}
	}

	//// Public API

	cIGZUnknown* GetRunningDriver(void)
	{
		cRZAutoRefCount<cIGZGraphicSystem2Drivers> graphicSystem;
		if (!RZGetFrameWork()->GetSystemService(GRAPHIC_SYSTEM_SERVICE_ID, GZIID_cIGZGraphicSystem2, graphicSystem.AsPPVoid()))
		{
			return nullptr;
		}

		// The graphic system keeps its driver for as long as the game runs, so the pointer
		// outlives the reference let go here
		return graphicSystem->GetGDriver();
	}

	void LogRunningDriver(void)
	{
		cIGZUnknown* const driver = GetRunningDriver();
		uintptr_t table = 0;
		if (driver == nullptr || !ReadGameMemory(driver, table))
		{
			LogInfo("The graphic system has no driver, so the renderer drawing is unknown.");
			return;
		}

		// An object starts with its virtual table, which lives in the module that made the
		// class, so the module holding that address is the driver's. The flags take the
		// address as a name, which is what the cast hands over.
		HMODULE module = nullptr;
		char path[MAX_PATH] = "an unknown module";
		if (GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT, reinterpret_cast<LPCSTR>(table), &module))
		{
			GetModuleFileNameA(module, path, MAX_PATH);
		}

		char const* const lastSeparator = strrchr(path, '\\');
		LogInfo("The game draws with a driver from %s%s.", (lastSeparator != nullptr) ? lastSeparator + 1 : path, IsGameDirectX7Driver(driver) ? ", its own DirectX 7" : "");
	}

	bool IsScreenSizeLimited(void)
	{
		if (isLimitKnown)
		{
			return isLimited;
		}

		// Nothing is known of the renderer before the graphic system has a driver, so the
		// answer waits for it rather than being kept
		cIGZUnknown* const driver = GetRunningDriver();
		if (driver == nullptr)
		{
			return false;
		}

		bool const isGameDirectX7 = IsGameDirectX7Driver(driver);
		bool const isWrapped = isGameDirectX7 && HasDirectXWrapper();
		isLimited = isGameDirectX7 && !isWrapped;
		isLimitKnown = true;

		if (isLimited)
		{
			LogInfo("The game's DirectX 7 draws, with no DirectX wrapper beside SimCity 4.exe, so it starts at screens up to %u on each side.", DIRECTX7_LARGEST_SIDE);
		}
		else if (isWrapped)
		{
			LogInfo("The game's DirectX 7 draws through the DirectX wrapper beside SimCity 4.exe, so it starts at every screen size.");
		}

		return isLimited;
	}

	bool IsScreenSizeSupported(ScreenSize size)
	{
		return !IsScreenSizeLimited() || FitsDirectX7(size);
	}

	bool CanRendererStartAt(OptionsAPIRenderer renderer, ScreenSize size)
	{
		switch (renderer)
		{
		case OptionsAPIRenderer::LegacyHardware:
			return HasDirectXWrapper() || FitsDirectX7(size);

		case OptionsAPIRenderer::None:
			return IsScreenSizeSupported(size);

		default:
			return true;
		}
	}

	ScreenSize LargestScreenSizeFor(OptionsAPIRenderer renderer)
	{
		// The largest of the desktop's shape, and the largest of any shape in case the
		// display offers none of that shape small enough
		ScreenSize const desktop = DesktopScreenSize();
		ScreenSize largest{};
		ScreenSize largestOfShape{};
		for (ScreenSize const& size : ListScreenSizes())
		{
			if (!CanRendererStartAt(renderer, size))
			{
				continue;
			}

			if (HasFewerPixels(largest, size))
			{
				largest = size;
			}

			if (IsSameShape(size, desktop) && HasFewerPixels(largestOfShape, size))
			{
				largestOfShape = size;
			}
		}

		if (largestOfShape.width != 0)
		{
			return largestOfShape;
		}

		return (largest.width != 0) ? largest : FALLBACK_SCREEN_SIZE;
	}

	bool KeepSupportedScreenSize(SC4VideoPreferences& video, OptionsAPIRenderer renderer)
	{
		// A borderless window covers the desktop, whatever size is saved with it
		LoadWindowMode();
		bool const isBorderless = GetWindowMode(video.bFullScreen != 0) == WINDOW_MODE_BORDERLESS;
		ScreenSize const savedSize = isBorderless ? DesktopScreenSize() : ScreenSize{ video.width, video.height };
		if (CanRendererStartAt(renderer, savedSize))
		{
			return false;
		}

		ScreenSize const size = LargestScreenSizeFor(renderer);
		LogWarn("The game's DirectX 7 cannot start at the saved %ux%u%s without a DirectX wrapper, so it starts at %ux%u fullscreen.", savedSize.width, savedSize.height, isBorderless ? " borderless" : "", size.width, size.height);
		video.width = size.width;
		video.height = size.height;

		// Fullscreen at that size, since borderless would cover the desktop again
		if (isBorderless)
		{
			SetWindowMode(WINDOW_MODE_FULLSCREEN);
			if (!SaveWindowMode())
			{
				LogWarn("The window mode could not be saved, so the next start may be borderless again.");
			}
		}

		return true;
	}
}
