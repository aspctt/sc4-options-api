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

#include "TestHarness.h"

#include <windows.h>

#include <stdio.h>

#include <filesystem>
#include <fstream>
#include <string>
#include <string_view>
#include <system_error>

namespace optionsapi
{
	//// Constants

	namespace
	{
		// The digits of a byte escaped as \xHH
		constexpr char HEXADECIMAL_DIGITS[] = "0123456789ABCDEF";

		// What a check made before the first case is reported under
		constexpr std::string_view NO_CASE = "(before the first case)";

		// A file name no ANSI code page holds: two Chinese characters and an emoji, written as
		// escapes so this file stays ASCII. Code page 936 has the characters but not the emoji,
		// which only UTF-8 (code page 65001) carries.
		constexpr std::wstring_view UNICODE_INI_NAME = L"\u4E2D\u6587 \U0001F600.ini";

		// The case RunCorpusTests names after that file: its name as UTF-8, written byte by byte
		constexpr std::string_view UNICODE_INI_CASE = "Corpus: \xE4\xB8\xAD\xE6\x96\x87 \xF0\x9F\x98\x80.ini";
	}

	//// Private Functions

	namespace
	{
		/** A path's last part, as __FILE__ may hold the full path the compiler was given. */
		std::string_view ShowFileName(char const* path)
		{
			std::string_view const text = path;
			size_t const lastSeparator = text.find_last_of("\\/");
			return lastSeparator == std::string_view::npos ? text : text.substr(lastSeparator + 1);
		}

		/**
		 * Writes text to stdout as it is: fwrite rather than printf, so no format string
		 * is involved.
		 */
		void Print(std::string_view text)
		{
			fwrite(text.data(), 1, text.size(), stdout);
		}

		/**
		 * Prints the line every failure starts with, in the form Visual Studio's output
		 * window links to its source.
		 */
		void PrintFailureHeading(char const* file, int line, std::string_view caseName)
		{
			std::string heading(ShowFileName(file));
			heading.append("(");
			heading.append(std::to_string(line));
			heading.append("): failed in ");
			heading.append(caseName);
			heading.append("\n");
			Print(heading);
		}

		/** Writes bytes to a new file, replacing any there. False when it cannot. */
		bool WriteTestFile(std::filesystem::path const& path, std::string_view bytes)
		{
			// The bytes written here are a few dozen, which a signed stream size holds, so the
			// cast is exact
			std::ofstream stream(path, std::ios::binary | std::ios::trunc);
			stream.write(bytes.data(), static_cast<std::streamsize>(bytes.size()));
			return stream.good();
		}
	}

	//// Public API

	void TestRun::BeginCase(std::string_view name)
	{
		caseName = name;
		++caseCount;
	}

	bool TestRun::Check(bool condition, char const* expression, char const* file, int line)
	{
		++checkCount;
		if (condition)
		{
			return true;
		}

		++failureCount;
		PrintFailureHeading(file, line, GetCaseName());

		std::string details = "    CHECK(";
		details.append(expression);
		details.append(")\n");
		Print(details);
		return false;
	}

	std::string_view TestRun::GetCaseName(void) const
	{
		if (caseName.empty())
		{
			return NO_CASE;
		}

		return caseName;
	}

	size_t TestRun::CountCases(void) const
	{
		return caseCount;
	}

	size_t TestRun::CountChecks(void) const
	{
		return checkCount;
	}

	size_t TestRun::CountFailures(void) const
	{
		return failureCount;
	}

	bool TestRun::Report(bool isEqual, char const* expression, std::string const& actualShown, std::string const& expectedShown, char const* file, int line)
	{
		++checkCount;
		if (isEqual)
		{
			return true;
		}

		++failureCount;
		PrintFailureHeading(file, line, GetCaseName());

		std::string details = "    CHECK_EQUAL(";
		details.append(expression);
		details.append(")\n      actual:   ");
		details.append(actualShown);
		details.append("\n      expected: ");
		details.append(expectedShown);
		details.append("\n");
		Print(details);
		return false;
	}

	std::string ShowBytes(std::string_view bytes)
	{
		std::string shown = "\"";
		for (char const character : bytes)
		{
			// Read as a number from 0 to 255, since char is signed with both compilers
			unsigned char const byte = static_cast<unsigned char>(character);
			if (character == '"' || character == '\\')
			{
				shown.push_back('\\');
				shown.push_back(character);
			}
			else if (character == '\r')
			{
				shown.append("\\r");
			}
			else if (character == '\n')
			{
				shown.append("\\n");
			}
			else if (character == '\t')
			{
				shown.append("\\t");
			}
			else if (byte >= 0x20 && byte <= 0x7E)
			{
				shown.push_back(character);
			}
			else
			{
				// A byte has two hexadecimal digits, each an index below 16
				shown.append("\\x");
				shown.push_back(HEXADECIMAL_DIGITS[byte >> 4]);
				shown.push_back(HEXADECIMAL_DIGITS[byte & 0x0F]);
			}
		}

		shown.push_back('"');
		return shown;
	}

	void RunTestHarnessTests(TestRun& run)
	{
		// The name TestMain.cpp prints when the program stops part way, which must say so
		// rather than print nothing when it stops before any case began
		run.BeginCase("TestRun: the case name");
		TestRun named;
		CHECK_EQUAL(run, named.GetCaseName(), NO_CASE);
		named.BeginCase("A case");
		CHECK_EQUAL(run, named.GetCaseName(), "A case");

		// The corpus walk once named its cases and filtered its files through path::string(),
		// which MSVC converts to the ANSI code page and which throws for a name that page
		// cannot hold, such as a Chinese or Russian mod's ini on code page 1252. The exception
		// ended the whole --corpus run. CI has no corpus folder, so the walk is run here over
		// one of its own, holding only such a file. It prints its own count line, which shows
		// under this module.
		run.BeginCase("RunCorpusTests: a file name no ANSI code page holds");
		std::error_code error;
		std::filesystem::path const folder = std::filesystem::temp_directory_path(error) / ("SC4OptionsAPITests-Names-" + std::to_string(GetCurrentProcessId()));
		std::filesystem::create_directories(folder, error);
		if (CHECK(run, WriteTestFile(folder / UNICODE_INI_NAME, "[Section]\r\nKey=Value\r\n")))
		{
			// A run of its own, so the counts are the walk's alone: the case for the folder,
			// then one for the file, named in UTF-8, and nothing failed
			TestRun corpusRun;
			RunCorpusTests(corpusRun, folder);
			CHECK_EQUAL(run, corpusRun.CountCases(), 2);
			CHECK_EQUAL(run, corpusRun.GetCaseName(), UNICODE_INI_CASE);
			CHECK_EQUAL(run, corpusRun.CountFailures(), 0);
		}

		std::filesystem::remove_all(folder, error);
	}
}
