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

#include "ScreenOptions.h"

#include <stdint.h>

class cIGZWinMgr;

/**
 * The screen size and window mode, changed while the game runs, and the renderer's part in
 * it (include/OptionsAPIScreen.h).
 *
 * The game sets its video mode once, at startup, and has no way of its own to change it.
 * A renderer that answers the screen driver interface changes its window in place, keeping
 * its device; the plugin then lays the game's windows out at the new size. The game only
 * does part of that itself: after a drag of the window's frame (WM_EXITSIZEMOVE, 0x98D6A5)
 * its window manager resizes the root window (0x9DABAA), but every window inside keeps the
 * place it was made at, which would leave the bottom of the city view off the screen.
 *
 * Renderers also ask, while they create the game's window, which window mode the player
 * chose, through the class registered with the game's COM here.
 */
namespace optionsapi
{
	//// Public API

	/**
	 * Hands out the object renderers ask for the window mode, for the director to register
	 * as the class GZCLSID_cOptionsAPIScreen. Returns false for an interface it does not
	 * have.
	 */
	bool GetScreenObject(uint32_t interfaceId, void** object);

	/** Whether the renderer drawing the game can change the screen while it runs. */
	bool CanApplyScreenLive(void);

	/**
	 * Gives the game a new screen size and window mode as soon as no modal window is open,
	 * since one open during the change would stay laid out for the old size. Returns false,
	 * leaving the change for the next start, when the renderer cannot make changes live.
	 * Asking again before an earlier change is made replaces it.
	 */
	bool ApplyScreenLive(cIGZWinMgr* manager, ScreenSize size, WindowMode mode);
}
