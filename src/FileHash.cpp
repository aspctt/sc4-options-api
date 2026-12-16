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

#include <windows.h>
#include <bcrypt.h>

#include <stdint.h>

#include <algorithm>
#include <vector>

namespace optionsapi
{
	//// Types

	namespace
	{
		/**
		 * One SHA-256 hash through CNG: the algorithm provider, the hash object and the memory
		 * it lives in, all released when it goes out of scope, whichever step failed.
		 */
		class Sha256Hash
		{
		public:
			Sha256Hash(void) = default;
			~Sha256Hash(void);

			Sha256Hash(Sha256Hash const&) = delete;
			Sha256Hash& operator=(Sha256Hash const&) = delete;

			/** Opens the provider and makes the hash object. False when CNG cannot. */
			bool Begin(void);

			/** Hashes more bytes, in pieces CNG's ULONG lengths can carry. */
			bool Add(std::string_view bytes);

			/** Finishes the hash and writes it as lower-case hexadecimal digits. */
			bool Finish(std::string& outHex);

		private:
			BCRYPT_ALG_HANDLE algorithm = nullptr;
			BCRYPT_HASH_HANDLE hash = nullptr;
			std::vector<UCHAR> hashObject;
		};

		/** Closes a file handle when it goes out of scope. */
		class FileHandle
		{
		public:
			explicit FileHandle(HANDLE openedHandle) : handle(openedHandle)
			{
			}

			~FileHandle(void)
			{
				if (handle != INVALID_HANDLE_VALUE)
				{
					CloseHandle(handle);
				}
			}

			FileHandle(FileHandle const&) = delete;
			FileHandle& operator=(FileHandle const&) = delete;

			HANDLE Get(void) const
			{
				return handle;
			}

		private:
			HANDLE handle = INVALID_HANDLE_VALUE;
		};
	}

	//// Constants

	namespace
	{
		// How much of a file is read and hashed at a time; also the most bytes handed to
		// BCryptHashData at once, which keeps every length well inside a ULONG
		constexpr size_t CHUNK_BYTES = 64 * 1024;

		// The size of a SHA-256 digest
		constexpr size_t SHA256_BYTES = 32;

		// The digits a byte is written with, lower case as DllSha256 is stored (4.3)
		constexpr char HEXADECIMAL_DIGITS[] = "0123456789abcdef";
	}

	//// Private Functions

	namespace
	{
		Sha256Hash::~Sha256Hash(void)
		{
			// The hash first, as it lives in memory the provider's object length sized and must
			// not outlive the provider it came from
			if (hash != nullptr)
			{
				BCryptDestroyHash(hash);
			}

			if (algorithm != nullptr)
			{
				BCryptCloseAlgorithmProvider(algorithm, 0);
			}
		}

		bool Sha256Hash::Begin(void)
		{
			if (!BCRYPT_SUCCESS(BCryptOpenAlgorithmProvider(&algorithm, BCRYPT_SHA256_ALGORITHM, nullptr, 0)))
			{
				algorithm = nullptr;
				return false;
			}

			// The hash object's memory is ours to give. Windows 7 and later can allocate it
			// themselves when given none, but asking for its size works on every version and
			// under Wine alike.
			DWORD objectLength = 0;
			ULONG written = 0;

			// CNG writes the property as bytes, so the DWORD is handed over as its own bytes.
			// Their count, the size of a DWORD, is 4, so the cast from size_t to the ULONG CNG
			// takes is exact.
			if (!BCRYPT_SUCCESS(BCryptGetProperty(algorithm, BCRYPT_OBJECT_LENGTH, reinterpret_cast<PUCHAR>(&objectLength), static_cast<ULONG>(sizeof(objectLength)), &written, 0)))
			{
				return false;
			}

			hashObject.resize(objectLength);
			if (!BCRYPT_SUCCESS(BCryptCreateHash(algorithm, &hash, hashObject.data(), objectLength, nullptr, 0, 0)))
			{
				hash = nullptr;
				return false;
			}

			return true;
		}

		bool Sha256Hash::Add(std::string_view bytes)
		{
			size_t position = 0;
			while (position < bytes.size())
			{
				size_t const length = std::min(CHUNK_BYTES, bytes.size() - position);

				// BCryptHashData only reads its input, but its parameter is not const, so the
				// const is cast away; the char bytes are handed over as the UCHARs CNG takes.
				// The length is at most CHUNK_BYTES, so it fits a ULONG exactly.
				PUCHAR const input = reinterpret_cast<PUCHAR>(const_cast<char*>(bytes.data() + position));
				if (!BCRYPT_SUCCESS(BCryptHashData(hash, input, static_cast<ULONG>(length), 0)))
				{
					return false;
				}

				position += length;
			}

			return true;
		}

		bool Sha256Hash::Finish(std::string& outHex)
		{
			// CNG takes the digest's length as a ULONG; a SHA-256 digest is 32 bytes, so the cast
			// from size_t is exact
			UCHAR digest[SHA256_BYTES] = {};
			if (!BCRYPT_SUCCESS(BCryptFinishHash(hash, digest, static_cast<ULONG>(SHA256_BYTES), 0)))
			{
				return false;
			}

			std::string hex;
			hex.reserve(SHA256_BYTES * 2);
			for (UCHAR const byte : digest)
			{
				hex.push_back(HEXADECIMAL_DIGITS[byte >> 4]);
				hex.push_back(HEXADECIMAL_DIGITS[byte & 0x0F]);
			}

			outHex = hex;
			return true;
		}
	}

	//// Public API

	bool HashFileSha256(std::wstring const& path, std::string& outHex)
	{
		// A loaded DLL is open already, by the game's loader and maybe by a mod writing its
		// own file, so every kind of sharing is allowed; only reading is asked for
		FileHandle const file(CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL | FILE_FLAG_SEQUENTIAL_SCAN, nullptr));
		if (file.Get() == INVALID_HANDLE_VALUE)
		{
			return false;
		}

		Sha256Hash hash;
		if (!hash.Begin())
		{
			return false;
		}

		// Read in chunks until ReadFile reads nothing, which is the end of the file. A chunk is
		// 64 KiB, so its size fits a DWORD exactly.
		std::vector<char> buffer(CHUNK_BYTES);
		while (true)
		{
			DWORD read = 0;
			if (!ReadFile(file.Get(), buffer.data(), static_cast<DWORD>(buffer.size()), &read, nullptr))
			{
				return false;
			}

			if (read == 0)
			{
				break;
			}

			if (!hash.Add(std::string_view(buffer.data(), read)))
			{
				return false;
			}
		}

		return hash.Finish(outHex);
	}

	bool HashBytesSha256(std::string_view bytes, std::string& outHex)
	{
		Sha256Hash hash;
		return hash.Begin() && hash.Add(bytes) && hash.Finish(outHex);
	}
}
