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

/**
 * Where everything in the Mod Options window sits, and its windows' IDs, shared by the code
 * that writes the window's UI script and the code that runs the window
 * (docs/mod-options.md 7.2 and 7.4).
 *
 * The window shows any number of mods and settings through two fixed pools of rows: the mod
 * list's on the left and the page's on the right. Scrolling fills the same rows with other
 * entries, so the script never holds a mod's own text and its size never changes. The IDs
 * were drawn at random and checked against the game's scripts and the cloned mods
 * (docs/mod-options.md, appendix).
 */
namespace optionsapi
{
	//// Types

	/** The windows each row of the mod list is made of, in ID order. */
	enum class ListPart : uint32_t
	{
		// The mod's on and off switch for the next start
		Checkbox = 0,

		// Its name in the normal colour, in grey for a mod off or not running, and in red for
		// one whose page has a problem. One of the three shows, so no colour changes at run time.
		Name = 1,
		GreyName = 2,
		RedName = 3,

		// An invisible button over the name, whose click selects the mod
		HitZone = 4,

		Count = 5,
	};

	/** The windows each row of the page is made of, in ID order. A line shows the ones it needs. */
	enum class PagePart : uint32_t
	{
		// "*" for a value that waits for the next start, "!" for one that is fixed or not saved
		Marker = 0,

		// The setting's label, and a note's text when widened
		Label = 1,

		// A heading in a larger font
		Heading = 2,

		// A radio button's or a flag's own text, right of its box
		SideText = 3,

		// An invisible button over the label, whose hover fills the description
		HoverZone = 4,

		Checkbox = 5,
		Radio = 6,
		Dropdown = 7,
		Slider = 8,
		Field = 9,
		Arrows = 10,

		Count = 11,
	};

	//// Constants

	// The script, served from the plugin, and its root
	constexpr uint32_t MOD_OPTIONS_SCRIPT_INSTANCE = 0x57FC6264;
	constexpr uint32_t MOD_OPTIONS_ROOT_ID = 0x04120000;

	// The fixed windows
	constexpr uint32_t MOD_OPTIONS_PANEL_ID = 0x04120001;
	constexpr uint32_t MOD_OPTIONS_LIST_BOX_ID = 0x04120002;
	constexpr uint32_t MOD_OPTIONS_PAGE_BOX_ID = 0x04120003;
	constexpr uint32_t MOD_OPTIONS_LIST_SELECTION_ID = 0x04120006;
	constexpr uint32_t MOD_OPTIONS_LIST_SCROLLBAR_ID = 0x04120007;

	// The line in the mod list between mods with settings and those without, moved to its row
	constexpr uint32_t MOD_OPTIONS_LIST_SEPARATOR_ID = 0x04120017;
	constexpr uint32_t MOD_OPTIONS_MOD_NAME_ID = 0x04120008;
	constexpr uint32_t MOD_OPTIONS_FACTS_ID = 0x04120009;
	constexpr uint32_t MOD_OPTIONS_PAGE_NOTICE_ID = 0x0412000A;
	constexpr uint32_t MOD_OPTIONS_PAGE_SCROLLBAR_ID = 0x0412000B;
	constexpr uint32_t MOD_OPTIONS_DESCRIPTION_ID = 0x0412000C;
	constexpr uint32_t MOD_OPTIONS_ACCEPT_ID = 0x04120010;
	constexpr uint32_t MOD_OPTIONS_CANCEL_ID = 0x04120011;
	constexpr uint32_t MOD_OPTIONS_DEFAULT_SETTINGS_ID = 0x04120012;

	// The notice box over the middle of the panel, hidden until the window asks a question or
	// says what an Accept did (docs/mod-options.md 7.2 and 7.5): the box, its text, and its two
	// buttons, of which a notice with one answer shows only the right-hand one. IDs from the
	// free part of the fixed controls' range (docs/mod-options.md, appendix).
	constexpr uint32_t MOD_OPTIONS_NOTICE_ID = 0x04120013;
	constexpr uint32_t MOD_OPTIONS_NOTICE_TEXT_ID = 0x04120014;
	constexpr uint32_t MOD_OPTIONS_NOTICE_LEFT_BUTTON_ID = 0x04120015;
	constexpr uint32_t MOD_OPTIONS_NOTICE_RIGHT_BUTTON_ID = 0x04120016;

	// A hidden, unwrapped label in the page's body font, which measures how wide one line of
	// text is, to wrap notes and shorten names
	constexpr uint32_t MOD_OPTIONS_RULER_ID = 0x04120020;

	// The mod list: rows of 22 pixels from y 10 within the list box, 20 of them
	constexpr uint32_t LIST_ROW_COUNT = 20;
	constexpr int32_t LIST_FIRST_ROW_TOP = 10;
	constexpr int32_t LIST_ROW_HEIGHT = 22;
	constexpr uint32_t LIST_ROW_FIRST_ID = 0x04121000;
	constexpr uint32_t LIST_ROW_ID_STRIDE = 0x10;

	// The page: lines of 24 pixels from y 50 within the page box, 13 of them
	constexpr uint32_t PAGE_ROW_COUNT = 13;
	constexpr int32_t PAGE_FIRST_ROW_TOP = 50;
	constexpr int32_t PAGE_ROW_HEIGHT = 24;
	constexpr uint32_t PAGE_ROW_FIRST_ID = 0x04122000;
	constexpr uint32_t PAGE_ROW_ID_STRIDE = 0x20;

	// Where a page row's controls start, right of the labels, and where the widest end
	constexpr int32_t PAGE_CONTROL_LEFT = 242;
	constexpr int32_t PAGE_CONTROL_RIGHT = 478;

	// A label's left edge, moved right by one step per indent level
	constexpr int32_t PAGE_LABEL_LEFT = 12;
	constexpr int32_t PAGE_INDENT_STEP = 12;

	// A number row: the field ends at 436 with the arrows after it, and a slider or a named
	// number's dropdown fills the room left of the field, 6 pixels short of it
	constexpr int32_t FIELD_RIGHT = 436;
	constexpr int32_t ARROWS_LEFT = 439;
	constexpr int32_t ARROWS_RIGHT = 454;
	constexpr int32_t FIELD_GAP = 6;

	// The number field's width: 8 pixels a character and 8 more, never under 48, so a budget
	// of ten digits is not cut (docs/mod-options.md 7.4)
	constexpr int32_t FIELD_PIXELS_PER_CHARACTER = 8;
	constexpr int32_t FIELD_MINIMUM_WIDTH = 48;

	// A slider narrower than this cannot be dragged usefully, so its row shows the field alone
	constexpr int32_t MINIMUM_SLIDER_WIDTH = 80;

	// How wide the texts of a row may be before they are shortened with "...": a list name, a
	// label at no indent, a radio button's or flag's own text, a heading and the mod's name
	constexpr int32_t LIST_NAME_WIDTH = 162;
	constexpr int32_t PAGE_LABEL_WIDTH = PAGE_CONTROL_LEFT - 4 - PAGE_LABEL_LEFT;
	constexpr int32_t PAGE_SIDE_TEXT_WIDTH = PAGE_CONTROL_RIGHT - PAGE_CONTROL_LEFT - 20;
	constexpr int32_t PAGE_HEADING_WIDTH = PAGE_CONTROL_RIGHT - PAGE_LABEL_LEFT;
	constexpr int32_t MOD_NAME_WIDTH = 320;

	// The facts line right of the mod's name, from x 334 to the page's edge at 500: shortened to
	// fit, so a long one such as "1.10.2.0, the game's Plugins folder" never runs left over the
	// name. It is drawn right-aligned in GenBodyLight, an italic, while the ruler measures in
	// GenBodyMedium, taken as the wider of the two (not measured in game).
	constexpr int32_t FACTS_LEFT = 334;
	constexpr int32_t FACTS_WIDTH = 166;

	// The page notice, one line across the page box under the mod's name, shortened to fit
	constexpr int32_t PAGE_NOTICE_WIDTH = 490;

	// The notice box's text within the box: wrapped, and measured by the window so the lines
	// it lists stop before they run past its buttons
	constexpr int32_t NOTICE_TEXT_LEFT = 20;
	constexpr int32_t NOTICE_TEXT_TOP = 16;
	constexpr int32_t NOTICE_TEXT_RIGHT = 380;
	constexpr int32_t NOTICE_TEXT_BOTTOM = 120;

	//// Public API

	/** The ID of one window of a mod list row. */
	constexpr uint32_t ListPartId(uint32_t row, ListPart part)
	{
		return LIST_ROW_FIRST_ID + LIST_ROW_ID_STRIDE * row + static_cast<uint32_t>(part);
	}

	/** The ID of one window of a page row. */
	constexpr uint32_t PagePartId(uint32_t row, PagePart part)
	{
		return PAGE_ROW_FIRST_ID + PAGE_ROW_ID_STRIDE * row + static_cast<uint32_t>(part);
	}

	/** A list row's top within the list box. */
	constexpr int32_t ListRowTop(uint32_t row)
	{
		return LIST_FIRST_ROW_TOP + LIST_ROW_HEIGHT * static_cast<int32_t>(row);
	}

	/** A page row's top within the page box. */
	constexpr int32_t PageRowTop(uint32_t row)
	{
		return PAGE_FIRST_ROW_TOP + PAGE_ROW_HEIGHT * static_cast<int32_t>(row);
	}
}
