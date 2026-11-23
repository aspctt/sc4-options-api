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

#include "OptionSteps.h"
#include "Logger.h"
#include "OptionGroups.h"

#include <cIGZApp.h>
#include <cIGZFrameWork.h>
#include <cISC4App.h>
#include <cRZAutoRefCount.h>
#include <cRZBaseString.h>
#include <cRZCOMDllDirector.h>

#include <windows.h>
#include <array>
#include <stdio.h>
#include <stdlib.h>

namespace optionsapi
{
	//// Types

	namespace
	{
		/** A slider's group and the key its step is saved under. */
		struct SavedStepKey
		{
			uint32_t group;
			char const* key;
		};

		/** One saved step per group, indexed by group number. */
		using SavedSteps = std::array<uint32_t, OPTION_GROUP_COUNT>;
	}

	//// Constants

	namespace
	{
		// Beside SimCity 4.cfg. Not SC4OptionsAPI.ini beside the DLL: the game's Plugins
		// folder is often under Program Files, where the game cannot write.
		constexpr char const* PREFERENCES_FILE_NAME = "SC4OptionsAPI Preferences.ini";
		constexpr char const* GRAPHICS_SECTION = "Graphics";

		// The sliders, named after their menu rows so the file reads like the menu
		constexpr SavedStepKey SAVED_STEP_KEYS[] = {
			{ OPTION_GROUP_VISUAL_EFFECTS, "VisualEffects" },
			{ OPTION_GROUP_CARS_SIMS, "CarsAndSims" },
			{ OPTION_GROUP_SHADOWS, "Shadows" },
			{ OPTION_GROUP_BUILDING_LOADER_SPEED, "BuildingDrawSpeed" },
			{ OPTION_GROUP_TEXTURE_QUALITY, "TextureQuality" },
			{ OPTION_GROUP_CITY_DETAIL, "CityDetail" },
		};

		// A group with no step saved
		constexpr uint32_t NO_STEP = UINT32_MAX;

		// Room for a step written out, which is a number below a dozen. Anything longer is
		// cut short, fails to read as a step and is ignored.
		constexpr size_t STEP_TEXT_CAPACITY = 16;
	}

	//// State

	namespace
	{
		/** Every group without a saved step. */
		constexpr SavedSteps UnsavedSteps(void)
		{
			SavedSteps steps{};
			steps.fill(NO_STEP);
			return steps;
		}

		// The rules ask for steps with no way to pass the plugin anything, so they live here,
		// once per process like the preferences they add to.
		SavedSteps savedSteps = UnsavedSteps();
	}

	//// Private Functions

	namespace
	{
		/** The preferences file's full path, in the folder the game keeps SimCity 4.cfg in. */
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

	//// Public API

	void LoadOptionSteps(void)
	{
		savedSteps = UnsavedSteps();

		char path[MAX_PATH];
		if (!PreferencesFilePath(path, sizeof(path)))
		{
			LogWarn("The game's user folder is unknown, so the Graphic Options sliders start from the saved levels.");
			return;
		}

		for (SavedStepKey const& entry : SAVED_STEP_KEYS)
		{
			char text[STEP_TEXT_CAPACITY];
			GetPrivateProfileStringA(GRAPHICS_SECTION, entry.key, "", text, STEP_TEXT_CAPACITY, path);

			// Only a whole number on the slider counts. strtoul reads a minus sign as a
			// huge number, which is past every slider's end.
			char* end = nullptr;
			unsigned long const step = strtoul(text, &end, 10);
			bool const isNumber = end != text && *end == '\0';
			if (isNumber && step < OptionGroupStepCount(entry.group))
			{
				savedSteps[entry.group] = static_cast<uint32_t>(step);
			}
		}

		LogDebug("Read the Graphic Options steps from %s.", path);
	}

	bool SaveOptionSteps(void)
	{
		char path[MAX_PATH];
		if (!PreferencesFilePath(path, sizeof(path)))
		{
			return false;
		}

		bool wasWritten = true;
		for (SavedStepKey const& entry : SAVED_STEP_KEYS)
		{
			uint32_t const step = savedSteps[entry.group];
			if (step == NO_STEP)
			{
				continue;
			}

			char text[STEP_TEXT_CAPACITY];
			snprintf(text, sizeof(text), "%u", step);
			if (!WritePrivateProfileStringA(GRAPHICS_SECTION, entry.key, text, path))
			{
				wasWritten = false;
			}
		}

		return wasWritten;
	}

	uint32_t GetOptionStep(uint32_t group, uint32_t level)
	{
		if (group >= OPTION_GROUP_COUNT)
		{
			return 0;
		}

		// The saved step only stands while the preferences hold its level. Anything that
		// changed the level since (another plugin, a game without this one, a hand-edited
		// SimCity 4.cfg) knew nothing of the step, so the level wins.
		uint32_t const step = savedSteps[group];
		if (step != NO_STEP && OptionLevelFromStep(group, step) == level)
		{
			return step;
		}

		return OptionStepFromLevel(group, level);
	}

	void SetOptionStep(uint32_t group, uint32_t step)
	{
		// A group without a slider has no steps, so this also turns away unknown groups
		if (step >= OptionGroupStepCount(group))
		{
			return;
		}

		savedSteps[group] = step;
	}
}
