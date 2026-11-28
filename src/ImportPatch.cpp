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

#include "ImportPatch.h"
#include "GamePatch.h"

#include <string.h>

namespace optionsapi
{
	//// Constants

	namespace
	{
		// A slot of the address table is one IMAGE_THUNK_DATA, which holds a function's
		// address in this 32-bit process
		static_assert(sizeof(IMAGE_THUNK_DATA) == sizeof(uintptr_t), "A slot holds one address");
	}

	//// Public API

	ImportPatch ImportPatch::Find(HMODULE module, char const* dllName, char const* functionName)
	{
		ImportPatch patch;
		if (module == nullptr || dllName == nullptr || functionName == nullptr)
		{
			return patch;
		}

		// A module's handle is the address its image is loaded at, and every offset in its
		// headers counts from there. The headers are the loader's own structures, at the
		// offsets the PE format gives, so each converts to its structure exactly.
		uint8_t* const image = reinterpret_cast<uint8_t*>(module);
		IMAGE_DOS_HEADER const* const dosHeader = reinterpret_cast<IMAGE_DOS_HEADER const*>(image);
		if (dosHeader->e_magic != IMAGE_DOS_SIGNATURE)
		{
			return patch;
		}

		IMAGE_NT_HEADERS const* const headers = reinterpret_cast<IMAGE_NT_HEADERS const*>(image + dosHeader->e_lfanew);
		if (headers->Signature != IMAGE_NT_SIGNATURE)
		{
			return patch;
		}

		IMAGE_DATA_DIRECTORY const& imports = headers->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT];
		if (imports.VirtualAddress == 0)
		{
			return patch;
		}

		// One descriptor for each DLL the module imports from, the list ending with an empty
		// one. A descriptor without a name table was bound by an old linker, which leaves
		// only addresses to go by; the game and the renderers' DLLs all have theirs.
		for (IMAGE_IMPORT_DESCRIPTOR const* descriptor = reinterpret_cast<IMAGE_IMPORT_DESCRIPTOR const*>(image + imports.VirtualAddress); descriptor->Name != 0; ++descriptor)
		{
			// A DLL's name is a C string in the image, and Windows matches DLL names in any case
			if (descriptor->OriginalFirstThunk == 0 || _stricmp(reinterpret_cast<char const*>(image + descriptor->Name), dllName) != 0)
			{
				continue;
			}

			// The name table and the address table run side by side, one entry per function,
			// both arrays of IMAGE_THUNK_DATA at the offsets the descriptor gives
			IMAGE_THUNK_DATA const* name = reinterpret_cast<IMAGE_THUNK_DATA const*>(image + descriptor->OriginalFirstThunk);
			IMAGE_THUNK_DATA* address = reinterpret_cast<IMAGE_THUNK_DATA*>(image + descriptor->FirstThunk);
			for (; name->u1.AddressOfData != 0; ++name, ++address)
			{
				// A function imported by its number has no name to match
				if (IMAGE_SNAP_BY_ORDINAL(name->u1.Ordinal))
				{
					continue;
				}

				// The entry's offset leads to the function's hint and name. The name is a C
				// string, which the SDKs declare as CHAR or BYTE.
				IMAGE_IMPORT_BY_NAME const* const byName = reinterpret_cast<IMAGE_IMPORT_BY_NAME const*>(image + name->u1.AddressOfData);
				if (strcmp(reinterpret_cast<char const*>(byName->Name), functionName) == 0)
				{
					// The slot is the entry's one field, the function's address (static_assert above)
					patch.slot = reinterpret_cast<uintptr_t*>(&address->u1.Function);
					return patch;
				}
			}
		}

		return patch;
	}

	unsigned long ImportPatch::SlotAddress(void) const
	{
		// An address in this 32-bit process fits an unsigned long, which the log prints
		return static_cast<unsigned long>(reinterpret_cast<uintptr_t>(slot));
	}

	bool ImportPatch::Restore(void)
	{
		if (!isWritten)
		{
			return true;
		}

		// Whatever happens next, this patch no longer owns the slot
		isWritten = false;

		if (ReadAddress() != replacement)
		{
			return false;
		}

		return WriteSlot(original);
	}

	//// Private Functions

	uintptr_t ImportPatch::ReadAddress(void) const
	{
		uintptr_t current = 0;
		if (slot == nullptr || !ReadGameMemory(slot, current))
		{
			return 0;
		}

		return current;
	}

	bool ImportPatch::WriteAddress(uintptr_t hook)
	{
		if (isWritten)
		{
			return true;
		}

		// A slot the loader left empty has no function for the hook to call on to
		uintptr_t const current = ReadAddress();
		if (current == 0 || hook == 0 || !WriteSlot(hook))
		{
			return false;
		}

		original = current;
		replacement = hook;
		isWritten = true;
		return true;
	}

	bool ImportPatch::WriteSlot(uintptr_t value)
	{
		// Writable and executable while it is written: a linker can put the table in the
		// same page as code, which another thread may be running meanwhile
		DWORD protection = 0;
		if (!VirtualProtect(slot, sizeof(*slot), PAGE_EXECUTE_READWRITE, &protection))
		{
			return false;
		}

		// One aligned 32-bit store, so a call through the slot meanwhile sees either address
		*slot = value;

		DWORD ignored = 0;
		VirtualProtect(slot, sizeof(*slot), protection, &ignored);
		return true;
	}
}
