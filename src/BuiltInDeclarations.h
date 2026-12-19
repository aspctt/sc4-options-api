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

#include <string>
#include <string_view>

/**
 * What SC4 Options API knows of other mods without their help (docs/mod-options.md 6.4 and
 * 6.5): for now the DLLs other mods need, so switching one off asks first. Plan step 6 adds
 * the compatibility set's declarations here.
 *
 * Pure: names and text only, so tests/ checks the table.
 */
namespace optionsapi
{
	//// Public API

	/**
	 * Why other mods need a DLL, as the end of the notice "<Name> is needed by other mods:
	 * <reason> They may stop working while it is off.", for the DLLs of 6.5's list, matched by
	 * file name ignoring ASCII case. False for any other DLL. A declaration's own NeededBy
	 * replaces this once step 6 reads them.
	 */
	bool FindNeededByReason(std::string_view dllFileName, std::string& outReason);
}
