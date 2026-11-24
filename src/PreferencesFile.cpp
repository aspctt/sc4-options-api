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

#include <cIGZApp.h>
#include <cIGZFrameWork.h>
#include <cISC4App.h>
#include <cRZAutoRefCount.h>
#include <cRZBaseString.h>
#include <cRZCOMDllDirector.h>

#include <stdio.h>

namespace optionsapi
{
	//// Constants

	namespace
	{
		constexpr char const* PREFERENCES_FILE_NAME = "SC4OptionsAPI Preferences.ini";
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

		cRZBaseString directory;
		if (!sc4Application->GetUserDataDirectory(directory) || directory.Strlen() == 0)
		{
			return false;
		}

		// Join the two with one separator, whether or not the folder ends in one
		char const* const directoryText = directory.ToChar();
		char const last = directoryText[directory.Strlen() - 1];
		bool const hasSeparator = last == '\\' || last == '/';
		int const written = snprintf(path, capacity, hasSeparator ? "%s%s" : "%s\\%s", directoryText, PREFERENCES_FILE_NAME);

		// snprintf returns the full length even when it had to cut the path short
		return written > 0 && static_cast<size_t>(written) < capacity;
	}
}
