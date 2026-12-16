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

/*
 * Checks what Windows does with a write to a folder under Program Files from a 32-bit
 * program without a manifest, as SimCity 4's own exe is (docs/mod-options.md 6.3 and 9,
 * step 3). It is no part of SC4 Options API.
 *
 * Usage: VirtualStoreTest.exe <folder users cannot write> <existing file in it>
 *
 * It watches the folder for file name changes as the game watches its Plugins folders, then:
 * writes the existing file's own bytes back in place, which Windows redirects to a copy in
 * the user's VirtualStore; and creates a new file there. For each it prints where the write
 * really went and whether the watch fired. It leaves the copies in the VirtualStore for the
 * caller to remove, and never changes the original file.
 */

//// Dependencies

// Windows Vista's API, where GetFinalPathNameByHandleW and the virtualization flag first came
#define _WIN32_WINNT 0x0600

#include <windows.h>

#include <stdio.h>
#include <wchar.h>

namespace
{
	//// Constants

	// How long to wait for the folder watch after each write
	constexpr DWORD WATCH_WAIT_MILLISECONDS = 2000;

	// The new file's name, created in the folder
	constexpr wchar_t const* NEW_FILE_NAME = L"SC4OptionsAPI-virtualstore-test.ini";

	//// Private Functions

	/** Prints the path Windows really opened, which names the VirtualStore when redirected. */
	void PrintFinalPath(HANDLE file)
	{
		wchar_t path[MAX_PATH * 2] = {};
		DWORD const length = GetFinalPathNameByHandleW(file, path, MAX_PATH * 2, FILE_NAME_NORMALIZED);
		if (length == 0 || length >= MAX_PATH * 2)
		{
			wprintf(L"  final path: unknown (error %lu)\n", GetLastError());
			return;
		}

		wprintf(L"  final path: %ls\n  redirected: %ls\n", path, (wcsstr(path, L"\\VirtualStore\\") != nullptr) ? L"yes" : L"no");
	}

	/** Waits for the folder watch, says whether it fired, and arms it again. */
	void ReportWatch(HANDLE watch)
	{
		DWORD const result = WaitForSingleObject(watch, WATCH_WAIT_MILLISECONDS);
		wprintf(L"  folder watch fired: %ls\n", (result == WAIT_OBJECT_0) ? L"yes" : L"no");
		if (result == WAIT_OBJECT_0)
		{
			FindNextChangeNotification(watch);
		}
	}

	/** Writes an existing file's own bytes back over it, in place, as SC4 Options API's ini writer would. */
	void RewriteInPlace(wchar_t const* path, HANDLE watch)
	{
		wprintf(L"Rewriting %ls in place:\n", path);
		HANDLE const file = CreateFileW(path, GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
		if (file == INVALID_HANDLE_VALUE)
		{
			wprintf(L"  could not open it for writing (error %lu)\n", GetLastError());
			return;
		}

		// The file's own bytes, at most 64 KiB, written back from the start, so nothing in it changes
		static char bytes[65536];
		DWORD read = 0;
		ReadFile(file, bytes, sizeof(bytes), &read, nullptr);
		SetFilePointer(file, 0, nullptr, FILE_BEGIN);
		DWORD written = 0;
		BOOL const isWritten = WriteFile(file, bytes, read, &written, nullptr);
		wprintf(L"  wrote %lu of %lu bytes: %ls\n", written, read, isWritten ? L"ok" : L"failed");

		PrintFinalPath(file);
		CloseHandle(file);
		ReportWatch(watch);
	}

	/** Creates a new file in the folder. */
	void CreateNewFile(wchar_t const* folder, HANDLE watch)
	{
		wchar_t path[MAX_PATH] = {};
		swprintf_s(path, L"%ls\\%ls", folder, NEW_FILE_NAME);
		wprintf(L"Creating %ls:\n", path);

		HANDLE const file = CreateFileW(path, GENERIC_READ | GENERIC_WRITE, 0, nullptr, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr);
		if (file == INVALID_HANDLE_VALUE)
		{
			wprintf(L"  could not create it (error %lu)\n", GetLastError());
			return;
		}

		char const text[] = "[Admin]\r\nEnabled=true\r\n";
		DWORD written = 0;
		WriteFile(file, text, sizeof(text) - 1, &written, nullptr);
		PrintFinalPath(file);
		CloseHandle(file);
		ReportWatch(watch);
	}
}

int wmain(int argumentCount, wchar_t** arguments)
{
	if (argumentCount != 3)
	{
		wprintf(L"Usage: VirtualStoreTest.exe <folder users cannot write> <existing file in it>\n");
		return 2;
	}

	// Whether Windows virtualizes this process at all
	HANDLE token = nullptr;
	DWORD isVirtualized = 0;
	DWORD size = 0;
	if (OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &token))
	{
		GetTokenInformation(token, TokenVirtualizationEnabled, &isVirtualized, sizeof(isVirtualized), &size);
		CloseHandle(token);
	}

	wprintf(L"File virtualization for this process: %ls\n", isVirtualized ? L"on" : L"off");

	// The same watch the game sets on its Plugins folders: file names, no subfolders
	HANDLE const watch = FindFirstChangeNotificationW(arguments[1], FALSE, FILE_NOTIFY_CHANGE_FILE_NAME);
	if (watch == INVALID_HANDLE_VALUE)
	{
		wprintf(L"Could not watch %ls (error %lu)\n", arguments[1], GetLastError());
		return 1;
	}

	RewriteInPlace(arguments[2], watch);
	CreateNewFile(arguments[1], watch);
	FindCloseChangeNotification(watch);
	return 0;
}
