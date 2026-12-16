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

//// Dependencies

#include "ModOptionsPage.h"
#include "ModOptionsLayout.h"

#include <string.h>

#include <algorithm>

namespace optionsapi
{
	//// Constants

	namespace
	{
		// What separates the names in a set of flags, until a declaration can choose another
		constexpr char FLAG_SEPARATOR = ',';

		// The most digits a number may have, the decimal places it is padded to included, so
		// its scaled value cannot pass 64 bits
		constexpr size_t MAXIMUM_DIGITS = 18;
	}

	//// Private Functions

	namespace
	{
		/** Whether two texts are the same, ignoring the case of ASCII letters. */
		bool IsSameIgnoringCase(std::string const& first, std::string const& second)
		{
			return _stricmp(first.c_str(), second.c_str()) == 0;
		}

		/** The text without spaces and tabs at either end. */
		std::string Trim(std::string const& text)
		{
			size_t const first = text.find_first_not_of(" \t");
			if (first == std::string::npos)
			{
				return std::string();
			}

			size_t const last = text.find_last_not_of(" \t");
			return text.substr(first, last - first + 1);
		}

		/** The names a set of flags holds, as written, empty items left out. */
		std::vector<std::string> SplitFlags(std::string const& value)
		{
			std::vector<std::string> names;
			size_t start = 0;
			while (start <= value.size())
			{
				size_t end = value.find(FLAG_SEPARATOR, start);
				if (end == std::string::npos)
				{
					end = value.size();
				}

				std::string const name = Trim(value.substr(start, end - start));
				if (!name.empty())
				{
					names.push_back(name);
				}

				start = end + 1;
			}

			return names;
		}

		/** Whether every name of one list is in another, ignoring case. */
		bool HoldsAll(std::vector<std::string> const& holder, std::vector<std::string> const& names)
		{
			for (std::string const& name : names)
			{
				bool isHeld = false;
				for (std::string const& held : holder)
				{
					isHeld = isHeld || IsSameIgnoringCase(held, name);
				}

				if (!isHeld)
				{
					return false;
				}
			}

			return true;
		}

		/** Adds a choice's lines: one per option as radio buttons, else one dropdown. */
		void AddChoiceLines(PageSetting const& setting, size_t settingIndex, std::vector<DisplayLine>& lines)
		{
			if (!IsShownAsRadioButtons(setting))
			{
				lines.push_back({ LineKind::Dropdown, settingIndex, 0, std::string() });
				return;
			}

			for (size_t item = 0; item < setting.items.size(); ++item)
			{
				lines.push_back({ LineKind::RadioOption, settingIndex, item, std::string() });
			}
		}
	}

	//// Public API

	std::vector<DisplayLine> BuildDisplayLines(ModPage const& page, NoteWrapper& wrapper)
	{
		std::vector<DisplayLine> lines;
		for (size_t index = 0; index < page.settings.size(); ++index)
		{
			PageSetting const& setting = page.settings[index];
			switch (setting.kind)
			{
			case SettingKind::Heading:
				// A blank line sets each heading off from what is above it, unless it is first
				if (!lines.empty())
				{
					lines.push_back({ LineKind::Blank, index, 0, std::string() });
				}

				lines.push_back({ LineKind::Heading, index, 0, std::string() });
				break;

			case SettingKind::Note:
				for (std::string const& noteLine : wrapper.Wrap(setting.label))
				{
					lines.push_back({ LineKind::NoteLine, index, 0, noteLine });
				}

				break;

			case SettingKind::Checkbox:
				lines.push_back({ LineKind::Checkbox, index, 0, std::string() });
				break;

			case SettingKind::Choice:
				AddChoiceLines(setting, index, lines);
				break;

			case SettingKind::Number:
				if (!setting.items.empty())
				{
					lines.push_back({ LineKind::NamedNumber, index, 0, std::string() });
				}
				else
				{
					lines.push_back({ IsShownWithSlider(setting) ? LineKind::Slider : LineKind::Field, index, 0, std::string() });
				}

				break;

			case SettingKind::Text:
				lines.push_back({ LineKind::Text, index, 0, std::string() });
				break;

			case SettingKind::Flags:
				// A flag with no label is kept when the file holds it, but has no checkbox
				for (size_t item = 0; item < setting.items.size(); ++item)
				{
					if (!setting.items[item].label.empty())
					{
						lines.push_back({ LineKind::FlagName, index, item, std::string() });
					}
				}

				break;
			}
		}

		return lines;
	}

	bool IsShownAsRadioButtons(PageSetting const& setting)
	{
		switch (setting.choiceStyle)
		{
		case ChoiceStyle::RadioButtons:
			return true;

		case ChoiceStyle::Dropdown:
			return false;

		default:
			return setting.items.size() >= 2 && setting.items.size() <= MAXIMUM_RADIO_OPTIONS;
		}
	}

	bool IsShownWithSlider(PageSetting const& setting)
	{
		int64_t const steps = CountSteps(setting);
		if (steps < 1 || steps > MAXIMUM_SLIDER_STEPS || setting.numberStyle == NumberStyle::Field)
		{
			return false;
		}

		// A wide field leaves the slider too little room to drag (docs/mod-options.md 7.4)
		int32_t const sliderWidth = FIELD_RIGHT - NumberFieldWidth(setting) - FIELD_GAP - PAGE_CONTROL_LEFT;
		return sliderWidth >= MINIMUM_SLIDER_WIDTH;
	}

	int32_t NumberFieldWidth(PageSetting const& setting)
	{
		// At most 20 characters a number, so the count fits an int32_t exactly
		size_t const characters = std::max(FormatScaledNumber(setting.minimum, setting.decimals).size(), FormatScaledNumber(setting.maximum, setting.decimals).size());
		return std::max(FIELD_MINIMUM_WIDTH, static_cast<int32_t>(characters) * FIELD_PIXELS_PER_CHARACTER + FIELD_PIXELS_PER_CHARACTER);
	}

	int64_t CountSteps(PageSetting const& setting)
	{
		if (setting.step <= 0 || setting.maximum < setting.minimum)
		{
			return 0;
		}

		return (setting.maximum - setting.minimum) / setting.step;
	}

	bool ParseScaledNumber(std::string const& text, uint32_t decimals, int64_t& outValue)
	{
		// An optional minus, whole digits, then a point and at most the setting's decimal places
		size_t position = 0;
		bool const isNegative = !text.empty() && text[0] == '-';
		if (isNegative)
		{
			++position;
		}

		int64_t value = 0;
		size_t digits = 0;
		while (position < text.size() && text[position] >= '0' && text[position] <= '9')
		{
			value = value * 10 + (text[position] - '0');
			++digits;
			++position;
		}

		uint32_t places = 0;
		if (position < text.size() && text[position] == '.')
		{
			++position;
			while (position < text.size() && text[position] >= '0' && text[position] <= '9')
			{
				if (places == decimals)
				{
					return false;
				}

				value = value * 10 + (text[position] - '0');
				++places;
				++digits;
				++position;
			}
		}

		// The padding below counts towards the limit, or a short number with many places
		// would pass 64 bits
		if (digits == 0 || digits + (decimals - places) > MAXIMUM_DIGITS || position != text.size())
		{
			return false;
		}

		// Fewer places than the setting has count as zeros after them
		for (; places < decimals; ++places)
		{
			value *= 10;
		}

		outValue = isNegative ? -value : value;
		return true;
	}

	bool ParseTypedNumber(std::string const& text, uint32_t decimals, int64_t& outValue)
	{
		std::string const trimmed = Trim(text);

		// Up to the setting's places it is a number as a file writes it; the first place past
		// them decides the rounding, and the rest are left out
		size_t const point = trimmed.find('.');
		std::string kept = trimmed;
		char roundingDigit = '0';
		if (point != std::string::npos && trimmed.size() - point - 1 > decimals)
		{
			kept = trimmed.substr(0, point + 1 + decimals);
			roundingDigit = trimmed[point + 1 + decimals];
			for (size_t index = point + 1 + decimals; index < trimmed.size(); ++index)
			{
				if (trimmed[index] < '0' || trimmed[index] > '9')
				{
					return false;
				}
			}

			// "1." with no places left reads as "1"
			if (kept.back() == '.')
			{
				kept.pop_back();
			}
		}

		int64_t value = 0;
		if (!ParseScaledNumber(kept, decimals, value))
		{
			return false;
		}

		if (roundingDigit >= '5')
		{
			value += (!kept.empty() && kept[0] == '-') ? -1 : 1;
		}

		outValue = value;
		return true;
	}

	std::string FormatScaledNumber(int64_t value, uint32_t decimals)
	{
		// The size of the value without its sign, which holds even the most negative int64_t:
		// one is added back after the negation, which would otherwise overflow
		bool const isNegative = value < 0;
		uint64_t magnitude = isNegative ? static_cast<uint64_t>(-(value + 1)) + 1 : static_cast<uint64_t>(value);

		// The digits from the last, the decimal places first, then at least one whole digit. A
		// digit from 0 to 9 added to '0' is a character, so the casts below are exact.
		std::string reversed;
		for (uint32_t place = 0; place < decimals; ++place)
		{
			reversed.push_back(static_cast<char>('0' + magnitude % 10));
			magnitude /= 10;
		}

		if (decimals > 0)
		{
			reversed.push_back('.');
		}

		do
		{
			reversed.push_back(static_cast<char>('0' + magnitude % 10));
			magnitude /= 10;
		} while (magnitude > 0);

		if (isNegative)
		{
			reversed.push_back('-');
		}

		return std::string(reversed.rbegin(), reversed.rend());
	}

	bool IsSameValue(PageSetting const& setting, std::string const& first, std::string const& second)
	{
		switch (setting.kind)
		{
		case SettingKind::Number:
		{
			int64_t firstValue = 0;
			int64_t secondValue = 0;
			if (ParseScaledNumber(first, setting.decimals, firstValue) && ParseScaledNumber(second, setting.decimals, secondValue))
			{
				return firstValue == secondValue;
			}

			return IsSameIgnoringCase(first, second);
		}

		case SettingKind::Flags:
		{
			// The same names on both sides, in any order and case
			std::vector<std::string> const firstNames = SplitFlags(first);
			std::vector<std::string> const secondNames = SplitFlags(second);
			return HoldsAll(firstNames, secondNames) && HoldsAll(secondNames, firstNames);
		}

		case SettingKind::Text:
			return first == second;

		default:
			return IsSameIgnoringCase(first, second);
		}
	}

	bool IsCheckboxOn(PageSetting const& setting)
	{
		return IsSameIgnoringCase(setting.value, setting.onWord);
	}

	bool HasFlag(PageSetting const& setting, std::string const& name)
	{
		for (std::string const& held : SplitFlags(setting.value))
		{
			if (IsSameIgnoringCase(held, name))
			{
				return true;
			}
		}

		return false;
	}

	std::string ToggleFlag(PageSetting const& setting, std::string const& name)
	{
		bool const wasHeld = HasFlag(setting, name);

		// Every declared name the set keeps, in declaration order, so the written value does not
		// depend on the order the boxes were ticked in
		std::string value;
		for (ChoiceItem const& item : setting.items)
		{
			bool const isHeld = IsSameIgnoringCase(item.value, name) ? !wasHeld : HasFlag(setting, item.value);
			if (!isHeld)
			{
				continue;
			}

			if (!value.empty())
			{
				value.push_back(FLAG_SEPARATOR);
			}

			value.append(item.value);
		}

		return value;
	}
}
