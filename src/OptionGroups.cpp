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

#include "OptionGroups.h"
#include "Logger.h"

#include <cISC4RenderProperties.h>

#include <iterator>
#include <math.h>
#include <span>

namespace optionsapi
{
	//// Types

	namespace
	{
		/** Which of the property store's three tables a property lives in. */
		enum PropertyType : uint8_t
		{
			PROPERTY_TYPE_BOOL,
			PROPERTY_TYPE_INT,
			PROPERTY_TYPE_FLOAT,
		};

		/**
		 * A property a Low, Medium and High group sets, with its value at each level.
		 *
		 * Every value is held as a float, whichever table it goes to: the planned sliders
		 * place steps between these levels, which takes numbers for every property alike.
		 * Whole numbers and 0 and 1 are exact in a float, so nothing is lost meanwhile.
		 */
		struct LevelProperty
		{
			char const* name;
			PropertyType type;
			float low;
			float medium;
			float high;
		};

		/** A property an on and off group sets, with its value at each level. */
		struct SwitchProperty
		{
			char const* name;
			PropertyType type;
			float off;
			float on;
		};

		/**
		 * One group: its name, the level it starts at, and the properties it sets.
		 *
		 * A group has Low, Medium and High levels, on and off levels, or none: the
		 * renderer, the screen and day and night are groups the rules could pick a level
		 * for, but the game reads them from the preferences rather than as properties.
		 */
		struct OptionGroupDefinition
		{
			char const* name;
			uint32_t defaultLevel;
			std::span<LevelProperty const> levelProperties;
			std::span<SwitchProperty const> switchProperties;
		};

		/** A property the stock rules set from the machine, with its value for each renderer. */
		struct MachineProperty
		{
			char const* name;
			PropertyType type;
			float software;
			float hardware;
		};
	}

	//// Constants

	namespace
	{
		// The levels each group's properties take, copied from the stock Graphics Rules.sgr.
		// The names are the file's: the store looks them up without regard to case.

		constexpr LevelProperty VISUAL_EFFECTS[] = {
			{ "particleDensity", PROPERTY_TYPE_FLOAT, 0.25f, 0.5f, 1.0f },
			{ "particleScale", PROPERTY_TYPE_FLOAT, 2.0f, 2.0f, 1.0f },
			{ "maxParticlesTarget", PROPERTY_TYPE_INT, 400.0f, 1200.0f, 5000.0f },
			{ "particleDamping", PROPERTY_TYPE_FLOAT, 0.0f, 0.0f, 0.0f },
			{ "particleLODOffset", PROPERTY_TYPE_INT, 2.0f, 0.0f, 0.0f },
			{ "effectPriorityLevel", PROPERTY_TYPE_INT, 1.0f, 3.0f, 5.0f },
			{ "useScreenShake", PROPERTY_TYPE_BOOL, 0.0f, 1.0f, 1.0f },
			{ "useScreenFlash", PROPERTY_TYPE_BOOL, 0.0f, 1.0f, 1.0f },
			{ "demolishModelThreshold", PROPERTY_TYPE_FLOAT, 24.0f, 18.0f, 12.0f },
		};

		// Low is no cars and no Sims at all: Maxis commented out a gentler Low ("Sadly, we
		// have no off").
		constexpr LevelProperty CARS_SIMS[] = {
			{ "maxVehiclePct", PROPERTY_TYPE_FLOAT, 0.0f, 0.5f, 1.0f },
			{ "maxPedPct", PROPERTY_TYPE_FLOAT, 0.0f, 0.5f, 1.0f },
			{ "minVehicleZoom", PROPERTY_TYPE_INT, 5.0f, 4.0f, 3.0f },
			{ "minPedZoom", PROPERTY_TYPE_INT, 5.0f, 5.0f, 4.0f },
		};

		// Low is no shadows: shadowQuality 0 turns them off.
		constexpr LevelProperty SHADOWS[] = {
			{ "shadowQuality", PROPERTY_TYPE_INT, 0.0f, 3.0f, 5.0f },
			{ "shadowModelThreshold", PROPERTY_TYPE_FLOAT, 40.0f, 22.0f, 12.0f },
			{ "lightingUpdateDelta", PROPERTY_TYPE_FLOAT, 0.2f, 0.05f, 1e-4f },
		};

		constexpr LevelProperty TEXTURE_QUALITY[] = {
			{ "modelLODOffset", PROPERTY_TYPE_INT, 2.0f, 1.0f, 0.0f },
		};

		constexpr LevelProperty CITY_DETAIL[] = {
			{ "renderModelThreshold", PROPERTY_TYPE_FLOAT, 12.0f, 6.0f, 2.0f },
		};

		// No menu row and never applied by the game (0x44A1C0 skips group 14), kept so the
		// table covers every group the rules defined.
		constexpr LevelProperty BUILDING_VARIETY[] = {
			{ "buildingVariety", PROPERTY_TYPE_INT, 0.0f, 1.0f, 2.0f },
		};

		constexpr LevelProperty BUILDING_LOADER_SPEED[] = {
			{ "buildingLoaderSpeed", PROPERTY_TYPE_INT, 0.0f, 1.0f, 2.0f },
		};

		constexpr SwitchProperty CLOUDS_FOG[] = {
			{ "renderCloudsAndFog", PROPERTY_TYPE_BOOL, 0.0f, 1.0f },
		};

		constexpr SwitchProperty WAVES[] = {
			{ "renderWaterEffects", PROPERTY_TYPE_BOOL, 0.0f, 1.0f },
		};

		// Level 0 is the black and white cursor, 1 the colour one (the rules' CursorBW and
		// CursorColor). The property's 3 means 256 colours.
		constexpr SwitchProperty CURSOR[] = {
			{ "cursorType", PROPERTY_TYPE_INT, 1.0f, 3.0f },
		};

		// The menu asks whether the UI is translucent; the property asks the opposite.
		constexpr SwitchProperty TRANSLUCENCY[] = {
			{ "preferOpaque", PROPERTY_TYPE_BOOL, 1.0f, 0.0f },
		};

		// Indexed by group number, so it has to list every group in order
		constexpr OptionGroupDefinition OPTION_GROUPS[] = {
			{ .name = "visual effects", .defaultLevel = OPTION_LEVEL_HIGH, .levelProperties = VISUAL_EFFECTS },
			{ .name = "cars and Sims", .defaultLevel = OPTION_LEVEL_HIGH, .levelProperties = CARS_SIMS },
			{ .name = "shadows", .defaultLevel = OPTION_LEVEL_HIGH, .levelProperties = SHADOWS },
			{ .name = "texture quality", .defaultLevel = OPTION_LEVEL_HIGH, .levelProperties = TEXTURE_QUALITY },
			{ .name = "clouds and fog", .defaultLevel = OPTION_LEVEL_ON, .switchProperties = CLOUDS_FOG },
			{ .name = "waves", .defaultLevel = OPTION_LEVEL_ON, .switchProperties = WAVES },

			// Hardware. The rules' Software and Hardware are 0 and 1.
			{ .name = "renderer", .defaultLevel = 1 },

			// Colour
			{ .name = "cursor", .defaultLevel = 1, .switchProperties = CURSOR },

			{ .name = "UI translucency", .defaultLevel = OPTION_LEVEL_ON, .switchProperties = TRANSLUCENCY },
			{ .name = "city detail", .defaultLevel = OPTION_LEVEL_HIGH, .levelProperties = CITY_DETAIL },
			{ .name = "variable speed automata", .defaultLevel = OPTION_LEVEL_ON },

			// 1024x768. A first start replaces the size with the desktop's (0x44C4C9), so
			// this only shows in the Graphic Options window's Default Settings. Of the four
			// sizes the game knows (800x600 to 1600x1200) it is the likeliest to be listed
			// by a modern display, and an unlisted fullscreen size drops the game to 16-bit
			// colour (0x98E290).
			{ .name = "screen size", .defaultLevel = 1 },

			// 32-bit. The rules' Depth_16 and Depth_32 are 0 and 1.
			{ .name = "screen depth", .defaultLevel = 1 },

			// The game turns this into the first byte of the preferences at a first start
			// (0x44C4FA): on writes 0, off writes 1. The stock rules pick on for a fast PC.
			{ .name = "day and night", .defaultLevel = OPTION_LEVEL_ON },

			{ .name = "building variety", .defaultLevel = OPTION_LEVEL_HIGH, .levelProperties = BUILDING_VARIETY },
			{ .name = "building draw speed", .defaultLevel = OPTION_LEVEL_HIGH, .levelProperties = BUILDING_LOADER_SPEED },
		};

		static_assert(std::size(OPTION_GROUPS) == OPTION_GROUP_COUNT, "Every option group needs an entry, in order");

		// What the stock rules end up with on a machine they rate highly. "Standard
		// hardware" starts low; "Two stages" (two texture stages, which every card since
		// 2000 has), "Lotsa vidmem" (100 MB) and "Fast card" (which names no card newer
		// than 2002) raise it, and "high sound detail" needs a 1.5 GHz processor. The
		// software values are "Standard software"'s.
		constexpr MachineProperty MACHINE_PROPERTIES[] = {
			{ "useSecondStage", PROPERTY_TYPE_BOOL, 0.0f, 1.0f },
			{ "texBindMaxFree", PROPERTY_TYPE_FLOAT, 4.0f, 8.0f },
			{ "dirtyRectMergeFrames", PROPERTY_TYPE_INT, 1.0f, 2.0f },
			{ "TextureBits", PROPERTY_TYPE_INT, 32.0f, 32.0f },
			{ "soundDetail", PROPERTY_TYPE_INT, 2.0f, 2.0f },
		};
	}

	//// Private Functions

	namespace
	{
		/**
		 * Sets one property by name. Returns false, setting nothing, when the store has no
		 * property of that name and type.
		 *
		 * The store's setters do not check the ID (0x7DDE60 writes wherever it points), and
		 * its lookups return -1 for a name they do not know (0x7DE1F0), so every ID is
		 * checked against the table's size before it is used.
		 */
		bool SetProperty(cISC4RenderProperties& properties, char const* name, PropertyType type, float value)
		{
			switch (type)
			{
			case PROPERTY_TYPE_BOOL:
			{
				int32_t const id = properties.BoolPropertyIDFromName(name);
				if (id < 0 || id >= properties.NumBoolProperties())
				{
					break;
				}

				properties.SetBoolValue(id, value != 0.0f);
				return true;
			}

			case PROPERTY_TYPE_INT:
			{
				int32_t const id = properties.IntPropertyIDFromName(name);
				if (id < 0 || id >= properties.NumIntProperties())
				{
					break;
				}

				// Rounded rather than cut off, so a value that is a whole number on paper
				// but a hair under it as a float still lands on that number
				properties.SetIntValue(id, static_cast<int32_t>(lroundf(value)));
				return true;
			}

			case PROPERTY_TYPE_FLOAT:
			{
				int32_t const id = properties.FloatPropertyIDFromName(name);
				if (id < 0 || id >= properties.NumFloatProperties())
				{
					break;
				}

				properties.SetFloatValue(id, value);
				return true;
			}
			}

			LogWarn("The game has no render property %s of that type, so it was not set.", name);
			return false;
		}

		/** A Low, Medium and High property's value at one of those levels. */
		float LevelValue(LevelProperty const& property, uint32_t level)
		{
			switch (level)
			{
			case OPTION_LEVEL_LOW:
				return property.low;

			case OPTION_LEVEL_MEDIUM:
				return property.medium;

			default:
				return property.high;
			}
		}
	}

	//// Public API

	char const* OptionGroupName(uint32_t group)
	{
		return (group < OPTION_GROUP_COUNT) ? OPTION_GROUPS[group].name : "unknown group";
	}

	bool ApplyOptionGroup(cISC4RenderProperties& properties, uint32_t group, uint32_t level)
	{
		if (group >= OPTION_GROUP_COUNT)
		{
			return false;
		}

		OptionGroupDefinition const& definition = OPTION_GROUPS[group];

		// Low, Medium and High
		if (!definition.levelProperties.empty())
		{
			if (level < OPTION_LEVEL_LOW || level > OPTION_LEVEL_HIGH)
			{
				return false;
			}

			for (LevelProperty const& property : definition.levelProperties)
			{
				SetProperty(properties, property.name, property.type, LevelValue(property, level));
			}

			return true;
		}

		// On and off
		if (!definition.switchProperties.empty())
		{
			if (level != OPTION_LEVEL_OFF && level != OPTION_LEVEL_ON)
			{
				return false;
			}

			for (SwitchProperty const& property : definition.switchProperties)
			{
				SetProperty(properties, property.name, property.type, (level == OPTION_LEVEL_ON) ? property.on : property.off);
			}

			return true;
		}

		return false;
	}

	uint32_t DefaultOptionLevel(uint32_t group)
	{
		return (group < OPTION_GROUP_COUNT) ? OPTION_GROUPS[group].defaultLevel : 0;
	}

	void ApplyMachineProperties(cISC4RenderProperties& properties, bool isSoftwareDriver)
	{
		for (MachineProperty const& property : MACHINE_PROPERTIES)
		{
			SetProperty(properties, property.name, property.type, isSoftwareDriver ? property.software : property.hardware);
		}
	}
}
