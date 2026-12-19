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

// MinGW's headers hide Vista's calls, GetFinalPathNameByHandleW among them, unless told the
// oldest Windows is Vista or later, and some of its builds default to XP. MSVC's SDK headers
// default to the newest version, so only MinGW is told, and only when the build said nothing.
// It must come before the first header, which fixes the default otherwise.
#if defined(__MINGW32__) && !defined(_WIN32_WINNT)
#define _WIN32_WINNT 0x0600
#endif

#include "IniFiles.h"

#include "FileHash.h"
#include "IniDocument.h"
#include "Logger.h"
#include "WindowsText.h"
#include "WriteJournal.h"

#include <windows.h>

#include <algorithm>
#include <utility>
#include <vector>

namespace optionsapi
{
	//// Types

	namespace
	{
		/** Closes a file handle when it goes out of scope, or earlier through Close. */
		class FileHandle
		{
		public:
			explicit FileHandle(HANDLE openedHandle) : handle(openedHandle)
			{
			}

			~FileHandle(void)
			{
				Close();
			}

			FileHandle(FileHandle const&) = delete;
			FileHandle& operator=(FileHandle const&) = delete;

			HANDLE Get(void) const
			{
				return handle;
			}

			bool IsOpen(void) const
			{
				return handle != INVALID_HANDLE_VALUE;
			}

			/**
			 * Closes the handle now, before the function that holds it ends: a write in place
			 * lets go of its file once the bytes in it are checked, and a creation once they are
			 * written, as it reads them back the way the game will.
			 */
			void Close(void)
			{
				if (handle != INVALID_HANDLE_VALUE)
				{
					CloseHandle(handle);
					handle = INVALID_HANDLE_VALUE;
				}
			}

		private:
			HANDLE handle = INVALID_HANDLE_VALUE;
		};
	}

	//// Constants

	namespace
	{
		// The journal's file in the plugin's own folder (6.3, torn writes)
		constexpr std::string_view JOURNAL_FILE_NAME = "Writing.ini";

		// The backup folders under the plugin's own folder, one for each Plugins folder and one
		// for a target in neither, so two files of one name in both folders keep apart
		constexpr std::string_view BACKUPS_FOLDER_NAME = "Backups";
		constexpr std::string_view GAME_BACKUPS_NAME = "Game";
		constexpr std::string_view USER_BACKUPS_NAME = "User";
		constexpr std::string_view OTHER_BACKUPS_NAME = "Other";

		// How many hexadecimal digits of a folder's SHA-256 name its own folder under
		// Backups\Other: 64 bits, so two folders a player writes to never share one
		constexpr size_t FOLDER_KEY_DIGITS = 16;

		// What goes between a backup's name and its extension: SC4AutoSave.original.ini. A
		// .torn copy holds what a file held when recovery wrote over it (6.3, torn writes).
		constexpr std::string_view ORIGINAL_MARK = ".original";
		constexpr std::string_view PREVIOUS_MARK = ".previous";
		constexpr std::string_view TORN_MARK = ".torn";

		// The end of a temporary file's name, after the target's name and this process's id
		constexpr std::string_view TEMPORARY_EXTENSION = ".tmp";

		// The most digits a process id has in a temporary file's name: a DWORD's ten
		constexpr size_t MOST_PROCESS_ID_DIGITS = 10;

		// How deep RemoveLeftoverTemporaryFiles looks below the folder it is given. The plugin's
		// own folders go two deep (Backups\Other\<key>), so this leaves room and still ends on
		// any loop a link could make.
		constexpr uint32_t MOST_FOLDER_DEPTH = 8;

		// Paths are built with backslashes, as Windows writes them; either separator is read
		constexpr char PATH_SEPARATOR = '\\';
		constexpr std::string_view PATH_SEPARATORS = "\\/";

		// What a final path holds when Windows wrote the file into the VirtualStore (6.3)
		constexpr std::string_view VIRTUAL_STORE_FOLDER = "\\VirtualStore\\";

		// The starts GetFinalPathNameByHandleW gives a path: "\\?\C:\..." for a drive and
		// "\\?\UNC\server\share\..." for a share, which reads as "\\server\share\..."
		constexpr std::string_view LONG_UNC_START = "\\\\?\\UNC\\";
		constexpr std::string_view LONG_PATH_START = "\\\\?\\";
		constexpr std::string_view UNC_START = "\\\\";

		// The most bytes handed to one ReadFile or WriteFile, which keeps every count well
		// inside a DWORD
		constexpr size_t MOST_BYTES_A_CALL = 1024 * 1024;

		// How long a check of what a write left waits before it reads a second time, when the
		// first read failed: long enough for a scanner or a backup program to let go of the
		// file, short enough not to be felt where the game waits for it
		constexpr DWORD READ_RETRY_WAIT_MILLISECONDS = 100;

		// What the page says for new text the read back could never take whole (6.2 rule 1)
		constexpr std::string_view TOO_LARGE_REASON = "the new file would be over 1 MiB";

		// What the page says for a file too large to read (6.2 rule 1)
		constexpr std::string_view TOO_LARGE_READ_WORDS = "it is over 1 MiB";

		// What the page says for a write refused while an earlier one waits for its repair
		constexpr std::string_view UNFINISHED_WRITE_REASON = "an earlier save is not finished; SC4 Options API repairs it at the next start";

#if !defined(NDEBUG)
		// The exit code of a process the Debug tear ends, as abort() would end it
		constexpr UINT TORN_WRITE_EXIT_CODE = 3;
#endif
	}

	//// State

#if !defined(NDEBUG)
	namespace
	{
		// Whether the next write of new bytes ends the process halfway (RequestTornWrite). A
		// plain flag: the director sets it once on the main thread, where every write runs.
		bool isTornWriteRequested = false;
	}
#endif

	//// Private Functions

	namespace
	{
		/**
		 * GetLastError after a failed call, or ERROR_GEN_FAILURE when the call left none, so a
		 * zero error always means success in this file.
		 */
		uint32_t CaptureLastError(void)
		{
			// ERROR_GEN_FAILURE is a long constant, 31, so the cast to uint32_t is exact; a DWORD
			// and a uint32_t are both 32 bits without a sign
			DWORD const error = GetLastError();
			return error == ERROR_SUCCESS ? static_cast<uint32_t>(ERROR_GEN_FAILURE) : error;
		}

		/** What a Windows error from opening or reading a file means to a reader (6.2 rule 1). */
		FileReadResult ClassifyReadError(uint32_t error)
		{
			switch (error)
			{
			case ERROR_FILE_NOT_FOUND:
			case ERROR_PATH_NOT_FOUND:
				return FileReadResult::Missing;

			case ERROR_ACCESS_DENIED:
				return FileReadResult::AccessDenied;

			case ERROR_SHARING_VIOLATION:
			case ERROR_LOCK_VIOLATION:
				return FileReadResult::InUse;

			default:
				return FileReadResult::Failed;
			}
		}

		/** Whether a path names a folder. */
		bool IsFolder(std::wstring const& widePath)
		{
			DWORD const attributes = GetFileAttributesW(widePath.c_str());
			return attributes != INVALID_FILE_ATTRIBUTES && (attributes & FILE_ATTRIBUTE_DIRECTORY) != 0;
		}

		/**
		 * GetPathState's work, with the Windows error of a check that failed (0 otherwise), so a
		 * refusal can name it.
		 */
		PathState QueryPathState(std::string const& path, uint32_t& outError)
		{
			outError = 0;
			if (GetFileAttributesW(WidenUtf8(path).c_str()) != INVALID_FILE_ATTRIBUTES)
			{
				return PathState::Present;
			}

			// Only the errors that say nothing is there count as missing. Access denied on a
			// folder above, or a network that did not answer, says nothing about the file, and a
			// caller that took it as missing would drop a change or create a file over one.
			// ERROR_BAD_NETPATH is such a network: Windows gives it for a share on a host that
			// does not answer right now as well as for one that does not exist.
			outError = CaptureLastError();
			switch (outError)
			{
			case ERROR_FILE_NOT_FOUND:
			case ERROR_PATH_NOT_FOUND:
			case ERROR_INVALID_NAME:
				return PathState::Missing;

			default:
				return PathState::Unknown;
			}
		}

		/** The size of an open file. False with the error when Windows cannot tell. */
		bool QueryFileSize(HANDLE handle, uint64_t& outSize, uint32_t& outError)
		{
			LARGE_INTEGER size = {};
			if (!GetFileSizeEx(handle, &size))
			{
				outError = CaptureLastError();
				return false;
			}

			// A file's size is never negative, so the cast of the signed LONGLONG is exact
			outSize = static_cast<uint64_t>(size.QuadPart);
			return true;
		}

		/**
		 * Reads up to a size's bytes from where the handle stands, stopping early at the end
		 * of the file, which comes first when it shrank since its size was taken. False with
		 * the error, and no bytes, when a read fails, as one over a range another handle
		 * locked does.
		 */
		bool ReadBytes(HANDLE handle, size_t size, std::string& outBytes, uint32_t& outError)
		{
			outBytes.assign(size, '\0');
			size_t total = 0;
			while (total < size)
			{
				// At most MOST_BYTES_A_CALL, so the cast to the DWORD ReadFile takes is exact
				DWORD const wanted = static_cast<DWORD>(std::min(size - total, MOST_BYTES_A_CALL));
				DWORD read = 0;
				if (!ReadFile(handle, outBytes.data() + total, wanted, &read, nullptr))
				{
					outError = CaptureLastError();
					outBytes.clear();
					return false;
				}

				if (read == 0)
				{
					break;
				}

				total += read;
			}

			outBytes.resize(total);
			return true;
		}

		/**
		 * A whole open file's bytes from its start, read through the handle that holds it, so
		 * nothing can change the file between this read and a write through the same handle.
		 * Nothing past MAXIMUM_INI_BYTES is read (6.2 rule 1).
		 */
		FileRead ReadThroughHandle(HANDLE handle)
		{
			FileRead read;
			LARGE_INTEGER const start = {};
			if (!SetFilePointerEx(handle, start, nullptr, FILE_BEGIN))
			{
				read.windowsError = CaptureLastError();
				read.result = FileReadResult::Failed;
				return read;
			}

			uint64_t size = 0;
			if (!QueryFileSize(handle, size, read.windowsError))
			{
				read.result = FileReadResult::Failed;
				return read;
			}

			if (size > MAXIMUM_INI_BYTES)
			{
				read.result = FileReadResult::TooLarge;
				return read;
			}

			// At most MAXIMUM_INI_BYTES, checked just above, so the cast to size_t is exact
			if (!ReadBytes(handle, static_cast<size_t>(size), read.bytes, read.windowsError))
			{
				read.result = ClassifyReadError(read.windowsError);
				return read;
			}

			read.result = FileReadResult::Read;
			return read;
		}

		/** Writes all the bytes from where the handle stands, however many calls it takes. */
		bool WriteAll(HANDLE handle, std::string_view bytes, uint32_t& outError)
		{
			size_t total = 0;
			while (total < bytes.size())
			{
				// At most MOST_BYTES_A_CALL, so the cast to the DWORD WriteFile takes is exact
				DWORD const wanted = static_cast<DWORD>(std::min(bytes.size() - total, MOST_BYTES_A_CALL));
				DWORD written = 0;
				if (!WriteFile(handle, bytes.data() + total, wanted, &written, nullptr))
				{
					outError = CaptureLastError();
					return false;
				}

				// A disk file takes part of every write or fails it. One that took nothing and
				// did not fail would loop here for ever, so it counts as a failed write.
				if (written == 0)
				{
					outError = ERROR_WRITE_FAULT;
					return false;
				}

				total += written;
			}

			return true;
		}

		/**
		 * Writes bytes over a file through a handle open for writing (6.2 rule 11): from
		 * offset 0, cut off after them, and flushed to the disk before the handle closes.
		 */
		bool RewriteThroughHandle(HANDLE handle, std::string_view bytes, uint32_t& outError)
		{
			LARGE_INTEGER const start = {};
			if (!SetFilePointerEx(handle, start, nullptr, FILE_BEGIN))
			{
				outError = CaptureLastError();
				return false;
			}

			if (!WriteAll(handle, bytes, outError))
			{
				return false;
			}

			if (!SetEndOfFile(handle) || !FlushFileBuffers(handle))
			{
				outError = CaptureLastError();
				return false;
			}

			return true;
		}

		/**
		 * The path Windows wrote an open file at, as UTF-8 without its "\\?\" start, or nothing
		 * when it cannot tell. Under the VirtualStore it names the copy (6.3).
		 */
		std::string FindFinalPath(HANDLE handle)
		{
			// The first call says how long a path that does not fit is, its NUL included; the
			// buffer's size fits a DWORD, as GetFinalPathNameByHandleW gave it
			std::wstring buffer(MAX_PATH, L'\0');
			DWORD length = GetFinalPathNameByHandleW(handle, buffer.data(), static_cast<DWORD>(buffer.size()), FILE_NAME_NORMALIZED | VOLUME_NAME_DOS);
			if (length >= buffer.size())
			{
				buffer.assign(length, L'\0');
				length = GetFinalPathNameByHandleW(handle, buffer.data(), static_cast<DWORD>(buffer.size()), FILE_NAME_NORMALIZED | VOLUME_NAME_DOS);
			}

			if (length == 0 || length >= buffer.size())
			{
				LogDebug("Windows could not tell where a file was written (error %u).", CaptureLastError());
				return std::string();
			}

			buffer.resize(length);
			return TrimFinalPathPrefix(NarrowToUtf8(buffer));
		}

		/** Notes where Windows wrote a file, and whether that is the VirtualStore. */
		void NoteFinalPath(HANDLE handle, IniWriteReport& report)
		{
			report.finalPath = FindFinalPath(handle);
			report.isInVirtualStore = IsInVirtualStore(report.finalPath);
		}

		/** A path without its last part and the separator before it; nothing when it has none. */
		std::string_view FindParentFolder(std::string_view path)
		{
			size_t const separator = path.find_last_of(PATH_SEPARATORS);
			return separator == std::string_view::npos ? std::string_view() : path.substr(0, separator);
		}

		/**
		 * The name of a folder's own backup folder under Backups\Other: the first 16
		 * hexadecimal digits of the SHA-256 of its path with ASCII letters lower-cased, so the
		 * same folder written in another case shares it, as Windows sees one folder. Empty when
		 * the hash cannot be made.
		 */
		std::string MakeFolderKey(std::string_view folder)
		{
			// Only A to Z: a letter past ASCII is part of a UTF-8 sequence, and folding its
			// bytes one at a time would change what the text says
			std::string lowered(folder);
			for (char& character : lowered)
			{
				if (character >= 'A' && character <= 'Z')
				{
					// 'A' to 'Z' moved by the distance to 'a' land in 'a' to 'z', so the int the
					// sum is fits a char exactly
					character = static_cast<char>(character - 'A' + 'a');
				}
			}

			std::string hash;
			if (!HashBytesSha256(lowered, hash) || hash.size() < FOLDER_KEY_DIGITS)
			{
				return std::string();
			}

			hash.resize(FOLDER_KEY_DIGITS);
			return hash;
		}

		/**
		 * Which backup folder a target's file goes to: the user's Plugins folder first, so when
		 * both are one folder its backups are under User, the player's own folder being the
		 * likelier name for it; then the game's; else Other\<key of its folder>, so two files of
		 * one name in two other folders never share a backup. An unknown folder matches nothing.
		 */
		std::string ChooseBackupFolder(std::string_view targetPath, std::string_view gamePluginsFolder, std::string_view userPluginsFolder)
		{
			std::string_view const parent = FindParentFolder(targetPath);
			if (!userPluginsFolder.empty() && IsSamePathText(parent, userPluginsFolder))
			{
				return std::string(USER_BACKUPS_NAME);
			}

			if (!gamePluginsFolder.empty() && IsSamePathText(parent, gamePluginsFolder))
			{
				return std::string(GAME_BACKUPS_NAME);
			}

			// Without the key, files of one name in other folders would share Other again, which
			// is still a backup rather than none; CNG failing to hash is a broken system, not a
			// case a player meets
			std::string folder(OTHER_BACKUPS_NAME);
			std::string const key = MakeFolderKey(parent);
			if (key.empty())
			{
				LogWarn("The folder of %s could not be hashed, so its backups go to Backups\\Other itself.", std::string(targetPath).c_str());
				return folder;
			}

			folder.push_back(PATH_SEPARATOR);
			folder.append(key);
			return folder;
		}

		/**
		 * A backup's path for a target and a mark: the target's name without its last extension,
		 * the mark, then that extension, in the target's backup folder, so the backup opens
		 * with whatever opens the file: SC4AutoSave.ini gives SC4AutoSave.previous.ini.
		 */
		std::string BuildBackupPath(std::string const& stateFolder, std::string_view gamePluginsFolder, std::string_view userPluginsFolder, std::string_view targetPath, std::string_view mark)
		{
			std::string_view const fileName = FileNameOf(targetPath);
			size_t const dot = fileName.rfind('.');
			std::string_view const stem = dot == std::string_view::npos ? fileName : fileName.substr(0, dot);
			std::string_view const extension = dot == std::string_view::npos ? std::string_view() : fileName.substr(dot);

			std::string path = stateFolder;
			path.push_back(PATH_SEPARATOR);
			path.append(BACKUPS_FOLDER_NAME);
			path.push_back(PATH_SEPARATOR);
			path.append(ChooseBackupFolder(targetPath, gamePluginsFolder, userPluginsFolder));
			path.push_back(PATH_SEPARATOR);
			path.append(stem);
			path.append(mark);
			path.append(extension);
			return path;
		}

		/**
		 * Makes a folder and every missing folder above it, one level at a time, as
		 * SHCreateDirectoryExW would without loading shell32. 0, or the Windows error that
		 * stopped it.
		 */
		uint32_t MakeFolders(std::string_view folder)
		{
			// Walk up to the deepest folder that exists, keeping each missing one. Each step
			// shortens the path, so the walk ends at a drive, a share or an empty path.
			std::vector<std::string_view> missing;
			std::string_view current = folder;
			while (!current.empty() && !DoesPathExist(std::string(current)))
			{
				missing.push_back(current);
				current = FindParentFolder(current);
			}

			// Make them from the top down. Another process making one meanwhile is no failure.
			for (auto missingFolder = missing.rbegin(); missingFolder != missing.rend(); ++missingFolder)
			{
				if (!CreateDirectoryW(WidenUtf8(*missingFolder).c_str(), nullptr))
				{
					uint32_t const error = CaptureLastError();
					if (error != ERROR_ALREADY_EXISTS)
					{
						return error;
					}
				}
			}

			return 0;
		}

		/**
		 * ReplaceFileWhole's work (6.3, the queue): the bytes into a temporary file beside the
		 * target, flushed, then moved over it, so the file is old or new and never torn. 0, or
		 * the Windows error that stopped it; the temporary file is gone either way, unless the
		 * process dies first, which RemoveLeftoverTemporaryFiles is for.
		 */
		uint32_t ReplaceWhole(std::string const& path, std::string_view bytes)
		{
			uint32_t error = MakeFolders(FindParentFolder(path));
			if (error != 0)
			{
				return error;
			}

			// Beside the target, so the move stays on one volume and replaces it in one step;
			// named after this process, so two running copies of the game never share one
			std::string temporaryPath = path;
			temporaryPath.push_back('.');
			temporaryPath.append(std::to_string(GetCurrentProcessId()));
			temporaryPath.append(TEMPORARY_EXTENSION);
			std::wstring const temporaryWidePath = WidenUtf8(temporaryPath);

			FileHandle temporary(CreateFileW(temporaryWidePath.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr));
			if (!temporary.IsOpen())
			{
				return CaptureLastError();
			}

			bool isWritten = WriteAll(temporary.Get(), bytes, error);
			if (isWritten && !FlushFileBuffers(temporary.Get()))
			{
				error = CaptureLastError();
				isWritten = false;
			}

			// Closed before the move, which a handle without delete sharing would stop
			temporary.Close();
			if (isWritten && !MoveFileExW(temporaryWidePath.c_str(), WidenUtf8(path).c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH))
			{
				error = CaptureLastError();
				isWritten = false;
			}

			if (!isWritten)
			{
				DeleteFileW(temporaryWidePath.c_str());
				return error;
			}

			return 0;
		}

		/**
		 * Deletes a file. 0 when it is gone, as it is when it never was; else the Windows
		 * error.
		 */
		uint32_t DeleteWhole(std::string const& path)
		{
			if (DeleteFileW(WidenUtf8(path).c_str()))
			{
				return 0;
			}

			// A file already gone, or a folder that never was, is what deleting it asked for
			uint32_t const error = CaptureLastError();
			return error == ERROR_FILE_NOT_FOUND || error == ERROR_PATH_NOT_FOUND ? 0 : error;
		}

		/**
		 * Opens an existing file to write it in place (6.2 rule 11): reading and writing,
		 * shared for reading only, so readers still can while nothing else writes it.
		 */
		HANDLE OpenInPlace(std::string const& path)
		{
			return CreateFileW(WidenUtf8(path).c_str(), GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
		}

		/** A report of a write that did not happen, or did not end as meant. */
		IniWriteReport MakeFailure(IniWriteOutcome outcome, std::string reason, uint32_t windowsError)
		{
			IniWriteReport report;
			report.outcome = outcome;
			report.reason = std::move(reason);
			report.windowsError = windowsError;
			return report;
		}

		/**
		 * Whether a new write may record itself (6.3, torn writes). Writing.ini holds one
		 * record, and a record a write that stopped left is the next start's to repair: a new
		 * one would replace it and lose that repair, so while one is there nothing is written.
		 * False with the refusal to give otherwise, nothing touched.
		 */
		bool IsJournalFree(std::string const& journalPath, std::string const& targetPath, IniWriteReport& outRefusal)
		{
			uint32_t error = 0;
			PathState const state = QueryPathState(journalPath, error);
			if (state == PathState::Missing)
			{
				return true;
			}

			if (state == PathState::Present)
			{
				outRefusal = MakeFailure(IniWriteOutcome::UnfinishedWrite, std::string(UNFINISHED_WRITE_REASON), 0);
				LogWarn("Not saved %s: the write record %s of an earlier save is still there, so nothing is written until the next start has repaired it.", targetPath.c_str(), journalPath.c_str());
				return false;
			}

			// A record that may be there must be treated as there, or a new one could replace it
			outRefusal = MakeFailure(IniWriteOutcome::JournalFailed, "the write could not be recorded (" + DescribeWindowsErrorInsideBrackets(error) + ")", error);
			LogError("Not saved %s: whether the write record %s is there could not be checked (%s), so the file was not touched.", targetPath.c_str(), journalPath.c_str(), DescribeWindowsErrorInsideBrackets(error).c_str());
			return false;
		}

		/**
		 * Records a write in the journal before it starts (6.3, torn writes): the target, the
		 * length and SHA-256 of the bytes meant for it and, for an edit, its .previous backup,
		 * through a temporary file and a rename. False with the reason's words, written to sit
		 * inside brackets, otherwise.
		 */
		bool RecordWrite(std::string const& journalPath, JournalKind kind, std::string const& targetPath, std::string_view bytes, std::string const& backupPath, std::string& outWords, uint32_t& outError)
		{
			JournalRecord record;
			record.kind = kind;
			record.targetPath = targetPath;
			record.length = bytes.size();
			record.backupPath = backupPath;
			if (!HashBytesSha256(bytes, record.sha256))
			{
				outWords = "the bytes could not be hashed";
				return false;
			}

			// A record the next start cannot read is deleted unread, losing the repair it is
			// kept for, so one that would not read back as written is not written at all.
			// Windows allows no CR, LF or NUL in a path, so this never stops a real write.
			std::string const text = SaveJournalRecord(record);
			JournalRecord check;
			if (!LoadJournalRecord(text, check) || check.targetPath != record.targetPath || check.backupPath != record.backupPath)
			{
				outWords = "its path cannot be recorded";
				return false;
			}

			outError = ReplaceWhole(journalPath, text);
			if (outError != 0)
			{
				outWords = DescribeWindowsErrorInsideBrackets(outError);
				return false;
			}

			return true;
		}

		/**
		 * Removes the journal's record once the target holds what it should. 0, or the Windows
		 * error that kept it, which is logged: the next start finds the target as the record
		 * meant it, or as it was, and removes the record then.
		 */
		uint32_t ForgetWrite(std::string const& journalPath)
		{
			uint32_t const error = DeleteWhole(journalPath);
			if (error != 0)
			{
				LogWarn("The write record %s could not be removed (%s); the next start checks it again.", journalPath.c_str(), DescribeWindowsErrorInsideBrackets(error).c_str());
			}

			return error;
		}

#if !defined(NDEBUG)
		/**
		 * Debug builds only: when asked (RequestTornWrite), writes the first half of the new
		 * bytes, flushes them and ends the process, as a crash halfway through the write
		 * would, for the next start's recovery to find (docs/mod-options.md 9, step 5).
		 */
		void TearWriteIfRequested(HANDLE handle, std::string const& path, std::string_view bytes)
		{
			if (!isTornWriteRequested)
			{
				return;
			}

			isTornWriteRequested = false;

			// Half the bytes, but at least one when there is any, so even a one-byte file
			// tears. What each call returns does not matter: the process ends either way.
			size_t const half = bytes.empty() ? 0 : std::max<size_t>(bytes.size() / 2, 1);
			LARGE_INTEGER const start = {};
			uint32_t error = 0;
			SetFilePointerEx(handle, start, nullptr, FILE_BEGIN);
			WriteAll(handle, bytes.substr(0, half), error);
			FlushFileBuffers(handle);
			LogWarn("Ending the process halfway through writing %s, as -OptionsAPITearWrite asked.", path.c_str());
			TerminateProcess(GetCurrentProcess(), TORN_WRITE_EXIT_CODE);
		}
#endif

		/**
		 * Writes new bytes over a file through a handle. The one place the Debug tear can end
		 * the process, so a write in place, a creation and a rewritten creation can each tear,
		 * while putting old bytes back never does.
		 */
		bool WriteNewBytes(HANDLE handle, [[maybe_unused]] std::string const& path, std::string_view bytes, uint32_t& outError)
		{
#if !defined(NDEBUG)
			TearWriteIfRequested(handle, path, bytes);
#endif
			return RewriteThroughHandle(handle, bytes, outError);
		}

		/**
		 * Reads a file to check what a write left in it. A read that fails, as one meeting a
		 * scanner or a backup program holding the file for a moment does, is tried once more
		 * after a short wait: only a read that worked can say what the file holds, and a failed
		 * one taken as "not as meant" would send the next start to repair a file that is fine.
		 */
		FileRead ReadForCheck(std::string const& path)
		{
			FileRead read = ReadWholeFile(path);
			if (read.result == FileReadResult::Read || read.result == FileReadResult::TooLarge)
			{
				return read;
			}

			Sleep(READ_RETRY_WAIT_MILLISECONDS);
			return ReadWholeFile(path);
		}

		/**
		 * Reads a file back after a write (6.2 rule 11). True when it holds exactly the bytes
		 * meant for it; else false with the reason for the page and the Windows error, if any.
		 */
		bool CheckReadBack(std::string const& path, std::string_view bytes, std::string& outReason, uint32_t& outError)
		{
			FileRead const read = ReadForCheck(path);
			if (read.result != FileReadResult::Read)
			{
				outReason = "the file could not be read back (" + DescribeReadFailureInsideBrackets(read) + ")";
				outError = read.windowsError;
				return false;
			}

			if (read.bytes != bytes)
			{
				outReason = "the file read back differently";
				return false;
			}

			return true;
		}

		/**
		 * After a failed write or read back, writes the old bytes back through the handle still
		 * held (6.2 rule 11), so no other program can open the file in between, then reads the
		 * file to see what it holds. Whether the old bytes are back comes from that read, not
		 * from the writes, so a write that failed before changing anything still counts them as
		 * back; a read that fails twice leaves it unknown, which counts as not back, so the
		 * record stays and the next start checks the file.
		 */
		void PutOldBytesBack(HANDLE handle, std::string const& path, std::string_view oldBytes, std::string const& backupPath, IniWriteReport& report)
		{
			uint32_t error = 0;
			if (!RewriteThroughHandle(handle, oldBytes, error))
			{
				LogError("Writing the old bytes back into %s failed too (%s).", path.c_str(), DescribeWindowsErrorInsideBrackets(error).c_str());
			}

			FileRead const read = ReadForCheck(path);
			if (read.result != FileReadResult::Read)
			{
				report.areOldBytesBack = false;
				LogError("Not saved %s: %s. Whether it holds its old bytes again could not be checked (%s), so the next start checks it. Its backup is %s.", path.c_str(), report.reason.c_str(), DescribeReadFailureInsideBrackets(read).c_str(), backupPath.c_str());
				return;
			}

			report.areOldBytesBack = read.bytes == oldBytes;
			if (report.areOldBytesBack)
			{
				LogError("Not saved %s: %s. It holds its old bytes again.", path.c_str(), report.reason.c_str());
				return;
			}

			LogError("Not saved %s: %s, and putting its old bytes back failed too, so it may be damaged. Its backup is %s.", path.c_str(), report.reason.c_str(), backupPath.c_str());
		}

		/**
		 * Copies what a file holds now to its .torn backup before recovery writes over it (6.3,
		 * torn writes), so a file the player put there or changed after the crash is never
		 * lost. False with the refusal otherwise: no copy, no write, as for any backup (G13).
		 */
		bool CopyAside(std::string const& targetPath, std::string const& tornPath, std::string_view bytes, IniWriteReport& outRefusal)
		{
			uint32_t const error = ReplaceWhole(tornPath, bytes);
			if (error != 0)
			{
				outRefusal = MakeFailure(IniWriteOutcome::BackupFailed, "the file could not be copied aside first (" + DescribeWindowsErrorInsideBrackets(error) + ")", error);
				outRefusal.areOldBytesBack = false;
				LogError("Not written %s: it could not be copied aside to %s first (%s), so it was not touched.", targetPath.c_str(), tornPath.c_str(), DescribeWindowsErrorInsideBrackets(error).c_str());
				return false;
			}

			LogInfo("Copied %s as it was to %s before writing over it.", targetPath.c_str(), tornPath.c_str());
			return true;
		}

		/**
		 * The process id in a temporary file's name as ReplaceWhole makes it, "<name>.<id>.tmp".
		 * False for any other name, so nothing else in the plugin's folders is ever deleted.
		 */
		bool ReadTemporaryProcessId(std::string_view fileName, uint32_t& outProcessId)
		{
			if (!fileName.ends_with(TEMPORARY_EXTENSION))
			{
				return false;
			}

			// The digits between the extension and the dot before them, with a name before that
			fileName.remove_suffix(TEMPORARY_EXTENSION.size());
			size_t const dot = fileName.rfind('.');
			if (dot == std::string_view::npos || dot == 0)
			{
				return false;
			}

			std::string_view const digits = fileName.substr(dot + 1);
			if (digits.empty() || digits.size() > MOST_PROCESS_ID_DIGITS)
			{
				return false;
			}

			uint64_t processId = 0;
			for (char const digit : digits)
			{
				if (digit < '0' || digit > '9')
				{
					return false;
				}

				// A digit's distance from '0' is 0 to 9, so the cast of the int to uint64_t is
				// exact; ten digits stay far inside 64 bits
				processId = processId * 10 + static_cast<uint64_t>(digit - '0');
			}

			if (processId > UINT32_MAX)
			{
				return false;
			}

			// At most UINT32_MAX, checked just above, so the cast is exact
			outProcessId = static_cast<uint32_t>(processId);
			return true;
		}

		/**
		 * Whether a process of this id runs. One that cannot be opened for any reason but not
		 * being there counts as running, so a running copy's temporary file is never deleted
		 * under it.
		 */
		bool IsProcessRunning(uint32_t processId)
		{
			HANDLE const process = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, processId);
			if (process == nullptr)
			{
				return GetLastError() != ERROR_INVALID_PARAMETER;
			}

			// A process that ended stays openable while anything holds a handle to it
			DWORD exitCode = 0;
			bool const isRunning = !GetExitCodeProcess(process, &exitCode) || exitCode == STILL_ACTIVE;
			CloseHandle(process);
			return isRunning;
		}

		/** RemoveLeftoverTemporaryFiles' walk: a folder, then the folders below it. */
		void RemoveLeftoversBelow(std::string const& folder, uint32_t depth)
		{
			WIN32_FIND_DATAW found = {};
			HANDLE const search = FindFirstFileW((WidenUtf8(folder) + L"\\*").c_str(), &found);
			if (search == INVALID_HANDLE_VALUE)
			{
				return;
			}

			DWORD const ownProcessId = GetCurrentProcessId();
			do
			{
				std::string const name = NarrowToUtf8(found.cFileName);
				if (name == "." || name == "..")
				{
					continue;
				}

				std::string path = folder;
				path.push_back(PATH_SEPARATOR);
				path.append(name);

				// A link to a folder elsewhere is not the plugin's own, and could lead back up
				if ((found.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0)
				{
					if ((found.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) == 0 && depth < MOST_FOLDER_DEPTH)
					{
						RemoveLeftoversBelow(path, depth + 1);
					}

					continue;
				}

				// This process's own files, and a running copy's, may still be in use
				uint32_t processId = 0;
				if (!ReadTemporaryProcessId(name, processId) || processId == ownProcessId || IsProcessRunning(processId))
				{
					continue;
				}

				uint32_t const error = DeleteWhole(path);
				if (error == 0)
				{
					LogInfo("Removed %s, left by a save that stopped halfway.", path.c_str());
				}
				else
				{
					LogWarn("%s, left by a save that stopped halfway, could not be removed (%s).", path.c_str(), DescribeWindowsErrorInsideBrackets(error).c_str());
				}
			}
			while (FindNextFileW(search, &found));

			FindClose(search);
		}
	}

	//// Public API

	IniFileWriter::IniFileWriter(std::string stateFolder, std::string gamePluginsFolder, std::string userPluginsFolder)
		: stateFolder(std::move(stateFolder)), gamePluginsFolder(std::move(gamePluginsFolder)), userPluginsFolder(std::move(userPluginsFolder))
	{
	}

	std::string const& IniFileWriter::GetStateFolder(void) const
	{
		return stateFolder;
	}

	std::string IniFileWriter::GetJournalPath(void) const
	{
		std::string path = stateFolder;
		path.push_back(PATH_SEPARATOR);
		path.append(JOURNAL_FILE_NAME);
		return path;
	}

	std::string IniFileWriter::GetBackupPath(std::string const& targetPath, BackupKind kind) const
	{
		return BuildBackupPath(stateFolder, gamePluginsFolder, userPluginsFolder, targetPath, kind == BackupKind::Original ? ORIGINAL_MARK : PREVIOUS_MARK);
	}

	IniWriteReport IniFileWriter::WriteInPlace(std::string const& targetPath, std::string_view expectedBytes, std::string_view newBytes)
	{
		// Text the read back could never take whole is refused before anything is touched,
		// rather than written and put back
		if (newBytes.size() > MAXIMUM_INI_BYTES)
		{
			LogError("Not saved %s: the new text is %zu bytes, over the 1 MiB it is read back with.", targetPath.c_str(), newBytes.size());
			return MakeFailure(IniWriteOutcome::WriteFailed, std::string(TOO_LARGE_REASON), 0);
		}

		// One record at a time (6.3): an earlier write's record waits for the next start
		std::string const journalPath = GetJournalPath();
		IniWriteReport refusal;
		if (!IsJournalFree(journalPath, targetPath, refusal))
		{
			return refusal;
		}

		// Open the target and hold it until the write is checked: shared for reading only, so
		// nothing writes it between the check below and the write
		FileHandle file(OpenInPlace(targetPath));
		if (!file.IsOpen())
		{
			uint32_t const error = CaptureLastError();
			IniWriteReport report = MakeFailure(IniWriteOutcome::WriteFailed, DescribeWindowsError(error), error);
			LogError("Not saved %s: it could not be opened for writing (%s).", targetPath.c_str(), DescribeWindowsErrorInsideBrackets(error).c_str());
			return report;
		}

		// Check it still holds the bytes the caller built its edit from (6.2 rule 9), read
		// through the handle held. A size that differs needs no read.
		uint64_t size = 0;
		uint32_t error = 0;
		std::string oldBytes;
		if (!QueryFileSize(file.Get(), size, error) || (size == expectedBytes.size() && !ReadBytes(file.Get(), expectedBytes.size(), oldBytes, error)))
		{
			IniWriteReport report = MakeFailure(IniWriteOutcome::WriteFailed, "the file could not be read (" + DescribeWindowsErrorInsideBrackets(error) + ")", error);
			LogError("Not saved %s: %s.", targetPath.c_str(), report.reason.c_str());
			return report;
		}

		if (size != expectedBytes.size() || oldBytes != expectedBytes)
		{
			LogWarn("Not saved %s: it changed after it was read, so nothing was written.", targetPath.c_str());
			return MakeFailure(IniWriteOutcome::ChangedMeanwhile, "the file changed meanwhile", 0);
		}

		// No backup, no write (6.2 rule 10, G13): X.original.ini once ever, before the first
		// write, then X.previous.ini before every write, both holding the bytes just read
		std::string const originalPath = GetBackupPath(targetPath, BackupKind::Original);
		std::string const previousPath = GetBackupPath(targetPath, BackupKind::Previous);
		uint32_t originalError = 0;
		PathState const originalState = QueryPathState(originalPath, originalError);
		if (originalState == PathState::Missing)
		{
			error = ReplaceWhole(originalPath, oldBytes);
		}
		else if (originalState == PathState::Unknown)
		{
			// A check that failed says nothing of the backup from before the first write ever:
			// taken as missing, it would be replaced with these bytes and lost. No backup, no
			// write.
			error = originalError;
		}

		if (error == 0)
		{
			error = ReplaceWhole(previousPath, oldBytes);
		}

		if (error != 0)
		{
			IniWriteReport report = MakeFailure(IniWriteOutcome::BackupFailed, "the backup could not be made (" + DescribeWindowsErrorInsideBrackets(error) + ")", error);
			LogError("Not saved %s: %s, so the file was not touched.", targetPath.c_str(), report.reason.c_str());
			return report;
		}

		// The journal's record before the first byte is written (6.3, torn writes)
		std::string words;
		if (!RecordWrite(journalPath, JournalKind::Edit, targetPath, newBytes, previousPath, words, error))
		{
			IniWriteReport report = MakeFailure(IniWriteOutcome::JournalFailed, "the write could not be recorded (" + words + ")", error);
			LogError("Not saved %s: the write could not be recorded in %s (%s), so the file was not touched.", targetPath.c_str(), journalPath.c_str(), words.c_str());
			return report;
		}

		// Write in place through the handle held, never a temporary file and a rename, which
		// the game's watcher would hear (6.3). The read back runs while the handle is still
		// held, so when it differs the old bytes go back through it with nothing in between.
		IniWriteReport report;
		report.outcome = IniWriteOutcome::Written;
		if (!WriteNewBytes(file.Get(), targetPath, newBytes, error))
		{
			report.outcome = IniWriteOutcome::WriteFailed;
			report.reason = DescribeWindowsError(error);
			report.windowsError = error;
		}
		else
		{
			NoteFinalPath(file.Get(), report);
			if (!CheckReadBack(targetPath, newBytes, report.reason, report.windowsError))
			{
				report.outcome = IniWriteOutcome::ReadBackDiffered;
			}
		}

		if (report.outcome != IniWriteOutcome::Written)
		{
			PutOldBytesBack(file.Get(), targetPath, oldBytes, previousPath, report);
		}

		file.Close();

		// The record goes once the file holds the new bytes or the old ones again. When it
		// holds neither, or what it holds could not be read, the record stays, so the next
		// start puts the backup back.
		if (report.outcome != IniWriteOutcome::Written && !report.areOldBytesBack)
		{
			LogError("Kept the write record %s, so the next start puts %s back from %s.", journalPath.c_str(), targetPath.c_str(), previousPath.c_str());
			return report;
		}

		ForgetWrite(journalPath);
		if (report.outcome == IniWriteOutcome::Written)
		{
			LogInfo("Saved %s in place (%zu bytes).", targetPath.c_str(), newBytes.size());
			if (report.isInVirtualStore)
			{
				LogInfo("Windows keeps %s in the VirtualStore, at %s; the game and every mod read it there.", targetPath.c_str(), report.finalPath.c_str());
			}
		}

		return report;
	}

	IniWriteReport IniFileWriter::Create(std::string const& targetPath, std::string_view bytes)
	{
		if (bytes.size() > MAXIMUM_INI_BYTES)
		{
			LogError("Not created %s: its text is %zu bytes, over the 1 MiB it is read back with.", targetPath.c_str(), bytes.size());
			return MakeFailure(IniWriteOutcome::WriteFailed, std::string(TOO_LARGE_REASON), 0);
		}

		// One record at a time (6.3): an earlier write's record waits for the next start
		std::string const journalPath = GetJournalPath();
		IniWriteReport refusal;
		if (!IsJournalFree(journalPath, targetPath, refusal))
		{
			return refusal;
		}

		// A file there already is not touched, and is looked for before the record too: a
		// crash between the record and CREATE_NEW would otherwise leave a creation's record
		// naming the player's file, which the next start would write over. A check that failed
		// may hide such a file just as well, so it stops the creation the same way.
		uint32_t error = 0;
		PathState const state = QueryPathState(targetPath, error);
		if (state == PathState::Present)
		{
			LogInfo("Not created %s: a file of that name is there already.", targetPath.c_str());
			return MakeFailure(IniWriteOutcome::AlreadyExists, DescribeWindowsError(ERROR_FILE_EXISTS), ERROR_FILE_EXISTS);
		}

		if (state == PathState::Unknown)
		{
			IniWriteReport report = MakeFailure(IniWriteOutcome::WriteFailed, "whether a file is there could not be checked (" + DescribeWindowsErrorInsideBrackets(error) + ")", error);
			LogWarn("Not created %s: %s.", targetPath.c_str(), report.reason.c_str());
			return report;
		}

		// The journal's record first (6.3, torn writes)
		std::string words;
		if (!RecordWrite(journalPath, JournalKind::Create, targetPath, bytes, std::string(), words, error))
		{
			IniWriteReport report = MakeFailure(IniWriteOutcome::JournalFailed, "the write could not be recorded (" + words + ")", error);
			LogError("Not created %s: the write could not be recorded in %s (%s).", targetPath.c_str(), journalPath.c_str(), words.c_str());
			return report;
		}

		// CREATE_NEW, which never opens a file another program made meanwhile. Nothing was
		// made when it fails, so the record has nothing to repair and goes. A record that
		// stays would name a file this plugin did not make, which the next start would take
		// for a torn creation, so that is a failure of the journal, and logged as one.
		FileHandle file(CreateFileW(WidenUtf8(targetPath).c_str(), GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ, nullptr, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr));
		if (!file.IsOpen())
		{
			error = CaptureLastError();
			uint32_t const forgetError = ForgetWrite(journalPath);
			if (forgetError != 0)
			{
				IniWriteReport report = MakeFailure(IniWriteOutcome::JournalFailed, "the write record could not be removed (" + DescribeWindowsErrorInsideBrackets(forgetError) + ")", forgetError);
				LogError("Not created %s (%s), and its write record %s could not be removed: the next start finds a record of a file SC4 Options API did not make, and copies that file aside before it writes over it.", targetPath.c_str(), DescribeWindowsErrorInsideBrackets(error).c_str(), journalPath.c_str());
				return report;
			}

			IniWriteOutcome const outcome = error == ERROR_FILE_EXISTS ? IniWriteOutcome::AlreadyExists : IniWriteOutcome::WriteFailed;
			IniWriteReport report = MakeFailure(outcome, DescribeWindowsError(error), error);
			LogWarn("Not created %s: %s.", targetPath.c_str(), report.reason.c_str());
			return report;
		}

		IniWriteReport report;
		report.outcome = IniWriteOutcome::Written;
		bool const isWritten = WriteNewBytes(file.Get(), targetPath, bytes, error);
		if (isWritten)
		{
			NoteFinalPath(file.Get(), report);
		}

		// Closed before the read back, which then reads the file as the game will: there are
		// no old bytes to put back through the handle
		file.Close();
		if (!isWritten)
		{
			report.outcome = IniWriteOutcome::WriteFailed;
			report.reason = DescribeWindowsError(error);
			report.windowsError = error;
		}
		else if (!CheckReadBack(targetPath, bytes, report.reason, report.windowsError))
		{
			report.outcome = IniWriteOutcome::ReadBackDiffered;
		}

		// A creation has no old bytes to put back. The half-made file and its record stay, so
		// the next start writes the file again from its queued item (6.3).
		if (report.outcome != IniWriteOutcome::Written)
		{
			report.areOldBytesBack = false;
			LogError("Creating %s failed: %s. The file and the write record %s stay, so the next start writes it again.", targetPath.c_str(), report.reason.c_str(), journalPath.c_str());
			return report;
		}

		ForgetWrite(journalPath);
		LogInfo("Created %s (%zu bytes).", targetPath.c_str(), bytes.size());
		if (report.isInVirtualStore)
		{
			LogInfo("Windows keeps %s in the VirtualStore, at %s; the game and every mod read it there.", targetPath.c_str(), report.finalPath.c_str());
		}

		return report;
	}

	IniWriteReport IniFileWriter::RewriteCreation(std::string const& targetPath, std::string_view bytes)
	{
		// Every failure here leaves the file as it was, so none of them counts its old bytes
		// as back: recovery keeps the record and tries again at the next start
		if (bytes.size() > MAXIMUM_INI_BYTES)
		{
			LogError("Not written again %s: its text is %zu bytes, over the 1 MiB it is read back with.", targetPath.c_str(), bytes.size());
			IniWriteReport report = MakeFailure(IniWriteOutcome::WriteFailed, std::string(TOO_LARGE_REASON), 0);
			report.areOldBytesBack = false;
			return report;
		}

		// In place, as any write in a Plugins folder, and held from the read below to the
		// write, so what is copied aside is what is written over
		FileHandle file(OpenInPlace(targetPath));
		if (!file.IsOpen())
		{
			uint32_t const error = CaptureLastError();
			IniWriteReport report = MakeFailure(IniWriteOutcome::WriteFailed, DescribeWindowsError(error), error);
			report.areOldBytesBack = false;
			LogError("Not written again %s: it could not be opened for writing (%s). The write record stays.", targetPath.c_str(), DescribeWindowsErrorInsideBrackets(error).c_str());
			return report;
		}

		FileRead const current = ReadThroughHandle(file.Get());
		if (current.result != FileReadResult::Read)
		{
			IniWriteReport report = MakeFailure(IniWriteOutcome::WriteFailed, "the file could not be read (" + DescribeReadFailureInsideBrackets(current) + ")", current.windowsError);
			report.areOldBytesBack = false;
			LogError("Not written again %s: %s. The write record stays.", targetPath.c_str(), report.reason.c_str());
			return report;
		}

		// A creation that stopped halfway holds the start of the bytes meant for it, which
		// nothing needs back. Anything else, such as a file the player put there since or zeros
		// a power cut left, is copied aside first: a copy of a mere start would only replace an
		// older .torn copy that may hold something.
		if (!bytes.starts_with(current.bytes))
		{
			IniWriteReport copyRefusal;
			if (!CopyAside(targetPath, BuildBackupPath(stateFolder, gamePluginsFolder, userPluginsFolder, targetPath, TORN_MARK), current.bytes, copyRefusal))
			{
				return copyRefusal;
			}
		}

		// The record is replaced by one for these bytes, so a crash during this write leaves a
		// record of what was being written now
		std::string const journalPath = GetJournalPath();
		std::string words;
		uint32_t error = 0;
		if (!RecordWrite(journalPath, JournalKind::Create, targetPath, bytes, std::string(), words, error))
		{
			IniWriteReport report = MakeFailure(IniWriteOutcome::JournalFailed, "the write could not be recorded (" + words + ")", error);
			report.areOldBytesBack = false;
			LogError("Not written again %s: the write could not be recorded in %s (%s).", targetPath.c_str(), journalPath.c_str(), words.c_str());
			return report;
		}

		IniWriteReport report;
		report.outcome = IniWriteOutcome::Written;
		bool const isWritten = WriteNewBytes(file.Get(), targetPath, bytes, error);
		if (isWritten)
		{
			NoteFinalPath(file.Get(), report);
		}

		file.Close();
		if (!isWritten)
		{
			report.outcome = IniWriteOutcome::WriteFailed;
			report.reason = DescribeWindowsError(error);
			report.windowsError = error;
		}
		else if (!CheckReadBack(targetPath, bytes, report.reason, report.windowsError))
		{
			report.outcome = IniWriteOutcome::ReadBackDiffered;
		}

		if (report.outcome != IniWriteOutcome::Written)
		{
			report.areOldBytesBack = false;
			LogError("Writing %s again failed: %s. The write record %s stays, so the next start tries again.", targetPath.c_str(), report.reason.c_str(), journalPath.c_str());
			return report;
		}

		ForgetWrite(journalPath);
		LogInfo("Wrote %s again (%zu bytes): it was being created when the game stopped.", targetPath.c_str(), bytes.size());
		return report;
	}

	IniWriteReport IniFileWriter::RestorePrevious(std::string const& targetPath, std::string const& backupPath)
	{
		// Every failure here leaves the target as it was, so none of them counts its old bytes
		// as back. The journal is not touched: the caller removes the record once this worked.
		// The backup is the one the record names, which recovery checked, not one worked out
		// again from this session's folders, which may differ from the session that wrote it.
		FileRead const backup = ReadWholeFile(backupPath);
		if (backup.result != FileReadResult::Read)
		{
			std::string reason = backup.result == FileReadResult::Missing ? std::string("the backup is missing") : "the backup could not be read (" + DescribeReadFailureInsideBrackets(backup) + ")";
			IniWriteReport report = MakeFailure(IniWriteOutcome::WriteFailed, std::move(reason), backup.windowsError);
			report.areOldBytesBack = false;
			LogError("Not put back %s: %s (%s).", targetPath.c_str(), report.reason.c_str(), backupPath.c_str());
			return report;
		}

		// Held from the read below to the write, so what is copied aside is what is written over
		FileHandle file(OpenInPlace(targetPath));
		if (!file.IsOpen())
		{
			uint32_t const error = CaptureLastError();
			IniWriteReport report = MakeFailure(IniWriteOutcome::WriteFailed, DescribeWindowsError(error), error);
			report.areOldBytesBack = false;
			LogError("Not put back %s: it could not be opened for writing (%s).", targetPath.c_str(), DescribeWindowsErrorInsideBrackets(error).c_str());
			return report;
		}

		FileRead const current = ReadThroughHandle(file.Get());
		if (current.result != FileReadResult::Read)
		{
			IniWriteReport report = MakeFailure(IniWriteOutcome::WriteFailed, "the file could not be read (" + DescribeReadFailureInsideBrackets(current) + ")", current.windowsError);
			report.areOldBytesBack = false;
			LogError("Not put back %s: %s.", targetPath.c_str(), report.reason.c_str());
			return report;
		}

		// Already the backup's bytes, as after a write whose old bytes went back but could not
		// be checked: nothing to write, and nothing to copy aside, which would only replace an
		// older .torn copy with bytes the backup holds anyway
		IniWriteReport report;
		report.outcome = IniWriteOutcome::Written;
		if (current.bytes == backup.bytes)
		{
			NoteFinalPath(file.Get(), report);
			LogInfo("%s holds the bytes of %s already, so nothing was put back.", targetPath.c_str(), backupPath.c_str());
			return report;
		}

		IniWriteReport copyRefusal;
		if (!CopyAside(targetPath, BuildBackupPath(stateFolder, gamePluginsFolder, userPluginsFolder, targetPath, TORN_MARK), current.bytes, copyRefusal))
		{
			return copyRefusal;
		}

		// Never torn on purpose: this is the repair, and the Debug tear tests the write it
		// repairs
		uint32_t error = 0;
		bool const isWritten = RewriteThroughHandle(file.Get(), backup.bytes, error);
		if (isWritten)
		{
			NoteFinalPath(file.Get(), report);
		}

		file.Close();
		if (!isWritten)
		{
			report.outcome = IniWriteOutcome::WriteFailed;
			report.reason = DescribeWindowsError(error);
			report.windowsError = error;
		}
		else if (!CheckReadBack(targetPath, backup.bytes, report.reason, report.windowsError))
		{
			report.outcome = IniWriteOutcome::ReadBackDiffered;
		}

		if (report.outcome != IniWriteOutcome::Written)
		{
			report.areOldBytesBack = false;
			LogError("Putting %s back over %s failed: %s.", backupPath.c_str(), targetPath.c_str(), report.reason.c_str());
			return report;
		}

		LogInfo("Put %s back over %s (%zu bytes).", backupPath.c_str(), targetPath.c_str(), backup.bytes.size());
		return report;
	}

	FileRead ReadWholeFile(std::string const& path)
	{
		// Shared for writing and deletion too, so a mod that keeps its own file open does not
		// stop the read, as the game's loader does not stop it either
		FileRead read;
		std::wstring const widePath = WidenUtf8(path);
		FileHandle file(CreateFileW(widePath.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr));
		if (!file.IsOpen())
		{
			read.windowsError = CaptureLastError();
			read.result = ClassifyReadError(read.windowsError);

			// A folder opens only with backup semantics, so Windows says access denied for one.
			// It is no file to read, which is not a permission the player could fix.
			if (read.result == FileReadResult::AccessDenied && IsFolder(widePath))
			{
				read.result = FileReadResult::Failed;
			}

			if (read.result != FileReadResult::Missing)
			{
				LogDebug("%s could not be opened for reading (%s).", path.c_str(), DescribeWindowsErrorInsideBrackets(read.windowsError).c_str());
			}

			return read;
		}

		// The read-only attribute makes the file's rows read-only (6.2 rule 1), but does not
		// stop the read
		DWORD const attributes = GetFileAttributesW(widePath.c_str());
		read.isReadOnly = attributes != INVALID_FILE_ATTRIBUTES && (attributes & FILE_ATTRIBUTE_READONLY) != 0;

		// The size first: a file over the limit is not read at all (6.2 rule 1)
		uint64_t size = 0;
		if (!QueryFileSize(file.Get(), size, read.windowsError))
		{
			read.result = FileReadResult::Failed;
			LogDebug("The size of %s is unknown (%s).", path.c_str(), DescribeWindowsErrorInsideBrackets(read.windowsError).c_str());
			return read;
		}

		if (size > MAXIMUM_INI_BYTES)
		{
			read.result = FileReadResult::TooLarge;
			LogDebug("%s is %llu bytes, over the 1 MiB an ini is read to.", path.c_str(), size);
			return read;
		}

		// At most MAXIMUM_INI_BYTES, checked just above, so the cast to size_t is exact
		if (!ReadBytes(file.Get(), static_cast<size_t>(size), read.bytes, read.windowsError))
		{
			read.result = ClassifyReadError(read.windowsError);
			LogDebug("%s could not be read (%s).", path.c_str(), DescribeWindowsErrorInsideBrackets(read.windowsError).c_str());
			return read;
		}

		read.result = FileReadResult::Read;
		return read;
	}

	std::string DescribeReadFailure(FileRead const& read)
	{
		if (read.result == FileReadResult::Read)
		{
			return std::string();
		}

		if (read.result == FileReadResult::TooLarge)
		{
			return std::string(TOO_LARGE_READ_WORDS);
		}

		return DescribeWindowsError(read.windowsError);
	}

	std::string DescribeReadFailureInsideBrackets(FileRead const& read)
	{
		if (read.result == FileReadResult::Read)
		{
			return std::string();
		}

		if (read.result == FileReadResult::TooLarge)
		{
			return std::string(TOO_LARGE_READ_WORDS);
		}

		return DescribeWindowsErrorInsideBrackets(read.windowsError);
	}

	std::string TrimFinalPathPrefix(std::string_view finalPath)
	{
		if (finalPath.starts_with(LONG_UNC_START))
		{
			std::string unc(UNC_START);
			unc.append(finalPath.substr(LONG_UNC_START.size()));
			return unc;
		}

		if (finalPath.starts_with(LONG_PATH_START))
		{
			finalPath.remove_prefix(LONG_PATH_START.size());
		}

		return std::string(finalPath);
	}

	bool IsInVirtualStore(std::string_view finalPath)
	{
		for (size_t start = 0; start + VIRTUAL_STORE_FOLDER.size() <= finalPath.size(); ++start)
		{
			if (IsSameName(finalPath.substr(start, VIRTUAL_STORE_FOLDER.size()), VIRTUAL_STORE_FOLDER, NameMatch::IgnoringCase))
			{
				return true;
			}
		}

		return false;
	}

	bool DoesPathExist(std::string const& path)
	{
		return GetFileAttributesW(WidenUtf8(path).c_str()) != INVALID_FILE_ATTRIBUTES;
	}

	PathState GetPathState(std::string const& path)
	{
		uint32_t error = 0;
		return QueryPathState(path, error);
	}

	bool ReplaceFileWhole(std::string const& path, std::string_view bytes, std::string& outReason)
	{
		uint32_t const error = ReplaceWhole(path, bytes);
		if (error != 0)
		{
			outReason = DescribeWindowsError(error);
			LogWarn("%s could not be saved (%s).", path.c_str(), DescribeWindowsErrorInsideBrackets(error).c_str());
			return false;
		}

		outReason.clear();
		LogDebug("Saved %s (%zu bytes).", path.c_str(), bytes.size());
		return true;
	}

	bool DeleteOwnFile(std::string const& path, std::string& outReason)
	{
		outReason.clear();
		uint32_t const error = DeleteWhole(path);
		if (error == 0)
		{
			LogDebug("%s is gone.", path.c_str());
			return true;
		}

		outReason = DescribeWindowsError(error);
		LogWarn("%s could not be removed (%s).", path.c_str(), DescribeWindowsErrorInsideBrackets(error).c_str());
		return false;
	}

	void RemoveLeftoverTemporaryFiles(std::string const& folder)
	{
		RemoveLeftoversBelow(folder, 0);
	}

#if !defined(NDEBUG)
	void RequestTornWrite(void)
	{
		isTornWriteRequested = true;
	}
#endif
}
