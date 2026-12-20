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

#include <string>

/**
 * The kinds of setting a mod can offer and how each is drawn (docs/mod-options.md 2.2), shared
 * by the declaration parser (Declarations.h) and the window's page (ModOptionsPage.h). Kept on
 * their own so the page can hold a declaration's row without the two headers including each
 * other.
 */
namespace optionsapi
{
	//// Types

	/** What a setting stores and how it is drawn. */
	enum class SettingKind : uint32_t
	{
		Heading,
		Note,
		Checkbox,
		Choice,
		Number,
		Text,
		Flags,
	};

	/** How a choice is drawn: radio buttons for a few short options, else a dropdown. */
	enum class ChoiceStyle : uint32_t
	{
		Automatic,
		RadioButtons,
		Dropdown,
	};

	/** How a number is drawn: a slider with a field and arrows, or the field and arrows alone. */
	enum class NumberStyle : uint32_t
	{
		Automatic,
		Slider,
		Field,
	};

	/** One option of a choice, one named value of a number, or one name of a set of flags. */
	struct ChoiceItem
	{
		std::string value;
		std::string label;
	};
}
