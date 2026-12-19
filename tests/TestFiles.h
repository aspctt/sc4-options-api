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

#include "IniFiles.h"
#include "WriteJournal.h"

#include <windows.h>

#include <stddef.h>

#include <string>
#include <string_view>

/**
 * Files on disk for the tests that need them, tests/IniFilesTests.cpp and
 * tests/QueueStoreTests.cpp: a fresh folder under the temp folder, and small reads, writes and
 * checks made straight through Windows rather than through the code under test, so a fault in
 * src/IniFiles.cpp cannot hide itself behind its own reader.
 *
 * Includes <windows.h>, so a test file that defines _WIN32_WINNT for MinGW does it before
 * including this header, as src/IniFiles.cpp explains.
 */
namespace optionsapi
{
	//// Types

	/**
	 * A fresh folder under the temp folder for one test module's run, removed with everything
	 * in it when it goes out of scope. Read-only attributes are cleared on the way, so a test
	 * that stopped part way still leaves nothing behind.
	 */
	class TestFolder
	{
	public:
		/**
		 * Makes SC4OptionsAPITests-<process id>-<purpose> under the temp folder. Any folder of
		 * the same purpose whose process no longer runs, left by a run that crashed or was
		 * stopped, is removed first, as is one of this process's id, which Windows may have
		 * given such a run before. A running run's folder is never touched, so two runs side
		 * by side keep apart.
		 */
		explicit TestFolder(std::string_view purpose);
		~TestFolder(void);

		TestFolder(TestFolder const&) = delete;
		TestFolder& operator=(TestFolder const&) = delete;

		/** Whether the folder was made; nothing can run without it. */
		bool IsReady(void) const;

		/**
		 * A path inside the folder, given with backslashes. The folder's own part is the path
		 * Windows gives back for it, long names and links resolved, so a final path the code
		 * under test notes compares with a path a test built byte for byte.
		 */
		std::string Join(std::string_view relativePath) const;

	private:
		std::wstring widePath;
		std::string path;
	};

	/** Closes a handle a test opened when it goes out of scope. */
	class HeldFile
	{
	public:
		explicit HeldFile(HANDLE openedHandle);
		~HeldFile(void);

		HeldFile(HeldFile const&) = delete;
		HeldFile& operator=(HeldFile const&) = delete;

		HANDLE Get(void) const;
		bool IsOpen(void) const;

		/**
		 * Closes the handle now, before the test ends, so the code under test can open the
		 * file.
		 */
		void Close(void);

	private:
		HANDLE handle = INVALID_HANDLE_VALUE;
	};

	//// Constants

	// What ReadTestFile gives when there is no file, which no test writes
	constexpr std::string_view NO_FILE = "(no file)";

	//// Public API

	/** The path Windows gives an open handle, without its "\\?\" start, or nothing. */
	std::wstring FindHandlePath(HANDLE handle);

	/** Removes a folder with everything in it, clearing read-only attributes on the way. */
	void RemoveTree(std::wstring const& folder);

	/** A path inside a folder. */
	std::string JoinPath(std::string const& folder, std::string_view name);

	/** Makes a folder. False when it cannot, or when one is there already. */
	bool MakeFolder(std::string const& path);

	/** Writes bytes to a file, replacing one there. False when it cannot. */
	bool WriteTestFile(std::string const& path, std::string_view bytes);

	/**
	 * A file's bytes, read without the code under test, or NO_FILE when it cannot be opened,
	 * so CHECK_EQUAL shows both.
	 */
	std::string ReadTestFile(std::string const& path);

	/** Sets or clears a file's read-only attribute. False when Windows refuses. */
	bool SetReadOnly(std::string const& path, bool isReadOnly);

	/** Opens a file without sharing anything, as an editor saving it may hold it. */
	HANDLE HoldWithoutSharing(std::string const& path);

	/** How many files and folders a folder holds, so a test sees no temporary file was left. */
	size_t CountEntries(std::string const& folder);

	/** Plants a journal record, as a write that stopped halfway leaves one. */
	bool PlantRecord(IniFileWriter const& writer, JournalKind kind, std::string const& targetPath, std::string_view meantBytes, std::string const& backupPath);

	/** The first half of new bytes over old ones, as a write that stopped halfway leaves a file. */
	std::string Tear(std::string_view oldBytes, std::string_view newBytes);
}
