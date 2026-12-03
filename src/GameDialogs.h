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
 * What the game does around its own options dialogs, which the plugin's windows do in
 * the same way: pause while one is open, and tell the game once it changed the
 * preferences.
 */
namespace optionsapi
{
	//// Public API

	/**
	 * Pauses or resumes what the game pauses around its own dialogs, through its helper
	 * (0x5F91C0) with the services the stock options windows cover (0x7913B1, 0x76AB56).
	 */
	void PauseForDialog(bool isPausing);

	/**
	 * Tells the game's listeners that the preferences changed (0x231BBF91), as the stock
	 * options windows do once they saved them. The listeners refresh what the preferences
	 * change, such as the clouds and the pause when the game loses focus.
	 */
	void PostPreferencesChanged(void);
}
