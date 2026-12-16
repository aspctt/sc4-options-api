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

/*
 * Compiled as C++17, the oldest standard include/OptionsAPIModSettings.h promises, so a
 * mod built with it can include the helper. Most of it never runs: the file only has to
 * compile without a warning under the test build's flags, calling each function of the
 * helper so every call compiles as a mod would write it. The one function that runs gives
 * the parity tests the addresses of the helper's constants, as this second file that
 * includes the helper sees them.
 */

//// Dependencies

// Taken back for this file alone, as a mod need not define either: the helper must then
// compile with the whole of <windows.h>, and under MSVC with its min and max macros too
// (MinGW's <windows.h> leaves them out of C++)
#undef NOMINMAX
#undef WIN32_LEAN_AND_MEAN

#include "OptionsAPIModSettings.h"

#include <string>
#include <vector>

//// Constants

// The test project sets C++17 for this file alone, and a change that lost that setting
// would let C++20 code into the helper unseen. MSVC reports its standard in _MSVC_LANG,
// since its __cplusplus stays 199711L without /Zc:__cplusplus.
#if defined(_MSVC_LANG)
static_assert(_MSVC_LANG == 201703L, "HelperCompileCheck17.cpp must be compiled as C++17");
#else
static_assert(__cplusplus == 201703L, "HelperCompileCheck17.cpp must be compiled as C++17");
#endif

namespace optionsapi
{
	//// Public API

	// Declared here rather than in a header, as nothing calls it: it only has to compile
	bool UseHelperReader17(void);

	// Reads a value the way a mod's settings will: the file, its bytes, one key, its comment cut
	bool UseHelperReader17(void)
	{
		std::string bytes;
		OptionsAPI::Detail::IniFileResult const result = OptionsAPI::Detail::ReadIniFile(L"SC4ExampleMod.ini", bytes);
		if (result != OptionsAPI::Detail::IniFileResult::Read)
		{
			return false;
		}

		OptionsAPI::Detail::IniReader reader;
		std::string value;
		if (!reader.Load(bytes) || !reader.FindValue("ExampleMod", "Theme", OptionsAPI::Detail::NameMatch::IgnoringCase, value))
		{
			return false;
		}

		return !OptionsAPI::Detail::CutComment(value).empty();
	}

	// Declared here rather than in a header, as nothing calls it: it only has to compile
	bool UseHelperSwitches17(void);

	// Reads a launch switch the way a mod's settings will, from arguments as argv gives them
	bool UseHelperSwitches17(void)
	{
		std::vector<std::string> const arguments = { "SimCity 4.exe", "-VSync:off" };
		std::string value;
		return OptionsAPI::Detail::FindLaunchSwitch(arguments, "VSync", value) == OptionsAPI::Detail::SwitchForm::Value;
	}

	// Declared here and again in HelperParityTests.cpp, its only caller, rather than in a header
	std::vector<void const*> FindHelperConstants17(void);

	/**
	 * The addresses of the helper's constants as this file sees them, in the order of
	 * HELPER_CONSTANT_NAMES in HelperParityTests.cpp, which checks that its own are the
	 * same objects: inline variables, one in the whole program however many files include
	 * the helper.
	 */
	std::vector<void const*> FindHelperConstants17(void)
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
}
