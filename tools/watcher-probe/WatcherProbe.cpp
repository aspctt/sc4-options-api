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
 * A test plugin that tells when the game loads it, for checking the game's Plugins folder
 * watcher (docs/mod-options.md 6.3 and 9, step 3). It is no part of SC4 Options API.
 *
 * The game reruns its DLL loader whenever a file name changes at the top of a Plugins
 * folder, and loads any DLL whose [Admin] Enabled now allows it. Built three times by
 * build.sh, with a director ID each: one that is always on and creates a file in its folder
 * as the game shuts down, and two switched off in their inis, which a test script switches
 * on in place while the game runs. Their log shows which of them loaded, when and on which
 * thread.
 *
 * Every probe appends to WatcherProbe.log one folder above its own, never in the Plugins
 * folder itself, since creating a file there is what wakes the watcher.
 */

//// Dependencies

#include <cIGZCOM.h>
#include <cIGZFrameWork.h>
#include <cRZCOMDllDirector.h>

#include <windows.h>

#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>

namespace
{
	//// Constants

	// Given by build.sh for each probe: its director ID, unique among installed DLLs, and
	// whether it is the probe that creates a file as the game shuts down
	constexpr uint32_t DIRECTOR_ID = WATCHER_PROBE_DIRECTOR_ID;
	constexpr bool IS_SHUTDOWN_PROBE = WATCHER_PROBE_CREATES_AT_SHUTDOWN != 0;

	// The file the shutdown probe creates in its own folder after the game stopped watching
	constexpr wchar_t const* SHUTDOWN_FILE_NAME = L"WatcherProbe-created-at-shutdown.txt";

	// How long the shutdown probe waits after creating it, so a watcher still running would
	// have time to load a DLL
	constexpr DWORD SHUTDOWN_WAIT_MILLISECONDS = 3000;

	//// Private Functions

	/** This DLL's own module, found from an address inside it. */
	HMODULE FindThisModule(void)
	{
		HMODULE module = nullptr;

		// The address of a function in this DLL, which the call takes as a name pointer
		GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT, reinterpret_cast<LPCWSTR>(&FindThisModule), &module);
		return module;
	}

	/** This DLL's full path, its folder and its file name. False when they cannot be read. */
	bool FindOwnPaths(wchar_t (&outFolder)[MAX_PATH], wchar_t (&outName)[MAX_PATH])
	{
		wchar_t path[MAX_PATH] = {};
		DWORD const length = GetModuleFileNameW(FindThisModule(), path, MAX_PATH);
		if (length == 0 || length >= MAX_PATH)
		{
			return false;
		}

		wchar_t* const lastSlash = wcsrchr(path, L'\\');
		if (lastSlash == nullptr)
		{
			return false;
		}

		wcscpy_s(outName, lastSlash + 1);
		*lastSlash = L'\0';
		wcscpy_s(outFolder, path);
		return true;
	}

	/** Appends a line to WatcherProbe.log, one folder above the probe's own, with the time and thread. */
	void Log(char const* format, ...)
	{
		wchar_t folder[MAX_PATH] = {};
		wchar_t name[MAX_PATH] = {};
		if (!FindOwnPaths(folder, name))
		{
			return;
		}

		wchar_t logPath[MAX_PATH] = {};
		if (swprintf_s(logPath, L"%s\\..\\WatcherProbe.log", folder) < 0)
		{
			return;
		}

		char message[512] = {};
		va_list arguments;
		va_start(arguments, format);
		vsnprintf(message, sizeof(message), format, arguments);
		va_end(arguments);

		SYSTEMTIME time = {};
		GetLocalTime(&time);
		char line[768] = {};
		int const length = snprintf(line, sizeof(line), "%02u:%02u:%02u.%03u %ls thread %lu: %s\r\n", time.wHour, time.wMinute, time.wSecond, time.wMilliseconds, name, GetCurrentThreadId(), message);
		if (length <= 0)
		{
			return;
		}

		// Appended whole, so the probes and the test script can write to it in turn
		HANDLE const file = CreateFileW(logPath, FILE_APPEND_DATA, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
		if (file == INVALID_HANDLE_VALUE)
		{
			return;
		}

		DWORD written = 0;

		// The length is checked positive just above and is under the line's 768 bytes
		WriteFile(file, line, static_cast<DWORD>(length < static_cast<int>(sizeof(line)) ? length : static_cast<int>(sizeof(line)) - 1), &written, nullptr);
		CloseHandle(file);
	}

	/** Creates the shutdown file in the probe's own folder, which is a Plugins folder. */
	void CreateShutdownFile(void)
	{
		wchar_t folder[MAX_PATH] = {};
		wchar_t name[MAX_PATH] = {};
		wchar_t path[MAX_PATH] = {};
		if (!FindOwnPaths(folder, name) || swprintf_s(path, L"%s\\%s", folder, SHUTDOWN_FILE_NAME) < 0)
		{
			Log("could not find where to create the shutdown file");
			return;
		}

		HANDLE const file = CreateFileW(path, GENERIC_WRITE, 0, nullptr, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr);
		if (file == INVALID_HANDLE_VALUE)
		{
			Log("could not create %ls (error %lu)", SHUTDOWN_FILE_NAME, GetLastError());
			return;
		}

		CloseHandle(file);
		Log("created %ls in the Plugins folder; waiting %lu ms for any loader rerun", SHUTDOWN_FILE_NAME, SHUTDOWN_WAIT_MILLISECONDS);
		Sleep(SHUTDOWN_WAIT_MILLISECONDS);
		Log("done waiting");
	}

	//// Types

	/** Logs when the game loads the probe and, for the shutdown probe, creates its file. */
	class cWatcherProbeDirector final : public cRZCOMDllDirector
	{
	public:
		uint32_t GetDirectorID(void) const override
		{
			return DIRECTOR_ID;
		}

		bool OnStart(cIGZCOM* com) override
		{
			// The framework's state says when the probe was loaded: in the game's start-up
			// loader, or later by the watcher, mid-session
			cIGZFrameWork* const frameWork = com->FrameWork();
			Log("OnStart, framework state %d", static_cast<int>(frameWork->GetState()));
			frameWork->AddHook(this);
			return true;
		}

		bool PreAppShutdown(void) override
		{
			Log("PreAppShutdown");
			return true;
		}

		bool PostAppShutdown(void) override
		{
			Log("PostAppShutdown");
			if (IS_SHUTDOWN_PROBE)
			{
				CreateShutdownFile();
			}

			return true;
		}
	};
}

//// Exports

cRZCOMDllDirector* RZGetCOMDllDirector(void)
{
	static cWatcherProbeDirector director;
	return &director;
}
