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

#include "PreferencesFile.h"
#include "Logger.h"
#include "WindowsText.h"

#include <cIGZApp.h>
#include <cIGZFrameWork.h>
#include <cISC4App.h>
#include <cRZAutoRefCount.h>
#include <cRZBaseString.h>
#include <cRZCOMDllDirector.h>

#include <windows.h>

#include <stdio.h>

#include <string>
#include <string_view>
#include <utility>

namespace optionsapi
{
	//// Constants

	namespace
	{
		constexpr char const* PREFERENCES_FILE_NAME = "SC4OptionsAPI Preferences.ini";
	}

	//// State

	namespace
	{
		// Whether the log already says the user folder cannot be named in the ANSI code page,
		// so the many callers do not repeat it
		bool wasAnsiFailureLogged = false;
	}

	//// Private Functions

	namespace
	{
		/** Whether a text is ASCII only, which reads the same in UTF-8 and every ANSI code page. */
		bool IsAscii(std::string_view text)
		{
			for (char const character : text)
			{
				// A char may be signed, where a byte past 0x7F reads as negative, so the byte is
				// compared as the unsigned value it is
				if (static_cast<unsigned char>(character) > 0x7F)
				{
					return false;
				}
			}

			return true;
		}

		/**
		 * UTF-8 as the ANSI code page, which every caller's profile calls
		 * (GetPrivateProfileStringA and WritePrivateProfileStringA) read a path in. False when a
		 * character has no form there: a near one would name another folder, so none is taken.
		 */
		bool ToAnsiCodePage(std::string_view utf8, std::string& outAnsi)
		{
			// Windows set to use UTF-8 as its ANSI code page reads the text as it is. The
			// "no best fit" check below is refused for that code page, so it is not asked.
			if (GetACP() == CP_UTF8)
			{
				outAnsi.assign(utf8);
				return true;
			}

			// The length of a path fits an int. A first call measures, and says whether any
			// character had to be replaced.
			std::wstring const wide = WidenUtf8(utf8);
			int const wideLength = static_cast<int>(wide.size());
			BOOL wasDefaultUsed = FALSE;
			int const ansiLength = WideCharToMultiByte(CP_ACP, WC_NO_BEST_FIT_CHARS, wide.data(), wideLength, nullptr, 0, nullptr, &wasDefaultUsed);
			if (ansiLength <= 0 || wasDefaultUsed)
			{
				return false;
			}

			// The length was just measured and is positive, so it fits a size_t
			std::string ansi(static_cast<size_t>(ansiLength), '\0');
			if (WideCharToMultiByte(CP_ACP, WC_NO_BEST_FIT_CHARS, wide.data(), wideLength, ansi.data(), ansiLength, nullptr, &wasDefaultUsed) != ansiLength || wasDefaultUsed)
			{
				return false;
			}

			outAnsi = std::move(ansi);
			return true;
		}
	}

	//// Public API

	bool PreferencesFilePath(char* path, size_t capacity)
	{
		cIGZApp* const application = RZGetFrameWork()->Application();
		cRZAutoRefCount<cISC4App> sc4Application;
		if (application == nullptr || !application->QueryInterface(GZIID_cISC4App, sc4Application.AsPPVoid()))
		{
			return false;
		}

		// What the getter returns is not read: it ends by jumping to the string's own FromChar
		// (0x449E80), so its bool is whatever that call leaves behind, which reads as false for
		// some stack layouts. The text decides.
		cRZBaseString directory;
		sc4Application->GetUserDataDirectory(directory);
		if (directory.Strlen() == 0)
		{
			return false;
		}

		// The game keeps the folder in UTF-8, while every caller reads this path in the ANSI
		// code page, so a folder outside ASCII is turned into that code page first. ASCII is
		// the same in both and stays as it is.
		std::string directoryText(directory.ToChar(), directory.Strlen());
		if (!IsAscii(directoryText) && !ToAnsiCodePage(GameTextToUtf8(directoryText), directoryText))
		{
			if (!wasAnsiFailureLogged)
			{
				wasAnsiFailureLogged = true;
				LogWarn("The user folder %s has characters the ANSI code page of this Windows lacks, so SC4OptionsAPI Preferences.ini is neither read nor written.", GameTextToUtf8(directoryText).c_str());
			}

			return false;
		}

		// Join the two with one separator, whether or not the folder ends in one
		char const last = directoryText.back();
		bool const hasSeparator = last == '\\' || last == '/';
		int const written = snprintf(path, capacity, hasSeparator ? "%s%s" : "%s\\%s", directoryText.c_str(), PREFERENCES_FILE_NAME);

		// snprintf returns the full length even when it had to cut the path short
		return written > 0 && static_cast<size_t>(written) < capacity;
	}
}
