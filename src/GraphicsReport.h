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

class cISC4App;

namespace optionsapi
{
	//// Public API

	/**
	 * Logs the graphics state the rules and the saved preferences left behind: the video
	 * preferences the Graphic Options menu edits at the info level, and every render
	 * property with its value at the debug level.
	 *
	 * It runs on every launch rather than only on request, so a player's log always shows
	 * what the game draws with.
	 */
	void LogGraphicsState(cISC4App& application);
}
