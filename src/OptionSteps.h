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

/**
 * The step each Graphic Options slider is at, saved where the game saves its own options.
 *
 * The video preferences in SimCity 4.cfg hold one byte per row, with Low, Medium and High
 * as 1, 2 and 3, and the game, other plugins and a game without this one all read it
 * that way. So the byte keeps the stock level nearest the step, and the step itself goes
 * in SC4OptionsAPI Preferences.ini in the same folder. A step only counts while the byte
 * still holds its level: should anything else change the byte, its level wins.
 */
namespace optionsapi
{
	//// Public API

	/**
	 * Reads the saved steps. A missing file, or a step that is not a number on its slider,
	 * leaves that slider following its saved level. Reading again replaces what was read.
	 */
	void LoadOptionSteps(void);

	/**
	 * Writes the steps set since loading. Returns false when the game's folder is unknown
	 * or the file could not be written.
	 */
	bool SaveOptionSteps(void);

	/**
	 * The step a slider's group is at while the video preferences hold level for it: the
	 * saved step when its nearest level is that level, else the level's own step.
	 */
	uint32_t GetOptionStep(uint32_t group, uint32_t level);

	/**
	 * Remembers a slider's step until SaveOptionSteps writes it. Does nothing for a group
	 * without a slider or a step past its last.
	 */
	void SetOptionStep(uint32_t group, uint32_t step);
}
