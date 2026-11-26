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
		 * How a slider's steps share out the difference between two levels: in even
		 * amounts, or in even ratios for a value that spans powers of ten, where even
		 * amounts would put every step but the last near the larger end.
		 */
		enum PropertyScale : uint8_t
		{
			PROPERTY_SCALE_LINEAR,
			PROPERTY_SCALE_LOGARITHMIC,
		};

		/**
		 * A property a Low, Medium and High group sets, with its value at each level.
		 *
		 * Every value is held as a float, whichever table it goes to: a slider's steps
		 * fall between these levels, which takes numbers for every property alike. Whole
		 * numbers and 0 and 1 are exact in a float, so the levels themselves lose nothing.
		 */
		struct LevelProperty
		{
			char const* name;
			PropertyType type;
			float low;
			float medium;
			float high;
			PropertyScale scale = PROPERTY_SCALE_LINEAR;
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
		 * One group: its name, the level it starts at, the properties it sets, and how
		 * many steps its slider in the Graphic Options window has.
		 *
		 * A group has Low, Medium and High levels, on and off levels, or none: the
		 * renderer, the screen and day and night are groups the rules could pick a level
		 * for, but the game reads them from the preferences rather than as properties. Only
		 * a group with a menu row and Low, Medium and High levels has steps.
		 */
		struct OptionGroupDefinition
		{
			char const* name;
			uint32_t defaultLevel;
			std::span<LevelProperty const> levelProperties;
			std::span<SwitchProperty const> switchProperties;
			uint32_t stepCount;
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
		// A slider's steps: Low at the first, Medium in the middle and High at the last.
		// Eleven for a group whose properties take a range of values, three for one whose
		// only property is a small whole number, where more would only repeat its levels.
		constexpr uint32_t FINE_STEP_COUNT = 11;
		constexpr uint32_t LEVEL_STEP_COUNT = 3;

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

		// Low is no shadows: shadowQuality 0 turns them off. The game only compares the
		// quality with 3, 4 and 5 (0x49132C, 0x4913FF, 0x491941, 0x739342), so the steps'
		// 1 and 2 look alike, with blocky tree shadows from its plainer path, and 4 sits
		// between Medium and High (2026-11-26, in game with scvk). lightingUpdateDelta
		// drops five hundredfold from Medium to High, so its steps go in even ratios.
		constexpr LevelProperty SHADOWS[] = {
			{ "shadowQuality", PROPERTY_TYPE_INT, 0.0f, 3.0f, 5.0f },
			{ "shadowModelThreshold", PROPERTY_TYPE_FLOAT, 40.0f, 22.0f, 12.0f },
			{ "lightingUpdateDelta", PROPERTY_TYPE_FLOAT, 0.2f, 0.05f, 1e-4f, PROPERTY_SCALE_LOGARITHMIC },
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
			{ .name = "visual effects", .defaultLevel = OPTION_LEVEL_HIGH, .levelProperties = VISUAL_EFFECTS, .stepCount = FINE_STEP_COUNT },
			{ .name = "cars and Sims", .defaultLevel = OPTION_LEVEL_HIGH, .levelProperties = CARS_SIMS, .stepCount = FINE_STEP_COUNT },
			{ .name = "shadows", .defaultLevel = OPTION_LEVEL_HIGH, .levelProperties = SHADOWS, .stepCount = FINE_STEP_COUNT },
			{ .name = "texture quality", .defaultLevel = OPTION_LEVEL_HIGH, .levelProperties = TEXTURE_QUALITY, .stepCount = LEVEL_STEP_COUNT },
			{ .name = "clouds and fog", .defaultLevel = OPTION_LEVEL_ON, .switchProperties = CLOUDS_FOG },
			{ .name = "waves", .defaultLevel = OPTION_LEVEL_ON, .switchProperties = WAVES },

			// Hardware. The rules' Software and Hardware are 0 and 1.
			{ .name = "renderer", .defaultLevel = 1 },

			// Colour
			{ .name = "cursor", .defaultLevel = 1, .switchProperties = CURSOR },

			{ .name = "UI translucency", .defaultLevel = OPTION_LEVEL_ON, .switchProperties = TRANSLUCENCY },
			{ .name = "city detail", .defaultLevel = OPTION_LEVEL_HIGH, .levelProperties = CITY_DETAIL, .stepCount = FINE_STEP_COUNT },
			{ .name = "variable speed automata", .defaultLevel = OPTION_LEVEL_ON },

			// 1024x768. A first start replaces the size with the one the game runs at
			// (0x44C4C9), which the plugin makes the desktop's (ScreenOptions.h), and the
			// plugin's Default Settings takes the desktop's too, so this is never kept. Of
			// the four sizes the game knows (800x600 to 1600x1200) it is the likeliest to be
			// listed by a modern display, and an unlisted fullscreen size drops the game to
			// 16-bit colour (0x98E290).
			{ .name = "screen size", .defaultLevel = 1 },

			// 32-bit. The rules' Depth_16 and Depth_32 are 0 and 1.
			{ .name = "screen depth", .defaultLevel = 1 },

			// The game turns this into the first byte of the preferences at a first start
			// (0x44C4FA): on writes 0, off writes 1. The stock rules pick on for a fast PC.
			{ .name = "day and night", .defaultLevel = OPTION_LEVEL_ON },

			{ .name = "building variety", .defaultLevel = OPTION_LEVEL_HIGH, .levelProperties = BUILDING_VARIETY },
			{ .name = "building draw speed", .defaultLevel = OPTION_LEVEL_HIGH, .levelProperties = BUILDING_LOADER_SPEED, .stepCount = LEVEL_STEP_COUNT },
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

				// Rounded like the whole numbers below, so a slider step between off and on
				// takes whichever is nearer
				properties.SetBoolValue(id, value >= 0.5f);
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

		/** The value a fraction of the way from one level's value to the next one's. */
		float Interpolate(float from, float to, float fraction, PropertyScale scale)
		{
			// Even ratios need both ends above zero, which every logarithmic property has;
			// anything else falls back to even amounts rather than taking a logarithm of 0
			if (scale == PROPERTY_SCALE_LOGARITHMIC && from > 0.0f && to > 0.0f)
			{
				return from * powf(to / from, fraction);
			}

			return from + (to - from) * fraction;
		}

		/**
		 * A Low, Medium and High property's value at a step of a slider with stepCount
		 * steps. The first, middle and last steps are the levels' own values, exactly; the
		 * steps between share out the difference to the level on either side.
		 */
		float StepValue(LevelProperty const& property, uint32_t step, uint32_t stepCount)
		{
			uint32_t const middle = stepCount / 2;
			if (step == 0)
			{
				return property.low;
			}

			if (step == middle)
			{
				return property.medium;
			}

			if (step >= stepCount - 1)
			{
				return property.high;
			}

			bool const isBelowMiddle = step < middle;
			float const from = isBelowMiddle ? property.low : property.medium;
			float const to = isBelowMiddle ? property.medium : property.high;

			// Steps and the middle are small whole numbers, which a float holds exactly
			float const fraction = static_cast<float>(isBelowMiddle ? step : step - middle) / static_cast<float>(middle);
			return Interpolate(from, to, fraction, property.scale);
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

	uint32_t OptionGroupStepCount(uint32_t group)
	{
		return (group < OPTION_GROUP_COUNT) ? OPTION_GROUPS[group].stepCount : 0;
	}

	uint32_t OptionStepFromLevel(uint32_t group, uint32_t level)
	{
		uint32_t const stepCount = OptionGroupStepCount(group);
		if (stepCount == 0)
		{
			return 0;
		}

		switch (level)
		{
		case OPTION_LEVEL_LOW:
			return 0;

		case OPTION_LEVEL_MEDIUM:
			return stepCount / 2;

		default:
			return stepCount - 1;
		}
	}

	uint32_t OptionLevelFromStep(uint32_t group, uint32_t step)
	{
		// Nearer the first step than the middle one is Low, nearer the last one is High.
		// The middle of an odd count is a whole step, so no step is ever halfway.
		uint32_t const middle = OptionGroupStepCount(group) / 2;
		if (2 * step < middle)
		{
			return OPTION_LEVEL_LOW;
		}

		if (2 * step <= 3 * middle)
		{
			return OPTION_LEVEL_MEDIUM;
		}

		return OPTION_LEVEL_HIGH;
	}

	bool ApplyOptionGroupStep(cISC4RenderProperties& properties, uint32_t group, uint32_t step)
	{
		uint32_t const stepCount = OptionGroupStepCount(group);
		if (step >= stepCount)
		{
			return false;
		}

		for (LevelProperty const& property : OPTION_GROUPS[group].levelProperties)
		{
			SetProperty(properties, property.name, property.type, StepValue(property, step, stepCount));
		}

		return true;
	}

	void ApplyMachineProperties(cISC4RenderProperties& properties, bool isSoftwareDriver)
	{
		for (MachineProperty const& property : MACHINE_PROPERTIES)
		{
			SetProperty(properties, property.name, property.type, isSoftwareDriver ? property.software : property.hardware);
		}
	}
}
