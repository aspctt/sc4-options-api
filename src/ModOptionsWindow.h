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
 * The Mod Options window, where players change other DLL mods' settings and switch mods on
 * or off (docs/mod-options.md). It opens from the plugin's own button on the options
 * toolbar (ModOptionsButton.h), since the game has no window of its own to replace.
 *
 * The window shows any number of mods and settings through two pools of rows, the mod list on
 * the left and the chosen mod's page on the right, laid out for an 800x600 screen. The list
 * holds SC4 Options API's own entry and every DLL in both Plugins folders, read afresh at each
 * opening, each with a checkbox that switches it on or off for the next start
 * (docs/mod-options.md 6.5 and 7.3). Everything it saves goes through the session
 * (ModOptionsSession.h): written at Accept, or queued for the game's close.
 */
namespace optionsapi
{
	//// Public API

	/**
	 * Serves the window's UI script. Needs InstallUIScripts to have worked first. Returns
	 * false, leaving the window unavailable, on another build of the game or when the plugin
	 * has no room for another script. Calling it again once it has worked does nothing.
	 */
	bool InstallModOptionsWindow(void);

	/**
	 * Builds the window and runs it modal until it is closed, on the game's thread. Does
	 * nothing while it is already open or before InstallModOptionsWindow has worked.
	 */
	void OpenModOptionsWindow(void);
}
