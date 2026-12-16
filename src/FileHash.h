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

#include <string>
#include <string_view>

/**
 * SHA-256 through Windows' CNG, for a declaration's DllSha256 (docs/mod-options.md 4.3): the
 * builds of a DLL without a version resource that a built-in entry was checked against, such
 * as Department of Efficiency's. Only entries that list hashes ask, so most DLLs are never
 * read whole.
 */
namespace optionsapi
{
	//// Public API

	/**
	 * A file's SHA-256 as 64 lower-case hexadecimal digits. False when it cannot be read
	 * or hashed.
	 */
	bool HashFileSha256(std::wstring const& path, std::string& outHex);

	/** The SHA-256 of bytes in memory, as above. False when CNG cannot hash. */
	bool HashBytesSha256(std::string_view bytes, std::string& outHex);
}
