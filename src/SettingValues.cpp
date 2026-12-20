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

#include "SettingValues.h"
#include "ModOptionsPage.h"

#include <limits>
#include <vector>

namespace optionsapi
{
	//// Types

	namespace
	{
		/**
		 * How a number fits a row: one of its named values, a number it may hold, or why not.
		 * Reading, checking and spelling a number all start from this, so the three never
		 * disagree on what a value is.
		 */
		enum class NumberFit : uint32_t
		{
			Named,
			InRange,
			NotANumber,
			MorePrecise,
			BeyondRange,
		};
	}

	//// Constants

	namespace
	{
		// The most digits a number may have, so its value fits 64 bits with room to spare: 18
		// digits are below 10^18, and the largest int64_t is above 9 * 10^18
		constexpr size_t MAXIMUM_DECIMAL_DIGITS = 18;

		// Where a comment after a value starts for a reader that cuts comments, which a text
		// under CommentsAfterValues=Keep may therefore not hold
		constexpr std::string_view COMMENT_STARTS = ";#";

		// What a text may not have at either end: spaces and tabs, which every reader
		// trims, and quotes, which GetPrivateProfileString strips from a quoted value
		// (7.4, Text)
		constexpr std::string_view OUTER_SPACES = " \t";
		constexpr std::string_view OUTER_QUOTES = "\"'";

		// The control characters a text may not hold: everything below a space, and DEL
		constexpr unsigned char FIRST_PRINTABLE = 0x20;
		constexpr unsigned char DELETE_CHARACTER = 0x7F;
	}

	//// Private Functions

	namespace
	{
		/** The item of a row whose value a text names under the row's match, or null. */
		ChoiceItem const* FindItem(DeclaredSetting const& setting, std::string_view value)
		{
			for (ChoiceItem const& item : setting.items)
			{
				if (IsSameName(item.value, value, setting.match))
				{
					return &item;
				}
			}

			return nullptr;
		}

		/** Whether a word is among a list of words under a match. */
		bool IsListed(std::vector<std::string> const& words, std::string_view word, NameMatch match)
		{
			for (std::string const& listed : words)
			{
				if (IsSameName(listed, word, match))
				{
					return true;
				}
			}

			return false;
		}

		/** Whether a checkbox reads a value as off: its Off word or one of its ReadOff words. */
		bool IsCheckboxValueOff(DeclaredSetting const& setting, std::string_view value)
		{
			return IsSameName(value, setting.offWord, setting.match) || IsListed(setting.readOffWords, value, setting.match);
		}

		/**
		 * The names a set of flags holds: split at the separator, each trimmed, empty
		 * items left out.
		 */
		std::vector<std::string_view> SplitFlagNames(std::string_view value, char separator)
		{
			std::vector<std::string_view> names;
			size_t start = 0;
			while (start <= value.size())
			{
				size_t end = value.find(separator, start);
				if (end == std::string_view::npos)
				{
					end = value.size();
				}

				std::string_view const name = TrimSpaces(value.substr(start, end - start));
				if (!name.empty())
				{
					names.push_back(name);
				}

				start = end + 1;
			}

			return names;
		}

		/** Whether every name of a set is one of the row's declared flags, hidden ones included. */
		bool AreDeclaredFlags(DeclaredSetting const& setting, std::vector<std::string_view> const& names)
		{
			for (std::string_view const name : names)
			{
				if (FindItem(setting, name) == nullptr)
				{
					return false;
				}
			}

			return true;
		}

		/** Whether a set holds a name under a match. */
		bool HoldsName(std::vector<std::string_view> const& names, std::string_view name, NameMatch match)
		{
			for (std::string_view const held : names)
			{
				if (IsSameName(held, name, match))
				{
					return true;
				}
			}

			return false;
		}

		/**
		 * The declared flags a set holds, as declared, in declaration order, joined by the
		 * separator. The order the file lists them in and any repeats drop out, so the value
		 * written depends only on which names are set.
		 */
		std::string JoinDeclaredFlags(DeclaredSetting const& setting, std::vector<std::string_view> const& names)
		{
			std::string joined;
			for (ChoiceItem const& item : setting.items)
			{
				if (!HoldsName(names, item.value, setting.match))
				{
					continue;
				}

				if (!joined.empty())
				{
					joined.push_back(setting.separator);
				}

				joined.append(item.value);
			}

			return joined;
		}

		/**
		 * A number scaled by its own decimal places, scaled further to more places. False when
		 * the result would not fit 64 bits, which only a number far outside any row's range
		 * reaches (4.4 keeps ranges within 2000000000 and four places).
		 */
		bool ScaleToPlaces(int64_t value, uint32_t places, uint32_t decimals, int64_t& outValue)
		{
			for (; places < decimals; ++places)
			{
				if (value > std::numeric_limits<int64_t>::max() / 10 || value < std::numeric_limits<int64_t>::min() / 10)
				{
					return false;
				}

				value *= 10;
			}

			outValue = value;
			return true;
		}

		/**
		 * How a value fits a number row, and when it is a number within the row's places,
		 * its value scaled by the row's decimal places. A value too large for 64 bits
		 * once scaled is beyond the range, which it must be.
		 */
		NumberFit FitNumber(DeclaredSetting const& setting, std::string_view value, int64_t& outScaledValue)
		{
			if (FindItem(setting, value) != nullptr)
			{
				return NumberFit::Named;
			}

			int64_t parsed = 0;
			uint32_t places = 0;
			if (!ParseDecimal(value, parsed, places))
			{
				return NumberFit::NotANumber;
			}

			// More places than the row's cannot be held without rounding, which would change
			// the mod's value behind the player's back (4.5)
			if (places > setting.decimals)
			{
				return NumberFit::MorePrecise;
			}

			int64_t scaled = 0;
			if (!ScaleToPlaces(parsed, places, setting.decimals, scaled) || scaled < setting.minimum || scaled > setting.maximum)
			{
				return NumberFit::BeyondRange;
			}

			outScaledValue = scaled;
			return NumberFit::InRange;
		}

		/**
		 * Whether two numbers as ParseDecimal gives them are equal whatever their places:
		 * each loses the zeros at the end of its decimal places first, so 1.0 and 1.00
		 * both become 1 with no places. Nothing is multiplied, so no value can overflow.
		 */
		bool IsSameDecimal(int64_t firstValue, uint32_t firstPlaces, int64_t secondValue, uint32_t secondPlaces)
		{
			while (firstPlaces > 0 && firstValue % 10 == 0)
			{
				firstValue /= 10;
				--firstPlaces;
			}

			while (secondPlaces > 0 && secondValue % 10 == 0)
			{
				secondValue /= 10;
				--secondPlaces;
			}

			return firstValue == secondValue && firstPlaces == secondPlaces;
		}

		/**
		 * Whether a text has nothing a reader would read differently from what the window
		 * wrote: valid UTF-8, no control characters, nothing at either end that readers strip,
		 * and no comment start under a reader that cuts comments (7.4, Text).
		 */
		bool IsStorableText(DeclaredSetting const& setting, std::string_view value)
		{
			if (!IsValidUtf8(value))
			{
				return false;
			}

			for (char const character : value)
			{
				// Read as a number from 0 to 255, since char is signed with both compilers
				unsigned char const byte = static_cast<unsigned char>(character);
				if (byte < FIRST_PRINTABLE || byte == DELETE_CHARACTER)
				{
					return false;
				}

				if (setting.comments == CommentsAfterValues::Keep && COMMENT_STARTS.find(character) != std::string_view::npos)
				{
					return false;
				}
			}

			if (value.empty())
			{
				return true;
			}

			char const first = value.front();
			char const last = value.back();
			bool const hasOuterSpace = OUTER_SPACES.find(first) != std::string_view::npos || OUTER_SPACES.find(last) != std::string_view::npos;
			bool const hasOuterQuote = OUTER_QUOTES.find(first) != std::string_view::npos || OUTER_QUOTES.find(last) != std::string_view::npos;
			return !hasOuterSpace && !hasOuterQuote;
		}

		/** What a row shows for a value its key holds, read by the row's kind (2.3, 4.5). */
		ValueReading ReadPresentValue(DeclaredSetting const& setting, std::string_view value)
		{
			ValueReading reading;
			reading.fileValue = std::string(value);

			// Anything the row cannot read shows what the mod runs on instead, which for a
			// value it does not read is WhenMissing (4.5, last row)
			reading.state = ValueState::Unreadable;
			reading.shownValue = SpellSettingValue(setting, setting.whenMissing);

			switch (setting.kind)
			{
			case SettingKind::Checkbox:
				if (IsCheckboxValueOn(setting, value))
				{
					reading.state = ValueState::Readable;
					reading.shownValue = setting.onWord;
				}
				else if (IsCheckboxValueOff(setting, value))
				{
					reading.state = ValueState::Readable;
					reading.shownValue = setting.offWord;
				}

				break;

			case SettingKind::Choice:
			{
				// An empty value is no choice the mod could have meant, so it is not
				// offered as "Other:" either
				ChoiceItem const* const item = FindItem(setting, value);
				if (item != nullptr)
				{
					reading.state = ValueState::Readable;
					reading.shownValue = item->value;
				}
				else if (!value.empty())
				{
					reading.state = ValueState::NotListed;
					reading.shownValue = std::string(value);
				}

				break;
			}

			case SettingKind::Number:
			{
				int64_t scaled = 0;
				switch (FitNumber(setting, value, scaled))
				{
				case NumberFit::Named:
					reading.state = ValueState::Readable;
					reading.shownValue = FindItem(setting, value)->value;
					break;

				case NumberFit::InRange:
					// Shown with the row's places, so the file's 1.0 shows as 1.00; the file
					// keeps 1.0 until the player changes it, as values compare by value
					reading.state = ValueState::Readable;
					reading.shownValue = FormatScaledNumber(scaled, setting.decimals);
					break;

				case NumberFit::MorePrecise:
					reading.state = ValueState::MorePrecise;
					reading.shownValue = std::string(value);
					break;

				case NumberFit::BeyondRange:
					reading.state = ValueState::BeyondRange;
					reading.shownValue = std::string(value);
					break;

				case NumberFit::NotANumber:
					break;
				}

				break;
			}

			case SettingKind::Text:
				reading.state = ValueState::Readable;
				reading.shownValue = std::string(value);
				break;

			case SettingKind::Flags:
			{
				std::vector<std::string_view> const names = SplitFlagNames(value, setting.separator);
				if (AreDeclaredFlags(setting, names))
				{
					reading.state = ValueState::Readable;
					reading.shownValue = JoinDeclaredFlags(setting, names);
				}
				else
				{
					// The row cannot show a name it has no checkbox for, so it shows the
					// file's value and stays read-only rather than drop the name on the
					// next write
					reading.state = ValueState::UnknownFlag;
					reading.shownValue = std::string(value);
				}

				break;
			}

			case SettingKind::Heading:
			case SettingKind::Note:
				// Never reached: ReadSettingValue answers for both before reading a value
				reading = ValueReading();
				break;
			}

			return reading;
		}
	}

	//// Public API

	ValueReading ReadSettingValue(DeclaredSetting const& setting, StoredKey const& key, StoredKey const& whenMissingKey)
	{
		// Heading and Note store nothing, so they read as missing and show nothing
		if (setting.kind == SettingKind::Heading || setting.kind == SettingKind::Note)
		{
			return ValueReading();
		}

		if (key.isPresent)
		{
			return ReadPresentValue(setting, key.value);
		}

		// Without its key the mod runs on the WhenMissingKey's value when it reads that
		// one, as DoE's reserves fall back to ReservePercent (2.3). A fallback the row
		// cannot read leaves WhenMissing, the only value the row can be sure the mod
		// uses. A row that names no fallback ignores one passed by mistake.
		ValueReading reading;
		reading.state = ValueState::Missing;
		if (!setting.whenMissingKey.empty() && whenMissingKey.isPresent)
		{
			ValueReading const fallback = ReadPresentValue(setting, whenMissingKey.value);
			if (fallback.state == ValueState::Readable)
			{
				reading.shownValue = fallback.shownValue;
				return reading;
			}
		}

		reading.shownValue = SpellSettingValue(setting, setting.whenMissing);
		return reading;
	}

	DocumentReading ReadSettingFromDocument(DeclaredSetting const& setting, IniDocument const& document)
	{
		DocumentReading result;

		// The row's own key: its lookup also says whether the row may be written there
		result.lookup = document.FindKey(setting.section, setting.key, setting.match);
		result.key.isPresent = result.lookup.hasValue;
		if (result.lookup.hasValue)
		{
			result.key.value = ReadAsMod(result.lookup.value, setting.comments);
		}

		// The key the mod falls back to without its own, in the same section and read by the
		// same rules (2.3); only its value matters, as the row never writes it
		if (!setting.whenMissingKey.empty())
		{
			IniKeyLookup const fallback = document.FindKey(setting.section, setting.whenMissingKey, setting.match);
			result.whenMissingKey.isPresent = fallback.hasValue;
			if (fallback.hasValue)
			{
				result.whenMissingKey.value = ReadAsMod(fallback.value, setting.comments);
			}
		}

		result.reading = ReadSettingValue(setting, result.key, result.whenMissingKey);
		return result;
	}

	ValueRefusal CheckSettingValue(DeclaredSetting const& setting, std::string_view value)
	{
		switch (setting.kind)
		{
		case SettingKind::Checkbox:
			return IsCheckboxValueOn(setting, value) || IsCheckboxValueOff(setting, value) ? ValueRefusal::None : ValueRefusal::NotOfKind;

		case SettingKind::Choice:
			return FindItem(setting, value) != nullptr ? ValueRefusal::None : ValueRefusal::NotOfKind;

		case SettingKind::Number:
		{
			int64_t scaled = 0;
			switch (FitNumber(setting, value, scaled))
			{
			case NumberFit::Named:
			case NumberFit::InRange:
				return ValueRefusal::None;

			case NumberFit::MorePrecise:
			case NumberFit::BeyondRange:
				return ValueRefusal::OutOfRange;

			case NumberFit::NotANumber:
				return ValueRefusal::NotOfKind;
			}

			return ValueRefusal::NotOfKind;
		}

		case SettingKind::Text:
			// The length first: a text too long is refused as that, whatever it holds
			if (value.size() > setting.maximumLength)
			{
				return ValueRefusal::TooLong;
			}

			return IsStorableText(setting, value) ? ValueRefusal::None : ValueRefusal::BadText;

		case SettingKind::Flags:
			return AreDeclaredFlags(setting, SplitFlagNames(value, setting.separator)) ? ValueRefusal::None : ValueRefusal::NotOfKind;

		case SettingKind::Heading:
		case SettingKind::Note:
			return ValueRefusal::NotOfKind;
		}

		return ValueRefusal::NotOfKind;
	}

	std::string SpellSettingValue(DeclaredSetting const& setting, std::string_view value)
	{
		if (CheckSettingValue(setting, value) != ValueRefusal::None)
		{
			return std::string(value);
		}

		switch (setting.kind)
		{
		case SettingKind::Checkbox:
			return IsCheckboxValueOn(setting, value) ? setting.onWord : setting.offWord;

		case SettingKind::Choice:
			return FindItem(setting, value)->value;

		case SettingKind::Number:
		{
			int64_t scaled = 0;
			if (FitNumber(setting, value, scaled) == NumberFit::Named)
			{
				return FindItem(setting, value)->value;
			}

			// Exactly the row's places, from the scaled value, so nothing is rounded (2.3)
			return FormatScaledNumber(scaled, setting.decimals);
		}

		case SettingKind::Text:
			return std::string(TrimSpaces(value));

		case SettingKind::Flags:
			return JoinDeclaredFlags(setting, SplitFlagNames(value, setting.separator));

		case SettingKind::Heading:
		case SettingKind::Note:
			// Never reached: CheckSettingValue refuses every value of both
			break;
		}

		return std::string(value);
	}

	bool IsSameSettingValue(DeclaredSetting const& setting, std::string_view first, std::string_view second)
	{
		switch (setting.kind)
		{
		case SettingKind::Checkbox:
		{
			// Two words the row reads mean the same when they mean the same state, so the
			// file's 1 is unchanged when the window shows true (6.2 rule 8)
			bool const isFirstWord = IsCheckboxValueOn(setting, first) || IsCheckboxValueOff(setting, first);
			bool const isSecondWord = IsCheckboxValueOn(setting, second) || IsCheckboxValueOff(setting, second);
			if (isFirstWord && isSecondWord)
			{
				return IsCheckboxValueOn(setting, first) == IsCheckboxValueOn(setting, second);
			}

			return IsSameName(first, second, setting.match);
		}

		case SettingKind::Number:
		{
			// A named value is a word, so it compares as one
			if (FindItem(setting, first) != nullptr || FindItem(setting, second) != nullptr)
			{
				return IsSameName(first, second, setting.match);
			}

			// Two numbers the row can hold compare by value, so the file's 1.0 is unchanged
			// when a two-place row shows 1.00 (4.5). A number with more places than the
			// row's is one it cannot store, read as MorePrecise: it equals only its own
			// spelling. By value, the file's 15.0 would equal the 15 a whole-number row
			// offers, so choosing 15 would write nothing and leave a value an int reader
			// cannot read.
			int64_t firstValue = 0;
			uint32_t firstPlaces = 0;
			int64_t secondValue = 0;
			uint32_t secondPlaces = 0;
			bool const areNumbers = ParseDecimal(first, firstValue, firstPlaces) && ParseDecimal(second, secondValue, secondPlaces);
			if (areNumbers && firstPlaces <= setting.decimals && secondPlaces <= setting.decimals)
			{
				return IsSameDecimal(firstValue, firstPlaces, secondValue, secondPlaces);
			}

			return IsSameName(first, second, setting.match);
		}

		case SettingKind::Text:
			return first == second;

		case SettingKind::Flags:
		{
			// The same names on both sides, in any order and with any repeats
			std::vector<std::string_view> const firstNames = SplitFlagNames(first, setting.separator);
			std::vector<std::string_view> const secondNames = SplitFlagNames(second, setting.separator);
			for (std::string_view const name : firstNames)
			{
				if (!HoldsName(secondNames, name, setting.match))
				{
					return false;
				}
			}

			for (std::string_view const name : secondNames)
			{
				if (!HoldsName(firstNames, name, setting.match))
				{
					return false;
				}
			}

			return true;
		}

		case SettingKind::Choice:
			return IsSameName(first, second, setting.match);

		case SettingKind::Heading:
		case SettingKind::Note:
			break;
		}

		return first == second;
	}

	bool IsCheckboxValueOn(DeclaredSetting const& setting, std::string_view value)
	{
		return IsSameName(value, setting.onWord, setting.match) || IsListed(setting.readOnWords, value, setting.match);
	}

	bool ParseDecimal(std::string_view text, int64_t& outScaledValue, uint32_t& outPlaces)
	{
		size_t position = 0;
		bool const isNegative = !text.empty() && text[0] == '-';
		if (isNegative)
		{
			++position;
		}

		// The whole digits, then after a point the decimal places, both counting towards the
		// limit. The limit keeps the value below 10^18, so it never overflows here.
		int64_t value = 0;
		size_t digits = 0;
		uint32_t places = 0;
		bool isAfterPoint = false;
		for (; position < text.size(); ++position)
		{
			char const character = text[position];
			if (character == '.' && !isAfterPoint)
			{
				isAfterPoint = true;
				continue;
			}

			if (character < '0' || character > '9' || digits == MAXIMUM_DECIMAL_DIGITS)
			{
				return false;
			}

			value = value * 10 + (character - '0');
			++digits;
			if (isAfterPoint)
			{
				++places;
			}
		}

		// "5." and ".5" are numbers, a point or a minus alone is not
		if (digits == 0)
		{
			return false;
		}

		outScaledValue = isNegative ? -value : value;
		outPlaces = places;
		return true;
	}

	uint32_t CountDecimalPlaces(std::string_view text)
	{
		size_t const point = text.find('.');
		if (point == std::string_view::npos)
		{
			return 0;
		}

		// The digits right after the point; a number has at most 18, so the count fits
		uint32_t places = 0;
		for (size_t position = point + 1; position < text.size() && text[position] >= '0' && text[position] <= '9'; ++position)
		{
			++places;
		}

		return places;
	}
}
