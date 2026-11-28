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

#include "ScreenOptions.h"
#include "ColourDepth.h"
#include "LaunchOptions.h"
#include "Logger.h"
#include "PreferencesFile.h"
#include "Renderer.h"

#include <windows.h>
#include <algorithm>
#include <string.h>

namespace optionsapi
{
	//// Constants

	namespace
	{
		// The key the window mode is saved under, in the plugin's Graphics section
		constexpr char const* WINDOW_MODE_KEY = "WindowMode";

		// Each mode's name in the file, in the enum's order
		constexpr char const* WINDOW_MODE_NAMES[WINDOW_MODE_COUNT] = { "Fullscreen", "Borderless", "Windowed" };

		// No window mode saved, which leaves the preferences' own fullscreen flag to decide
		constexpr WindowMode NO_WINDOW_MODE = WINDOW_MODE_COUNT;

		// Room for a mode's name. A longer value is cut short and matches no mode.
		constexpr size_t WINDOW_MODE_TEXT_CAPACITY = 32;

		// The game's smallest stock size. Its menus are laid out for 800 by 600 and do not
		// fit a smaller screen.
		constexpr ScreenSize SMALLEST_SIZE = { 800, 600 };

		// The game's own default size (0x449070), for when Windows does not say
		constexpr ScreenSize FALLBACK_DESKTOP_SIZE = { 1024, 768 };
	}

	//// State

	namespace
	{
		// The window opens with no way to pass the plugin anything, so the saved mode lives
		// here, once per process like the preferences it adds to.
		WindowMode savedWindowMode = NO_WINDOW_MODE;

		// Whether this is a first start that took the plugin's default screen
		bool isFirstStartScreenChosen = false;
	}

	//// Private Functions

	namespace
	{
		/** Whether a comes before b: narrower first, then shorter. */
		bool IsSmallerSize(ScreenSize const& a, ScreenSize const& b)
		{
			return (a.width != b.width) ? a.width < b.width : a.height < b.height;
		}

		/** Whether two sizes are the same. */
		bool IsSameSize(ScreenSize const& a, ScreenSize const& b)
		{
			return a.width == b.width && a.height == b.height;
		}

		/** A display mode's size, or false when Windows has no such mode or it is empty. */
		bool ReadDisplayModeSize(DWORD modeIndex, ScreenSize& size)
		{
			DEVMODEW mode{};
			mode.dmSize = sizeof(mode);

			// A null device is the display the calling thread runs on, which is the game's
			if (!EnumDisplaySettingsW(nullptr, modeIndex, &mode) || mode.dmPelsWidth == 0 || mode.dmPelsHeight == 0)
			{
				return false;
			}

			size = { mode.dmPelsWidth, mode.dmPelsHeight };
			return true;
		}
	}

	//// Public API

	std::vector<ScreenSize> ListScreenSizes(void)
	{
		std::vector<ScreenSize> sizes;

		// Windows lists each size once per colour depth and refresh rate, so the sizes are
		// sorted and the repeats dropped after. Only those at the depth the game runs at
		// (ColourDepth.h) are listed, for a display that lists others too; the development
		// PC's lists 32 bits alone (2026-11-26).
		DEVMODEW mode{};
		mode.dmSize = sizeof(mode);
		for (DWORD modeIndex = 0; EnumDisplaySettingsW(nullptr, modeIndex, &mode); ++modeIndex)
		{
			bool const isListed = mode.dmBitsPerPel == COLOUR_DEPTH && mode.dmPelsWidth >= SMALLEST_SIZE.width && mode.dmPelsHeight >= SMALLEST_SIZE.height;
			if (isListed)
			{
				sizes.push_back({ mode.dmPelsWidth, mode.dmPelsHeight });
			}
		}

		std::sort(sizes.begin(), sizes.end(), IsSmallerSize);
		sizes.erase(std::unique(sizes.begin(), sizes.end(), IsSameSize), sizes.end());
		return sizes;
	}

	bool IsDisplayModeListed(ScreenSize size, uint32_t colourDepth)
	{
		DEVMODEW mode{};
		mode.dmSize = sizeof(mode);
		for (DWORD modeIndex = 0; EnumDisplaySettingsW(nullptr, modeIndex, &mode); ++modeIndex)
		{
			if (mode.dmPelsWidth == size.width && mode.dmPelsHeight == size.height && mode.dmBitsPerPel == colourDepth)
			{
				return true;
			}
		}

		return false;
	}

	ScreenSize DesktopScreenSize(void)
	{
		// The registry holds the desktop's own mode. The current mode is the game's while it
		// runs fullscreen at another size, so it is only the second choice.
		ScreenSize size{};
		if (ReadDisplayModeSize(ENUM_REGISTRY_SETTINGS, size) || ReadDisplayModeSize(ENUM_CURRENT_SETTINGS, size))
		{
			return size;
		}

		return FALLBACK_DESKTOP_SIZE;
	}

	char const* WindowModeName(WindowMode mode)
	{
		return (mode < WINDOW_MODE_COUNT) ? WINDOW_MODE_NAMES[mode] : "none";
	}

	void LoadWindowMode(void)
	{
		savedWindowMode = NO_WINDOW_MODE;

		char path[MAX_PATH];
		if (!PreferencesFilePath(path, sizeof(path)))
		{
			LogWarn("The game's user folder is unknown, so the window mode follows the game's own fullscreen setting.");
			return;
		}

		char text[WINDOW_MODE_TEXT_CAPACITY];
		GetPrivateProfileStringA(PREFERENCES_GRAPHICS_SECTION, WINDOW_MODE_KEY, "", text, static_cast<DWORD>(sizeof(text)), path);

		// Names are matched in any case, since the file is there to be edited by hand too
		for (uint32_t mode = 0; mode < WINDOW_MODE_COUNT; ++mode)
		{
			if (_stricmp(text, WINDOW_MODE_NAMES[mode]) == 0)
			{
				savedWindowMode = static_cast<WindowMode>(mode);
				return;
			}
		}
	}

	bool SaveWindowMode(void)
	{
		if (savedWindowMode == NO_WINDOW_MODE)
		{
			return true;
		}

		char path[MAX_PATH];
		if (!PreferencesFilePath(path, sizeof(path)))
		{
			return false;
		}

		return WritePrivateProfileStringA(PREFERENCES_GRAPHICS_SECTION, WINDOW_MODE_KEY, WindowModeName(savedWindowMode), path) != FALSE;
	}

	WindowMode GetWindowMode(bool isFullscreen)
	{
		// Anything that turned the preferences to a window since (the game's -w, another
		// plugin, a game without this one) knew nothing of the saved mode, so a window wins
		if (!isFullscreen)
		{
			return WINDOW_MODE_WINDOWED;
		}

		// A launch's -f, or its -r at another size than the desktop's, wins for that launch
		bool const isBorderless = savedWindowMode == WINDOW_MODE_BORDERLESS && !IsExclusiveFullscreenLaunched();
		return isBorderless ? WINDOW_MODE_BORDERLESS : WINDOW_MODE_FULLSCREEN;
	}

	void SetWindowMode(WindowMode mode)
	{
		if (mode >= WINDOW_MODE_COUNT)
		{
			return;
		}

		savedWindowMode = mode;
	}

	void ChooseFirstStartScreen(SC4VideoPreferences& video)
	{
		// The first byte of the video preferences is set until a first start has saved
		// them (0x44C4BA). Without this, a first start had no mode saved and took an
		// exclusive fullscreen at the game's default 1024x768 (0x449070), which it then
		// saved as the running screen's size (0x44C4C9), as a game without the plugin does.
		if (video.field0_0x0 == 0)
		{
			return;
		}

		LoadWindowMode();
		if (savedWindowMode != NO_WINDOW_MODE || video.bFullScreen == 0 || IsExclusiveFullscreenLaunched())
		{
			return;
		}

		SetWindowMode(DEFAULT_WINDOW_MODE);
		if (!SaveWindowMode())
		{
			LogWarn("The first start's window mode could not be saved, so the game starts fullscreen.");
			return;
		}

		isFirstStartScreenChosen = true;

		// The renderer is not known yet, and the game's DirectX 7 closes at a screen past
		// its limit, so a larger desktop waits for FinishFirstStartScreen. Renderers make a
		// borderless window only at the desktop's size, so until then it has a frame.
		ScreenSize const desktop = DesktopScreenSize();
		bool const isDesktopSafe = desktop.width <= DIRECTX7_LARGEST_SIDE && desktop.height <= DIRECTX7_LARGEST_SIDE;
		if (isDesktopSafe)
		{
			video.width = desktop.width;
			video.height = desktop.height;
		}

		LogInfo("First start: the window mode is %s, at %ux%u.", WindowModeName(DEFAULT_WINDOW_MODE), video.width, video.height);
	}

	void AdoptDesktopWindowAsBorderless(SC4VideoPreferences& video)
	{
		// A first start keeps the screen ChooseFirstStartScreen gave it, and with -r, -f or
		// -w the preferences hold the launch's screen, not the saved one. A save then puts
		// the file's own fullscreen flag back (LaunchOptions.h), so the change would not last
		// either; a later start without them takes it.
		if (video.field0_0x0 != 0 || video.bFullScreen != 0 || HasScreenLaunchOption())
		{
			return;
		}

		// The graphic system starts a window larger than the desktop fullscreen anyway
		// (0x990880), so at least the desktop's size means exactly that size
		ScreenSize const desktop = DesktopScreenSize();
		if (video.width < desktop.width || video.height < desktop.height)
		{
			return;
		}

		// Windowed saved by the player in Graphic Options stays a window. Borderless saved
		// with a window in the cfg means a game without the plugin, or sc4-graphics-options,
		// saved over it since, and stays Borderless.
		LoadWindowMode();
		if (savedWindowMode != NO_WINDOW_MODE && savedWindowMode != WINDOW_MODE_BORDERLESS)
		{
			return;
		}

		// The game saves the fullscreen flag at its next save, which keeps it Borderless
		// together with the mode saved here
		video.bFullScreen = 1;
		video.width = desktop.width;
		video.height = desktop.height;
		SetWindowMode(WINDOW_MODE_BORDERLESS);
		if (!SaveWindowMode())
		{
			LogWarn("The window mode could not be saved, so Borderless only lasts while SimCity 4.cfg says fullscreen.");
		}

		LogInfo("SimCity 4.cfg holds a window at the desktop's %ux%u, as sc4-graphics-options saves its borderless mode, so the window mode is Borderless.", desktop.width, desktop.height);
	}

	bool FinishFirstStartScreen(SC4VideoPreferences& video)
	{
		if (!isFirstStartScreenChosen)
		{
			return false;
		}

		// A renderer that cannot start at the desktop's size is left to
		// KeepSupportedScreenSize (Renderer.h)
		ScreenSize const desktop = DesktopScreenSize();
		bool const isDesktopSize = video.width == desktop.width && video.height == desktop.height;
		if (isDesktopSize || !IsScreenSizeSupported(desktop))
		{
			return false;
		}

		video.width = desktop.width;
		video.height = desktop.height;
		LogInfo("First start: the screen is the desktop's %ux%u.", desktop.width, desktop.height);
		return true;
	}
}
