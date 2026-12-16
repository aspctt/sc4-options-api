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
 * The Mod Options button on the options toolbar, beside Play Options, in the region view
 * and the city view.
 *
 * The game builds both toolbars from UI scripts that UI mods replace, so the button is not
 * written into either script. Each time a view has built its toolbar, the plugin finds the
 * Play Options button, makes room among its neighbours and adds a small window of its own
 * holding the button, whose clicks come to the plugin and open the Mod Options window
 * (docs/mod-options.md 7.1).
 */
namespace optionsapi
{
	//// Public API

	/**
	 * Starts listening for the region and city views, once the game's message server is up,
	 * which it is by PostAppInit. Needs InstallUIScripts and InstallModOptionsWindow to have
	 * worked first. Calling it again does nothing.
	 */
	void InstallModOptionsButton(void);

	/** Stops listening, before the game shuts its message server down. */
	void UninstallModOptionsButton(void);
}
