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

#include "Declarations.h"
#include "ModOptionsPage.h"
#include "ModSwitches.h"
#include "PendingWrites.h"
#include "SettingsPage.h"

#include <stddef.h>
#include <stdint.h>

#include <string>
#include <string_view>
#include <vector>

/**
 * What Accept writes for a mod's page (docs/mod-options.md 6.2, 6.3, 6.5 and 7.5), one file at
 * a time: the changed rows whose values live in it, the host "Create X.ini" row, and, when the
 * file is the DLL's loader ini, the DLL's switch, folded into the same write or queued item so
 * neither replaces the other. A file is written in place now, queued for the game's close, or
 * refused; each row says whether it was saved, refused, or left as someone else wrote it.
 *
 * Also the rows' own rule for the queue's merging: whether an edit changes nothing in a file.
 *
 * Pure: the files come in as bytes read just before (6.2 rule 9); writing them, merging the
 * queue and saving it are the window's (ModOptionsWindow.cpp) and QueueStore.h's.
 */
namespace optionsapi
{
	//// Types

	/** What Accept does with one file of a page. */
	enum class FileSaveKind : uint32_t
	{
		// Nothing in it changed
		Nothing,

		// Written in place now: FileSavePlan::newBytes over FileSavePlan::readBytes, through
		// IniFileWriter::WriteInPlace
		WriteNow,

		// Merged into the queue: FileSavePlan::item, written at the game's close
		Queue,

		// Not saved at all: FileSavePlan::refusal says why, for every changed row of the file
		Refused,
	};

	/** What Accept did with one changed row of a file. */
	enum class RowSaveResult : uint32_t
	{
		// In the file's new bytes, or in the queued item
		Saved,

		// Its key in the file differs from what the window opened with: someone else wrote it
		// meanwhile, so it is left as they wrote it and reported (6.2 rule 9)
		ChangedMeanwhile,

		// The editor or the row's rules refused it; reason says why
		Refused,
	};

	/** One changed row's part in a file's save. */
	struct RowSave
	{
		// The row, by its index in the page's settings
		size_t setting = 0;

		RowSaveResult result = RowSaveResult::Saved;

		// Refused: a whole sentence for the row's "Not saved" line. ChangedMeanwhile: the value
		// the file holds now, empty when its key is gone, for the notice and the log.
		std::string reason;

		// ChangedMeanwhile only: the key was gone and the row is Required or Hidden, so the
		// write put it back at its Default (6.2 rule 8) rather than leaving it as the other
		// program left it; the notice says so
		bool isDefaultPutBack = false;
	};

	/** What the save of one file needs to know besides its rows and its bytes. */
	struct FileSaveContext
	{
		// The DLL the page belongs to, and whether it runs this session: the loader ini of a
		// DLL that does not run is written only when the game closes (6.3)
		std::string dllPath;
		bool isDllRunning = true;

		// Whether the file was there when the window opened. A file that appeared or went
		// since is refused whole, as the page showed something else.
		bool wasPresentWhenOpened = true;

		// Whether Pending.ini could not be read at this start: a save that needs the queue is
		// refused then (QueueStore::IsReadOnly)
		bool isQueueReadOnly = false;

		// For the loader ini only: whether the DLL's switch changed, and to what. It is folded
		// into this file's write or item (6.5), checked first with PlanSwitch's refusals.
		bool isSwitchChanged = false;
		bool shouldBeOn = true;

		// The queue's item for this file as the candidate queue holds it now, or null
		PendingItem const* queuedItem = nullptr;
	};

	/** What Accept does with one file. */
	struct FileSavePlan
	{
		FileSaveKind kind = FileSaveKind::Nothing;
		std::string targetPath;

		// WriteNow: the bytes the plan was made from, which WriteInPlace expects to find, and
		// the bytes to write over them
		std::string readBytes;
		std::string newBytes;

		// Queue: the item to merge, as the page wants it now: the file's creation source,
		// created keys, required keys and creation request, and the edits of this Accept,
		// the switch's among them. WriteNow: the queued item for the file with the edits just
		// written, which the window merges into the candidate queue after the write, so the
		// merge drops a queued edit of the same key as held rather than let the close write
		// it back (empty targetPath when the queue holds no item for the file). Nothing gives
		// it the same way when rows were saved without a write, as a row moved from the
		// queue's value back to the one the file holds: merged, it drops that queued value.
		PendingItem item;

		// Refused: why, a whole sentence for every changed row of the file
		std::string refusal;

		// The changed rows of the file and what became of each
		std::vector<RowSave> rows;

		// Whether the DLL's switch is in this save. When the loader ini refuses it
		// (switchRefusal not None), this is false and the rows are planned without it, and the
		// window reports the switch's failure as for a DLL without settings. A file refused
		// whole keeps it true: the switch was in the save that failed.
		bool hasSwitch = false;
		SwitchRefusal switchRefusal = SwitchRefusal::None;

		// The file switchRefusal was found in, as the player sees its name, for its sentence
		// (DescribeSwitchRefusal): the loader ini, or for a missing one sc4pac's copy it is to
		// be created from ("SC4AutoSave_sc4pacnew.ini"), which the missing file cannot be
		// blamed for. Empty while switchRefusal is None.
		std::string switchRefusalFileName;

		// Whether the file is made by this save (a creation queued), for the notice: "X.ini is
		// created when the game closes."
		bool isCreation = false;
	};

	//// Public API

	/**
	 * Plans saving one file of a page at Accept, from the page's rows, the declaration (for
	 * its Required and Hidden rows and its CreateFile rule), the file as read just now, and
	 * the context:
	 * - a file there now, not the loader ini of a DLL that does not run: WriteNow. Its document
	 *   gets each changed row's spelled value (SpellSettingValue) unless the row's key now
	 *   differs from openedFileKey (ChangedMeanwhile), then the folded switch, then the
	 *   Required and Hidden keys it lacks, with their defaults (ApplyPendingEdits); the new
	 *   bytes must pass IsFaithfulEdit and read back by every row's rules, the switch by the
	 *   game's, or the file is Refused. Nothing left to write gives Nothing.
	 * - a file there now that is the loader ini of a DLL that does not run: Queue, source None.
	 * - a file missing now: Queue, a creation from sc4pac's copy when usable, else from the
	 *   declaration when CreateFile=Declaration, else Refused; created keys for every storing
	 *   row of the file that may add its key, each at the value the page shows while the file
	 *   is missing (the copy's, else WhenMissing), never the queue's. A folded switch that
	 *   goes into a creation from the copy with anything else (rows, a creation request, or
	 *   the queue's own edits) is checked against the copy first, and refused alone there. A
	 *   folded switch for a loader ini no creation may make is still queued alone (6.5): from
	 *   a usable copy even under CreateFile=Never, else from its edit alone, keeping the
	 *   creation the queue holds for the file when there is one; the file's changed rows are
	 *   refused.
	 * - a non-ASCII Text value for a file that does not hold UTF-8: that row Refused.
	 * - a save that needs the queue while it cannot be saved, or a file that appeared or went
	 *   since the opening, or one that cannot be read now: Refused.
	 */
	FileSavePlan PlanFileSave(std::vector<PageSetting> const& settings, Declaration const& declaration, SettingsFileFacts const& file, FileSaveContext const& context);

	/**
	 * Whether an edit of a row's key changes nothing in a file, by the row's rules
	 * (IsSameSettingValue): what the row shows from the file there, or while it is missing
	 * from sc4pac's copy, else WhenMissing (PendingWrites.h, TargetFileState). A file there
	 * that cannot be read holds nothing, so no edit is held.
	 */
	bool IsEditHeldByRow(DeclaredSetting const& row, SettingsFileFacts const& file, std::string_view value);

	/**
	 * The queue's edit for a row's value: its section and key, the value spelled as the row
	 * writes it, and its MatchCase and comment rule.
	 */
	PendingEdit MakeRowEdit(DeclaredSetting const& row, std::string_view value);

	/**
	 * Re-keys a queued item's edits, created keys and required keys to the rows they name, as
	 * the page reads them: each whose section and key name, ignoring ASCII case, a storing row
	 * of the declaration whose File is the item's target's file name takes that row's section,
	 * key, MatchCase and comment rule, its value spelled by the row when the row may store it.
	 * An item left in Pending.ini by an earlier session may carry other rules (a declaration
	 * changed since), and the close would then write a value the page does not show, or a
	 * created or required key under a spelling the mod does not read. True when anything
	 * changed. Switch edits and keys no row names stay as they are.
	 */
	bool AlignQueuedEdits(PendingItem& item, Declaration const& declaration);
}
