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
#include "TestHarness.h"

#include <span>
#include <string>
#include <string_view>
#include <vector>

/*
 * The value rules (docs/mod-options.md 2.3 and 4.5): how each kind of row reads what its
 * file holds, which values it may store and how it spells them, and when two spellings mean
 * the same. The rows are modelled on the mods of 6.4, built by hand here so these tests do
 * not depend on the declaration parser. Every file value passes through ReadAsMod with the
 * row's comment rule first, as the page reads it.
 */
namespace optionsapi
{
	//// Types

	namespace
	{
		/**
		 * What a row shows for one file: its key's value and its WhenMissingKey's value,
		 * each present or missing, and what the row reads. Values are written as the file
		 * holds them.
		 */
		struct ReadCase
		{
			char const* name = "";
			std::string_view value;
			bool isPresent = true;
			std::string_view fallback;
			bool isFallbackPresent = false;
			ValueState state = ValueState::Readable;
			std::string_view shown;
		};

		/** A value a row is asked to store: whether it may, and how it spells it. */
		struct StoreCase
		{
			std::string_view value;
			ValueRefusal refusal = ValueRefusal::None;

			// The spelling written; for a refused value, the value unchanged
			std::string_view spelled;
		};

		/** Two values and whether they mean the same to a row. */
		struct SameCase
		{
			std::string_view first;
			std::string_view second;
			bool isSame = false;
		};

		/** A text read as a decimal number, and what it gives. */
		struct DecimalCase
		{
			std::string_view text;
			bool isNumber = false;
			int64_t value = 0;
			uint32_t places = 0;
		};
	}

	//// Constants

	namespace
	{
		// SC4AutoSave's FastSave as 4.7 declares it, compared without case here; MatchCase is
		// tried on its own below
		constexpr ReadCase FAST_SAVE_READS[] = {
			{ .name = "Checkbox: no key shows WhenMissing", .isPresent = false, .state = ValueState::Missing, .shown = "false" },
			{ .name = "Checkbox: the On word", .value = "true", .shown = "true" },
			{ .name = "Checkbox: the Off word", .value = "false", .shown = "false" },
			{ .name = "Checkbox: another case", .value = "TRUE", .shown = "true" },
			{ .name = "Checkbox: a ReadOn word shows the On word", .value = "1", .shown = "true" },
			{ .name = "Checkbox: a ReadOff word shows the Off word", .value = "0", .shown = "false" },
			{ .name = "Checkbox: spaces around are trimmed", .value = "  true \t", .shown = "true" },
			{ .name = "Checkbox: a word it does not read", .value = "yes", .state = ValueState::Unreadable, .shown = "false" },
			{ .name = "Checkbox: an empty value", .value = "", .state = ValueState::Unreadable, .shown = "false" },
			{ .name = "Checkbox: a comment is part of the value under Drop", .value = "true ; note", .state = ValueState::Unreadable, .shown = "false" },
			{ .name = "Checkbox: a fallback without WhenMissingKey is ignored", .isPresent = false, .fallback = "true", .isFallbackPresent = true, .state = ValueState::Missing, .shown = "false" },
		};

		// FastSave as SC4AutoSave really reads it: boost compares with case
		constexpr ReadCase FAST_SAVE_WITH_CASE_READS[] = {
			{ .name = "Checkbox, MatchCase: the On word", .value = "true", .shown = "true" },
			{ .name = "Checkbox, MatchCase: True is no word", .value = "True", .state = ValueState::Unreadable, .shown = "false" },
			{ .name = "Checkbox, MatchCase: TRUE is no word", .value = "TRUE", .state = ValueState::Unreadable, .shown = "false" },
			{ .name = "Checkbox, MatchCase: a ReadOn word", .value = "1", .shown = "true" },
		};

		// SCD3D11's VSync: on and off written, its own lower-casing reader cutting comments
		constexpr ReadCase VSYNC_READS[] = {
			{ .name = "Checkbox, Keep: the On word", .value = "on", .shown = "on" },
			{ .name = "Checkbox, Keep: a ReadOn word in another case", .value = "Enabled", .shown = "on" },
			{ .name = "Checkbox, Keep: a comment is cut", .value = "off ; why", .shown = "off" },
			{ .name = "Checkbox, Keep: a '#' comment is cut", .value = "0 # why", .shown = "off" },
			{ .name = "Checkbox, Keep: only a comment", .value = "; nothing", .state = ValueState::Unreadable, .shown = "on" },
			{ .name = "Checkbox, Keep: a word it does not read", .value = "maybe ; x", .state = ValueState::Unreadable, .shown = "on" },
			{ .name = "Checkbox, Keep: no key", .isPresent = false, .state = ValueState::Missing, .shown = "on" },
		};

		// DoE's FinanceMode, compared without case here
		constexpr ReadCase MODE_READS[] = {
			{ .name = "Choice: a listed value", .value = "Auto", .shown = "Auto" },
			{ .name = "Choice: another case shows the declared value", .value = "shadow", .shown = "Shadow" },
			{ .name = "Choice: a value not listed is offered as Other", .value = "dracula", .state = ValueState::NotListed, .shown = "dracula" },
			{ .name = "Choice: an empty value", .value = "", .state = ValueState::Unreadable, .shown = "Off" },
			{ .name = "Choice: no key shows WhenMissing", .isPresent = false, .state = ValueState::Missing, .shown = "Off" },
			{ .name = "Choice: a comment under Drop is part of the value", .value = "Auto ; note", .state = ValueState::NotListed, .shown = "Auto ; note" },
		};

		// FinanceMode as DoE's [AutoFinance] reads it, with case
		constexpr ReadCase MODE_WITH_CASE_READS[] = {
			{ .name = "Choice, MatchCase: the declared value", .value = "Auto", .shown = "Auto" },
			{ .name = "Choice, MatchCase: another case is not listed", .value = "auto", .state = ValueState::NotListed, .shown = "auto" },
		};

		// SC4AutoSave's IntervalInMinutes: 1 to 120, whole
		constexpr ReadCase INTERVAL_READS[] = {
			{ .name = "Number: in range", .value = "15", .shown = "15" },
			{ .name = "Number: the minimum", .value = "1", .shown = "1" },
			{ .name = "Number: the maximum", .value = "120", .shown = "120" },
			{ .name = "Number: leading zeros show as the number", .value = "007", .shown = "7" },
			{ .name = "Number: a point with nothing after it", .value = "5.", .shown = "5" },
			{ .name = "Number: below the range", .value = "0", .state = ValueState::BeyondRange, .shown = "0" },
			{ .name = "Number: above the range", .value = "121", .state = ValueState::BeyondRange, .shown = "121" },
			{ .name = "Number: negative", .value = "-5", .state = ValueState::BeyondRange, .shown = "-5" },
			{ .name = "Number: more places than the row's", .value = "7.5", .state = ValueState::MorePrecise, .shown = "7.5" },
			{ .name = "Number: a zero place is still a place", .value = "15.0", .state = ValueState::MorePrecise, .shown = "15.0" },
			{ .name = "Number: more places wins over out of range", .value = "500.5", .state = ValueState::MorePrecise, .shown = "500.5" },
			{ .name = "Number: no number", .value = "abc", .state = ValueState::Unreadable, .shown = "15" },
			{ .name = "Number: an empty value", .value = "", .state = ValueState::Unreadable, .shown = "15" },
			{ .name = "Number: a plus sign", .value = "+5", .state = ValueState::Unreadable, .shown = "15" },
			{ .name = "Number: an exponent", .value = "1e2", .state = ValueState::Unreadable, .shown = "15" },
			{ .name = "Number: a comment under Drop", .value = "60 ; note", .state = ValueState::Unreadable, .shown = "15" },
			{ .name = "Number: 18 digits is a number, far beyond", .value = "999999999999999999", .state = ValueState::BeyondRange, .shown = "999999999999999999" },
			{ .name = "Number: 19 digits is no number", .value = "1234567890123456789", .state = ValueState::Unreadable, .shown = "15" },
			{ .name = "Number: no key", .isPresent = false, .state = ValueState::Missing, .shown = "15" },
		};

		// SC4RenderServices' UIScale: 0.50 to 3.00, two places
		constexpr ReadCase SCALE_READS[] = {
			{ .name = "Number, 2 places: 1.0 shows as 1.00", .value = "1.0", .shown = "1.00" },
			{ .name = "Number, 2 places: a whole number", .value = "1", .shown = "1.00" },
			{ .name = "Number, 2 places: nothing before the point", .value = ".5", .shown = "0.50" },
			{ .name = "Number, 2 places: below the range", .value = "0.25", .state = ValueState::BeyondRange, .shown = "0.25" },
			{ .name = "Number, 2 places: above the range", .value = "3.01", .state = ValueState::BeyondRange, .shown = "3.01" },
			{ .name = "Number, 2 places: three places", .value = "1.005", .state = ValueState::MorePrecise, .shown = "1.005" },
			{ .name = "Number, 2 places: a decimal comma", .value = "1,5", .state = ValueState::Unreadable, .shown = "1.00" },
			{ .name = "Number, 2 places: too large to scale is beyond", .value = "999999999999999999", .state = ValueState::BeyondRange, .shown = "999999999999999999" },

			// Scaled by 100 without the overflow guard, these two would wrap round 64
			// bits to 184 and 116, inside the range, and read as 1.84 and 1.16: one value
			// for each half of the guard
			{ .name = "Number, 2 places: past 64 bits once scaled up", .value = "184467440737095518", .state = ValueState::BeyondRange, .shown = "184467440737095518" },
			{ .name = "Number, 2 places: past 64 bits once scaled down", .value = "-184467440737095515", .state = ValueState::BeyondRange, .shown = "-184467440737095515" },
		};

		// A range below zero, one place
		constexpr ReadCase SIGNED_READS[] = {
			{ .name = "Number, signed: a negative number", .value = "-5", .shown = "-5.0" },
			{ .name = "Number, signed: the minimum", .value = "-10.0", .shown = "-10.0" },
			{ .name = "Number, signed: below the minimum", .value = "-10.1", .state = ValueState::BeyondRange, .shown = "-10.1" },
			{ .name = "Number, signed: minus zero", .value = "-0", .shown = "0.0" },
			{ .name = "Number, signed: minus a fraction", .value = "-.5", .shown = "-0.5" },
		};

		// SCD3D11's MaxFPS: 10 to 1000, or the names screen and off, comments cut
		constexpr ReadCase FRAME_RATE_READS[] = {
			{ .name = "Number, named: a name", .value = "screen", .shown = "screen" },
			{ .name = "Number, named: a name in another case", .value = "SCREEN", .shown = "screen" },
			{ .name = "Number, named: the other name", .value = "Off", .shown = "off" },
			{ .name = "Number, named: a number", .value = "60", .shown = "60" },
			{ .name = "Number, named: a number with a comment cut", .value = "60 ; cap", .shown = "60" },
			{ .name = "Number, named: a number beyond", .value = "5", .state = ValueState::BeyondRange, .shown = "5" },
			{ .name = "Number, named: a word it does not know", .value = "fast", .state = ValueState::Unreadable, .shown = "screen" },
		};

		// A text of at most 10 bytes
		constexpr ReadCase TEXT_READS[] = {
			{ .name = "Text: a text", .value = "hello", .shown = "hello" },
			{ .name = "Text: an empty text", .value = "", .shown = "" },
			{ .name = "Text: longer than the row's limit is still read", .value = "a much longer text", .shown = "a much longer text" },
			{ .name = "Text: quotes are text", .value = "\"quoted\"", .shown = "\"quoted\"" },
			{ .name = "Text: a comment under Drop is text", .value = "a ; b", .shown = "a ; b" },
			{ .name = "Text: no key", .isPresent = false, .state = ValueState::Missing, .shown = "" },
		};

		// DoE's AbandonedZones, comments cut as [LotDemolition] does
		constexpr ReadCase ZONE_READS[] = {
			{ .name = "Flags: shown in declaration order", .value = "Industrial,Residential", .shown = "Residential,Industrial" },
			{ .name = "Flags: items trimmed, empty ones skipped, any case", .value = " residential , ,COMMERCIAL ", .shown = "Residential,Commercial" },
			{ .name = "Flags: none", .value = "", .shown = "" },
			{ .name = "Flags: a flag with a label of its own", .value = "agriculture", .shown = "Agriculture" },
			{ .name = "Flags: repeats drop out", .value = "Residential,Residential", .shown = "Residential" },
			{ .name = "Flags: a comment is cut", .value = "Residential ; note", .shown = "Residential" },
			{ .name = "Flags: a name not declared", .value = "Parks", .state = ValueState::UnknownFlag, .shown = "Parks" },
			{ .name = "Flags: a name not declared among declared ones", .value = "Residential,Parks", .state = ValueState::UnknownFlag, .shown = "Residential,Parks" },
			{ .name = "Flags: no key", .isPresent = false, .state = ValueState::Missing, .shown = "Residential,Commercial,Industrial" },
		};

		// DoE's AbandonedReasons: Unknown and KickOut are declared without labels, kept
		constexpr ReadCase REASON_READS[] = {
			{ .name = "Flags: a hidden flag is kept and shown in order", .value = "KickOut,LowDemand", .shown = "LowDemand,KickOut" },
			{ .name = "Flags: a hidden flag in another case", .value = "unknown", .shown = "Unknown" },
		};

		// A set with its own separator, compared with case
		constexpr ReadCase PLUS_READS[] = {
			{ .name = "Flags, '+': the row's separator", .value = "B+A", .shown = "A+B" },
			{ .name = "Flags, '+': a comma is part of a name", .value = "A,B", .state = ValueState::UnknownFlag, .shown = "A,B" },
			{ .name = "Flags, '+', MatchCase: another case is not declared", .value = "a", .state = ValueState::UnknownFlag, .shown = "a" },
		};

		// DoE's EducationReserve: 0 to 50, falling back to ReservePercent, then to 5
		constexpr ReadCase RESERVE_READS[] = {
			{ .name = "WhenMissingKey: the row's own key wins", .value = "8", .fallback = "12", .isFallbackPresent = true, .shown = "8" },
			{ .name = "WhenMissingKey: the fallback's value", .isPresent = false, .fallback = "12", .isFallbackPresent = true, .state = ValueState::Missing, .shown = "12" },
			{ .name = "WhenMissingKey: the fallback read by the row's rules", .isPresent = false, .fallback = "012", .isFallbackPresent = true, .state = ValueState::Missing, .shown = "12" },
			{ .name = "WhenMissingKey: a fallback beyond the range", .isPresent = false, .fallback = "70", .isFallbackPresent = true, .state = ValueState::Missing, .shown = "5" },
			{ .name = "WhenMissingKey: a fallback more precise", .isPresent = false, .fallback = "12.5", .isFallbackPresent = true, .state = ValueState::Missing, .shown = "5" },
			{ .name = "WhenMissingKey: a fallback it cannot read", .isPresent = false, .fallback = "abc", .isFallbackPresent = true, .state = ValueState::Missing, .shown = "5" },
			{ .name = "WhenMissingKey: both missing", .isPresent = false, .state = ValueState::Missing, .shown = "5" },
			{ .name = "WhenMissingKey: an unreadable key does not fall back", .value = "abc", .fallback = "12", .isFallbackPresent = true, .state = ValueState::Unreadable, .shown = "5" },
		};

		constexpr StoreCase FAST_SAVE_STORES[] = {
			{ "true", ValueRefusal::None, "true" },
			{ "FALSE", ValueRefusal::None, "false" },
			{ "1", ValueRefusal::None, "true" },
			{ "0", ValueRefusal::None, "false" },
			{ "yes", ValueRefusal::NotOfKind, "yes" },
			{ "", ValueRefusal::NotOfKind, "" },
			{ " true", ValueRefusal::NotOfKind, " true" },
		};

		constexpr StoreCase FAST_SAVE_WITH_CASE_STORES[] = {
			{ "True", ValueRefusal::NotOfKind, "True" },
			{ "1", ValueRefusal::None, "true" },
		};

		constexpr StoreCase VSYNC_STORES[] = {
			{ "TRUE", ValueRefusal::None, "on" },
			{ "disabled", ValueRefusal::None, "off" },
			{ "Off", ValueRefusal::None, "off" },
		};

		constexpr StoreCase MODE_STORES[] = {
			{ "auto", ValueRefusal::None, "Auto" },
			{ "Shadow", ValueRefusal::None, "Shadow" },
			{ "dracula", ValueRefusal::NotOfKind, "dracula" },
			{ "", ValueRefusal::NotOfKind, "" },
		};

		constexpr StoreCase MODE_WITH_CASE_STORES[] = {
			{ "auto", ValueRefusal::NotOfKind, "auto" },
			{ "Auto", ValueRefusal::None, "Auto" },
		};

		constexpr StoreCase INTERVAL_STORES[] = {
			{ "15", ValueRefusal::None, "15" },
			{ "007", ValueRefusal::None, "7" },
			{ "5.", ValueRefusal::None, "5" },
			{ "1.0", ValueRefusal::OutOfRange, "1.0" },
			{ "0", ValueRefusal::OutOfRange, "0" },
			{ "121", ValueRefusal::OutOfRange, "121" },
			{ "abc", ValueRefusal::NotOfKind, "abc" },
			{ "", ValueRefusal::NotOfKind, "" },
			{ "+5", ValueRefusal::NotOfKind, "+5" },
			{ " 5", ValueRefusal::NotOfKind, " 5" },
			{ "-", ValueRefusal::NotOfKind, "-" },
		};

		constexpr StoreCase SCALE_STORES[] = {
			{ "1", ValueRefusal::None, "1.00" },
			{ "1.5", ValueRefusal::None, "1.50" },
			{ ".5", ValueRefusal::None, "0.50" },
			{ "3", ValueRefusal::None, "3.00" },
			{ "1.005", ValueRefusal::OutOfRange, "1.005" },
			{ "0.49", ValueRefusal::OutOfRange, "0.49" },
			{ "184467440737095518", ValueRefusal::OutOfRange, "184467440737095518" },
			{ "-184467440737095515", ValueRefusal::OutOfRange, "-184467440737095515" },
		};

		constexpr StoreCase SIGNED_STORES[] = {
			{ "-0", ValueRefusal::None, "0.0" },
			{ "-.5", ValueRefusal::None, "-0.5" },
			{ "-10", ValueRefusal::None, "-10.0" },
		};

		constexpr StoreCase FRAME_RATE_STORES[] = {
			{ "SCREEN", ValueRefusal::None, "screen" },
			{ "off", ValueRefusal::None, "off" },
			{ "60", ValueRefusal::None, "60" },
			{ "9", ValueRefusal::OutOfRange, "9" },
			{ "fast", ValueRefusal::NotOfKind, "fast" },
		};

		// A text of at most 10 bytes, comments dropped: every refusal of 7.4, Text
		constexpr StoreCase TEXT_STORES[] = {
			{ "hello", ValueRefusal::None, "hello" },
			{ "", ValueRefusal::None, "" },
			{ "0123456789", ValueRefusal::None, "0123456789" },
			{ "01234567890", ValueRefusal::TooLong, "01234567890" },
			{ "\xC3\xBC" "ber12345", ValueRefusal::None, "\xC3\xBC" "ber12345" },
			{ "\xC3\xBC" "ber123456", ValueRefusal::TooLong, "\xC3\xBC" "ber123456" },
			{ " 0123456789", ValueRefusal::TooLong, " 0123456789" },
			{ "a\tb", ValueRefusal::BadText, "a\tb" },
			{ "a\x01", ValueRefusal::BadText, "a\x01" },
			{ "a\x7F", ValueRefusal::BadText, "a\x7F" },
			{ "a\rb", ValueRefusal::BadText, "a\rb" },
			{ "a\nb", ValueRefusal::BadText, "a\nb" },
			{ " a", ValueRefusal::BadText, " a" },
			{ "a ", ValueRefusal::BadText, "a " },
			{ "\"a\"", ValueRefusal::BadText, "\"a\"" },
			{ "'a", ValueRefusal::BadText, "'a" },
			{ "a'", ValueRefusal::BadText, "a'" },
			{ "it's", ValueRefusal::None, "it's" },
			{ "a b", ValueRefusal::None, "a b" },
			{ "a;b", ValueRefusal::None, "a;b" },
			{ "a#b", ValueRefusal::None, "a#b" },
			{ "\xFC", ValueRefusal::BadText, "\xFC" },
			{ "\xC3", ValueRefusal::BadText, "\xC3" },
		};

		// Under CommentsAfterValues=Keep the reader would cut at ';' or '#'
		constexpr StoreCase TEXT_KEEP_STORES[] = {
			{ "a;b", ValueRefusal::BadText, "a;b" },
			{ "a#b", ValueRefusal::BadText, "a#b" },
			{ "ab", ValueRefusal::None, "ab" },
		};

		constexpr StoreCase ZONE_STORES[] = {
			{ "", ValueRefusal::None, "" },
			{ " , ", ValueRefusal::None, "" },
			{ "residential, INDUSTRIAL", ValueRefusal::None, "Residential,Industrial" },
			{ "Parks", ValueRefusal::NotOfKind, "Parks" },
			{ "Residential,Parks", ValueRefusal::NotOfKind, "Residential,Parks" },
		};

		constexpr StoreCase REASON_STORES[] = {
			{ "KickOut", ValueRefusal::None, "KickOut" },
			{ "kickout,lowdemand", ValueRefusal::None, "LowDemand,KickOut" },
		};

		constexpr StoreCase PLUS_STORES[] = {
			{ "B+A", ValueRefusal::None, "A+B" },
			{ "a", ValueRefusal::NotOfKind, "a" },
		};

		// Heading and Note store nothing
		constexpr StoreCase NOTHING_STORES[] = {
			{ "x", ValueRefusal::NotOfKind, "x" },
			{ "", ValueRefusal::NotOfKind, "" },
		};

		constexpr SameCase FAST_SAVE_SAMENESS[] = {
			{ "true", "1", true },
			{ "TRUE", "true", true },
			{ "false", "0", true },
			{ "true", "0", false },
			{ "true", "yes", false },
			{ "yes", "YES", true },
			{ "yes", "no", false },
		};

		constexpr SameCase FAST_SAVE_WITH_CASE_SAMENESS[] = {
			{ "True", "true", false },
			{ "yes", "YES", false },
			{ "1", "true", true },
		};

		constexpr SameCase MODE_SAMENESS[] = {
			{ "Auto", "auto", true },
			{ "Auto", "Off", false },
			{ "dracula", "DRACULA", true },
		};

		constexpr SameCase MODE_WITH_CASE_SAMENESS[] = {
			{ "Auto", "auto", false },
			{ "Auto", "Auto", true },
		};

		// A whole-number row: numbers it can hold compare by value, and one with a place,
		// which it reads as MorePrecise, equals only its own spelling. So SC4AutoSave's
		// 15 over a file's 15.0, which boost's int reader cannot read, is a change and
		// gets written.
		constexpr SameCase INTERVAL_SAMENESS[] = {
			{ "15", "15", true },
			{ "15", "15.0", false },
			{ "15.0", "15.0", true },
			{ "7", "7.5", false },
			{ "1.0", "1.00", false },
			{ "007", "7", true },
			{ "-0", "0", true },
			{ "500", "0500", true },
			{ "15", "16", false },
			{ "1.01", "1.1", false },
			{ "abc", "ABC", true },
			{ "abc", "15", false },
		};

		// A two-place row: up to two places by value, a third place only as written
		constexpr SameCase SCALE_SAMENESS[] = {
			{ "1.0", "1.00", true },
			{ "1", "1.00", true },
			{ "1", "1.000", false },
			{ "1.00", "1.000", false },
			{ "1.000", "1.000", true },
			{ "1.5", "1.50", true },
			{ "0.10", ".1", true },
			{ "10", "1.0", false },
			{ "-1.50", "-1.5", true },
			{ "1.5", "-1.5", false },
		};

		// SCD3D11's number reader takes digits only, so its 60.0 is no 60 either
		constexpr SameCase FRAME_RATE_SAMENESS[] = {
			{ "screen", "SCREEN", true },
			{ "screen", "60", false },
			{ "off", "0", false },
			{ "60", "60.0", false },
			{ "60", "060", true },
		};

		constexpr SameCase TEXT_SAMENESS[] = {
			{ "a", "a", true },
			{ "a", "A", false },
			{ "a", "a ", false },
		};

		constexpr SameCase ZONE_SAMENESS[] = {
			{ "Residential,Industrial", "industrial, residential", true },
			{ "Residential", "Residential,Residential", true },
			{ "Residential", "Residential,Industrial", false },
			{ "", ", ,", true },
			{ "", "Residential", false },
			{ "Parks", "parks", true },
		};

		constexpr SameCase PLUS_SAMENESS[] = {
			{ "A+B", "B+A", true },
			{ "A", "a", false },
			{ "A,B", "A", false },
		};

		constexpr SameCase NOTHING_SAMENESS[] = {
			{ "a", "a", true },
			{ "a", "A", false },
		};

		constexpr DecimalCase DECIMAL_CASES[] = {
			{ "0", true, 0, 0 },
			{ "7", true, 7, 0 },
			{ "-12.50", true, -1250, 2 },
			{ "5.", true, 5, 0 },
			{ ".5", true, 5, 1 },
			{ "-.5", true, -5, 1 },
			{ "0.000", true, 0, 3 },
			{ "-0", true, 0, 0 },
			{ "123456789012345678", true, 123456789012345678, 0 },
			{ "-123456789012345678", true, -123456789012345678, 0 },
			{ "12345678901234567.8", true, 123456789012345678, 1 },
			{ "", false },
			{ "-", false },
			{ ".", false },
			{ "-.", false },
			{ "+1", false },
			{ " 1", false },
			{ "1 ", false },
			{ "1e3", false },
			{ "1.2.3", false },
			{ "1,5", false },
			{ "--1", false },
			{ "1-", false },
			{ "1234567890123456789", false },
			{ "0.123456789012345678", false },
			{ "\xD9\xA1", false },
		};
	}

	//// Private Functions

	namespace
	{
		/**
		 * A checkbox written as true and false, reading 1 and 0 too: SC4AutoSave's
		 * FastSave (4.7).
		 */
		DeclaredSetting MakeFastSave(NameMatch match)
		{
			DeclaredSetting setting;
			setting.id = "FastSave";
			setting.kind = SettingKind::Checkbox;
			setting.match = match;
			setting.readOnWords = { "1" };
			setting.readOffWords = { "0" };
			setting.defaultValue = "true";
			setting.whenMissing = "false";
			return setting;
		}

		/** SCD3D11's VSync: on and off, three more words each way, comments cut (6.4). */
		DeclaredSetting MakeVSync(void)
		{
			DeclaredSetting setting;
			setting.id = "VSync";
			setting.kind = SettingKind::Checkbox;
			setting.comments = CommentsAfterValues::Keep;
			setting.onWord = "on";
			setting.offWord = "off";
			setting.readOnWords = { "true", "enabled", "1" };
			setting.readOffWords = { "false", "disabled", "0" };
			setting.defaultValue = "on";
			setting.whenMissing = "on";
			return setting;
		}

		/** DoE's FinanceMode: Off, Shadow and Auto, meaning Off when missing (6.4). */
		DeclaredSetting MakeMode(NameMatch match)
		{
			DeclaredSetting setting;
			setting.id = "FinanceMode";
			setting.kind = SettingKind::Choice;
			setting.match = match;
			setting.items = { { "Off", "Off" }, { "Shadow", "Log only" }, { "Auto", "On" } };
			setting.defaultValue = "Auto";
			setting.whenMissing = "Off";
			return setting;
		}

		/** A number row with a range in its own decimal places. */
		DeclaredSetting MakeNumber(int64_t minimum, int64_t maximum, uint32_t decimals, std::string_view whenMissing)
		{
			DeclaredSetting setting;
			setting.id = "Number";
			setting.kind = SettingKind::Number;
			setting.minimum = minimum;
			setting.maximum = maximum;
			setting.decimals = decimals;
			setting.defaultValue = std::string(whenMissing);
			setting.whenMissing = std::string(whenMissing);
			return setting;
		}

		/** SCD3D11's MaxFPS: 10 to 1000, or screen or off, comments cut (6.4). */
		DeclaredSetting MakeFrameRate(void)
		{
			DeclaredSetting setting = MakeNumber(10, 1000, 0, "screen");
			setting.id = "MaxFPS";
			setting.comments = CommentsAfterValues::Keep;
			setting.items = { { "screen", "Twice the display's refresh rate (VSync off only)" }, { "off", "No limit" } };
			return setting;
		}

		/** DoE's EducationReserve: 0 to 50, falling back to ReservePercent, then 5 (6.4). */
		DeclaredSetting MakeReserve(void)
		{
			DeclaredSetting setting = MakeNumber(0, 50, 0, "5");
			setting.id = "EducationReserve";
			setting.match = NameMatch::WithCase;
			setting.whenMissingKey = "ReservePercent";
			return setting;
		}

		/** A text of at most 10 bytes. */
		DeclaredSetting MakeText(CommentsAfterValues comments)
		{
			DeclaredSetting setting;
			setting.id = "Text";
			setting.kind = SettingKind::Text;
			setting.comments = comments;
			setting.maximumLength = 10;
			return setting;
		}

		/** DoE's AbandonedZones: four names, one with a label of its own, comments cut (6.4). */
		DeclaredSetting MakeZones(void)
		{
			DeclaredSetting setting;
			setting.id = "AbandonedZones";
			setting.kind = SettingKind::Flags;
			setting.comments = CommentsAfterValues::Keep;
			setting.items = { { "Residential", "Residential" }, { "Commercial", "Commercial" }, { "Industrial", "Industrial" }, { "Agriculture", "Farm fields" } };
			setting.defaultValue = "Residential,Commercial,Industrial";
			setting.whenMissing = "Residential,Commercial,Industrial";
			return setting;
		}

		/** DoE's AbandonedReasons, with Unknown and KickOut kept but given no checkbox (6.4). */
		DeclaredSetting MakeReasons(void)
		{
			DeclaredSetting setting = MakeZones();
			setting.id = "AbandonedReasons";
			setting.items = {
				{ "LowDesirability", "Low desirability" },
				{ "CommuteTime", "Long commutes" },
				{ "LowDemand", "Low demand" },
				{ "NoPower", "No power" },
				{ "NoWater", "No water" },
				{ "Unknown", "" },
				{ "KickOut", "" },
			};
			setting.defaultValue = "LowDesirability,CommuteTime,LowDemand";
			setting.whenMissing = setting.defaultValue;
			return setting;
		}

		/** A set of A and B joined by '+', compared with case. */
		DeclaredSetting MakePlusFlags(void)
		{
			DeclaredSetting setting;
			setting.id = "Plus";
			setting.kind = SettingKind::Flags;
			setting.match = NameMatch::WithCase;
			setting.separator = '+';
			setting.items = { { "A", "A" }, { "B", "B" } };
			return setting;
		}

		/** A row of a kind that stores nothing. */
		DeclaredSetting MakeNothing(SettingKind kind)
		{
			DeclaredSetting setting;
			setting.id = "Nothing";
			setting.kind = kind;
			setting.label = "A heading";
			return setting;
		}

		/**
		 * Runs reads of one row, each file value first passed through the row's comment
		 * rule as the page reads it.
		 */
		void RunReadCases(TestRun& run, DeclaredSetting const& setting, std::span<ReadCase const> cases)
		{
			for (ReadCase const& readCase : cases)
			{
				run.BeginCase(readCase.name);
				StoredKey const key = { readCase.isPresent, ReadAsMod(readCase.value, setting.comments) };
				StoredKey const fallback = { readCase.isFallbackPresent, ReadAsMod(readCase.fallback, setting.comments) };
				ValueReading const reading = ReadSettingValue(setting, key, fallback);
				CHECK_EQUAL(run, reading.state, readCase.state);
				CHECK_EQUAL(run, reading.shownValue, readCase.shown);
				CHECK_EQUAL(run, reading.fileValue, readCase.isPresent ? key.value : std::string());
			}
		}

		/** Runs stores of one row, a case per value: whether it may be stored, and its spelling. */
		void RunStoreCases(TestRun& run, std::string_view name, DeclaredSetting const& setting, std::span<StoreCase const> cases)
		{
			for (StoreCase const& storeCase : cases)
			{
				run.BeginCase(std::string(name) + " " + ShowBytes(storeCase.value));
				CHECK_EQUAL(run, CheckSettingValue(setting, storeCase.value), storeCase.refusal);
				CHECK_EQUAL(run, SpellSettingValue(setting, storeCase.value), storeCase.spelled);

				// A spelling the row writes is one it may store and reads back as the
				// same value
				if (storeCase.refusal == ValueRefusal::None)
				{
					std::string const spelled = SpellSettingValue(setting, storeCase.value);
					CHECK_EQUAL(run, CheckSettingValue(setting, spelled), ValueRefusal::None);
					CHECK(run, IsSameSettingValue(setting, spelled, storeCase.value));
					CHECK_EQUAL(run, SpellSettingValue(setting, spelled), spelled);
				}
			}
		}

		/**
		 * Runs comparisons of one row, a case per pair, both ways round, since sameness
		 * has no direction.
		 */
		void RunSameCases(TestRun& run, std::string_view name, DeclaredSetting const& setting, std::span<SameCase const> cases)
		{
			for (SameCase const& sameCase : cases)
			{
				run.BeginCase(std::string(name) + " " + ShowBytes(sameCase.first) + " and " + ShowBytes(sameCase.second));
				CHECK_EQUAL(run, IsSameSettingValue(setting, sameCase.first, sameCase.second), sameCase.isSame);
				CHECK_EQUAL(run, IsSameSettingValue(setting, sameCase.second, sameCase.first), sameCase.isSame);
			}
		}

		/** Reading each kind in each state it can be in (4.5), and WhenMissingKey (2.3). */
		void TestReading(TestRun& run)
		{
			RunReadCases(run, MakeFastSave(NameMatch::IgnoringCase), FAST_SAVE_READS);
			RunReadCases(run, MakeFastSave(NameMatch::WithCase), FAST_SAVE_WITH_CASE_READS);
			RunReadCases(run, MakeVSync(), VSYNC_READS);
			RunReadCases(run, MakeMode(NameMatch::IgnoringCase), MODE_READS);
			RunReadCases(run, MakeMode(NameMatch::WithCase), MODE_WITH_CASE_READS);
			RunReadCases(run, MakeNumber(1, 120, 0, "15"), INTERVAL_READS);
			RunReadCases(run, MakeNumber(50, 300, 2, "1.00"), SCALE_READS);
			RunReadCases(run, MakeNumber(-100, 100, 1, "0.0"), SIGNED_READS);
			RunReadCases(run, MakeFrameRate(), FRAME_RATE_READS);
			RunReadCases(run, MakeText(CommentsAfterValues::Drop), TEXT_READS);
			RunReadCases(run, MakeZones(), ZONE_READS);
			RunReadCases(run, MakeReasons(), REASON_READS);
			RunReadCases(run, MakePlusFlags(), PLUS_READS);
			RunReadCases(run, MakeReserve(), RESERVE_READS);

			// The file's spelling is kept as the file value, the row's shown
			run.BeginCase("Reading: the file value is the file's spelling");
			ValueReading reading = ReadSettingValue(MakeNumber(50, 300, 2, "1.00"), { true, "1.0" }, {});
			CHECK_EQUAL(run, reading.fileValue, "1.0");
			CHECK_EQUAL(run, reading.shownValue, "1.00");

			run.BeginCase("Reading: a comment cut under Keep is gone from the file value");
			reading = ReadSettingValue(MakeVSync(), { true, ReadAsMod("off ; why", CommentsAfterValues::Keep) }, {});
			CHECK_EQUAL(run, reading.fileValue, "off");

			run.BeginCase("Reading: a fallback leaves the file value empty");
			reading = ReadSettingValue(MakeReserve(), {}, { true, "12" });
			CHECK_EQUAL(run, reading.fileValue, "");

			// WhenMissing is shown as the row spells it, even when set by hand in another case
			run.BeginCase("Reading: WhenMissing shown spelled");
			DeclaredSetting mode = MakeMode(NameMatch::IgnoringCase);
			mode.whenMissing = "off";
			reading = ReadSettingValue(mode, {}, {});
			CHECK_EQUAL(run, reading.state, ValueState::Missing);
			CHECK_EQUAL(run, reading.shownValue, "Off");
			reading = ReadSettingValue(mode, { true, "" }, {});
			CHECK_EQUAL(run, reading.state, ValueState::Unreadable);
			CHECK_EQUAL(run, reading.shownValue, "Off");

			// Heading and Note store nothing, so a key passed by mistake reads as nothing
			run.BeginCase("Reading: Heading and Note");
			for (SettingKind const kind : { SettingKind::Heading, SettingKind::Note })
			{
				reading = ReadSettingValue(MakeNothing(kind), { true, "x" }, { true, "y" });
				CHECK_EQUAL(run, reading.state, ValueState::Missing);
				CHECK_EQUAL(run, reading.shownValue, "");
				CHECK_EQUAL(run, reading.fileValue, "");
			}
		}

		/** Which values each kind may store, and how it spells them (2.3, 7.4). */
		void TestStoring(TestRun& run)
		{
			RunStoreCases(run, "Storing: checkbox", MakeFastSave(NameMatch::IgnoringCase), FAST_SAVE_STORES);
			RunStoreCases(run, "Storing: checkbox, MatchCase", MakeFastSave(NameMatch::WithCase), FAST_SAVE_WITH_CASE_STORES);
			RunStoreCases(run, "Storing: checkbox with on and off", MakeVSync(), VSYNC_STORES);
			RunStoreCases(run, "Storing: choice", MakeMode(NameMatch::IgnoringCase), MODE_STORES);
			RunStoreCases(run, "Storing: choice, MatchCase", MakeMode(NameMatch::WithCase), MODE_WITH_CASE_STORES);
			RunStoreCases(run, "Storing: whole number", MakeNumber(1, 120, 0, "15"), INTERVAL_STORES);
			RunStoreCases(run, "Storing: number with 2 places", MakeNumber(50, 300, 2, "1.00"), SCALE_STORES);
			RunStoreCases(run, "Storing: signed number", MakeNumber(-100, 100, 1, "0.0"), SIGNED_STORES);
			RunStoreCases(run, "Storing: number with names", MakeFrameRate(), FRAME_RATE_STORES);
			RunStoreCases(run, "Storing: text", MakeText(CommentsAfterValues::Drop), TEXT_STORES);
			RunStoreCases(run, "Storing: text, Keep", MakeText(CommentsAfterValues::Keep), TEXT_KEEP_STORES);
			RunStoreCases(run, "Storing: flags", MakeZones(), ZONE_STORES);
			RunStoreCases(run, "Storing: flags with hidden names", MakeReasons(), REASON_STORES);
			RunStoreCases(run, "Storing: flags with '+', MatchCase", MakePlusFlags(), PLUS_STORES);
			RunStoreCases(run, "Storing: heading", MakeNothing(SettingKind::Heading), NOTHING_STORES);
			RunStoreCases(run, "Storing: note", MakeNothing(SettingKind::Note), NOTHING_STORES);
		}

		/** When two values mean the same to a row's mod (2.3, 4.5). */
		void TestSameness(TestRun& run)
		{
			RunSameCases(run, "Sameness: checkbox", MakeFastSave(NameMatch::IgnoringCase), FAST_SAVE_SAMENESS);
			RunSameCases(run, "Sameness: checkbox, MatchCase", MakeFastSave(NameMatch::WithCase), FAST_SAVE_WITH_CASE_SAMENESS);
			RunSameCases(run, "Sameness: choice", MakeMode(NameMatch::IgnoringCase), MODE_SAMENESS);
			RunSameCases(run, "Sameness: choice, MatchCase", MakeMode(NameMatch::WithCase), MODE_WITH_CASE_SAMENESS);
			RunSameCases(run, "Sameness: whole number", MakeNumber(1, 120, 0, "15"), INTERVAL_SAMENESS);
			RunSameCases(run, "Sameness: number with 2 places", MakeNumber(50, 300, 2, "1.00"), SCALE_SAMENESS);
			RunSameCases(run, "Sameness: number with names", MakeFrameRate(), FRAME_RATE_SAMENESS);
			RunSameCases(run, "Sameness: text", MakeText(CommentsAfterValues::Drop), TEXT_SAMENESS);
			RunSameCases(run, "Sameness: flags", MakeZones(), ZONE_SAMENESS);
			RunSameCases(run, "Sameness: flags with '+', MatchCase", MakePlusFlags(), PLUS_SAMENESS);
			RunSameCases(run, "Sameness: heading", MakeNothing(SettingKind::Heading), NOTHING_SAMENESS);

			// A number with 18 digits against the same with a place: the second is no number,
			// so the two compare as text and differ, rather than overflow while scaling
			run.BeginCase("Sameness: numbers past the digit limit");
			DeclaredSetting const number = MakeNumber(1, 120, 0, "15");
			CHECK(run, !IsSameSettingValue(number, "999999999999999999", "999999999999999999.0"));
			CHECK(run, IsSameSettingValue(number, "999999999999999999", "999999999999999999"));

			// SC4AutoSave's file holds 15.0, which its int reader refuses at every start.
			// The row shows it as more precise than it offers, and the player fixes it by
			// choosing 15: that must count as a change, spelled 15, or nothing is written
			// and the notice stays.
			run.BeginCase("Sameness: choosing 15 over a file's 15.0");
			ValueReading const reading = ReadSettingValue(number, { true, "15.0" }, {});
			CHECK_EQUAL(run, reading.state, ValueState::MorePrecise);
			CHECK_EQUAL(run, reading.shownValue, "15.0");
			CHECK_EQUAL(run, CheckSettingValue(number, "15"), ValueRefusal::None);
			CHECK(run, !IsSameSettingValue(number, SpellSettingValue(number, "15"), reading.fileValue));
			CHECK_EQUAL(run, SpellSettingValue(number, "15"), "15");
		}

		/** Which words a checkbox reads as on. */
		void TestCheckboxOn(TestRun& run)
		{
			run.BeginCase("IsCheckboxValueOn");
			DeclaredSetting const fastSave = MakeFastSave(NameMatch::IgnoringCase);
			CHECK(run, IsCheckboxValueOn(fastSave, "true"));
			CHECK(run, IsCheckboxValueOn(fastSave, "TRUE"));
			CHECK(run, IsCheckboxValueOn(fastSave, "1"));
			CHECK(run, !IsCheckboxValueOn(fastSave, "false"));
			CHECK(run, !IsCheckboxValueOn(fastSave, "0"));
			CHECK(run, !IsCheckboxValueOn(fastSave, "maybe"));
			CHECK(run, !IsCheckboxValueOn(fastSave, ""));

			run.BeginCase("IsCheckboxValueOn: MatchCase");
			DeclaredSetting const withCase = MakeFastSave(NameMatch::WithCase);
			CHECK(run, IsCheckboxValueOn(withCase, "true"));
			CHECK(run, !IsCheckboxValueOn(withCase, "TRUE"));

			run.BeginCase("IsCheckboxValueOn: read words");
			DeclaredSetting const vSync = MakeVSync();
			CHECK(run, IsCheckboxValueOn(vSync, "on"));
			CHECK(run, IsCheckboxValueOn(vSync, "Enabled"));
			CHECK(run, !IsCheckboxValueOn(vSync, "disabled"));
		}

		/** Numbers as a file spells them: ParseDecimal and CountDecimalPlaces. */
		void TestDecimals(TestRun& run)
		{
			for (DecimalCase const& decimalCase : DECIMAL_CASES)
			{
				run.BeginCase(std::string("ParseDecimal: ") + ShowBytes(decimalCase.text));
				int64_t value = -1;
				uint32_t places = 99;
				CHECK_EQUAL(run, ParseDecimal(decimalCase.text, value, places), decimalCase.isNumber);
				if (decimalCase.isNumber)
				{
					CHECK_EQUAL(run, value, decimalCase.value);
					CHECK_EQUAL(run, places, decimalCase.places);
					continue;
				}

				// A text that is no number leaves both outputs alone
				CHECK_EQUAL(run, value, -1);
				CHECK_EQUAL(run, places, 99);
			}

			run.BeginCase("CountDecimalPlaces");
			CHECK_EQUAL(run, CountDecimalPlaces("1"), 0);
			CHECK_EQUAL(run, CountDecimalPlaces("1.25"), 2);
			CHECK_EQUAL(run, CountDecimalPlaces("5."), 0);
			CHECK_EQUAL(run, CountDecimalPlaces(".5"), 1);
			CHECK_EQUAL(run, CountDecimalPlaces("1.000"), 3);
			CHECK_EQUAL(run, CountDecimalPlaces("-0.5"), 1);
			CHECK_EQUAL(run, CountDecimalPlaces(""), 0);
		}
	}

	//// Public API

	void RunSettingValuesTests(TestRun& run)
	{
		TestReading(run);
		TestStoring(run);
		TestSameness(run);
		TestCheckboxOn(run);
		TestDecimals(run);
	}
}
