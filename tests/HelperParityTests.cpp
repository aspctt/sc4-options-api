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
#include "OptionsAPIModSettings.h"
#include "TestHarness.h"

#include <stdint.h>
#include <stdio.h>

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <set>
#include <span>
#include <string>
#include <string_view>
#include <system_error>
#include <vector>

/*
 * The helper's reader (include/OptionsAPIModSettings.h) against the plugin's editor
 * (src/IniDocument.cpp), which must read every file alike so a mod runs on the value its
 * page shows (docs/mod-options.md 5.2, G25). Neither side's expected values are written
 * here: each input goes to both, and they must agree on whether it loads and, for every
 * name the input holds and some it does not, on the value found, byte for byte.
 *
 * The inputs are the research's eighteen files, made-up edge cases, inis around the 1 MiB
 * limit, a few thousand generated from a fixed seed, and with --corpus every *.ini in a
 * folder, such as the real ones in external-files/phase3-research/work/ini-real.
 *
 * A hexadecimal escape runs on through any hexadecimal digit after it, so a literal is
 * split where a letter a to f or a digit follows one ("\xC3\xBC" "ber").
 */
namespace optionsapi
{
	using namespace std::string_view_literals;

	using OptionsAPI::Detail::IniFileResult;
	using OptionsAPI::Detail::IniReader;

	// The helper's own NameMatch under another name, as NameMatch alone is the plugin's in
	// this namespace
	using HelperMatch = OptionsAPI::Detail::NameMatch;

	// The addresses of the helper's constants as HelperCompileCheck17.cpp sees them, in the
	// order of HELPER_CONSTANT_NAMES. Defined there and declared here rather than in
	// TestHarness.h, as only this file calls it.
	std::vector<void const*> FindHelperConstants17(void);

	//// Types

	namespace
	{
		/** One made-up input: the name its failures are reported under, and its bytes. */
		struct ParityCase
		{
			char const* name = "";
			std::string_view bytes;
		};

		/** What the comparisons covered, which the check count alone does not say. */
		struct ParityCounts
		{
			size_t inputCount = 0;
			size_t lookupCount = 0;

			// Lookups where the plugin found a value, so a run where nearly every lookup
			// misses shows as one
			size_t foundCount = 0;
		};
	}

	//// Constants

	namespace
	{
		// Each lookup is made under both matches
		constexpr NameMatch MATCHES[] = { NameMatch::IgnoringCase, NameMatch::WithCase };

		// Names asked for in every input whether it holds them or not
		constexpr std::string_view EXTRA_NAMES[] = { "", "Missing" };

		// The bytes each key name is also asked for with, before it or after it, one at a time
		constexpr char NAME_PADDINGS[] = { ' ', '\t' };

		// The helper's constants in the order HelperCompileCheck17.cpp lists their addresses
		constexpr char const* HELPER_CONSTANT_NAMES[] = { "MAXIMUM_INI_BYTES", "READ_CHUNK_BYTES", "UTF8_MARK", "UTF16_LITTLE_ENDIAN_MARK", "UTF16_BIG_ENDIAN_MARK", "SPACES_AND_TABS", "COMMENT_STARTS" };

		/*
		 * The research's eighteen made-up files (external-files/phase3-research/work/ini_test.py,
		 * tests 0 to 17), as they were before WritePrivateProfileString wrote to them.
		 */
		constexpr ParityCase RESEARCH_CASES[] = {
			{ "t00 LF, comments, spaces around '='", "; c1\n[Admin]\n; c2\nEnabled=true\n[Sec]\n; about\nKey = old\nOther=1\n" },
			{ "t01 No final newline, last key", "; c1\r\n[Sec]\r\n; about\r\nKey=old" },
			{ "t02 No final newline, new key", "[Sec]\r\nOther=1" },
			{ "t03 No final newline, new section", "[Sec]\r\nOther=1" },
			{ "t04 Key in another case", "[sec]\r\nkEy=old\r\n" },
			{ "t05 Duplicate key", "[Sec]\r\nKey=a\r\nKey=b\r\n" },
			{ "t06 Duplicate section", "[Sec]\r\nKey=a\r\n[X]\r\na=1\r\n[Sec]\r\nKey=b\r\n" },
			{ "t07 Comment after the value", "[Sec]\r\nKey=a ; note\r\n" },
			{ "t08 Commented-out key", "[scvk]\n; text\n;MaxFPS=0\n\n; next\nUse=1\n\n[B]\nz=1\n" },
			{ "t09 New key, blank line before the next section", "[A]\r\nx=1\r\n\r\n; about B\r\n[B]\r\ny=1\r\n" },
			{ "t10 Mark, section on the first line", "\xEF\xBB\xBF[Sec]\r\nKey=a\r\n" },
			{ "t11 Mark, comment on the first line", "\xEF\xBB\xBF; c\r\n[Sec]\r\nKey=a\r\n" },
			{ "t12 UTF-8 comment without a mark", "[Sec]\r\n; \xC3\xBC" "ber \xE4\xB8\xAD\r\nKey=a\r\n" },
			{ "t13 '#' comment without '='", "[Sec]\r\n# note\r\nKey=a\r\n" },
			{ "t14 '#' comment with '='", "[Sec]\r\n# Key=z\r\nKey=a\r\n" },
			{ "t15 Spaces inside the header", "[ Sec ]\r\nKey=a\r\n" },
			{ "t16 Indented key", "[Sec]\r\n\t Key=a\r\n" },
			{ "t17 Quoted old value", "[Sec]\r\nKey=\"a b\"\r\n" },
		};

		/*
		 * Made-up edge cases, each a way two readers could split, trim or match differently.
		 * They run in this order through one reader and one document, so a refused input
		 * right after an accepted one also proves both forget the file before.
		 */
		constexpr ParityCase CRAFTED_CASES[] = {
			// Nothing, and only line breaks or spaces
			{ "Empty", "" },
			{ "LF lines only", "\n\n\n" },
			{ "CRLF lines only", "\r\n\r\n" },
			{ "CR bytes only", "\r\r\r" },
			{ "Spaces and tabs only", " \t \n\t" },

			// The UTF-8 byte order mark, which only counts at the very start
			{ "Mark, section on the first line", "\xEF\xBB\xBF[Sec]\nKey=a\n" },
			{ "Mark, key on the first line", "\xEF\xBB\xBFKey=a\n[Sec]\nKey=b\n" },
			{ "Mark alone", "\xEF\xBB\xBF" },
			{ "Mark twice", "\xEF\xBB\xBF\xEF\xBB\xBF[Sec]\nKey=a\n" },
			{ "Half a mark", "\xEF\xBB[Sec]\nKey=a\n" },
			{ "Mark after a space", " \xEF\xBB\xBF[Sec]\nKey=a\n" },
			{ "Mark in the middle", "[Sec]\n\xEF\xBB\xBFKey=a\nKey=b\n" },
			{ "Mark, then the UTF-16 one", "\xEF\xBB\xBF\xFF\xFE[Sec]\nKey=a\n" },

			// Endings of every kind, and a '\r' anywhere else
			{ "CRLF", "[Sec]\r\nKey=a\r\n" },
			{ "LF", "[Sec]\nKey=a\n" },
			{ "Mixed endings", "[Sec]\r\nKey=a\nOther=b\r\n[Two]\nKey=c" },
			{ "Lone CR between lines", "[Sec]\rKey=a\r" },
			{ "Lone CR in a value", "[Sec]\nKey=a\rb\n" },
			{ "CR ending a last line", "[Sec]\nKey=a\r" },
			{ "CR before CRLF", "[Sec]\r\r\nKey=a\r\r\n" },
			{ "CR after a header", "[Sec]\r\nKey=a\n[Sec]\r" },
			{ "LF CR", "[Sec]\n\rKey=a\n\r" },

			// Tabs, which trim as spaces do
			{ "Tabs around everything", "\t[Sec]\t\n\tKey\t=\ta\t\n" },
			{ "Tabs inside the brackets", "[\tSec\t]\nKey=a\n" },
			{ "Tab inside a value", "[Sec]\nKey=a\tb\n" },
			{ "Vertical tab and form feed", "[Sec]\n\vKey=a\n\fOther=b\n" },

			// A missing final newline
			{ "No final newline after a value", "[Sec]\nKey=a" },
			{ "No final newline after '='", "[Sec]\nKey=" },
			{ "No final newline after a header", "[Sec]" },

			// Keys before any header belong to no section
			{ "Keys before any section", "Key=top\n[Sec]\nKey=a\n" },
			{ "Only keys", "Key=top\nOther=1\n" },

			// Empty values, and '=' inside them
			{ "Empty value", "[Sec]\nKey=\n" },
			{ "Spaces for a value", "[Sec]\nKey=   \n" },
			{ "Tab for a value", "[Sec]\nKey=\t\n" },
			{ "Spaces around an empty value", "[Sec]\nKey = \n" },
			{ "'=' first in the value", "[Sec]\nKey==a\n" },
			{ "'=' inside the value", "[Sec]\nKey=a=b\n" },
			{ "Only '=' for a value", "[Sec]\nKey = = \n" },
			{ "Nothing before '='", "[Sec]\n=a\n = b\nKey=c\n" },
			{ "Spaces inside a key", "[Sec]\nK e y=a\nKey=b\n" },

			// Duplicate sections and keys: the first exact section's first key counts
			{ "Duplicate sections", "[Sec]\nKey=a\n[Sec]\nKey=b\n" },
			{ "Duplicate sections, the first empty", "[Sec]\n[Sec]\nKey=b\n" },
			{ "Duplicate sections in other cases", "[sec]\nKey=a\n[SEC]\nKey=b\n[Sec]\nKey=c\n" },
			{ "Duplicate keys", "[Sec]\nKey=a\nKey=b\n" },
			{ "Duplicate keys in other cases", "[Sec]\nkey=a\nKey=b\nKEY=c\n" },
			{ "A section split by another", "[Sec]\nKey=a\n[Two]\nx=1\n[Sec]\nOther=b\n" },

			// Unusual headers: trimmed inside, text after ']', odd names
			{ "Spaces inside the brackets", "[ Sec ]\nKey=a\n" },
			{ "Comment after the header", "[Sec] ; note\nKey=a\n" },
			{ "Text after the header", "[Sec]x\nKey=a\n" },
			{ "Two closing brackets", "[Sec]]\nKey=a\n" },
			{ "A ']' inside the name", "[Se]c]\nKey=a\n" },
			{ "Two opening brackets", "[[Sec]\nKey=a\n" },
			{ "Empty brackets", "[]\nKey=a\n" },
			{ "Two headers on a line", "[Sec][Two]\nKey=a\n" },
			{ "Indented header with spaces after", "  [Sec]  \nKey=a\n" },
			{ "'=' inside the brackets", "[Se=c]\nKey=a\n" },
			{ "';' inside the brackets", "[Sec ; c]\nKey=a\n" },
			{ "A loose header before the exact one", "[ Sec ]\nKey=a\n[Sec]\nKey=b\n" },
			{ "A loose header ends the exact section", "[Sec]\nKey=a\n[Sec] ; again\nOther=b\n" },

			// A '[' without a ']' is no header, so it does not end the section
			{ "'[' without ']'", "[Sec]\n[Broken\nKey=b\n" },
			{ "'[' without ']' but with '='", "[Sec]\n[Broken=x\nKey=b\n" },
			{ "']' before '['", "]Sec[\nKey=a\n" },

			// Comments, with '=' in them and after values
			{ "Comments holding keys", "[Sec]\n;Key=z\n#Key=y\n  ; Key=x\nKey=a\n" },
			{ "Comment after a value", "[Sec]\nKey=a ; c=d\n" },
			{ "'#' after a value", "[Sec]\nKey=a #c\n" },
			{ "Comment as the value", "[Sec]\nKey=;c\n" },
			{ "Quotes around a comment", "[Sec]\nKey=\"a;b\" ; c\n" },
			{ "Quotes and spaces (q.ini)", "[S]\r\na=\"quoted\"\r\nb='sq'\r\nc=x ; y\r\nd= sp \r\ne=\"a;b\" ; c\r\n" },
			{ "Comment marks inside a header line", "[Sec]#\nKey=a\n" },

			// Non-ASCII, which never folds, and invalid UTF-8
			{ "UTF-8 names", "[\xC3\x84]\n\xC3\xA4=1\n\xC3\x84=2\n" },
			{ "UTF-8 sections in two cases", "[\xC3\xA4]\nKey=1\n[\xC3\x84]\nKey=2\n" },
			{ "UTF-8 value", "[Sec]\nKey=\xE4\xB8\xAD\n" },
			{ "Invalid UTF-8", "[Sec\xFF]\nKey\x80=\xC0\xAF\n[Sec]\nKey=\xFF\n" },
			{ "Latin-1 letters", "[\xE4]\nKey=1\n[\xC4]\nKey=2\n\xE4=3\n\xC4=4\n" },
			{ "Letters next to the ASCII ones", "[@[`{]\n^=1\n~=2\n" },

			// The bounds of the case fold: only A to Z and a to z fold. Each name is also asked
			// for as its twin (FlipCaseBits): '@' as '`', '[' as '{', 0xC4 as 0xE4, which must
			// find nothing under either match. A name of one such byte, or one beside letters
			// only, is what lets a fold one byte too wide show; in "@[`{" the other bytes
			// still differ.
			{ "'@' never folds to '`'", "[@]\n@=1\n" },
			{ "'`' never folds to '@'", "[`]\n`=1\n" },
			{ "'[' never folds to '{'", "[[]\nA[=1\n" },
			{ "'{' never folds to '['", "[{]\n{=1\n" },
			{ "'_' never folds to DEL", "[_]\n_=1\n" },
			{ "ANSI letters never fold", "[\xC4]\n\xC4=1\n[\xFE]\nK\xDE=2\n" },

			// Case, under both matches
			{ "A key in two cases", "[AutoSave]\nIntervalInMinutes=20\nintervalinminutes=3\n" },
			{ "A section in two cases", "[autosave]\nKey=a\n[AutoSave]\nKey=b\n" },

			// NUL bytes and UTF-16 marks are refused by both
			{ "A NUL in a value", "[Sec]\nKey=a\0b\n"sv },
			{ "A NUL alone", "\0"sv },
			{ "A NUL at the end", "[Sec]\nKey=a\n\0"sv },
			{ "A NUL behind the mark", "\xEF\xBB\xBF[Sec]\nKey=a\0"sv },
			{ "UTF-16 little-endian", "\xFF\xFE[\0S\0]\0"sv },
			{ "UTF-16 big-endian", "\xFE\xFF\0[\0S\0]"sv },
			{ "UTF-16 mark alone", "\xFF\xFE" },
			{ "UTF-16 mark without NUL", "\xFE\xFF[Sec]\nKey=a\n" },
			{ "Accepted after a refusal", "[Sec]\nKey=a\n" },
			{ "Near a UTF-16 mark", "\xFF\xFF[Sec]\nKey=a\n" },
			{ "Half a UTF-16 mark", "\xFE[Sec]\nKey=a\n" },
		};

		// Values CutComment must cut alike, beyond the ones the inputs hold
		constexpr std::string_view COMMENT_VALUES[] = { "", " ", "a", "a;b", "a ; b", "#", ";", " a #b", "\"a;b\" ; c", "a\t;", "x#y;z", "\t \t", "a\rb ;c", "\xC3\xBC;", ";a;" };

		// How many generated inis are compared, and the seed they grow from. Changing either
		// changes every one of them.
		constexpr size_t GENERATED_INPUT_COUNT = 3000;
		constexpr uint32_t GENERATOR_SEED = 0x5C4A9E11;

		// The pieces generated lines are built from. Repeats weight the pick toward plain
		// headers and a few names, so many keys sit in a section a lookup finds, while the odd
		// spellings still come up in every few inis.
		constexpr std::string_view SECTION_NAMES[] = { "Sec", "Sec", "Sec", "sec", "SEC", "Other", "", " Sec", "S e c", "\xC3\x84", "\xC3\xA4", "Se=c" };
		constexpr std::string_view KEY_NAMES[] = { "Key", "Key", "key", "KEY", "Other", "K e y", "\xC3\x84", "\xC3\xA4", "Key2", "[Key" };
		constexpr std::string_view VALUES[] = { "", "a", "A b", "1", "\"q\"", "'q'", "x ; c", "x#c", "=", "a=b", "\xFF", "a\rb", ";", "#", "\xC3\xBC", "x]", "\r" };
		constexpr std::string_view SPACES[] = { "", "", "", " ", "\t", " \t " };
		constexpr std::string_view HEADER_SPACES[] = { "", "", "", "", "", " ", "\t" };
		constexpr std::string_view AFTER_HEADERS[] = { "", "", "", "", "", " ", "\t", " ; note", "x", "]" };
		constexpr std::string_view COMMENT_MARKS[] = { ";", "#", ";;", "; ", "#\t", ";#" };
		constexpr std::string_view STRAY_LINES[] = { "text", "=x", " = x", "[Sec", "[Sec=1", "Key", "\xEF\xBB\xBF[Sec]" };
		constexpr std::string_view ENDINGS[] = { "\n", "\n", "\r\n", "\r\n", "\r", "\r\r\n" };

		// The most lines a generated ini has
		constexpr size_t MAXIMUM_GENERATED_LINES = 16;
	}

	//// Private Functions

	namespace
	{
		/** Writes text to stdout as it is. */
		void Print(std::string_view text)
		{
			fwrite(text.data(), 1, text.size(), stdout);
		}

		/** Prints what a comparison covered, after its module's line. */
		void PrintCounts(std::string_view name, ParityCounts const& counts)
		{
			std::string line(name);
			line.append(": compared ");
			line.append(std::to_string(counts.inputCount));
			line.append(" inputs and ");
			line.append(std::to_string(counts.lookupCount));
			line.append(" lookups, ");
			line.append(std::to_string(counts.foundCount));
			line.append(" with a value\n");
			Print(line);
		}

		/**
		 * A name with its ASCII letters in lower case, the folded form each name is also
		 * asked for in.
		 */
		std::string FoldName(std::string_view name)
		{
			std::string folded(name);
			for (char& character : folded)
			{
				if (character >= 'A' && character <= 'Z')
				{
					// An upper-case ASCII letter moved to lower case is still ASCII, so the int
					// the arithmetic gives fits a char exactly
					character = static_cast<char>(character - 'A' + 'a');
				}
			}

			return folded;
		}

		/**
		 * A name with bit 0x20 flipped in every byte that has bit 0x40 set. The ASCII letters
		 * swap case, and so do the pairs a fold one byte too wide would join: '@' and '`',
		 * '[' and '{', '_' and DEL, and the ANSI letters such as 0xC4 and 0xE4. Asked beside
		 * the name, it pins the fold's bounds, as only the ASCII letters may match their twin.
		 */
		std::string FlipCaseBits(std::string_view name)
		{
			std::string flipped(name);
			for (char& character : flipped)
			{
				// Tested as an unsigned byte, as a char is signed in both builds and the bytes
				// above 0x7F would be negative. Flipping one bit of a byte gives a byte, so the
				// cast back to char keeps it exactly.
				unsigned char const byte = static_cast<unsigned char>(character);
				if ((byte & 0x40u) != 0)
				{
					character = static_cast<char>(byte ^ 0x20u);
				}
			}

			return flipped;
		}

		/** Adds a name as it is, folded and with its case bits flipped. */
		void AddName(std::set<std::string>& names, std::string_view name)
		{
			names.emplace(name);
			names.insert(FoldName(name));
			names.insert(FlipCaseBits(name));
		}

		/**
		 * Adds a name with a space or a tab at one end. The plugin compares the name asked
		 * for as it is given, so " Key" finds no Key=, while a reader that trimmed it first
		 * would; only such a lookup shows the difference.
		 */
		void AddPaddedNames(std::set<std::string>& names, std::string_view name)
		{
			for (char const padding : NAME_PADDINGS)
			{
				std::string leading(1, padding);
				leading.append(name);
				names.insert(std::move(leading));

				std::string trailing(name);
				trailing.push_back(padding);
				names.insert(std::move(trailing));
			}
		}

		/**
		 * Every name the bytes could be asked about, found without either reader's rules: on
		 * each line, the text from each '[' to every ']' after it, as it is and trimmed, and
		 * the text before the first '=', trimmed, also with comment marks and a '[' in front
		 * taken off. Each is asked folded and with its case bits flipped too, and each key
		 * with a space or tab at either end. Asking for more names than a file holds costs
		 * little and tries near misses.
		 */
		void CollectNames(std::string_view bytes, std::set<std::string>& outSections, std::set<std::string>& outKeys)
		{
			for (std::string_view const name : EXTRA_NAMES)
			{
				AddName(outSections, name);
				AddName(outKeys, name);
			}

			size_t start = 0;
			while (start < bytes.size())
			{
				size_t end = bytes.find('\n', start);
				if (end == std::string_view::npos)
				{
					end = bytes.size();
				}

				std::string_view const line = bytes.substr(start, end - start);
				start = end + 1;

				// Not only from the first '[' to the next ']': "[Sec]]" is also asked for as
				// "Sec]", which a reader cutting a header at its last ']' would find
				for (size_t open = line.find('['); open != std::string_view::npos; open = line.find('[', open + 1))
				{
					for (size_t close = line.find(']', open + 1); close != std::string_view::npos; close = line.find(']', close + 1))
					{
						std::string_view const name = line.substr(open + 1, close - open - 1);
						AddName(outSections, name);
						AddName(outSections, TrimSpaces(name));
					}
				}

				size_t const equals = line.find('=');
				if (equals != std::string_view::npos)
				{
					std::string_view const name = TrimSpaces(line.substr(0, equals));
					AddName(outKeys, name);
					AddName(outKeys, TrimSpaces(name.substr(std::min(name.find_first_not_of(";#["), name.size()))));
					AddPaddedNames(outKeys, name);
				}
			}
		}

		/** How a lookup is named in a failure: its section, key and match, as bytes. */
		std::string DescribeLookup(std::string const& section, std::string const& key, NameMatch match)
		{
			std::string description = "FindValue(";
			description.append(ShowBytes(section));
			description.append(", ");
			description.append(ShowBytes(key));
			description.append(match == NameMatch::WithCase ? ", with case)" : ", ignoring case)");
			return description;
		}

		/**
		 * The helper's match for the plugin's. The two enums are written apart, as the helper
		 * shares no code with the plugin, so one is spelled out from the other rather than
		 * cast: a cast would quietly swap them if either order ever changed.
		 */
		HelperMatch ConvertToHelperMatch(NameMatch match)
		{
			return match == NameMatch::WithCase ? HelperMatch::WithCase : HelperMatch::IgnoringCase;
		}

		/**
		 * Asks both readers for one key: the helper must find a value exactly when the plugin
		 * does, the same bytes, and cut its comment alike. Gives back whether they agreed.
		 */
		bool CompareLookup(TestRun& run, IniReader const& reader, IniDocument const& document, std::string const& section, std::string const& key, NameMatch match, ParityCounts& counts)
		{
			IniKeyLookup const lookup = document.FindKey(section, key, match);
			++counts.lookupCount;
			if (lookup.hasValue)
			{
				++counts.foundCount;
			}

			// Filled first, so a miss that left it alone would show
			std::string value = "(left over)";
			bool const hasValue = reader.FindValue(section, key, ConvertToHelperMatch(match), value);

			// Compared here first, and counted as one check when they agree. CheckEqual builds
			// the text of both values whether they differ or not, which over millions of
			// lookups made the Debug run several times slower.
			bool const isSameCut = !lookup.hasValue || OptionsAPI::Detail::CutComment(lookup.value) == CutComment(lookup.value);
			if (hasValue == lookup.hasValue && value == lookup.value && isSameCut)
			{
				return run.Check(true, "FindValue agrees with FindKey", __FILE__, __LINE__);
			}

			// A difference prints both sides. CheckEqual is called without CHECK_EQUAL, whose
			// expression would name the variables rather than the lookup that failed.
			std::string const lookupName = DescribeLookup(section, key, match);
			run.CheckEqual(hasValue, lookup.hasValue, lookupName.c_str(), __FILE__, __LINE__);
			run.CheckEqual(value, lookup.value, lookupName.c_str(), __FILE__, __LINE__);
			run.CheckEqual(OptionsAPI::Detail::CutComment(lookup.value), CutComment(lookup.value), lookupName.c_str(), __FILE__, __LINE__);
			return false;
		}

		/**
		 * Gives both readers the same bytes and compares all the helper can be asked: whether
		 * they load, then every section name with every key name under both matches. Stops at
		 * the first lookup that differs, as the rest would mostly repeat it. Gives back whether
		 * all agreed.
		 */
		bool CompareInput(TestRun& run, IniReader& reader, IniDocument& document, std::string const& bytes, ParityCounts& counts)
		{
			++counts.inputCount;

			IniRefusal refusal = IniRefusal::None;
			bool const isLoaded = document.Load(bytes, refusal);
			bool const isHelperLoaded = reader.Load(bytes);
			if (!CHECK_EQUAL(run, isHelperLoaded, isLoaded))
			{
				return false;
			}

			std::set<std::string> sections;
			std::set<std::string> keys;
			CollectNames(bytes, sections, keys);
			for (std::string const& section : sections)
			{
				for (std::string const& key : keys)
				{
					for (NameMatch const match : MATCHES)
					{
						if (!CompareLookup(run, reader, document, section, key, match, counts))
						{
							return false;
						}
					}
				}
			}

			return true;
		}

		/** Compares a table of made-up inputs, each its own case. */
		void CompareCases(TestRun& run, std::span<ParityCase const> cases, ParityCounts& counts)
		{
			// One reader and one document for the whole table, so each load follows another
			IniReader reader;
			IniDocument document;
			for (ParityCase const& parityCase : cases)
			{
				std::string name = "Parity: ";
				name.append(parityCase.name);
				run.BeginCase(name);
				CompareInput(run, reader, document, std::string(parityCase.bytes), counts);
			}
		}

		/**
		 * An ini of exactly the size given: a section of long filler keys, then [End] with one
		 * key whose value, without a final newline, makes up the size, so a reader must reach
		 * the last byte to find it.
		 */
		std::string BuildLargeInput(size_t size)
		{
			constexpr std::string_view HEAD = "[Big]\r\n";
			constexpr std::string_view TAIL = "[End]\r\nKey=";
			std::string filler = "Filler=";
			filler.append(1000, 'x');
			filler.append("\r\n");

			// Room is kept for the tail and at least one byte of its value
			std::string bytes(HEAD);
			while (bytes.size() + filler.size() + TAIL.size() + 1 <= size)
			{
				bytes.append(filler);
			}

			bytes.append(TAIL);
			bytes.append(size - bytes.size(), 'v');
			return bytes;
		}

		/**
		 * The next number of a fixed sequence, below a count: a 32-bit linear congruential
		 * generator with Numerical Recipes' constants. Not random in any useful sense, and not
		 * meant to be: every run with either compiler builds the same inis, so a failure comes
		 * back. The top 24 bits are used, as the low bits of such a generator repeat quickly.
		 */
		size_t PickNumber(uint32_t& state, size_t count)
		{
			state = state * 1664525u + 1013904223u;
			return (state >> 8) % count;
		}

		/** One of a table's pieces, picked by the sequence. */
		template <size_t Count>
		std::string_view PickPiece(uint32_t& state, std::string_view const (&pieces)[Count])
		{
			return pieces[PickNumber(state, Count)];
		}

		/**
		 * Appends one generated line without its ending: a header (now and then without its
		 * ']'), a key, a comment holding a key, a blank line or a stray one, each indented
		 * or not. One pick per statement, as the order of two calls in one expression is
		 * the compiler's choice and would differ between the two builds.
		 */
		void AppendGeneratedLine(uint32_t& state, std::string& bytes)
		{
			size_t const kind = PickNumber(state, 20);
			bytes.append(PickPiece(state, SPACES));
			if (kind < 5)
			{
				bytes.push_back('[');
				bytes.append(PickPiece(state, HEADER_SPACES));
				bytes.append(PickPiece(state, SECTION_NAMES));
				bytes.append(PickPiece(state, HEADER_SPACES));
				if (PickNumber(state, 10) != 0)
				{
					bytes.push_back(']');
					bytes.append(PickPiece(state, AFTER_HEADERS));
				}
			}
			else if (kind < 15)
			{
				bytes.append(PickPiece(state, KEY_NAMES));
				bytes.append(PickPiece(state, SPACES));
				bytes.push_back('=');
				bytes.append(PickPiece(state, SPACES));
				bytes.append(PickPiece(state, VALUES));
				bytes.append(PickPiece(state, SPACES));
			}
			else if (kind < 17)
			{
				bytes.append(PickPiece(state, COMMENT_MARKS));
				bytes.append(PickPiece(state, KEY_NAMES));
				bytes.push_back('=');
				bytes.append(PickPiece(state, VALUES));
			}
			else if (kind < 18)
			{
				// A blank line: the indentation alone
			}
			else
			{
				bytes.append(PickPiece(state, STRAY_LINES));
			}
		}

		/**
		 * A small generated ini: a few lines with any ending, the last one now and then
		 * without, behind a UTF-8 mark one time in eight. Rarely a UTF-16 mark or a NUL, so
		 * refusals are mixed in with the rest.
		 */
		std::string BuildGeneratedInput(uint32_t& state)
		{
			std::string bytes;
			size_t const start = PickNumber(state, 64);
			if (start < 8)
			{
				bytes.append("\xEF\xBB\xBF");
			}
			else if (start == 8)
			{
				bytes.append("\xFF\xFE");
			}
			else if (start == 9)
			{
				bytes.append("\xFE\xFF");
			}

			size_t const lineCount = PickNumber(state, MAXIMUM_GENERATED_LINES + 1);
			for (size_t index = 0; index < lineCount; ++index)
			{
				AppendGeneratedLine(state, bytes);

				// A missing final newline one time in four
				bool const isLast = index + 1 == lineCount;
				if (isLast && PickNumber(state, 4) == 0)
				{
					continue;
				}

				bytes.append(PickPiece(state, ENDINGS));
			}

			if (PickNumber(state, 64) == 0)
			{
				bytes.insert(PickNumber(state, bytes.size() + 1), 1, '\0');
			}

			return bytes;
		}

		/** Reads a whole file as bytes with the standard library, apart from both readers. */
		bool ReadWholeFile(std::filesystem::path const& path, std::string& outBytes)
		{
			std::ifstream stream(path, std::ios::binary);
			if (!stream)
			{
				return false;
			}

			outBytes.assign(std::istreambuf_iterator<char>(stream), std::istreambuf_iterator<char>());
			return !stream.bad();
		}

		/** Writes bytes to a new file, replacing any there. */
		bool WriteWholeFile(std::filesystem::path const& path, std::string_view bytes)
		{
			// The files written here are at most a little over 1 MiB, which a signed stream
			// size holds, so the cast is exact
			std::ofstream stream(path, std::ios::binary | std::ios::trunc);
			stream.write(bytes.data(), static_cast<std::streamsize>(bytes.size()));
			return stream.good();
		}

		/** What ReadIniFile must give for a file the plugin loads or refuses. */
		IniFileResult ExpectFileResult(bool isLoaded, IniRefusal refusal)
		{
			if (isLoaded)
			{
				return IniFileResult::Read;
			}

			return refusal == IniRefusal::TooLarge ? IniFileResult::TooLarge : IniFileResult::Utf16;
		}

		/**
		 * Writes bytes to a file, reads it through the helper, and checks the result and
		 * the bytes it gave.
		 */
		void CheckFileRead(TestRun& run, std::filesystem::path const& path, std::string const& bytes, IniFileResult expected)
		{
			if (!CHECK(run, WriteWholeFile(path, bytes)))
			{
				return;
			}

			// Filled first, so a result that left it alone would show
			std::string readBytes = "(left over)";
			CHECK_EQUAL(run, OptionsAPI::Detail::ReadIniFile(path.wstring().c_str(), readBytes), expected);
			CHECK_EQUAL(run, readBytes, expected == IniFileResult::Read ? bytes : std::string());
		}

		/** The research's eighteen files and the made-up edge cases. */
		void TestMadeUpInputs(TestRun& run, ParityCounts& counts)
		{
			CompareCases(run, RESEARCH_CASES, counts);
			CompareCases(run, CRAFTED_CASES, counts);

			// Agreeing on every refusal is not enough: a reader refusing everything would agree
			// with a refused input too
			run.BeginCase("Parity: a refused load forgets the file before it");
			IniReader reader;
			std::string value = "(left over)";
			CHECK(run, reader.Load("[Sec]\nKey=a\n"));
			CHECK(run, reader.FindValue("Sec", "Key", HelperMatch::IgnoringCase, value));
			CHECK_EQUAL(run, value, "a");
			CHECK(run, !reader.Load(std::string("\0"sv)));
			CHECK(run, !reader.FindValue("Sec", "Key", HelperMatch::IgnoringCase, value));
			CHECK_EQUAL(run, value, "");

			run.BeginCase("Parity: CutComment");
			for (std::string_view const commentValue : COMMENT_VALUES)
			{
				CHECK_EQUAL(run, OptionsAPI::Detail::CutComment(std::string(commentValue)), CutComment(commentValue));
			}
		}

		/** Inis around the 1 MiB limit, which both must draw at the same byte. */
		void TestLargeInputs(TestRun& run, ParityCounts& counts)
		{
			run.BeginCase("Parity: the helper's limit is the plugin's");
			CHECK_EQUAL(run, OptionsAPI::Detail::MAXIMUM_INI_BYTES, MAXIMUM_INI_BYTES);

			IniReader reader;
			IniDocument document;
			for (size_t const size : { MAXIMUM_INI_BYTES - 1, MAXIMUM_INI_BYTES, MAXIMUM_INI_BYTES + 1 })
			{
				std::string name = "Parity: ";
				name.append(std::to_string(size));
				name.append(" bytes");
				run.BeginCase(name);

				std::string const bytes = BuildLargeInput(size);
				CHECK_EQUAL(run, bytes.size(), size);
				CompareInput(run, reader, document, bytes, counts);

				// The limit itself, as two readers refusing both would agree too
				std::string value;
				CHECK_EQUAL(run, reader.FindValue("End", "Key", HelperMatch::IgnoringCase, value), size <= MAXIMUM_INI_BYTES);
			}
		}

		/** A few thousand small inis from a fixed seed, stopping at the first that differs. */
		void TestGeneratedInputs(TestRun& run, ParityCounts& counts)
		{
			IniReader reader;
			IniDocument document;
			uint32_t state = GENERATOR_SEED;
			for (size_t index = 0; index < GENERATED_INPUT_COUNT; ++index)
			{
				std::string const bytes = BuildGeneratedInput(state);

				// The bytes are in the case's name, so a failure shows the whole ini
				std::string name = "Parity: generated ";
				name.append(std::to_string(index));
				name.append(" ");
				name.append(ShowBytes(bytes));
				run.BeginCase(name);
				if (!CompareInput(run, reader, document, bytes, counts))
				{
					return;
				}
			}
		}

		/** ReadIniFile on real files in a folder of its own under the temporary folder. */
		void TestReadingFiles(TestRun& run)
		{
			run.BeginCase("ReadIniFile: the test folder");
			std::error_code error;
			std::filesystem::path const folder = std::filesystem::temp_directory_path(error) / ("SC4OptionsAPITests-" + std::to_string(GetCurrentProcessId()));
			std::filesystem::create_directories(folder, error);
			if (!CHECK(run, std::filesystem::is_directory(folder, error)))
			{
				return;
			}

			std::filesystem::path const iniPath = folder / "Test.ini";

			run.BeginCase("ReadIniFile: bytes read as they are");
			CheckFileRead(run, iniPath, "\xEF\xBB\xBF[Sec]\r\nKey=a\nOther=\"b\" ; c\r", IniFileResult::Read);
			CheckFileRead(run, iniPath, "", IniFileResult::Read);

			run.BeginCase("ReadIniFile: the 1 MiB limit");
			CheckFileRead(run, iniPath, BuildLargeInput(MAXIMUM_INI_BYTES), IniFileResult::Read);
			CheckFileRead(run, iniPath, BuildLargeInput(MAXIMUM_INI_BYTES + 1), IniFileResult::TooLarge);

			// The size is checked first, as the plugin does
			std::string largeWithNul = BuildLargeInput(MAXIMUM_INI_BYTES + 1);
			largeWithNul[10] = '\0';
			CheckFileRead(run, iniPath, largeWithNul, IniFileResult::TooLarge);

			run.BeginCase("ReadIniFile: UTF-16");
			CheckFileRead(run, iniPath, std::string("\xFF\xFE[\0S\0]\0"sv), IniFileResult::Utf16);
			CheckFileRead(run, iniPath, std::string("[Sec]\nKey=a\0"sv), IniFileResult::Utf16);

			run.BeginCase("ReadIniFile: missing");
			std::string bytes = "(left over)";
			CHECK_EQUAL(run, OptionsAPI::Detail::ReadIniFile((folder / "None.ini").wstring().c_str(), bytes), IniFileResult::Missing);
			CHECK_EQUAL(run, bytes, "");
			CHECK_EQUAL(run, OptionsAPI::Detail::ReadIniFile((folder / "None" / "None.ini").wstring().c_str(), bytes), IniFileResult::Missing);
			CHECK_EQUAL(run, OptionsAPI::Detail::ReadIniFile(nullptr, bytes), IniFileResult::Missing);

			run.BeginCase("ReadIniFile: a folder at the path");
			bytes = "(left over)";
			CHECK_EQUAL(run, OptionsAPI::Detail::ReadIniFile(folder.wstring().c_str(), bytes), IniFileResult::Unreadable);
			CHECK_EQUAL(run, bytes, "");

			// A program holding the file without sharing it stops the read, while one writing
			// it with reading shared, as the plugin's own write does (6.2 rule 11), does not
			std::wstring const widePath = iniPath.wstring();
			if (CHECK(run, WriteWholeFile(iniPath, "[Sec]\nKey=a\n")))
			{
				run.BeginCase("ReadIniFile: a file held without sharing");
				HANDLE const lock = CreateFileW(widePath.c_str(), GENERIC_READ, 0, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
				if (CHECK(run, lock != INVALID_HANDLE_VALUE))
				{
					CHECK_EQUAL(run, OptionsAPI::Detail::ReadIniFile(widePath.c_str(), bytes), IniFileResult::Unreadable);
					CloseHandle(lock);
				}

				run.BeginCase("ReadIniFile: a file open for writing, reading shared");
				HANDLE const writer = CreateFileW(widePath.c_str(), GENERIC_WRITE, FILE_SHARE_READ, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
				if (CHECK(run, writer != INVALID_HANDLE_VALUE))
				{
					CHECK_EQUAL(run, OptionsAPI::Detail::ReadIniFile(widePath.c_str(), bytes), IniFileResult::Read);
					CHECK_EQUAL(run, bytes, "[Sec]\nKey=a\n");
					CloseHandle(writer);
				}
			}

			std::filesystem::remove_all(folder, error);
		}

		/**
		 * The addresses of the helper's constants as this file sees them, in the order of
		 * HELPER_CONSTANT_NAMES.
		 */
		std::vector<void const*> FindHelperConstants(void)
		{
			return {
				&OptionsAPI::Detail::MAXIMUM_INI_BYTES,
				&OptionsAPI::Detail::READ_CHUNK_BYTES,
				&OptionsAPI::Detail::UTF8_MARK,
				&OptionsAPI::Detail::UTF16_LITTLE_ENDIAN_MARK,
				&OptionsAPI::Detail::UTF16_BIG_ENDIAN_MARK,
				&OptionsAPI::Detail::SPACES_AND_TABS,
				&OptionsAPI::Detail::COMMENT_STARTS,
			};
		}

		/**
		 * Each of the helper's constants is one object in the whole program, at the same
		 * address here as in HelperCompileCheck17.cpp, as a mod including the helper in two
		 * files needs. A plain constexpr constant at namespace scope is a copy per file, and
		 * the helper's inline functions, one definition shared by every file, would each use
		 * their own file's copy, which the one-definition rule does not allow.
		 */
		void TestSharedConstants(TestRun& run)
		{
			run.BeginCase("Helper: one object for each constant in every file");
			std::vector<void const*> const here = FindHelperConstants();
			std::vector<void const*> const there = FindHelperConstants17();
			if (!CHECK_EQUAL(run, there.size(), std::size(HELPER_CONSTANT_NAMES)) || !CHECK_EQUAL(run, here.size(), std::size(HELPER_CONSTANT_NAMES)))
			{
				return;
			}

			// Checked one by one, so a failure names the constant
			for (size_t index = 0; index < here.size(); ++index)
			{
				run.Check(here[index] == there[index], HELPER_CONSTANT_NAMES[index], __FILE__, __LINE__);
			}
		}
	}

	//// Public API

	void RunHelperParityTests(TestRun& run)
	{
		ParityCounts counts;
		TestMadeUpInputs(run, counts);
		TestLargeInputs(run, counts);
		TestGeneratedInputs(run, counts);
		TestReadingFiles(run);
		TestSharedConstants(run);
		PrintCounts("HelperParity", counts);
	}

	void RunCorpusTests(TestRun& run, std::filesystem::path const& folder)
	{
		// Sorted, so every run walks the files in the same order. The error code keeps a
		// folder that cannot be listed from throwing; it shows as a corpus of no files.
		std::error_code error;
		std::vector<std::filesystem::path> paths;
		for (std::filesystem::directory_entry const& entry : std::filesystem::directory_iterator(folder, error))
		{
			// The path's parts are read as UTF-8, never through string(): MSVC converts that to
			// the ANSI code page and throws for a name the page cannot hold, such as a Chinese
			// mod's ini on code page 1252, which ended the whole run. A char may read any
			// object's bytes, so the char8_t text is viewed as the chars IsSameName takes.
			std::u8string const extension = entry.path().extension().u8string();
			if (entry.is_regular_file(error) && IsSameName(std::string_view(reinterpret_cast<char const*>(extension.data()), extension.size()), ".ini", NameMatch::IgnoringCase))
			{
				paths.push_back(entry.path());
			}
		}

		std::sort(paths.begin(), paths.end());

		// A folder without one ini proves nothing, which must not pass as a corpus agreeing
		run.BeginCase("Corpus: the folder holds inis");
		CHECK(run, !paths.empty());

		ParityCounts counts;
		IniReader reader;
		IniDocument document;
		for (std::filesystem::path const& path : paths)
		{
			// UTF-8 as above, and copied as the chars a case name is held in
			std::u8string const fileName = path.filename().u8string();
			std::string name = "Corpus: ";
			name.append(reinterpret_cast<char const*>(fileName.data()), fileName.size());
			run.BeginCase(name);

			std::string bytes;
			if (!CHECK(run, ReadWholeFile(path, bytes)))
			{
				continue;
			}

			// ReadIniFile must give the same bytes, or refuse the file for the reason the
			// plugin does
			IniDocument loaded;
			IniRefusal refusal = IniRefusal::None;
			bool const isLoaded = loaded.Load(bytes, refusal);
			std::string helperBytes;
			CHECK_EQUAL(run, OptionsAPI::Detail::ReadIniFile(path.wstring().c_str(), helperBytes), ExpectFileResult(isLoaded, refusal));
			if (isLoaded)
			{
				CHECK_EQUAL(run, helperBytes, bytes);

				// The editor keeps every byte it does not edit (6.2 rule 3), so a real file
				// round-trips untouched
				CHECK_EQUAL(run, loaded.Save(), bytes);
			}

			CompareInput(run, reader, document, bytes, counts);
		}

		PrintCounts("Corpus", counts);
	}
}
