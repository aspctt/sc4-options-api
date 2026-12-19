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

#include <stdint.h>

#include <string>
#include <string_view>

/**
 * Text between the plugin and Windows. The plugin keeps paths and names as UTF-8, as the
 * window shows them and Pending.ini stores them; Windows' wide calls take UTF-16, and the
 * game hands out its paths as UTF-8 (GameTextToUtf8).
 */
namespace optionsapi
{
	//// Public API

	/**
	 * UTF-8 as UTF-16, for Windows' wide calls. Invalid UTF-8 comes out as U+FFFD, so a
	 * damaged path names no file rather than another one.
	 */
	std::wstring WidenUtf8(std::string_view text);

	/** UTF-16 from Windows as UTF-8. An unpaired surrogate comes out as U+FFFD. */
	std::string NarrowToUtf8(std::wstring_view text);

	/** Text in the ANSI code page as UTF-8. */
	std::string AnsiToUtf8(std::string_view text);

	/**
	 * A path text from the game as UTF-8. The game keeps its folder and library paths in UTF-8
	 * on NT (code page 8 of its own conversions: 0x5F9D70 stores the user folder so, and the
	 * Plugins listing and the COM loader convert to and from it), so valid UTF-8 is taken as
	 * it is; anything else is read as ANSI, as a raw -UserDir can be.
	 */
	std::string GameTextToUtf8(std::string_view text);

	/** The part of a path after its last '\' or '/', or the whole text without either. */
	std::string_view FileNameOf(std::string_view path);

	/**
	 * Whether two paths are the same text the way NTFS compares names: ordinal, ignoring case
	 * (CompareStringOrdinal). Separators are not folded, so callers compare full paths that
	 * Windows or the game wrote out the same way.
	 */
	bool IsSamePathText(std::string_view first, std::string_view second);

	/**
	 * A Windows error in a few plain words for the page, such as "access denied" or "the file
	 * is in use", ending with the code: "access denied (error 5)". FormatMessage is not used,
	 * as its text follows the system's language and ends with a full stop and a line break.
	 */
	std::string DescribeWindowsError(uint32_t error);

	/**
	 * The same words for a reason that already sits in brackets, with the code after a comma,
	 * so no bracket opens inside another: "the backup could not be made (access denied, error
	 * 5)". An error without words of its own is "Windows error 1234".
	 */
	std::string DescribeWindowsErrorInsideBrackets(uint32_t error);
}
