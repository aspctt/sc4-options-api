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

/**
 * Takes the place of Graphics Rules.sgr and Video Cards.sgr.
 *
 * The game keeps its graphics rules in one object (GZCOM class 0x0A1D8285), which the app
 * creates at startup, hands its render properties (Init), asks to run the rules
 * (SetOptionsFromConfiguration), and from then on asks for one option group level at a
 * time (ApplyOptionGroupSetting, GetOptionGroupAutoSetting). Nothing else in the game
 * touches it. Those four virtual functions are replaced with the plugin's, so the .sgr
 * files are never opened, whether they are stock, hand-edited or missing, and the levels
 * come from the plugin's own tables (OptionGroups.h).
 */
namespace optionsapi
{
	//// Public API

	/**
	 * Puts the plugin's rules in place. Has to run before the app creates its rules object,
	 * so it is called when the plugin loads.
	 *
	 * Returns false, leaving the game's rules in place, on another build of the game or when
	 * another plugin changed the same virtual functions first. Calling it again once it has
	 * worked does nothing.
	 */
	bool InstallGraphicsRules(void);

	/**
	 * Lets go of the render properties at shutdown, before the app releases them.
	 *
	 * The replaced functions stay in place, since the plugin stays loaded until the process
	 * ends. A level the game still asks for after this sets nothing.
	 */
	void ReleaseGraphicsRules(void);
}
