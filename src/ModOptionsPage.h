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

#include <stddef.h>
#include <stdint.h>

#include <string>
#include <vector>

/**
 * A mod's page in the Mod Options window, as the window shows it: its settings, their values
 * while the window is open, and the display lines the page's pooled rows show
 * (docs/mod-options.md 2.2 and 7.4).
 *
 * Nothing here calls the game, so it can be tested on its own. A value is kept as text, the
 * way the mod's ini spells it, and numbers are read as whole numbers scaled by their decimal
 * places, so no rounding of floating point can change what is written.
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

	/** One setting of a page, and its value while the window is open. */
	struct PageSetting
	{
		std::string id;
		SettingKind kind = SettingKind::Checkbox;
		std::string label;
		std::string description;
		uint32_t indent = 0;

		// A choice's options, a number's named values, or a set's flag names
		std::vector<ChoiceItem> items;
		ChoiceStyle choiceStyle = ChoiceStyle::Automatic;
		NumberStyle numberStyle = NumberStyle::Automatic;

		// A number's range and step, scaled by 10 to the power of its decimal places
		int64_t minimum = 0;
		int64_t maximum = 0;
		int64_t step = 1;
		uint32_t decimals = 0;
		std::string unit;

		// A checkbox's two words, as the ini spells them
		std::string onWord = "true";
		std::string offWord = "false";

		// The most bytes a text may hold
		uint32_t maximumLength = 260;

		// The value as the ini spells it: the default, the one the window opened with, and the
		// one chosen since
		std::string defaultValue;
		std::string openedValue;
		std::string value;

		// Whether a change waits for the next start
		bool isNextStart = true;
	};

	/** A mod's page. */
	struct ModPage
	{
		std::string name;
		std::string facts;
		std::string description;
		std::vector<PageSetting> settings;
	};

	/** How a mod's name is drawn in the list. */
	enum class ModMark : uint32_t
	{
		// Running, and on at the next start
		Normal,

		// Off, or not running this session
		Grey,

		// Its page has a problem, which its page says; wins over grey
		Red,
	};

	/** One entry of the mod list: the mod, its switch and its page. */
	struct ModEntry
	{
		std::string name;

		// Whether it has an on and off switch, which every DLL but SC4 Options API has, and
		// whether it is on at the next start
		bool hasSwitch = true;
		bool isOn = true;
		bool wasOnWhenOpened = true;

		ModMark mark = ModMark::Normal;
		ModPage page;
	};

	/** What one display line of a page is. */
	enum class LineKind : uint32_t
	{
		Blank,
		Heading,
		NoteLine,
		Checkbox,
		RadioOption,
		Dropdown,
		FlagName,
		Slider,
		Field,
		NamedNumber,
		Text,
	};

	/** One line of a page, shown in one pooled row. */
	struct DisplayLine
	{
		LineKind kind = LineKind::Blank;

		// The setting the line belongs to, and for a radio option or a flag, which item
		size_t setting = 0;
		size_t item = 0;

		// A note line's own text, already wrapped
		std::string text;
	};

	/**
	 * Splits a note's text into lines that fit the page. The window measures text with the
	 * game's fonts, which only it can reach, so it lends a wrapper of its own.
	 */
	class NoteWrapper
	{
	public:
		virtual std::vector<std::string> Wrap(std::string const& text) = 0;

	protected:
		~NoteWrapper(void) = default;
	};

	//// Constants

	// The most options a choice shows as radio buttons before it becomes a dropdown
	constexpr size_t MAXIMUM_RADIO_OPTIONS = 4;

	// The most steps a slider has before a number is shown as a field alone: a 160 pixel track
	// cannot reach more values than that by dragging
	constexpr int64_t MAXIMUM_SLIDER_STEPS = 2000;

	//// Public API

	/** The lines a page shows, top to bottom. Notes are wrapped by the wrapper given. */
	std::vector<DisplayLine> BuildDisplayLines(ModPage const& page, NoteWrapper& wrapper);

	/** Whether a choice is drawn as radio buttons, after its style and its number of options. */
	bool IsShownAsRadioButtons(PageSetting const& setting);

	/**
	 * Whether a number is drawn with a slider, after its style, its number of steps and the
	 * room its field leaves the slider.
	 */
	bool IsShownWithSlider(PageSetting const& setting);

	/** How wide a number's field is drawn, from the longest value it can hold. */
	int32_t NumberFieldWidth(PageSetting const& setting);

	/** How many steps a number has from its minimum to its maximum. */
	int64_t CountSteps(PageSetting const& setting);

	/**
	 * Reads a number as the setting writes it, into a whole number scaled by its decimal
	 * places. False for text that is not a plain decimal number, or has more decimal places.
	 */
	bool ParseScaledNumber(std::string const& text, uint32_t decimals, int64_t& outValue);

	/**
	 * Reads a number a player typed, more forgiving than a file: spaces around it are left
	 * out, and decimal places past the setting's are rounded, half away from zero. False for
	 * text that is no number.
	 */
	bool ParseTypedNumber(std::string const& text, uint32_t decimals, int64_t& outValue);

	/** Writes a scaled number with exactly its decimal places, as the ini gets it. */
	std::string FormatScaledNumber(int64_t value, uint32_t decimals);

	/**
	 * Whether two values of a setting mean the same, as the setting's mod reads them: words
	 * without case, numbers by value and flags as sets, so a spelling the window did not
	 * change never counts as a change.
	 */
	bool IsSameValue(PageSetting const& setting, std::string const& first, std::string const& second);

	/** Whether a checkbox's value reads as on. */
	bool IsCheckboxOn(PageSetting const& setting);

	/** Whether a set of flags holds a name. Names compare without case. */
	bool HasFlag(PageSetting const& setting, std::string const& name);

	/** The setting's value with one flag added or removed, the names in declaration order. */
	std::string ToggleFlag(PageSetting const& setting, std::string const& name);
}
