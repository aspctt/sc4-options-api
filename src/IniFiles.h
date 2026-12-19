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
 * Reading and writing ini files on disk (docs/mod-options.md 6.2 rules 1, 10 and 11, and 6.3):
 * mods' inis and the game's loader inis are written in place, after a backup and with a
 * journal record, then read back; the plugin's own small files outside the Plugins folders
 * are replaced whole through a temporary file and a rename.
 *
 * Nothing here calls the game, so tests/ runs every rule on files in a temporary folder. The
 * editing itself happens on bytes in memory (IniDocument.h); this module only moves bytes.
 */
namespace optionsapi
{
	//// Types

	/** What reading a whole file found. */
	enum class FileReadResult : uint32_t
	{
		Read,

		// No file at the path, or no folder above it
		Missing,

		// Over MAXIMUM_INI_BYTES, so nothing was read (6.2 rule 1)
		TooLarge,

		// Windows refused to open it for reading
		AccessDenied,

		// Another program holds it without sharing reads, or locked a range of it
		InUse,

		// Any other failure, with its Windows error
		Failed,
	};

	/** A whole file's bytes, or why there are none. */
	struct FileRead
	{
		FileReadResult result = FileReadResult::Failed;
		std::string bytes;
		uint32_t windowsError = 0;

		// The file's read-only attribute, which makes its rows read-only (6.2 rule 1)
		bool isReadOnly = false;
	};

	/** What writing an ini did, or why it did nothing. */
	enum class IniWriteOutcome : uint32_t
	{
		Written,

		// The file no longer holds the bytes the caller built its edit from: someone wrote it
		// meanwhile, so nothing was written (6.2 rule 9)
		ChangedMeanwhile,

		// The backup could not be made, so the file was not touched (6.2 rule 10, G13)
		BackupFailed,

		// The journal record could not be written, so the file was not touched (6.3)
		JournalFailed,

		// Writing.ini still holds the record of an earlier write, which the next start must
		// repair first: a new record would replace it, so nothing is written until then (6.3)
		UnfinishedWrite,

		// Opening or writing failed. The old bytes were put back where anything was written.
		WriteFailed,

		// The bytes read back differ from the bytes written. The old bytes were put back.
		ReadBackDiffered,

		// Create only: a file is at the path already, so nothing was written
		AlreadyExists,
	};

	/** The result of writing one ini. */
	struct IniWriteReport
	{
		IniWriteOutcome outcome = IniWriteOutcome::WriteFailed;

		// A few plain words for the page after "Not saved: ", such as "access denied (error
		// 5)" or "the file read back differently"; empty once written
		std::string reason;
		uint32_t windowsError = 0;

		// The path Windows wrote to (GetFinalPathNameByHandleW, UTF-8, without its \\?\ start),
		// and whether it lies in the VirtualStore, where only programs without a manifest see
		// it (6.3, VirtualStore)
		std::string finalPath;
		bool isInVirtualStore = false;

		// After a failed write: whether the file holds its old bytes again. False when putting
		// them back failed too, which the page and the log must say.
		bool areOldBytesBack = true;
	};

	/** Whether something is at a path, told apart from a check that failed. */
	enum class PathState : uint32_t
	{
		Present,

		// Windows says no file or no folder above it (ERROR_FILE_NOT_FOUND,
		// ERROR_PATH_NOT_FOUND, ERROR_INVALID_NAME)
		Missing,

		// The check failed for another reason, such as access denied on a folder above or a
		// network path that did not answer (ERROR_BAD_NETPATH included): nothing may be dropped
		// or created on it
		Unknown,
	};

	/** Which backup of a file: the one from before the first edit ever, or the latest. */
	enum class BackupKind : uint32_t
	{
		// X.original.ini, made once, before the plugin's first write to X.ini ever
		Original,

		// X.previous.ini, made again before every write
		Previous,
	};

	/**
	 * Writes inis in place with backups and a journal, all kept in the plugin's own folder,
	 * <user folder>\SC4OptionsAPI, which no watcher of the game sees (6.2 rule 10).
	 *
	 * Backups go to Backups\Game or Backups\User after the Plugins folder the target sits in,
	 * so two files of one name in both folders keep apart; a target in neither goes under
	 * Backups\Other, in a folder named after its own folder. The journal is Writing.ini
	 * (6.3, torn writes): one record while a write runs, removed once the file reads back as
	 * meant or holds its old bytes again. Only one record is ever kept, so a write in place
	 * or a creation waits (UnfinishedWrite) until the next start has repaired the one there.
	 */
	class IniFileWriter
	{
	public:
		/**
		 * Full paths, UTF-8, without a trailing separator: the plugin's own folder, made when
		 * first needed, and both Plugins folders (the same one twice when they are one folder).
		 */
		IniFileWriter(std::string stateFolder, std::string gamePluginsFolder, std::string userPluginsFolder);

		std::string const& GetStateFolder(void) const;

		/** <state folder>\Writing.ini */
		std::string GetJournalPath(void) const;

		/**
		 * Where a target's backup of a kind goes: Backups\<Game|User>\X.original.ini or
		 * X.previous.ini, and for a target in neither Plugins folder
		 * Backups\Other\<16 hexadecimal digits of the SHA-256 of its folder's path, lower-cased
		 * ASCII>\X.original.ini, so two files of one name in different folders keep apart.
		 */
		std::string GetBackupPath(std::string const& targetPath, BackupKind kind) const;

		/**
		 * Writes new bytes over an existing file in place (6.2 rules 10 and 11): opens it
		 * (OPEN_EXISTING, read and write, shared for reading only), reads it through that handle
		 * and stops with ChangedMeanwhile unless it holds expectedBytes; makes X.original.ini if
		 * there is none yet and X.previous.ini, each through a temporary file and a rename in the
		 * backup folder, and stops with BackupFailed when either fails; records the write in the
		 * journal (JournalFailed otherwise); writes from offset 0, SetEndOfFile,
		 * FlushFileBuffers, notes the final path; reads the file back while the handle is still
		 * open; closes. On a failed write or a read back that differs, the old bytes go back
		 * through that same handle before it closes, so no other program can take the file in
		 * between. A read that fails is tried once more after a short wait, and only a read that
		 * worked and found the old bytes counts them as back. Never a temporary file and a
		 * rename for the target, which the game's watcher would hear (6.3). UnfinishedWrite,
		 * touching nothing, while Writing.ini exists; JournalFailed, touching nothing, when
		 * Windows cannot tell whether it does.
		 */
		IniWriteReport WriteInPlace(std::string const& targetPath, std::string_view expectedBytes, std::string_view newBytes);

		/**
		 * Creates a file that does not exist: records the creation in the journal, then
		 * CreateFileW(CREATE_NEW), writes, flushes, notes the final path, closes and reads back.
		 * AlreadyExists, writing nothing, when a file is there; WriteFailed, writing nothing,
		 * when Windows cannot tell whether one is. A read back that differs leaves the file and
		 * its journal record, so the next start writes it again (6.3). UnfinishedWrite, touching
		 * nothing, while Writing.ini exists. When CREATE_NEW is refused and the record just
		 * written cannot be removed, JournalFailed, as that record names a file this plugin did
		 * not make.
		 */
		IniWriteReport Create(std::string const& targetPath, std::string_view bytes);

		/**
		 * Writes a file the journal says was being created, again, in place (6.3, torn
		 * writes): when the target holds anything the new bytes do not start with, its current
		 * bytes are copied to Backups\<...>\X.torn.ini first, so a file the player put there
		 * since is never lost (BackupFailed, writing nothing, when that copy fails); then the
		 * record is replaced by one for these bytes. Used by recovery only, while the old
		 * record is there, so Writing.ini is not checked.
		 */
		IniWriteReport RewriteCreation(std::string const& targetPath, std::string_view bytes);

		/**
		 * Puts a backup back over its target, in place, without a new backup or journal record:
		 * recovery calls it with the record's own backup path while the torn write's record is
		 * still there, so a second crash puts the backup back again at the next start. The
		 * target's current bytes are copied to Backups\<...>\X.torn.ini first, so an edit the
		 * player made after the crash is never lost (BackupFailed, writing nothing, when that
		 * copy fails). A target that holds the backup's bytes already is not written, and the
		 * report says Written. Writing.ini is not checked.
		 */
		IniWriteReport RestorePrevious(std::string const& targetPath, std::string const& backupPath);

	private:
		std::string stateFolder;
		std::string gamePluginsFolder;
		std::string userPluginsFolder;
	};

	//// Public API

	/**
	 * Reads a whole file, opened shared for reading, writing and deletion, so a mod that keeps
	 * its own file open does not stop the read. Reads nothing past MAXIMUM_INI_BYTES.
	 */
	FileRead ReadWholeFile(std::string const& path);

	/**
	 * A failed read in a few plain words for the page and the log, such as "the file is in
	 * use (error 32)" or "it is over 1 MiB". Empty for a read that worked.
	 */
	std::string DescribeReadFailure(FileRead const& read);

	/**
	 * The same words for a reason that already sits in brackets, as
	 * DescribeWindowsErrorInsideBrackets gives them: "Pending.ini could not be read (the file
	 * is in use, error 32)". Empty for a read that worked.
	 */
	std::string DescribeReadFailureInsideBrackets(FileRead const& read);

	/**
	 * A path from GetFinalPathNameByHandleW without its \\?\ start: \\?\UNC\server\share
	 * becomes \\server\share, \\?\C:\x becomes C:\x, anything else stays as it is.
	 */
	std::string TrimFinalPathPrefix(std::string_view finalPath);

	/**
	 * Whether a final path lies in the VirtualStore: it holds \VirtualStore\, ignoring ASCII
	 * case.
	 */
	bool IsInVirtualStore(std::string_view finalPath);

	/** Whether anything, file or folder, is at a path. Any failure of the check counts as no. */
	bool DoesPathExist(std::string const& path);

	/** Whether anything is at a path, with a failed check told apart from a missing file. */
	PathState GetPathState(std::string const& path);

	/**
	 * Replaces one of the plugin's own files, outside both Plugins folders, whole: writes a
	 * temporary file beside it and moves it over the old one with MoveFileExW(
	 * MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH), so the file is either old or new,
	 * never torn (6.3, the queue). Makes the folder, and the folders above it, when missing.
	 * False with the reason in DescribeWindowsError's words, leaving the old file.
	 */
	bool ReplaceFileWhole(std::string const& path, std::string_view bytes, std::string& outReason);

	/**
	 * Deletes one of the plugin's own files. A file already gone counts as deleted. False with
	 * the reason in DescribeWindowsError's words.
	 */
	bool DeleteOwnFile(std::string const& path, std::string& outReason);

	/**
	 * Deletes the temporary files ReplaceFileWhole leaves when the process dies between writing
	 * one and moving it ("<name>.<pid>.tmp"), in a folder of the plugin's own and the folders
	 * below it, except those of this process and of any process of that id that still runs,
	 * such as a second copy of the game. Links to folders are not followed. Called once a
	 * session, at the start.
	 */
	void RemoveLeftoverTemporaryFiles(std::string const& folder);

#if !defined(NDEBUG)
	/**
	 * Debug builds only: the next write in place or creation ends the process halfway through,
	 * after half its bytes are flushed, as a crash would (docs/mod-options.md 9, step 5). The
	 * director asks for it on the launch switch -OptionsAPITearWrite.
	 */
	void RequestTornWrite(void);
#endif
}
