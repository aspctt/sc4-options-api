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

#include "Logger.h"

namespace optionsapi
{
	//// Types

	/**
	 * What SC4OptionsAPI.ini beside the DLL holds. Only settings the player never changes
	 * in game belong there: the game's Plugins folder is often under Program Files, where
	 * the game cannot write, so options picked in the menus need a home of their own.
	 */
	struct Settings
	{
		LogLevel logLevel;
	};

	//// Public API

	/**
	 * Reads SC4OptionsAPI.ini. A missing file, or a value that cannot be read, leaves that
	 * setting at its default, so the plugin runs the same without the file.
	 */
	Settings LoadSettings(void);
}
