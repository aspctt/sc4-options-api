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

/**
 * 32-bit colour with every renderer, unless a launch asks for 16.
 *
 * The preferences hold 32 bits, whatever the stock menu or an older SimCity 4.cfg saved.
 * Only -r with a depth of 16 (-r1920x1080x16) keeps 16 bits, for that start alone. Each
 * renderer makes of the depth what it can:
 * - scvk and scd3d11 pick their own depth and draw at 32 bits.
 * - The game's software driver lists only the modes at the desktop's depth (0x8F4270),
 *   so 32 matches them on any modern display. 16 would match none, and send the game to
 *   its fallback, which steps the size down (0x98E290). Whatever the screen, it draws into
 *   a 16-bit picture of its own (0x8F3340), so it never shows more than 16 bits.
 * - The game's DirectX 7 driver sets a 16-bit display mode for fullscreen, whatever depth
 *   it was asked for (0x887737), so neither the stock menu's 32-bit choice nor -r gave a
 *   32-bit fullscreen. That one value is patched to 32, except on a start that asked for 16.
 */
namespace optionsapi
{
	//// Constants

	/** The colour depth the game runs at, unless a launch asks for 16 bits. */
	constexpr uint32_t COLOUR_DEPTH = 32;

	//// Public API

	/** The colour depth of this start: 16 when -r asked for it, otherwise 32. */
	uint32_t GetColourDepth(void);

	/** Sets video preferences to this start's colour depth, logging when they held another. */
	void KeepColourDepth(SC4VideoPreferences& video);

	/**
	 * Reads whether -r asked for 16 bits, sets the preferences the game loaded to this
	 * start's colour depth, and at 32 bits makes the DirectX 7 driver's fullscreen mode
	 * 32-bit. Called while the plugin loads, once the game has read its launch options and
	 * before it asks for its screen from the preferences. Calling it again reads -r and sets
	 * the preferences again, and leaves the patch as it is.
	 *
	 * Returns false when any of it could not be done: the game's app is not up yet, or the
	 * DirectX 7 driver is another build's or something else changed it first.
	 */
	bool InstallColourDepth(void);
}
