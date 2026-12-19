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

#include <stdint.h>

#include <string>
#include <string_view>

/**
 * The write journal's record and what the next start does with one left behind
 * (docs/mod-options.md 6.3, torn writes, G6). Before every write in place and every creation,
 * <user folder>\SC4OptionsAPI\Writing.ini names the target and the length and SHA-256 of the
 * bytes meant for it; the record goes once the file reads back as meant. A record found at
 * the next start means the process died mid-write.
 *
 * This part is pure: the record's text and the decision. Writing the record and acting on the
 * decision are IniFiles.h's and QueueStore.h's.
 */
namespace optionsapi
{
	//// Types

	/** What the recorded write was doing. */
	enum class JournalKind : uint32_t
	{
		// Writing over an existing file in place, after its .previous backup was made
		Edit,

		// Creating a file that did not exist
		Create,
	};

	/** One write that was running. */
	struct JournalRecord
	{
		JournalKind kind = JournalKind::Edit;

		// The file written, a full path in UTF-8
		std::string targetPath;

		// The length and SHA-256 (64 lower-case hexadecimal digits) of the bytes meant for it
		uint64_t length = 0;
		std::string sha256;

		// An edit's .previous backup, which holds the bytes from before the write
		std::string backupPath;
	};

	/** What the target and its backup hold when a record is found at the start. */
	struct TornWriteFacts
	{
		bool isTargetPresent = false;

		// The target's length and SHA-256, when it is there and could be read
		bool wasTargetRead = false;
		uint64_t targetLength = 0;
		std::string targetSha256;

		bool isBackupPresent = false;
	};

	/** What recovery does with a record found at the start (6.3). */
	enum class TornWriteAction : uint32_t
	{
		// The target holds the bytes meant for it: the write finished and only the record was
		// left behind. The record goes.
		KeepTarget,

		// An edit stopped halfway: its .previous backup goes back over the target, in place
		RestoreBackup,

		// An edit stopped halfway and its backup is gone: the target is left as it is, and the
		// log and the page say so
		LeaveDamaged,

		// The target is there but cannot be read now (in use, access denied): the record is
		// kept, so the next start tries again, and nothing is written meanwhile
		RetryLater,

		// A creation's target is longer than the bytes meant for it, so it is no torn prefix of
		// them but a file someone put there since: it is kept, and the record goes
		TargetReplaced,

		// A creation stopped halfway: written again in place from its queued item
		RewriteCreation,

		// The target is not there: a creation that never reached the disk, whose item is still
		// queued and creates it as usual, or an edit whose file someone removed since. The
		// record goes.
		TargetMissing,
	};

	//// Public API

	/**
	 * The text of Writing.ini: a [Write] section with Format=1, Kind=Edit or Create, Target,
	 * Length, Sha256 and, for an edit, Backup, LF endings.
	 */
	std::string SaveJournalRecord(JournalRecord const& record);

	/**
	 * Reads Writing.ini's text. False, leaving the record empty, for text this plugin did not
	 * write: a missing or unknown key, format or kind, a length that is not a whole number, a
	 * hash that is not 64 hexadecimal digits, an empty target, or an edit without a backup.
	 */
	bool LoadJournalRecord(std::string_view bytes, JournalRecord& outRecord);

	/** What recovery does with a record, given what is on disk (6.3, torn writes). */
	TornWriteAction DecideTornWrite(JournalRecord const& record, TornWriteFacts const& facts);
}
