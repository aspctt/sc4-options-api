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
 * The plugin's Graphic Options window, opened wherever the game would open its own.
 *
 * Both places that open the stock window (the city view's options toolbar, 0x7AFBD5, and
 * 0x7F2C7A) build its window procedure, ask it to build the window (slot 5, 0x791490), run
 * it (0x7913A0) and release it. The run does nothing when no window was built, so slot 5
 * alone is replaced: it opens the plugin's window instead and returns once it is closed.
 *
 * For now the window is a test of the parts the real one needs: a window built from a
 * script inside the DLL (UIScripts.h), run modal like the game's dialogs, and a button
 * that closes it.
 */
namespace optionsapi
{
	//// Public API

	/**
	 * Puts the plugin's window in place of the stock one. Needs InstallUIScripts to have
	 * worked first, since the window is built from one of the plugin's scripts.
	 *
	 * Returns false, leaving the stock window in place, on another build of the game or when
	 * something else changed the same function first. Calling it again once it has worked
	 * does nothing.
	 */
	bool InstallGraphicOptionsWindow(void);
}
