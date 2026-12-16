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

#include "FileHash.h"
#include "TestHarness.h"

#include <windows.h>

#include <string>
#include <string_view>

/*
 * SHA-256 through CNG (docs/mod-options.md 4.3, DllSha256): bytes in memory and files in the
 * temp folder against the published test vectors of FIPS 180-2, and the edges of the 64 KiB
 * chunks a file is read in. Each file is named after this process, so two runs at once do
 * not share one, and is deleted after its case.
 */
namespace optionsapi
{
	//// Types

	namespace
	{
		/** Bytes and their SHA-256 as a published test vector gives it. */
		struct HashCase
		{
			char const* name = "";
			std::string_view bytes;
			std::string_view hex;
		};
	}

	//// Constants

	namespace
	{
		// FIPS 180-2's vectors, and the hash of no bytes
		constexpr HashCase HASH_CASES[] = {
			{ "Nothing", "", "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855" },
			{ "abc", "abc", "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad" },
			{ "Two blocks", "abcdbcdecdefdefgefghfghighijhijkijkljklmklmnlmnomnopnopq", "248d6a61d20638b8e5c026930c3e6039a33ce45964ff2167f6ecedd419db06c1" },
		};

		// A million 'a's, FIPS 180-2's long vector, well past one 64 KiB chunk
		constexpr size_t MILLION = 1000000;
		constexpr std::string_view MILLION_A_HEX = "cdc76e5c9914fb9281a1c7e284d73e67f1809a48a497200e046d39ccc7112cd0";

		// The sizes around the 64 KiB chunk a file is read in
		constexpr size_t CHUNK_EDGES[] = { 65535, 65536, 65537, 131072 };

		// What a failed hash must leave in its output
		constexpr std::string_view UNTOUCHED = "untouched";
	}

	//// Private Functions

	namespace
	{
		/** The temp folder, with its trailing backslash, as GetTempPathW gives it. */
		std::wstring FindTempFolder(void)
		{
			wchar_t folder[MAX_PATH + 1] = {};
			DWORD const length = GetTempPathW(MAX_PATH + 1, folder);
			return std::wstring(folder, length);
		}

		/** A path in the temp folder named after this process and a case. */
		std::wstring MakeTempPath(std::wstring_view name)
		{
			std::wstring path = FindTempFolder();
			path.append(L"SC4OptionsAPITests-");
			path.append(std::to_wstring(GetCurrentProcessId()));
			path.push_back(L'-');
			path.append(name);
			return path;
		}

		/** Writes bytes to a new file, replacing one there. False when it cannot. */
		bool WriteTestFile(std::wstring const& path, std::string_view bytes)
		{
			HANDLE const file = CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
			if (file == INVALID_HANDLE_VALUE)
			{
				return false;
			}

			// The test files are at most a megabyte, so the size fits a DWORD exactly
			DWORD written = 0;
			bool const isWritten = WriteFile(file, bytes.data(), static_cast<DWORD>(bytes.size()), &written, nullptr) && written == bytes.size();
			CloseHandle(file);
			return isWritten;
		}

		/**
		 * Hashes bytes written to a temp file, then deletes the file. False when either
		 * step fails.
		 */
		bool HashTempFile(TestRun& run, std::wstring_view name, std::string_view bytes, std::string& outHex)
		{
			std::wstring const path = MakeTempPath(name);
			if (!CHECK(run, WriteTestFile(path, bytes)))
			{
				return false;
			}

			bool const isHashed = HashFileSha256(path, outHex);
			DeleteFileW(path.c_str());
			return isHashed;
		}

		/** Hashing bytes in memory against the published vectors. */
		void TestBytes(TestRun& run)
		{
			for (HashCase const& hashCase : HASH_CASES)
			{
				run.BeginCase(std::string("Bytes: ") + hashCase.name);
				std::string hex;
				CHECK(run, HashBytesSha256(hashCase.bytes, hex));
				CHECK_EQUAL(run, hex, hashCase.hex);
			}

			run.BeginCase("Bytes: a million 'a's");
			std::string hex;
			CHECK(run, HashBytesSha256(std::string(MILLION, 'a'), hex));
			CHECK_EQUAL(run, hex, MILLION_A_HEX);

			// The output is replaced, not appended to
			run.BeginCase("Bytes: the output is replaced");
			hex = "old";
			CHECK(run, HashBytesSha256("abc", hex));
			CHECK_EQUAL(run, hex, HASH_CASES[1].hex);
		}

		/** Hashing files in the temp folder. */
		void TestFiles(TestRun& run)
		{
			for (HashCase const& hashCase : HASH_CASES)
			{
				run.BeginCase(std::string("File: ") + hashCase.name);
				std::string hex;
				CHECK(run, HashTempFile(run, L"vector.bin", hashCase.bytes, hex));
				CHECK_EQUAL(run, hex, hashCase.hex);
			}

			run.BeginCase("File: a million 'a's");
			std::string hex;
			CHECK(run, HashTempFile(run, L"million.bin", std::string(MILLION, 'a'), hex));
			CHECK_EQUAL(run, hex, MILLION_A_HEX);

			// No published vector has these sizes, so the file's hash is held to the same bytes
			// hashed in memory, which pieces them differently
			for (size_t const size : CHUNK_EDGES)
			{
				run.BeginCase("File: " + std::to_string(size) + " bytes, around the chunk size");
				std::string bytes(size, '\0');
				for (size_t index = 0; index < size; ++index)
				{
					// The low byte of the index, so every chunk differs; the cast keeps it exactly
					bytes[index] = static_cast<char>(index & 0xFF);
				}

				std::string fileHex;
				std::string memoryHex;
				CHECK(run, HashTempFile(run, L"edge.bin", bytes, fileHex));
				CHECK(run, HashBytesSha256(bytes, memoryHex));
				CHECK_EQUAL(run, fileHex, memoryHex);
				CHECK_EQUAL(run, fileHex.size(), 64);
			}
		}

		/**
		 * A file another handle holds open for writing, as a loaded DLL is held, and
		 * files that cannot be read.
		 */
		void TestOpenAndMissingFiles(TestRun& run)
		{
			// The other handle allows reading only, as the game's loader does; hashing must not
			// ask for more than that, and must allow the writing the other handle does
			run.BeginCase("File: held open for writing by another handle");
			std::wstring const path = MakeTempPath(L"held.bin");
			if (CHECK(run, WriteTestFile(path, "abc")))
			{
				HANDLE const holder = CreateFileW(path.c_str(), GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
				CHECK(run, holder != INVALID_HANDLE_VALUE);
				std::string hex;
				CHECK(run, HashFileSha256(path, hex));
				CHECK_EQUAL(run, hex, HASH_CASES[1].hex);
				if (holder != INVALID_HANDLE_VALUE)
				{
					CloseHandle(holder);
				}

				DeleteFileW(path.c_str());
			}

			run.BeginCase("File: missing");
			std::string hex(UNTOUCHED);
			CHECK(run, !HashFileSha256(MakeTempPath(L"missing.bin"), hex));
			CHECK_EQUAL(run, hex, UNTOUCHED);

			// A folder opens only with backup semantics, which hashing does not ask for
			run.BeginCase("File: a folder");
			CHECK(run, !HashFileSha256(FindTempFolder(), hex));
			CHECK_EQUAL(run, hex, UNTOUCHED);

			run.BeginCase("File: an empty path");
			CHECK(run, !HashFileSha256(std::wstring(), hex));
			CHECK_EQUAL(run, hex, UNTOUCHED);
		}
	}

	//// Public API

	void RunFileHashTests(TestRun& run)
	{
		TestBytes(run);
		TestFiles(run);
		TestOpenAndMissingFiles(run);
	}
}
