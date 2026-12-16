/*
 * SC4 Options API - a mod's settings, read the way the Mod Options window reads them
 *
 * Copyright (C) 2026 aspctt
 * SPDX-License-Identifier: MIT
 *
 * Permission is hereby granted, free of charge, to any person obtaining a copy
 * of this software and associated documentation files (the "Software"), to deal
 * in the Software without restriction, including without limitation the rights
 * to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
 * copies of the Software, and to permit persons to whom the Software is
 * furnished to do so, subject to the following conditions:
 *
 * The above copyright notice and this permission notice shall be included in all
 * copies or substantial portions of the Software.
 *
 * THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
 * IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
 * FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
 * AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
 * LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
 * OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE
 * SOFTWARE.
 */

#pragma once

//// Dependencies

#include <windows.h>

#include <stddef.h>

#include <string>
#include <string_view>
#include <utility>
#include <vector>

/**
 * The helper a DLL mod compiles in to read its settings from its own ini and offer them
 * in the Mod Options window (docs/mod-options.md 5). Header-only, C++17 and <windows.h>,
 * so any mod can copy it unchanged; MIT allows closed-source mods too.
 *
 * So far it holds only the reader and the launch switch matching, in OptionsAPI::Detail,
 * which nothing outside the helper should call. The public ModSettings class of
 * docs/mod-options.md 5.1 is added on top of them in plan step 8.
 *
 * The reader keeps the plugin's own rules (docs/mod-options.md 6.2 rules 1 to 5) rather
 * than GetPrivateProfileStringW's, which strips quotes, misses a section on the first
 * line behind a byte order mark and reads UTF-8 without a mark in the ANSI code page.
 * That way a mod runs on the value the page shows. It is written apart from the plugin's
 * editor, which is LGPL, and tests/HelperParityTests.cpp runs both over the same bytes
 * and fails on any value they read differently.
 */
namespace OptionsAPI
{
	namespace Detail
	{
		//// Types

		/** What reading an ini file found. */
		enum class IniFileResult
		{
			// The bytes were read, and IniReader::Load takes them
			Read,

			// No file at the path, or no folder for it
			Missing,

			// Anything else that stops the read: access denied, a program holding the file
			// without sharing it, a folder at the path
			Unreadable,

			// Over MAXIMUM_INI_BYTES, which the plugin does not read either
			TooLarge,

			// A UTF-16 byte order mark (FF FE or FE FF) or any NUL byte, which the plugin
			// refuses too
			Utf16,
		};

		/**
		 * How names compare (docs/mod-options.md 2.3). An enum rather than a bool, so a call
		 * says which it asks for. The plugin has its own of the same name; the helper shares
		 * no code with it, as one is MIT and the other LGPL.
		 */
		enum class NameMatch
		{
			// ASCII letters compare ignoring their case, every other byte exactly: the default
			IgnoringCase,

			// Every byte compares exactly, as a declaration's MatchCase=yes asks
			WithCase,
		};

		/** One line that can matter to a value: a section header or a key. */
		struct IniEntry
		{
			bool isHeader = false;

			// A header's name, the bytes between '[' and the first ']' untrimmed, so
			// "[ Sec ]" is not [Sec]. A key's name, the bytes before the first '=' trimmed.
			std::string name;

			// Whether anything but spaces and tabs follows a header's ']'. Such a header ends
			// the section above it like any other, but the plugin never reads its keys, so
			// neither does the helper.
			bool hasTextAfterBracket = false;

			// A key's value: everything after the first '=', trimmed, comments and quotes
			// included
			std::string value;
		};

		/** An ini's headers and keys, read from bytes, to find values in. */
		class IniReader
		{
		public:
			/**
			 * Reads bytes as an ini. False, holding nothing, for bytes the plugin
			 * refuses: TooLarge or Utf16.
			 */
			bool Load(std::string const& bytes);

			/**
			 * The value of a key in a section, trimmed: the first such key under the first
			 * header named exactly as the section. False, with outValue empty, when that
			 * section is missing or lacks the key. Section and key names are compared as the
			 * match says, and as they are given: a name with a space at either end is not
			 * trimmed to find a key without one.
			 */
			bool FindValue(std::string const& section, std::string const& key, NameMatch match, std::string& outValue) const;

		private:
			// Headers and keys in file order. Blank, comment and stray lines are left out, as
			// they neither hold a value nor end a section.
			std::vector<IniEntry> entries;
		};

		/** How a launch switch was given. */
		enum class SwitchForm
		{
			// Not on the command line
			Missing,

			// As -Name alone, with nothing after it
			Bare,

			// As -Name:value
			Value,
		};

		//// Constants

		// Every constant is inline (C++17), so a mod that includes the helper in several .cpp
		// files has one object of each. A plain constexpr at namespace scope is a copy per
		// file, and the inline functions below, the same definition in every file, would then
		// each use another copy, which the one-definition rule does not allow.

		// The largest file read, as in the plugin (6.2 rule 1); no mod studied ships one over
		// 8 KiB
		inline constexpr size_t MAXIMUM_INI_BYTES = 1024 * 1024;

		// How much ReadIniFile reads at a time, so a file far over the limit costs one chunk
		// past it rather than its whole size. A DWORD, the type ReadFile counts in.
		inline constexpr DWORD READ_CHUNK_BYTES = 64 * 1024;

		// The UTF-8 byte order mark, which is skipped, and the UTF-16 ones, which are refused
		inline constexpr std::string_view UTF8_MARK = "\xEF\xBB\xBF";
		inline constexpr std::string_view UTF16_LITTLE_ENDIAN_MARK = "\xFF\xFE";
		inline constexpr std::string_view UTF16_BIG_ENDIAN_MARK = "\xFE\xFF";

		// What trimming removes: spaces and tabs only, so a lone '\r' stays text as in the
		// plugin
		inline constexpr std::string_view SPACES_AND_TABS = " \t";

		// Where a comment after a value starts, for a mod that cuts comments
		inline constexpr std::string_view COMMENT_STARTS = ";#";

		//// Private Functions

		/** Whether text starts with the given bytes; std::string_view::starts_with is C++20. */
		inline bool StartsWith(std::string_view text, std::string_view start)
		{
			return text.substr(0, start.size()) == start;
		}

		/** Text without spaces and tabs at either end. */
		inline std::string_view TrimSpaces(std::string_view text)
		{
			size_t const first = text.find_first_not_of(SPACES_AND_TABS);
			if (first == std::string_view::npos)
			{
				return std::string_view();
			}

			return text.substr(first, text.find_last_not_of(SPACES_AND_TABS) - first + 1);
		}

		/**
		 * An ASCII letter in lower case, any other byte as it is: '@', '[', '`' and '{' next
		 * to the letters, and every byte above 0x7F, so UTF-8 and ANSI letters never fold.
		 */
		inline char FoldCase(char character)
		{
			if (character < 'A' || character > 'Z')
			{
				return character;
			}

			// An upper-case ASCII letter moved to its lower-case twin is still ASCII, so the
			// int the arithmetic gives fits a char exactly
			return static_cast<char>(character - 'A' + 'a');
		}

		/**
		 * Whether two names are equal under a match. Only ASCII letters fold, so UTF-8
		 * names compare exactly, as in the plugin.
		 */
		inline bool IsSameName(std::string_view first, std::string_view second, NameMatch match)
		{
			if (match == NameMatch::WithCase)
			{
				return first == second;
			}

			if (first.size() != second.size())
			{
				return false;
			}

			for (size_t index = 0; index < first.size(); ++index)
			{
				if (FoldCase(first[index]) != FoldCase(second[index]))
				{
					return false;
				}
			}

			return true;
		}

		/**
		 * Whether bytes are an ini the plugin reads: Read, TooLarge or Utf16, the size
		 * checked first as the plugin does.
		 */
		inline IniFileResult CheckIniBytes(std::string_view bytes)
		{
			if (bytes.size() > MAXIMUM_INI_BYTES)
			{
				return IniFileResult::TooLarge;
			}

			// ASCII text in UTF-16 has a NUL in every other byte, so any NUL counts as UTF-16
			bool const hasUtf16Mark = StartsWith(bytes, UTF16_LITTLE_ENDIAN_MARK) || StartsWith(bytes, UTF16_BIG_ENDIAN_MARK);
			if (hasUtf16Mark || bytes.find('\0') != std::string_view::npos)
			{
				return IniFileResult::Utf16;
			}

			return IniFileResult::Read;
		}

		/**
		 * Reads one line, its ending removed, into an entry (6.2 rule 5). False for a line that
		 * is no header or key: blank, a comment (';' or '#' first), a '[' without a ']' after
		 * it, no '=', or nothing but spaces before the '='.
		 */
		inline bool ReadIniLine(std::string_view line, IniEntry& outEntry)
		{
			size_t const first = line.find_first_not_of(SPACES_AND_TABS);
			if (first == std::string_view::npos || line[first] == ';' || line[first] == '#')
			{
				return false;
			}

			// A '[' line is a header or nothing, never a key, even with an '=' in it
			if (line[first] == '[')
			{
				size_t const close = line.find(']', first + 1);
				if (close == std::string_view::npos)
				{
					return false;
				}

				outEntry.isHeader = true;
				outEntry.name = std::string(line.substr(first + 1, close - first - 1));
				outEntry.hasTextAfterBracket = !TrimSpaces(line.substr(close + 1)).empty();
				return true;
			}

			size_t const equals = line.find('=');
			if (equals == std::string_view::npos)
			{
				return false;
			}

			std::string_view const name = TrimSpaces(line.substr(0, equals));
			if (name.empty())
			{
				return false;
			}

			outEntry.name = std::string(name);
			outEntry.value = std::string(TrimSpaces(line.substr(equals + 1)));
			return true;
		}

		/**
		 * Whether a byte starts a launch switch, as the game's switch characters '/', '-'
		 * and '\' do.
		 */
		inline bool IsSwitchStart(char character)
		{
			return character == '-' || character == '/' || character == '\\';
		}

		/** Whether a byte is a quote the game cuts from a launch switch value's ends. */
		inline bool IsSwitchQuote(char character)
		{
			return character == '"' || character == '\'';
		}

		//// Public API

		/**
		 * Reads a whole file as bytes. outBytes holds them only for Read; it is empty for any
		 * other result, so a refused file is never half used.
		 */
		inline IniFileResult ReadIniFile(wchar_t const* path, std::string& outBytes)
		{
			outBytes.clear();
			if (path == nullptr)
			{
				return IniFileResult::Missing;
			}

			// Shared for reading, writing and deleting, so a file another program has open,
			// even one writing it, can still be read
			HANDLE const file = CreateFileW(path, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
			if (file == INVALID_HANDLE_VALUE)
			{
				DWORD const error = GetLastError();
				bool const isMissing = error == ERROR_FILE_NOT_FOUND || error == ERROR_PATH_NOT_FOUND;
				return isMissing ? IniFileResult::Missing : IniFileResult::Unreadable;
			}

			// Read in chunks up to the end of the file, stopping once past the limit, rather
			// than trusting a size taken before the read that another program could change
			std::string bytes;
			bool isReadToEnd = false;
			while (!isReadToEnd && bytes.size() <= MAXIMUM_INI_BYTES)
			{
				// Read straight into the string, then cut it to what arrived. A read of nothing
				// is the end of the file.
				size_t const readSoFar = bytes.size();
				bytes.resize(readSoFar + READ_CHUNK_BYTES);
				DWORD readCount = 0;
				if (!ReadFile(file, &bytes[readSoFar], READ_CHUNK_BYTES, &readCount, nullptr))
				{
					CloseHandle(file);
					return IniFileResult::Unreadable;
				}

				bytes.resize(readSoFar + readCount);
				isReadToEnd = readCount == 0;
			}

			CloseHandle(file);

			IniFileResult const result = CheckIniBytes(bytes);
			if (result == IniFileResult::Read)
			{
				outBytes = std::move(bytes);
			}

			return result;
		}

		/**
		 * A value as a mod that cuts comments reads it (CommentsAfterValues=Keep): up to
		 * its first ';' or '#', trimmed.
		 */
		inline std::string CutComment(std::string const& value)
		{
			std::string_view const text = value;
			return std::string(TrimSpaces(text.substr(0, text.find_first_of(COMMENT_STARTS))));
		}

		inline bool IniReader::Load(std::string const& bytes)
		{
			// Emptied first, so a refused file leaves nothing to find rather than the file
			// loaded before it
			entries.clear();
			if (CheckIniBytes(bytes) != IniFileResult::Read)
			{
				return false;
			}

			// The mark is no part of the first line, so a header right behind it counts
			std::string_view text = bytes;
			if (StartsWith(text, UTF8_MARK))
			{
				text.remove_prefix(UTF8_MARK.size());
			}

			// Lines end at each '\n'. One '\r' right before it belongs to a CRLF ending; any
			// other '\r', a last line's included, stays part of the text, as in the plugin.
			while (!text.empty())
			{
				size_t const lineEnd = text.find('\n');
				std::string_view line = text.substr(0, lineEnd);
				text.remove_prefix(lineEnd == std::string_view::npos ? text.size() : lineEnd + 1);
				if (lineEnd != std::string_view::npos && !line.empty() && line.back() == '\r')
				{
					line.remove_suffix(1);
				}

				IniEntry entry;
				if (ReadIniLine(line, entry))
				{
					entries.push_back(std::move(entry));
				}
			}

			return true;
		}

		inline bool IniReader::FindValue(std::string const& section, std::string const& key, NameMatch match, std::string& outValue) const
		{
			outValue.clear();

			// Only the first header named exactly as the section counts, and its keys run to
			// the next header of any kind. A second section of the same name is a duplicate
			// readers disagree on, so the plugin reads the first and so does the helper.
			bool isInSection = false;
			for (IniEntry const& entry : entries)
			{
				if (entry.isHeader)
				{
					// The first exact section ended without the key, and no later one counts
					if (isInSection)
					{
						return false;
					}

					isInSection = !entry.hasTextAfterBracket && IsSameName(entry.name, section, match);
					continue;
				}

				if (isInSection && IsSameName(entry.name, key, match))
				{
					outValue = entry.value;
					return true;
				}
			}

			return false;
		}

		/*
		 * A launch switch such as -VSync:off, matched against the game's own split command
		 * line (docs/mod-options.md 2.5 and 5.2). The game's matching is read from SimCity 4
		 * 641, not guessed: IsSwitchPresent(cIGZString const&, cIGZString&, bool) at 0x9143CB
		 * for a value, and GetIndexOfSwitch(cIGZString const&, int32_t) at 0x914001 for a bare
		 * switch. The helper cannot call those itself: they are overloads, which MinGW lays out
		 * in other vtable slots than the game, so a mod built with MinGW would call the wrong
		 * method. It copies their rules instead, over argc() and argv(i), which sit at the same
		 * slots for both compilers.
		 *
		 * The rules, as the game has them:
		 * - A switch starts with '-', '/' or '\' (IsSwitchStart). The arguments are walked from
		 *   argv[0], which is the exe's path and never matches, and the first match wins.
		 * - The name compares ignoring the case of ASCII letters and must be whole: -VSyncX
		 *   and -V are not VSync. A value follows a ':' right after the name and keeps its
		 *   case; -VSync=off and -VSync off give no value.
		 * - -VSync: gives nothing at all, as the value form needs at least one byte after the
		 *   ':' and the bare form an exact name.
		 * - Quotes: when a value starts and ends with '"' or '\'', in any pairing, one byte is
		 *   cut from each end, so -VSync:"off" is off and -VSync:"" is empty.
		 * - A value that is one quote alone makes the game's function throw a C++ exception
		 *   (it cuts two bytes from one). The helper gives no value instead.
		 */

		/**
		 * The value of the first -name:value argument, its outer quotes cut, as the game's
		 * IsSwitchPresent(name, value, true) gives it. False, with outValue left alone as the
		 * game leaves it, when there is none.
		 */
		inline bool FindSwitchValue(std::vector<std::string> const& arguments, std::string_view name, std::string& outValue)
		{
			if (name.empty())
			{
				return false;
			}

			for (std::string const& argument : arguments)
			{
				// A switch byte, the name, ':' and at least one byte of value
				if (argument.size() < name.size() + 3 || !IsSwitchStart(argument[0]) || argument[name.size() + 1] != ':')
				{
					continue;
				}

				if (!IsSameName(std::string_view(argument).substr(1, name.size()), name, NameMatch::IgnoringCase))
				{
					continue;
				}

				// The game throws on a lone quote and stops looking, so no later argument counts
				std::string_view value = std::string_view(argument).substr(name.size() + 2);
				if (value.size() == 1 && IsSwitchQuote(value[0]))
				{
					return false;
				}

				if (value.size() >= 2 && IsSwitchQuote(value.front()) && IsSwitchQuote(value.back()))
				{
					value = value.substr(1, value.size() - 2);
				}

				outValue = std::string(value);
				return true;
			}

			return false;
		}

		/**
		 * Whether an argument is exactly -name, case ignored, as the game's
		 * GetIndexOfSwitch(name, 0) finds it.
		 */
		inline bool HasBareSwitch(std::vector<std::string> const& arguments, std::string_view name)
		{
			if (name.empty())
			{
				return false;
			}

			for (std::string const& argument : arguments)
			{
				if (argument.size() == name.size() + 1 && IsSwitchStart(argument[0]) && IsSameName(std::string_view(argument).substr(1), name, NameMatch::IgnoringCase))
				{
					return true;
				}
			}

			return false;
		}

		/**
		 * How a switch was given: a value wins over a bare form anywhere on the line, as the
		 * design reads the game's two overloads in that order (2.5). outValue holds the value
		 * for Value and is emptied otherwise.
		 */
		inline SwitchForm FindLaunchSwitch(std::vector<std::string> const& arguments, std::string_view name, std::string& outValue)
		{
			outValue.clear();
			if (FindSwitchValue(arguments, name, outValue))
			{
				return SwitchForm::Value;
			}

			return HasBareSwitch(arguments, name) ? SwitchForm::Bare : SwitchForm::Missing;
		}
	}
}
