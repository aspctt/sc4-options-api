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

//// Dependencies

// MinGW's headers hide Vista's calls, CompareStringOrdinal among them, unless told the oldest
// Windows is Vista or later, and some of its builds default to XP. MSVC's SDK headers default
// to the newest version, so only MinGW is told, and only when the build said nothing, as in
// WindowsText.cpp. It must come before the first header, which fixes the default otherwise.
#if defined(__MINGW32__) && !defined(_WIN32_WINNT)
#define _WIN32_WINNT 0x0600
#endif

#include "PluginNames.h"
#include "WindowsText.h"

#include <windows.h>

namespace optionsapi
{
	//// Constants

	namespace
	{
		// The end a long file name must have to count as a DLL, as the game's loader lists
		// them (*.dll, 0xB07EDC)
		constexpr std::string_view DLL_EXTENSION = ".dll";

		// SC4 Options API's own file name, which its version resource gives as its
		// OriginalFilename too (src/SC4OptionsAPI.rc)
		constexpr std::string_view OPTIONS_API_FILE_NAME = "SC4OptionsAPI.dll";

		// The folder words of the facts line: after a version, and alone, capitalised
		constexpr char const* GAME_FOLDER_WORDS = "the game's Plugins folder";
		constexpr char const* USER_FOLDER_WORDS = "your Plugins folder";
		constexpr char const* GAME_FOLDER_SENTENCE = "The game's Plugins folder";
		constexpr char const* USER_FOLDER_SENTENCE = "Your Plugins folder";
	}

	//// Public API

	std::string ToFolderPath(std::string_view gameText)
	{
		// The game's text is UTF-8 on NT, or ANSI where a -UserDir came in raw; either way the
		// separators at its end are single bytes, so cutting them leaves whole characters
		std::string folder = GameTextToUtf8(gameText);
		while (!folder.empty() && (folder.back() == '\\' || folder.back() == '/'))
		{
			folder.pop_back();
		}

		return folder;
	}

	bool HasDllExtension(std::string_view fileName)
	{
		if (fileName.size() < DLL_EXTENSION.size())
		{
			return false;
		}

		// Compared as NTFS compares names. The last four bytes are four ASCII characters only
		// when the name ends in them: a character outside ASCII takes two bytes or more in
		// UTF-8, each past 0x7F, so four bytes cut through one never equal ".dll".
		return IsSamePathText(fileName.substr(fileName.size() - DLL_EXTENSION.size()), DLL_EXTENSION);
	}

	std::string DisplayNameOf(std::string_view fileName)
	{
		// A '.' is one byte in UTF-8 and never part of a longer character, so the last one is
		// found byte by byte. A name that is only an extension keeps it rather than showing
		// nothing.
		size_t const lastDot = fileName.rfind('.');
		if (lastDot == std::string_view::npos || lastDot == 0)
		{
			return std::string(fileName);
		}

		return std::string(fileName.substr(0, lastDot));
	}

	bool IsNamedAsOptionsApi(PluginDll const& dll)
	{
		// The OriginalFilename is the build's own name for itself, so a copy renamed to keep
		// two versions apart still counts. A DLL without a version resource has none.
		return IsSamePathText(dll.fileName, OPTIONS_API_FILE_NAME) || IsSamePathText(dll.originalFileName, OPTIONS_API_FILE_NAME);
	}

	bool IsListedBefore(PluginDll const& first, PluginDll const& second)
	{
		// Ordinal and ignoring case, as NTFS compares names. Both lengths are those of a file
		// name, at most a few hundred characters, so they fit an int.
		std::wstring const firstName = WidenUtf8(first.displayName);
		std::wstring const secondName = WidenUtf8(second.displayName);
		int const order = CompareStringOrdinal(firstName.c_str(), static_cast<int>(firstName.size()), secondName.c_str(), static_cast<int>(secondName.size()), TRUE);
		if (order != CSTR_EQUAL)
		{
			return order == CSTR_LESS_THAN;
		}

		// The same name in both folders: the game's copy first, so the two entries, "(game
		// folder)" and "(your folder)", always come in one order
		return first.folder == PluginFolder::Game && second.folder == PluginFolder::User;
	}

	void MarkInBothFolders(std::vector<PluginDll>& dlls)
	{
		// Each name in the game's folder against each in the player's, compared as NTFS
		// compares names. The lists are a few dozen DLLs, so comparing each pair is quick
		// enough.
		for (PluginDll& gameDll : dlls)
		{
			if (gameDll.folder != PluginFolder::Game)
			{
				continue;
			}

			for (PluginDll& userDll : dlls)
			{
				if (userDll.folder == PluginFolder::User && IsSamePathText(gameDll.fileName, userDll.fileName))
				{
					gameDll.isInBothFolders = true;
					userDll.isInBothFolders = true;
				}
			}
		}
	}

	// Declared in PluginDlls.h, beside the scan it describes, and kept here, where the tests
	// reach it
	std::string DescribePluginDll(PluginDll const& dll)
	{
		bool const isInGameFolder = dll.folder == PluginFolder::Game;
		if (!dll.hasVersion)
		{
			return isInGameFolder ? GAME_FOLDER_SENTENCE : USER_FOLDER_SENTENCE;
		}

		// The four numbers as Explorer shows FILEVERSION, then the folder
		return std::to_string(dll.version[0]) + "." + std::to_string(dll.version[1]) + "." + std::to_string(dll.version[2]) + "." + std::to_string(dll.version[3]) + ", " + (isInGameFolder ? GAME_FOLDER_WORDS : USER_FOLDER_WORDS);
	}
}
