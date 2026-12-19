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

#include "PendingWrites.h"

#include <stdint.h>

#include <string>
#include <string_view>

/**
 * Switching DLL mods on and off for the next start (docs/mod-options.md 6.5): the game loads
 * a DLL unless its loader ini, the DLL's path with ".ini" for its last extension, says
 * [Admin] Enabled=false. This part decides what a switch writes and when, on bytes already
 * read: a write in place now, a queued item for the game's close, or a refusal with its
 * reason. Reading, writing and queueing are the window's and QueueStore.h's.
 *
 * Pure, so tests/ checks every row of 6.5's table.
 */
namespace optionsapi
{
	//// Types

	/** What is known of one DLL and its loader ini when it is switched. */
	struct SwitchFacts
	{
		// Full paths, UTF-8: the DLL and its loader ini
		std::string dllPath;
		std::string loaderIniPath;

		// Whether the DLL runs this session: listed by the game's COM with a module. The game's
		// loader skips a loaded DLL's ini, so only then may it be written while the game runs.
		bool isLoaded = false;

		// The loader ini's bytes, when it exists
		bool hasLoaderIni = false;
		std::string loaderIniBytes;

		// sc4pac's <name>_sc4pacnew.ini beside it, when it exists: a missing loader ini is
		// created from it, as a bare [Admin] file would break a mod that keeps its settings in
		// the same file, such as SC4AutoSave (6.5)
		bool hasPacnew = false;
		std::string pacnewBytes;
	};

	/** When a switch is written. */
	enum class SwitchWrite : uint32_t
	{
		// At Accept, in place: SwitchPlan::newBytes over the loader ini
		WriteNow,

		// At the game's close: SwitchPlan::item goes to the queue, whose merging may also
		// leave nothing (on again before the close)
		Queue,

		// Never: SwitchPlan::refusal says why
		Refused,
	};

	/** Why a switch cannot be written. */
	enum class SwitchRefusal : uint32_t
	{
		None,

		// The loader ini is UTF-16, holds a NUL or is over MAXIMUM_INI_BYTES
		Unreadable,

		// A UTF-8 byte order mark sits right before [Admin] on the first line, which hides the
		// section from the game (6.5)
		MarkBeforeAdmin,

		// [Admin] only matches trimmed, or has text after its ']': the editor will not write
		// into such a section (6.2 rule 5)
		UnusualAdminHeader,

		// [Admin] twice, or Enabled twice in it: readers disagree on which counts (6.2 rule 6)
		DuplicateAdmin,
		DuplicateEnabled,

		// The edited bytes would not read back as wanted by the game's own rule, or would
		// change more than the one line (6.2 rule 9)
		NotReadBack,
	};

	/** What switching a DLL writes. */
	struct SwitchPlan
	{
		SwitchWrite write = SwitchWrite::Refused;
		SwitchRefusal refusal = SwitchRefusal::None;

		// WriteNow: the loader ini as it will be
		std::string newBytes;

		// Queue: the item to add, as PendingWrites::Add takes it
		PendingItem item;
	};

	//// Constants

	// The loader's section and key, as the game reads them (6.5)
	constexpr char const* SWITCH_SECTION = "Admin";
	constexpr char const* SWITCH_KEY = "Enabled";

	//// Public API

	/** A DLL's loader ini: its path without its last extension, then ".ini" (6.5). */
	std::string LoaderIniPathOf(std::string_view dllPath);

	/**
	 * sc4pac's copy of an ini: the ini's path without its last extension, then
	 * "_sc4pacnew.ini" (6.3).
	 */
	std::string PacnewPathOf(std::string_view iniPath);

	/**
	 * Whether a value of [Admin] Enabled lets the game load the DLL: off only for false
	 * in any case or exactly 0, once trimmed.
	 */
	bool IsSwitchValueOn(std::string_view value);

	/**
	 * Whether sc4pac's copy of a loader ini can be what a missing one is made from (6.5): the
	 * editor loads it, and no UTF-8 byte order mark sits right before [Admin] on its first
	 * line, which would hide the section from the game in the file made from it. A switch for
	 * a DLL whose copy is not usable is created from the switch alone.
	 */
	bool IsPacnewUsable(std::string_view pacnewBytes);

	/**
	 * Whether an edit is a loader ini's [Admin] Enabled: section and key compared without
	 * case.
	 */
	bool IsSwitchEdit(PendingEdit const& edit);

	/**
	 * The edit that switches a DLL on or off: [Admin] Enabled, true or false, the whole
	 * value, comments dropped (6.5).
	 */
	PendingEdit MakeSwitchEdit(bool isOn);

	/**
	 * What switching a DLL on or off writes (6.5's table):
	 * - a loaded DLL with a loader ini: written now, in place;
	 * - a DLL without a loader ini: a queued creation, from _sc4pacnew when there is a usable
	 *   one (IsPacnewUsable), else from the edit alone ([Admin] and Enabled=false); switched
	 *   on, the same item with Enabled=true, which the queue's merging turns into no item, or
	 *   into the removal of a creation still waiting (G9: a file is never deleted);
	 * - a DLL that is not loaded: a queued edit in place, as the loader reads the ini of a DLL
	 *   it has not loaded whenever any file name in the folder changes (6.3).
	 * A loader ini the editor or the game would misread is refused, whichever way it goes, so
	 * the player learns it at Accept rather than at the close.
	 */
	SwitchPlan PlanSwitch(SwitchFacts const& facts, bool shouldBeOn);

	/**
	 * Whether the game loads the DLL at the next start: a queued switch edit decides, else the
	 * loader ini, else, for a missing one, the usable _sc4pacnew copy a queued creation is made
	 * from, else on. queuedItem is the queue's item for the loader ini, or null.
	 */
	bool IsOnAtNextStart(SwitchFacts const& facts, PendingItem const* queuedItem);

	/**
	 * Whether a switch edit changes nothing, for TargetFileState: an existing loader ini read
	 * by the game's rule (IsEnabledForGame) already gives its value. Without one the game
	 * loads the DLL, so a switch off is never held, and a switch on is held unless a usable
	 * _sc4pacnew copy reads as off, as a creation waiting in the queue would bring that off
	 * with it.
	 */
	bool IsSwitchEditHeld(PendingEdit const& edit, SwitchFacts const& facts);

	/**
	 * Splits a queued item for the start (6.3, after a crash): an Enabled=true for a DLL the
	 * game's COM does not list waits for this session's close, since the loader may have
	 * passed that DLL already and would then load it at the first file name change mid-session.
	 * Everything else may be written now. outNow and outHeld are copies of the item with the
	 * edits each keeps; outHeld keeps no creation, created keys or required keys, which belong
	 * to the write now. False, with outNow the whole item, when nothing waits.
	 */
	bool SplitForStart(PendingItem const& item, bool isDllListed, PendingItem& outNow, PendingItem& outHeld);
}
