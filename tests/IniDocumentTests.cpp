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

#include "IniDocument.h"
#include "TestHarness.h"

#include <string>
#include <string_view>
#include <vector>

/*
 * The ini line editor's rules (docs/mod-options.md 6.2), one case each, on bytes written with
 * escapes so every ending shows. A hexadecimal escape runs on through any hexadecimal digit
 * after it, so "\xC3\xBC" "ber" is split into two literals where a letter a to f or a digit
 * follows one.
 */
namespace optionsapi
{
	using namespace std::string_view_literals;

	//// Types

	namespace
	{
		/** How one line loads: what it is and where its parts lie. */
		struct LineCase
		{
			// The line's text, loaded with "\n" after it
			std::string_view text;
			IniLineKind kind = IniLineKind::Blank;
			std::string_view sectionName;
			bool hasTextAfterBracket = false;
			std::string_view keyName;
			size_t valueStart = 0;
			size_t valueEnd = 0;
		};

		/**
		 * How bytes split into lines: each line as its text and its ending in angle
		 * brackets, then '|'.
		 */
		struct EndingCase
		{
			char const* name = "";
			std::string_view bytes;
			std::string_view lines;
			std::string_view newLine;
			bool hasByteOrderMark = false;
		};

		/** What looking for one key finds. */
		struct LookupCase
		{
			char const* name = "";
			std::string_view bytes;
			std::string_view section;
			std::string_view key;
			NameMatch match = NameMatch::IgnoringCase;
			IniKeyState state = IniKeyState::Found;
			bool hasValue = false;
			std::string_view value;
			size_t line = 0;
		};

		/**
		 * One write and the bytes it must leave: the edited file for a write, the bytes as
		 * loaded for a refusal.
		 */
		struct WriteCase
		{
			char const* name = "";
			std::string_view bytes;
			std::string_view section;
			std::string_view key;
			std::string_view value;
			IniWriteOptions options;
			IniWriteResult result = IniWriteResult::Changed;
			std::string_view expected;
			std::string_view replacedText;
		};

		/** A write refused, which must leave the bytes as they were. */
		struct RefusalCase
		{
			char const* name = "";
			std::string_view bytes;
			std::string_view section;
			std::string_view key;
			std::string_view value;
			IniWriteOptions options;
			IniWriteResult result = IniWriteResult::RefusedText;
		};

		/** Whether the game loads a DLL whose ini holds these bytes. */
		struct GameCase
		{
			char const* name = "";
			std::string_view bytes;
			bool isEnabled = true;
		};

		/** Whether bytes are valid UTF-8, and how the window shows them. */
		struct Utf8Case
		{
			char const* name = "";
			std::string_view bytes;
			bool isValid = true;
			std::string_view shown;
		};
	}

	//// Constants

	namespace
	{
		// The options most rows write with: names ignoring case, comments after values
		// dropped, missing keys added
		constexpr IniWriteOptions DEFAULT_OPTIONS = {};

		constexpr IniWriteOptions KEEP_OPTIONS = { .comments = CommentsAfterValues::Keep };
		constexpr IniWriteOptions WITH_CASE_OPTIONS = { .match = NameMatch::WithCase };
		constexpr IniWriteOptions NO_ADDED_KEY_OPTIONS = { .canAddKey = false };

		// The file most refusals are tried on, which every one must leave as it is
		constexpr std::string_view PLAIN_FILE = "[Sec]\nKey=old\n";

		// Every kind of line (6.2 rule 5)
		constexpr LineCase LINE_CASES[] = {
			{ .text = "", .kind = IniLineKind::Blank },
			{ .text = " \t ", .kind = IniLineKind::Blank },

			// A comment wins over a '[' or an '=' after it
			{ .text = "; comment", .kind = IniLineKind::Comment },
			{ .text = "  ;indented", .kind = IniLineKind::Comment },
			{ .text = "# hash", .kind = IniLineKind::Comment },
			{ .text = "\t# Key=z", .kind = IniLineKind::Comment },
			{ .text = ";[Sec]", .kind = IniLineKind::Comment },

			// The name is untrimmed inside the brackets; spaces after the ']' are no text
			{ .text = "[Sec]", .kind = IniLineKind::Section, .sectionName = "Sec" },
			{ .text = "  [Sec] \t", .kind = IniLineKind::Section, .sectionName = "Sec" },
			{ .text = "[ Sec ]", .kind = IniLineKind::Section, .sectionName = " Sec " },
			{ .text = "[Sec] ; note", .kind = IniLineKind::Section, .sectionName = "Sec", .hasTextAfterBracket = true },
			{ .text = "[Sec]x", .kind = IniLineKind::Section, .sectionName = "Sec", .hasTextAfterBracket = true },
			{ .text = "[]", .kind = IniLineKind::Section, .sectionName = "" },
			{ .text = "[a]b]", .kind = IniLineKind::Section, .sectionName = "a", .hasTextAfterBracket = true },
			{ .text = "[a=1]", .kind = IniLineKind::Section, .sectionName = "a=1" },
			{ .text = "[a]=1", .kind = IniLineKind::Section, .sectionName = "a", .hasTextAfterBracket = true },

			// A '[' without ']' is no key even with an '=', nor is nothing before an '='
			{ .text = "[Sec", .kind = IniLineKind::Stray },
			{ .text = "[abc=1", .kind = IniLineKind::Stray },
			{ .text = "text", .kind = IniLineKind::Stray },
			{ .text = "=value", .kind = IniLineKind::Stray },
			{ .text = " \t= x", .kind = IniLineKind::Stray },

			// The name trimmed, the value from its first byte that is no space or tab to one
			// past its last; an empty value lies at the end of the text
			{ .text = "Key=value", .kind = IniLineKind::Key, .keyName = "Key", .valueStart = 4, .valueEnd = 9 },
			{ .text = " \tKey \t= \tvalue \t", .kind = IniLineKind::Key, .keyName = "Key", .valueStart = 10, .valueEnd = 15 },
			{ .text = "Key=", .kind = IniLineKind::Key, .keyName = "Key", .valueStart = 4, .valueEnd = 4 },
			{ .text = "Key =  ", .kind = IniLineKind::Key, .keyName = "Key", .valueStart = 7, .valueEnd = 7 },
			{ .text = "a=b=c", .kind = IniLineKind::Key, .keyName = "a", .valueStart = 2, .valueEnd = 5 },
			{ .text = "Key=a ; note", .kind = IniLineKind::Key, .keyName = "Key", .valueStart = 4, .valueEnd = 12 },
			{ .text = "My Key=1", .kind = IniLineKind::Key, .keyName = "My Key", .valueStart = 7, .valueEnd = 8 },
			{ .text = "k]=1", .kind = IniLineKind::Key, .keyName = "k]", .valueStart = 3, .valueEnd = 4 },

			// Trimming is spaces and tabs only, so a lone '\r' is part of the value
			{ .text = "Key=a\rb", .kind = IniLineKind::Key, .keyName = "Key", .valueStart = 4, .valueEnd = 7 },
		};

		// How bytes split into lines and endings (6.2 rules 2 and 3)
		constexpr EndingCase ENDING_CASES[] = {
			{ .name = "LF", .bytes = "a\nb\n", .lines = "a<\n>|b<\n>|", .newLine = "\n" },
			{ .name = "CRLF", .bytes = "a\r\nb\r\n", .lines = "a<\r\n>|b<\r\n>|", .newLine = "\r\n" },
			{ .name = "Mixed, CRLF first", .bytes = "a\r\nb\nc", .lines = "a<\r\n>|b<\n>|c<>|", .newLine = "\r\n" },
			{ .name = "Mixed, LF first", .bytes = "a\nb\r\n", .lines = "a<\n>|b<\r\n>|", .newLine = "\n" },
			{ .name = "No final newline", .bytes = "a\nb", .lines = "a<\n>|b<>|", .newLine = "\n" },
			{ .name = "One line without an ending", .bytes = "a", .lines = "a<>|", .newLine = "\n" },
			{ .name = "No bytes", .bytes = "", .lines = "", .newLine = "\n" },
			{ .name = "Only LFs, no extra empty line", .bytes = "\n\n", .lines = "<\n>|<\n>|", .newLine = "\n" },
			{ .name = "Only a CRLF", .bytes = "\r\n", .lines = "<\r\n>|", .newLine = "\r\n" },
			{ .name = "A lone CR stays in the text", .bytes = "a\rb\n", .lines = "a\rb<\n>|", .newLine = "\n" },
			{ .name = "A CR at the end without an LF", .bytes = "a\r", .lines = "a\r<>|", .newLine = "\n" },
			{ .name = "Two CRs before an LF", .bytes = "a\r\r\n", .lines = "a\r<\r\n>|", .newLine = "\r\n" },
			{ .name = "A CR after the last LF", .bytes = "\r\n\r", .lines = "<\r\n>|\r<>|", .newLine = "\r\n" },
			{ .name = "A mark, then CRLF", .bytes = "\xEF\xBB\xBF" "a\r\n", .lines = "a<\r\n>|", .newLine = "\r\n", .hasByteOrderMark = true },
			{ .name = "A mark alone", .bytes = "\xEF\xBB\xBF", .lines = "", .newLine = "\n", .hasByteOrderMark = true },
			{ .name = "A second mark stays in the text", .bytes = "\xEF\xBB\xBF\xEF\xBB\xBF" "a", .lines = "\xEF\xBB\xBF" "a<>|", .newLine = "\n", .hasByteOrderMark = true },
			{ .name = "A mark not at the start", .bytes = "a\n\xEF\xBB\xBF", .lines = "a<\n>|\xEF\xBB\xBF<>|", .newLine = "\n" },
			{ .name = "Half a mark", .bytes = "\xEF\xBB" "a", .lines = "\xEF\xBB" "a<>|", .newLine = "\n" },
		};

		// Looking keys up in every state, under both matches (6.2 rules 5 and 6)
		constexpr LookupCase LOOKUP_CASES[] = {
			{ .name = "Found", .bytes = "[Sec]\nKey=a\n", .section = "Sec", .key = "Key", .state = IniKeyState::Found, .hasValue = true, .value = "a", .line = 1 },
			{ .name = "Found, value trimmed", .bytes = "[Sec]\nKey =  a b \t\n", .section = "Sec", .key = "Key", .state = IniKeyState::Found, .hasValue = true, .value = "a b", .line = 1 },
			{ .name = "Found, empty value", .bytes = "[Sec]\nKey=\n", .section = "Sec", .key = "Key", .state = IniKeyState::Found, .hasValue = true, .value = "", .line = 1 },
			{ .name = "Found, a comment is part of the value", .bytes = "[Sec]\nKey=a ; note\n", .section = "Sec", .key = "Key", .state = IniKeyState::Found, .hasValue = true, .value = "a ; note", .line = 1 },
			{ .name = "Found, a lone CR is part of the value", .bytes = "[Sec]\nKey=a\r", .section = "Sec", .key = "Key", .state = IniKeyState::Found, .hasValue = true, .value = "a\r", .line = 1 },
			{ .name = "Found under an indented header", .bytes = "  [Sec]\n\tKey=a\n", .section = "Sec", .key = "Key", .state = IniKeyState::Found, .hasValue = true, .value = "a", .line = 1 },
			{ .name = "Found past another section's unusual header", .bytes = "[Other] ; x\n[Sec]\nKey=a\n", .section = "Sec", .key = "Key", .state = IniKeyState::Found, .hasValue = true, .value = "a", .line = 2 },
			{ .name = "Found past a stray line", .bytes = "[Sec]\nnote\nKey=a\n", .section = "Sec", .key = "Key", .state = IniKeyState::Found, .hasValue = true, .value = "a", .line = 2 },
			{ .name = "Found behind a mark, CRLF", .bytes = "\xEF\xBB\xBF[Sec]\r\nKey=a\r\n", .section = "Sec", .key = "Key", .state = IniKeyState::Found, .hasValue = true, .value = "a", .line = 1 },
			{ .name = "Found, a section named with '='", .bytes = "[a=b]\nKey=1", .section = "a=b", .key = "Key", .state = IniKeyState::Found, .hasValue = true, .value = "1", .line = 1 },
			{ .name = "Found ignoring case", .bytes = "[sec]\nkEy=old\n", .section = "Sec", .key = "Key", .state = IniKeyState::Found, .hasValue = true, .value = "old", .line = 1 },

			// The key's line is unknown, so the line is the section's
			{ .name = "Missing key", .bytes = "[Sec]\nOther=1\n", .section = "Sec", .key = "Key", .state = IniKeyState::MissingKey, .line = 0 },
			{ .name = "Missing key, header further down", .bytes = "[A]\nx=1\n[Sec]\nOther=1\n", .section = "Sec", .key = "Key", .state = IniKeyState::MissingKey, .line = 2 },
			{ .name = "Missing key, the key before any header", .bytes = "Key=1\n[Sec]\n", .section = "Sec", .key = "Key", .state = IniKeyState::MissingKey, .line = 1 },
			{ .name = "Missing key, the key in another section", .bytes = "[Sec]\n[B]\nKey=1\n", .section = "Sec", .key = "Key", .state = IniKeyState::MissingKey, .line = 0 },
			{ .name = "Missing key, the key commented out", .bytes = "[Sec]\n; Key=a\n", .section = "Sec", .key = "Key", .state = IniKeyState::MissingKey, .line = 0 },
			{ .name = "Missing section", .bytes = "[A]\nKey=1\n", .section = "Sec", .key = "Key", .state = IniKeyState::MissingSection, .line = 0 },
			{ .name = "Missing section, no bytes", .bytes = "", .section = "Sec", .key = "Key", .state = IniKeyState::MissingSection, .line = 0 },
			{ .name = "Missing section, non-ASCII bytes compare exactly", .bytes = "[\xC3\x84]\nKey=a\n", .section = "\xC3\xA4", .key = "Key", .state = IniKeyState::MissingSection, .line = 0 },

			// A loose header makes the row read-only, and hides the section when it is the only one
			{ .name = "Unusual header, spaces inside the brackets", .bytes = "[ Sec ]\nKey=a\n", .section = "Sec", .key = "Key", .state = IniKeyState::UnusualHeader, .line = 0 },
			{ .name = "Unusual header, text after the bracket", .bytes = "[Sec] ; note\nKey=a\n", .section = "Sec", .key = "Key", .state = IniKeyState::UnusualHeader, .line = 0 },
			{ .name = "Unusual header after the exact one", .bytes = "[Sec]\nKey=a\n[ Sec ]\nKey=b\n", .section = "Sec", .key = "Key", .state = IniKeyState::UnusualHeader, .hasValue = true, .value = "a", .line = 1 },
			{ .name = "Unusual header before a duplicate key", .bytes = "[Sec]\nKey=a\nKey=b\n[Sec]x\n", .section = "Sec", .key = "Key", .state = IniKeyState::UnusualHeader, .hasValue = true, .value = "a", .line = 1 },

			// The unusual header is named before the duplicate section, as it is what hides the
			// section from DoE's reader whichever exact header counts
			{ .name = "Unusual header beside a duplicate section", .bytes = "[Sec]\nKey=a\n[Sec]\n[ Sec ]\n", .section = "Sec", .key = "Key", .state = IniKeyState::UnusualHeader, .hasValue = true, .value = "a", .line = 1 },

			// Readers disagree on which of two counts; the first is what the lookup holds
			{ .name = "Duplicate section", .bytes = "[Sec]\nKey=a\n[X]\na=1\n[Sec]\nKey=b\n", .section = "Sec", .key = "Key", .state = IniKeyState::DuplicateSection, .hasValue = true, .value = "a", .line = 1 },
			{ .name = "Duplicate section, the key only in the second", .bytes = "[Sec]\n[Sec]\nKey=b\n", .section = "Sec", .key = "Key", .state = IniKeyState::DuplicateSection, .line = 0 },
			{ .name = "Duplicate key", .bytes = "[Sec]\nKey=a\nKey=b\n", .section = "Sec", .key = "Key", .state = IniKeyState::DuplicateKey, .hasValue = true, .value = "a", .line = 1 },
			{ .name = "Duplicate key spelt differently", .bytes = "[Sec]\nkey=a\n KEY = b\n", .section = "Sec", .key = "Key", .state = IniKeyState::DuplicateKey, .hasValue = true, .value = "a", .line = 1 },

			// MatchCase covers section names as well as keys
			{ .name = "With case, section in another case", .bytes = "[sec]\nKey=a\n", .section = "Sec", .key = "Key", .match = NameMatch::WithCase, .state = IniKeyState::MissingSection, .line = 0 },
			{ .name = "With case, key in another case", .bytes = "[Sec]\nkey=a\n", .section = "Sec", .key = "Key", .match = NameMatch::WithCase, .state = IniKeyState::MissingKey, .line = 0 },
			{ .name = "With case, keys differing in case", .bytes = "[Sec]\nkey=a\nKey=b\n", .section = "Sec", .key = "Key", .match = NameMatch::WithCase, .state = IniKeyState::Found, .hasValue = true, .value = "b", .line = 2 },
			{ .name = "Ignoring case, keys differing in case", .bytes = "[Sec]\nkey=a\nKey=b\n", .section = "Sec", .key = "Key", .state = IniKeyState::DuplicateKey, .hasValue = true, .value = "a", .line = 1 },
			{ .name = "With case, sections differing in case", .bytes = "[Sec]\nKey=a\n[sec]\nKey=b\n", .section = "Sec", .key = "Key", .match = NameMatch::WithCase, .state = IniKeyState::Found, .hasValue = true, .value = "a", .line = 1 },
			{ .name = "Ignoring case, sections differing in case", .bytes = "[Sec]\nKey=a\n[sec]\nKey=b\n", .section = "Sec", .key = "Key", .state = IniKeyState::DuplicateSection, .hasValue = true, .value = "a", .line = 1 },
			{ .name = "With case, a loose header in another case", .bytes = "[ sec ]\nKey=a\n", .section = "Sec", .key = "Key", .match = NameMatch::WithCase, .state = IniKeyState::MissingSection, .line = 0 },
			{ .name = "Ignoring case, a loose header in another case", .bytes = "[ sec ]\nKey=a\n", .section = "Sec", .key = "Key", .state = IniKeyState::UnusualHeader, .line = 0 },
		};

		// Writes that change the file: in place (6.2 rule 7), a key added (rule 8) or a
		// section appended
		constexpr WriteCase WRITE_CASES[] = {
			// In place: every byte before the value stays
			{ .name = "In place, Drop drops a comment and trailing spaces", .bytes = "[Sec]\nKey=old ; note  \n", .section = "Sec", .key = "Key", .value = "new", .result = IniWriteResult::Changed, .expected = "[Sec]\nKey=new\n", .replacedText = "old ; note  " },
			{ .name = "In place, Keep keeps a comment to the line's end", .bytes = "[Sec]\nKey=old ; note  \n", .section = "Sec", .key = "Key", .value = "new", .options = KEEP_OPTIONS, .result = IniWriteResult::Changed, .expected = "[Sec]\nKey=new ; note  \n", .replacedText = "old ; note  " },
			{ .name = "In place, Keep keeps a '#' comment, one space before it", .bytes = "[Sec]\nKey=old\t#c\n", .section = "Sec", .key = "Key", .value = "new", .options = KEEP_OPTIONS, .result = IniWriteResult::Changed, .expected = "[Sec]\nKey=new #c\n", .replacedText = "old\t#c" },
			{ .name = "In place, Keep puts a space before a comment that had none", .bytes = "[Sec]\nKey=old;c\n", .section = "Sec", .key = "Key", .value = "new", .options = KEEP_OPTIONS, .result = IniWriteResult::Changed, .expected = "[Sec]\nKey=new ;c\n", .replacedText = "old;c" },
			{ .name = "In place, Keep without a comment drops trailing spaces", .bytes = "[Sec]\nKey=old  \n", .section = "Sec", .key = "Key", .value = "new", .options = KEEP_OPTIONS, .result = IniWriteResult::Changed, .expected = "[Sec]\nKey=new\n", .replacedText = "old  " },
			{ .name = "In place, Keep with only a comment after '=', its space kept", .bytes = "[Sec]\nKey= ; c\n", .section = "Sec", .key = "Key", .value = "new", .options = KEEP_OPTIONS, .result = IniWriteResult::Changed, .expected = "[Sec]\nKey= new ; c\n", .replacedText = "; c" },
			{ .name = "In place, Drop drops trailing spaces and tabs", .bytes = "[Sec]\nKey=old \t\n", .section = "Sec", .key = "Key", .value = "new", .result = IniWriteResult::Changed, .expected = "[Sec]\nKey=new\n", .replacedText = "old \t" },
			{ .name = "In place, an empty value after spaces is appended to", .bytes = "[Sec]\nKey = \n", .section = "Sec", .key = "Key", .value = "new", .result = IniWriteResult::Changed, .expected = "[Sec]\nKey = new\n" },
			{ .name = "In place, an empty value is appended to", .bytes = "[Sec]\nKey=\n", .section = "Sec", .key = "Key", .value = "new", .result = IniWriteResult::Changed, .expected = "[Sec]\nKey=new\n" },
			{ .name = "In place, indentation and spaces around '=' kept", .bytes = "[Sec]\n\t Key \t=  old\n", .section = "Sec", .key = "Key", .value = "new", .result = IniWriteResult::Changed, .expected = "[Sec]\n\t Key \t=  new\n", .replacedText = "old" },
			{ .name = "In place, the key's spelling kept", .bytes = "[sec]\nkEy=old\n", .section = "Sec", .key = "Key", .value = "new", .result = IniWriteResult::Changed, .expected = "[sec]\nkEy=new\n", .replacedText = "old" },
			{ .name = "In place, a CRLF ending kept", .bytes = "[Sec]\r\nKey=old\r\n", .section = "Sec", .key = "Key", .value = "new", .result = IniWriteResult::Changed, .expected = "[Sec]\r\nKey=new\r\n", .replacedText = "old" },
			{ .name = "In place, each line keeps its own ending", .bytes = "[Sec]\r\nKey=old\nOther=1\r\n", .section = "Sec", .key = "Key", .value = "new", .result = IniWriteResult::Changed, .expected = "[Sec]\r\nKey=new\nOther=1\r\n", .replacedText = "old" },
			{ .name = "In place, a last line without an ending stays so", .bytes = "[Sec]\nKey=old", .section = "Sec", .key = "Key", .value = "new", .result = IniWriteResult::Changed, .expected = "[Sec]\nKey=new", .replacedText = "old" },
			{ .name = "In place, an empty value written", .bytes = "[Sec]\nKey=old\n", .section = "Sec", .key = "Key", .value = "", .result = IniWriteResult::Changed, .expected = "[Sec]\nKey=\n", .replacedText = "old" },
			{ .name = "In place, the same value is written again", .bytes = "[Sec]\nKey=a\n", .section = "Sec", .key = "Key", .value = "a", .result = IniWriteResult::Changed, .expected = "[Sec]\nKey=a\n", .replacedText = "a" },
			{ .name = "In place, inner spaces in a value", .bytes = "[Sec]\nKey=a\n", .section = "Sec", .key = "Key", .value = "c d", .result = IniWriteResult::Changed, .expected = "[Sec]\nKey=c d\n", .replacedText = "a" },
			{ .name = "In place, ';' in a value under Drop", .bytes = "[Sec]\nKey=a\n", .section = "Sec", .key = "Key", .value = "a;b", .result = IniWriteResult::Changed, .expected = "[Sec]\nKey=a;b\n", .replacedText = "a" },
			{ .name = "In place, a non-ASCII value", .bytes = "[Sec]\nKey=a\n", .section = "Sec", .key = "Key", .value = "\xC3\xBC", .result = IniWriteResult::Changed, .expected = "[Sec]\nKey=\xC3\xBC\n", .replacedText = "a" },
			{ .name = "In place, with case, the key of that case", .bytes = "[Sec]\nkey=a\nKey=b\n", .section = "Sec", .key = "Key", .value = "new", .options = WITH_CASE_OPTIONS, .result = IniWriteResult::Changed, .expected = "[Sec]\nkey=a\nKey=new\n", .replacedText = "b" },

			// An empty value gets no space before a kept comment: the space would become part of
			// the bytes before the value, and each empty write after a filled one would add
			// another. "Key=; c" reads as empty under Keep.
			{ .name = "In place, an empty value under Keep keeps the comment", .bytes = "[Sec]\nKey=old ; c\n", .section = "Sec", .key = "Key", .value = "", .options = KEEP_OPTIONS, .result = IniWriteResult::Changed, .expected = "[Sec]\nKey=; c\n", .replacedText = "old ; c" },
			{ .name = "In place, an empty value under Keep after a space before the comment", .bytes = "[Sec]\nKey= ; c\n", .section = "Sec", .key = "Key", .value = "", .options = KEEP_OPTIONS, .result = IniWriteResult::Changed, .expected = "[Sec]\nKey= ; c\n", .replacedText = "; c" },
			{ .name = "In place, a value under Keep after an empty one", .bytes = "[Sec]\nKey=; c\n", .section = "Sec", .key = "Key", .value = "new", .options = KEEP_OPTIONS, .result = IniWriteResult::Changed, .expected = "[Sec]\nKey=new ; c\n", .replacedText = "; c" },

			// Under Keep the comment is looked for from the value on, so a ';' or '#' in the
			// key's name is no comment
			{ .name = "In place, Keep with '#' in the key's name", .bytes = "[Sec]\nC#Path=old ; c\n", .section = "Sec", .key = "C#Path", .value = "new", .options = KEEP_OPTIONS, .result = IniWriteResult::Changed, .expected = "[Sec]\nC#Path=new ; c\n", .replacedText = "old ; c" },
			{ .name = "In place, Keep with '#' in the key's name and no comment", .bytes = "[Sec]\nC#Path=old\n", .section = "Sec", .key = "C#Path", .value = "new", .options = KEEP_OPTIONS, .result = IniWriteResult::Changed, .expected = "[Sec]\nC#Path=new\n", .replacedText = "old" },
			{ .name = "In place, Keep with ';' in the key's name", .bytes = "[Sec]\na;b = old\n", .section = "Sec", .key = "a;b", .value = "new", .options = KEEP_OPTIONS, .result = IniWriteResult::Changed, .expected = "[Sec]\na;b = new\n", .replacedText = "old" },

			// AddKey=no stops only adding: a key already in the file is still written
			{ .name = "In place, without AddKey", .bytes = PLAIN_FILE, .section = "Sec", .key = "Key", .value = "new", .options = NO_ADDED_KEY_OPTIONS, .result = IniWriteResult::Changed, .expected = "[Sec]\nKey=new\n", .replacedText = "old" },

			// A missing key, right after a line that comments it out
			{ .name = "Added after ';Key=0'", .bytes = "[Sec]\n; about\n;Key=0\nOther=1\n", .section = "Sec", .key = "Key", .value = "new", .result = IniWriteResult::AddedKey, .expected = "[Sec]\n; about\n;Key=0\nKey=new\nOther=1\n" },
			{ .name = "Added after '; Key = 0'", .bytes = "[Sec]\n; Key = 0\nOther=1\n", .section = "Sec", .key = "Key", .value = "new", .result = IniWriteResult::AddedKey, .expected = "[Sec]\n; Key = 0\nKey=new\nOther=1\n" },
			{ .name = "Added after '#Key=0'", .bytes = "[Sec]\n#Key=0\n", .section = "Sec", .key = "Key", .value = "new", .result = IniWriteResult::AddedKey, .expected = "[Sec]\n#Key=0\nKey=new\n" },
			{ .name = "Added after an indented ';;#' with tabs", .bytes = "[Sec]\n  ;;#\t Key\t=0\nOther=1\n", .section = "Sec", .key = "Key", .value = "new", .result = IniWriteResult::AddedKey, .expected = "[Sec]\n  ;;#\t Key\t=0\nKey=new\nOther=1\n" },
			{ .name = "Added after the first of two commented-out lines", .bytes = "[Sec]\n;Key=0\nOther=1\n;Key=1\n", .section = "Sec", .key = "Key", .value = "new", .result = IniWriteResult::AddedKey, .expected = "[Sec]\n;Key=0\nKey=new\nOther=1\n;Key=1\n" },
			{ .name = "Added after a commented-out line in another case", .bytes = "[Sec]\n;KEY=0\nOther=1\n", .section = "Sec", .key = "Key", .value = "new", .result = IniWriteResult::AddedKey, .expected = "[Sec]\n;KEY=0\nKey=new\nOther=1\n" },
			{ .name = "Added with case, not after a line in another case", .bytes = "[Sec]\n;KEY=0\nOther=1\n", .section = "Sec", .key = "Key", .value = "new", .options = WITH_CASE_OPTIONS, .result = IniWriteResult::AddedKey, .expected = "[Sec]\n;KEY=0\nOther=1\nKey=new\n" },
			{ .name = "Added, not after a longer name", .bytes = "[Sec]\n;KeyLimit=0\nOther=1\n", .section = "Sec", .key = "Key", .value = "new", .result = IniWriteResult::AddedKey, .expected = "[Sec]\n;KeyLimit=0\nOther=1\nKey=new\n" },
			{ .name = "Added, not after a comment without '='", .bytes = "[Sec]\n; Key is the key\nOther=1\n", .section = "Sec", .key = "Key", .value = "new", .result = IniWriteResult::AddedKey, .expected = "[Sec]\n; Key is the key\nOther=1\nKey=new\n" },
			{ .name = "Added, not after a line in another section", .bytes = "[A]\n;Key=0\n[Sec]\nOther=1\n", .section = "Sec", .key = "Key", .value = "new", .result = IniWriteResult::AddedKey, .expected = "[A]\n;Key=0\n[Sec]\nOther=1\nKey=new\n" },
			{ .name = "Added, not after a line above the header", .bytes = ";Key=0\n[Sec]\nOther=1\n", .section = "Sec", .key = "Key", .value = "new", .result = IniWriteResult::AddedKey, .expected = ";Key=0\n[Sec]\nOther=1\nKey=new\n" },
			{ .name = "Added after a commented-out line in the next section's block", .bytes = "[A]\nx=1\n\n;new=0\n[B]\n", .section = "A", .key = "new", .value = "2", .result = IniWriteResult::AddedKey, .expected = "[A]\nx=1\n\n;new=0\nnew=2\n[B]\n" },

			// Else after the section's last line that is not blank
			{ .name = "Added before blank lines", .bytes = "[A]\nx=1\n\n\n[B]\ny=1\n", .section = "A", .key = "new", .value = "2", .result = IniWriteResult::AddedKey, .expected = "[A]\nx=1\nnew=2\n\n\n[B]\ny=1\n" },
			{ .name = "Added above the next section's comment block", .bytes = "[A]\nx=1\n\n; about B\n; more\n[B]\n", .section = "A", .key = "new", .value = "2", .result = IniWriteResult::AddedKey, .expected = "[A]\nx=1\nnew=2\n\n; about B\n; more\n[B]\n" },
			{ .name = "Added below a comment block with no blank line above it", .bytes = "[A]\nx=1\n; about B\n[B]\n", .section = "A", .key = "new", .value = "2", .result = IniWriteResult::AddedKey, .expected = "[A]\nx=1\n; about B\nnew=2\n[B]\n" },
			{ .name = "Added, only the block right above the header goes", .bytes = "[A]\nx=1\n\n; c1\n\n; c2\n[B]\n", .section = "A", .key = "new", .value = "2", .result = IniWriteResult::AddedKey, .expected = "[A]\nx=1\n\n; c1\nnew=2\n\n; c2\n[B]\n" },
			{ .name = "Added under the header when only the next block follows", .bytes = "[A]\n\n; about B\n[B]\n", .section = "A", .key = "new", .value = "2", .result = IniWriteResult::AddedKey, .expected = "[A]\nnew=2\n\n; about B\n[B]\n" },
			{ .name = "Added to an empty section", .bytes = "[A]\n[B]\n", .section = "A", .key = "new", .value = "2", .result = IniWriteResult::AddedKey, .expected = "[A]\nnew=2\n[B]\n" },
			{ .name = "Added after a stray line", .bytes = "[A]\nnote\n\n[B]\n", .section = "A", .key = "new", .value = "2", .result = IniWriteResult::AddedKey, .expected = "[A]\nnote\nnew=2\n\n[B]\n" },
			{ .name = "Added above another section's unusual header", .bytes = "[A]\nx=1\n[Other] ; note\ny=1\n", .section = "A", .key = "new", .value = "2", .result = IniWriteResult::AddedKey, .expected = "[A]\nx=1\nnew=2\n[Other] ; note\ny=1\n" },

			// At the end of the file only blank lines are passed over
			{ .name = "Added at the end, before trailing blank lines", .bytes = "[A]\nx=1\n\n\n", .section = "A", .key = "new", .value = "2", .result = IniWriteResult::AddedKey, .expected = "[A]\nx=1\nnew=2\n\n\n" },
			{ .name = "Added at the end, under a closing comment", .bytes = "[A]\nx=1\n\n; end\n", .section = "A", .key = "new", .value = "2", .result = IniWriteResult::AddedKey, .expected = "[A]\nx=1\n\n; end\nnew=2\n" },
			{ .name = "Added at the end, with a final newline", .bytes = "[A]\nx=1\n", .section = "A", .key = "new", .value = "2", .result = IniWriteResult::AddedKey, .expected = "[A]\nx=1\nnew=2\n" },
			{ .name = "Added at the end, without a final newline", .bytes = "[A]\nx=1", .section = "A", .key = "new", .value = "2", .result = IniWriteResult::AddedKey, .expected = "[A]\nx=1\nnew=2\n" },
			{ .name = "Added at the end, CRLF without a final newline", .bytes = "[A]\r\nx=1", .section = "A", .key = "new", .value = "2", .result = IniWriteResult::AddedKey, .expected = "[A]\r\nx=1\r\nnew=2\r\n" },
			{ .name = "Added under a header alone without an ending", .bytes = "[A]", .section = "A", .key = "new", .value = "2", .result = IniWriteResult::AddedKey, .expected = "[A]\nnew=2\n" },
			{ .name = "Added before a blank last line without an ending", .bytes = "[A]\nx=1\n  ", .section = "A", .key = "new", .value = "2", .result = IniWriteResult::AddedKey, .expected = "[A]\nx=1\nnew=2\n  " },

			// The new line takes the file's first ending, and the mark stays
			{ .name = "Added with the first ending, CRLF", .bytes = "[A]\r\nx=1\n", .section = "A", .key = "new", .value = "2", .result = IniWriteResult::AddedKey, .expected = "[A]\r\nx=1\nnew=2\r\n" },
			{ .name = "Added with the first ending, LF", .bytes = "[A]\nx=1\r\n", .section = "A", .key = "new", .value = "2", .result = IniWriteResult::AddedKey, .expected = "[A]\nx=1\r\nnew=2\n" },
			{ .name = "Added behind a mark", .bytes = "\xEF\xBB\xBF[A]\r\nx=1\r\n", .section = "A", .key = "new", .value = "2", .result = IniWriteResult::AddedKey, .expected = "\xEF\xBB\xBF[A]\r\nx=1\r\nnew=2\r\n" },

			// A missing section is appended after one blank line, never two. Behind a mark alone
			// the blank line keeps the header off line 1, where the mark would hide it from the
			// game and GetPrivateProfile (existing-mods.md 4 and 5).
			{ .name = "Section added to no bytes", .bytes = "", .section = "Sec", .key = "Key", .value = "new", .result = IniWriteResult::AddedSection, .expected = "[Sec]\nKey=new\n" },
			{ .name = "Section added behind a mark alone", .bytes = "\xEF\xBB\xBF", .section = "Sec", .key = "Key", .value = "new", .result = IniWriteResult::AddedSection, .expected = "\xEF\xBB\xBF\n[Sec]\nKey=new\n" },
			{ .name = "Section added behind a mark and a blank line", .bytes = "\xEF\xBB\xBF\r\n", .section = "Sec", .key = "Key", .value = "new", .result = IniWriteResult::AddedSection, .expected = "\xEF\xBB\xBF\r\n[Sec]\r\nKey=new\r\n" },
			{ .name = "Section added after a final newline", .bytes = "[A]\nx=1\n", .section = "Sec", .key = "Key", .value = "new", .result = IniWriteResult::AddedSection, .expected = "[A]\nx=1\n\n[Sec]\nKey=new\n" },
			{ .name = "Section added after a blank line", .bytes = "[A]\nx=1\n\n", .section = "Sec", .key = "Key", .value = "new", .result = IniWriteResult::AddedSection, .expected = "[A]\nx=1\n\n[Sec]\nKey=new\n" },
			{ .name = "Section added after a last line without an ending", .bytes = "[A]\nx=1", .section = "Sec", .key = "Key", .value = "new", .result = IniWriteResult::AddedSection, .expected = "[A]\nx=1\n\n[Sec]\nKey=new\n" },
			{ .name = "Section added after a blank last line without an ending", .bytes = "[A]\n ", .section = "Sec", .key = "Key", .value = "new", .result = IniWriteResult::AddedSection, .expected = "[A]\n \n[Sec]\nKey=new\n" },
			{ .name = "Section added, CRLF", .bytes = "[A]\r\nx=1\r\n", .section = "Sec", .key = "Key", .value = "new", .result = IniWriteResult::AddedSection, .expected = "[A]\r\nx=1\r\n\r\n[Sec]\r\nKey=new\r\n" },
			{ .name = "Section added to a comment alone", .bytes = "; note", .section = "Sec", .key = "Key", .value = "new", .result = IniWriteResult::AddedSection, .expected = "; note\n\n[Sec]\nKey=new\n" },
			{ .name = "Section added after keys before any header", .bytes = "Key=a\n", .section = "Sec", .key = "Key", .value = "new", .result = IniWriteResult::AddedSection, .expected = "Key=a\n\n[Sec]\nKey=new\n" },
			{ .name = "Section added with case beside one in another case", .bytes = "[sec]\nKey=a\n", .section = "Sec", .key = "Key", .value = "new", .options = WITH_CASE_OPTIONS, .result = IniWriteResult::AddedSection, .expected = "[sec]\nKey=a\n\n[Sec]\nKey=new\n" },
		};

		// Writes refused, each changing nothing (6.2 rules 6 to 8)
		constexpr RefusalCase REFUSAL_CASES[] = {
			// A value no reader would read back as written
			{ .name = "Refused, a value with an LF", .bytes = PLAIN_FILE, .section = "Sec", .key = "Key", .value = "a\nb" },
			{ .name = "Refused, a value with a CR", .bytes = PLAIN_FILE, .section = "Sec", .key = "Key", .value = "a\rb" },
			{ .name = "Refused, a value with a NUL", .bytes = PLAIN_FILE, .section = "Sec", .key = "Key", .value = "a\0b"sv },
			{ .name = "Refused, a value starting with a space", .bytes = PLAIN_FILE, .section = "Sec", .key = "Key", .value = " a" },
			{ .name = "Refused, a value ending with a space", .bytes = PLAIN_FILE, .section = "Sec", .key = "Key", .value = "a " },
			{ .name = "Refused, a value starting with a tab", .bytes = PLAIN_FILE, .section = "Sec", .key = "Key", .value = "\ta" },
			{ .name = "Refused, a value ending with a tab", .bytes = PLAIN_FILE, .section = "Sec", .key = "Key", .value = "a\t" },
			{ .name = "Refused under Keep, a value with ';'", .bytes = PLAIN_FILE, .section = "Sec", .key = "Key", .value = "a;b", .options = KEEP_OPTIONS },
			{ .name = "Refused under Keep, a value with '#'", .bytes = PLAIN_FILE, .section = "Sec", .key = "Key", .value = "a#b", .options = KEEP_OPTIONS },

			// Names that would not read back, or as another kind of line
			{ .name = "Refused, an empty section", .bytes = PLAIN_FILE, .section = "", .key = "Key", .value = "a" },
			{ .name = "Refused, an empty key", .bytes = PLAIN_FILE, .section = "Sec", .key = "", .value = "a" },
			{ .name = "Refused, a section with ']'", .bytes = PLAIN_FILE, .section = "S]ec", .key = "Key", .value = "a" },
			{ .name = "Refused, a section with a CR", .bytes = PLAIN_FILE, .section = "S\rec", .key = "Key", .value = "a" },
			{ .name = "Refused, a section with an LF", .bytes = PLAIN_FILE, .section = "S\nec", .key = "Key", .value = "a" },
			{ .name = "Refused, a section with a NUL", .bytes = PLAIN_FILE, .section = "S\0ec"sv, .key = "Key", .value = "a" },
			{ .name = "Refused, a section starting with a space", .bytes = PLAIN_FILE, .section = " Sec", .key = "Key", .value = "a" },
			{ .name = "Refused, a section ending with a space", .bytes = PLAIN_FILE, .section = "Sec ", .key = "Key", .value = "a" },
			{ .name = "Refused, a key with '='", .bytes = PLAIN_FILE, .section = "Sec", .key = "K=ey", .value = "a" },
			{ .name = "Refused, a key with a CR", .bytes = PLAIN_FILE, .section = "Sec", .key = "K\rey", .value = "a" },
			{ .name = "Refused, a key with an LF", .bytes = PLAIN_FILE, .section = "Sec", .key = "K\ney", .value = "a" },
			{ .name = "Refused, a key starting with ';'", .bytes = PLAIN_FILE, .section = "Sec", .key = ";Key", .value = "a" },
			{ .name = "Refused, a key starting with '#'", .bytes = PLAIN_FILE, .section = "Sec", .key = "#Key", .value = "a" },
			{ .name = "Refused, a key starting with '['", .bytes = PLAIN_FILE, .section = "Sec", .key = "[Key", .value = "a" },
			{ .name = "Refused, a key starting with a tab", .bytes = PLAIN_FILE, .section = "Sec", .key = "\tKey", .value = "a" },
			{ .name = "Refused, a key ending with a tab", .bytes = PLAIN_FILE, .section = "Sec", .key = "Key\t", .value = "a" },
			{ .name = "Refused, text before the lookup", .bytes = "[ Sec ]\nKey=a\n", .section = "Sec", .key = "Key", .value = " a" },

			// Lookups that make the row read-only
			{ .name = "Refused, spaces inside the brackets", .bytes = "[ Sec ]\nKey=a\n", .section = "Sec", .key = "Key", .value = "new", .result = IniWriteResult::RefusedUnusualHeader },
			{ .name = "Refused, text after the bracket", .bytes = "[Sec] ; note\nKey=a\n", .section = "Sec", .key = "Key", .value = "new", .result = IniWriteResult::RefusedUnusualHeader },
			{ .name = "Refused, a duplicate section", .bytes = "[Sec]\nKey=a\n[Sec]\nKey=b\n", .section = "Sec", .key = "Key", .value = "new", .result = IniWriteResult::RefusedDuplicateSection },
			{ .name = "Refused, a duplicate key", .bytes = "[Sec]\nKey=a\nkey=b\n", .section = "Sec", .key = "Key", .value = "new", .result = IniWriteResult::RefusedDuplicateKey },

			// AddKey=no
			{ .name = "Refused, a missing key without AddKey", .bytes = "[Sec]\nOther=1\n", .section = "Sec", .key = "Key", .value = "new", .options = NO_ADDED_KEY_OPTIONS, .result = IniWriteResult::RefusedMissingKey },
			{ .name = "Refused, a missing section without AddKey", .bytes = "[A]\nx=1", .section = "Sec", .key = "Key", .value = "new", .options = NO_ADDED_KEY_OPTIONS, .result = IniWriteResult::RefusedMissingKey },

			// A read-only lookup is named before AddKey=no is, so the page shows why the row
			// cannot be written at all rather than only that keys are not added
			{ .name = "Refused, an unusual header without AddKey", .bytes = "[ Sec ]\nKey=a\n", .section = "Sec", .key = "Key", .value = "new", .options = NO_ADDED_KEY_OPTIONS, .result = IniWriteResult::RefusedUnusualHeader },
			{ .name = "Refused, a duplicate section without AddKey", .bytes = "[Sec]\n[Sec]\nKey=b\n", .section = "Sec", .key = "Key", .value = "new", .options = NO_ADDED_KEY_OPTIONS, .result = IniWriteResult::RefusedDuplicateSection },
			{ .name = "Refused, a duplicate key without AddKey", .bytes = "[Sec]\nKey=a\nkey=b\n", .section = "Sec", .key = "Key", .value = "new", .options = NO_ADDED_KEY_OPTIONS, .result = IniWriteResult::RefusedDuplicateKey },
		};

		/*
		 * The research's eighteen made-up files (external-files/phase3-research/work/ini_test.py,
		 * tests 0 to 17), each written once with the default options, and the bytes this editor
		 * must leave. Each comment compares them with what WritePrivateProfileStringW left in
		 * work/ini-test/tNN.ini, and says why they differ where they do.
		 */
		constexpr WriteCase RESEARCH_CASES[] = {
			// t00. WritePrivateProfileString wrote "Key =new", dropping the space after '=';
			// this editor keeps every byte before the value (rule 7). The LF endings stay in
			// both.
			{ .name = "t00 LF, comments, spaces around '='", .bytes = "; c1\n[Admin]\n; c2\nEnabled=true\n[Sec]\n; about\nKey = old\nOther=1\n", .section = "Sec", .key = "Key", .value = "new", .result = IniWriteResult::Changed, .expected = "; c1\n[Admin]\n; c2\nEnabled=true\n[Sec]\n; about\nKey = new\nOther=1\n", .replacedText = "old" },

			// t01. WritePrivateProfileString added a CRLF after the last line; this editor
			// leaves a missing final newline missing when it appends nothing (rule 3).
			{ .name = "t01 No final newline, last key", .bytes = "; c1\r\n[Sec]\r\n; about\r\nKey=old", .section = "Sec", .key = "Key", .value = "new", .result = IniWriteResult::Changed, .expected = "; c1\r\n[Sec]\r\n; about\r\nKey=new", .replacedText = "old" },

			// t02. The same bytes: an appended line needs the last one ended, and both take the
			// file's CRLF.
			{ .name = "t02 No final newline, new key", .bytes = "[Sec]\r\nOther=1", .section = "Sec", .key = "Key", .value = "new", .result = IniWriteResult::AddedKey, .expected = "[Sec]\r\nOther=1\r\nKey=new\r\n" },

			// t03. WritePrivateProfileString put [Admin] right under Other=1; this editor sets a
			// new section off with a blank line (rule 8).
			{ .name = "t03 No final newline, new section", .bytes = "[Sec]\r\nOther=1", .section = "Admin", .key = "Enabled", .value = "false", .result = IniWriteResult::AddedSection, .expected = "[Sec]\r\nOther=1\r\n\r\n[Admin]\r\nEnabled=false\r\n" },

			// t04. The same bytes: names ignore case, and the key keeps its own spelling.
			{ .name = "t04 Key in another case", .bytes = "[sec]\r\nkEy=old\r\n", .section = "Sec", .key = "Key", .value = "new", .result = IniWriteResult::Changed, .expected = "[sec]\r\nkEy=new\r\n", .replacedText = "old" },

			// t05. WritePrivateProfileString changed the first Key; this editor refuses, as
			// readers disagree on which of two counts (rule 6: mINI reads the last).
			{ .name = "t05 Duplicate key", .bytes = "[Sec]\r\nKey=a\r\nKey=b\r\n", .section = "Sec", .key = "Key", .value = "new", .result = IniWriteResult::RefusedDuplicateKey, .expected = "[Sec]\r\nKey=a\r\nKey=b\r\n" },

			// t06. WritePrivateProfileString changed the first section's Key; this editor
			// refuses for the same reason (rule 6).
			{ .name = "t06 Duplicate section", .bytes = "[Sec]\r\nKey=a\r\n[X]\r\na=1\r\n[Sec]\r\nKey=b\r\n", .section = "Sec", .key = "Key", .value = "new", .result = IniWriteResult::RefusedDuplicateSection, .expected = "[Sec]\r\nKey=a\r\n[X]\r\na=1\r\n[Sec]\r\nKey=b\r\n" },

			// t07. The same bytes under Drop, the default: that row's reader reads the comment
			// as part of the value, so it goes. Under Keep it would stay (the case after this
			// table).
			{ .name = "t07 Comment after the value", .bytes = "[Sec]\r\nKey=a ; note\r\n", .section = "Sec", .key = "Key", .value = "new", .result = IniWriteResult::Changed, .expected = "[Sec]\r\nKey=new\r\n", .replacedText = "a ; note" },

			// t08. WritePrivateProfileString appended "MaxFPS=60\r\n" after Use=1, a CRLF in an
			// LF file; this editor puts the key right under its commented-out line, with the
			// file's LF (rules 3 and 8).
			{ .name = "t08 Commented-out key", .bytes = "[scvk]\n; text\n;MaxFPS=0\n\n; next\nUse=1\n\n[B]\nz=1\n", .section = "scvk", .key = "MaxFPS", .value = "60", .result = IniWriteResult::AddedKey, .expected = "[scvk]\n; text\n;MaxFPS=0\nMaxFPS=60\n\n; next\nUse=1\n\n[B]\nz=1\n" },

			// t09. The same bytes: the comment block above [B], with a blank line above it,
			// belongs to [B], so the key goes after x=1, where WritePrivateProfileString also
			// put it (it passes back over blank lines only).
			{ .name = "t09 New key, blank line before the next section", .bytes = "[A]\r\nx=1\r\n\r\n; about B\r\n[B]\r\ny=1\r\n", .section = "A", .key = "new", .value = "2", .result = IniWriteResult::AddedKey, .expected = "[A]\r\nx=1\r\nnew=2\r\n\r\n; about B\r\n[B]\r\ny=1\r\n" },

			// t10. WritePrivateProfileString did not see [Sec] behind the mark and appended a
			// second [Sec]; this editor keeps the mark apart from the first line and edits in
			// place (rule 2). FindQuirks reports the mark for the page's warning.
			{ .name = "t10 Mark, section on the first line", .bytes = "\xEF\xBB\xBF[Sec]\r\nKey=a\r\n", .section = "Sec", .key = "Key", .value = "new", .result = IniWriteResult::Changed, .expected = "\xEF\xBB\xBF[Sec]\r\nKey=new\r\n", .replacedText = "a" },

			// t11. The same bytes: a mark before a comment hides nothing.
			{ .name = "t11 Mark, comment on the first line", .bytes = "\xEF\xBB\xBF; c\r\n[Sec]\r\nKey=a\r\n", .section = "Sec", .key = "Key", .value = "new", .result = IniWriteResult::Changed, .expected = "\xEF\xBB\xBF; c\r\n[Sec]\r\nKey=new\r\n", .replacedText = "a" },

			// t12. The same bytes: UTF-8 in a comment is left alone.
			{ .name = "t12 UTF-8 comment without a mark", .bytes = "[Sec]\r\n; \xC3\xBC" "ber \xE4\xB8\xAD\r\nKey=a\r\n", .section = "Sec", .key = "Key", .value = "new", .result = IniWriteResult::Changed, .expected = "[Sec]\r\n; \xC3\xBC" "ber \xE4\xB8\xAD\r\nKey=new\r\n", .replacedText = "a" },

			// t13. The same bytes: a '#' line is a comment.
			{ .name = "t13 '#' comment without '='", .bytes = "[Sec]\r\n# note\r\nKey=a\r\n", .section = "Sec", .key = "Key", .value = "new", .result = IniWriteResult::Changed, .expected = "[Sec]\r\n# note\r\nKey=new\r\n", .replacedText = "a" },

			// t14. The same bytes: a '#' line is a comment even with '=' in it, so it is no
			// second Key.
			{ .name = "t14 '#' comment with '='", .bytes = "[Sec]\r\n# Key=z\r\nKey=a\r\n", .section = "Sec", .key = "Key", .value = "new", .result = IniWriteResult::Changed, .expected = "[Sec]\r\n# Key=z\r\nKey=new\r\n", .replacedText = "a" },

			// t15. WritePrivateProfileString trims inside the brackets and wrote Key=new; this
			// editor refuses, as DoE's reader would not see "[ Sec ]" at all (rule 5).
			{ .name = "t15 Spaces inside the header", .bytes = "[ Sec ]\r\nKey=a\r\n", .section = "Sec", .key = "Key", .value = "new", .result = IniWriteResult::RefusedUnusualHeader, .expected = "[ Sec ]\r\nKey=a\r\n" },

			// t16. The same bytes: the indentation stays.
			{ .name = "t16 Indented key", .bytes = "[Sec]\r\n\t Key=a\r\n", .section = "Sec", .key = "Key", .value = "new", .result = IniWriteResult::Changed, .expected = "[Sec]\r\n\t Key=new\r\n", .replacedText = "a" },

			// t17. The same bytes: the quotes were part of the value, and a value with an
			// inner space is written as it is.
			{ .name = "t17 Quoted old value", .bytes = "[Sec]\r\nKey=\"a b\"\r\n", .section = "Sec", .key = "Key", .value = "c d", .result = IniWriteResult::Changed, .expected = "[Sec]\r\nKey=c d\r\n", .replacedText = "\"a b\"" },

			// t07 again under Keep, which WritePrivateProfileString has no way to do: the
			// comment stays, one space after the value
			{ .name = "t07 Comment after the value, under Keep", .bytes = "[Sec]\r\nKey=a ; note\r\n", .section = "Sec", .key = "Key", .value = "new", .options = KEEP_OPTIONS, .result = IniWriteResult::Changed, .expected = "[Sec]\r\nKey=new ; note\r\n", .replacedText = "a ; note" },
		};

		// The game's own reading of [Admin] Enabled, every row of existing-mods.md 4's table
		// and the edges around it
		constexpr GameCase GAME_CASES[] = {
			// No file, no section or no key all load
			{ .name = "No bytes", .bytes = "", .isEnabled = true },
			{ .name = "No [Admin]", .bytes = "[Other]\nEnabled=false\n", .isEnabled = true },
			{ .name = "No Enabled", .bytes = "[Admin]\nOther=false\n", .isEnabled = true },

			// Off only for false in any case or exactly 0
			{ .name = "false", .bytes = "[Admin]\nEnabled=false\n", .isEnabled = false },
			{ .name = "true", .bytes = "[Admin]\nEnabled=true\n", .isEnabled = true },
			{ .name = "FaLsE", .bytes = "[Admin]\nEnabled=FaLsE\n", .isEnabled = false },
			{ .name = "0", .bytes = "[Admin]\nEnabled=0\n", .isEnabled = false },
			{ .name = "1", .bytes = "[Admin]\nEnabled=1\n", .isEnabled = true },
			{ .name = "00", .bytes = "[Admin]\nEnabled=00\n", .isEnabled = true },
			{ .name = "-0", .bytes = "[Admin]\nEnabled=-0\n", .isEnabled = true },
			{ .name = "no", .bytes = "[Admin]\nEnabled=no\n", .isEnabled = true },
			{ .name = "off", .bytes = "[Admin]\nEnabled=off\n", .isEnabled = true },
			{ .name = "An empty value", .bytes = "[Admin]\nEnabled=\n", .isEnabled = true },

			// Section and key names in any case
			{ .name = "Names in upper case", .bytes = "[ADMIN]\nENABLED=FALSE\n", .isEnabled = false },
			{ .name = "Names in mixed case", .bytes = "[aDmIn]\neNaBlEd=False\n", .isEnabled = false },

			// "[ Admin ]" with spaces inside: not found
			{ .name = "Spaces inside the brackets", .bytes = "[ Admin ]\nEnabled=false\n", .isEnabled = true },

			// Text after ']': ignored
			{ .name = "Text after the bracket", .bytes = "[Admin] ; note\nEnabled=false\n", .isEnabled = false },

			// Spaces and tabs around key, '=' and value: trimmed
			{ .name = "Spaces and tabs around key, '=' and value", .bytes = "[Admin]\n \tEnabled \t= \tfalse \t\n", .isEnabled = false },

			// Comment lines: ';' only. A '#' line is harmless unless it looks like a key, and
			// "#Enabled" is a key of another name
			{ .name = "A ';' comment", .bytes = "[Admin]\n;Enabled=false\n", .isEnabled = true },
			{ .name = "A '#' line without '='", .bytes = "[Admin]\n# note\nEnabled=false\n", .isEnabled = false },
			{ .name = "A '#' line with '='", .bytes = "[Admin]\n#Enabled=false\n", .isEnabled = true },

			// "Enabled=false ; off for now": the value is the whole text, so the DLL loads
			{ .name = "A comment after the value", .bytes = "[Admin]\nEnabled=false ; off for now\n", .isEnabled = true },

			// Enabled="false": quotes kept, so the DLL loads
			{ .name = "A quoted value", .bytes = "[Admin]\nEnabled=\"false\"\n", .isEnabled = true },

			// Duplicate section or key: the first wins, and a section ends at the next header
			{ .name = "First key wins, true first", .bytes = "[Admin]\nEnabled=true\nEnabled=false\n", .isEnabled = true },
			{ .name = "First key wins, false first", .bytes = "[Admin]\nEnabled=false\nEnabled=true\n", .isEnabled = false },
			{ .name = "First section wins", .bytes = "[Admin]\nEnabled=true\n[Admin]\nEnabled=false\n", .isEnabled = true },
			{ .name = "First section wins without the key", .bytes = "[Admin]\nx=1\n[Admin]\nEnabled=false\n", .isEnabled = true },
			{ .name = "The section ends at the next header", .bytes = "[Admin]\n[Other]\nEnabled=false\n", .isEnabled = true },
			{ .name = "Any header ends it", .bytes = "[Admin]\n[ Other ] x\nEnabled=false\n", .isEnabled = true },
			{ .name = "Keys before [Admin] do not count", .bytes = "Enabled=false\n[Admin]\nEnabled=true\n", .isEnabled = true },

			// LF and CRLF both; one CR before the LF is the ending, a second is in the value
			{ .name = "CRLF", .bytes = "[Admin]\r\nEnabled=false\r\n", .isEnabled = false },
			{ .name = "No final newline", .bytes = "[Admin]\nEnabled=false", .isEnabled = false },
			{ .name = "CRLF cut after the CR", .bytes = "[Admin]\r\nEnabled=false\r", .isEnabled = false },
			{ .name = "Two CRs before the LF", .bytes = "[Admin]\nEnabled=false\r\r\n", .isEnabled = true },

			// A mark is harmless before a comment line; before [Admin] on line 1 it hides it
			{ .name = "A mark before a comment", .bytes = "\xEF\xBB\xBF; c\n[Admin]\nEnabled=false\n", .isEnabled = false },
			{ .name = "A mark before [Admin]", .bytes = "\xEF\xBB\xBF[Admin]\nEnabled=false\n", .isEnabled = true },

			// The assumption: lines are read after their leading spaces and tabs
			{ .name = "An indented header and key", .bytes = "  [Admin]\n\tEnabled=false\n", .isEnabled = false },
			{ .name = "An indented comment", .bytes = "[Admin]\n  ;Enabled=false\n", .isEnabled = true },

			// A '[' without ']' is no header, and its name is no Enabled
			{ .name = "A '[' line without ']'", .bytes = "[Admin]\n[Enabled=false\n", .isEnabled = true },
			{ .name = "A space inside the key", .bytes = "[Admin]\nEn abled=false\n", .isEnabled = true },
			{ .name = "UTF-16", .bytes = "\xFF\xFE[\0A\0d\0m\0i\0n\0]\0\n\0"sv, .isEnabled = true },
		};

		// UTF-8 checked, and shown with '?' for each byte that starts no valid sequence
		constexpr Utf8Case UTF8_CASES[] = {
			{ .name = "No bytes", .bytes = "", .isValid = true, .shown = "" },
			{ .name = "ASCII", .bytes = "abc", .isValid = true, .shown = "abc" },
			{ .name = "Two bytes", .bytes = "\xC3\xBC", .isValid = true, .shown = "\xC3\xBC" },
			{ .name = "Three bytes", .bytes = "\xE4\xB8\xAD", .isValid = true, .shown = "\xE4\xB8\xAD" },
			{ .name = "Four bytes", .bytes = "\xF0\x9F\x98\x80", .isValid = true, .shown = "\xF0\x9F\x98\x80" },
			{ .name = "The smallest of three bytes", .bytes = "\xE0\xA0\x80", .isValid = true, .shown = "\xE0\xA0\x80" },
			{ .name = "The smallest of four bytes", .bytes = "\xF0\x90\x80\x80", .isValid = true, .shown = "\xF0\x90\x80\x80" },
			{ .name = "The last code point", .bytes = "\xF4\x8F\xBF\xBF", .isValid = true, .shown = "\xF4\x8F\xBF\xBF" },
			{ .name = "The byte order mark", .bytes = "\xEF\xBB\xBF", .isValid = true, .shown = "\xEF\xBB\xBF" },
			{ .name = "The last before the surrogates", .bytes = "\xED\x9F\xBF", .isValid = true, .shown = "\xED\x9F\xBF" },
			{ .name = "The first after the surrogates", .bytes = "\xEE\x80\x80", .isValid = true, .shown = "\xEE\x80\x80" },
			{ .name = "A stray continuation byte", .bytes = "a\x80" "b", .isValid = false, .shown = "a?b" },
			{ .name = "Two bytes cut short", .bytes = "\xC3", .isValid = false, .shown = "?" },
			{ .name = "Three bytes cut short", .bytes = "\xE4\xB8", .isValid = false, .shown = "??" },
			{ .name = "Four bytes cut short", .bytes = "\xF0\x9F\x98", .isValid = false, .shown = "???" },
			{ .name = "A bad continuation byte", .bytes = "\xC3(", .isValid = false, .shown = "?(" },
			{ .name = "Overlong, two bytes", .bytes = "\xC0\x80", .isValid = false, .shown = "??" },
			{ .name = "Overlong, C1", .bytes = "\xC1\xBF", .isValid = false, .shown = "??" },
			{ .name = "Overlong, three bytes", .bytes = "\xE0\x80\x80", .isValid = false, .shown = "???" },
			{ .name = "Overlong, three bytes at the edge", .bytes = "\xE0\x9F\xBF", .isValid = false, .shown = "???" },
			{ .name = "Overlong, four bytes", .bytes = "\xF0\x8F\xBF\xBF", .isValid = false, .shown = "????" },
			{ .name = "The first surrogate", .bytes = "\xED\xA0\x80", .isValid = false, .shown = "???" },
			{ .name = "The last surrogate", .bytes = "\xED\xBF\xBF", .isValid = false, .shown = "???" },
			{ .name = "Past U+10FFFF", .bytes = "\xF4\x90\x80\x80", .isValid = false, .shown = "????" },
			{ .name = "F5", .bytes = "\xF5\x80\x80\x80", .isValid = false, .shown = "????" },
			{ .name = "FF", .bytes = "\xFF", .isValid = false, .shown = "?" },
			{ .name = "Latin-1 text", .bytes = "\xFC" "ber", .isValid = false, .shown = "?ber" },
			{ .name = "A bad byte before valid text", .bytes = "\xFF\xC3\xBC" "a", .isValid = false, .shown = "?\xC3\xBC" "a" },
			{ .name = "A valid sequence after a cut one", .bytes = "\xE4\xB8\xC3\xBC", .isValid = false, .shown = "??\xC3\xBC" },
		};
	}

	//// Private Functions

	namespace
	{
		/** Loads bytes that must load, counting that as a check. */
		IniDocument LoadDocument(TestRun& run, std::string_view bytes)
		{
			IniDocument document;
			IniRefusal refusal = IniRefusal::None;
			CHECK(run, document.Load(bytes, refusal));
			return document;
		}

		/**
		 * Each line as its text and its ending in angle brackets, then '|', so a split
		 * shows as text.
		 */
		std::string DescribeLines(IniDocument const& document)
		{
			std::string description;
			for (size_t index = 0; index < document.CountLines(); ++index)
			{
				IniLine const& line = document.GetLine(index);
				description.append(line.text);
				description.append("<");
				description.append(line.ending);
				description.append(">|");
			}

			return description;
		}

		/** Line numbers joined with ',', so a list compares as text. */
		std::string DescribeIndices(std::vector<size_t> const& indices)
		{
			std::string description;
			for (size_t const index : indices)
			{
				if (!description.empty())
				{
					description.push_back(',');
				}

				description.append(std::to_string(index));
			}

			return description;
		}

		/** Whether a write result changed the document. */
		bool IsWritten(IniWriteResult result)
		{
			return result == IniWriteResult::Changed || result == IniWriteResult::AddedKey || result == IniWriteResult::AddedSection;
		}

		/**
		 * Runs one write: the result and the bytes it leaves, and for a write also that the
		 * edit is faithful, that the value reads back as the row's reader reads it, and that
		 * the line is marked as edited or added.
		 */
		void RunWriteCase(TestRun& run, WriteCase const& writeCase)
		{
			run.BeginCase(writeCase.name);
			IniDocument const loaded = LoadDocument(run, writeCase.bytes);
			IniDocument edited = loaded;
			IniWrite const write = edited.WriteValue(writeCase.section, writeCase.key, writeCase.value, writeCase.options);
			CHECK_EQUAL(run, write.result, writeCase.result);
			CHECK_EQUAL(run, edited.Save(), writeCase.expected);
			CHECK_EQUAL(run, write.replacedText, writeCase.replacedText);
			if (!IsWritten(writeCase.result))
			{
				CHECK_EQUAL(run, edited.Save(), writeCase.bytes);
				return;
			}

			CHECK(run, IsFaithfulEdit(loaded, edited));

			IniKeyLookup const lookup = edited.FindKey(writeCase.section, writeCase.key, writeCase.options.match);
			CHECK_EQUAL(run, lookup.state, IniKeyState::Found);
			CHECK_EQUAL(run, lookup.line, write.line);
			CHECK_EQUAL(run, ReadAsMod(lookup.value, writeCase.options.comments), writeCase.value);
			if (!CHECK(run, write.line < edited.CountLines()))
			{
				return;
			}

			// A changed line keeps its place and ending; an added one is new, with the file's
			// own ending
			IniLine const& line = edited.GetLine(write.line);
			CHECK_EQUAL(run, line.kind, IniLineKind::Key);
			if (writeCase.result == IniWriteResult::Changed)
			{
				CHECK(run, line.isValueEdited);
				CHECK_EQUAL(run, line.loadedIndex, write.line);
				return;
			}

			CHECK(run, !line.isValueEdited);
			CHECK_EQUAL(run, line.loadedIndex, NEW_LINE);
			CHECK_EQUAL(run, line.ending, loaded.GetNewLine());
		}

		/** Runs one refused write, which must leave every byte as it was. */
		void RunRefusalCase(TestRun& run, RefusalCase const& refusal)
		{
			run.BeginCase(refusal.name);
			IniDocument document = LoadDocument(run, refusal.bytes);
			IniWrite const write = document.WriteValue(refusal.section, refusal.key, refusal.value, refusal.options);
			CHECK_EQUAL(run, write.result, refusal.result);
			CHECK_EQUAL(run, document.Save(), refusal.bytes);
			CHECK(run, write.replacedText.empty());
		}

		/** Loading: the refusals of rule 1, and what a load gives back. */
		void TestLoading(TestRun& run)
		{
			IniDocument document;
			IniRefusal refusal = IniRefusal::None;

			run.BeginCase("Load: at most 1 MiB");
			std::string bytes(MAXIMUM_INI_BYTES, 'a');
			CHECK(run, document.Load(bytes, refusal));
			CHECK_EQUAL(run, refusal, IniRefusal::None);
			bytes.push_back('a');
			CHECK(run, !document.Load(bytes, refusal));
			CHECK_EQUAL(run, refusal, IniRefusal::TooLarge);

			run.BeginCase("Load: the size is checked before the encoding");
			bytes.replace(0, 2, "\xFF\xFE");
			CHECK(run, !document.Load(bytes, refusal));
			CHECK_EQUAL(run, refusal, IniRefusal::TooLarge);

			run.BeginCase("Load: UTF-16 marks");
			CHECK(run, !document.Load("\xFF\xFE[\0S\0]\0"sv, refusal));
			CHECK_EQUAL(run, refusal, IniRefusal::Utf16);
			CHECK(run, !document.Load("\xFE\xFF\0[\0S\0]"sv, refusal));
			CHECK_EQUAL(run, refusal, IniRefusal::Utf16);
			CHECK(run, !document.Load("\xFF\xFE", refusal));
			CHECK_EQUAL(run, refusal, IniRefusal::Utf16);

			run.BeginCase("Load: any NUL byte");
			CHECK(run, !document.Load("[Sec]\nKey=a\0b\n"sv, refusal));
			CHECK_EQUAL(run, refusal, IniRefusal::Utf16);
			CHECK(run, !document.Load("\0"sv, refusal));
			CHECK_EQUAL(run, refusal, IniRefusal::Utf16);
			CHECK(run, !document.Load("\xEF\xBB\xBF" "a\0"sv, refusal));
			CHECK_EQUAL(run, refusal, IniRefusal::Utf16);

			run.BeginCase("Load: a refusal leaves an empty document");
			CHECK(run, document.Load("\xEF\xBB\xBF[Sec]\r\nKey=a\r\n", refusal));
			CHECK(run, !document.Load("\0"sv, refusal));
			CHECK_EQUAL(run, document.CountLines(), 0);
			CHECK_EQUAL(run, document.Save(), "");
			CHECK(run, !document.HasByteOrderMark());
			CHECK_EQUAL(run, document.GetNewLine(), "\n");

			run.BeginCase("Load: success sets no refusal");
			refusal = IniRefusal::TooLarge;
			CHECK(run, document.Load("[Sec]\n", refusal));
			CHECK_EQUAL(run, refusal, IniRefusal::None);

			run.BeginCase("Load: a second load replaces the first");
			CHECK(run, document.Load("\xEF\xBB\xBF" "a\r\nb\r\nc\r\n", refusal));
			CHECK(run, document.Load("x", refusal));
			CHECK_EQUAL(run, document.CountLines(), 1);
			CHECK(run, !document.HasByteOrderMark());
			CHECK_EQUAL(run, document.GetNewLine(), "\n");
			CHECK_EQUAL(run, document.Save(), "x");

			run.BeginCase("Load: invalid UTF-8 loads");
			CHECK(run, document.Load("[Sec]\n; \xFC" "ber\nKey=\xFF\n", refusal));
			CHECK_EQUAL(run, document.FindKey("Sec", "Key", NameMatch::IgnoringCase).value, "\xFF");
		}

		/** Line endings, the mark, and Save giving back what was loaded (rules 2 and 3). */
		void TestEndings(TestRun& run)
		{
			for (EndingCase const& endingCase : ENDING_CASES)
			{
				std::string name = "Endings: ";
				name.append(endingCase.name);
				run.BeginCase(name);

				IniDocument const document = LoadDocument(run, endingCase.bytes);
				CHECK_EQUAL(run, DescribeLines(document), endingCase.lines);
				CHECK_EQUAL(run, document.GetNewLine(), endingCase.newLine);
				CHECK_EQUAL(run, document.HasByteOrderMark(), endingCase.hasByteOrderMark);
				CHECK_EQUAL(run, document.Save(), endingCase.bytes);
				for (size_t index = 0; index < document.CountLines(); ++index)
				{
					CHECK_EQUAL(run, document.GetLine(index).loadedIndex, index);
					CHECK(run, !document.GetLine(index).isValueEdited);
				}
			}

			// Bytes of every kind come back untouched, the ones the editor cannot make sense of
			// included
			constexpr std::string_view UNTOUCHED[] = {
				"[Sec]\r\n; c\r\n\tKey = a ; b \r\n\r\n",
				"\x80\xFF\n\xC3",
				"\xEF\xBB\xBF\xEF\xBB\xBF[a]",
				"  \t\n\t",
				"[ Sec ]\n=x\n[bad\n# c\n",
				"\r\r\n\r",
				"[A]\nx=1\n[A]\nx=2\nx=3",
			};

			run.BeginCase("Save gives back the bytes loaded");
			for (std::string_view const bytes : UNTOUCHED)
			{
				CHECK_EQUAL(run, LoadDocument(run, bytes).Save(), bytes);
			}
		}

		/** What each line is (rule 5). */
		void TestClassification(TestRun& run)
		{
			for (LineCase const& lineCase : LINE_CASES)
			{
				std::string name = "Classify: ";
				name.append(ShowBytes(lineCase.text));
				run.BeginCase(name);

				std::string bytes(lineCase.text);
				bytes.push_back('\n');
				IniDocument const document = LoadDocument(run, bytes);
				if (!CHECK_EQUAL(run, document.CountLines(), 1))
				{
					continue;
				}

				IniLine const& line = document.GetLine(0);
				CHECK_EQUAL(run, line.text, lineCase.text);
				CHECK_EQUAL(run, line.ending, "\n");
				CHECK_EQUAL(run, line.kind, lineCase.kind);
				CHECK_EQUAL(run, line.sectionName, lineCase.sectionName);
				CHECK_EQUAL(run, line.hasTextAfterBracket, lineCase.hasTextAfterBracket);
				CHECK_EQUAL(run, line.keyName, lineCase.keyName);
				CHECK_EQUAL(run, line.valueStart, lineCase.valueStart);
				CHECK_EQUAL(run, line.valueEnd, lineCase.valueEnd);
				CHECK_EQUAL(run, line.loadedIndex, 0);
				CHECK(run, !line.isValueEdited);
			}
		}

		/** Looking keys up (rules 5 and 6). */
		void TestLookups(TestRun& run)
		{
			for (LookupCase const& lookupCase : LOOKUP_CASES)
			{
				std::string name = "FindKey: ";
				name.append(lookupCase.name);
				run.BeginCase(name);

				IniKeyLookup const lookup = LoadDocument(run, lookupCase.bytes).FindKey(lookupCase.section, lookupCase.key, lookupCase.match);
				CHECK_EQUAL(run, lookup.state, lookupCase.state);
				CHECK_EQUAL(run, lookup.hasValue, lookupCase.hasValue);
				CHECK_EQUAL(run, lookup.value, lookupCase.value);
				CHECK_EQUAL(run, lookup.line, lookupCase.line);
			}
		}

		/** What the page reports about a file as a whole. */
		void TestQuirks(TestRun& run)
		{
			run.BeginCase("FindQuirks: none");
			IniQuirks quirks = LoadDocument(run, "[A]\nx=1\n; c\n\n[B]\n").FindQuirks(NameMatch::IgnoringCase);
			CHECK(run, !quirks.hasMarkBeforeFirstSection);
			CHECK(run, quirks.strayLines.empty());
			CHECK(run, quirks.duplicateSectionLines.empty());

			run.BeginCase("FindQuirks: a mark before a section on the first line");
			CHECK(run, LoadDocument(run, "\xEF\xBB\xBF[Sec]\nKey=a\n").FindQuirks(NameMatch::IgnoringCase).hasMarkBeforeFirstSection);
			CHECK(run, LoadDocument(run, "\xEF\xBB\xBF  [Sec] ; x\n").FindQuirks(NameMatch::IgnoringCase).hasMarkBeforeFirstSection);

			run.BeginCase("FindQuirks: a mark before anything else");
			CHECK(run, !LoadDocument(run, "\xEF\xBB\xBF; c\n[Sec]\n").FindQuirks(NameMatch::IgnoringCase).hasMarkBeforeFirstSection);
			CHECK(run, !LoadDocument(run, "\xEF\xBB\xBF\n[Sec]\n").FindQuirks(NameMatch::IgnoringCase).hasMarkBeforeFirstSection);
			CHECK(run, !LoadDocument(run, "\xEF\xBB\xBF").FindQuirks(NameMatch::IgnoringCase).hasMarkBeforeFirstSection);
			CHECK(run, !LoadDocument(run, "[Sec]\n").FindQuirks(NameMatch::IgnoringCase).hasMarkBeforeFirstSection);

			run.BeginCase("FindQuirks: stray lines");
			quirks = LoadDocument(run, "[Sec]\ntext\n=x\n[bad\nKey=1\n# c\n[a=b\n").FindQuirks(NameMatch::IgnoringCase);
			CHECK_EQUAL(run, DescribeIndices(quirks.strayLines), "1,2,3,6");

			// Names compare untrimmed, so "[ A ]" is no duplicate of "[A]", but text after the
			// ']' does not matter
			run.BeginCase("FindQuirks: duplicate sections ignoring case");
			std::string_view const sections = "[A]\n[B]\n[a]\n[A]\n[ A ]\n[A] ; x\n";
			quirks = LoadDocument(run, sections).FindQuirks(NameMatch::IgnoringCase);
			CHECK_EQUAL(run, DescribeIndices(quirks.duplicateSectionLines), "2,3,5");

			run.BeginCase("FindQuirks: duplicate sections with case");
			quirks = LoadDocument(run, sections).FindQuirks(NameMatch::WithCase);
			CHECK_EQUAL(run, DescribeIndices(quirks.duplicateSectionLines), "3,5");
		}

		/** Writing values: in place, added, refused, and the research's eighteen files. */
		void TestWrites(TestRun& run)
		{
			for (WriteCase const& writeCase : WRITE_CASES)
			{
				RunWriteCase(run, writeCase);
			}

			for (RefusalCase const& refusal : REFUSAL_CASES)
			{
				RunRefusalCase(run, refusal);
			}

			for (WriteCase const& writeCase : RESEARCH_CASES)
			{
				RunWriteCase(run, writeCase);
			}

			// Writes one after another, each line where the one before left it
			run.BeginCase("Writes in a row");
			IniDocument const loaded = LoadDocument(run, "; settings\r\n[A]\r\nx=1\r\n\r\n[B]\r\ny=2 ; note");
			IniDocument edited = loaded;
			CHECK_EQUAL(run, edited.WriteValue("A", "x", "10", DEFAULT_OPTIONS).result, IniWriteResult::Changed);
			CHECK_EQUAL(run, edited.WriteValue("A", "z", "3", DEFAULT_OPTIONS).result, IniWriteResult::AddedKey);
			CHECK_EQUAL(run, edited.WriteValue("B", "y", "20", KEEP_OPTIONS).result, IniWriteResult::Changed);
			CHECK_EQUAL(run, edited.WriteValue("B", "w", "4", DEFAULT_OPTIONS).result, IniWriteResult::AddedKey);
			CHECK_EQUAL(run, edited.WriteValue("C", "v", "5", DEFAULT_OPTIONS).result, IniWriteResult::AddedSection);
			CHECK_EQUAL(run, edited.Save(), "; settings\r\n[A]\r\nx=10\r\nz=3\r\n\r\n[B]\r\ny=20 ; note\r\nw=4\r\n\r\n[C]\r\nv=5\r\n");
			CHECK(run, IsFaithfulEdit(loaded, edited));
			CHECK_EQUAL(run, edited.FindKey("A", "z", NameMatch::IgnoringCase).line, 3);

			// A Flags or Text row under Keep emptied and filled again: the bytes before the value
			// must not drift, or the line would grow by a space with every round
			run.BeginCase("Writes in a row: emptied and filled again under Keep");
			IniDocument const commented = LoadDocument(run, "[Sec]\nKey=old ; c\n");
			IniDocument refilled = commented;
			for (int round = 0; round < 3; ++round)
			{
				CHECK_EQUAL(run, refilled.WriteValue("Sec", "Key", "", KEEP_OPTIONS).result, IniWriteResult::Changed);
				CHECK_EQUAL(run, refilled.Save(), "[Sec]\nKey=; c\n");
				CHECK_EQUAL(run, refilled.WriteValue("Sec", "Key", "a", KEEP_OPTIONS).result, IniWriteResult::Changed);
				CHECK_EQUAL(run, refilled.Save(), "[Sec]\nKey=a ; c\n");
			}

			CHECK(run, IsFaithfulEdit(commented, refilled));

			// The on/off list's write to a file holding only a mark, which an empty file saved as
			// UTF-8 with a mark is: [Admin] on line 1 behind the mark would leave the DLL on
			run.BeginCase("Section added behind a mark alone, as the game reads it");
			IniDocument const markOnly = LoadDocument(run, "\xEF\xBB\xBF");
			IniDocument switchedOff = markOnly;
			CHECK_EQUAL(run, switchedOff.WriteValue("Admin", "Enabled", "false", DEFAULT_OPTIONS).result, IniWriteResult::AddedSection);
			CHECK_EQUAL(run, switchedOff.Save(), "\xEF\xBB\xBF\n[Admin]\nEnabled=false\n");
			CHECK(run, !IsEnabledForGame(switchedOff.Save()));
			CHECK(run, !switchedOff.FindQuirks(NameMatch::IgnoringCase).hasMarkBeforeFirstSection);
			CHECK(run, IsFaithfulEdit(markOnly, switchedOff));
		}

		/** The check run on an edit before it is written (rule 9). */
		void TestFaithfulEdits(TestRun& run)
		{
			run.BeginCase("IsFaithfulEdit: an unedited copy");
			IniDocument const loaded = LoadDocument(run, "[Sec]\r\n; c\r\nKey=a ; b\r\nOther=1");
			CHECK(run, IsFaithfulEdit(loaded, loaded));

			run.BeginCase("IsFaithfulEdit: real edits");
			IniDocument edited = loaded;
			CHECK_EQUAL(run, edited.WriteValue("Sec", "Key", "new", DEFAULT_OPTIONS).result, IniWriteResult::Changed);
			CHECK_EQUAL(run, edited.WriteValue("Sec", "Added", "1", DEFAULT_OPTIONS).result, IniWriteResult::AddedKey);
			CHECK_EQUAL(run, edited.WriteValue("New", "Key", "2", DEFAULT_OPTIONS).result, IniWriteResult::AddedSection);
			CHECK(run, IsFaithfulEdit(loaded, edited));

			// The old last line may gain the document's new-line ending when a line is appended
			// after it
			run.BeginCase("IsFaithfulEdit: the last line gains the file's ending before a new line");
			IniDocument const withoutFinalNewline = LoadDocument(run, "[Sec]\r\nb=2");
			edited = withoutFinalNewline;
			CHECK_EQUAL(run, edited.WriteValue("Sec", "c", "3", DEFAULT_OPTIONS).result, IniWriteResult::AddedKey);
			CHECK_EQUAL(run, edited.Save(), "[Sec]\r\nb=2\r\nc=3\r\n");
			CHECK(run, IsFaithfulEdit(withoutFinalNewline, edited));

			// A missing final newline stays missing unless a line is appended (6.2 rule 3), so an
			// ending gained alone is an edit gone wrong
			run.BeginCase("IsFaithfulEdit: the last line gains an ending alone");
			CHECK(run, !IsFaithfulEdit(LoadDocument(run, "[Sec]\nKey=a"), LoadDocument(run, "[Sec]\nKey=a\n")));
			CHECK(run, !IsFaithfulEdit(LoadDocument(run, "a=1\r\nb=2"), LoadDocument(run, "a=1\r\nb=2\r\n")));
			CHECK(run, !IsFaithfulEdit(LoadDocument(run, "a=1\r\nb=2"), LoadDocument(run, "a=1\r\nb=2\n")));
			edited = withoutFinalNewline;
			CHECK_EQUAL(run, edited.WriteValue("Sec", "b", "4", DEFAULT_OPTIONS).result, IniWriteResult::Changed);
			CHECK_EQUAL(run, edited.Save(), "[Sec]\r\nb=4");
			CHECK(run, IsFaithfulEdit(withoutFinalNewline, edited));
			CHECK(run, !IsFaithfulEdit(withoutFinalNewline, LoadDocument(run, "[Sec]\r\nb=2\r\n")));

			// Bytes loaded on their own stand for an edit gone wrong: their lines claim to be
			// the loaded ones
			run.BeginCase("IsFaithfulEdit: a changed comment");
			CHECK(run, !IsFaithfulEdit(LoadDocument(run, "[Sec]\n; a\nKey=1\n"), LoadDocument(run, "[Sec]\n; b\nKey=1\n")));

			run.BeginCase("IsFaithfulEdit: a value changed without an edit");
			CHECK(run, !IsFaithfulEdit(LoadDocument(run, "[Sec]\nKey=1\n"), LoadDocument(run, "[Sec]\nKey=2\n")));

			run.BeginCase("IsFaithfulEdit: a line removed");
			CHECK(run, !IsFaithfulEdit(LoadDocument(run, "[Sec]\n; a\nKey=1\n"), LoadDocument(run, "[Sec]\nKey=1\n")));

			run.BeginCase("IsFaithfulEdit: a line more");
			CHECK(run, !IsFaithfulEdit(LoadDocument(run, "[Sec]\nKey=1\n"), LoadDocument(run, "[Sec]\nKey=1\nx=2\n")));

			run.BeginCase("IsFaithfulEdit: lines swapped");
			CHECK(run, !IsFaithfulEdit(LoadDocument(run, "[Sec]\na=1\nb=2\n"), LoadDocument(run, "[Sec]\nb=2\na=1\n")));

			// Only a line loaded without an ending may take the file's new-line ending. A line that
			// had one keeps it, where WritePrivateProfileString turns a changed LF line into CRLF
			// (existing-mods.md 5). In the middle two the changed line takes the file's new-line
			// ending, the first line's CRLF, once as the last line and once before another.
			run.BeginCase("IsFaithfulEdit: an ending changed");
			CHECK(run, !IsFaithfulEdit(LoadDocument(run, "[Sec]\nKey=1\n"), LoadDocument(run, "[Sec]\r\nKey=1\n")));
			CHECK(run, !IsFaithfulEdit(LoadDocument(run, "[Sec]\r\nKey=1\n"), LoadDocument(run, "[Sec]\r\nKey=1\r\n")));
			CHECK(run, !IsFaithfulEdit(LoadDocument(run, "[Sec]\r\nKey=1\nOther=2\r\n"), LoadDocument(run, "[Sec]\r\nKey=1\r\nOther=2\r\n")));
			CHECK(run, !IsFaithfulEdit(LoadDocument(run, "[Sec]\nKey=1\n"), LoadDocument(run, "[Sec]\nKey=1")));

			run.BeginCase("IsFaithfulEdit: a mark added or removed");
			CHECK(run, !IsFaithfulEdit(LoadDocument(run, "[Sec]\n"), LoadDocument(run, "\xEF\xBB\xBF[Sec]\n")));
			CHECK(run, !IsFaithfulEdit(LoadDocument(run, "\xEF\xBB\xBF[Sec]\n"), LoadDocument(run, "[Sec]\n")));

			// An edited line must keep every byte before the loaded value
			run.BeginCase("IsFaithfulEdit: an edit with the key spelt otherwise");
			edited = LoadDocument(run, "[Sec]\nkey=a\n");
			CHECK_EQUAL(run, edited.WriteValue("Sec", "Key", "b", DEFAULT_OPTIONS).result, IniWriteResult::Changed);
			CHECK(run, !IsFaithfulEdit(LoadDocument(run, "[Sec]\nKey=a\n"), edited));

			run.BeginCase("IsFaithfulEdit: an edit with the indentation changed");
			edited = LoadDocument(run, "[Sec]\n Key=a\n");
			CHECK_EQUAL(run, edited.WriteValue("Sec", "Key", "b", DEFAULT_OPTIONS).result, IniWriteResult::Changed);
			CHECK(run, !IsFaithfulEdit(LoadDocument(run, "[Sec]\nKey=a\n"), edited));

			// Only a key line has a value to replace, so an edited line where a comment was
			// is not faithful, though no byte before a value of 0 changed
			run.BeginCase("IsFaithfulEdit: an edit where a comment was");
			edited = LoadDocument(run, "[Sec]\nx=1\n");
			CHECK_EQUAL(run, edited.WriteValue("Sec", "x", "2", DEFAULT_OPTIONS).result, IniWriteResult::Changed);
			CHECK(run, !IsFaithfulEdit(LoadDocument(run, "[Sec]\n;x\n"), edited));

			// A last line ending in a lone CR merges with the LF a new line needs, so the bytes
			// would read back as other lines. The editor's own check is what stops this write.
			run.BeginCase("IsFaithfulEdit: bytes that read back otherwise");
			IniDocument const endingInCarriageReturn = LoadDocument(run, "[Sec]\nOther=1\r");
			edited = endingInCarriageReturn;
			CHECK_EQUAL(run, edited.WriteValue("Sec", "Key", "v", DEFAULT_OPTIONS).result, IniWriteResult::AddedKey);
			CHECK_EQUAL(run, edited.Save(), "[Sec]\nOther=1\r\nKey=v\n");
			CHECK_EQUAL(run, DescribeLines(LoadDocument(run, edited.Save())), "[Sec]<\n>|Other=1<\r\n>|Key=v<\n>|");
			CHECK(run, !IsFaithfulEdit(endingInCarriageReturn, edited));
		}

		/** The game's reading of a loader ini (6.5). */
		void TestGameReading(TestRun& run)
		{
			for (GameCase const& gameCase : GAME_CASES)
			{
				std::string name = "IsEnabledForGame: ";
				name.append(gameCase.name);
				run.BeginCase(name);
				CHECK_EQUAL(run, IsEnabledForGame(gameCase.bytes), gameCase.isEnabled);
			}
		}

		/** UTF-8 checked and shown (rule 4). */
		void TestUtf8(TestRun& run)
		{
			for (Utf8Case const& utf8Case : UTF8_CASES)
			{
				std::string name = "UTF-8: ";
				name.append(utf8Case.name);
				run.BeginCase(name);
				CHECK_EQUAL(run, IsValidUtf8(utf8Case.bytes), utf8Case.isValid);
				CHECK_EQUAL(run, ShowAsUtf8(utf8Case.bytes), utf8Case.shown);
			}

			// A non-ASCII value may be written only into a file that holds UTF-8 already
			run.BeginCase("HoldsUtf8: ASCII without a mark");
			IniDocument document = LoadDocument(run, "[Sec]\nKey=a\n");
			CHECK(run, document.IsValidUtf8());
			CHECK(run, !document.HoldsUtf8());

			run.BeginCase("HoldsUtf8: no bytes");
			document = LoadDocument(run, "");
			CHECK(run, document.IsValidUtf8());
			CHECK(run, !document.HoldsUtf8());

			run.BeginCase("HoldsUtf8: ASCII with a mark");
			document = LoadDocument(run, "\xEF\xBB\xBF[Sec]\n");
			CHECK(run, document.IsValidUtf8());
			CHECK(run, document.HoldsUtf8());

			run.BeginCase("HoldsUtf8: a mark alone");
			CHECK(run, LoadDocument(run, "\xEF\xBB\xBF").HoldsUtf8());

			run.BeginCase("HoldsUtf8: a multi-byte sequence");
			document = LoadDocument(run, "[Sec]\n; \xC3\xBC" "ber\n");
			CHECK(run, document.IsValidUtf8());
			CHECK(run, document.HoldsUtf8());

			run.BeginCase("HoldsUtf8: invalid bytes");
			document = LoadDocument(run, "[Sec]\n; \xFC" "ber\n");
			CHECK(run, !document.IsValidUtf8());
			CHECK(run, !document.HoldsUtf8());

			run.BeginCase("HoldsUtf8: invalid bytes behind a mark");
			document = LoadDocument(run, "\xEF\xBB\xBF; \xFC\n");
			CHECK(run, !document.IsValidUtf8());
			CHECK(run, !document.HoldsUtf8());

			run.BeginCase("HoldsUtf8: valid and invalid lines");
			document = LoadDocument(run, "; \xC3\xBC\n; \xC3\n");
			CHECK(run, !document.IsValidUtf8());
			CHECK(run, !document.HoldsUtf8());
		}

		/** The small text rules the editor and its callers share. */
		void TestTextHelpers(TestRun& run)
		{
			run.BeginCase("CutComment");
			CHECK_EQUAL(run, CutComment("a ; c"), "a");
			CHECK_EQUAL(run, CutComment("  a b \t#c"), "a b");
			CHECK_EQUAL(run, CutComment("a;b#c"), "a");
			CHECK_EQUAL(run, CutComment("a#b;c"), "a");
			CHECK_EQUAL(run, CutComment("; c"), "");
			CHECK_EQUAL(run, CutComment("a"), "a");
			CHECK_EQUAL(run, CutComment(" \t"), "");
			CHECK_EQUAL(run, CutComment(""), "");
			CHECK_EQUAL(run, CutComment("\"a;b\""), "\"a");

			run.BeginCase("ReadAsMod");
			CHECK_EQUAL(run, ReadAsMod("a ; c", CommentsAfterValues::Drop), "a ; c");
			CHECK_EQUAL(run, ReadAsMod("a ; c", CommentsAfterValues::Keep), "a");
			CHECK_EQUAL(run, ReadAsMod(" a ", CommentsAfterValues::Drop), "a");
			CHECK_EQUAL(run, ReadAsMod(" a #c", CommentsAfterValues::Keep), "a");
			CHECK_EQUAL(run, ReadAsMod("", CommentsAfterValues::Keep), "");

			// Only ASCII letters fold: '[' and '{', '@' and '`' are 0x20 apart too, and UTF-8
			// letters compare exactly
			run.BeginCase("IsSameName");
			CHECK(run, IsSameName("AutoSave", "autosave", NameMatch::IgnoringCase));
			CHECK(run, IsSameName("AZaz09", "azAZ09", NameMatch::IgnoringCase));
			CHECK(run, !IsSameName("AutoSave", "autosave", NameMatch::WithCase));
			CHECK(run, IsSameName("AutoSave", "AutoSave", NameMatch::WithCase));
			CHECK(run, !IsSameName("a", "ab", NameMatch::IgnoringCase));
			CHECK(run, !IsSameName("[", "{", NameMatch::IgnoringCase));
			CHECK(run, !IsSameName("@", "`", NameMatch::IgnoringCase));
			CHECK(run, !IsSameName("^", "~", NameMatch::IgnoringCase));
			CHECK(run, !IsSameName("\xC3\x84", "\xC3\xA4", NameMatch::IgnoringCase));
			CHECK(run, IsSameName("", "", NameMatch::IgnoringCase));
			CHECK(run, !IsSameName(" a", "a", NameMatch::IgnoringCase));

			// Spaces and tabs only: a CR is text
			run.BeginCase("TrimSpaces");
			CHECK_EQUAL(run, TrimSpaces(" \t a b \t "), "a b");
			CHECK_EQUAL(run, TrimSpaces("a"), "a");
			CHECK_EQUAL(run, TrimSpaces(""), "");
			CHECK_EQUAL(run, TrimSpaces(" \t"), "");
			CHECK_EQUAL(run, TrimSpaces("\ra\r"), "\ra\r");
			CHECK_EQUAL(run, TrimSpaces(" \na\n "), "\na\n");
		}
	}

	//// Public API

	void RunIniDocumentTests(TestRun& run)
	{
		TestLoading(run);
		TestEndings(run);
		TestClassification(run);
		TestLookups(run);
		TestQuirks(run);
		TestWrites(run);
		TestFaithfulEdits(run);
		TestGameReading(run);
		TestUtf8(run);
		TestTextHelpers(run);
	}
}
