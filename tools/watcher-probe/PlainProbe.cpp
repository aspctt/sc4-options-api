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
 * A test DLL for a Plugins folder that is not a GZCOM plugin, for learning what the game's COM
 * library list keeps for a DLL that did not load (docs/mod-options.md 9, step 5, and 11,
 * question 4). It is no part of SC4 Options API.
 *
 * The game's loader loads every *.dll at the top of each Plugins folder that its loader ini
 * allows, then asks it for GZDllGetGZCOMDirector, the export gzcom-dll's cRZCOMDllDirector.cpp
 * makes. build.sh builds this file twice:
 *
 * - SC4Step5Plain.dll loads but has no such export, like discord_game_sdk.dll, which sc4pac
 *   puts in Plugins.
 * - SC4Step5Failing.dll returns FALSE from DllMain, so LoadLibrary fails for it.
 *
 * Each appends a line to WatcherProbe.log, one folder above its own, in WatcherProbe.cpp's
 * format, when Windows attaches it to the game and when it detaches it, so the log shows
 * whether the game tried to load it and whether it freed it again. It makes no game calls,
 * having no director to be called through.
 */

//// Dependencies

#include <windows.h>

#include <stdarg.h>
#include <stdio.h>

namespace
{
	//// Constants

	// Given by build.sh: whether this build refuses to load by returning FALSE from DllMain
	constexpr bool IS_FAILING_PROBE = PLAIN_PROBE_FAILS_TO_LOAD != 0;

	//// Private Functions

	/**
	 * Appends a line to WatcherProbe.log, one folder above the DLL's own, with the time and
	 * thread. Takes the module DllMain was given, as nothing else names the DLL that early.
	 *
	 * It runs inside DllMain, under the loader lock, where nothing may load a library. Besides
	 * kernel32 it calls only the C runtime's text functions: wcsrchr and swprintf_s come from
	 * msvcrt.dll, one of this DLL's imports, which the loader started before calling DllMain,
	 * and vsnprintf and snprintf are MinGW's own, linked into this DLL. None of them loads a
	 * library.
	 */
	void Log(HMODULE module, char const* format, ...)
	{
		wchar_t path[MAX_PATH] = {};
		DWORD const length = GetModuleFileNameW(module, path, MAX_PATH);
		if (length == 0 || length >= MAX_PATH)
		{
			return;
		}

		// Split the path into the folder and the file name, which each line starts with
		wchar_t* const lastSlash = wcsrchr(path, L'\\');
		if (lastSlash == nullptr)
		{
			return;
		}

		*lastSlash = L'\0';
		wchar_t const* const name = lastSlash + 1;

		wchar_t logPath[MAX_PATH] = {};
		if (swprintf_s(logPath, L"%s\\..\\WatcherProbe.log", path) < 0)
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
		int const lineLength = snprintf(line, sizeof(line), "%02u:%02u:%02u.%03u %ls thread %lu: %s\r\n", time.wHour, time.wMinute, time.wSecond, time.wMilliseconds, name, GetCurrentThreadId(), message);
		if (lineLength <= 0)
		{
			return;
		}

		// Appended whole, so the probes and the test scripts can write to it in turn
		HANDLE const file = CreateFileW(logPath, FILE_APPEND_DATA, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
		if (file == INVALID_HANDLE_VALUE)
		{
			return;
		}

		DWORD written = 0;

		// The length is checked positive just above and is cut to the line's 768 bytes, as
		// snprintf returns the full length even when it had to cut the text short
		WriteFile(file, line, static_cast<DWORD>(lineLength < static_cast<int>(sizeof(line)) ? lineLength : static_cast<int>(sizeof(line)) - 1), &written, nullptr);
		CloseHandle(file);
	}
}

//// Exports

/**
 * Windows calls it as the DLL is loaded and freed. C linkage, so MinGW's start-up code finds
 * it: under a C++ name the runtime's own empty DllMain would be linked in its place.
 */
extern "C" BOOL WINAPI DllMain(HINSTANCE module, DWORD reason, LPVOID reserved)
{
	// Threads come and go all session; only the DLL's own start and end tell anything
	if (reason != DLL_PROCESS_ATTACH && reason != DLL_PROCESS_DETACH)
	{
		return TRUE;
	}

	// Freed: reserved is null when the DLL is freed or its load failed, and set when the whole
	// process ends, which tells a game that let it go apart from one that kept it to the end
	if (reason == DLL_PROCESS_DETACH)
	{
		Log(module, reserved == nullptr ? "DllMain: process detach, freed while the process runs" : "DllMain: process detach, as the process ends");
		return TRUE;
	}

	// Refuse the load. Windows then detaches the DLL at once and LoadLibrary returns null
	// with ERROR_DLL_INIT_FAILED (1114), which is all the game can see of it.
	if (IS_FAILING_PROBE)
	{
		Log(module, "DllMain: process attach; returning FALSE, so the load fails");
		return FALSE;
	}

	Log(module, "DllMain: process attach; no GZDllGetGZCOMDirector export, so not a GZCOM plugin");
	return TRUE;
}
