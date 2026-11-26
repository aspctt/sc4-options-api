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
 * The part of the game's graphic system the plugin calls: its drivers.
 *
 * The game's cIGZGraphicSystem2 starts with these, in this order, right after cIGZUnknown's.
 * Its driver start (0x9904D0) calls GetGDriverByID at +0x18 and SetGDriver at +0x1C, and
 * its preferences ask for a driver with SetDefaultDriverClassID at +0x20 (0x44CE40), so the
 * declaration only has to reach that far. A driver is a cIGZGDriver, which starts with
 * cIGZUnknown like every GZCOM interface, so it is declared as that: the plugin only ever
 * asks it for another interface or reads its virtual table.
 */
namespace optionsapi
{
	//// Constants

	// The game's graphic system, as GetSystemService takes it
	constexpr uint32_t GRAPHIC_SYSTEM_SERVICE_ID = 0xC416025C;
	constexpr uint32_t GZIID_cIGZGraphicSystem2 = 0xC47B747C;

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
