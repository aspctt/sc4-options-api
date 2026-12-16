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
 * The ModOptions cheat code, a second way into the Mod Options window for when a UI mod hides
 * or replaces the options toolbar (docs/mod-options.md 7.1). Typed in the game's cheat box,
 * it opens the same window as the toolbar button.
 */
namespace optionsapi
{
	//// Public API

	/**
	 * Registers the cheat with the game's cheat manager, which the app has by PostAppInit.
	 * Needs InstallModOptionsWindow to have worked first. Calling it again does nothing.
	 */
	void InstallModOptionsCheat(void);

	/** Takes the cheat back, before the game shuts its cheat manager down. */
	void UninstallModOptionsCheat(void);
}
