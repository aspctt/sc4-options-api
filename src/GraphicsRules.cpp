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

#include "GraphicsRules.h"
#include "GamePatch.h"
#include "Logger.h"
#include "OptionGroups.h"
#include "OptionSteps.h"
#include "SC4Version.h"

#include <cIGZApp.h>
#include <cIGZFrameWork.h>
#include <cISC4App.h>
#include <cISC4RenderProperties.h>
#include <cRZAutoRefCount.h>
#include <cRZCOMDllDirector.h>
#include <SC4Preferences.h>

#include <stddef.h>
#include <stdint.h>

namespace optionsapi
{
	//// Constants

	namespace
	{
		// The version the addresses below were found in
		constexpr uint16_t SUPPORTED_GAME_VERSION = 641;

		// The rules object's virtual table (0x7D0CDD installs it) and the slots replaced.
		// The first three slots are the usual QueryInterface, AddRef and Release.
		constexpr uintptr_t RULES_VIRTUAL_TABLE = 0x00ABB34C;
		constexpr size_t SLOT_SIZE = sizeof(uint32_t);
		constexpr uintptr_t INIT_SLOT = RULES_VIRTUAL_TABLE + 3 * SLOT_SIZE;
		constexpr uintptr_t SET_OPTIONS_FROM_CONFIGURATION_SLOT = RULES_VIRTUAL_TABLE + 4 * SLOT_SIZE;
		constexpr uintptr_t APPLY_OPTION_GROUP_SETTING_SLOT = RULES_VIRTUAL_TABLE + 6 * SLOT_SIZE;
		constexpr uintptr_t GET_OPTION_GROUP_AUTO_SETTING_SLOT = RULES_VIRTUAL_TABLE + 7 * SLOT_SIZE;

		// The game's functions those slots hold, checked before each is replaced
		constexpr uintptr_t GAME_INIT = 0x007D1890;
		constexpr uintptr_t GAME_SET_OPTIONS_FROM_CONFIGURATION = 0x007D18E0;
		constexpr uintptr_t GAME_APPLY_OPTION_GROUP_SETTING = 0x007CE870;
		constexpr uintptr_t GAME_GET_OPTION_GROUP_AUTO_SETTING = 0x007CE8D0;

		// The video preferences' driverType for the software renderer
		constexpr uint8_t SOFTWARE_DRIVER_TYPE = 0;
	}

	//// State

	namespace
	{
		// The game calls the replaced functions with no way to pass the plugin anything, so
		// what they share lives here, once per process like the rules object itself.

		/** The app's render properties, held with a reference from Init until shutdown. */
		cISC4RenderProperties* renderProperties = nullptr;

		GamePatch initPatch;
		GamePatch setOptionsFromConfigurationPatch;
		GamePatch applyOptionGroupSettingPatch;
		GamePatch getOptionGroupAutoSettingPatch;

		bool isInstalled = false;
	}

	//// Private Functions

	namespace
	{
		// The game calls these as member functions, with the rules object in ecx and the
		// arguments on the stack for the callee to pop. __fastcall puts its first two
		// parameters in ecx and edx and pops the rest the same way, so each replacement
		// takes the object first and an unused edx second, and then the real arguments.

		/** Whether the player chose the software renderer, as the saved video preferences say. */
		bool IsSoftwareDriverChosen(void)
		{
			// The stock rules ask the driver itself (0x7CF780), through interfaces the
			// plugin has no headers for. The preferences are what the game starts the driver
			// from, so they agree but for a launch option that switches it for one run.
			cIGZApp* const application = RZGetFrameWork()->Application();
			cRZAutoRefCount<cISC4App> sc4Application;
			if (application == nullptr || !application->QueryInterface(GZIID_cISC4App, sc4Application.AsPPVoid()))
			{
				return false;
			}

			SC4Preferences* const preferences = sc4Application->GetPreferences();
			return preferences != nullptr && preferences->videoPreferences.driverType == SOFTWARE_DRIVER_TYPE;
		}

		/**
		 * Stands in for Init (0x7D1890), which the app calls once with its render properties
		 * (0x44C4A4).
		 *
		 * The game's version keeps the properties, gathers the machine's details and reads
		 * Graphics Rules.sgr, then the optional Graphics Options.sgr, and builds three bare
		 * rules of its own when the first is missing (0x7D13C0). This one keeps the
		 * properties and reads the Graphic Options sliders' saved steps, which the saved
		 * levels are applied with soon after (0x44C55D). It leaves the game's object
		 * alone, whose own copy stays empty: its destructor releases that copy only when
		 * set (0x7D0E09).
		 */
		void __fastcall OnInit(void* /* rules */, void* /* edx */, cISC4RenderProperties* properties)
		{
			if (properties == renderProperties)
			{
				return;
			}

			// Take the new reference before letting go of the old one, as the game's does
			if (properties != nullptr)
			{
				properties->AddRef();
			}

			if (renderProperties != nullptr)
			{
				renderProperties->Release();
			}

			renderProperties = properties;
			LogInfo("Graphics rules built in: Graphics Rules.sgr and Video Cards.sgr are not read.");

			LoadOptionSteps();
		}

		/**
		 * Stands in for SetOptionsFromConfiguration (0x7D18E0), which the app calls once
		 * after Init (0x44C4AB).
		 *
		 * The game's version runs the rules: it sets each matching rule's properties and
		 * notes the levels they pick for the option groups, to hand out later. Here the
		 * levels are fixed (DefaultOptionLevel), which leaves the properties the rules set
		 * from the machine.
		 */
		void __fastcall OnSetOptionsFromConfiguration(void* /* rules */, void* /* edx */)
		{
			if (renderProperties == nullptr)
			{
				LogWarn("The game ran its graphics rules before handing over its render properties, so none were set.");
				return;
			}

			bool const isSoftwareDriver = IsSoftwareDriverChosen();
			ApplyMachineProperties(*renderProperties, isSoftwareDriver);
			LogInfo("Set the machine's render properties for the %s renderer.", isSoftwareDriver ? "software" : "hardware");
		}

		/**
		 * Stands in for ApplyOptionGroupSetting (0x7CE870), which ApplyVideoPreferences
		 * (0x44A1C0) calls for each saved level, at startup (0x44C55D) and when the Graphic
		 * Options window applies its choices.
		 */
		void __fastcall OnApplyOptionGroupSetting(void* /* rules */, void* /* edx */, uint32_t group, uint32_t level)
		{
			if (renderProperties == nullptr)
			{
				return;
			}

			// A row with a slider goes to its step, which the preferences only know by its
			// nearest level. A level the row does not have falls through and sets nothing.
			bool const isSliderLevel = OptionGroupStepCount(group) > 0 && level >= OPTION_LEVEL_LOW && level <= OPTION_LEVEL_HIGH;
			if (isSliderLevel)
			{
				uint32_t const step = GetOptionStep(group, level);
				ApplyOptionGroupStep(*renderProperties, group, step);
				LogDebug("Applied %s at step %u of %u (level %u).", OptionGroupName(group), step, OptionGroupStepCount(group) - 1, level);
				return;
			}

			if (ApplyOptionGroup(*renderProperties, group, level))
			{
				LogDebug("Applied %s at level %u.", OptionGroupName(group), level);
			}
			else
			{
				LogDebug("Nothing to apply for %s at level %u.", OptionGroupName(group), level);
			}
		}

		/**
		 * Stands in for GetOptionGroupAutoSetting (0x7CE8D0), which GetAutoVideoPreferences
		 * (0x44A330) calls for each group, to fill in the levels of a first start and of the
		 * Graphic Options window's Default Settings.
		 */
		uint32_t __fastcall OnGetOptionGroupAutoSetting(void* /* rules */, void* /* edx */, uint32_t group)
		{
			return DefaultOptionLevel(group);
		}
	}

	//// Public API

	bool InstallGraphicsRules(void)
	{
		if (isInstalled)
		{
			return true;
		}

		uint16_t const gameVersion = GetGameVersion();
		if (gameVersion != SUPPORTED_GAME_VERSION)
		{
			LogWarn("Graphics rules left to the game: they are only known in version %u, not %u.", SUPPORTED_GAME_VERSION, gameVersion);
			return false;
		}

		initPatch = GamePatch::Pointer(INIT_SLOT, GAME_INIT, &OnInit);
		setOptionsFromConfigurationPatch = GamePatch::Pointer(SET_OPTIONS_FROM_CONFIGURATION_SLOT, GAME_SET_OPTIONS_FROM_CONFIGURATION, &OnSetOptionsFromConfiguration);
		applyOptionGroupSettingPatch = GamePatch::Pointer(APPLY_OPTION_GROUP_SETTING_SLOT, GAME_APPLY_OPTION_GROUP_SETTING, &OnApplyOptionGroupSetting);
		getOptionGroupAutoSettingPatch = GamePatch::Pointer(GET_OPTION_GROUP_AUTO_SETTING_SLOT, GAME_GET_OPTION_GROUP_AUTO_SETTING, &OnGetOptionGroupAutoSetting);

		// Replace all four or none
		//
		// Half the functions would mix the plugin's levels with a rules file the plugin
		// never let the game read, so every slot is checked before any is written.
		GamePatch* const patches[] = { &initPatch, &setOptionsFromConfigurationPatch, &applyOptionGroupSettingPatch, &getOptionGroupAutoSettingPatch };
		for (GamePatch const* patch : patches)
		{
			if (!patch->IsOriginal())
			{
				LogWarn("Graphics rules left to the game: something else already changed the rules at 0x%08lX.", patch->GameAddress());
				return false;
			}
		}

		for (GamePatch* patch : patches)
		{
			if (!patch->Write())
			{
				// Undo what was written, so the game keeps its own rules whole
				for (GamePatch* written : patches)
				{
					written->Restore();
				}

				LogWarn("Graphics rules left to the game: the rules at 0x%08lX could not be written.", patch->GameAddress());
				return false;
			}
		}

		isInstalled = true;
		return true;
	}

	void ReleaseGraphicsRules(void)
	{
		if (renderProperties == nullptr)
		{
			return;
		}

		renderProperties->Release();
		renderProperties = nullptr;
	}
}
