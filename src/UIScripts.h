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

class cIGZWin;

/**
 * UI scripts the plugin carries in the DLL rather than in a .dat file.
 *
 * The game builds its windows from UI scripts, text resources of type 0 in group
 * 0x96A006B0, through its UI script service. That service runs a script resource and a
 * script string the same way, one interpreter call apart (0x94BA80 and 0x94BA22), so its
 * ExecuteScriptResource is replaced to run the plugin's own instances from text and pass
 * every other key on. Windows then come from the service's usual CreateWindowFromScript,
 * which also sets their parent and finds their root.
 */
namespace optionsapi
{
	//// Types

	/** One of the plugin's UI scripts: the resource instance it answers to, and its text. */
	struct UIScript
	{
		uint32_t instance;
		char const* text;
	};

	//// Public API

	/**
	 * Puts the script service hook in place. Returns false, leaving the service alone, on
	 * another build of the game or when something else changed the same function first.
	 * Calling it again once it has worked does nothing.
	 */
	bool InstallUIScripts(void);

	/**
	 * Serves a script under its instance from now on. The script is kept by address, so it
	 * has to live as long as the process, which a constant does. Returns false when the
	 * plugin already serves as many scripts as it has room for.
	 */
	bool AddUIScript(UIScript const& script);

	/**
	 * Builds the window tree of one of the plugin's scripts and returns its root window,
	 * found by rootId, with a reference the caller releases. Returns null when the script
	 * service is missing or the script did not build.
	 */
	cIGZWin* CreateWindowFromUIScript(uint32_t instance, uint32_t rootId);

	/**
	 * Builds the window tree of one of the plugin's scripts inside an existing window, such as
	 * one of the game's toolbars, and returns its root as CreateWindowFromUIScript does. The
	 * parent holds the new window from then on and destroys it with itself.
	 */
	cIGZWin* CreateChildWindowFromUIScript(uint32_t instance, uint32_t rootId, cIGZWin* parent);
}
