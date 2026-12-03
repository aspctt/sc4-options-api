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
 * The plugin's Play Options window, opened from the same toolbar button as the stock one
 * in the region and city views. It keeps the stock window's five checkboxes, Reset
 * Tutorials and Credits, and adds the three settings of PlayOptions.h.
 */
namespace optionsapi
{
	//// Public API

	/**
	 * Puts the plugin's window in place of the stock one. Needs InstallUIScripts to have
	 * worked first, since the window is built from one of the plugin's scripts.
	 *
	 * Returns false, leaving the stock window in place, on another build of the game or when
	 * something else changed the same functions first. Calling it again once it has worked
	 * does nothing.
	 */
	bool InstallPlayOptionsWindow(void);
}
