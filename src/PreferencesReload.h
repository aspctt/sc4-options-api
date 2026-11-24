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
 * Makes the game read SimCity 4.cfg from the folder -UserDir names.
 *
 * The game loads its preferences (0x452653) before it reads its launch options
 * (0x45265A), so with -UserDir it reads the cfg in Documents\SimCity 4 instead, or none
 * at all, starts as on a first run and saves those choices over the right folder's cfg.
 * Every option it saves is then lost at each start.
 */
namespace optionsapi
{
	//// Public API

	/**
	 * Loads the preferences again from the -UserDir folder and puts the launch options back
	 * on top, as the game's own start does. Does nothing without -UserDir, without a cfg in
	 * that folder yet, or in a game version the addresses were not found in. Returns
	 * whether it reloaded.
	 *
	 * Must run while the plugins load (0x452CFC), which is after the launch options are read
	 * and before the game asks for its screen (0x45317D) and checks for a first start.
	 */
	bool ReloadPreferencesFromUserFolder(void);
}
