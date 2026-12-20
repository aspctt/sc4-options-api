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

#include "Declarations.h"

#include <stdint.h>

#include <string>
#include <string_view>

/**
 * The value rules of docs/mod-options.md 2.3 and 4.5: how a row reads what its file holds,
 * how it spells a value it writes, and when two spellings mean the same to its mod. Every
 * value is text as the ini spells it; numbers are read as whole numbers scaled by their
 * decimal places, so no floating point rounding can change what is written.
 */
namespace optionsapi
{
	//// Types

	/** What a file's value is to a row (4.5). */
	enum class ValueState : uint32_t
	{
		// No key: the row shows WhenMissing, or what the WhenMissingKey holds
		Missing,

		// A value the row reads
		Readable,

		// A number outside the row's range: shown, "Beyond what this menu offers"
		BeyondRange,

		// A number with more decimal places than the row's: shown as written, "More precise
		// than this menu offers"
		MorePrecise,

		// A choice value the row does not list: an extra entry "Other: <value>", selected
		NotListed,

		// A flag name the row does not declare: the row is read-only, naming it
		UnknownFlag,

		// Anything else: the row shows WhenMissing, "The file holds '<value>', which
		// <mod> does not read."
		Unreadable,
	};

	/** What a row shows for its file's value. */
	struct ValueReading
	{
		ValueState state = ValueState::Missing;

		// The value the row's control shows, in the row's own spelling where it has one:
		// the on or off word, the declared choice or named value, flag names in
		// declaration order. For BeyondRange, MorePrecise, NotListed and UnknownFlag, the
		// value as the file holds it.
		std::string shownValue;

		// The value as the file holds it after the row's comment rule, empty when missing
		std::string fileValue;
	};

	/**
	 * A key of the file as the row's mod reads it: whether it is there, and its value
	 * after the comment rule.
	 */
	struct StoredKey
	{
		bool isPresent = false;
		std::string value;
	};

	/**
	 * What a row finds in a loaded ini: the lookup of its own key, which says whether the row
	 * may be written there (6.2 rules 5 and 6), its key and its WhenMissingKey as its mod reads
	 * them, and the value the row shows for them (4.5).
	 */
	struct DocumentReading
	{
		IniKeyLookup lookup;
		StoredKey key;
		StoredKey whenMissingKey;
		ValueReading reading;
	};

	/** Why a row cannot store a value, for a refusal on the row or a declaration's problem. */
	enum class ValueRefusal : uint32_t
	{
		None,

		// Not a value of the row's kind: no word, no listed value, no number, no declared flag
		NotOfKind,

		// A number outside the row's range, or with more decimal places
		OutOfRange,

		// A text longer than the row's MaximumLength
		TooLong,

		// A text with control characters, spaces or quotes at either end, or ';' or '#' under
		// CommentsAfterValues=Keep (7.4, Text)
		BadText,
	};

	//// Public API

	/**
	 * Reads a row's value from its key, falling back to its WhenMissingKey's value, read
	 * by the row's own rules, and to WhenMissing when both are missing (2.3, 4.5).
	 */
	ValueReading ReadSettingValue(DeclaredSetting const& setting, StoredKey const& key, StoredKey const& whenMissingKey);

	/**
	 * Reads a row's value from a loaded ini as its mod reads it: its section and key, then its
	 * WhenMissingKey in the same section, each compared under the row's MatchCase and cut by
	 * its comment rule, then ReadSettingValue. A key a reader ignoring duplicates would read
	 * counts as present even when the lookup's state makes the row read-only.
	 */
	DocumentReading ReadSettingFromDocument(DeclaredSetting const& setting, IniDocument const& document);

	/**
	 * Whether a row may store a value, as the window and a declaration's Default and
	 * WhenMissing must spell it: a checkbox's words (its read words included), a listed
	 * choice, a number in range with at most its decimal places or a named value, a text
	 * within its length, declared flag names.
	 */
	ValueRefusal CheckSettingValue(DeclaredSetting const& setting, std::string_view value);

	/**
	 * The spelling a row writes for a value it may store (2.3): a checkbox's On or Off
	 * word, a choice or named value as declared, a number with exactly its decimal
	 * places, a text trimmed, flag names in declaration order joined by the separator. A
	 * value the row may not store comes back unchanged.
	 */
	std::string SpellSettingValue(DeclaredSetting const& setting, std::string_view value);

	/**
	 * Whether two values mean the same to a row's mod (2.3): words and names without case
	 * unless MatchCase, flags as sets, text exactly, and numbers by value when both have
	 * at most the row's decimal places. A number with more places, which the row reads as
	 * MorePrecise, equals only its own spelling, so the row's own value over it is always
	 * a change. Unchanged values are never written, so a spelling the window did not
	 * change never counts as a change (6.2 rule 8).
	 */
	bool IsSameSettingValue(DeclaredSetting const& setting, std::string_view first, std::string_view second);

	/** Whether a checkbox's value reads as on. */
	bool IsCheckboxValueOn(DeclaredSetting const& setting, std::string_view value);

	/**
	 * Reads a decimal number as a file may spell it: an optional '-', digits, an optional
	 * '.' and digits, at most 18 digits in all, nothing else. Gives the value scaled by
	 * 10 to the power of its own decimal places, and that count.
	 */
	bool ParseDecimal(std::string_view text, int64_t& outScaledValue, uint32_t& outPlaces);

	/**
	 * How many digits a number as written has after its point, 0 without one. A row's default
	 * Decimals is the most among its Minimum, Maximum, Step and Default (4.4).
	 */
	uint32_t CountDecimalPlaces(std::string_view text);
}
