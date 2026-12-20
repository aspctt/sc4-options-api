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

// MinGW's headers hide Vista's calls unless told the oldest Windows is Vista or later, as
// src/IniFiles.cpp explains. It must come before the first header, as tests/TestFiles.h
// includes <windows.h>.
#if defined(__MINGW32__) && !defined(_WIN32_WINNT)
#define _WIN32_WINNT 0x0600
#endif

#include "Declarations.h"
#include "FileHash.h"
#include "IniDocument.h"
#include "Logger.h"
#include "ModRegistry.h"
#include "ModSwitches.h"
#include "PendingWrites.h"
#include "PluginDlls.h"
#include "SettingsPage.h"
#include "TestFiles.h"
#include "TestHarness.h"
#include "WindowsText.h"

#include <windows.h>

#include <stddef.h>
#include <stdint.h>

#include <string>
#include <string_view>
#include <vector>

/*
 * Where a mod's settings come from (docs/mod-options.md 2.1, 4.1, 4.6 and 6.4): a declaration
 * file beside the DLL over the built-in entry, sc4pac's copy of it by Revision and on a tie,
 * a file that is not used noted and skipped, the built-in entry found by OriginalFilename;
 * a build checked by DllSha256 against a dummy DLL, hashed again once it changes; the files a
 * declaration's rows use, read for a page; the rows' own rules answering the queue's merging;
 * the running values, our own log row's being the level the log runs at; SC4 Options API's
 * own entry with and without the log open; and the log's level, which only a log opened at
 * the start takes, and its names.
 *
 * The test program never opens the log, as it would write SC4OptionsAPI.log beside the
 * program, outside the temp folder, so what the log says once a session is not checked here.
 *
 * Every case has a folder of its own under a fresh folder in the temp folder
 * (tests/TestFiles.h), standing in for a Plugins folder, removed with everything in it when the
 * tests end. The DLLs are a few bytes each: the registry only reads their names, the version
 * the scan would have found, and for DllSha256 their bytes.
 *
 * What cannot be made to happen here: a file Windows cannot say is there (a folder above it
 * denied, a network share that does not answer) and a file whose read Windows refuses with
 * access denied, which need permissions a test cannot set and take back safely. Both go
 * through the same few lines as a file in use, which is tested.
 */
namespace optionsapi
{
	using namespace std::string_view_literals;

	//// Constants

	namespace
	{
		// A DLL's bytes when nothing reads them, and two builds of one whose hash is checked
		constexpr std::string_view DLL_BYTES = "MZ";
		constexpr std::string_view FIRST_BUILD = "abc";
		constexpr std::string_view SECOND_BUILD = "abcd";

		// SHA-256 of "abc", the FIPS 180-2 example, so the hash itself is checked too
		constexpr std::string_view FIRST_BUILD_SHA256 = "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad";

		// A declaration's one row after its header, a number in the header's section
		constexpr std::string_view SPEED_ROW = "\n[Speed]\nKind=Number\nLabel=Speed\nMinimum=1\nMaximum=10\nDefault=5\n";

		// A declaration with no Format, refused on its first line (4.6)
		constexpr std::string_view NO_FORMAT_DECLARATION = "[OptionsAPI]\nName=No format\n";

		// The ID of SC4 Options API's own log row (6.4)
		constexpr std::string_view LOG_LEVEL_ID = "LogLevel";
	}

	//// Private Functions

	namespace
	{
		/** A declaration naming a mod, with more header fields, and the Speed row. */
		std::string MakeDeclaration(std::string_view name, std::string_view headerFields)
		{
			std::string text = "[OptionsAPI]\nFormat=1\nName=";
			text.append(name);
			text.append("\nSection=Main\n");
			text.append(headerFields);
			text.append(SPEED_ROW);
			return text;
		}

		/**
		 * A DLL as ScanPluginDlls would give it, in a folder, written as a few bytes: running,
		 * in the game's folder, without a version resource.
		 */
		PluginDll MakeDll(std::string const& folder, std::string_view fileName)
		{
			PluginDll dll;
			dll.path = JoinPath(folder, fileName);
			dll.loaderIniPath = LoaderIniPathOf(dll.path);
			dll.pacnewIniPath = PacnewPathOf(dll.loaderIniPath);
			dll.fileName = std::string(fileName);
			dll.displayName = std::string(fileName.substr(0, fileName.size() - 4));
			dll.folder = PluginFolder::Game;
			dll.isListed = true;
			dll.isLoaded = true;
			return dll;
		}

		/** Gives a DLL a version resource's FILEVERSION and OriginalFilename. */
		void SetVersion(PluginDll& dll, uint16_t major, uint16_t minor, std::string_view originalFileName)
		{
			dll.hasVersion = true;
			dll.version[0] = major;
			dll.version[1] = minor;
			dll.version[2] = 0;
			dll.version[3] = 0;
			dll.originalFileName = std::string(originalFileName);
		}

		/** A case's own folder under the test folder. False, with a failed check, when it cannot be made. */
		bool MakeCaseFolder(TestRun& run, TestFolder const& folder, std::string_view name, std::string& outPath)
		{
			outPath = folder.Join(name);
			return CHECK(run, MakeFolder(outPath));
		}

		/** A declaration parsed as a built-in for a DLL name, for cases that need one in hand. */
		Declaration ParseForTest(TestRun& run, std::string_view text, std::string_view dllFileName)
		{
			DeclarationSource source;
			source.dllFileName = std::string(dllFileName);
			source.isBuiltIn = true;
			source.pluginLevel = 1;
			Declaration declaration;
			std::vector<DeclarationProblem> problems;
			CHECK(run, ParseDeclaration(text, source, declaration, problems));
			return declaration;
		}

		/** A row of a declaration by its ID, or null with a failed check. */
		DeclaredSetting const* FindRow(TestRun& run, Declaration const& declaration, std::string_view id)
		{
			DeclaredSetting const* found = nullptr;
			for (DeclaredSetting const& row : declaration.settings)
			{
				if (IsSameName(row.id, id, NameMatch::IgnoringCase))
				{
					found = &row;
					break;
				}
			}

			CHECK(run, found != nullptr);
			return found;
		}

		/** A running value by its row's ID, or "(none)" so CHECK_EQUAL shows what was missing. */
		std::string FindValue(std::vector<RunningValue> const& values, std::string_view id)
		{
			for (RunningValue const& value : values)
			{
				if (value.settingId == id)
				{
					return value.value;
				}
			}

			return "(none)";
		}

		/** An edit of a key, as a row with these rules makes it. */
		PendingEdit MakeEdit(std::string_view section, std::string_view key, std::string_view value, NameMatch match)
		{
			PendingEdit edit;
			edit.section = std::string(section);
			edit.key = std::string(key);
			edit.value = std::string(value);
			edit.match = match;
			return edit;
		}

		/** The text with every ASCII letter in upper case, for paths compared without case. */
		std::string ToUpperAscii(std::string text)
		{
			for (char& character : text)
			{
				if (character >= 'a' && character <= 'z')
				{
					// 'a' to 'z' and 'A' to 'Z' are 32 apart in ASCII, so the result is a letter
					character = static_cast<char>(character - ('a' - 'A'));
				}
			}

			return text;
		}

		void TestDeclarationSources(TestRun& run, TestFolder const& folder)
		{
			run.BeginCase("FindModDeclaration: the case's folder");
			std::string plugins;
			if (!MakeCaseFolder(run, folder, "Sources", plugins))
			{
				return;
			}

			PluginDll const foo = MakeDll(plugins, "Foo.dll");
			std::string const own = JoinPath(plugins, "Foo.OptionsAPI.ini");
			std::string const copy = JoinPath(plugins, "Foo.OptionsAPI_sc4pacnew.ini");
			CHECK(run, WriteTestFile(foo.path, DLL_BYTES));

			// Nothing beside it, and no built-in entry for its name
			run.BeginCase("FindModDeclaration: no declaration anywhere");
			ModDeclaration found;
			found.unusedNotes.push_back("left from before");
			CHECK(run, !FindModDeclaration(foo, found));
			CHECK_EQUAL(run, found.origin, DeclarationOrigin::None);
			CHECK(run, found.unusedNotes.empty());

			run.BeginCase("FindModDeclaration: a declaration file beside the DLL");
			CHECK(run, WriteTestFile(own, MakeDeclaration("Foo from its file", "")));
			CHECK(run, FindModDeclaration(foo, found));
			CHECK_EQUAL(run, found.origin, DeclarationOrigin::File);
			CHECK_EQUAL(run, found.sourcePath, own);
			CHECK_EQUAL(run, found.sourceName, "Foo.OptionsAPI.ini");
			CHECK_EQUAL(run, found.declaration.name, "Foo from its file");
			CHECK_EQUAL(run, found.rowsLeftOut, 0);
			CHECK(run, found.isKnownBuild);
			CHECK(run, found.unusedNotes.empty());
			if (CHECK_EQUAL(run, found.declaration.settings.size(), 1))
			{
				// File defaults to the DLL's own name with .ini (4.3)
				CHECK_EQUAL(run, found.declaration.settings[0].file, "Foo.ini");
				CHECK_EQUAL(run, found.declaration.settings[0].section, "Main");
			}

			// sc4pac's copy alone is used as the file would be
			run.BeginCase("FindModDeclaration: sc4pac's copy alone");
			CHECK(run, DeleteFileW(WidenUtf8(own).c_str()) != FALSE);
			CHECK(run, WriteTestFile(copy, MakeDeclaration("Foo from the copy", "")));
			CHECK(run, FindModDeclaration(foo, found));
			CHECK_EQUAL(run, found.origin, DeclarationOrigin::File);
			CHECK_EQUAL(run, found.sourcePath, copy);
			CHECK_EQUAL(run, found.sourceName, "Foo.OptionsAPI_sc4pacnew.ini");
			CHECK_EQUAL(run, found.declaration.name, "Foo from the copy");

			// With both, the higher Revision, the file's own on a tie (4.1)
			run.BeginCase("FindModDeclaration: both files, the copy's higher Revision");
			CHECK(run, WriteTestFile(own, MakeDeclaration("Foo from its file", "Revision=1\n")));
			CHECK(run, WriteTestFile(copy, MakeDeclaration("Foo from the copy", "Revision=2\n")));
			CHECK(run, FindModDeclaration(foo, found));
			CHECK_EQUAL(run, found.sourceName, "Foo.OptionsAPI_sc4pacnew.ini");
			CHECK_EQUAL(run, found.declaration.revision, 2);

			run.BeginCase("FindModDeclaration: both files, the file's higher Revision");
			CHECK(run, WriteTestFile(own, MakeDeclaration("Foo from its file", "Revision=3\n")));
			CHECK(run, FindModDeclaration(foo, found));
			CHECK_EQUAL(run, found.sourceName, "Foo.OptionsAPI.ini");
			CHECK_EQUAL(run, found.declaration.revision, 3);

			run.BeginCase("FindModDeclaration: both files, a tie goes to the file");
			CHECK(run, WriteTestFile(own, MakeDeclaration("Foo from its file", "Revision=2\n")));
			CHECK(run, FindModDeclaration(foo, found));
			CHECK_EQUAL(run, found.sourceName, "Foo.OptionsAPI.ini");
			CHECK(run, found.unusedNotes.empty());

			// A file that is not used is noted and skipped, and the next one is tried (4.6)
			run.BeginCase("FindModDeclaration: an unusable file is noted, the copy used");
			CHECK(run, WriteTestFile(own, NO_FORMAT_DECLARATION));
			CHECK(run, FindModDeclaration(foo, found));
			CHECK_EQUAL(run, found.sourceName, "Foo.OptionsAPI_sc4pacnew.ini");
			if (CHECK_EQUAL(run, found.unusedNotes.size(), 1))
			{
				CHECK_EQUAL(run, found.unusedNotes[0], "Foo.OptionsAPI.ini was not used: line 1, Format: [OptionsAPI] has no Format=1. See SC4OptionsAPI.log.");
			}

			// A Dll naming another DLL is not this one's, and without a built-in entry nothing
			// is left, but the notes still say why
			run.BeginCase("FindModDeclaration: a Dll mismatch is noted and skipped");
			CHECK(run, DeleteFileW(WidenUtf8(copy).c_str()) != FALSE);
			CHECK(run, WriteTestFile(own, "[OptionsAPI]\nFormat=1\nDll=Other.dll\nSection=Main\n" + std::string(SPEED_ROW)));
			CHECK(run, !FindModDeclaration(foo, found));
			CHECK_EQUAL(run, found.origin, DeclarationOrigin::None);
			if (CHECK_EQUAL(run, found.unusedNotes.size(), 1))
			{
				CHECK_EQUAL(run, found.unusedNotes[0], "Foo.OptionsAPI.ini was not used: line 3, Dll: 'Other.dll' is not the DLL this file is beside, 'Foo.dll'. See SC4OptionsAPI.log.");
			}

			// Both files unusable: a note each, in the order they are read
			run.BeginCase("FindModDeclaration: two unusable files, a note each");
			CHECK(run, WriteTestFile(copy, NO_FORMAT_DECLARATION));
			CHECK(run, !FindModDeclaration(foo, found));
			if (CHECK_EQUAL(run, found.unusedNotes.size(), 2))
			{
				CHECK(run, found.unusedNotes[0].starts_with("Foo.OptionsAPI.ini was not used: line 3, Dll:"));
				CHECK_EQUAL(run, found.unusedNotes[1], "Foo.OptionsAPI_sc4pacnew.ini was not used: line 1, Format: [OptionsAPI] has no Format=1. See SC4OptionsAPI.log.");
			}

			CHECK(run, DeleteFileW(WidenUtf8(copy).c_str()) != FALSE);

			// A file another program holds without sharing cannot be read now
			run.BeginCase("FindModDeclaration: a file in use is noted and skipped");
			CHECK(run, WriteTestFile(own, MakeDeclaration("Foo from its file", "")));
			{
				HeldFile const held(HoldWithoutSharing(own));
				if (CHECK(run, held.IsOpen()))
				{
					CHECK(run, !FindModDeclaration(foo, found));
					if (CHECK_EQUAL(run, found.unusedNotes.size(), 1))
					{
						CHECK_EQUAL(run, found.unusedNotes[0], "Foo.OptionsAPI.ini could not be read (" + DescribeWindowsErrorInsideBrackets(ERROR_SHARING_VIOLATION) + "), so it was not used.");
					}
				}
			}

			// Over the 256 KiB a declaration may hold (4.2), though an ini may be 1 MiB
			run.BeginCase("FindModDeclaration: a file over 256 KiB is noted and skipped");
			std::string large = MakeDeclaration("Foo from its file", "");
			large.append(MAXIMUM_DECLARATION_BYTES, ';');
			CHECK(run, WriteTestFile(own, large));
			CHECK(run, !FindModDeclaration(foo, found));
			if (CHECK_EQUAL(run, found.unusedNotes.size(), 1))
			{
				CHECK_EQUAL(run, found.unusedNotes[0], "Foo.OptionsAPI.ini could not be read (it is over 256 KiB), so it was not used.");
			}

			// Rows left out are counted, and the declaration is used with the rest
			run.BeginCase("FindModDeclaration: rows left out are counted");
			CHECK(run, WriteTestFile(own, MakeDeclaration("Foo from its file", "") + "\n[Bad]\nKind=Checkbox\nLabel=Bad\n"));
			CHECK(run, FindModDeclaration(foo, found));
			CHECK_EQUAL(run, found.rowsLeftOut, 1);
			CHECK_EQUAL(run, found.declaration.settings.size(), 1);

			// A header needing a newer plugin lists the mod without settings, and is no reason to
			// try the next source (4.6)
			run.BeginCase("FindModDeclaration: a declaration that needs a newer plugin");
			CHECK(run, WriteTestFile(own, MakeDeclaration("Foo from its file", "MinimumLevel=2\n")));
			CHECK(run, FindModDeclaration(foo, found));
			CHECK_EQUAL(run, found.origin, DeclarationOrigin::File);
			CHECK(run, found.declaration.needsNewerPlugin);
			CHECK(run, found.declaration.settings.empty());
		}

		void TestBuiltInEntries(TestRun& run, TestFolder const& folder)
		{
			run.BeginCase("FindModDeclaration built-in: the case's folder");
			std::string plugins;
			if (!MakeCaseFolder(run, folder, "BuiltIn", plugins))
			{
				return;
			}

			PluginDll autoSave = MakeDll(plugins, "SC4AutoSave.dll");
			std::string const own = JoinPath(plugins, "SC4AutoSave.OptionsAPI.ini");
			CHECK(run, WriteTestFile(autoSave.path, DLL_BYTES));

			// No file beside it: SC4 Options API's entry, whose range a DLL without a version
			// resource is outside of (6.4)
			run.BeginCase("FindModDeclaration built-in: SC4AutoSave by its file name");
			ModDeclaration found;
			CHECK(run, FindModDeclaration(autoSave, found));
			CHECK_EQUAL(run, found.origin, DeclarationOrigin::BuiltIn);
			CHECK(run, found.sourcePath.empty());
			CHECK(run, found.sourceName.empty());
			CHECK_EQUAL(run, found.declaration.name, "SC4AutoSave");
			CHECK_EQUAL(run, found.declaration.dll, "SC4AutoSave.dll");
			CHECK_EQUAL(run, found.rowsLeftOut, 0);
			CHECK(run, !found.isKnownBuild);

			run.BeginCase("FindModDeclaration built-in: the version range");
			SetVersion(autoSave, 1, 2, "SC4AutoSave.dll");
			CHECK(run, FindModDeclaration(autoSave, found));
			CHECK(run, found.isKnownBuild);
			SetVersion(autoSave, 1, 3, "SC4AutoSave.dll");
			CHECK(run, FindModDeclaration(autoSave, found));
			CHECK(run, !found.isKnownBuild);

			// The mod's own file outranks the entry (2.1), and its build is its own business
			run.BeginCase("FindModDeclaration built-in: a file beside the DLL wins");
			CHECK(run, WriteTestFile(own, MakeDeclaration("Auto Save, its own", "")));
			CHECK(run, FindModDeclaration(autoSave, found));
			CHECK_EQUAL(run, found.origin, DeclarationOrigin::File);
			CHECK_EQUAL(run, found.declaration.name, "Auto Save, its own");
			CHECK(run, found.isKnownBuild);

			// A file that is not used leaves the entry, with its note kept
			run.BeginCase("FindModDeclaration built-in: an unused file falls back to the entry");
			CHECK(run, WriteTestFile(own, NO_FORMAT_DECLARATION));
			CHECK(run, FindModDeclaration(autoSave, found));
			CHECK_EQUAL(run, found.origin, DeclarationOrigin::BuiltIn);
			CHECK_EQUAL(run, found.unusedNotes.size(), 1);
			CHECK(run, DeleteFileW(WidenUtf8(own).c_str()) != FALSE);

			// The OriginalFilename survives a renamed DLL; the entry's hard-coded File stays
			run.BeginCase("FindModDeclaration built-in: a renamed DLL by its OriginalFilename");
			PluginDll renamed = MakeDll(plugins, "zz_AutoSave.dll");
			SetVersion(renamed, 1, 2, "SC4AutoSave.dll");
			CHECK(run, FindModDeclaration(renamed, found));
			CHECK_EQUAL(run, found.origin, DeclarationOrigin::BuiltIn);
			CHECK_EQUAL(run, found.declaration.name, "SC4AutoSave");
			CHECK(run, found.isKnownBuild);
			if (CHECK(run, !found.declaration.settings.empty()))
			{
				CHECK_EQUAL(run, found.declaration.settings[0].file, "SC4AutoSave.ini");
			}

			// An entry without File reads the renamed DLL's own ini, its loader ini too
			run.BeginCase("FindModDeclaration built-in: a renamed SCD3D11 reads its own ini");
			PluginDll renderer = MakeDll(plugins, "zz_SCD3D11.dll");
			SetVersion(renderer, 0, 5, "SCD3D11.dll");
			CHECK(run, FindModDeclaration(renderer, found));
			CHECK_EQUAL(run, found.origin, DeclarationOrigin::BuiltIn);
			DeclaredSetting const* const vsync = FindRow(run, found.declaration, "VSync");
			if (vsync != nullptr)
			{
				CHECK_EQUAL(run, vsync->file, "zz_SCD3D11.ini");
			}

			std::vector<SettingsFileFacts> const rendererFiles = ReadSettingsFiles(found.declaration, renderer.path);
			if (CHECK_EQUAL(run, rendererFiles.size(), 1))
			{
				CHECK(run, rendererFiles[0].isLoaderIni);
			}

			// A DLL renamed to an entry's name whose version resource names another file is
			// another mod; any other name has no entry at all
			run.BeginCase("FindModDeclaration built-in: none for other DLLs");
			PluginDll impostor = MakeDll(plugins, "SC4AutoSave.dll");
			SetVersion(impostor, 1, 2, "Other.dll");
			CHECK(run, !FindModDeclaration(impostor, found));
			CHECK_EQUAL(run, found.origin, DeclarationOrigin::None);
			CHECK(run, !FindModDeclaration(MakeDll(plugins, "Bar.dll"), found));

			// Case is ignored, as Windows ignores it in file names
			run.BeginCase("FindModDeclaration built-in: the file name in another case");
			CHECK(run, FindModDeclaration(MakeDll(plugins, "sc4autosave.DLL"), found));
			CHECK_EQUAL(run, found.origin, DeclarationOrigin::BuiltIn);
		}

		void TestKnownBuild(TestRun& run, TestFolder const& folder)
		{
			run.BeginCase("isKnownBuild: the case's folder");
			std::string plugins;
			if (!MakeCaseFolder(run, folder, "Builds", plugins))
			{
				return;
			}

			PluginDll const dll = MakeDll(plugins, "Hashed.dll");
			std::string const own = JoinPath(plugins, "Hashed.OptionsAPI.ini");
			std::string secondSha256;
			CHECK(run, HashBytesSha256(SECOND_BUILD, secondSha256));

			// The DLL's bytes hashed against the declaration's list, in either case of hex digits
			run.BeginCase("isKnownBuild: DllSha256 of the DLL there");
			CHECK(run, WriteTestFile(dll.path, FIRST_BUILD));
			CHECK(run, WriteTestFile(own, MakeDeclaration("Hashed", "DllSha256=" + std::string(FIRST_BUILD_SHA256) + "\n")));
			ModDeclaration found;
			CHECK(run, FindModDeclaration(dll, found));
			CHECK(run, found.isKnownBuild);
			CHECK(run, WriteTestFile(own, MakeDeclaration("Hashed", "DllSha256=" + ToUpperAscii(std::string(FIRST_BUILD_SHA256)) + "\n")));
			CHECK(run, FindModDeclaration(dll, found));
			CHECK(run, found.isKnownBuild);

			run.BeginCase("isKnownBuild: another build's hash");
			CHECK(run, WriteTestFile(own, MakeDeclaration("Hashed", "DllSha256=" + secondSha256 + "\n")));
			CHECK(run, FindModDeclaration(dll, found));
			CHECK(run, !found.isKnownBuild);

			// The DLL replaced by another build: the hash kept for the first must not answer
			run.BeginCase("isKnownBuild: a DLL replaced is hashed again");
			CHECK(run, WriteTestFile(dll.path, SECOND_BUILD));
			CHECK(run, FindModDeclaration(dll, found));
			CHECK(run, found.isKnownBuild);
			CHECK(run, WriteTestFile(own, MakeDeclaration("Hashed", "DllSha256=" + std::string(FIRST_BUILD_SHA256) + "\nDllSha256=" + secondSha256 + "\n")));
			CHECK(run, FindModDeclaration(dll, found));
			CHECK(run, found.isKnownBuild);
			CHECK(run, WriteTestFile(dll.path, FIRST_BUILD));
			CHECK(run, FindModDeclaration(dll, found));
			CHECK(run, found.isKnownBuild);
			CHECK(run, WriteTestFile(own, MakeDeclaration("Hashed", "DllSha256=" + secondSha256 + "\n")));
			CHECK(run, FindModDeclaration(dll, found));
			CHECK(run, !found.isKnownBuild);

			// A DLL that cannot be hashed is no build the list knows
			run.BeginCase("isKnownBuild: a DLL that cannot be read");
			CHECK(run, WriteTestFile(own, MakeDeclaration("Hashed", "DllSha256=" + std::string(FIRST_BUILD_SHA256) + "\n")));
			{
				HeldFile const held(HoldWithoutSharing(dll.path));
				if (CHECK(run, held.IsOpen()))
				{
					// The hash kept for this build answers though the file cannot be read now, as
					// its size and write time are unchanged: the cache at work. A DLL gone cannot.
					CHECK(run, FindModDeclaration(dll, found));
					CHECK(run, found.isKnownBuild);
				}
			}

			CHECK(run, DeleteFileW(WidenUtf8(dll.path).c_str()) != FALSE);
			CHECK(run, FindModDeclaration(dll, found));
			CHECK(run, !found.isKnownBuild);

			// Without DllSha256 or a range every build is known, and nothing is hashed
			run.BeginCase("isKnownBuild: no range and no hashes");
			CHECK(run, WriteTestFile(own, MakeDeclaration("Hashed", "")));
			CHECK(run, FindModDeclaration(dll, found));
			CHECK(run, found.isKnownBuild);
		}

		void TestSettingsFiles(TestRun& run, TestFolder const& folder)
		{
			run.BeginCase("SettingsFilePathOf: the DLL's folder and the name");
			CHECK_EQUAL(run, SettingsFilePathOf("C:\\Plugins\\Foo.dll", "Foo.ini"), "C:\\Plugins\\Foo.ini");
			CHECK_EQUAL(run, SettingsFilePathOf("C:/Plugins/Foo.dll", "Other.ini"), "C:/Plugins/Other.ini");
			CHECK_EQUAL(run, SettingsFilePathOf("D:\\My.Folder\\Foo.dll", "Foo.ini"), "D:\\My.Folder\\Foo.ini");
			CHECK_EQUAL(run, SettingsFilePathOf("Foo.dll", "Foo.ini"), "Foo.ini");

			run.BeginCase("ReadSettingsFiles: the case's folder");
			std::string plugins;
			if (!MakeCaseFolder(run, folder, "Files", plugins))
			{
				return;
			}

			// Rows in four files, one named twice in another case, one Hidden, one the DLL's
			// loader ini; a heading, which names no file
			Declaration const declaration = ParseForTest(run,
				"[OptionsAPI]\nFormat=1\nDll=Foo.dll\nSection=Main\n"
				"\n[Title]\nKind=Heading\nLabel=Title\n"
				"\n[First]\nKind=Checkbox\nLabel=First\nFile=A.ini\nDefault=true\n"
				"\n[Second]\nKind=Checkbox\nLabel=Second\nFile=b.ini\nDefault=true\n"
				"\n[Third]\nKind=Checkbox\nLabel=Third\nFile=a.INI\nDefault=true\n"
				"\n[Secret]\nKind=Checkbox\nLabel=Secret\nFile=C.ini\nDefault=true\nHidden=yes\n"
				"\n[Loader]\nKind=Checkbox\nLabel=Loader\nDefault=true\n",
				"Foo.dll");
			std::string const dllPath = JoinPath(plugins, "Foo.dll");
			std::string const aPath = JoinPath(plugins, "A.ini");
			std::string const bPath = JoinPath(plugins, "b.ini");
			std::string const cPath = JoinPath(plugins, "C.ini");
			std::string const loaderPath = JoinPath(plugins, "Foo.ini");
			CHECK(run, WriteTestFile(dllPath, DLL_BYTES));
			CHECK(run, WriteTestFile(aPath, "[Main]\r\nFirst=false\r\n"));
			CHECK(run, WriteTestFile(JoinPath(plugins, "b_sc4pacnew.ini"), "[Main]\nSecond=false\n"));
			CHECK(run, WriteTestFile(loaderPath, "[Admin]\nEnabled=true\n"));
			CHECK(run, SetReadOnly(loaderPath, true));

			run.BeginCase("ReadSettingsFiles: one per name, in the rows' order");
			std::vector<SettingsFileFacts> files = ReadSettingsFiles(declaration, dllPath);
			if (CHECK_EQUAL(run, files.size(), 4))
			{
				CHECK_EQUAL(run, files[0].name, "A.ini");
				CHECK_EQUAL(run, files[1].name, "b.ini");
				CHECK_EQUAL(run, files[2].name, "C.ini");
				CHECK_EQUAL(run, files[3].name, "Foo.ini");
				CHECK_EQUAL(run, files[0].path, aPath);
				CHECK_EQUAL(run, files[1].path, bPath);
				CHECK_EQUAL(run, files[2].path, cPath);
				CHECK_EQUAL(run, files[3].path, loaderPath);

				run.BeginCase("ReadSettingsFiles: a file there, read whole");
				CHECK(run, files[0].isPresent);
				CHECK(run, files[0].isRead);
				CHECK_EQUAL(run, files[0].bytes, "[Main]\r\nFirst=false\r\n");
				CHECK(run, files[0].readProblem.empty());
				CHECK(run, !files[0].isReadOnlyAttribute);
				CHECK(run, !files[0].isAccessDenied);
				CHECK(run, !files[0].isLoaderIni);
				CHECK(run, !files[0].hasPacnew);

				run.BeginCase("ReadSettingsFiles: missing, with sc4pac's copy");
				CHECK(run, !files[1].isPresent);
				CHECK(run, !files[1].isRead);
				CHECK(run, files[1].hasPacnew);
				CHECK(run, files[1].isPacnewRead);
				CHECK_EQUAL(run, files[1].pacnewBytes, "[Main]\nSecond=false\n");

				run.BeginCase("ReadSettingsFiles: missing, without a copy");
				CHECK(run, !files[2].isPresent);
				CHECK(run, !files[2].hasPacnew);
				CHECK(run, !files[2].isPacnewRead);
				CHECK(run, files[2].readProblem.empty());

				run.BeginCase("ReadSettingsFiles: the loader ini, read-only");
				CHECK(run, files[3].isLoaderIni);
				CHECK(run, files[3].isPresent);
				CHECK(run, files[3].isRead);
				CHECK(run, files[3].isReadOnlyAttribute);
				CHECK_EQUAL(run, files[3].bytes, "[Admin]\nEnabled=true\n");
			}

			CHECK(run, SetReadOnly(loaderPath, false));

			// Held by another program without sharing: there, not read, and why
			run.BeginCase("ReadSettingsFiles: a file in use");
			{
				HeldFile const held(HoldWithoutSharing(aPath));
				if (CHECK(run, held.IsOpen()))
				{
					files = ReadSettingsFiles(declaration, dllPath);
					if (CHECK_EQUAL(run, files.size(), 4))
					{
						CHECK(run, files[0].isPresent);
						CHECK(run, !files[0].isRead);
						CHECK(run, files[0].bytes.empty());
						CHECK_EQUAL(run, files[0].readProblem, DescribeWindowsErrorInsideBrackets(ERROR_SHARING_VIOLATION));
						CHECK(run, !files[0].isAccessDenied);
					}
				}
			}

			// A copy held the same way is there and not read
			run.BeginCase("ReadSettingsFiles: a copy in use");
			{
				HeldFile const held(HoldWithoutSharing(JoinPath(plugins, "b_sc4pacnew.ini")));
				if (CHECK(run, held.IsOpen()))
				{
					files = ReadSettingsFiles(declaration, dllPath);
					if (CHECK_EQUAL(run, files.size(), 4))
					{
						CHECK(run, files[1].hasPacnew);
						CHECK(run, !files[1].isPacnewRead);
					}
				}
			}

			// A file over 1 MiB is there and not read (6.2 rule 1)
			run.BeginCase("ReadSettingsFiles: a file over 1 MiB");
			CHECK(run, WriteTestFile(aPath, std::string(MAXIMUM_INI_BYTES + 1, ';')));
			files = ReadSettingsFiles(declaration, dllPath);
			if (CHECK_EQUAL(run, files.size(), 4))
			{
				CHECK(run, files[0].isPresent);
				CHECK(run, !files[0].isRead);
				CHECK_EQUAL(run, files[0].readProblem, "it is over 1 MiB");
			}

			// A declaration without storing rows names no file
			run.BeginCase("ReadSettingsFiles: no storing rows");
			Declaration const headingOnly = ParseForTest(run, "[OptionsAPI]\nFormat=1\nDll=Foo.dll\n\n[Title]\nKind=Heading\nLabel=Title\n", "Foo.dll");
			CHECK(run, ReadSettingsFiles(headingOnly, dllPath).empty());
		}

		void TestSettingsFileState(TestRun& run, TestFolder const& folder)
		{
			run.BeginCase("SettingsFileState: the case's folder");
			std::string plugins;
			if (!MakeCaseFolder(run, folder, "FileState", plugins))
			{
				return;
			}

			// A checkbox that reads 1 and 0 too, with case, as SC4AutoSave's rows do
			Declaration const declaration = ParseForTest(run,
				"[OptionsAPI]\nFormat=1\nDll=Auto.dll\nFile=Auto.ini\nSection=AutoSave\nMatchCase=yes\n"
				"\n[FastSave]\nKind=Checkbox\nLabel=Fast save\nReadOn=1\nReadOff=0\nDefault=true\n",
				"Auto.dll");
			std::string const target = JoinPath(plugins, "Auto.ini");
			std::string const copy = JoinPath(plugins, "Auto_sc4pacnew.ini");
			SettingsFileState state;
			state.AddRows(ToUpperAscii(target), declaration.settings);
			PendingEdit const fastOn = MakeEdit("AutoSave", "FastSave", "true", NameMatch::WithCase);
			PendingEdit const fastOff = MakeEdit("AutoSave", "FastSave", "false", NameMatch::WithCase);

			// The row's rules decide, so "true" over a file's 1 changes nothing, where a plain
			// comparison of the text would keep the edit; the path compares without case
			run.BeginCase("SettingsFileState: a row's key, by the row's rules");
			if (CHECK(run, WriteTestFile(target, "[AutoSave]\r\nFastSave=1\r\nOther=abc\r\n")))
			{
				CHECK(run, state.IsHeldNow(target, fastOn));
				CHECK(run, !state.IsHeldNow(target, fastOff));
			}

			// Missing, the copy's value is what the page shows, and what a creation would write
			run.BeginCase("SettingsFileState: a row's key while the file is missing");
			CHECK(run, DeleteFileW(WidenUtf8(target).c_str()) != FALSE);
			if (CHECK(run, WriteTestFile(copy, "[AutoSave]\nFastSave=0\n")))
			{
				CHECK(run, state.IsHeldNow(target, fastOff));
				CHECK(run, !state.IsHeldNow(target, fastOn));
			}

			CHECK(run, DeleteFileW(WidenUtf8(copy).c_str()) != FALSE);

			// A key no row names is compared as written, through the edit's comment rule
			run.BeginCase("SettingsFileState: a key no row names");
			if (CHECK(run, WriteTestFile(target, "[AutoSave]\r\nFastSave=1\r\nOther=abc\r\n")))
			{
				CHECK(run, state.IsHeldNow(target, MakeEdit("AutoSave", "Other", "abc", NameMatch::WithCase)));
				CHECK(run, !state.IsHeldNow(target, MakeEdit("AutoSave", "Other", "ABC", NameMatch::WithCase)));

				// Under the row's MatchCase a key in another case is another key, which no row names
				CHECK(run, !state.IsHeldNow(target, MakeEdit("AutoSave", "fastsave", "true", NameMatch::WithCase)));
			}

			// A switch is the game's, read by its loader's rule (IsEnabledForGame): "FALSE" is off
			// in any case, and so is exactly 0, which no comparison of the text with "false"
			// would say; a comment after false is part of the value to the game, so it loads
			run.BeginCase("SettingsFileState: a switch");
			std::string const loaderIni = JoinPath(plugins, "Auto.ini");
			if (CHECK(run, WriteTestFile(loaderIni, "[AutoSave]\r\nFastSave=1\r\n[Admin]\r\nEnabled=FALSE\r\n")))
			{
				CHECK(run, state.IsHeldNow(loaderIni, MakeSwitchEdit(false)));
				CHECK(run, !state.IsHeldNow(loaderIni, MakeSwitchEdit(true)));
			}

			run.BeginCase("SettingsFileState: a switch at 0");
			if (CHECK(run, WriteTestFile(loaderIni, "[AutoSave]\r\nFastSave=1\r\n[Admin]\r\nEnabled=0\r\n")))
			{
				CHECK(run, state.IsHeldNow(loaderIni, MakeSwitchEdit(false)));
				CHECK(run, !state.IsHeldNow(loaderIni, MakeSwitchEdit(true)));
			}

			run.BeginCase("SettingsFileState: a switch at false with a comment");
			if (CHECK(run, WriteTestFile(loaderIni, "[AutoSave]\r\nFastSave=1\r\n[Admin]\r\nEnabled=false ; off for now\r\n")))
			{
				CHECK(run, state.IsHeldNow(loaderIni, MakeSwitchEdit(true)));
				CHECK(run, !state.IsHeldNow(loaderIni, MakeSwitchEdit(false)));
			}

			// Rows added again for the same file join the ones known
			run.BeginCase("SettingsFileState: rows added twice for one file");
			Declaration const more = ParseForTest(run,
				"[OptionsAPI]\nFormat=1\nDll=Auto.dll\nFile=Auto.ini\nSection=AutoSave\nMatchCase=yes\n"
				"\n[Paused]\nKind=Checkbox\nLabel=Paused\nKey=IgnoreTimePaused\nReadOn=1\nReadOff=0\nDefault=true\n",
				"Auto.dll");
			state.AddRows(target, more.settings);
			if (CHECK(run, WriteTestFile(target, "[AutoSave]\r\nFastSave=1\r\nIgnoreTimePaused=0\r\n")))
			{
				CHECK(run, state.IsHeldNow(target, MakeEdit("AutoSave", "IgnoreTimePaused", "false", NameMatch::WithCase)));
				CHECK(run, state.IsHeldNow(target, fastOn));
			}

			// A file no row is known for is the plain comparison's
			run.BeginCase("SettingsFileState: a file no row is known for");
			std::string const other = JoinPath(plugins, "Other.ini");
			if (CHECK(run, WriteTestFile(other, "[AutoSave]\nFastSave=1\n")))
			{
				CHECK(run, !state.IsHeldNow(other, fastOn));
				CHECK(run, state.IsHeldNow(other, MakeEdit("AutoSave", "FastSave", "1", NameMatch::WithCase)));
			}
		}

		void TestRunningValueStore(TestRun& run)
		{
			RunningValueStore store;
			std::string const fooPath = "C:\\Plugins\\Foo.dll";
			std::string const barPath = "C:\\Plugins\\Bar.dll";

			run.BeginCase("RunningValueStore: a DLL not recorded has none");
			CHECK(run, store.Find(fooPath).empty());

			run.BeginCase("RunningValueStore: recorded, found by the path in any case");
			store.Record(fooPath, { { "Speed", "5" }, { "Mode", "Auto" } });
			std::vector<RunningValue> values = store.Find(ToUpperAscii(fooPath));
			CHECK_EQUAL(run, values.size(), 2);
			CHECK_EQUAL(run, FindValue(values, "Speed"), "5");
			CHECK_EQUAL(run, FindValue(values, "Mode"), "Auto");
			CHECK(run, store.Find(barPath).empty());

			run.BeginCase("RunningValueStore: recorded again, replaced");
			store.Record(ToUpperAscii(fooPath), { { "Speed", "6" } });
			values = store.Find(fooPath);
			CHECK_EQUAL(run, values.size(), 1);
			CHECK_EQUAL(run, FindValue(values, "Speed"), "6");

			// A Now row saved moves on; its ID in any case
			run.BeginCase("RunningValueStore: MoveOn a known row");
			store.MoveOn(fooPath, "speed", "7");
			values = store.Find(fooPath);
			CHECK_EQUAL(run, values.size(), 1);
			CHECK_EQUAL(run, FindValue(values, "Speed"), "7");

			run.BeginCase("RunningValueStore: MoveOn a row not known");
			store.MoveOn(fooPath, "Mode", "Off");
			values = store.Find(fooPath);
			CHECK_EQUAL(run, values.size(), 2);
			CHECK_EQUAL(run, FindValue(values, "Mode"), "Off");

			run.BeginCase("RunningValueStore: MoveOn a DLL not recorded");
			store.MoveOn(barPath, "Level", "3");
			values = store.Find(barPath);
			CHECK_EQUAL(run, values.size(), 1);
			CHECK_EQUAL(run, FindValue(values, "Level"), "3");
			CHECK_EQUAL(run, store.Find(fooPath).size(), 2);
		}

		void TestOptionsApiDeclaration(TestRun& run, TestFolder const& folder)
		{
			// The log opened at the start: the row is Now, applied after the window closes
			run.BeginCase("FindOptionsApiDeclaration: with the log open");
			ModDeclaration found = FindOptionsApiDeclaration(true);
			CHECK_EQUAL(run, found.origin, DeclarationOrigin::BuiltIn);
			CHECK_EQUAL(run, found.declaration.name, "SC4 Options API");
			CHECK_EQUAL(run, found.declaration.dll, "SC4OptionsAPI.dll");
			CHECK(run, found.sourcePath.empty());
			CHECK(run, found.isKnownBuild);
			CHECK_EQUAL(run, found.rowsLeftOut, 0);
			DeclaredSetting const* row = FindRow(run, found.declaration, LOG_LEVEL_ID);
			if (row != nullptr)
			{
				CHECK_EQUAL(run, row->effect, SettingEffect::Now);
				CHECK_EQUAL(run, row->file, "SC4OptionsAPI.ini");
				CHECK_EQUAL(run, row->section, "Logging");
				CHECK_EQUAL(run, row->key, "LogLevel");
			}

			// Not opened at the start, the log cannot take a level now, so the row waits
			run.BeginCase("FindOptionsApiDeclaration: without the log open");
			found = FindOptionsApiDeclaration(false);
			CHECK_EQUAL(run, found.origin, DeclarationOrigin::BuiltIn);
			row = FindRow(run, found.declaration, LOG_LEVEL_ID);
			if (row != nullptr)
			{
				CHECK_EQUAL(run, row->effect, SettingEffect::NextStart);
			}

			// Its file beside our own DLL, whatever that DLL is called
			run.BeginCase("FindOptionsApiDeclaration: its file beside our DLL");
			std::vector<SettingsFileFacts> const files = ReadSettingsFiles(found.declaration, folder.Join("Elsewhere\\Renamed.dll"));
			if (CHECK_EQUAL(run, files.size(), 1))
			{
				CHECK_EQUAL(run, files[0].path, folder.Join("Elsewhere\\SC4OptionsAPI.ini"));
				CHECK(run, !files[0].isLoaderIni);
				CHECK(run, !files[0].isPresent);
			}
		}

		void TestRecordRunningValues(TestRun& run, TestFolder const& folder)
		{
			run.BeginCase("RecordRunningValues: the case's folder");
			std::string plugins;
			if (!MakeCaseFolder(run, folder, "Running", plugins))
			{
				return;
			}

			// SC4AutoSave with a partial file: the keys it has, and what the mod runs on for the
			// rest; a DLL without settings; another copy of SC4 Options API, with a file beside
			// it that would give it settings; and our own DLL with its ini
			PluginDll autoSave = MakeDll(plugins, "SC4AutoSave.dll");
			SetVersion(autoSave, 1, 2, "SC4AutoSave.dll");
			PluginDll const bar = MakeDll(plugins, "Bar.dll");
			PluginDll copy = MakeDll(plugins, "Copy.dll");
			copy.isOptionsApiCopy = true;
			std::string const ownPath = JoinPath(plugins, "SC4OptionsAPI.dll");
			CHECK(run, WriteTestFile(autoSave.path, DLL_BYTES));
			CHECK(run, WriteTestFile(bar.path, DLL_BYTES));
			CHECK(run, WriteTestFile(copy.path, DLL_BYTES));
			CHECK(run, WriteTestFile(ownPath, DLL_BYTES));
			CHECK(run, WriteTestFile(JoinPath(plugins, "SC4AutoSave.ini"), "[AutoSave]\r\nIntervalInMinutes=20\r\nFastSave=0\r\n"));
			CHECK(run, WriteTestFile(JoinPath(plugins, "Copy.OptionsAPI.ini"), MakeDeclaration("Copy", "")));
			CHECK(run, WriteTestFile(JoinPath(plugins, "Copy.ini"), "[Main]\nSpeed=7\n"));
			CHECK(run, WriteTestFile(JoinPath(plugins, "SC4OptionsAPI.ini"), "[Logging]\r\nLogLevel=warn\r\n"));

			RecordRunningValues({ autoSave, bar, copy }, ownPath);

			// Each row in its own spelling, a missing key at WhenMissing, the Hidden row too
			run.BeginCase("RecordRunningValues: a mod's rows as its files hold them");
			std::vector<RunningValue> values = GetRunningValues().Find(autoSave.path);
			CHECK_EQUAL(run, values.size(), 4);
			CHECK_EQUAL(run, FindValue(values, "IntervalInMinutes"), "20");
			CHECK_EQUAL(run, FindValue(values, "FastSave"), "false");
			CHECK_EQUAL(run, FindValue(values, "IgnoreTimePaused"), "true");
			CHECK_EQUAL(run, FindValue(values, "LogSaveEvents"), "true");

			run.BeginCase("RecordRunningValues: nothing for a DLL without settings or another copy");
			CHECK(run, GetRunningValues().Find(bar.path).empty());
			CHECK(run, GetRunningValues().Find(copy.path).empty());

			// Our own row runs at the level the log was opened at, not what the file holds by
			// now: the test program never opens the log, so it runs at off, though the file says
			// warn (as after a start that applied the queue to SC4OptionsAPI.ini)
			run.BeginCase("RecordRunningValues: our own log level is the log's, under our DLL's path");
			values = GetRunningValues().Find(ownPath);
			CHECK_EQUAL(run, values.size(), 1);
			CHECK_EQUAL(run, FindValue(values, "LogLevel"), GetLogLevelName(GetLogLevel()));
			CHECK_EQUAL(run, FindValue(values, "LogLevel"), "off");

			// Whether or not the file is there or can be read, as the log's level is known
			run.BeginCase("RecordRunningValues: our own log level without the file");
			std::string const ownIni = JoinPath(plugins, "SC4OptionsAPI.ini");
			CHECK(run, DeleteFileW(WidenUtf8(ownIni).c_str()) != FALSE);
			GetRunningValues().Record(ownPath, std::vector<RunningValue>());
			RecordRunningValues({}, ownPath);
			CHECK_EQUAL(run, FindValue(GetRunningValues().Find(ownPath), "LogLevel"), "off");

			run.BeginCase("RecordRunningValues: our own log level with the file in use");
			CHECK(run, WriteTestFile(ownIni, "[Logging]\r\nLogLevel=debug\r\n"));
			{
				HeldFile const held(HoldWithoutSharing(ownIni));
				if (CHECK(run, held.IsOpen()))
				{
					GetRunningValues().Record(ownPath, std::vector<RunningValue>());
					RecordRunningValues({}, ownPath);
					values = GetRunningValues().Find(ownPath);
					CHECK_EQUAL(run, values.size(), 1);
					CHECK_EQUAL(run, FindValue(values, "LogLevel"), "off");
				}
			}

			// Without our path nothing is kept for us, and the rest stands. Without the guard
			// the registry would read SC4OptionsAPI.ini from the current folder and keep its
			// values under an empty path, which is what the first check catches; the sentinel
			// shows our own entry is left as it was.
			run.BeginCase("RecordRunningValues: our own DLL's path unknown");
			GetRunningValues().Record(ownPath, { { "LogLevel", "sentinel" } });
			RecordRunningValues({ autoSave }, std::string());
			CHECK(run, GetRunningValues().Find(std::string()).empty());
			CHECK_EQUAL(run, FindValue(GetRunningValues().Find(ownPath), "LogLevel"), "sentinel");
			CHECK_EQUAL(run, GetRunningValues().Find(autoSave.path).size(), 4);
		}

		void TestLogLevel(TestRun& run)
		{
			// The test program never opens the log, as opening it would write
			// SC4OptionsAPI.log beside the program: so no level can be set now, as in a game
			// whose start found LogLevel=off
			run.BeginCase("LogSetLevel: no log opened at the start");
			CHECK(run, !IsLogOpen());
			CHECK(run, !LogSetLevel(LOG_LEVEL_DEBUG));
			CHECK(run, !LogSetLevel(LOG_LEVEL_OFF));
			CHECK(run, !IsLogOpen());
			CHECK(run, !IsLogged(LOG_LEVEL_ERROR));

			// Never opened, the log runs at off, and a refused level changes nothing
			run.BeginCase("GetLogLevel: no log opened at the start");
			CHECK_EQUAL(run, GetLogLevel(), LOG_LEVEL_OFF);
			CHECK(run, !LogSetLevel(LOG_LEVEL_INFO));
			CHECK_EQUAL(run, GetLogLevel(), LOG_LEVEL_OFF);

			// Each level by the name the ini and ParseLogLevel use; a number past off lets no
			// line through, so it is named off
			run.BeginCase("GetLogLevelName: every level");
			CHECK_EQUAL(run, GetLogLevelName(LOG_LEVEL_DEBUG), "debug");
			CHECK_EQUAL(run, GetLogLevelName(LOG_LEVEL_INFO), "info");
			CHECK_EQUAL(run, GetLogLevelName(LOG_LEVEL_WARN), "warn");
			CHECK_EQUAL(run, GetLogLevelName(LOG_LEVEL_ERROR), "error");
			CHECK_EQUAL(run, GetLogLevelName(LOG_LEVEL_OFF), "off");

			// LogLevel's underlying type is uint32_t, so any number of it is a value the enum
			// can hold, and one past off stands for a level a caller made up
			CHECK_EQUAL(run, GetLogLevelName(static_cast<LogLevel>(LOG_LEVEL_OFF + 1)), "off");
			for (uint32_t index = LOG_LEVEL_DEBUG; index <= LOG_LEVEL_OFF; ++index)
			{
				// The names are listed in the enum's order, so each index is a level
				LogLevel const level = static_cast<LogLevel>(index);
				LogLevel parsed = LOG_LEVEL_DEBUG;
				CHECK(run, ParseLogLevel(GetLogLevelName(level), &parsed));
				CHECK_EQUAL(run, parsed, level);
			}
		}
	}

	//// Public API

	void RunModRegistryTests(TestRun& run)
	{
		// The log's own cases first, before anything else could open it
		TestLogLevel(run);
		TestRunningValueStore(run);

		// The folder goes, with everything in it, when this function returns, whatever the
		// checks found
		run.BeginCase("ModRegistry: a fresh folder under the temp folder");
		TestFolder const folder("ModRegistry");
		if (!CHECK(run, folder.IsReady()))
		{
			return;
		}

		TestDeclarationSources(run, folder);
		TestBuiltInEntries(run, folder);
		TestKnownBuild(run, folder);
		TestSettingsFiles(run, folder);
		TestSettingsFileState(run, folder);
		TestOptionsApiDeclaration(run, folder);
		TestRecordRunningValues(run, folder);
	}
}
