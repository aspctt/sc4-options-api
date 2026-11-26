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

#include "DropdownLists.h"
#include "GamePatch.h"
#include "Logger.h"
#include "SC4Version.h"

#include <cIGZWin.h>

#include <stddef.h>
#include <stdint.h>

namespace optionsapi
{
	//// Types

	namespace
	{
		// The list box's function that turns its scrollbar on or off (0x9C993A): a __thiscall
		// member taking whether to show it and a value it never reads, returning true and
		// taking both off the stack (ret 8). A __fastcall function with an unused second
		// register receives them the same way, as in SliderSteps.
		using ShowScrollbarFunction = bool (__fastcall*)(cIGZWin* listBox, void* edx, bool isShown, uint32_t unused);

		// The window function the game calls for a turn of the mouse wheel (its message 14,
		// from 0x99CCF0): the pointer's place, the modifier keys and the turn, returning
		// whether the window took it (ret 0x10). Declared as above.
		using MouseWheelFunction = bool (__fastcall*)(cIGZWin* window, void* edx, int32_t x, int32_t y, uint32_t modifiers, int32_t turn);

		// The list box's functions for the first row it shows, on its cIGZWinListBox: the
		// getter, and the setter, which keeps the row in range, moves the scrollbar's thumb
		// and redraws the list (ret 4). Declared as above.
		using GetTopRowFunction = int32_t (__fastcall*)(void* listControl, void* edx);
		using SetTopRowFunction = void (__fastcall*)(void* listControl, void* edx, int32_t row);
	}

	//// Constants

	namespace
	{
		// The version the addresses below were found in
		constexpr uint16_t SUPPORTED_GAME_VERSION = 641;

		// The window virtual tables of the list box (made by 0x9CA883) and the scrollbar (made
		// by 0x9C46AF). A class derived from either has a table of its own and is left alone.
		constexpr uintptr_t LIST_BOX_TABLE = 0x00AE1780;
		constexpr uintptr_t SCROLLBAR_TABLE = 0x00AE0810;

		// The list box's slot that turns its scrollbar on
		constexpr uintptr_t SHOW_SCROLLBAR_SLOT = LIST_BOX_TABLE + 0x288;
		constexpr uintptr_t GAME_SHOW_SCROLLBAR = 0x009C993A;

		// The wheel slot, which in both tables holds the same function that only returns false
		constexpr size_t MOUSE_WHEEL_SLOT_OFFSET = 0x22C;
		constexpr uintptr_t GAME_IGNORE_MOUSE_WHEEL = 0x00938789;

		// The window ID a dropdown gives the list it opens (0x9CF3C8)
		constexpr uint32_t DROPDOWN_LIST_ID = 0x53430D99;

		// Where the list box's cIGZWinListBox sits in the object (0x9CA898), and its functions
		// for the first row shown (its slots 0x84 and 0x74)
		constexpr size_t LIST_CONTROL_OFFSET = 0xD8;
		constexpr uintptr_t GAME_GET_TOP_ROW = 0x009CDC23;
		constexpr uintptr_t GAME_SET_TOP_ROW = 0x009C8DD1;

		// The list control's row count, which its slot 0x78 returns (0x9C8F69), and how many
		// rows it shows, which fitting the list to its rows sets (0x9C90AD, the count when
		// they all fit, 0x9C90F0 the rows the height holds when they do not)
		constexpr size_t LINE_COUNT_OFFSET = 0x8C;
		constexpr size_t VISIBLE_LINE_COUNT_OFFSET = 0x24;
	}

	//// State

	namespace
	{
		GamePatch showScrollbarPatch;
		GamePatch listMouseWheelPatch;
		GamePatch scrollbarMouseWheelPatch;
		bool isInstalled = false;
	}

	//// Private Functions

	namespace
	{
		/** The game's function at an address in this process, as the type given. */
		template <typename Function>
		Function GameFunction(uintptr_t address)
		{
			// A function's address fits a pointer in this 32-bit process, so it converts to the
			// function type exactly
			return reinterpret_cast<Function>(ResolveGameAddress(address));
		}

		/** Whether a window is a list a dropdown opened. */
		bool IsDropdownList(cIGZWin* window)
		{
			if (window == nullptr || window->GetID() != DROPDOWN_LIST_ID)
			{
				return false;
			}

			// Only a list box of the game's own class has its list control where this reads
			// it. The object's first field is its virtual table, read as an address.
			uintptr_t table = 0;
			return ReadGameMemory(window, table) && table == reinterpret_cast<uintptr_t>(ResolveGameAddress(LIST_BOX_TABLE));
		}

		/**
		 * Scrolls a dropdown's list one row by a notch of the mouse wheel.
		 *
		 * The game sends a message for each notch, with a turn of 300 rather than Windows'
		 * 120 (2026-11-26, in game). Scaled to the rows Windows is set to scroll, a notch
		 * moved seven rows and crossed most of the screen size list at once, so each notch
		 * moves a single row, whatever its size.
		 */
		bool ScrollDropdownList(cIGZWin* list, int32_t turn)
		{
			if (turn == 0)
			{
				return true;
			}

			// The list control is a base of the list box object, at a fixed place in it; read
			// through bytes, since the plugin has no type for it
			uint8_t* const listControl = reinterpret_cast<uint8_t*>(list) + LIST_CONTROL_OFFSET;

			// A list that shows every row has nothing to scroll. The setter only keeps the
			// top row from passing the last full page when there are more rows than shown,
			// so in a list that fits, each notch went on into empty rows (2026-11-26, in game,
			// with the 21 screen sizes at 1920x1080).
			int32_t lineCount = 0;
			int32_t visibleLineCount = 0;
			if (!ReadGameMemory(listControl + LINE_COUNT_OFFSET, lineCount) || !ReadGameMemory(listControl + VISIBLE_LINE_COUNT_OFFSET, visibleLineCount) || lineCount <= visibleLineCount)
			{
				return true;
			}

			// A turn away from the player shows the row above, as everywhere in Windows
			int32_t const topRow = GameFunction<GetTopRowFunction>(GAME_GET_TOP_ROW)(listControl, nullptr);
			GameFunction<SetTopRowFunction>(GAME_SET_TOP_ROW)(listControl, nullptr, (turn > 0) ? topRow - 1 : topRow + 1);
			return true;
		}

		/**
		 * Turns a list box's scrollbar on or off, and makes a dropdown's list, once it has
		 * one, show its buffer with the magenta seen through.
		 */
		bool __fastcall OnShowScrollbar(cIGZWin* listBox, void* edx, bool isShown, uint32_t unused)
		{
			bool const result = GameFunction<ShowScrollbarFunction>(GAME_SHOW_SCROLLBAR)(listBox, edx, isShown, unused);
			if (isShown && IsDropdownList(listBox))
			{
				listBox->SetFlag(cIGZWin::WinFlag_PrivateBufferTrans, true);
			}

			return result;
		}

		/** Scrolls a dropdown's list by the mouse wheel over it. */
		bool __fastcall OnListMouseWheel(cIGZWin* listBox, void* edx, int32_t x, int32_t y, uint32_t modifiers, int32_t turn)
		{
			if (!IsDropdownList(listBox))
			{
				return GameFunction<MouseWheelFunction>(GAME_IGNORE_MOUSE_WHEEL)(listBox, edx, x, y, modifiers, turn);
			}

			return ScrollDropdownList(listBox, turn);
		}

		/** Scrolls a dropdown's list by the mouse wheel over its scrollbar. */
		bool __fastcall OnScrollbarMouseWheel(cIGZWin* scrollbar, void* edx, int32_t x, int32_t y, uint32_t modifiers, int32_t turn)
		{
			cIGZWin* const list = scrollbar->GetParentWin();
			if (!IsDropdownList(list))
			{
				return GameFunction<MouseWheelFunction>(GAME_IGNORE_MOUSE_WHEEL)(scrollbar, edx, x, y, modifiers, turn);
			}

			return ScrollDropdownList(list, turn);
		}

		/** Puts back the patches written so far, after one could not be. */
		void RestoreDropdownPatches(void)
		{
			showScrollbarPatch.Restore();
			listMouseWheelPatch.Restore();
			scrollbarMouseWheelPatch.Restore();
		}
	}

	//// Public API

	bool InstallDropdownLists(void)
	{
		if (isInstalled)
		{
			return true;
		}

		uint16_t const gameVersion = GetGameVersion();
		if (gameVersion != SUPPORTED_GAME_VERSION)
		{
			LogWarn("Dropdown lists left as the game has them: the list box is only known in version %u, not %u.", SUPPORTED_GAME_VERSION, gameVersion);
			return false;
		}

		showScrollbarPatch = GamePatch::Pointer(SHOW_SCROLLBAR_SLOT, GAME_SHOW_SCROLLBAR, &OnShowScrollbar);
		listMouseWheelPatch = GamePatch::Pointer(LIST_BOX_TABLE + MOUSE_WHEEL_SLOT_OFFSET, GAME_IGNORE_MOUSE_WHEEL, &OnListMouseWheel);
		scrollbarMouseWheelPatch = GamePatch::Pointer(SCROLLBAR_TABLE + MOUSE_WHEEL_SLOT_OFFSET, GAME_IGNORE_MOUSE_WHEEL, &OnScrollbarMouseWheel);

		GamePatch* const patches[] = { &showScrollbarPatch, &listMouseWheelPatch, &scrollbarMouseWheelPatch };
		for (GamePatch* const patch : patches)
		{
			if (!patch->IsOriginal())
			{
				LogWarn("Dropdown lists left as the game has them: something else already changed them at 0x%08lX.", patch->GameAddress());
				return false;
			}
		}

		// All or none, so a list never scrolls by the wheel with its gutter magenta, or the
		// other way round
		for (GamePatch* const patch : patches)
		{
			if (!patch->Write())
			{
				LogWarn("Dropdown lists left as the game has them: they could not be changed at 0x%08lX.", patch->GameAddress());
				RestoreDropdownPatches();
				return false;
			}
		}

		isInstalled = true;
		return true;
	}
}
