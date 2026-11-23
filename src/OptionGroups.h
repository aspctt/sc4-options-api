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

#pragma once

//// Dependencies

#include <stdint.h>

class cISC4RenderProperties;

/**
 * The option groups Graphics Rules.sgr defined, built into the plugin.
 *
 * The game numbers its graphics options: each menu row is a group, each choice in it a
 * level, and a level stands for a few render properties. The game asks for a group's
 * level by number (0x44A1C0) and never looks inside the rules itself, so the plugin can
 * answer with these tables and the .sgr file is never needed.
 *
 * The values are the stock file's, so a level looks the same with or without the plugin.
 */
namespace optionsapi
{
	//// Constants

	// The groups, numbered as the game asks for them (Graphics Rules.sgr's "set" lines)
	constexpr uint32_t OPTION_GROUP_VISUAL_EFFECTS = 0;
	constexpr uint32_t OPTION_GROUP_CARS_SIMS = 1;
	constexpr uint32_t OPTION_GROUP_SHADOWS = 2;
	constexpr uint32_t OPTION_GROUP_TEXTURE_QUALITY = 3;
	constexpr uint32_t OPTION_GROUP_CLOUDS_FOG = 4;
	constexpr uint32_t OPTION_GROUP_WAVES = 5;
	constexpr uint32_t OPTION_GROUP_DRIVER = 6;
	constexpr uint32_t OPTION_GROUP_CURSOR = 7;
	constexpr uint32_t OPTION_GROUP_TRANSLUCENCY = 8;
	constexpr uint32_t OPTION_GROUP_CITY_DETAIL = 9;
	constexpr uint32_t OPTION_GROUP_VARIABLE_SPEED_AUTOMATA = 10;
	constexpr uint32_t OPTION_GROUP_SCREEN_SIZE = 11;
	constexpr uint32_t OPTION_GROUP_SCREEN_DEPTH = 12;
	constexpr uint32_t OPTION_GROUP_DAY_NIGHT = 13;
	constexpr uint32_t OPTION_GROUP_BUILDING_VARIETY = 14;
	constexpr uint32_t OPTION_GROUP_BUILDING_LOADER_SPEED = 15;
	constexpr uint32_t OPTION_GROUP_COUNT = 16;

	// The levels, as the rules named them. A row with Low, Medium and High saves 1, 2 or 3
	// in the video preferences, an on and off row 0 or 1.
	constexpr uint32_t OPTION_LEVEL_OFF = 0;
	constexpr uint32_t OPTION_LEVEL_ON = 1;
	constexpr uint32_t OPTION_LEVEL_LOW = 1;
	constexpr uint32_t OPTION_LEVEL_MEDIUM = 2;
	constexpr uint32_t OPTION_LEVEL_HIGH = 3;

	//// Public API

	/** The group's name for the log, or "unknown group" past the last one. */
	char const* OptionGroupName(uint32_t group);

	/**
	 * Sets the render properties a group's level stands for.
	 *
	 * Returns false, setting nothing, for a level the group does not have or a group that
	 * sets no properties at all (the renderer, the screen size and depth, day and night,
	 * variable speed automata: the game reads those from the preferences instead). The
	 * game's own rules ignore such a request the same way (0x7CE870).
	 */
	bool ApplyOptionGroup(cISC4RenderProperties& properties, uint32_t group, uint32_t level);

	/**
	 * The level the plugin recommends for a group, which a first start and the Graphic
	 * Options window's Default Settings pick: both fill the video preferences from these
	 * through GetAutoVideoPreferences (0x44A330, called at 0x44C4C6 and 0x792EAE).
	 * High and on everywhere, since every PC that runs the game today outdoes the fastest
	 * machine the stock rules knew.
	 */
	uint32_t DefaultOptionLevel(uint32_t group);

	/**
	 * How many steps the group's slider in the Graphic Options window has, from Low at the
	 * first to High at the last with Medium in the middle, or 0 for a group without one.
	 * Always odd, so Medium has a step of its own.
	 */
	uint32_t OptionGroupStepCount(uint32_t group);

	/**
	 * The step a Low, Medium or High level sits at on the group's slider. Any other level
	 * counts as High. 0 for a group without steps.
	 */
	uint32_t OptionStepFromLevel(uint32_t group, uint32_t level);

	/**
	 * The stock level nearest a step, which is what the video preferences save for it: the
	 * game, other plugins and a game without this one only know Low, Medium and High.
	 */
	uint32_t OptionLevelFromStep(uint32_t group, uint32_t step);

	/**
	 * Sets the render properties for one step of a group's slider. The first, middle and
	 * last steps set exactly what Low, Medium and High do; the steps between share out the
	 * difference, with whole numbers and switches rounded to the nearer value.
	 *
	 * Returns false, setting nothing, for a group without steps or a step past its last.
	 */
	bool ApplyOptionGroupStep(cISC4RenderProperties& properties, uint32_t group, uint32_t step);

	/**
	 * Sets the properties the stock rules chose from the machine rather than from a menu
	 * row: texture stages, the texture cache, backing store updates, sound detail.
	 *
	 * Every modern graphics card passes the stock tests for the best of these, so hardware
	 * drawing gets them without asking about the card. The software renderer keeps the
	 * values the stock rules gave it.
	 */
	void ApplyMachineProperties(cISC4RenderProperties& properties, bool isSoftwareDriver);
}
