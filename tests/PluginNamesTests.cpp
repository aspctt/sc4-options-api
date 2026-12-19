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

#include "PluginNames.h"
#include "TestHarness.h"
#include "WindowsText.h"

#include <algorithm>
#include <string>
#include <string_view>
#include <vector>

/*
 * The Plugins folder scan's text parts (src/PluginNames.h): the game's folder texts read as
 * UTF-8, which file names count as DLLs, the names and order the list shows, the marks for a
 * name in both folders and for another copy of SC4 Options API, and the facts line. Text
 * outside ASCII is written as UTF-8 bytes, so a case shows the exact bytes the game hands out.
 */
namespace optionsapi
{
	//// Types

	namespace
	{
		/** A text in and the text expected out. */
		struct TextCase
		{
			char const* name = "";
			std::string_view text;
			std::string_view expected;
		};

		/** A file name and whether it counts as a DLL. */
		struct DllNameCase
		{
			std::string_view fileName;
			bool isDll = false;
		};

		/** A DLL's two names and whether they name it as SC4 Options API. */
		struct OptionsApiNameCase
		{
			char const* name = "";
			std::string_view fileName;
			std::string_view originalFileName;
			bool isNamedAsOptionsApi = false;
		};
	}

	//// Constants

	namespace
	{
		// "J\u00FCrgen" in UTF-8, as the game keeps a user folder, and the same name read as
		// Windows-1252 and written out again as UTF-8: what the plugin made of it while it took
		// the game's texts for ANSI, a folder that does not exist
		constexpr std::string_view JURGEN_UTF8 = "C:\\Users\\J\xC3\xBCrgen\\Documents\\SimCity 4";
		constexpr std::string_view JURGEN_DOUBLE_ENCODED = "C:\\Users\\J\xC3\x83\xC2\xBCrgen\\Documents\\SimCity 4";

		// The game's folder texts as cISC4App hands them out: the user Plugins folder with a
		// '\' at its end (0x449EA0), the others without
		constexpr TextCase FOLDER_CASES[] = {
			{ "the game's folder as is", "C:\\Games\\SimCity 4\\Plugins", "C:\\Games\\SimCity 4\\Plugins" },
			{ "a separator at the end", "C:\\Games\\SimCity 4\\Plugins\\", "C:\\Games\\SimCity 4\\Plugins" },
			{ "separators of both kinds at the end", "C:\\User\\Plugins\\/\\", "C:\\User\\Plugins" },
			{ "a '/' at the end", "D:\\SC4/", "D:\\SC4" },
			{ "a doubled separator inside, kept", "D:\\SC4\\\\Plugins\\", "D:\\SC4\\\\Plugins" },
			{ "nothing", "", "" },
			{ "only separators", "\\\\", "" },
			{ "a user folder outside ASCII, its bytes kept", "C:\\Users\\J\xC3\xBCrgen\\Documents\\SimCity 4\\Plugins\\", "C:\\Users\\J\xC3\xBCrgen\\Documents\\SimCity 4\\Plugins" },
			{ "a game folder with an accent", "D:\\Jeux Vid\xC3\xA9o\\SimCity 4\\Plugins", "D:\\Jeux Vid\xC3\xA9o\\SimCity 4\\Plugins" },
			{ "a user folder no ANSI code page holds", "C:\\Users\\\xE5\xBC\xA0\xE4\xB8\x89\\Documents\\SimCity 4\\Plugins\\", "C:\\Users\\\xE5\xBC\xA0\xE4\xB8\x89\\Documents\\SimCity 4\\Plugins" },
			{ "a character past U+FFFF", "C:\\Users\\\xF0\x9F\x98\x80\\Documents\\SimCity 4", "C:\\Users\\\xF0\x9F\x98\x80\\Documents\\SimCity 4" },
		};

		// File names as FindFirstFileExW hands them out for *.dll, which also matches by the 8.3
		// short name, so a long name that only starts with .dll comes too
		constexpr DllNameCase DLL_NAME_CASES[] = {
			{ "NAM.dll", true },
			{ "SC4AutoSave.DLL", true },
			{ "memo.submenus.Dll", true },
			{ ".dll", true },
			{ "\xC3\x84nder\xC3\xBC.dll", true },
			{ "\xE5\xBC\xA0.dll", true },
			{ "Old.dllold", false },
			{ "Old.dll.bak", false },
			{ "Spaced.dll ", false },
			{ "dll", false },
			{ "a.dl", false },
			{ "", false },
			{ "a.d\xC4\xBA", false },
			{ "\xC3\x84.d", false },
		};

		// The name the list shows: the file name without its last extension
		constexpr TextCase DISPLAY_NAME_CASES[] = {
			{ "a plain name", "NAM.dll", "NAM" },
			{ "dots inside the name", "memo.submenus.dll", "memo.submenus" },
			{ "the extension in upper case", "SC4AutoSave.DLL", "SC4AutoSave" },
			{ "only an extension", ".dll", ".dll" },
			{ "no extension", "Plain", "Plain" },
			{ "a name outside ASCII", "\xC3\x84nder\xC3\xBC.dll", "\xC3\x84nder\xC3\xBC" },
			{ "a name past U+FFFF", "\xF0\x9F\x98\x80.dll", "\xF0\x9F\x98\x80" },
		};

		// Another copy of SC4 Options API is named so by its file name or by the
		// OriginalFilename its version resource gives, in any case
		constexpr OptionsApiNameCase OPTIONS_API_NAME_CASES[] = {
			{ "its own name", "SC4OptionsAPI.dll", "SC4OptionsAPI.dll", true },
			{ "its own name without a version resource", "SC4OptionsAPI.dll", "", true },
			{ "its name in another case", "sc4optionsapi.DLL", "", true },
			{ "renamed, its OriginalFilename kept", "SC4OptionsAPI-0.2.0.dll", "SC4OptionsAPI.dll", true },
			{ "renamed, its OriginalFilename in another case", "Options.dll", "sc4optionsapi.dll", true },
			{ "renamed without a version resource", "SC4OptionsAPI-0.2.0.dll", "", false },
			{ "a longer name", "SC4OptionsAPIx.dll", "SC4OptionsAPIx.dll", false },
			{ "the name without its extension", "SC4OptionsAPI", "SC4OptionsAPI", false },
			{ "another mod", "NAM.dll", "", false },
			{ "another mod with a version resource", "SC4AutoSave.dll", "SC4AutoSave.dll", false },
			{ "sc4-graphics-options", "SC4GraphicsOptions.dll", "SC4GraphicsOptions.dll", false },
		};
	}

	//// Private Functions

	namespace
	{
		/** Starts a case named after its group and its own name. */
		void BeginNamedCase(TestRun& run, std::string_view group, std::string_view name)
		{
			std::string caseName(group);
			caseName.append(": ");
			caseName.append(name);
			run.BeginCase(caseName);
		}

		/** A DLL as the scan makes one, with only the names and the folder set. */
		PluginDll MakeDll(std::string_view fileName, PluginFolder folder)
		{
			PluginDll dll;
			dll.fileName = fileName;
			dll.displayName = DisplayNameOf(fileName);
			dll.folder = folder;
			return dll;
		}

		/** The list's entries as "Name (Game)|Name (User)|", so a whole order compares as text. */
		std::string DescribeOrder(std::vector<PluginDll> const& dlls)
		{
			std::string description;
			for (PluginDll const& dll : dlls)
			{
				description.append(dll.displayName);
				description.append((dll.folder == PluginFolder::Game) ? " (Game)|" : " (User)|");
			}

			return description;
		}

		/** The DLLs marked as in both folders, as "Name (Game)|", in list order. */
		std::string DescribeMarked(std::vector<PluginDll> const& dlls)
		{
			std::string description;
			for (PluginDll const& dll : dlls)
			{
				if (dll.isInBothFolders)
				{
					description.append(dll.fileName);
					description.append((dll.folder == PluginFolder::Game) ? " (Game)|" : " (User)|");
				}
			}

			return description;
		}

		/** The game's folder texts read as UTF-8, their separators at the end cut. */
		void TestFolderPaths(TestRun& run)
		{
			for (TextCase const& folderCase : FOLDER_CASES)
			{
				BeginNamedCase(run, "ToFolderPath", folderCase.name);
				CHECK_EQUAL(run, ToFolderPath(folderCase.text), folderCase.expected);
			}

			// The fault the plugin had while it read the game's texts as ANSI: the folder came
			// out encoded twice, a folder that does not exist
			run.BeginCase("ToFolderPath: a UTF-8 folder is not encoded twice");
			std::string const folder = ToFolderPath(JURGEN_UTF8);
			CHECK_EQUAL(run, folder, JURGEN_UTF8);
			CHECK(run, folder != JURGEN_DOUBLE_ENCODED);

			// A -UserDir that came in raw in the ANSI code page is no valid UTF-8, so it is read
			// in that code page, whichever one this Windows uses
			run.BeginCase("ToFolderPath: bytes that are no UTF-8 read as ANSI");
			constexpr std::string_view RAW_ANSI = "C:\\Users\\J\xFCrgen\\";
			CHECK_EQUAL(run, ToFolderPath(RAW_ANSI), AnsiToUtf8(RAW_ANSI.substr(0, RAW_ANSI.size() - 1)));
		}

		/** Which long file names count as DLLs. */
		void TestDllNames(TestRun& run)
		{
			for (DllNameCase const& nameCase : DLL_NAME_CASES)
			{
				BeginNamedCase(run, "HasDllExtension", nameCase.fileName);
				CHECK_EQUAL(run, HasDllExtension(nameCase.fileName), nameCase.isDll);
			}
		}

		/** The names the list shows. */
		void TestDisplayNames(TestRun& run)
		{
			for (TextCase const& nameCase : DISPLAY_NAME_CASES)
			{
				BeginNamedCase(run, "DisplayNameOf", nameCase.name);
				CHECK_EQUAL(run, DisplayNameOf(nameCase.text), nameCase.expected);
			}
		}

		/** Which DLLs are named as SC4 Options API. */
		void TestOptionsApiNames(TestRun& run)
		{
			for (OptionsApiNameCase const& nameCase : OPTIONS_API_NAME_CASES)
			{
				BeginNamedCase(run, "IsNamedAsOptionsApi", nameCase.name);
				PluginDll dll = MakeDll(nameCase.fileName, PluginFolder::User);
				dll.originalFileName = nameCase.originalFileName;
				CHECK_EQUAL(run, IsNamedAsOptionsApi(dll), nameCase.isNamedAsOptionsApi);
			}
		}

		/** The list's order: display names as NTFS compares names, then the game's folder first. */
		void TestListOrder(TestRun& run)
		{
			// Ordinal ignoring case compares upper-cased code points: digits come before
			// letters, '_' (0x5F) after 'Z' (0x5A), and a letter outside ASCII after both. "10"
			// comes before "9", as names are not read as numbers.
			run.BeginCase("IsListedBefore: a whole list sorted");
			std::vector<PluginDll> dlls = {
				MakeDll("\xC3\x84nder.dll", PluginFolder::User),
				MakeDll("Zeta.dll", PluginFolder::Game),
				MakeDll("alpha.dll", PluginFolder::User),
				MakeDll("_under.dll", PluginFolder::Game),
				MakeDll("9.dll", PluginFolder::Game),
				MakeDll("epsilon.dll", PluginFolder::User),
				MakeDll("Alpha.dll", PluginFolder::Game),
				MakeDll("10.dll", PluginFolder::Game),
				MakeDll("beta.dll", PluginFolder::Game),
			};

			std::sort(dlls.begin(), dlls.end(), IsListedBefore);
			CHECK_EQUAL(run, DescribeOrder(dlls), "10 (Game)|9 (Game)|Alpha (Game)|alpha (User)|beta (Game)|epsilon (User)|Zeta (Game)|_under (Game)|\xC3\x84nder (User)|");

			// One name in both folders: the game's copy first, in whatever case each is
			run.BeginCase("IsListedBefore: one name in both folders");
			PluginDll const gameCopy = MakeDll("SC4AutoSave.dll", PluginFolder::Game);
			PluginDll const userCopy = MakeDll("sc4autosave.dll", PluginFolder::User);
			CHECK(run, IsListedBefore(gameCopy, userCopy));
			CHECK(run, !IsListedBefore(userCopy, gameCopy));

			// A strict order: nothing comes before itself, nor before its equal in one folder
			run.BeginCase("IsListedBefore: equal entries");
			PluginDll const sameFolderCopy = MakeDll("SC4AUTOSAVE.dll", PluginFolder::Game);
			CHECK(run, !IsListedBefore(gameCopy, gameCopy));
			CHECK(run, !IsListedBefore(gameCopy, sameFolderCopy));
			CHECK(run, !IsListedBefore(sameFolderCopy, gameCopy));

			// Display names compare, not file names: a declaration's name, set later, moves it
			run.BeginCase("IsListedBefore: by display name");
			PluginDll named = MakeDll("zz.dll", PluginFolder::Game);
			named.displayName = "Aardvark";
			CHECK(run, IsListedBefore(named, MakeDll("b.dll", PluginFolder::Game)));
		}

		/** The marks for a name in both folders. */
		void TestBothFolders(TestRun& run)
		{
			// The same name in the other folder, in any case, letters outside ASCII included;
			// two names in one folder and names that differ are left alone
			run.BeginCase("MarkInBothFolders: names across the folders");
			std::vector<PluginDll> dlls = {
				MakeDll("Alpha.dll", PluginFolder::Game),
				MakeDll("alpha.DLL", PluginFolder::User),
				MakeDll("Beta.dll", PluginFolder::Game),
				MakeDll("Gamma.dll", PluginFolder::User),
				MakeDll("Same.dll", PluginFolder::Game),
				MakeDll("same.dll", PluginFolder::Game),
				MakeDll("\xC3\xA4nder.dll", PluginFolder::Game),
				MakeDll("\xC3\x84NDER.dll", PluginFolder::User),
				MakeDll("Delta.dll", PluginFolder::User),
				MakeDll("Delta.dll.dll", PluginFolder::Game),
			};

			MarkInBothFolders(dlls);
			CHECK_EQUAL(run, DescribeMarked(dlls), "Alpha.dll (Game)|alpha.DLL (User)|\xC3\xA4nder.dll (Game)|\xC3\x84NDER.dll (User)|");

			// One name in the game's folder and twice in the player's, as NTFS with a
			// case-sensitive folder can hold: all three are marked
			run.BeginCase("MarkInBothFolders: a name twice in one folder and once in the other");
			std::vector<PluginDll> threeCopies = {
				MakeDll("Probe.dll", PluginFolder::User),
				MakeDll("PROBE.dll", PluginFolder::User),
				MakeDll("probe.dll", PluginFolder::Game),
			};

			MarkInBothFolders(threeCopies);
			CHECK_EQUAL(run, DescribeMarked(threeCopies), "Probe.dll (User)|PROBE.dll (User)|probe.dll (Game)|");

			run.BeginCase("MarkInBothFolders: an empty list");
			std::vector<PluginDll> none;
			MarkInBothFolders(none);
			CHECK(run, none.empty());
		}

		/** The facts line right of a mod's name. */
		void TestFactsLine(TestRun& run)
		{
			run.BeginCase("DescribePluginDll: no version resource");
			PluginDll dll = MakeDll("NAM.dll", PluginFolder::Game);
			CHECK_EQUAL(run, DescribePluginDll(dll), "The game's Plugins folder");
			dll.folder = PluginFolder::User;
			CHECK_EQUAL(run, DescribePluginDll(dll), "Your Plugins folder");

			// The four numbers of FILEVERSION, each up to 65535, then the folder's words in
			// lower case after the comma
			run.BeginCase("DescribePluginDll: a version");
			dll.hasVersion = true;
			dll.version[0] = 1;
			dll.version[1] = 2;
			dll.version[2] = 0;
			dll.version[3] = 65535;
			CHECK_EQUAL(run, DescribePluginDll(dll), "1.2.0.65535, your Plugins folder");
			dll.folder = PluginFolder::Game;
			CHECK_EQUAL(run, DescribePluginDll(dll), "1.2.0.65535, the game's Plugins folder");

			run.BeginCase("DescribePluginDll: version 0.0.0.0");
			PluginDll zero = MakeDll("Zero.dll", PluginFolder::User);
			zero.hasVersion = true;
			CHECK_EQUAL(run, DescribePluginDll(zero), "0.0.0.0, your Plugins folder");
		}
	}

	//// Public API

	void RunPluginNamesTests(TestRun& run)
	{
		TestFolderPaths(run);
		TestDllNames(run);
		TestDisplayNames(run);
		TestOptionsApiNames(run);
		TestListOrder(run);
		TestBothFolders(run);
		TestFactsLine(run);
	}
}
