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

class cIGZCOM;

/**
 * Keeps sc4-graphics-options from changing anything while this plugin is installed.
 *
 * Both plugins set the renderer, the window mode, the screen size and the colour depth,
 * and two plugins writing the same preferences would fight. sc4-graphics-options writes
 * them in its PreFrameWorkInit and saves them, asks the game for its own screen and
 * driver, hooks window creation for its borderless mode, patches DirectX 7's colour
 * depth, adds -Intro:off, sets pausing on focus loss and changes render properties after
 * the game starts. All of it runs from the one framework hook its director adds as it
 * loads, in every release so far (1.3.0 to 1.4.1). With that hook taken out of the
 * framework, the plugin stays loaded with none of its settings in effect.
 *
 * The game loads the plugins one at a time in its app's PreFrameWorkInit (0x452360),
 * starting each as it loads it (cGZCOM's AddLibrary, 0x87C081), so sc4-graphics-options
 * may load before or after this plugin, by its folder and its name. The hooks' own
 * PreFrameWorkInit follows at once, and runs every hook in a copy of the list made
 * beforehand (0x87A286), so a hook taken out from inside one of them would still run.
 * Before the game runs the hooks is the only time to take it out.
 */
namespace optionsapi
{
	//// Public API

	/**
	 * Takes sc4-graphics-options' hook out of the framework if it loaded before this
	 * plugin, and watches each plugin the game loads after it until
	 * FinishGraphicsOptionsGuard. Called from the plugin's OnStart, with the COM the game
	 * started it with. Calling it again changes nothing.
	 */
	void InstallGraphicsOptionsGuard(cIGZCOM& com);

	/** Stops watching the plugins the game loads, which it has all loaded by PreFrameWorkInit. */
	void FinishGraphicsOptionsGuard(void);
}
