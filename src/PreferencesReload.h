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

#include <SC4VideoPreferences.h>

/**
 * Reads SimCity 4.cfg again while the plugins load, for two reasons.
 *
 * The game loads its preferences (0x452653) before it reads its launch options
 * (0x45265A), so with -UserDir it reads the cfg in Documents\SimCity 4 instead, or none
 * at all, starts as on a first run and saves those choices over the right folder's cfg.
 * Every option it saves is then lost at each start.
 *
 * The launch options also write straight into the preferences, so once the game is up
 * nothing tells -r's size from the saved one. Between the load and the launch options is
 * the one moment the preferences are the file's own, which LaunchOptions.h keeps.
 */
namespace optionsapi
{
	//// Public API

	/**
	 * Loads the preferences again from the folder the game now knows, and puts the launch
	 * options back on top, as the game's own start does. Does nothing without a cfg in that
	 * folder yet, or in a game version the addresses were not found in. Returns whether it
	 * reloaded; a second call does nothing and returns the first one's answer.
	 *
	 * Must run while the plugins load (0x452CFC), which is after the launch options are read
	 * and before the game asks for its screen (0x45317D) and checks for a first start.
	 */
	bool ReloadPreferences(void);

	/**
	 * The video preferences as SimCity 4.cfg holds them, before the launch options went on
	 * top. Returns false, leaving video alone, when ReloadPreferences did not read the file.
	 */
	bool GetFileVideoPreferences(SC4VideoPreferences& video);
}
