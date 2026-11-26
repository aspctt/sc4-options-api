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

#include <cIGZUnknown.h>

#include <stdint.h>

/**
 * The parts of the game's graphic system the plugin calls: its drivers and the screen the
 * game starts at.
 *
 * The game's cIGZGraphicSystem2 starts with the driver functions, in this order, right after
 * cIGZUnknown's. Its driver start (0x9904D0) calls GetGDriverByID at +0x18 and SetGDriver at
 * +0x1C, and its preferences ask for a driver with SetDefaultDriverClassID at +0x20
 * (0x44CE40), so the declaration only has to reach that far. A driver is a cIGZGDriver,
 * which starts with cIGZUnknown like every GZCOM interface, so it is declared as that: the
 * plugin only ever asks it for another interface or reads its virtual table.
 *
 * The screen goes through cIGZGraphicSystem, whose functions sit far into its table, so they
 * are called at their addresses in version 641 instead of declaring every slot before them.
 */
namespace optionsapi
{
	//// Types

	/**
	 * The game's resolution as the graphic system keeps it (cGZDisplayMetrics): the size
	 * and colour depth, then four values the plugin leaves as they are.
	 */
	struct GameDisplayMetrics
	{
		uint32_t width;
		uint32_t height;
		uint32_t bitDepth;
		uint32_t otherValues[4];
	};

	// The functions that read and set the game's resolution (cIGZGraphicSystem's slots 0x2C
	// and 0xD4, GetGameMetrics and PreInitSetDesiredGameResolution). Both are __thiscall
	// members taking the metrics by pointer and removing it from the stack (ret 4); a
	// __fastcall function with an unused second register receives them the same way.
	using GameMetricsFunction = void (__fastcall*)(cIGZUnknown* graphicSystem, void* edx, GameDisplayMetrics* metrics);

	// The function that asks for a window or fullscreen (slot 0xDC, PreInitSetWindowedMode),
	// a __thiscall member taking one byte in a stack slot (ret 4), declared as above
	using WindowedModeFunction = void (__fastcall*)(cIGZUnknown* graphicSystem, void* edx, bool isWindowed);

	//// Constants

	// The game's graphic system, as GetSystemService takes it, and its two interfaces
	constexpr uint32_t GRAPHIC_SYSTEM_SERVICE_ID = 0xC416025C;
	constexpr uint32_t GZIID_cIGZGraphicSystem = 0x0073283C;
	constexpr uint32_t GZIID_cIGZGraphicSystem2 = 0xC47B747C;

	// GetGameMetrics copies the resolution out of 0xB17AE4, and PreInitSetDesiredGameResolution
	// copies it in, with no check that the game is still starting. PreInitSetWindowedMode
	// keeps its answer at 0xBABFB4, which the graphic system's start reads once (0x990880):
	// it starts fullscreen anyway when the desktop is smaller than the resolution or at
	// another colour depth. The game itself calls both setters from its preferences in
	// 0x44CE40, before the plugins' PreFrameWorkInit, so a plugin calling them there wins.
	constexpr uintptr_t GAME_GET_GAME_METRICS = 0x0098E1D0;
	constexpr uintptr_t GAME_SET_GAME_RESOLUTION = 0x00989E30;
	constexpr uintptr_t GAME_SET_WINDOWED_MODE = 0x00989E60;

	//// Interfaces

	/** The first functions of the game's cIGZGraphicSystem2. */
	class cIGZGraphicSystem2Drivers : public cIGZUnknown
	{
	public:
		/** The driver drawing, which the game hands out without a reference (0x98D9C0 releases none). */
		virtual cIGZUnknown* GetGDriver(void) = 0;

		virtual uint32_t GetGDriverCount(void) const = 0;
		virtual cIGZUnknown* GetGDriverByIndex(uint32_t index) const = 0;
		virtual cIGZUnknown* GetGDriverByID(uint32_t classId) const = 0;
		virtual void SetGDriver(cIGZUnknown* driver) = 0;

		/**
		 * The driver class the graphic system starts with, when it has a driver of that
		 * class (0x9904D0). It falls back to the Software driver otherwise.
		 */
		virtual void SetDefaultDriverClassID(uint32_t classId) = 0;
	};
}
