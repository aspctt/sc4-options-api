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

#include "PluginDlls.h"

#include <string>
#include <string_view>
#include <vector>

/**
 * The parts of the Plugins folder scan (PluginDlls.h) that only work on text: a folder text
 * from the game as a path, which file names count as DLLs, the name the list shows, its
 * order, the marks for a name in both folders and for another copy of SC4 Options API, and
 * the facts line (DescribePluginDll, declared in PluginDlls.h).
 *
 * Nothing here calls the game or touches a file, so tests/ checks each of them; PluginDlls.cpp
 * keeps the game's interfaces and the folder listing.
 */
namespace optionsapi
{
	//// Public API

	/**
	 * A folder text the game hands out (cISC4App's folder getters) as a UTF-8 path without a
	 * trailing separator. The text is read with GameTextToUtf8, as the game keeps its paths in
	 * UTF-8; the user Plugins folder comes with a '\' at its end (0x449EA0), which the paths
	 * joined to it would otherwise double.
	 */
	std::string ToFolderPath(std::string_view gameText);

	/**
	 * Whether a long file name ends in .dll, in any case. FindFirstFileExW also matches a file
	 * by its 8.3 short name, so X.dllold, whose short name ends in .DLL, matches *.dll too.
	 */
	bool HasDllExtension(std::string_view fileName);

	/**
	 * The name the list shows for a DLL until a declaration gives one: its file name without
	 * its last extension. A name that is only an extension, ".dll", stays whole.
	 */
	std::string DisplayNameOf(std::string_view fileName);

	/**
	 * Whether a DLL is named as SC4 Options API's own, SC4OptionsAPI.dll in any case, by its
	 * file name or by its version resource's OriginalFilename, so a renamed copy counts too.
	 * The scan leaves this copy out by file identity first, so a DLL named so in its list is
	 * another copy (isOptionsApiCopy).
	 */
	bool IsNamedAsOptionsApi(PluginDll const& dll);

	/**
	 * The list's order: display name ignoring case, as NTFS compares names, then the game's
	 * folder first.
	 */
	bool IsListedBefore(PluginDll const& first, PluginDll const& second);

	/**
	 * Sets isInBothFolders on every DLL whose file name, ignoring case, is in the other
	 * Plugins folder too. Names are only compared across the two folders, never within one.
	 */
	void MarkInBothFolders(std::vector<PluginDll>& dlls);
}
