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

#include "QueueStore.h"

#include <stdint.h>

#include <string>
#include <string_view>
#include <vector>

class cIGZCOM;

/**
 * The DLLs in both Plugins folders, as the game's loader lists them (docs/mod-options.md 6.5):
 * every *.dll at the top of each folder, with its version resource and what the game's COM
 * says of it.
 */
namespace optionsapi
{
	//// Types

	/** Which Plugins folder a DLL sits in. */
	enum class PluginFolder : uint32_t
	{
		// The game's own, beside the exe (cISC4App::GetPluginDirectory)
		Game,

		// The player's, in the user folder (cISC4App::GetUserPluginDirectory)
		User,
	};

	/** The two Plugins folders and the plugin's own. */
	struct PluginFolders
	{
		// Full paths, UTF-8, without a trailing separator
		std::string game;
		std::string user;

		// <user folder>\SC4OptionsAPI, from cISC4App::GetUserDataDirectory, which follows
		// -UserDir
		std::string state;

		// Whether both Plugins folders are one, compared through GetFinalPathNameByHandleW on
		// each, which also sees through links, so it is read once (G12)
		bool isSameFolder = false;
	};

	/** One DLL at the top of a Plugins folder. */
	struct PluginDll
	{
		// Full paths, UTF-8: the DLL, its loader ini and sc4pac's copy of that ini
		std::string path;
		std::string loaderIniPath;
		std::string pacnewIniPath;

		// "SC4AutoSave.dll", and the name the list shows until a declaration gives one: the
		// file name without its last extension
		std::string fileName;
		std::string displayName;

		PluginFolder folder = PluginFolder::Game;

		// The same file name, ignoring case, in the other folder too (6.5)
		bool isInBothFolders = false;

		// The version resource: whether there is one, its numeric FILEVERSION and its
		// OriginalFilename. NAM, SC4SIM, the memo.* DLLs and DoE have none.
		bool hasVersion = false;
		uint16_t version[4] = {};
		std::string originalFileName;

		// What the game's COM library list says (cIGZCOM::EnumerateLibraries): whether its
		// path is there, and whether the DLL runs this session. The COM lists every DLL it
		// tried, a failed load included, and gives a module only to a GZCOM plugin it started;
		// a DLL without a director, such as SC4Fix, which works from its DllMain, is listed
		// without one but stays in the process (seen in game, 2026-12-19). So a listed DLL the
		// process still holds runs as well.
		bool isListed = false;
		bool isLoaded = false;

		// Another copy of SC4 Options API: named SC4OptionsAPI.dll, by file name or
		// OriginalFilename, and not this copy's own file (the scan leaves that out by file
		// identity). Listed without a switch and with a note to keep one, as two copies
		// change the same settings.
		bool isOptionsApiCopy = false;
	};

	/**
	 * The game's COM library list, read once when made: the path of every library, read as
	 * UTF-8 as the game keeps it (GameTextToUtf8), and whether it has a module. Paths compare
	 * as NTFS compares names, ignoring case.
	 */
	class ComLibraryList final : public LibraryList
	{
	public:
		explicit ComLibraryList(cIGZCOM& com);

		bool IsListed(std::string_view dllPath) const override;

		/** Whether the list holds this DLL's path with a module. */
		bool IsLoaded(std::string_view dllPath) const;

	private:
		struct Library
		{
			std::string path;
			bool hasModule = false;
		};

		std::vector<Library> libraries;
	};

	//// Public API

	/**
	 * Asks the game for both Plugins folders (cISC4App slots 0xDC and 0xEC) and the user folder
	 * (GetUserDataDirectory, 0xE8), each read as UTF-8. False until the app can answer, which
	 * it can from our OnStart on, and when any text is empty. The getters' own results mean
	 * nothing, so only the texts decide.
	 */
	bool FindPluginFolders(PluginFolders& outFolders);

	/**
	 * Every *.dll at the top of both folders, by full path, with its version resource, each
	 * folder read once (G12) and SC4 Options API's own DLL left out by file identity (volume
	 * and file index), so no spelling of its path can list it; sorted by display name
	 * ignoring case, then by folder, game first. Fills isListed and isLoaded from the list,
	 * and marks isInBothFolders and isOptionsApiCopy.
	 */
	std::vector<PluginDll> ScanPluginDlls(PluginFolders const& folders, ComLibraryList const& libraries);

	/**
	 * The facts line the page shows right of the mod's name: "1.2.0.0, your Plugins folder",
	 * or "The game's Plugins folder" alone, capitalised, without a version resource. Defined
	 * in PluginNames.cpp, which the tests link.
	 */
	std::string DescribePluginDll(PluginDll const& dll);

	/** SC4 Options API's own DLL's full path, as Windows loaded it, or empty when it cannot say. */
	std::string FindOwnDllPath(void);
}
