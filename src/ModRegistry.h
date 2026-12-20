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

#include "Declarations.h"
#include "PendingWrites.h"
#include "PluginDlls.h"
#include "QueueStore.h"
#include "SettingsPage.h"

#include <stddef.h>
#include <stdint.h>

#include <string>
#include <string_view>
#include <vector>

/**
 * Where each mod's settings come from (docs/mod-options.md 2.1, 4.1 and 6.4): a declaration
 * file beside its DLL, else SC4 Options API's built-in entry for it; registrations from code
 * join in plan step 8. Also the files a declaration's rows use, read for a page, the values
 * each row ran with at the start (2.4), and the rows' own rules for the queue's merging.
 *
 * Reads files and hashes DLLs, but never calls the game: the DLLs come in as PluginDll, so
 * tests/ runs every case in a temporary folder.
 */
namespace optionsapi
{
	//// Types

	/** Where a page's declaration came from, most important first (2.1). */
	enum class DeclarationOrigin : uint32_t
	{
		// None: the mod is listed without settings
		None,

		// SC4 Options API's built-in entry (BuiltInDeclarations.h)
		BuiltIn,

		// <DLL name>.OptionsAPI.ini, or sc4pac's <DLL name>.OptionsAPI_sc4pacnew.ini, beside it
		File,

		// RegisterMod, from plan step 8 on
		Code,
	};

	/** A mod's declaration as SC4 Options API finds it now. */
	struct ModDeclaration
	{
		DeclarationOrigin origin = DeclarationOrigin::None;

		// The declaration file's full path and name; empty for a built-in entry
		std::string sourcePath;
		std::string sourceName;

		// The declaration in use and its problems, which the log names by line and field
		Declaration declaration;
		std::vector<DeclarationProblem> problems;

		// How many of its rows it left out (problems of weight RowLeftOut)
		size_t rowsLeftOut = 0;

		// A whole sentence for each declaration file beside the DLL that was not used:
		// "SC4Foo.OptionsAPI.ini was not used: line 3, Format: ... See SC4OptionsAPI.log." (4.6)
		std::vector<std::string> unusedNotes;

		// Whether the DLL's build is one the declaration was checked against (IsKnownBuild,
		// hashing the DLL only when the declaration lists DllSha256)
		bool isKnownBuild = true;
	};

	/**
	 * Answers whether an edit changes nothing in its target file, as the queue's merging asks
	 * (PendingWrites.h): an edit of a row's key by the row's rules (IsEditHeldByRow), reading
	 * the file and sc4pac's copy each time it is asked; a loader ini's switch, and a key no row
	 * known here names, as DiskFileState answers.
	 */
	class SettingsFileState final : public TargetFileState
	{
	public:
		/** Makes the rows of a declaration whose values live in a file known by its full path. */
		void AddRows(std::string const& targetPath, std::vector<DeclaredSetting> const& rows);

		bool IsHeldNow(std::string_view targetPath, PendingEdit const& edit) override;

	private:
		struct FileRows
		{
			std::string path;
			std::vector<DeclaredSetting> rows;
		};

		std::vector<FileRows> files;
		DiskFileState fallback;
	};

	/**
	 * The values each mod's rows showed when the game started (2.4), by the DLL's full path
	 * and the row's ID, which tell whether a change waits for the next start. A Now row's
	 * value moves on once an Accept saved it.
	 */
	class RunningValueStore
	{
	public:
		/** Keeps the values a DLL's rows showed at the start, replacing any kept before. */
		void Record(std::string const& dllPath, std::vector<RunningValue> values);

		/** A DLL's values, empty for one not recorded (added since the start). */
		std::vector<RunningValue> Find(std::string_view dllPath) const;

		/** A Now row's value after an Accept saved it; adds the row when it was not known. */
		void MoveOn(std::string_view dllPath, std::string_view settingId, std::string const& value);

	private:
		struct ModValues
		{
			std::string dllPath;
			std::vector<RunningValue> values;
		};

		std::vector<ModValues> mods;
	};

	//// Public API

	/**
	 * Finds where a DLL's page comes from now (2.1, 4.1): <name>.OptionsAPI.ini and
	 * <name>.OptionsAPI_sc4pacnew.ini beside it, each read whole (at most 256 KiB) and parsed
	 * for this DLL; of the usable ones whose Dll fits, the higher Revision, the unsuffixed on a
	 * tie; else the built-in entry for its OriginalFilename or file name. A file not used gets
	 * a note. False when the DLL has no declaration. Logs which one each DLL uses, and each
	 * problem of the source by its line and field, once a session each, counting only lines
	 * the log's level let through: a problem added to a file since, or held back by a quieter
	 * level then, is written at a later read.
	 */
	bool FindModDeclaration(PluginDll const& dll, ModDeclaration& outDeclaration);

	/**
	 * SC4 Options API's own declaration (6.4), its built-in entry for SC4OptionsAPI.ini beside
	 * our DLL: its LogLevel row is Now when the log was open at the start (IsLogOpen), else
	 * NextStart, as opening it now would empty or create the log in a Plugins folder.
	 */
	ModDeclaration FindOptionsApiDeclaration(bool wasLogOpenAtStart);

	/** A row's file beside a DLL: the DLL's folder and the file's plain name. */
	std::string SettingsFilePathOf(std::string_view dllPath, std::string_view fileName);

	/**
	 * Reads every file a declaration's rows use, beside the DLL, one per name in the order the
	 * rows first name them, each with sc4pac's copy (PacnewPathOf) and whether it is the DLL's
	 * loader ini (LoaderIniPathOf). A file that cannot be read says why in words.
	 */
	std::vector<SettingsFileFacts> ReadSettingsFiles(Declaration const& declaration, std::string const& dllPath);

	/** The session's running values, filled by RecordRunningValues. */
	RunningValueStore& GetRunningValues(void);

	/**
	 * Called once at PreFrameWorkInit with the DLLs the session started with, and SC4 Options
	 * API's own DLL: reads each one's declaration and files and keeps what its rows show then
	 * (ReadFileValues). Our own LogLevel row keeps the level the log runs at (GetLogLevel)
	 * instead, whatever SC4OptionsAPI.ini holds or whether it could be read. Logs one debug
	 * line per row kept.
	 */
	void RecordRunningValues(std::vector<PluginDll> const& dlls, std::string const& ownDllPath);
}
