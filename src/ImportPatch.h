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

#include <windows.h>

#include <stdint.h>
#include <type_traits>

/**
 * One function in a module's import address table, replaced by a hook and put back.
 *
 * A module calls every function it imports from another DLL through its own table, which
 * the loader fills as the module loads. A hook there sees that one module's calls alone,
 * such as the game's own or one renderer DLL's, and none of another plugin's. The slot is
 * found by the function's name in the module's import directory, so it needs no address
 * of a game version, and a DLL's slot moves with each of its builds.
 *
 * The slot is read the way GamePatch reads the game's memory, so as with every patch the
 * hook stays out of builds that cannot catch a bad read (GamePatch.h).
 */
namespace optionsapi
{
	//// Types

	class ImportPatch
	{
	public:
		//// Public API

		/** An empty patch, which writes and restores nothing. */
		ImportPatch(void) = default;

		/**
		 * The slot module calls functionName from dllName through, or an empty patch when the
		 * module imports no such function by name.
		 */
		static ImportPatch Find(HMODULE module, char const* dllName, char const* functionName);

		/** The slot's address, for the log, or 0 for an empty patch. */
		unsigned long SlotAddress(void) const;

		/**
		 * The function the slot holds now: Windows' own, or a compatibility shim or another
		 * plugin's hook in front of it. Null when the slot was not found or cannot be read.
		 */
		template <typename FunctionPointer>
		FunctionPointer Read(void) const
		{
			static_assert(std::is_function_v<std::remove_pointer_t<FunctionPointer>>, "A slot holds a function's address");

			// The slot holds the address of the function the module imports, which it calls
			// with this signature, and a function's address fits a uintptr_t in this 32-bit
			// process
			return reinterpret_cast<FunctionPointer>(ReadAddress());
		}

		/**
		 * Puts hook in the slot. Returns false, with nothing written, when the slot was not
		 * found or could not be written. Writing again changes nothing.
		 */
		template <typename FunctionPointer>
		bool Write(FunctionPointer hook)
		{
			static_assert(std::is_function_v<std::remove_pointer_t<FunctionPointer>>, "A slot holds a function's address");

			// As in Read: only the hook's address goes into the slot
			return WriteAddress(reinterpret_cast<uintptr_t>(hook));
		}

		/**
		 * Puts back what the slot held before the hook.
		 *
		 * Returns false, leaving it alone, when something else replaced the hook since:
		 * restoring then would undo that change instead.
		 */
		bool Restore(void);

	private:
		//// Private Functions

		uintptr_t ReadAddress(void) const;
		bool WriteAddress(uintptr_t hook);

		/** Copies value into the slot, with the page's protection put back after. */
		bool WriteSlot(uintptr_t value);

		//// State

		uintptr_t* slot = nullptr;
		uintptr_t original = 0;
		uintptr_t replacement = 0;
		bool isWritten = false;
	};
}
