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

// MinGW's headers hide Vista's calls, CompareStringOrdinal among them, unless told the oldest
// Windows is Vista or later, and some of its builds default to XP. MSVC's SDK headers default
// to the newest version, so only MinGW is told, and only when the build said nothing. It must
// come before the first header, which fixes the default otherwise.
#if defined(__MINGW32__) && !defined(_WIN32_WINNT)
#define _WIN32_WINNT 0x0600
#endif

#include "WindowsText.h"

#include <windows.h>

#include <limits.h>

namespace optionsapi
{
	//// Types

	namespace
	{
		/** A Windows error code and the few words the page says for it. */
		struct ErrorWords
		{
			uint32_t error = 0;
			std::string_view words;
		};
	}

	//// Constants

	namespace
	{
		// The errors a file write meets in practice, in the player's words. The codes are
		// written as numbers, as winerror.h's macros are long constants that would need a
		// cast each to sit in a uint32_t table; the comment names each one.
		constexpr ErrorWords ERROR_WORDS[] = {
			// ERROR_FILE_NOT_FOUND and ERROR_PATH_NOT_FOUND
			{ 2u, "the file was not found" },
			{ 3u, "the file was not found" },

			// ERROR_ACCESS_DENIED
			{ 5u, "access denied" },

			// ERROR_WRITE_PROTECT
			{ 19u, "the disk is write-protected" },

			// ERROR_SHARING_VIOLATION and ERROR_LOCK_VIOLATION
			{ 32u, "the file is in use" },
			{ 33u, "part of the file is locked" },

			// ERROR_HANDLE_DISK_FULL and ERROR_DISK_FULL
			{ 39u, "the disk is full" },
			{ 112u, "the disk is full" },

			// ERROR_FILE_EXISTS and ERROR_ALREADY_EXISTS
			{ 80u, "a file of that name exists" },
			{ 183u, "a file of that name exists" },

			// ERROR_INVALID_USER_BUFFER, which a write of more than the system can take at once
			// gives
			{ 1784u, "the data was not accepted" },
		};

		// The words for any other error, which the code after them still tells apart
		constexpr std::string_view OTHER_ERROR_WORDS = "Windows error";

		// What ends a folder's name in a path: Windows writes backslashes, but takes either
		constexpr std::string_view PATH_SEPARATORS = "\\/";
	}

	//// Private Functions

	namespace
	{
		/**
		 * Text in a code page as UTF-16. False, leaving the output empty, when Windows refuses
		 * it: under MB_ERR_INVALID_CHARS that is any invalid sequence; without it invalid bytes
		 * come out as U+FFFD instead. Empty text is empty, which Windows would call an error.
		 */
		bool WidenFromCodePage(UINT codePage, DWORD flags, std::string_view text, std::wstring& outWide)
		{
			outWide.clear();
			if (text.empty())
			{
				return true;
			}

			// Windows takes lengths as ints. No path or name comes near 2 GiB, and refusing one
			// that does names no file, where a cut one could name another. INT_MAX is positive,
			// so its cast to size_t is exact.
			if (text.size() > static_cast<size_t>(INT_MAX))
			{
				return false;
			}

			// The size was checked against INT_MAX just above, so the cast is exact
			int const length = static_cast<int>(text.size());
			int const wideLength = MultiByteToWideChar(codePage, flags, text.data(), length, nullptr, 0);
			if (wideLength <= 0)
			{
				return false;
			}

			// The length is positive, so the cast to size_t is exact
			outWide.assign(static_cast<size_t>(wideLength), L'\0');
			if (MultiByteToWideChar(codePage, flags, text.data(), length, outWide.data(), wideLength) != wideLength)
			{
				outWide.clear();
				return false;
			}

			return true;
		}

		/** The page's words for an error, or nothing for one without words of its own. */
		std::string_view FindErrorWords(uint32_t error)
		{
			for (ErrorWords const& known : ERROR_WORDS)
			{
				if (known.error == error)
				{
					return known.words;
				}
			}

			return std::string_view();
		}
	}

	//// Public API

	std::wstring WidenUtf8(std::string_view text)
	{
		// Without MB_ERR_INVALID_CHARS, Windows (Vista and later) turns each invalid sequence
		// into U+FFFD rather than dropping it, so a damaged path keeps its length and names no
		// real file
		std::wstring wide;
		WidenFromCodePage(CP_UTF8, 0, text, wide);
		return wide;
	}

	std::string NarrowToUtf8(std::wstring_view text)
	{
		// Windows takes lengths as ints, as above; INT_MAX is positive, so its cast to size_t
		// is exact
		if (text.empty() || text.size() > static_cast<size_t>(INT_MAX))
		{
			return std::string();
		}

		// The size was checked against INT_MAX just above, so the cast is exact. CP_UTF8 takes
		// no default character, so both of those arguments stay null; without
		// WC_ERR_INVALID_CHARS an unpaired surrogate comes out as U+FFFD.
		int const length = static_cast<int>(text.size());
		int const narrowLength = WideCharToMultiByte(CP_UTF8, 0, text.data(), length, nullptr, 0, nullptr, nullptr);
		if (narrowLength <= 0)
		{
			return std::string();
		}

		// The length is positive, so the cast to size_t is exact
		std::string narrow(static_cast<size_t>(narrowLength), '\0');
		if (WideCharToMultiByte(CP_UTF8, 0, text.data(), length, narrow.data(), narrowLength, nullptr, nullptr) != narrowLength)
		{
			return std::string();
		}

		return narrow;
	}

	std::string AnsiToUtf8(std::string_view text)
	{
		// Through UTF-16, as Windows converts between code pages only by way of it. Every byte
		// of a single-byte code page maps to a character, so only a DBCS lead byte left
		// without its second byte comes out as a default character.
		std::wstring wide;
		WidenFromCodePage(CP_ACP, 0, text, wide);
		return NarrowToUtf8(wide);
	}

	std::string GameTextToUtf8(std::string_view text)
	{
		// Under MB_ERR_INVALID_CHARS Windows refuses every sequence that is not UTF-8, overlong
		// forms and encoded surrogates included, so a text it takes is kept byte for byte.
		// Reading valid UTF-8 as ANSI instead would encode every letter past ASCII twice and
		// name a folder that does not exist. Text that is not UTF-8 came in raw, as a -UserDir
		// typed in the system's code page can, and only ANSI can still read it.
		std::wstring wide;
		if (WidenFromCodePage(CP_UTF8, MB_ERR_INVALID_CHARS, text, wide))
		{
			return std::string(text);
		}

		return AnsiToUtf8(text);
	}

	std::string_view FileNameOf(std::string_view path)
	{
		size_t const separator = path.find_last_of(PATH_SEPARATORS);
		return separator == std::string_view::npos ? path : path.substr(separator + 1);
	}

	bool IsSamePathText(std::string_view first, std::string_view second)
	{
		// Both texts must be valid UTF-8 to compare as Windows compares names: widened without
		// MB_ERR_INVALID_CHARS, two different damaged paths would both turn into U+FFFD and
		// compare equal. A damaged one compares byte for byte instead, so it equals only
		// itself.
		std::wstring firstWide;
		std::wstring secondWide;
		if (!WidenFromCodePage(CP_UTF8, MB_ERR_INVALID_CHARS, first, firstWide) || !WidenFromCodePage(CP_UTF8, MB_ERR_INVALID_CHARS, second, secondWide))
		{
			return first == second;
		}

		// Ordinal and ignoring case, as NTFS compares names: its upper-case table, not the
		// user's language. The widened lengths are at most the UTF-8 lengths, which
		// WidenFromCodePage held to INT_MAX, so the casts are exact.
		return CompareStringOrdinal(firstWide.data(), static_cast<int>(firstWide.size()), secondWide.data(), static_cast<int>(secondWide.size()), TRUE) == CSTR_EQUAL;
	}

	std::string DescribeWindowsError(uint32_t error)
	{
		std::string_view const words = FindErrorWords(error);
		std::string description(words.empty() ? OTHER_ERROR_WORDS : words);
		description.append(" (error ");
		description.append(std::to_string(error));
		description.push_back(')');
		return description;
	}

	std::string DescribeWindowsErrorInsideBrackets(uint32_t error)
	{
		// An error without words of its own reads "Windows error 1234": "Windows error, error
		// 1234" would say "error" twice and read as two things
		std::string_view const words = FindErrorWords(error);
		if (words.empty())
		{
			std::string description(OTHER_ERROR_WORDS);
			description.push_back(' ');
			description.append(std::to_string(error));
			return description;
		}

		std::string description(words);
		description.append(", error ");
		description.append(std::to_string(error));
		return description;
	}
}
