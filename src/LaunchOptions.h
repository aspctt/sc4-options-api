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

/**
 * The game's screen and renderer launch options, for one launch only.
 *
 * -r, -f and -w write the size, colour depth and fullscreen flag into the preferences
 * (0x44EED0), and the screen setup writes the renderer -d started (0x44D029), so the
 * game's SavePreferences (0x44BDB0), which writes the whole block to SimCity 4.cfg, used
 * to save them as the player's own. They still win for the launch they were given to;
 * every save puts back the values SimCity 4.cfg had before them, unless the player chose
 * another screen in Graphic Options since.
 *
 * A first start has no SimCity 4.cfg to put back, so it saves what the launch asked for,
 * as the game does without this plugin.
 */
namespace optionsapi
{
	//// Public API

	/**
	 * Reads which of the options this launch has and makes the game's saves keep SimCity
	 * 4.cfg's own values for them. Must run in OnStart, after ReloadPreferences and before
	 * anything else changes the preferences. Returns false when a save could still keep a
	 * launch option, and true when there is nothing to keep or every save keeps the file's.
	 */
	bool InstallLaunchOptions(void);

	/**
	 * Whether this launch makes a fullscreen exclusive, over a saved borderless one: -f
	 * asks for it, and -r at a size other than the desktop's asks for a display mode that
	 * a borderless window could not have. Until the player chooses a screen.
	 */
	bool IsExclusiveFullscreenLaunched(void);

	/**
	 * Lets the screen chosen in Graphic Options be saved and shown, over the one the
	 * launch options set. The colour depth stays the file's, since the window does not
	 * choose it.
	 */
	void KeepChosenScreen(void);

	/** Whether this launch has -d, which chooses the renderer for it alone. */
	bool HasDriverLaunchOption(void);

	/** Whether this launch has -r, -f or -w, which choose the screen for it alone. */
	bool HasScreenLaunchOption(void);
}
