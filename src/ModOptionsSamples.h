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

#include "ModOptionsPage.h"

#include <vector>

/**
 * Made-up mods and settings that fill the Mod Options window until it reads real ones
 * (docs/mod-options.md 9, step 2): enough mods for the list to scroll, every colour a name
 * can have, and one page with every kind of setting, long enough to scroll, so each control
 * can be tried in game. Nothing is saved from them.
 */
namespace optionsapi
{
	//// Public API

	/** The made-up mods, "Options API" first. */
	std::vector<ModEntry> MakeSampleMods(void);
}
