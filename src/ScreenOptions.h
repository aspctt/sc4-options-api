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

#include <SC4VideoPreferences.h>

#include <stdint.h>
#include <vector>

/**
 * The screen sizes the Graphic Options window offers and the window mode it saves.
 *
 * The size and whether the game runs fullscreen live in the video preferences, which the
 * game reads at its next start (0x44CE40). SimCity 4.cfg has no room for a borderless
 * window, so that one is kept as fullscreen at the screen's own size, which is what a
 * game without this plugin falls back to, and the choice itself goes in SC4OptionsAPI
 * Preferences.ini. It only counts while the preferences still say fullscreen.
 */
namespace optionsapi
{
	//// Types

	/** A screen size in pixels. */
	struct ScreenSize
	{
		uint32_t width;
		uint32_t height;
	};

	/** How the game's window covers the screen, in the order the window lists them. */
	enum WindowMode : uint32_t
	{
		WINDOW_MODE_FULLSCREEN,
		WINDOW_MODE_BORDERLESS,
		WINDOW_MODE_WINDOWED,
		WINDOW_MODE_COUNT,
	};

	//// Constants

	// The plugin's default: the whole screen, without taking the display away from Windows
	constexpr WindowMode DEFAULT_WINDOW_MODE = WINDOW_MODE_BORDERLESS;

	//// Public API

	/**
	 * Every size the main display offers at 32-bit colour, from 800x600 up, each once and
	 * smallest first. Empty when Windows lists none.
	 */
	std::vector<ScreenSize> ListScreenSizes(void);

	/** Whether Windows lists a mode of that size and colour depth for the main display. */
	bool IsDisplayModeListed(ScreenSize size, uint32_t colourDepth);

	/** The main display's desktop size, also while the game has it at another size. */
	ScreenSize DesktopScreenSize(void);

	/** The window mode's name, as it is saved and logged. */
	char const* WindowModeName(WindowMode mode);

	/** Reads the saved window mode. A missing file or an unknown name leaves none saved. */
	void LoadWindowMode(void);

	/**
	 * Writes the window mode set since loading. Returns false when the game's folder is
	 * unknown or the file could not be written.
	 */
	bool SaveWindowMode(void);

	/**
	 * The window mode while the video preferences say fullscreen or not. A window is a
	 * window whatever was saved; fullscreen is borderless when that was saved, unless the
	 * launch options ask for an exclusive one (LaunchOptions.h).
	 */
	WindowMode GetWindowMode(bool isFullscreen);

	/** Remembers the window mode until SaveWindowMode writes it. */
	void SetWindowMode(WindowMode mode);

	/**
	 * Gives a first start the plugin's default screen, as Default Settings would choose
	 * it: Borderless, saved at once, and the desktop's size when every renderer starts at
	 * it. Leaves the screen alone when a mode is already saved or the launch options ask
	 * for a window or an exclusive fullscreen. Call once the launch options are known
	 * (LaunchOptions.h) and before the game asks for its screen.
	 */
	void ChooseFirstStartScreen(SC4VideoPreferences& video);

	/**
	 * Takes a saved window at the desktop's size for Borderless, the way sc4-graphics-options
	 * saves its borderless mode in SimCity 4.cfg. A frame cannot fit around a window that
	 * large, so it was never a window to keep. Only when no other mode is saved and the
	 * launch options do not choose the screen; the preferences say fullscreen from then on,
	 * as for every Borderless. Call where ChooseFirstStartScreen is called, after it.
	 */
	void AdoptDesktopWindowAsBorderless(SC4VideoPreferences& video);

	/**
	 * Gives a first start the desktop's size once the renderer is known, when it starts
	 * at it and the desktop was too large to ask for before. Returns whether the size
	 * changed, which then still has to be saved.
	 */
	bool FinishFirstStartScreen(SC4VideoPreferences& video);
}
