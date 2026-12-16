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

#include "OptionsAPIModSettings.h"
#include "TestHarness.h"

#include <stddef.h>

#include <string>
#include <string_view>
#include <vector>

/*
 * The helper's launch switch matching against the game's own, as read from SimCity 4 641
 * for plan step 4 (G16): IsSwitchPresent(cIGZString const&, cIGZString&, bool) at 0x9143CB,
 * the overload without a value at 0x913EC2, and GetIndexOfSwitch(cIGZString const&,
 * int32_t) at 0x914001. Each case is a row of the table in
 * external-files/phase3-research/work/is-switch-present.md, section 8: the arguments as the
 * game splits them, and what the game's two IsSwitchPresent overloads return. Rows the table
 * lacks follow, worked out from the rules of its section 4 that the table leaves unpinned,
 * such as the first byte that makes a switch. Step 9 checks the same inputs against the game
 * itself.
 */
namespace optionsapi
{
	//// Types

	namespace
	{
		using OptionsAPI::Detail::FindLaunchSwitch;
		using OptionsAPI::Detail::FindSwitchValue;
		using OptionsAPI::Detail::HasBareSwitch;
		using OptionsAPI::Detail::SwitchForm;

		/** One row of the table: what follows the exe, and what the game gives for one name. */
		struct SwitchCase
		{
			char const* name;
			std::vector<std::string> arguments;
			std::string_view switchName;

			// The value overload with escapeQuotedValues true (slot 0x20): whether it finds the
			// switch, and the value
			bool isValueFound;
			std::string_view value;

			// The overload without a value (slot 0x24), which is also true for a value form.
			// False where the game throws, as the helper then reports nothing.
			bool isFoundWithoutValue;

			// What the helper's FindLaunchSwitch reports
			SwitchForm form;
		};
	}

	//// Constants

	namespace
	{
		// argv[0] as the game builds it: the exe's own path, put in front of the typed
		// arguments by 0x91479D. It is walked like any argument and must never match.
		constexpr char const* EXE_PATH = "S:\\SteamLibrary\\steamapps\\common\\SimCity 4 Deluxe\\Apps\\SimCity 4.exe";

		// Left in a value that a miss must not touch, as the game leaves its value alone
		constexpr char const* UNTOUCHED = "untouched";
	}

	//// Private Functions

	namespace
	{
		/**
		 * The table's rows, in its order, with a few more around the lone quote, then the
		 * rows beyond the table.
		 */
		std::vector<SwitchCase> MakeSwitchCases(void)
		{
			return {
				// The table, is-switch-present.md section 8
				{ "plain value", { "-VSync:off" }, "VSync", true, "off", true, SwitchForm::Value },
				{ "name case ignored, value case kept", { "-vsync:OFF" }, "VSync", true, "OFF", true, SwitchForm::Value },
				{ "upper-case name", { "-VSYNC:On" }, "VSync", true, "On", true, SwitchForm::Value },
				{ "bare switch", { "-VSync" }, "VSync", false, "", true, SwitchForm::Bare },
				{ "quoted value", { "-VSync:\"off\"" }, "VSync", true, "off", true, SwitchForm::Value },
				{ "colon without value", { "-VSync:" }, "VSync", false, "", false, SwitchForm::Missing },
				{ "slash start", { "/VSync:off" }, "VSync", true, "off", true, SwitchForm::Value },
				{ "backslash start", { "\\VSync:off" }, "VSync", true, "off", true, SwitchForm::Value },
				{ "two dashes", { "--VSync:off" }, "VSync", false, "", false, SwitchForm::Missing },
				{ "longer name with value", { "-VSyncX:off" }, "VSync", false, "", false, SwitchForm::Missing },
				{ "longer bare name", { "-VSyncX" }, "VSync", false, "", false, SwitchForm::Missing },
				{ "prefix of the name", { "-V" }, "VSync", false, "", false, SwitchForm::Missing },
				{ "name a prefix of the switch", { "-VSync:off" }, "VSyn", false, "", false, SwitchForm::Missing },
				{ "equals is no separator", { "-VSync=off" }, "VSync", false, "", false, SwitchForm::Missing },
				{ "next argument is no value", { "-VSync", "off" }, "VSync", false, "", true, SwitchForm::Bare },
				{ "space after the colon", { "-VSync:", "off" }, "VSync", false, "", false, SwitchForm::Missing },
				{ "first value wins", { "-VSync:off", "-VSync:on" }, "VSync", true, "off", true, SwitchForm::Value },
				{ "value wins over an earlier bare form", { "-VSync", "-VSync:on" }, "VSync", true, "on", true, SwitchForm::Value },
				{ "first value wins whatever its case", { "-vsync:on", "-VSync:off" }, "VSync", true, "on", true, SwitchForm::Value },
				{ "colon inside the value", { "-VSync:a:b" }, "VSync", true, "a:b", true, SwitchForm::Value },
				{ "value starting with a colon", { "-VSync::off" }, "VSync", true, ":off", true, SwitchForm::Value },
				{ "single quotes cut", { "-VSync:'off'" }, "VSync", true, "off", true, SwitchForm::Value },
				{ "quotes need not match", { "-VSync:\"off'" }, "VSync", true, "off", true, SwitchForm::Value },
				{ "inner quote kept", { "-VSync:\"a\"b\"" }, "VSync", true, "a\"b", true, SwitchForm::Value },
				{ "one pair of quotes only", { "-VSync:\"\"off\"\"" }, "VSync", true, "\"off\"", true, SwitchForm::Value },
				{ "two quotes give an empty value", { "-VSync:\"\"" }, "VSync", true, "", true, SwitchForm::Value },
				{ "quote at one end only", { "-VSync:\"off" }, "VSync", true, "\"off", true, SwitchForm::Value },
				{ "unclosed quote takes the rest of the line", { "-VSync:\"off -w" }, "VSync", true, "\"off -w", true, SwitchForm::Value },
				{ "space inside quotes kept", { "-VSync:\" on\"" }, "VSync", true, " on", true, SwitchForm::Value },
				{ "quoted value with a space", { "-VSync:\"a b\"" }, "VSync", true, "a b", true, SwitchForm::Value },
				{ "whole argument quoted", { "-VSync:a b" }, "VSync", true, "a b", true, SwitchForm::Value },
				{ "single quotes do not group", { "-VSync:'a", "b'" }, "VSync", true, "'a", true, SwitchForm::Value },
				{ "backslashes mean nothing", { "-VSync:\\\"off\\\"" }, "VSync", true, "\\\"off\\\"", true, SwitchForm::Value },
				{ "after another switch", { "-w", "-VSync:off" }, "VSync", true, "off", true, SwitchForm::Value },
				{ "lone double quote", { "-VSync:\"" }, "VSync", false, "", false, SwitchForm::Missing },
				{ "lone single quote", { "-VSync:'" }, "VSync", false, "", false, SwitchForm::Missing },
				{ "lone quote stops the search", { "-VSync:\"", "-VSync:on" }, "VSync", false, "", false, SwitchForm::Missing },
				{ "ID characters", { "-Max.FPS_1:60" }, "max.fps_1", true, "60", true, SwitchForm::Value },
				{ "empty name", { "-:x", "-" }, "", false, "", false, SwitchForm::Missing },
				{ "nothing after the exe", {}, "VSync", false, "", false, SwitchForm::Missing },

				// Only '-', '/' and '\' start a switch (section 4: the first byte is looked up in
				// "/-\"). Every row of the table starts with one, and "--VSync:off" fails on its
				// ':' rather than its first byte, so a matcher that skipped the check would pass
				// them all. The first row is the switch typed without one; from the second on, the
				// rest of each argument matches, so only its first byte stops it. 0x96 is the en
				// dash of the ANSI code page, which a word processor makes of a '-' and the
				// game's argv keeps as one byte (section 3).
				{ "no switch byte", { "VSync:off", "VSync" }, "VSync", false, "", false, SwitchForm::Missing },
				{ "a letter is no switch byte", { "VSync:off", "VSync" }, "Sync", false, "", false, SwitchForm::Missing },
				{ "plus is no switch byte", { "+VSync:off" }, "VSync", false, "", false, SwitchForm::Missing },
				{ "plus is no switch byte, bare", { "+VSync" }, "VSync", false, "", false, SwitchForm::Missing },
				{ "underscore is no switch byte", { "_VSync" }, "VSync", false, "", false, SwitchForm::Missing },
				{ "en dash is no switch byte", { "\x96VSync:off", "\x96VSync" }, "VSync", false, "", false, SwitchForm::Missing },

				// Edges the table leaves out: an empty argument (the game splits "" into one), a
				// switch byte alone, and a name holding ':', which declarations refuse but the
				// matcher takes as the game does, the bare form being an exact name
				{ "empty argument", { "" }, "VSync", false, "", false, SwitchForm::Missing },
				{ "empty argument before a value", { "", "-VSync:on" }, "VSync", true, "on", true, SwitchForm::Value },
				{ "switch bytes alone", { "-", "/", "\\" }, "V", false, "", false, SwitchForm::Missing },
				{ "name holding a colon, bare", { "-VSync:off" }, "VSync:off", false, "", true, SwitchForm::Bare },
				{ "name holding a colon, value", { "-VSync:off:x" }, "VSync:off", true, "x", true, SwitchForm::Value },
			};
		}

		/** The arguments as the helper gets them from argv: the exe's path first. */
		std::vector<std::string> WithExePath(std::vector<std::string> const& arguments)
		{
			std::vector<std::string> all;
			all.reserve(arguments.size() + 1);
			all.emplace_back(EXE_PATH);
			all.insert(all.end(), arguments.begin(), arguments.end());
			return all;
		}

		/** Checks one row against each helper function. */
		void RunSwitchCase(TestRun& run, SwitchCase const& switchCase)
		{
			run.BeginCase(std::string("Launch switch: ") + switchCase.name);
			std::vector<std::string> const arguments = WithExePath(switchCase.arguments);

			// The value overload, which leaves the value alone on a miss
			std::string value = UNTOUCHED;
			bool const isValueFound = FindSwitchValue(arguments, switchCase.switchName, value);
			CHECK_EQUAL(run, isValueFound, switchCase.isValueFound);
			CHECK_EQUAL(run, value, isValueFound ? switchCase.value : std::string_view(UNTOUCHED));

			// The overload without a value is the exact bare form or any value form
			bool const isFoundWithoutValue = HasBareSwitch(arguments, switchCase.switchName) || isValueFound;
			CHECK_EQUAL(run, isFoundWithoutValue, switchCase.isFoundWithoutValue);

			// What a row of a page reads, its value emptied unless there is one
			std::string launchValue = UNTOUCHED;
			SwitchForm const form = FindLaunchSwitch(arguments, switchCase.switchName, launchValue);
			CHECK_EQUAL(run, form, switchCase.form);
			CHECK_EQUAL(run, launchValue, form == SwitchForm::Value ? switchCase.value : std::string_view());
		}
	}

	//// Public API

	void RunHelperSwitchTests(TestRun& run)
	{
		for (SwitchCase const& switchCase : MakeSwitchCases())
		{
			RunSwitchCase(run, switchCase);
		}

		// A bare form before a lone quote: the game's value overload throws on the quote, while
		// the helper reports the bare form, the safe reading of a line the game cannot read
		run.BeginCase("Launch switch: bare form before a lone quote");
		std::vector<std::string> const arguments = WithExePath({ "-VSync", "-VSync:'" });
		std::string value;
		CHECK_EQUAL(run, FindLaunchSwitch(arguments, "VSync", value), SwitchForm::Bare);
		CHECK_EQUAL(run, value, "");

		// The exe's path alone never matches, even for a name taken from it
		run.BeginCase("Launch switch: the exe's path is no switch");
		std::vector<std::string> const exeOnly = WithExePath({});
		CHECK_EQUAL(run, FindLaunchSwitch(exeOnly, "SteamLibrary", value), SwitchForm::Missing);
		CHECK_EQUAL(run, FindLaunchSwitch(exeOnly, "S", value), SwitchForm::Missing);

		// A UNC or \\?\ path starts with a switch byte, but its second byte is '\' too, which
		// no name of ID characters can match (section 4)
		run.BeginCase("Launch switch: a UNC exe path is no switch");
		std::vector<std::string> const uncPath = { "\\\\Server\\Games\\SimCity 4.exe" };
		CHECK_EQUAL(run, FindLaunchSwitch(uncPath, "Server", value), SwitchForm::Missing);
		CHECK_EQUAL(run, FindLaunchSwitch(uncPath, "S", value), SwitchForm::Missing);
		std::vector<std::string> const longPath = { "\\\\?\\S:\\Games\\SimCity 4.exe" };
		CHECK_EQUAL(run, FindLaunchSwitch(longPath, "S", value), SwitchForm::Missing);
		CHECK_EQUAL(run, FindLaunchSwitch(longPath, "Games", value), SwitchForm::Missing);
	}
}
