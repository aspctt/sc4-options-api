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

#include "IniFiles.h"
#include "PendingWrites.h"

#include <stddef.h>

#include <string>
#include <string_view>
#include <vector>

/**
 * The queue on disk (docs/mod-options.md 6.3): <user folder>\SC4OptionsAPI\Pending.ini, saved
 * whole at each Accept, applied at the game's close (PostAppShutdown) and, when a session
 * left items behind, at the next start (OnStart); and the journal's recovery, which finishes
 * or undoes a write the last session left half done.
 *
 * Nothing here calls the game: the game's COM library list comes in through LibraryList, so
 * tests/ runs every case on files in a temporary folder.
 */
namespace optionsapi
{
	//// Types

	/** Answers which DLLs the game's COM lists, which the start needs (6.3). */
	class LibraryList
	{
	public:
		/** Whether the COM's library list holds this DLL's path. */
		virtual bool IsListed(std::string_view dllPath) const = 0;

	protected:
		~LibraryList(void) = default;
	};

	/** When the queue is applied. */
	enum class QueueMoment : uint32_t
	{
		// Our OnStart, inside the game's loader, before its watchers start: every item but an
		// Enabled=true for a DLL the COM does not list (ModSwitches.h, SplitForStart)
		Start,

		// PostAppShutdown, once the game stopped both watchers: every item
		Close,
	};

	/**
	 * What reading, recovering and applying the queue did, for the log and the Options
	 * API page.
	 */
	struct QueueReport
	{
		// Edits written, counted one per key
		size_t savedChanges = 0;

		// Edits whose item failed and stays queued for the next try
		size_t failedChanges = 0;

		// Enabled=true edits waiting for this session's close (Start only)
		size_t heldChanges = 0;

		// File names of DLLs whose items were dropped because the DLL is gone
		std::vector<std::string> droppedForMissingDll;

		// File names of targets put back from their .previous backup after a torn write
		std::vector<std::string> restoredFiles;

		// File names of targets written in place that went to the VirtualStore
		std::vector<std::string> virtualStoreFiles;

		// Whole sentences for the Options API page and the log, about anything else that went
		// wrong: Pending.ini unreadable, a torn file without a backup, an edit refused for good
		std::vector<std::string> problems;

		// Whether a write record still waits for the next start once Apply is done, so nothing
		// more is written this session (UnfinishedWrite): failed changes then wait for the next
		// start, not for the close, and the page and the log say so
		bool isWaitingForRepair = false;
	};

	/** Pending.ini and the items in it. */
	class QueueStore
	{
	public:
		/**
		 * The writer's state folder holds Pending.ini, and its journal is the one
		 * recovered.
		 */
		explicit QueueStore(IniFileWriter& writer);

		/** <state folder>\Pending.ini */
		std::string GetQueuePath(void) const;

		/**
		 * Reads Pending.ini, replacing the queue in memory. No file is an empty queue. False
		 * when it is not a queue this plugin wrote (over 1 MiB included), leaving the queue
		 * empty and the file moved to Pending.unreadable.ini so a later save cannot overwrite
		 * what the player may want back. False too when it cannot be read now (in use, access
		 * denied, any other read failure) after a few tries 100 ms apart: the file stays where
		 * it is and the store becomes read-only for the session, so neither Apply nor Replace
		 * can overwrite it; the next start reads it again. The report's problems say why.
		 */
		bool Load(QueueReport& report);

		/**
		 * Whether Pending.ini could not be read at Load, so this session must not write it:
		 * Replace refuses and Apply does nothing.
		 */
		bool IsReadOnly(void) const;

		/**
		 * Whether Pending.ini lags the queue held: Apply wrote or dropped items but its save
		 * failed. The window's next Accept then saves even when it changed nothing, so a crash
		 * cannot bring back an item already written.
		 */
		bool IsFileBehind(void) const;

		PendingWrites const& GetQueue(void) const;

		/**
		 * Saves a new queue in place of the one held: Pending.ini replaced whole, or deleted for
		 * an empty queue. False with the reason, keeping the queue held and the file as they
		 * were, so the window can refuse the changes that needed it (8, "Queue cannot be saved").
		 * Refused while the store is read-only.
		 */
		bool Replace(PendingWrites const& queue, std::string& outReason);

		/**
		 * Keeps what a close found that the player must hear at the next start (8): DLLs whose
		 * items were dropped, files that went to the VirtualStore, and problem sentences, in
		 * <state folder>\LastClose.ini through ReplaceFileWhole. Writes nothing when there is
		 * nothing to say, so a session without changes leaves no file.
		 */
		bool SaveCloseReport(QueueReport const& report, std::string& outReason);

		/**
		 * Adds what the last close kept (SaveCloseReport) to a report, then deletes
		 * LastClose.ini. A file this plugin did not write is deleted with a warn.
		 */
		void TakeCloseReport(QueueReport& report);

		/**
		 * Finishes or undoes a write the last session left half done (6.3, torn writes), from
		 * Writing.ini: a target holding the bytes meant for it is kept; an edit is put back
		 * from the .previous backup the record names, unless the target holds that backup's
		 * bytes already; a creation is written again from its queued item, one made from the
		 * switch alone once Pending.ini holds the item reduced to it, as Apply makes it. A file
		 * put there since (longer than a creation's bytes, over 1 MiB, a folder, not the start
		 * of any file the creation may have been writing) is kept, its item left whole for an
		 * in-place write; NUL bytes alone, as a power cut leaves them, count as a torn start.
		 * The record goes once that worked. A target that cannot be read now, a Writing.ini
		 * that cannot be read now, a creation's source that cannot be read now, a Pending.ini
		 * that cannot be saved first, and a failed repair keep the record for the next start,
		 * and meanwhile IniFileWriter writes nothing (UnfinishedWrite). Call it after Load and
		 * before Apply at the start.
		 */
		void RecoverTornWrite(QueueReport& report);

		/**
		 * Applies the queue in order, as at the given moment (6.3): each item is checked with
		 * PlanFlush first (G11), then written by the rules of 6.2 with IniFileWriter, its edits
		 * read back by the game's rule for switches and as written for any other key. Written
		 * and dropped items leave the queue; failed ones stay, as do edits held for the close.
		 * An edit the editor refuses for good (its key now twice in the file, say) is dropped
		 * with a problem sentence, as no later try could write it, and so is an edit of a key
		 * the mod does not want added (one its created and required keys leave out) that the
		 * file lacks. An item that switches its DLL, alone or beside settings edits, is never
		 * stuck on its _sc4pacnew copy: when the copy is gone or cannot give the file
		 * (ModSwitches.h, IsPacnewUsable, or a switch the editor refuses in it), the file is
		 * made from the item's created keys when it kept them, else from the switch alone, so
		 * the switch is never lost; a settings creation whose copy no try can read as it is
		 * falls back to its created keys the same way. Nor is a switch lost with a loader ini
		 * removed since Accept: the file is made again from the switch alone. A creation from
		 * the edits writes the switch alone too, as the file is the DLL's loader ini, never a
		 * partial settings file; one without a switch is dropped. Settings edits a file of the
		 * switch alone leaves out are dropped with a problem sentence, and Pending.ini is saved
		 * without them before the file is created, so neither a crash nor a save that fails
		 * after brings them back to be written into it; when that first save fails, the file
		 * is not created this time and the item stays queued whole. A file Windows cannot say
		 * is there keeps its item queued. While a write record waits for the next start,
		 * nothing is written and the queue stays whole. Saves the queue after.
		 */
		void Apply(QueueMoment moment, LibraryList const& libraries, QueueReport& report);

	private:
		IniFileWriter& writer;
		PendingWrites queue;
		bool isReadOnly = false;
		bool isFileBehind = false;
	};

	/**
	 * What a target file holds on disk now, for the queue's merging (PendingWrites.h): switch
	 * edits by the game's rule (ModSwitches.h), and any other edit only when the file holds
	 * the same value text, read as the edit's comment rule reads it. The rows' own rules are
	 * SettingsFileState's (ModRegistry.h), which the window uses at Accept and which asks
	 * this one for what no row decides: switch edits and keys no row names. This one alone
	 * also prunes the queue at the opening, before the pages are read. Reads the files each
	 * time it is asked, so it sees them as they are at Accept.
	 */
	class DiskFileState final : public TargetFileState
	{
	public:
		bool IsHeldNow(std::string_view targetPath, PendingEdit const& edit) override;
	};
}
