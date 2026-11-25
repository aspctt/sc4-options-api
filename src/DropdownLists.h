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
 * Dropdown lists that scroll cleanly, by their scrollbar or the mouse wheel.
 *
 * A dropdown (GZWinCombo) opens its choices as a list box of its own (0x9CF3C8). A list
 * too long for the room below the dropdown shrinks to fit and turns on a scrollbar
 * (0x9C900F, 0x9C993A), drawn from the stock scrollbar image (0x46A006A6), whose magenta
 * places are meant to be seen through. The list draws everything into a buffer of its own,
 * which the game shows opaque, so the scrollbar's gutter and the corners round its arrows
 * came out magenta with every renderer (scvk, 2026-11-26, the same on the stock DirectX
 * one). None of the stock game's dropdowns is that long. Nor does the list box take the
 * mouse wheel: the function the game calls for it does nothing, in the list box and its
 * scrollbar alike.
 *
 * So the list box's function that turns its scrollbar on, and the wheel function of the
 * list box and of the scrollbar, are replaced in their virtual tables, for the lists a
 * dropdown opens. Their buffer is made one the game shows with the magenta seen through,
 * as it does for the plugin's own windows, and the wheel scrolls them. Every other list
 * box and scrollbar is left as it was.
 */
namespace optionsapi
{
	//// Public API

	/**
	 * Puts the patches in place. Calling it again once it has worked does nothing.
	 *
	 * Returns false, leaving dropdown lists as the game has them, on another build of the
	 * game or when something else changed the same functions first.
	 */
	bool InstallDropdownLists(void);
}
