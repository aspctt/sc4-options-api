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

#include <stddef.h>

/**
 * SC4OptionsAPI Preferences.ini, where the plugin keeps the choices SimCity 4.cfg has no
 * room for. It sits beside SimCity 4.cfg in the game's user folder rather than beside the
 * DLL, since the game's Plugins folder is often under Program Files, where the game cannot
 * write.
 */
namespace optionsapi
{
	//// Constants

	// The section the Graphic Options window's choices are saved under
	constexpr char const* PREFERENCES_GRAPHICS_SECTION = "Graphics";

	//// Public API

	/**
	 * Writes the file's full path into path. Returns false when the game's user folder is
	 * not known yet or the path does not fit.
	 */
	bool PreferencesFilePath(char* path, size_t capacity);
}
