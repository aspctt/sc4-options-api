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
#include <vector>

/**
 * What SC4 Options API knows of other mods without their help (docs/mod-options.md 6.4 and
 * 6.5): the compatibility set's declarations, each written from the keys, ranges and
 * spellings read in that mod's source, SC4 Options API's own, and the DLLs other mods need,
 * so switching one off asks first.
 *
 * Pure: names and text only, so tests/ checks every entry parses cleanly and says what 6.4
 * says.
 */
namespace optionsapi
{
	//// Public API

	/**
	 * Why other mods need a DLL, as the end of the notice "<Name> is needed by other mods:
	 * <reason> They may stop working while it is off.", for the DLLs of 6.5's list, matched by
	 * file name ignoring ASCII case. False for any other DLL. The window asks this only for a
	 * DLL whose declaration gives no NeededBy (4.3): a declaration's own sentence comes first.
	 */
	bool FindNeededByReason(std::string_view dllFileName, std::string& outReason);

	/**
	 * The built-in declaration for a DLL (6.4): the entry whose Dll is the DLL's
	 * OriginalFilename, else its file name when it has none, ignoring ASCII case, as
	 * IsDeclarationForDll matches (2.1). False for a DLL without one. The text lives as long
	 * as the process.
	 */
	bool FindBuiltInDeclaration(std::string_view dllFileName, std::string_view originalFilename, std::string_view& outText);

	/**
	 * SC4 Options API's own entry (6.4): SC4OptionsAPI.ini, [Logging] LogLevel as a dropdown,
	 * its Effect Now. The registry turns the row to NextStart when the log was not opened at
	 * the start (ModRegistry.h, FindOptionsApiDeclaration).
	 */
	std::string_view GetOptionsApiDeclaration(void);

	/** Every built-in entry of the compatibility set, ours left out, for tests. */
	std::vector<std::string_view> ListBuiltInDeclarations(void);
}
