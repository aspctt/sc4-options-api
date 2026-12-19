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

// MinGW's headers hide Vista's calls, GetFinalPathNameByHandleW among them, unless told the
// oldest Windows is Vista or later, as src/IniFiles.cpp explains. It must come before the
// first header.
#if defined(__MINGW32__) && !defined(_WIN32_WINNT)
#define _WIN32_WINNT 0x0600
#endif

#include "TestFiles.h"

#include "FileHash.h"
#include "WindowsText.h"

#include <stdint.h>

namespace optionsapi
{
	//// Constants

	namespace
	{
		// The start of every test folder's name, before its process id
		constexpr std::wstring_view TEST_FOLDER_START = L"SC4OptionsAPITests-";

		// The most digits a process id has in a folder's name: a DWORD's ten
		constexpr size_t MOST_PROCESS_ID_DIGITS = 10;

		// The size of the buffer a handle's path is read into, in characters, NUL included
		constexpr DWORD HANDLE_PATH_CAPACITY = 1024;
	}

	//// Private Functions

	namespace
	{
		/**
		 * Whether a process of this id runs. One that cannot be opened for any reason but not
		 * being there counts as running, so a running test's folder is never removed.
		 */
		bool IsProcessRunning(uint32_t processId)
		{
			HANDLE const process = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, processId);
			if (process == nullptr)
			{
				return GetLastError() != ERROR_INVALID_PARAMETER;
			}

			// A process that ended stays openable while anything holds a handle to it
			DWORD exitCode = 0;
			bool const isRunning = !GetExitCodeProcess(process, &exitCode) || exitCode == STILL_ACTIVE;
			CloseHandle(process);
			return isRunning;
		}

		/**
		 * The process id in a test folder's name, SC4OptionsAPITests-<id>-<purpose>. False for
		 * any other name, so nothing else in the temp folder is ever removed.
		 */
		bool ReadFolderProcessId(std::wstring_view name, std::wstring_view purpose, uint32_t& outProcessId)
		{
			if (!name.starts_with(TEST_FOLDER_START) || name.size() <= TEST_FOLDER_START.size() + purpose.size() + 1)
			{
				return false;
			}

			// The digits between the start and "-<purpose>" at the end
			std::wstring_view const end = name.substr(name.size() - purpose.size() - 1);
			if (end[0] != L'-' || end.substr(1) != purpose)
			{
				return false;
			}

			std::wstring_view const digits = name.substr(TEST_FOLDER_START.size(), name.size() - TEST_FOLDER_START.size() - end.size());
			if (digits.empty() || digits.size() > MOST_PROCESS_ID_DIGITS)
			{
				return false;
			}

			uint64_t processId = 0;
			for (wchar_t const digit : digits)
			{
				if (digit < L'0' || digit > L'9')
				{
					return false;
				}

				// A digit's distance from '0' is 0 to 9, so the cast of the int to uint64_t is
				// exact; ten digits stay far inside 64 bits
				processId = processId * 10 + static_cast<uint64_t>(digit - L'0');
			}

			if (processId > UINT32_MAX)
			{
				return false;
			}

			// At most UINT32_MAX, checked just above, so the cast is exact
			outProcessId = static_cast<uint32_t>(processId);
			return true;
		}

		/**
		 * Removes the folders of one purpose that runs no longer running left in the temp
		 * folder, as a run that crashed or was stopped never reaches its folder's destructor.
		 */
		void RemoveLeftFolders(std::wstring const& temp, std::wstring const& purpose)
		{
			WIN32_FIND_DATAW found = {};
			std::wstring pattern = temp;
			pattern.append(TEST_FOLDER_START);
			pattern.append(L"*-");
			pattern.append(purpose);
			HANDLE const search = FindFirstFileW(pattern.c_str(), &found);
			if (search == INVALID_HANDLE_VALUE)
			{
				return;
			}

			// The pattern also matches short 8.3 names, so the long name is checked whole
			do
			{
				uint32_t processId = 0;
				bool const isFolder = (found.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0;
				if (!isFolder || !ReadFolderProcessId(found.cFileName, purpose, processId) || IsProcessRunning(processId))
				{
					continue;
				}

				RemoveTree(temp + found.cFileName);
			}
			while (FindNextFileW(search, &found));

			FindClose(search);
		}
	}

	//// Public API

	TestFolder::TestFolder(std::string_view purpose)
	{
		wchar_t temp[MAX_PATH + 1] = {};
		DWORD const length = GetTempPathW(MAX_PATH + 1, temp);
		if (length == 0 || length > MAX_PATH)
		{
			return;
		}

		// What runs that stopped part way left, then a folder of this id that an ended run
		// may have left under the same id, then a fresh one
		std::wstring const tempFolder(temp, length);
		std::wstring const widePurpose = WidenUtf8(purpose);
		RemoveLeftFolders(tempFolder, widePurpose);

		std::wstring folder = tempFolder;
		folder.append(TEST_FOLDER_START);
		folder.append(std::to_wstring(GetCurrentProcessId()));
		folder.push_back(L'-');
		folder.append(widePurpose);
		RemoveTree(folder);
		if (!CreateDirectoryW(folder.c_str(), nullptr))
		{
			return;
		}

		widePath = folder;

		// Its path as Windows gives it back, which a final path must equal: GetTempPathW may
		// give a short 8.3 name, and the folder may sit behind a link
		HeldFile const handle(CreateFileW(folder.c_str(), FILE_READ_ATTRIBUTES, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS, nullptr));
		std::wstring const finalPath = handle.IsOpen() ? FindHandlePath(handle.Get()) : std::wstring();
		path = NarrowToUtf8(finalPath.empty() ? folder : finalPath);
	}

	TestFolder::~TestFolder(void)
	{
		if (!widePath.empty())
		{
			RemoveTree(widePath);
		}
	}

	bool TestFolder::IsReady(void) const
	{
		return !path.empty();
	}

	std::string TestFolder::Join(std::string_view relativePath) const
	{
		return JoinPath(path, relativePath);
	}

	HeldFile::HeldFile(HANDLE openedHandle) : handle(openedHandle)
	{
	}

	HeldFile::~HeldFile(void)
	{
		Close();
	}

	HANDLE HeldFile::Get(void) const
	{
		return handle;
	}

	bool HeldFile::IsOpen(void) const
	{
		return handle != INVALID_HANDLE_VALUE;
	}

	void HeldFile::Close(void)
	{
		if (handle != INVALID_HANDLE_VALUE)
		{
			CloseHandle(handle);
			handle = INVALID_HANDLE_VALUE;
		}
	}

	std::wstring FindHandlePath(HANDLE handle)
	{
		wchar_t buffer[HANDLE_PATH_CAPACITY] = {};
		DWORD const length = GetFinalPathNameByHandleW(handle, buffer, HANDLE_PATH_CAPACITY, FILE_NAME_NORMALIZED | VOLUME_NAME_DOS);
		if (length == 0 || length >= HANDLE_PATH_CAPACITY)
		{
			return std::wstring();
		}

		std::wstring path(buffer, length);
		if (path.starts_with(L"\\\\?\\") && !path.starts_with(L"\\\\?\\UNC\\"))
		{
			path.erase(0, 4);
		}

		return path;
	}

	void RemoveTree(std::wstring const& folder)
	{
		WIN32_FIND_DATAW found = {};
		HANDLE const search = FindFirstFileW((folder + L"\\*").c_str(), &found);
		if (search != INVALID_HANDLE_VALUE)
		{
			do
			{
				std::wstring_view const name(found.cFileName);
				if (name == L"." || name == L"..")
				{
					continue;
				}

				std::wstring path = folder;
				path.push_back(L'\\');
				path.append(name);
				SetFileAttributesW(path.c_str(), FILE_ATTRIBUTE_NORMAL);

				// A link to a folder goes without what it points to, which is not the test's
				bool const isFolder = (found.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0;
				bool const isLink = (found.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) != 0;
				if (isFolder && !isLink)
				{
					RemoveTree(path);
				}
				else if (isFolder)
				{
					RemoveDirectoryW(path.c_str());
				}
				else
				{
					DeleteFileW(path.c_str());
				}
			}
			while (FindNextFileW(search, &found));

			FindClose(search);
		}

		RemoveDirectoryW(folder.c_str());
	}

	std::string JoinPath(std::string const& folder, std::string_view name)
	{
		std::string joined = folder;
		joined.push_back('\\');
		joined.append(name);
		return joined;
	}

	bool MakeFolder(std::string const& path)
	{
		return CreateDirectoryW(WidenUtf8(path).c_str(), nullptr) != FALSE;
	}

	bool WriteTestFile(std::string const& path, std::string_view bytes)
	{
		HeldFile const file(CreateFileW(WidenUtf8(path).c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr));
		if (!file.IsOpen())
		{
			return false;
		}

		// The test files are at most a little over a megabyte, so the size fits a DWORD
		DWORD written = 0;
		return WriteFile(file.Get(), bytes.data(), static_cast<DWORD>(bytes.size()), &written, nullptr) && written == bytes.size();
	}

	std::string ReadTestFile(std::string const& path)
	{
		HeldFile const file(CreateFileW(WidenUtf8(path).c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr));
		if (!file.IsOpen())
		{
			return std::string(NO_FILE);
		}

		// The buffer's size, 64 KiB, fits a DWORD exactly
		std::string bytes;
		char buffer[65536];
		DWORD read = 0;
		while (ReadFile(file.Get(), buffer, static_cast<DWORD>(sizeof(buffer)), &read, nullptr) && read > 0)
		{
			bytes.append(buffer, read);
		}

		return bytes;
	}

	bool SetReadOnly(std::string const& path, bool isReadOnly)
	{
		return SetFileAttributesW(WidenUtf8(path).c_str(), isReadOnly ? FILE_ATTRIBUTE_READONLY : FILE_ATTRIBUTE_NORMAL) != FALSE;
	}

	HANDLE HoldWithoutSharing(std::string const& path)
	{
		return CreateFileW(WidenUtf8(path).c_str(), GENERIC_READ, 0, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
	}

	size_t CountEntries(std::string const& folder)
	{
		WIN32_FIND_DATAW found = {};
		HANDLE const search = FindFirstFileW((WidenUtf8(folder) + L"\\*").c_str(), &found);
		if (search == INVALID_HANDLE_VALUE)
		{
			return 0;
		}

		size_t count = 0;
		do
		{
			std::wstring_view const name(found.cFileName);
			if (name != L"." && name != L"..")
			{
				++count;
			}
		}
		while (FindNextFileW(search, &found));

		FindClose(search);
		return count;
	}

	bool PlantRecord(IniFileWriter const& writer, JournalKind kind, std::string const& targetPath, std::string_view meantBytes, std::string const& backupPath)
	{
		JournalRecord record;
		record.kind = kind;
		record.targetPath = targetPath;
		record.length = meantBytes.size();
		record.backupPath = backupPath;
		std::string reason;
		return HashBytesSha256(meantBytes, record.sha256) && ReplaceFileWhole(writer.GetJournalPath(), SaveJournalRecord(record), reason);
	}

	std::string Tear(std::string_view oldBytes, std::string_view newBytes)
	{
		size_t const half = newBytes.size() / 2;
		std::string torn(newBytes.substr(0, half));
		if (oldBytes.size() > half)
		{
			torn.append(oldBytes.substr(half));
		}

		return torn;
	}
}
