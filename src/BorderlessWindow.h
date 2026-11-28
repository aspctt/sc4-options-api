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

/**
 * A borderless window for the renderers that make none from the player's choice: the
 * game's own Legacy Hardware and Software, and scd3d11.
 *
 * The game's know two screens: fullscreen, which takes the display's mode for itself, and
 * a window with a frame. scd3d11 has a borderless mode of its own, but only from its own
 * settings, and makes an exclusive fullscreen for the plugin's Borderless, which goes
 * black on alt-tab. scvk reads the plugin's window mode and makes its own borderless
 * window, so it is left alone. For Borderless the plugin asks the graphic system for a
 * window at the main monitor's size, and as the renderer makes it, turns it into a popup
 * covering that monitor, held there against the game moving it. The preferences keep
 * saying fullscreen, as they do for every renderer's Borderless (ScreenOptions.h), so
 * SimCity 4.cfg and the Graphic Options window are unchanged.
 *
 * DirectX 7 makes its window with a frame, then sizes it to the frame's outer size and
 * centres it in the work area (0x888F50, 0x98B8E0). Software turns a window too large for
 * the screen with its frame into a popup itself (0x8E17C7), but is centred the same way.
 * scd3d11 makes a framed window at the size asked for and presents into it as a window,
 * switching no display mode, and the graphic system centres it too.
 */
namespace optionsapi
{
	//// Public API

	/**
	 * Starts the game in a borderless window when this start asks for Legacy Hardware,
	 * Software or DirectX 11 and the window mode is Borderless. Call once, in
	 * PreFrameWorkInit, once every plugin is loaded and the renderer was asked for
	 * (RendererChoice.h), and before the graphic system starts. Returns whether it will.
	 */
	bool InstallBorderlessWindow(SC4VideoPreferences const& video);

	/**
	 * Stops turning the game's windows borderless, once the renderer has made its own, which
	 * stays borderless and held in place. Call once the game is up, in PostAppInit. Calling
	 * it again changes nothing.
	 */
	void FinishBorderlessWindow(void);

	/**
	 * Finishes as above and lets go of the window, which keeps its shape. Call as the game
	 * shuts down, in PreAppShutdown. Calling it again changes nothing.
	 */
	void UninstallBorderlessWindow(void);
}
