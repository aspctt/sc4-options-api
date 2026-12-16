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
 * The Mod Options window's UI script, written once at start from the window's IDs and
 * coordinates (ModOptionsLayout.h).
 *
 * The window holds about 260 controls, mostly the same row repeated, so the script is
 * generated rather than written out: a literal that size also passes the 65535 bytes an
 * MSVC string literal can hold. No mod's text ever goes into it, since the script language
 * has no escape for a double quote (docs/mod-options.md 7.2); every control starts empty
 * and the window fills it through the game's interfaces.
 */
namespace optionsapi
{
	//// Public API

	/**
	 * The script's text, written on the first call and kept for the life of the process, as
	 * the plugin's script hook keeps scripts by address.
	 */
	char const* GetModOptionsScript(void);
}
