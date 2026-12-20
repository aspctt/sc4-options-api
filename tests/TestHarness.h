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

#include <filesystem>
#include <string>
#include <string_view>
#include <type_traits>
#include <utility>

/**
 * The small runner tests/ is built on: a run counts cases and checks, and prints each failed
 * check to stdout with its file, line, case, expression and, for CHECK_EQUAL, both values.
 * Text is printed in quotes with every byte outside printable ASCII escaped, so line endings,
 * a byte order mark and stray bytes all show.
 *
 * A test module is one function, Run<Module>Tests(TestRun&), declared below and called by
 * TestMain.cpp. Write byte strings with escapes, so endings are visible ("[Sec]\r\nKey=a"),
 * and bytes holding a NUL as std::string_view literals ("a\0b"sv), as a plain literal ends at
 * its first NUL once it becomes text.
 */
namespace optionsapi
{
	//// Types

	/** One run of the tests: the case being run and what has been counted so far. */
	class TestRun
	{
	public:
		/** Starts a case: every check until the next one is reported under its name. */
		void BeginCase(std::string_view name);

		/** Counts a check, and prints it when the condition is false. Gives back the condition. */
		bool Check(bool condition, char const* expression, char const* file, int line);

		/**
		 * Counts a check that two values are equal, and prints both when they are not. Text
		 * compares with text (std::string, std::string_view, literals), integers with integers
		 * of any size and sign by value, booleans with booleans, a char with a char, and an
		 * enum with its own type, shown as a number. Any other pairing does not compile, so a
		 * bool is never compared with an integer by accident. Gives back whether they were
		 * equal.
		 */
		template <typename Actual, typename Expected>
		bool CheckEqual(Actual const& actual, Expected const& expected, char const* expression, char const* file, int line);

		/**
		 * The case being run, or "(before the first case)" when none has begun. TestMain.cpp
		 * names it when the program has to stop part way, so a crash points at its case.
		 */
		std::string_view GetCaseName(void) const;

		size_t CountCases(void) const;
		size_t CountChecks(void) const;
		size_t CountFailures(void) const;

	private:
		/** Counts a compared check, and prints it with both values shown when it failed. */
		bool Report(bool isEqual, char const* expression, std::string const& actualShown, std::string const& expectedShown, char const* file, int line);

		std::string caseName;
		size_t caseCount = 0;
		size_t checkCount = 0;
		size_t failureCount = 0;
	};

	//// Constants

	// Whether a type compares as text in CHECK_EQUAL
	template <typename Value>
	constexpr bool IS_TEXT = std::is_convertible_v<Value const&, std::string_view>;

	// Whether a type compares as an integer in CHECK_EQUAL: bool and the character types are
	// left out, as std::cmp_equal does not take them
	template <typename Value>
	constexpr bool IS_INTEGER = std::is_integral_v<Value> && !std::is_same_v<Value, bool> && !std::is_same_v<Value, char> && !std::is_same_v<Value, wchar_t> && !std::is_same_v<Value, char8_t> && !std::is_same_v<Value, char16_t> && !std::is_same_v<Value, char32_t>;

	// Always false, but only once a template is instantiated, so a static_assert on it fires
	// only for the pairing that reaches it
	template <typename Value>
	constexpr bool IS_UNSUPPORTED = false;

	//// Public API

	/** Bytes in double quotes, with '"', '\\' and every byte outside printable ASCII escaped. */
	std::string ShowBytes(std::string_view bytes);

	// The tests of each module, in tests/<Module>Tests.cpp
	void RunIniDocumentTests(TestRun& run);
	void RunSettingValuesTests(TestRun& run);
	void RunDeclarationsTests(TestRun& run);
	void RunPendingWritesTests(TestRun& run);
	void RunFileHashTests(TestRun& run);
	void RunWriteJournalTests(TestRun& run);
	void RunModSwitchesTests(TestRun& run);
	void RunModOptionsPageTests(TestRun& run);
	void RunPluginNamesTests(TestRun& run);

	// The settings on mod pages: the built-in entries in tests/BuiltInDeclarationsTests.cpp,
	// a page built from a declaration and its files' bytes in tests/SettingsPageTests.cpp,
	// and what Accept writes or queues for one file in tests/SettingsSaveTests.cpp
	void RunBuiltInDeclarationsTests(TestRun& run);
	void RunSettingsPageTests(TestRun& run);
	void RunSettingsSaveTests(TestRun& run);

	// The files on disk, run in a fresh folder under the temporary folder that each removes
	// again: reading, writing in place with backups and the journal, and the plugin's own
	// files, in tests/IniFilesTests.cpp; Pending.ini, applying the queue and torn-write
	// recovery, in tests/QueueStoreTests.cpp
	void RunIniFilesTests(TestRun& run);
	void RunQueueStoreTests(TestRun& run);

	// Which declaration a DLL uses, reading a page's files and the running values, in a
	// fresh folder under the temporary folder as well, in tests/ModRegistryTests.cpp
	void RunModRegistryTests(TestRun& run);

	// The helper's reader against the plugin's, on made-up cases and on every *.ini in a
	// folder (TestMain.cpp's --corpus), in tests/HelperParityTests.cpp
	void RunHelperParityTests(TestRun& run);
	void RunCorpusTests(TestRun& run, std::filesystem::path const& folder);

	// The helper's launch switch matching against the game's, in tests/HelperSwitchTests.cpp
	void RunHelperSwitchTests(TestRun& run);

	// The runner's own parts: the case name TestMain.cpp reports when the program stops,
	// and the corpus walk over file names, in tests/TestHarness.cpp
	void RunTestHarnessTests(TestRun& run);

	// CheckEqual's body, which a template keeps in its header
	template <typename Actual, typename Expected>
	bool TestRun::CheckEqual(Actual const& actual, Expected const& expected, char const* expression, char const* file, int line)
	{
		if constexpr (IS_TEXT<Actual> && IS_TEXT<Expected>)
		{
			std::string_view const actualText(actual);
			std::string_view const expectedText(expected);
			return Report(actualText == expectedText, expression, ShowBytes(actualText), ShowBytes(expectedText), file, line);
		}
		else if constexpr (std::is_same_v<Actual, bool> && std::is_same_v<Expected, bool>)
		{
			return Report(actual == expected, expression, actual ? "true" : "false", expected ? "true" : "false", file, line);
		}
		else if constexpr (std::is_same_v<Actual, char> && std::is_same_v<Expected, char>)
		{
			// A character is shown as the one-byte text it is, so a separator reads as ','
			return Report(actual == expected, expression, ShowBytes(std::string_view(&actual, 1)), ShowBytes(std::string_view(&expected, 1)), file, line);
		}
		else if constexpr (std::is_enum_v<Actual> && std::is_same_v<Actual, Expected>)
		{
			// An enum has no names to print, so it is shown as its number. The cast to its own
			// underlying type is exact.
			using Number = std::underlying_type_t<Actual>;
			return Report(actual == expected, expression, std::to_string(static_cast<Number>(actual)), std::to_string(static_cast<Number>(expected)), file, line);
		}
		else if constexpr (IS_INTEGER<Actual> && IS_INTEGER<Expected>)
		{
			// By value whatever the types, so a size_t compares with a plain 3 without a sign
			// warning, and -1 never equals a large unsigned number
			return Report(std::cmp_equal(actual, expected), expression, std::to_string(actual), std::to_string(expected), file, line);
		}
		else
		{
			static_assert(IS_UNSUPPORTED<Actual>, "CHECK_EQUAL compares text with text, integers with integers, booleans with booleans, a char with a char and an enum with its own type");
			return false;
		}
	}
}

//// Macros

// Checks a condition in a test, naming it as written
#define CHECK(run, condition) (run).Check((condition), #condition, __FILE__, __LINE__)

// Checks that a value is the one expected, printing both when it is not
#define CHECK_EQUAL(run, actual, expected) (run).CheckEqual((actual), (expected), #actual ", " #expected, __FILE__, __LINE__)
