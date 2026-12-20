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

#include "IniDocument.h"

#include <stddef.h>
#include <stdint.h>

#include <string>
#include <string_view>
#include <vector>

/**
 * The queue of changes that wait for the game to close (docs/mod-options.md 6.3): files to
 * create in a Plugins folder, and loader inis of DLLs the game has not loaded, which the game's
 * folder watcher could read half-written. It holds values, not copies of files: one item per
 * target file, with the edits made to it.
 *
 * This part is pure: merging an Accept's changes into the queue, the text of Pending.ini, what
 * a flush does with each item, and the bytes of a created file. Reading and writing files, the
 * journal and crash recovery build on it (6.3, plan step 5).
 */
namespace optionsapi
{
	//// Types

	/** Where a target file that does not exist comes from when the queue is flushed. */
	enum class CreationSource : uint32_t
	{
		// Nowhere: the target exists and is edited in place. One removed by the flush is made
		// again from the DLL's switch alone when the item holds it, else the item is dropped
		// (QueueStore.cpp).
		None,

		// A copy of <name>_sc4pacnew.ini beside it, as it is at the flush, with the edits and
		// required keys applied; from the item's created keys instead when that copy is gone,
		// or cannot give the file (for an item with the DLL's switch, any reason; for another,
		// a copy no try can read as it is), and the item has them, else, for an item with the
		// switch, from its switch alone (QueueStore.cpp)
		Pacnew,

		// The item's created keys, each at the value the page showed for the missing file, then
		// the edits and required keys applied (6.3)
		Declaration,

		// The edits alone, such as [Admin] and Enabled=false for a DLL without an ini (6.5).
		// The flush writes only the DLL's switch so, never settings edits, which would make a
		// partial settings file (QueueStore.cpp).
		Edits,
	};

	/** One key's value as the queue writes it, with the rules of the row it came from. */
	struct PendingEdit
	{
		std::string section;
		std::string key;
		std::string value;

		// The row's MatchCase and CommentsAfterValues, so the flush needs no declaration
		NameMatch match = NameMatch::IgnoringCase;
		CommentsAfterValues comments = CommentsAfterValues::Drop;
	};

	/** Everything waiting for one target file. */
	struct PendingItem
	{
		// Full paths, UTF-8: the ini to write, and the DLL it belongs to, which must still be
		// there at the flush (G11)
		std::string targetPath;
		std::string dllPath;

		CreationSource source = CreationSource::None;

		// The keys a creation from the declaration writes, in the declaration's order. Each holds
		// the value the page shows for its row while the file is missing, which is what
		// TargetFileState answers for it, and not the row's Default: an edit back to the shown
		// value is dropped as held, so a created key holding another value would write that
		// instead of what the player chose. Creating the file then changes nothing but the
		// player's edits. Kept for a Pacnew creation too when the declaration may make the file,
		// as the fallback when the _sc4pacnew file is gone or cannot give the file at the flush
		// (CreateFile). With the required keys they name every key the mod lets a write add, so
		// the flush never adds the key of an edit outside them (QueueStore.cpp, CanAddEditKey).
		std::vector<PendingEdit> createdKeys;

		// The keys of the Required and Hidden rows (6.2 rule 8, unless AddKey=no), each with its
		// row's default: a file the flush writes gets each one it lacks, and one it holds keeps
		// its value whatever that is. They repair partial files, such as an SC4AutoSave.ini that
		// fails its mod for want of a key. They are not changes the player made, so they are
		// never dropped as held, and they never keep an item alone: an item with no edits and no
		// creation request goes whatever its required keys.
		std::vector<PendingEdit> requiredKeys;

		// The player ticked "Create X.ini with the settings below" on a FileRequired page, which
		// keeps a creation without edits (6.3)
		bool isCreationRequested = false;

		// The player's edits, in the order they were made, one per key
		std::vector<PendingEdit> edits;
	};

	/**
	 * Answers what a target file holds now, as the row that made an edit reads it, so the queue
	 * can drop an edit back to it. A missing key in a file that exists holds what the mod runs
	 * on without it: its WhenMissing value, or for a loader ini's [Admin] Enabled, true. A
	 * target that does not exist yet holds what the page shows for it while it is missing: for
	 * an item that creates it from _sc4pacnew, that file's value where it has the key, and
	 * otherwise the value the mod runs on without the key, as above. That is the value the
	 * creation writes when the player leaves a row alone, so an edit dropped as held still ends
	 * where the player left it (G10).
	 */
	class TargetFileState
	{
	public:
		virtual bool IsHeldNow(std::string_view targetPath, PendingEdit const& edit) = 0;

	protected:
		~TargetFileState(void) = default;
	};

	/** What the flush does with an item, decided in the order of 6.3 (G11). */
	enum class FlushAction : uint32_t
	{
		// Its DLL is gone: dropped, with a log line
		DropDllGone,

		// The target exists now: edited in place, whatever the creation source was
		EditInPlace,

		// Created from the current _sc4pacnew file
		CreateFromPacnew,

		// Created from the item's declaration keys
		CreateFromDeclaration,

		// Created from the edits alone
		CreateFromEdits,

		// The target is missing and its source is gone, with no declaration keys to fall back
		// to; or it never had a source: dropped, with a log line
		DropSourceGone,
	};

	/** What the flush finds on disk for an item. */
	struct FlushFacts
	{
		bool isDllPresent = false;
		bool isTargetPresent = false;
		bool isPacnewPresent = false;
	};

	/** What the flush could not write of an item, each by its index in the item's own list. */
	struct RefusedWrites
	{
		std::vector<size_t> edits;
		std::vector<size_t> requiredKeys;
	};

	/** The queue, merged as each Accept adds to it. */
	class PendingWrites
	{
	public:
		/**
		 * Merges an Accept's edits for one file (6.3, merging): a new edit replaces an earlier one
		 * of the same key, an edit back to what the file holds removes it, and an item left with
		 * no edits goes unless its creation was requested. The item's source, DLL, created keys,
		 * required keys and creation request replace the queued item's, so the caller passes the
		 * item as the page now wants it. False, changing nothing, when Pending.ini could not give
		 * the item back: a path, section, key or value holding a line break or a NUL, or with
		 * spaces or tabs at either end; an empty path, section or key; a source, match or comment
		 * rule that is none of the enum's values; or a queue whose Pending.ini would pass
		 * MAXIMUM_INI_BYTES with the item merged in, which Load would refuse whole, losing every
		 * queued item at the next start rather than this one Accept.
		 */
		bool Add(PendingItem const& item, TargetFileState& state);

		/** Drops edits back to what their files hold, and items left empty, as at a new opening. */
		void Prune(TargetFileState& state);

		/** Removes a target's item, as after the flush wrote it. False when none was queued. */
		bool Remove(std::string_view targetPath);

		std::vector<PendingItem> const& GetItems(void) const;
		bool IsEmpty(void) const;

		/**
		 * The value queued for a key, which the page shows over the file's (6.3). False
		 * when none is.
		 */
		bool FindQueuedValue(std::string_view targetPath, std::string_view section, std::string_view key, std::string& outValue) const;

		/** The text of Pending.ini. */
		std::string Save(void) const;

		/**
		 * Reads Pending.ini's text, replacing the queue. False when the text is not a queue this
		 * plugin wrote, leaving the queue empty; an item it cannot read is skipped and named in
		 * the problems, and so is an item left with no edits and no creation request once its
		 * damaged parts are skipped, as Add would not keep it.
		 */
		bool Load(std::string_view bytes, std::vector<std::string>& outProblems);

	private:
		std::vector<PendingItem> items;
	};

	//// Public API

	/**
	 * How many changes an item holds, for the log and the Options API page: one per edit, or
	 * one for an item that holds no edit and only asks for its file to be created (the host
	 * row "Create X.ini with the settings below"), which Accept counts as a change too.
	 */
	size_t CountItemChanges(PendingItem const& item);

	/** What the flush does with an item, given what is on disk (6.3, G11). */
	FlushAction PlanFlush(PendingItem const& item, FlushFacts const& facts);

	/**
	 * The bytes of a file created from an item's declaration keys or its edits alone: a comment
	 * naming SC4 Options API, then each section in the order its first key came, each key with
	 * its edited value where the player changed it, edits for other keys after them, then the
	 * item's required keys that neither gave, LF endings, a blank line between sections. From
	 * the edits alone it holds the edits and nothing else, as it is a loader ini (6.5); the
	 * flush gives it the item's switch edits alone (QueueStore.cpp).
	 */
	std::string BuildCreatedFile(PendingItem const& item, FlushAction action);

	/**
	 * Applies an item's edits, then its required keys the document lacks, as the flush does to
	 * a file it edits in place or copied from _sc4pacnew (6.2 rules 7 and 8). A required key is
	 * written only where its key or section is missing, never over a key the file holds or
	 * into a section the editor will not write. False when an edit or a required key was
	 * refused; the refused ones are listed by index.
	 */
	bool ApplyPendingEdits(IniDocument& document, PendingItem const& item, RefusedWrites& outRefused);
}
