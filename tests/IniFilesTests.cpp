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

// MinGW's headers hide newer calls unless told the oldest Windows the program runs on, as
// src/IniFiles.cpp explains, and some of its builds default to XP. This file asks for Windows
// 7, the first with FSCTL_REQUEST_OPLOCK, which LockAtPause needs. It must come before the
// first header.
#if defined(__MINGW32__) && !defined(_WIN32_WINNT)
#define _WIN32_WINNT 0x0601
#endif

#include "FileHash.h"
#include "IniDocument.h"
#include "IniFiles.h"
#include "TestFiles.h"
#include "TestHarness.h"
#include "WindowsText.h"
#include "WriteJournal.h"

#include <windows.h>
#include <winioctl.h>

#include <stdint.h>

#include <string>
#include <string_view>

/*
 * Files on disk (docs/mod-options.md 6.2 rules 1, 10 and 11, and 6.3), and the text between
 * the plugin and Windows. Every file lives in a fresh folder under the temp folder
 * (tests/TestFiles.h), which is removed with everything in it when the tests end, whatever
 * they found.
 *
 * Two tricks reach what a write does inside. A hard link named as the journal's temporary
 * file (WatchNextRecord) keeps the record a write saved after the write removed it, so the
 * record a real write leaves is read, not one a test planted. An oplock on a backup's
 * temporary file (LockAtPause) holds the writer at that file's open while a lock is taken, so
 * a write fails after its backups and record were made, every time, with no race.
 *
 * What cannot be made to happen here: the Debug tear, which ends the process.
 */
namespace optionsapi
{
	using namespace std::string_view_literals;

	//// Types

	namespace
	{
		/** A Windows error and the words DescribeWindowsError and its bracket form must give. */
		struct ErrorCase
		{
			uint32_t error = 0;
			std::string_view description;
			std::string_view insideBrackets;
		};

		/** A target and the backup path the writer must give for it. */
		struct BackupCase
		{
			char const* name = "";
			std::string_view targetPath;
			BackupKind kind = BackupKind::Previous;
			std::string_view backupPath;
		};

		/** A text and what a function must make of it. */
		struct TextCase
		{
			std::string_view text;
			std::string_view expected;
		};

		/** A final path and whether it lies in the VirtualStore. */
		struct VirtualStoreCase
		{
			std::string_view finalPath;
			bool isInVirtualStore = false;
		};

		/** A temporary file's name and whether RemoveLeftoverTemporaryFiles must remove it. */
		struct LeftoverCase
		{
			std::string_view name;
			bool shouldBeRemoved = false;
		};

		/**
		 * Takes an exclusive lock on a file at one exact moment inside a write: when the writer
		 * opens a temporary file made here beforehand. That file is held with a read and handle
		 * oplock, which Windows breaks when the writer's open, sharing nothing, meets it, and
		 * the writer's open waits until the oplock's handle closes. A thread waiting for the
		 * break takes the lock, then closes that handle and lets the writer on. So the lock
		 * lands after the writer's first read of its target and before its write, every time.
		 */
		class LockAtPause
		{
		public:
			LockAtPause(void) = default;
			~LockAtPause(void);

			LockAtPause(LockAtPause const&) = delete;
			LockAtPause& operator=(LockAtPause const&) = delete;

			/**
			 * Makes the pause file, takes its oplock and starts the thread that locks the first
			 * bytes of a file when the oplock breaks. False when Windows grants no oplock, as on
			 * a file system without them.
			 */
			bool Arm(std::string const& pausePath, std::string const& lockedPath, DWORD lockedLength);

			/**
			 * Waits for the thread, letting it go if the pause never came. Whether the lock was
			 * taken.
			 */
			bool Finish(void);

			/** Lets go of the lock, so the file can be read and removed. */
			void Release(void);

		private:
			/**
			 * The thread: waits for the break or the end, locks at the break, then lets the
			 * writer on.
			 */
			static DWORD WINAPI Run(LPVOID context);

			std::wstring lockedPath;
			DWORD lockedLength = 0;
			HANDLE oplockFile = INVALID_HANDLE_VALUE;
			HANDLE breakEvent = nullptr;
			HANDLE stopEvent = nullptr;
			HANDLE thread = nullptr;
			HANDLE locker = INVALID_HANDLE_VALUE;
			OVERLAPPED oplockRequest = {};
			REQUEST_OPLOCK_OUTPUT_BUFFER oplockOutput = {};
			OVERLAPPED lockedRange = {};
			bool isOplockPending = false;
			bool wasLockTaken = false;
		};
	}

	//// Constants

	namespace
	{
		// An ini as SC4AutoSave ships it, and two later states, each a different length, with
		// CRLF endings as most mods' files have
		constexpr std::string_view OLD_INI = "[AutoSave]\r\nIntervalInMinutes=15\r\n";
		constexpr std::string_view NEW_INI = "[AutoSave]\r\nIntervalInMinutes=30\r\nFastSave=1\r\n";
		constexpr std::string_view NEWER_INI = "[AutoSave]\r\nIntervalInMinutes=5\r\n";

		// Bytes no text reader would take as they are: a NUL, a lone CR and bytes past ASCII
		constexpr std::string_view ODD_BYTES = "[A]\r\nK=\0\xFF\r\x80\n"sv;

		// NEW_INI's first bytes over OLD_INI, as a write that stopped halfway leaves the file.
		// Past OLD_INI's end, as the two share their first 30 bytes and a shorter tear would
		// leave OLD_INI itself.
		constexpr std::string_view TORN_INI = "[AutoSave]\r\nIntervalInMinutes=30\r\nFast";

		// A loader ini a creation was meant to make, and a file the player wrote there since
		constexpr std::string_view CREATED_OFF = "[Admin]\nEnabled=false\n";
		constexpr std::string_view PLAYERS_FILE = "; fixed by the player\n[Admin]\nEnabled=true\nMyOwnKey=42\n";

		// The page's words for a write refused while an earlier one waits for its repair
		constexpr std::string_view UNFINISHED_WRITE_REASON = "an earlier save is not finished; SC4 Options API repairs it at the next start";

		// The words for each error the page names, and for ones it does not, in both forms
		constexpr ErrorCase ERROR_CASES[] = {
			{ 2, "the file was not found (error 2)", "the file was not found, error 2" },
			{ 3, "the file was not found (error 3)", "the file was not found, error 3" },
			{ 5, "access denied (error 5)", "access denied, error 5" },
			{ 19, "the disk is write-protected (error 19)", "the disk is write-protected, error 19" },
			{ 32, "the file is in use (error 32)", "the file is in use, error 32" },
			{ 33, "part of the file is locked (error 33)", "part of the file is locked, error 33" },
			{ 39, "the disk is full (error 39)", "the disk is full, error 39" },
			{ 112, "the disk is full (error 112)", "the disk is full, error 112" },
			{ 80, "a file of that name exists (error 80)", "a file of that name exists, error 80" },
			{ 183, "a file of that name exists (error 183)", "a file of that name exists, error 183" },
			{ 1784, "the data was not accepted (error 1784)", "the data was not accepted, error 1784" },
			{ 0, "Windows error (error 0)", "Windows error 0" },
			{ 1234, "Windows error (error 1234)", "Windows error 1234" },
			{ 4294967295u, "Windows error (error 4294967295)", "Windows error 4294967295" },
		};

		// The part of a path after its last separator, of either kind
		constexpr TextCase FILE_NAME_CASES[] = {
			{ "C:\\Games\\SimCity 4\\Plugins\\SC4AutoSave.ini", "SC4AutoSave.ini" },
			{ "C:/Games/Plugins/SC4AutoSave.ini", "SC4AutoSave.ini" },
			{ "C:\\Games/Plugins\\SC4AutoSave.ini", "SC4AutoSave.ini" },
			{ "C:\\Games\\Plugins/SC4AutoSave.ini", "SC4AutoSave.ini" },
			{ "SC4AutoSave.ini", "SC4AutoSave.ini" },
			{ "C:\\Games\\Plugins\\", "" },
			{ "", "" },
			{ "C:\\Pr\xC3\xB6" "be\\J\xC3\xBC" "rgen.ini", "J\xC3\xBC" "rgen.ini" },
		};

		// Final paths without their "\\?\" start, a share's turned back into "\\server\share"
		constexpr TextCase FINAL_PATH_CASES[] = {
			{ "\\\\?\\C:\\Games\\SimCity 4\\Plugins\\SC4AutoSave.ini", "C:\\Games\\SimCity 4\\Plugins\\SC4AutoSave.ini" },
			{ "\\\\?\\UNC\\server\\share\\Plugins\\SC4AutoSave.ini", "\\\\server\\share\\Plugins\\SC4AutoSave.ini" },
			{ "\\\\?\\UNC\\server", "\\\\server" },
			{ "\\\\?\\", "" },
			{ "C:\\Games\\SC4AutoSave.ini", "C:\\Games\\SC4AutoSave.ini" },
			{ "\\\\server\\share\\SC4AutoSave.ini", "\\\\server\\share\\SC4AutoSave.ini" },
			{ "", "" },
			{ "\\\\?\\C:\\Pr\xC3\xB6" "be.ini", "C:\\Pr\xC3\xB6" "be.ini" },
		};

		// Where Windows puts a file a program without a manifest writes under Program Files
		constexpr VirtualStoreCase VIRTUAL_STORE_CASES[] = {
			{ "C:\\Users\\J\\AppData\\Local\\VirtualStore\\Program Files (x86)\\SimCity 4\\Plugins\\SC4AutoSave.ini", true },
			{ "C:\\Users\\J\\AppData\\Local\\virtualstore\\Program Files (x86)\\SC4AutoSave.ini", true },
			{ "C:\\Users\\J\\AppData\\Local\\VIRTUALSTORE\\SC4AutoSave.ini", true },
			{ "\\VirtualStore\\", true },
			{ "C:\\Program Files (x86)\\SimCity 4\\Plugins\\SC4AutoSave.ini", false },
			{ "C:\\Games\\VirtualStoreX\\SC4AutoSave.ini", false },
			{ "C:\\Games\\MyVirtualStore\\SC4AutoSave.ini", false },
			{ "C:\\Games\\Virtual Store\\SC4AutoSave.ini", false },
			{ "C:\\Games\\VirtualStore", false },
			{ "", false },
		};

		// Where backups go, for a writer whose folders are the ones BACKUP_* name. A target in
		// neither Plugins folder goes to a folder named after its own folder's path: the first
		// 16 digits of the SHA-256 of that path with ASCII letters lower-cased, worked out with
		// Python's hashlib rather than with the code under test.
		constexpr std::string_view BACKUP_STATE = "C:\\Users\\J\\Documents\\SimCity 4\\SC4OptionsAPI";
		constexpr std::string_view BACKUP_GAME = "C:\\Games\\SimCity 4\\Plugins";
		constexpr std::string_view BACKUP_USER = "C:\\Users\\J\\Documents\\SimCity 4\\Plugins";

		constexpr BackupCase BACKUP_CASES[] = {
			{ "The game's folder, the first backup", "C:\\Games\\SimCity 4\\Plugins\\SC4AutoSave.ini", BackupKind::Original, "C:\\Users\\J\\Documents\\SimCity 4\\SC4OptionsAPI\\Backups\\Game\\SC4AutoSave.original.ini" },
			{ "The game's folder, the latest backup", "C:\\Games\\SimCity 4\\Plugins\\SC4AutoSave.ini", BackupKind::Previous, "C:\\Users\\J\\Documents\\SimCity 4\\SC4OptionsAPI\\Backups\\Game\\SC4AutoSave.previous.ini" },
			{ "The player's folder", "C:\\Users\\J\\Documents\\SimCity 4\\Plugins\\SC4AutoSave.ini", BackupKind::Previous, "C:\\Users\\J\\Documents\\SimCity 4\\SC4OptionsAPI\\Backups\\User\\SC4AutoSave.previous.ini" },
			{ "The game's folder in another case", "c:\\games\\SIMCITY 4\\plugins\\SC4AutoSave.ini", BackupKind::Previous, "C:\\Users\\J\\Documents\\SimCity 4\\SC4OptionsAPI\\Backups\\Game\\SC4AutoSave.previous.ini" },
			{ "A folder below Plugins is neither", "C:\\Games\\SimCity 4\\Plugins\\Sub\\SC4AutoSave.ini", BackupKind::Previous, "C:\\Users\\J\\Documents\\SimCity 4\\SC4OptionsAPI\\Backups\\Other\\1622dbcfa4717a77\\SC4AutoSave.previous.ini" },
			{ "Another folder", "D:\\Elsewhere\\SC4AutoSave.ini", BackupKind::Original, "C:\\Users\\J\\Documents\\SimCity 4\\SC4OptionsAPI\\Backups\\Other\\c86bd05c89170518\\SC4AutoSave.original.ini" },
			{ "Another folder in another case shares its key", "d:\\ELSEWHERE\\SC4AutoSave.ini", BackupKind::Original, "C:\\Users\\J\\Documents\\SimCity 4\\SC4OptionsAPI\\Backups\\Other\\c86bd05c89170518\\SC4AutoSave.original.ini" },
			{ "Two other folders keep apart, the first", "D:\\Mods\\ModA\\Settings.ini", BackupKind::Original, "C:\\Users\\J\\Documents\\SimCity 4\\SC4OptionsAPI\\Backups\\Other\\c01a185f1283f542\\Settings.original.ini" },
			{ "Two other folders keep apart, the second", "D:\\Mods\\ModB\\Settings.ini", BackupKind::Original, "C:\\Users\\J\\Documents\\SimCity 4\\SC4OptionsAPI\\Backups\\Other\\96dcf4b3f0da1d61\\Settings.original.ini" },
			{ "Forward slashes are not folded", "C:/Games/SimCity 4/Plugins/SC4AutoSave.ini", BackupKind::Previous, "C:\\Users\\J\\Documents\\SimCity 4\\SC4OptionsAPI\\Backups\\Other\\0e2b611ee546e100\\SC4AutoSave.previous.ini" },
			{ "Only the last extension", "C:\\Games\\SimCity 4\\Plugins\\memo.submenus.ini", BackupKind::Previous, "C:\\Users\\J\\Documents\\SimCity 4\\SC4OptionsAPI\\Backups\\Game\\memo.submenus.previous.ini" },
			{ "No extension", "C:\\Games\\SimCity 4\\Plugins\\README", BackupKind::Original, "C:\\Users\\J\\Documents\\SimCity 4\\SC4OptionsAPI\\Backups\\Game\\README.original" },
			{ "A dot in a folder only", "C:\\Mods.v2\\Settings", BackupKind::Previous, "C:\\Users\\J\\Documents\\SimCity 4\\SC4OptionsAPI\\Backups\\Other\\1a643b49af93db60\\Settings.previous" },
			{ "UTF-8 in the name", "C:\\Users\\J\\Documents\\SimCity 4\\Plugins\\Pr\xC3\xB6" "be.ini", BackupKind::Previous, "C:\\Users\\J\\Documents\\SimCity 4\\SC4OptionsAPI\\Backups\\User\\Pr\xC3\xB6" "be.previous.ini" },
			{ "UTF-8 in another folder", "D:\\Pr\xC3\xB6" "be\\Settings.ini", BackupKind::Previous, "C:\\Users\\J\\Documents\\SimCity 4\\SC4OptionsAPI\\Backups\\Other\\4c1618ead9a36704\\Settings.previous.ini" },
			{ "A letter past ASCII keeps its case", "D:\\PR\xC3\x96" "BE\\Settings.ini", BackupKind::Previous, "C:\\Users\\J\\Documents\\SimCity 4\\SC4OptionsAPI\\Backups\\Other\\97fdbe0b97f10dbc\\Settings.previous.ini" },
		};

		// What stands for this process's id in a leftover case's name
		constexpr std::string_view OWN_PROCESS_MARK = "<own>";

		// Names in a folder of the plugin's own, and whether a sweep removes each. "<own>" is
		// replaced by this process's id. Process 4 is Windows' System process, which runs;
		// 4294967292 is an id no process has, as Windows hands out multiples of 4 far below it
		// and OpenProcess refuses it as an invalid parameter.
		constexpr LeftoverCase LEFTOVER_CASES[] = {
			{ "Pending.ini.4294967292.tmp", true },
			{ "Backups\\Game\\SC4AutoSave.previous.ini.4294967292.tmp", true },
			{ "Backups\\Other\\c86bd05c89170518\\Settings.original.ini.4294967292.tmp", true },
			{ "Writing.ini.<own>.tmp", false },
			{ "Pending.ini.4.tmp", false },
			{ "Pending.ini", false },
			{ "Notes.tmp", false },
			{ "Pending.ini.12a.tmp", false },
			{ "Pending.ini..tmp", false },
			{ ".4294967292.tmp", false },
			{ "Pending.ini.42949672920.tmp", false },
			{ "Pending.ini.4294967296.tmp", false },
			{ "Pending.ini.4294967292.tmp.old", false },
		};
	}

	//// Private Functions

	namespace
	{
		/** The path ReplaceFileWhole writes a file's bytes to first, in this process. */
		std::string MakeTemporaryPath(std::string const& path)
		{
			return path + "." + std::to_string(GetCurrentProcessId()) + ".tmp";
		}

		/** A leftover case's file name, with OWN_PROCESS_MARK replaced by this process's id. */
		std::string NameLeftover(LeftoverCase const& leftover)
		{
			std::string name(leftover.name);
			size_t const own = name.find(OWN_PROCESS_MARK);
			if (own != std::string::npos)
			{
				name.replace(own, OWN_PROCESS_MARK.size(), std::to_string(GetCurrentProcessId()));
			}

			return name;
		}

		LockAtPause::~LockAtPause(void)
		{
			Finish();
			Release();
			if (oplockFile != INVALID_HANDLE_VALUE)
			{
				CloseHandle(oplockFile);
				oplockFile = INVALID_HANDLE_VALUE;
			}

			// A request still pending ends once its handle closes, writing into the members
			// above, so they must outlive it
			if (isOplockPending)
			{
				WaitForSingleObject(breakEvent, 5000);
			}

			if (breakEvent != nullptr)
			{
				CloseHandle(breakEvent);
			}

			if (stopEvent != nullptr)
			{
				CloseHandle(stopEvent);
			}
		}

		bool LockAtPause::Arm(std::string const& pausePath, std::string const& lockedFilePath, DWORD lockedFileLength)
		{
			lockedPath = WidenUtf8(lockedFilePath);
			lockedLength = lockedFileLength;
			breakEvent = CreateEventW(nullptr, TRUE, FALSE, nullptr);
			stopEvent = CreateEventW(nullptr, TRUE, FALSE, nullptr);
			if (breakEvent == nullptr || stopEvent == nullptr || !WriteTestFile(pausePath, ""))
			{
				return false;
			}

			// Overlapped, as an oplock request stays pending until the oplock breaks. Shared for
			// everything, so only the writer's open that shares nothing meets it.
			oplockFile = CreateFileW(WidenUtf8(pausePath).c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING, FILE_FLAG_OVERLAPPED, nullptr);
			if (oplockFile == INVALID_HANDLE_VALUE)
			{
				return false;
			}

			// Read and handle caching: the handle part breaks when an open would conflict with
			// this handle's sharing, and that open waits for the break to be answered. The
			// structures' sizes are a few bytes, so the casts to WORD and DWORD are exact.
			REQUEST_OPLOCK_INPUT_BUFFER input = {};
			input.StructureVersion = REQUEST_OPLOCK_CURRENT_VERSION;
			input.StructureLength = static_cast<WORD>(sizeof(input));
			input.RequestedOplockLevel = OPLOCK_LEVEL_CACHE_READ | OPLOCK_LEVEL_CACHE_HANDLE;
			input.Flags = REQUEST_OPLOCK_INPUT_FLAG_REQUEST;
			oplockOutput.StructureVersion = REQUEST_OPLOCK_CURRENT_VERSION;
			oplockOutput.StructureLength = static_cast<WORD>(sizeof(oplockOutput));
			oplockRequest.hEvent = breakEvent;
			if (DeviceIoControl(oplockFile, FSCTL_REQUEST_OPLOCK, &input, static_cast<DWORD>(sizeof(input)), &oplockOutput, static_cast<DWORD>(sizeof(oplockOutput)), nullptr, &oplockRequest) || GetLastError() != ERROR_IO_PENDING)
			{
				return false;
			}

			isOplockPending = true;
			thread = CreateThread(nullptr, 0, Run, this, 0, nullptr);
			return thread != nullptr;
		}

		bool LockAtPause::Finish(void)
		{
			if (thread != nullptr)
			{
				SetEvent(stopEvent);
				WaitForSingleObject(thread, INFINITE);
				CloseHandle(thread);
				thread = nullptr;
			}

			return wasLockTaken;
		}

		void LockAtPause::Release(void)
		{
			if (locker == INVALID_HANDLE_VALUE)
			{
				return;
			}

			if (wasLockTaken)
			{
				UnlockFileEx(locker, 0, lockedLength, 0, &lockedRange);
			}

			CloseHandle(locker);
			locker = INVALID_HANDLE_VALUE;
		}

		DWORD WINAPI LockAtPause::Run(LPVOID context)
		{
			// The context is the LockAtPause that started the thread, which waits for the thread
			// to end before it goes, so the cast back from the void pointer is safe
			LockAtPause* const pause = static_cast<LockAtPause*>(context);

			// Read only, sharing reads and writes, so it opens beside the writer's handle; the
			// exclusive lock then stops every other handle reading or writing those bytes
			HANDLE const events[] = { pause->breakEvent, pause->stopEvent };
			if (WaitForMultipleObjects(2, events, FALSE, INFINITE) == WAIT_OBJECT_0)
			{
				pause->locker = CreateFileW(pause->lockedPath.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
				pause->wasLockTaken = pause->locker != INVALID_HANDLE_VALUE && LockFileEx(pause->locker, LOCKFILE_EXCLUSIVE_LOCK | LOCKFILE_FAIL_IMMEDIATELY, 0, pause->lockedLength, 0, &pause->lockedRange);
			}

			// Closing the oplock's handle answers the break and lets the writer's open go on
			CloseHandle(pause->oplockFile);
			pause->oplockFile = INVALID_HANDLE_VALUE;
			return 0;
		}

		/**
		 * Locks the first byte of a file, shared, from a handle that only reads and shares
		 * reading and writing: the writer opens and reads the file as usual, and every write
		 * over that byte from another handle fails with ERROR_LOCK_VIOLATION.
		 */
		bool LockFirstByteShared(HANDLE handle, OVERLAPPED& range)
		{
			range = {};
			return LockFileEx(handle, LOCKFILE_FAIL_IMMEDIATELY, 0, 1, 0, &range) != FALSE;
		}

		/** Opens a file to read only, sharing reading and writing, as a lock's holder does. */
		HANDLE OpenForLock(std::string const& path)
		{
			return CreateFileW(WidenUtf8(path).c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
		}

		/**
		 * A security descriptor with a protected, empty access list, which grants nobody
		 * anything.
		 */
		bool DescribeNoAccess(ACL& acl, SECURITY_DESCRIPTOR& descriptor)
		{
			// The ACL's size, the size of the struct, fits a DWORD exactly
			return InitializeAcl(&acl, static_cast<DWORD>(sizeof(acl)), ACL_REVISION)
				&& InitializeSecurityDescriptor(&descriptor, SECURITY_DESCRIPTOR_REVISION)
				&& SetSecurityDescriptorDacl(&descriptor, TRUE, &acl, FALSE)
				&& SetSecurityDescriptorControl(&descriptor, SE_DACL_PROTECTED, SE_DACL_PROTECTED);
		}

		/**
		 * Creates a file whose access list grants nobody anything, so opening it is denied
		 * even to the process that made it. The handle that creates it still gets what it
		 * asked for, so the bytes go in.
		 */
		bool CreateDeniedFile(std::string const& path, std::string_view bytes)
		{
			ACL acl = {};
			SECURITY_DESCRIPTOR descriptor = {};
			if (!DescribeNoAccess(acl, descriptor))
			{
				return false;
			}

			// The struct's size fits a DWORD exactly
			SECURITY_ATTRIBUTES attributes = {};
			attributes.nLength = static_cast<DWORD>(sizeof(attributes));
			attributes.lpSecurityDescriptor = &descriptor;
			HeldFile const file(CreateFileW(WidenUtf8(path).c_str(), GENERIC_WRITE, 0, &attributes, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr));
			if (!file.IsOpen())
			{
				return false;
			}

			// A few bytes, so the size fits a DWORD
			DWORD written = 0;
			return WriteFile(file.Get(), bytes.data(), static_cast<DWORD>(bytes.size()), &written, nullptr) && written == bytes.size();
		}

		/** Gives an existing file or folder an access list that grants nobody anything. */
		bool DenyAccess(std::string const& path)
		{
			ACL acl = {};
			SECURITY_DESCRIPTOR descriptor = {};
			return DescribeNoAccess(acl, descriptor) && SetFileSecurityW(WidenUtf8(path).c_str(), DACL_SECURITY_INFORMATION, &descriptor);
		}

		/**
		 * Gives a file or folder made by CreateDeniedFile or DenyAccess an access list that
		 * grants everything again: its owner may always change it, so the folder can be removed
		 * after.
		 */
		bool AllowFile(std::string const& path)
		{
			SECURITY_DESCRIPTOR descriptor = {};
			return InitializeSecurityDescriptor(&descriptor, SECURITY_DESCRIPTOR_REVISION)
				&& SetSecurityDescriptorDacl(&descriptor, TRUE, nullptr, FALSE)
				&& SetFileSecurityW(WidenUtf8(path).c_str(), DACL_SECURITY_INFORMATION, &descriptor);
		}

		/**
		 * A file whose presence Windows will not tell: denied itself, in a folder that is denied
		 * too, so neither the file's attributes nor the folder's listing can be read
		 * (GetFileAttributesW gives ERROR_ACCESS_DENIED). Either alone still tells.
		 */
		bool MakeUncheckableFile(std::string const& folderPath, std::string const& filePath)
		{
			return MakeFolder(folderPath) && CreateDeniedFile(filePath, OLD_INI) && DenyAccess(folderPath);
		}

		/** Undoes MakeUncheckableFile, the folder first, as the file is reached through it. */
		bool RevealUncheckableFile(std::string const& folderPath, std::string const& filePath)
		{
			return AllowFile(folderPath) && AllowFile(filePath);
		}

		/**
		 * Makes a file whose bytes show the next journal record a writer saves: a hard link to
		 * it named as ReplaceFileWhole's temporary file for Writing.ini. The writer opens that
		 * name with CREATE_ALWAYS, which keeps the file and so the link, fills it and renames it
		 * to Writing.ini; removing Writing.ini after the write leaves the file's other name, so
		 * the record a real write saved can be read once the write is over. The writer's folder
		 * must exist.
		 */
		bool WatchNextRecord(IniFileWriter const& writer, std::string const& watchPath)
		{
			return WriteTestFile(watchPath, "") && CreateHardLinkW(WidenUtf8(MakeTemporaryPath(writer.GetJournalPath())).c_str(), WidenUtf8(watchPath).c_str(), nullptr) != FALSE;
		}

		/** Checks a record's text holds a write of these bytes to a target, with this backup. */
		void CheckRecord(TestRun& run, std::string_view recordText, JournalKind kind, std::string const& targetPath, std::string_view meantBytes, std::string const& backupPath)
		{
			JournalRecord record;
			std::string sha256;
			CHECK(run, HashBytesSha256(meantBytes, sha256));
			if (!CHECK(run, LoadJournalRecord(recordText, record)))
			{
				return;
			}

			CHECK_EQUAL(run, record.kind, kind);
			CHECK_EQUAL(run, record.targetPath, targetPath);
			CHECK_EQUAL(run, record.length, meantBytes.size());
			CHECK_EQUAL(run, record.sha256, sha256);
			CHECK_EQUAL(run, record.backupPath, backupPath);
		}

		/** Checks a report of a write that worked. */
		void CheckWritten(TestRun& run, IniWriteReport const& report, std::string const& expectedFinalPath)
		{
			CHECK_EQUAL(run, report.outcome, IniWriteOutcome::Written);
			CHECK_EQUAL(run, report.reason, "");
			CHECK_EQUAL(run, report.windowsError, 0);
			CHECK_EQUAL(run, report.finalPath, expectedFinalPath);
			CHECK(run, !report.isInVirtualStore);
			CHECK(run, report.areOldBytesBack);
		}

		/** Checks a report of a write refused while an earlier write's record waits. */
		void CheckUnfinished(TestRun& run, IniWriteReport const& report)
		{
			CHECK_EQUAL(run, report.outcome, IniWriteOutcome::UnfinishedWrite);
			CHECK_EQUAL(run, report.reason, UNFINISHED_WRITE_REASON);
			CHECK_EQUAL(run, report.windowsError, 0);
			CHECK(run, report.areOldBytesBack);
		}

		/** Checks a reason holds no bracket inside another, as decision 5 of step 5 asks. */
		void CheckNoNestedBrackets(TestRun& run, std::string_view reason)
		{
			size_t const opening = reason.find('(');
			CHECK(run, opening == std::string_view::npos || reason.find('(', opening + 1) == std::string_view::npos);
		}

		/**
		 * UTF-8 to UTF-16 and back, invalid sequences, unpaired surrogates and the game's
		 * texts.
		 */
		void TestConversions(TestRun& run)
		{
			run.BeginCase("WindowsText: empty in, empty out");
			CHECK(run, WidenUtf8("").empty());
			CHECK_EQUAL(run, NarrowToUtf8(L""), "");
			CHECK_EQUAL(run, AnsiToUtf8(""), "");
			CHECK_EQUAL(run, GameTextToUtf8(""), "");

			// Two-, three- and four-byte sequences, the last a surrogate pair in UTF-16
			run.BeginCase("WindowsText: UTF-8 widened and narrowed back");
			CHECK(run, WidenUtf8("C:\\Plugins\\SC4AutoSave.ini") == L"C:\\Plugins\\SC4AutoSave.ini");
			CHECK(run, WidenUtf8("J\xC3\xBC" "rgen") == L"J\x00FC" L"rgen");
			CHECK(run, WidenUtf8("\xE2\x82\xAC") == L"\x20AC");
			CHECK(run, WidenUtf8("\xF0\x9F\x98\x80") == L"\xD83D\xDE00");
			for (std::string_view const text : { "C:\\Plugins\\SC4AutoSave.ini"sv, "J\xC3\xBC" "rgen"sv, "\xE2\x82\xAC 5"sv, "\xF0\x9F\x98\x80"sv })
			{
				CHECK_EQUAL(run, NarrowToUtf8(WidenUtf8(text)), text);
			}

			// Each invalid byte becomes U+FFFD, so a damaged path keeps its shape and names no
			// real file
			run.BeginCase("WindowsText: invalid UTF-8 comes out as U+FFFD");
			CHECK(run, WidenUtf8("a\xFF" "b") == L"a\xFFFD" L"b");
			CHECK(run, WidenUtf8("a\xC3") == L"a\xFFFD");
			CHECK_EQUAL(run, NarrowToUtf8(WidenUtf8("a\xFF" "b")), "a\xEF\xBF\xBD" "b");

			run.BeginCase("WindowsText: an unpaired surrogate comes out as U+FFFD");
			CHECK_EQUAL(run, NarrowToUtf8(L"a\xD800" L"b"), "a\xEF\xBF\xBD" "b");
			CHECK_EQUAL(run, NarrowToUtf8(L"\xDC00"), "\xEF\xBF\xBD");

			// ASCII is the same in every ANSI code page; a byte past it depends on the system's,
			// so it is checked only where the code page is known
			run.BeginCase("WindowsText: ANSI to UTF-8");
			CHECK_EQUAL(run, AnsiToUtf8("C:\\Games\\SimCity 4\\Plugins"), "C:\\Games\\SimCity 4\\Plugins");
			if (GetACP() == 1252)
			{
				CHECK_EQUAL(run, AnsiToUtf8("Caf\xE9"), "Caf\xC3\xA9");
				CHECK_EQUAL(run, AnsiToUtf8("\x80"), "\xE2\x82\xAC");
			}
			else if (GetACP() == CP_UTF8)
			{
				CHECK_EQUAL(run, AnsiToUtf8("Caf\xC3\xA9"), "Caf\xC3\xA9");
			}

			// The game's own texts are UTF-8 and stay byte for byte, whatever the code page;
			// reading them as ANSI would encode every letter past ASCII twice
			run.BeginCase("GameTextToUtf8: UTF-8 is kept as it is");
			CHECK_EQUAL(run, GameTextToUtf8("C:\\Games\\SimCity 4\\Plugins"), "C:\\Games\\SimCity 4\\Plugins");
			CHECK_EQUAL(run, GameTextToUtf8("C:\\Users\\J\xC3\xBC" "rgen\\Documents"), "C:\\Users\\J\xC3\xBC" "rgen\\Documents");
			CHECK_EQUAL(run, GameTextToUtf8("D:\\\xE2\x82\xAC\\\xF0\x9F\x98\x80"), "D:\\\xE2\x82\xAC\\\xF0\x9F\x98\x80");

			// Anything that is not UTF-8, overlong forms and encoded surrogates included, is read
			// as ANSI, where the code page is known
			run.BeginCase("GameTextToUtf8: anything else is read as ANSI");
			if (GetACP() == 1252)
			{
				CHECK_EQUAL(run, GameTextToUtf8("C:\\Users\\J\xFCrgen"), "C:\\Users\\J\xC3\xBC" "rgen");
				CHECK_EQUAL(run, GameTextToUtf8("\xC0\xAF"), "\xC3\x80\xC2\xAF");
				CHECK_EQUAL(run, GameTextToUtf8("\xED\xA0\x80"), "\xC3\xAD\xC2\xA0\xE2\x82\xAC");
			}
		}

		/** File names, final paths and the VirtualStore. */
		void TestPathTexts(TestRun& run)
		{
			for (TextCase const& fileNameCase : FILE_NAME_CASES)
			{
				run.BeginCase("FileNameOf: " + std::string(fileNameCase.text));
				CHECK_EQUAL(run, FileNameOf(fileNameCase.text), fileNameCase.expected);
			}

			for (TextCase const& finalPathCase : FINAL_PATH_CASES)
			{
				run.BeginCase("TrimFinalPathPrefix: " + std::string(finalPathCase.text));
				CHECK_EQUAL(run, TrimFinalPathPrefix(finalPathCase.text), finalPathCase.expected);
			}

			for (VirtualStoreCase const& virtualStoreCase : VIRTUAL_STORE_CASES)
			{
				run.BeginCase("IsInVirtualStore: " + std::string(virtualStoreCase.finalPath));
				CHECK_EQUAL(run, IsInVirtualStore(virtualStoreCase.finalPath), virtualStoreCase.isInVirtualStore);
			}
		}

		/** Paths compared as NTFS compares names, and errors and failed reads in words. */
		void TestPathsAndErrors(TestRun& run)
		{
			run.BeginCase("IsSamePathText: case ignored as NTFS ignores it");
			CHECK(run, IsSamePathText("C:\\Games\\SimCity 4\\Plugins", "c:\\GAMES\\simcity 4\\plugins"));
			CHECK(run, IsSamePathText("C:\\Plugins\\\xC3\x84rger.ini", "C:\\Plugins\\\xC3\xA4rger.ini"));
			CHECK(run, IsSamePathText("", ""));
			CHECK(run, IsSamePathText("C:\\a\xFF", "C:\\a\xFF"));

			run.BeginCase("IsSamePathText: different texts");
			CHECK(run, !IsSamePathText("C:\\Plugins", "C:/Plugins"));
			CHECK(run, !IsSamePathText("C:\\Plugins", "C:\\Plugins\\"));
			CHECK(run, !IsSamePathText("C:\\Plugins", "C:\\Plugin"));
			CHECK(run, !IsSamePathText("C:\\Plugins", ""));

			// Damaged UTF-8 compares byte for byte, so two damaged paths never both become
			// U+FFFD and compare equal
			CHECK(run, !IsSamePathText("C:\\a\xFF", "C:\\a\xFE"));
			CHECK(run, !IsSamePathText("C:\\A\xFF", "C:\\a\xFF"));

			for (ErrorCase const& errorCase : ERROR_CASES)
			{
				run.BeginCase("DescribeWindowsError: " + std::to_string(errorCase.error));
				CHECK_EQUAL(run, DescribeWindowsError(errorCase.error), errorCase.description);
				CHECK_EQUAL(run, DescribeWindowsErrorInsideBrackets(errorCase.error), errorCase.insideBrackets);
			}

			// Each result in both forms; a read that worked has nothing to say
			run.BeginCase("DescribeReadFailure: every result");
			FileRead read;
			read.result = FileReadResult::Read;
			CHECK_EQUAL(run, DescribeReadFailure(read), "");
			CHECK_EQUAL(run, DescribeReadFailureInsideBrackets(read), "");

			read.result = FileReadResult::TooLarge;
			CHECK_EQUAL(run, DescribeReadFailure(read), "it is over 1 MiB");
			CHECK_EQUAL(run, DescribeReadFailureInsideBrackets(read), "it is over 1 MiB");

			read.result = FileReadResult::Missing;
			read.windowsError = ERROR_FILE_NOT_FOUND;
			CHECK_EQUAL(run, DescribeReadFailure(read), "the file was not found (error 2)");
			CHECK_EQUAL(run, DescribeReadFailureInsideBrackets(read), "the file was not found, error 2");

			read.result = FileReadResult::AccessDenied;
			read.windowsError = ERROR_ACCESS_DENIED;
			CHECK_EQUAL(run, DescribeReadFailure(read), "access denied (error 5)");
			CHECK_EQUAL(run, DescribeReadFailureInsideBrackets(read), "access denied, error 5");

			read.result = FileReadResult::InUse;
			read.windowsError = ERROR_SHARING_VIOLATION;
			CHECK_EQUAL(run, DescribeReadFailure(read), "the file is in use (error 32)");
			CHECK_EQUAL(run, DescribeReadFailureInsideBrackets(read), "the file is in use, error 32");

			read.result = FileReadResult::Failed;
			read.windowsError = 1234;
			CHECK_EQUAL(run, DescribeReadFailure(read), "Windows error (error 1234)");
			CHECK_EQUAL(run, DescribeReadFailureInsideBrackets(read), "Windows error 1234");
		}

		/** Every result ReadWholeFile gives. */
		void TestReadWholeFile(TestRun& run, TestFolder const& folder)
		{
			run.BeginCase("ReadWholeFile: missing");
			FileRead read = ReadWholeFile(folder.Join("Missing.ini"));
			CHECK_EQUAL(run, read.result, FileReadResult::Missing);
			CHECK_EQUAL(run, read.windowsError, ERROR_FILE_NOT_FOUND);
			CHECK_EQUAL(run, read.bytes, "");
			CHECK(run, !read.isReadOnly);

			run.BeginCase("ReadWholeFile: no folder above it");
			read = ReadWholeFile(folder.Join("No Folder\\Missing.ini"));
			CHECK_EQUAL(run, read.result, FileReadResult::Missing);
			CHECK_EQUAL(run, read.windowsError, ERROR_PATH_NOT_FOUND);

			run.BeginCase("ReadWholeFile: an empty path");
			CHECK_EQUAL(run, ReadWholeFile("").result, FileReadResult::Missing);

			// Bytes as they are: endings, a NUL and bytes past ASCII untouched
			run.BeginCase("ReadWholeFile: read as bytes");
			std::string const oddPath = folder.Join("Odd.ini");
			if (CHECK(run, WriteTestFile(oddPath, ODD_BYTES)))
			{
				read = ReadWholeFile(oddPath);
				CHECK_EQUAL(run, read.result, FileReadResult::Read);
				CHECK_EQUAL(run, read.bytes, ODD_BYTES);
				CHECK_EQUAL(run, read.windowsError, 0);
				CHECK(run, !read.isReadOnly);
			}

			run.BeginCase("ReadWholeFile: an empty file");
			std::string const emptyPath = folder.Join("Empty.ini");
			if (CHECK(run, WriteTestFile(emptyPath, "")))
			{
				read = ReadWholeFile(emptyPath);
				CHECK_EQUAL(run, read.result, FileReadResult::Read);
				CHECK_EQUAL(run, read.bytes, "");
			}

			// The attribute makes the rows read-only, but the file is read all the same
			run.BeginCase("ReadWholeFile: the read-only attribute");
			std::string const readOnlyPath = folder.Join("ReadOnly.ini");
			if (CHECK(run, WriteTestFile(readOnlyPath, OLD_INI)) && CHECK(run, SetReadOnly(readOnlyPath, true)))
			{
				read = ReadWholeFile(readOnlyPath);
				CHECK_EQUAL(run, read.result, FileReadResult::Read);
				CHECK_EQUAL(run, read.bytes, OLD_INI);
				CHECK(run, read.isReadOnly);
				CHECK(run, SetReadOnly(readOnlyPath, false));
			}

			// A program holding the file without sharing reads, as an editor saving it may
			run.BeginCase("ReadWholeFile: held without sharing");
			std::string const heldPath = folder.Join("Held.ini");
			if (CHECK(run, WriteTestFile(heldPath, OLD_INI)))
			{
				HeldFile const holder(HoldWithoutSharing(heldPath));
				if (CHECK(run, holder.IsOpen()))
				{
					read = ReadWholeFile(heldPath);
					CHECK_EQUAL(run, read.result, FileReadResult::InUse);
					CHECK_EQUAL(run, read.windowsError, ERROR_SHARING_VIOLATION);
					CHECK_EQUAL(run, read.bytes, "");
				}
			}

			// A mod that keeps its file open for writing, sharing reads, does not stop the read
			run.BeginCase("ReadWholeFile: held for writing, sharing reads");
			{
				HeldFile const writer(CreateFileW(WidenUtf8(heldPath).c_str(), GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr));
				if (CHECK(run, writer.IsOpen()))
				{
					read = ReadWholeFile(heldPath);
					CHECK_EQUAL(run, read.result, FileReadResult::Read);
					CHECK_EQUAL(run, read.bytes, OLD_INI);
				}
			}

			// A range another handle locked fails the read itself, not the open
			run.BeginCase("ReadWholeFile: a locked range");
			{
				HeldFile const locker(CreateFileW(WidenUtf8(heldPath).c_str(), GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr));
				OVERLAPPED overlapped = {};
				if (CHECK(run, locker.IsOpen()) && CHECK(run, LockFileEx(locker.Get(), LOCKFILE_EXCLUSIVE_LOCK | LOCKFILE_FAIL_IMMEDIATELY, 0, 1024, 0, &overlapped)))
				{
					read = ReadWholeFile(heldPath);
					CHECK_EQUAL(run, read.result, FileReadResult::InUse);
					CHECK_EQUAL(run, read.windowsError, ERROR_LOCK_VIOLATION);
					CHECK_EQUAL(run, read.bytes, "");
					UnlockFileEx(locker.Get(), 0, 1024, 0, &overlapped);
				}
			}

			run.BeginCase("ReadWholeFile: access denied");
			std::string const deniedPath = folder.Join("Denied.ini");
			if (CHECK(run, CreateDeniedFile(deniedPath, OLD_INI)))
			{
				read = ReadWholeFile(deniedPath);
				CHECK_EQUAL(run, read.result, FileReadResult::AccessDenied);
				CHECK_EQUAL(run, read.windowsError, ERROR_ACCESS_DENIED);
				CHECK_EQUAL(run, read.bytes, "");
				CHECK(run, AllowFile(deniedPath));
			}

			// Windows says access denied for a folder opened as a file, but it is no permission
			run.BeginCase("ReadWholeFile: a folder");
			std::string const folderPath = folder.Join("A Folder.ini");
			if (CHECK(run, MakeFolder(folderPath)))
			{
				read = ReadWholeFile(folderPath);
				CHECK_EQUAL(run, read.result, FileReadResult::Failed);
				CHECK(run, read.windowsError != 0);
			}

			run.BeginCase("ReadWholeFile: exactly 1 MiB is read");
			std::string const largestPath = folder.Join("Largest.ini");
			std::string const largest(MAXIMUM_INI_BYTES, 'x');
			if (CHECK(run, WriteTestFile(largestPath, largest)))
			{
				read = ReadWholeFile(largestPath);
				CHECK_EQUAL(run, read.result, FileReadResult::Read);
				CHECK(run, read.bytes == largest);
			}

			run.BeginCase("ReadWholeFile: one byte more is too large, and nothing is read");
			std::string const tooLargePath = folder.Join("TooLarge.ini");
			if (CHECK(run, WriteTestFile(tooLargePath, largest + "x")))
			{
				read = ReadWholeFile(tooLargePath);
				CHECK_EQUAL(run, read.result, FileReadResult::TooLarge);
				CHECK_EQUAL(run, read.bytes, "");
				CHECK_EQUAL(run, read.windowsError, 0);
			}
		}

		/** The plugin's own files: replaced whole, deleted, looked for. */
		void TestOwnFiles(TestRun& run, TestFolder const& folder)
		{
			run.BeginCase("ReplaceFileWhole: missing folders are made");
			std::string const ownFolder = folder.Join("Own\\Deep");
			std::string const ownPath = folder.Join("Own\\Deep\\Pending.ini");
			std::string reason = "left";
			CHECK(run, ReplaceFileWhole(ownPath, NEW_INI, reason));
			CHECK_EQUAL(run, reason, "");
			CHECK_EQUAL(run, ReadTestFile(ownPath), NEW_INI);
			CHECK_EQUAL(run, CountEntries(ownFolder), 1);

			// Shorter bytes leave nothing of the longer file behind, and no temporary file stays
			run.BeginCase("ReplaceFileWhole: replaced whole");
			CHECK(run, ReplaceFileWhole(ownPath, NEWER_INI, reason));
			CHECK_EQUAL(run, ReadTestFile(ownPath), NEWER_INI);
			CHECK(run, ReplaceFileWhole(ownPath, "", reason));
			CHECK_EQUAL(run, ReadTestFile(ownPath), "");
			CHECK(run, ReplaceFileWhole(ownPath, ODD_BYTES, reason));
			CHECK_EQUAL(run, ReadTestFile(ownPath), ODD_BYTES);
			CHECK_EQUAL(run, CountEntries(ownFolder), 1);

			run.BeginCase("ReplaceFileWhole: a read-only file is left as it was");
			if (CHECK(run, SetReadOnly(ownPath, true)))
			{
				CHECK(run, !ReplaceFileWhole(ownPath, OLD_INI, reason));
				CHECK_EQUAL(run, reason, "access denied (error 5)");
				CHECK_EQUAL(run, ReadTestFile(ownPath), ODD_BYTES);
				CHECK_EQUAL(run, CountEntries(ownFolder), 1);
				CHECK(run, SetReadOnly(ownPath, false));
			}

			run.BeginCase("ReplaceFileWhole: a folder at the path");
			std::string const folderPath = folder.Join("Own\\Deep\\Folder.ini");
			if (CHECK(run, MakeFolder(folderPath)))
			{
				CHECK(run, !ReplaceFileWhole(folderPath, OLD_INI, reason));
				CHECK(run, !reason.empty());
				CHECK_EQUAL(run, CountEntries(ownFolder), 2);
				CHECK_EQUAL(run, CountEntries(folderPath), 0);
			}

			run.BeginCase("ReplaceFileWhole: a file where a folder should be");
			CHECK(run, !ReplaceFileWhole(folder.Join("Own\\Deep\\Pending.ini\\Inner.ini"), OLD_INI, reason));
			CHECK(run, !reason.empty());
			CHECK_EQUAL(run, ReadTestFile(ownPath), ODD_BYTES);

			run.BeginCase("DoesPathExist");
			CHECK(run, DoesPathExist(ownPath));
			CHECK(run, DoesPathExist(ownFolder));
			CHECK(run, !DoesPathExist(folder.Join("Own\\Missing.ini")));
			CHECK(run, !DoesPathExist(folder.Join("No Folder\\Missing.ini")));
			CHECK(run, !DoesPathExist(""));

			// Only the errors that say nothing is there count as missing
			run.BeginCase("GetPathState: present and missing");
			CHECK_EQUAL(run, GetPathState(ownPath), PathState::Present);
			CHECK_EQUAL(run, GetPathState(ownFolder), PathState::Present);
			CHECK_EQUAL(run, GetPathState(folder.Join("Own\\Missing.ini")), PathState::Missing);
			CHECK_EQUAL(run, GetPathState(folder.Join("No Folder\\Missing.ini")), PathState::Missing);
			CHECK_EQUAL(run, GetPathState(folder.Join("Own\\Bad<Name.ini")), PathState::Missing);
			CHECK_EQUAL(run, GetPathState(""), PathState::Missing);

			// A file Windows will not say is there is neither present nor missing
			run.BeginCase("GetPathState: a check that fails is unknown");
			std::string const hiddenFolder = folder.Join("Uncheckable");
			std::string const hiddenPath = folder.Join("Uncheckable\\Hidden.ini");
			if (CHECK(run, MakeUncheckableFile(hiddenFolder, hiddenPath)))
			{
				CHECK_EQUAL(run, GetPathState(hiddenPath), PathState::Unknown);
				CHECK(run, !DoesPathExist(hiddenPath));
			}

			CHECK(run, RevealUncheckableFile(hiddenFolder, hiddenPath));
			CHECK_EQUAL(run, GetPathState(hiddenPath), PathState::Present);

			// A file already gone, or under a folder that never was, counts as deleted
			run.BeginCase("DeleteOwnFile");
			reason = "left";
			CHECK(run, DeleteOwnFile(ownPath, reason));
			CHECK_EQUAL(run, reason, "");
			CHECK(run, !DoesPathExist(ownPath));
			CHECK(run, DeleteOwnFile(ownPath, reason));
			CHECK(run, DeleteOwnFile(folder.Join("No Folder\\Missing.ini"), reason));
			CHECK_EQUAL(run, reason, "");

			run.BeginCase("DeleteOwnFile: a read-only file stays, with the reason");
			std::string const keptPath = folder.Join("Own\\Kept.ini");
			if (CHECK(run, WriteTestFile(keptPath, OLD_INI)) && CHECK(run, SetReadOnly(keptPath, true)))
			{
				CHECK(run, !DeleteOwnFile(keptPath, reason));
				CHECK_EQUAL(run, reason, "access denied (error 5)");
				CHECK(run, DoesPathExist(keptPath));
				CHECK(run, SetReadOnly(keptPath, false));
			}
		}

		/** Temporary files a save cut short left behind, removed; everything else kept. */
		void TestLeftoverTemporaryFiles(TestRun& run, TestFolder const& folder)
		{
			run.BeginCase("RemoveLeftoverTemporaryFiles: the case's files");
			std::string const stateFolder = folder.Join("Leftovers");
			bool const isReady = MakeFolder(stateFolder)
				&& MakeFolder(JoinPath(stateFolder, "Backups"))
				&& MakeFolder(JoinPath(stateFolder, "Backups\\Game"))
				&& MakeFolder(JoinPath(stateFolder, "Backups\\Other"))
				&& MakeFolder(JoinPath(stateFolder, "Backups\\Other\\c86bd05c89170518"))
				&& MakeFolder(JoinPath(stateFolder, "Folder.4294967292.tmp"));
			if (!CHECK(run, isReady))
			{
				return;
			}

			for (LeftoverCase const& leftover : LEFTOVER_CASES)
			{
				CHECK(run, WriteTestFile(JoinPath(stateFolder, NameLeftover(leftover)), OLD_INI));
			}

			// Removed only where the process that wrote it no longer runs; a folder is no file
			RemoveLeftoverTemporaryFiles(stateFolder);
			for (LeftoverCase const& leftover : LEFTOVER_CASES)
			{
				std::string const name = NameLeftover(leftover);
				run.BeginCase("RemoveLeftoverTemporaryFiles: " + name);
				CHECK_EQUAL(run, DoesPathExist(JoinPath(stateFolder, name)), !leftover.shouldBeRemoved);
			}

			run.BeginCase("RemoveLeftoverTemporaryFiles: a folder of that name stays");
			CHECK(run, DoesPathExist(JoinPath(stateFolder, "Folder.4294967292.tmp")));

			run.BeginCase("RemoveLeftoverTemporaryFiles: a folder that is not there");
			RemoveLeftoverTemporaryFiles(folder.Join("No Leftovers"));
			CHECK(run, !DoesPathExist(folder.Join("No Leftovers")));
		}

		/** The journal's path, and which folder and name each backup gets. */
		void TestBackupPaths(TestRun& run)
		{
			IniFileWriter const writer{ std::string(BACKUP_STATE), std::string(BACKUP_GAME), std::string(BACKUP_USER) };

			run.BeginCase("IniFileWriter: its folder and the journal's path");
			CHECK_EQUAL(run, writer.GetStateFolder(), BACKUP_STATE);
			CHECK_EQUAL(run, writer.GetJournalPath(), "C:\\Users\\J\\Documents\\SimCity 4\\SC4OptionsAPI\\Writing.ini");

			for (BackupCase const& backupCase : BACKUP_CASES)
			{
				run.BeginCase(std::string("GetBackupPath: ") + backupCase.name);
				CHECK_EQUAL(run, writer.GetBackupPath(std::string(backupCase.targetPath), backupCase.kind), backupCase.backupPath);
			}

			// One folder twice: the player's folder is the likelier name for it
			run.BeginCase("GetBackupPath: both Plugins folders one folder");
			IniFileWriter const sameFolder{ std::string(BACKUP_STATE), std::string(BACKUP_USER), std::string(BACKUP_USER) };
			CHECK_EQUAL(run, sameFolder.GetBackupPath("C:\\Users\\J\\Documents\\SimCity 4\\Plugins\\SC4AutoSave.ini", BackupKind::Previous), "C:\\Users\\J\\Documents\\SimCity 4\\SC4OptionsAPI\\Backups\\User\\SC4AutoSave.previous.ini");

			// A Plugins folder the game did not give matches nothing, not even a bare name, whose
			// folder is the empty text
			run.BeginCase("GetBackupPath: unknown Plugins folders");
			IniFileWriter const unknownFolders{ std::string(BACKUP_STATE), std::string(), std::string() };
			CHECK_EQUAL(run, unknownFolders.GetBackupPath("SC4AutoSave.ini", BackupKind::Previous), "C:\\Users\\J\\Documents\\SimCity 4\\SC4OptionsAPI\\Backups\\Other\\e3b0c44298fc1c14\\SC4AutoSave.previous.ini");
		}

		/** Writing in place: backups, the journal, and each way it refuses. */
		void TestWriteInPlace(TestRun& run, TestFolder const& folder)
		{
			// The plugin's folders as the game gives them; the state folder is made by the first
			// write that needs it
			std::string const gameFolder = folder.Join("Game Plugins");
			std::string const userFolder = folder.Join("User Plugins");
			if (!CHECK(run, MakeFolder(gameFolder)) || !CHECK(run, MakeFolder(userFolder)))
			{
				return;
			}

			IniFileWriter writer{ folder.Join("State"), gameFolder, userFolder };
			std::string const journalPath = writer.GetJournalPath();

			run.BeginCase("WriteInPlace: written, backed up, the record gone");
			std::string const target = gameFolder + "\\SC4AutoSave.ini";
			std::string const originalPath = writer.GetBackupPath(target, BackupKind::Original);
			std::string const previousPath = writer.GetBackupPath(target, BackupKind::Previous);
			CHECK_EQUAL(run, previousPath, folder.Join("State\\Backups\\Game\\SC4AutoSave.previous.ini"));
			if (!CHECK(run, WriteTestFile(target, OLD_INI)))
			{
				return;
			}

			CheckWritten(run, writer.WriteInPlace(target, OLD_INI, NEW_INI), target);
			CHECK_EQUAL(run, ReadTestFile(target), NEW_INI);
			CHECK_EQUAL(run, ReadTestFile(originalPath), OLD_INI);
			CHECK_EQUAL(run, ReadTestFile(previousPath), OLD_INI);
			CHECK(run, !DoesPathExist(journalPath));
			CHECK_EQUAL(run, CountEntries(folder.Join("State\\Backups\\Game")), 2);
			CHECK_EQUAL(run, CountEntries(folder.Join("State")), 1);

			// .original is made once ever; .previous holds the bytes from before each write. The
			// record the write saved names the new bytes and .previous, read through a link that
			// outlives Writing.ini.
			run.BeginCase("WriteInPlace: a second write keeps .original and replaces .previous");
			std::string const watchPath = folder.Join("Watched Edit Record.ini");
			CHECK(run, WatchNextRecord(writer, watchPath));
			CheckWritten(run, writer.WriteInPlace(target, NEW_INI, NEWER_INI), target);
			CHECK_EQUAL(run, ReadTestFile(target), NEWER_INI);
			CHECK_EQUAL(run, ReadTestFile(originalPath), OLD_INI);
			CHECK_EQUAL(run, ReadTestFile(previousPath), NEW_INI);
			CHECK(run, !DoesPathExist(journalPath));
			CHECK_EQUAL(run, CountEntries(folder.Join("State")), 1);

			run.BeginCase("WriteInPlace: the record names the new bytes and .previous");
			CheckRecord(run, ReadTestFile(watchPath), JournalKind::Edit, target, NEWER_INI, previousPath);

			// Shorter bytes are cut off after, so nothing of the longer text stays
			run.BeginCase("WriteInPlace: shorter, empty and longer bytes");
			CheckWritten(run, writer.WriteInPlace(target, NEWER_INI, "a"), target);
			CHECK_EQUAL(run, ReadTestFile(target), "a");
			CheckWritten(run, writer.WriteInPlace(target, "a", ""), target);
			CHECK_EQUAL(run, ReadTestFile(target), "");
			CheckWritten(run, writer.WriteInPlace(target, "", ODD_BYTES), target);
			CHECK_EQUAL(run, ReadTestFile(target), ODD_BYTES);
			CHECK_EQUAL(run, ReadTestFile(originalPath), OLD_INI);
			CHECK_EQUAL(run, ReadTestFile(previousPath), "");

			// A reader that shares writing, as a mod reading its own file does, is no obstacle
			run.BeginCase("WriteInPlace: a reader sharing writes");
			{
				HeldFile const reader(OpenForLock(target));
				if (CHECK(run, reader.IsOpen()))
				{
					CheckWritten(run, writer.WriteInPlace(target, ODD_BYTES, OLD_INI), target);
					CHECK_EQUAL(run, ReadTestFile(target), OLD_INI);
				}
			}

			run.BeginCase("WriteInPlace: the player's folder backs up under User");
			std::string const userTarget = userFolder + "\\Pr\xC3\xB6" "be.ini";
			if (CHECK(run, WriteTestFile(userTarget, OLD_INI)))
			{
				CheckWritten(run, writer.WriteInPlace(userTarget, OLD_INI, NEW_INI), userTarget);
				CHECK_EQUAL(run, ReadTestFile(folder.Join("State\\Backups\\User\\Pr\xC3\xB6" "be.original.ini")), OLD_INI);
				CHECK_EQUAL(run, ReadTestFile(folder.Join("State\\Backups\\User\\Pr\xC3\xB6" "be.previous.ini")), OLD_INI);
			}

			// Each other folder has a backup folder of its own, so files of one name keep apart
			run.BeginCase("WriteInPlace: two files of one name in other folders keep their own backups");
			std::string const firstOther = folder.Join("Mod A\\Settings.ini");
			std::string const secondOther = folder.Join("Mod B\\Settings.ini");
			if (CHECK(run, MakeFolder(folder.Join("Mod A"))) && CHECK(run, MakeFolder(folder.Join("Mod B"))) && CHECK(run, WriteTestFile(firstOther, OLD_INI)) && CHECK(run, WriteTestFile(secondOther, NEWER_INI)))
			{
				CheckWritten(run, writer.WriteInPlace(firstOther, OLD_INI, NEW_INI), firstOther);
				CheckWritten(run, writer.WriteInPlace(secondOther, NEWER_INI, NEW_INI), secondOther);
				std::string const firstOriginal = writer.GetBackupPath(firstOther, BackupKind::Original);
				std::string const secondOriginal = writer.GetBackupPath(secondOther, BackupKind::Original);
				CHECK(run, firstOriginal != secondOriginal);
				CHECK(run, firstOriginal.starts_with(folder.Join("State\\Backups\\Other\\")));
				CHECK_EQUAL(run, ReadTestFile(firstOriginal), OLD_INI);
				CHECK_EQUAL(run, ReadTestFile(secondOriginal), NEWER_INI);
				CHECK_EQUAL(run, ReadTestFile(writer.GetBackupPath(firstOther, BackupKind::Previous)), OLD_INI);
				CHECK_EQUAL(run, ReadTestFile(writer.GetBackupPath(secondOther, BackupKind::Previous)), NEWER_INI);
			}

			// Someone wrote the file since it was read: nothing is touched, not even a backup
			run.BeginCase("WriteInPlace: changed meanwhile, another length");
			std::string const fresh = userFolder + "\\Fresh.ini";
			if (CHECK(run, WriteTestFile(fresh, NEW_INI)))
			{
				IniWriteReport const report = writer.WriteInPlace(fresh, OLD_INI, NEWER_INI);
				CHECK_EQUAL(run, report.outcome, IniWriteOutcome::ChangedMeanwhile);
				CHECK_EQUAL(run, report.reason, "the file changed meanwhile");
				CHECK_EQUAL(run, report.windowsError, 0);
				CHECK(run, report.areOldBytesBack);
				CHECK_EQUAL(run, ReadTestFile(fresh), NEW_INI);
				CHECK(run, !DoesPathExist(writer.GetBackupPath(fresh, BackupKind::Original)));
				CHECK(run, !DoesPathExist(writer.GetBackupPath(fresh, BackupKind::Previous)));
				CHECK(run, !DoesPathExist(journalPath));
			}

			run.BeginCase("WriteInPlace: changed meanwhile, the same length");
			std::string sameLength(NEW_INI);
			sameLength[sameLength.size() - 3] = '2';
			IniWriteReport report = writer.WriteInPlace(fresh, sameLength, NEWER_INI);
			CHECK_EQUAL(run, report.outcome, IniWriteOutcome::ChangedMeanwhile);
			CHECK_EQUAL(run, ReadTestFile(fresh), NEW_INI);
			CHECK(run, !DoesPathExist(writer.GetBackupPath(fresh, BackupKind::Previous)));

			// One record at a time: a record left by an earlier write waits for the next start,
			// and nothing is opened, backed up or recorded meanwhile
			run.BeginCase("WriteInPlace: an earlier write's record stops it");
			std::string reason;
			if (CHECK(run, PlantRecord(writer, JournalKind::Edit, target, NEW_INI, previousPath)))
			{
				std::string const recordBytes = ReadTestFile(journalPath);
				CheckUnfinished(run, writer.WriteInPlace(fresh, NEW_INI, NEWER_INI));
				CHECK_EQUAL(run, ReadTestFile(fresh), NEW_INI);
				CHECK(run, !DoesPathExist(writer.GetBackupPath(fresh, BackupKind::Original)));
				CHECK(run, !DoesPathExist(writer.GetBackupPath(fresh, BackupKind::Previous)));
				CHECK_EQUAL(run, ReadTestFile(journalPath), recordBytes);
				CHECK(run, DeleteOwnFile(journalPath, reason));
			}

			// Opening for writing fails before anything is read, backed up or recorded
			run.BeginCase("WriteInPlace: a read-only file is refused and left alone");
			std::string const readOnly = userFolder + "\\ReadOnly.ini";
			if (CHECK(run, WriteTestFile(readOnly, OLD_INI)) && CHECK(run, SetReadOnly(readOnly, true)))
			{
				report = writer.WriteInPlace(readOnly, OLD_INI, NEW_INI);
				CHECK_EQUAL(run, report.outcome, IniWriteOutcome::WriteFailed);
				CHECK_EQUAL(run, report.windowsError, ERROR_ACCESS_DENIED);
				CHECK_EQUAL(run, report.reason, "access denied (error 5)");
				CHECK(run, report.areOldBytesBack);
				CHECK_EQUAL(run, ReadTestFile(readOnly), OLD_INI);
				CHECK(run, !DoesPathExist(writer.GetBackupPath(readOnly, BackupKind::Original)));
				CHECK(run, !DoesPathExist(journalPath));
				CHECK(run, SetReadOnly(readOnly, false));
			}

			run.BeginCase("WriteInPlace: a missing file");
			report = writer.WriteInPlace(userFolder + "\\Missing.ini", OLD_INI, NEW_INI);
			CHECK_EQUAL(run, report.outcome, IniWriteOutcome::WriteFailed);
			CHECK_EQUAL(run, report.reason, "the file was not found (error 2)");
			CHECK(run, !DoesPathExist(userFolder + "\\Missing.ini"));

			// Another program reading without sharing writes keeps the file from being written
			run.BeginCase("WriteInPlace: held by a reader that does not share writes");
			{
				HeldFile const reader(CreateFileW(WidenUtf8(fresh).c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr));
				if (CHECK(run, reader.IsOpen()))
				{
					report = writer.WriteInPlace(fresh, NEW_INI, NEWER_INI);
					CHECK_EQUAL(run, report.outcome, IniWriteOutcome::WriteFailed);
					CHECK_EQUAL(run, report.reason, "the file is in use (error 32)");
					CHECK_EQUAL(run, ReadTestFile(fresh), NEW_INI);
				}
			}

			run.BeginCase("WriteInPlace: new bytes over 1 MiB are refused before anything is touched");
			report = writer.WriteInPlace(fresh, NEW_INI, std::string(MAXIMUM_INI_BYTES + 1, 'x'));
			CHECK_EQUAL(run, report.outcome, IniWriteOutcome::WriteFailed);
			CHECK_EQUAL(run, report.reason, "the new file would be over 1 MiB");
			CHECK_EQUAL(run, ReadTestFile(fresh), NEW_INI);
			CHECK(run, !DoesPathExist(writer.GetBackupPath(fresh, BackupKind::Previous)));

			// A file named Backups where the folder should be: no backup, no write (G13). The
			// error sits in the reason's brackets with a comma, never in brackets of its own.
			run.BeginCase("WriteInPlace: no backup, no write");
			std::string const blockedState = folder.Join("Blocked State");
			if (CHECK(run, MakeFolder(blockedState)) && CHECK(run, WriteTestFile(blockedState + "\\Backups", "")))
			{
				IniFileWriter blocked{ blockedState, gameFolder, userFolder };
				report = blocked.WriteInPlace(fresh, NEW_INI, NEWER_INI);
				CHECK_EQUAL(run, report.outcome, IniWriteOutcome::BackupFailed);
				CHECK(run, report.reason.starts_with("the backup could not be made ("));
				CheckNoNestedBrackets(run, report.reason);
				CHECK(run, report.windowsError != 0);
				CHECK(run, report.areOldBytesBack);
				CHECK_EQUAL(run, ReadTestFile(fresh), NEW_INI);
				CHECK(run, !DoesPathExist(blocked.GetJournalPath()));
			}

			// A folder where the record's temporary file goes: the backups are made, the file is
			// not touched
			run.BeginCase("WriteInPlace: no record, no write");
			std::string const unrecordedState = folder.Join("Unrecorded State");
			IniFileWriter unrecorded{ unrecordedState, gameFolder, userFolder };
			if (CHECK(run, MakeFolder(unrecordedState)) && CHECK(run, MakeFolder(MakeTemporaryPath(unrecorded.GetJournalPath()))))
			{
				report = unrecorded.WriteInPlace(fresh, NEW_INI, NEWER_INI);
				CHECK_EQUAL(run, report.outcome, IniWriteOutcome::JournalFailed);
				CHECK_EQUAL(run, report.reason, "the write could not be recorded (access denied, error 5)");
				CHECK_EQUAL(run, report.windowsError, ERROR_ACCESS_DENIED);
				CHECK(run, report.areOldBytesBack);
				CHECK_EQUAL(run, ReadTestFile(fresh), NEW_INI);
				CHECK_EQUAL(run, ReadTestFile(unrecorded.GetBackupPath(fresh, BackupKind::Previous)), NEW_INI);
				CHECK(run, !DoesPathExist(unrecorded.GetJournalPath()));
			}
		}

		/** Writing in place failing after the backups and the record were made. */
		void TestWriteInPlaceFailures(TestRun& run, TestFolder const& folder)
		{
			std::string const userFolder = folder.Join("User Plugins");
			IniFileWriter writer{ folder.Join("State"), folder.Join("Game Plugins"), userFolder };
			std::string const journalPath = writer.GetJournalPath();

			// A shared lock lets the writer open and read the file but fails its write. The old
			// bytes were never changed, the read that checks them works, so they count as back
			// and the record goes.
			run.BeginCase("WriteInPlace: a write that fails puts the old bytes back");
			std::string const locked = userFolder + "\\Locked.ini";
			if (CHECK(run, WriteTestFile(locked, OLD_INI)))
			{
				HeldFile const locker(OpenForLock(locked));
				OVERLAPPED range = {};
				if (CHECK(run, locker.IsOpen()) && CHECK(run, LockFirstByteShared(locker.Get(), range)))
				{
					IniWriteReport const report = writer.WriteInPlace(locked, OLD_INI, NEW_INI);
					CHECK_EQUAL(run, report.outcome, IniWriteOutcome::WriteFailed);
					CHECK_EQUAL(run, report.windowsError, ERROR_LOCK_VIOLATION);
					CHECK_EQUAL(run, report.reason, "part of the file is locked (error 33)");
					CHECK(run, report.areOldBytesBack);
					CHECK(run, !DoesPathExist(journalPath));
					CHECK_EQUAL(run, ReadTestFile(locked), OLD_INI);
					CHECK_EQUAL(run, ReadTestFile(writer.GetBackupPath(locked, BackupKind::Previous)), OLD_INI);
					UnlockFileEx(locker.Get(), 0, 1, 0, &range);
				}
			}

			// An exclusive lock taken after the writer read the file, at its first backup's
			// temporary file: the write and the put-back both fail, and the read that would
			// check the old bytes fails twice. Not knowing counts as not back, so the record the
			// write made stays, naming the new bytes and .previous, for the next start.
			run.BeginCase("WriteInPlace: old bytes that cannot be checked keep the record");
			std::string const raced = userFolder + "\\Raced.ini";
			std::string const racedOriginal = writer.GetBackupPath(raced, BackupKind::Original);
			std::string const racedPrevious = writer.GetBackupPath(raced, BackupKind::Previous);
			if (CHECK(run, WriteTestFile(raced, OLD_INI)))
			{
				// The lock is a few dozen bytes, so the size fits a DWORD
				LockAtPause pause;
				IniWriteReport report;
				if (CHECK(run, pause.Arm(MakeTemporaryPath(racedOriginal), raced, static_cast<DWORD>(OLD_INI.size()))))
				{
					report = writer.WriteInPlace(raced, OLD_INI, NEW_INI);
				}

				if (CHECK(run, pause.Finish()))
				{
					CHECK_EQUAL(run, report.outcome, IniWriteOutcome::WriteFailed);
					CHECK_EQUAL(run, report.windowsError, ERROR_LOCK_VIOLATION);
					CHECK(run, !report.areOldBytesBack);
					CheckRecord(run, ReadTestFile(journalPath), JournalKind::Edit, raced, NEW_INI, racedPrevious);
					CHECK_EQUAL(run, ReadTestFile(racedOriginal), OLD_INI);
					CHECK_EQUAL(run, ReadTestFile(racedPrevious), OLD_INI);
				}

				// Once the lock goes, the file holds its old bytes: recovery finds the backup's
				// bytes there already and writes nothing
				pause.Release();
				CHECK_EQUAL(run, ReadTestFile(raced), OLD_INI);
				run.BeginCase("WriteInPlace: the kept record stops the next write until it is repaired");
				CheckUnfinished(run, writer.WriteInPlace(raced, OLD_INI, NEWER_INI));
				CheckWritten(run, writer.RestorePrevious(raced, racedPrevious), raced);
				CHECK_EQUAL(run, ReadTestFile(raced), OLD_INI);
				CHECK(run, !DoesPathExist(folder.Join("State\\Backups\\User\\Raced.torn.ini")));
			}

			std::string reason;
			CHECK(run, DeleteOwnFile(journalPath, reason));
		}

		/** Creating a file that does not exist. */
		void TestCreate(TestRun& run, TestFolder const& folder)
		{
			std::string const userFolder = folder.Join("User Plugins");
			IniFileWriter writer{ folder.Join("State"), folder.Join("Game Plugins"), userFolder };
			std::string const journalPath = writer.GetJournalPath();

			// The record names the bytes and no backup, read through a link that outlives
			// Writing.ini
			run.BeginCase("Create: a new file, the record gone");
			std::string const created = userFolder + "\\Created.ini";
			std::string const watchPath = folder.Join("Watched Create Record.ini");
			CHECK(run, WatchNextRecord(writer, watchPath));
			CheckWritten(run, writer.Create(created, NEW_INI), created);
			CHECK_EQUAL(run, ReadTestFile(created), NEW_INI);
			CHECK(run, !DoesPathExist(journalPath));
			CHECK(run, !DoesPathExist(writer.GetBackupPath(created, BackupKind::Original)));
			CHECK(run, !DoesPathExist(writer.GetBackupPath(created, BackupKind::Previous)));

			run.BeginCase("Create: the record names the bytes and no backup");
			std::string const recordText = ReadTestFile(watchPath);
			CheckRecord(run, recordText, JournalKind::Create, created, NEW_INI, "");
			CHECK(run, recordText.find("Backup=") == std::string::npos);

			run.BeginCase("Create: an empty file");
			std::string const empty = userFolder + "\\Empty.ini";
			CheckWritten(run, writer.Create(empty, ""), empty);
			CHECK_EQUAL(run, ReadTestFile(empty), "");

			// CREATE_NEW never opens a file that is there, so the player's file is not touched
			run.BeginCase("Create: a file there already is left alone");
			IniWriteReport report = writer.Create(created, OLD_INI);
			CHECK_EQUAL(run, report.outcome, IniWriteOutcome::AlreadyExists);
			CHECK_EQUAL(run, report.windowsError, ERROR_FILE_EXISTS);
			CHECK_EQUAL(run, report.reason, "a file of that name exists (error 80)");
			CHECK(run, report.areOldBytesBack);
			CHECK_EQUAL(run, ReadTestFile(created), NEW_INI);
			CHECK(run, !DoesPathExist(journalPath));

			run.BeginCase("Create: a folder there already");
			std::string const folderTarget = userFolder + "\\Folder.ini";
			if (CHECK(run, MakeFolder(folderTarget)))
			{
				CHECK_EQUAL(run, writer.Create(folderTarget, OLD_INI).outcome, IniWriteOutcome::AlreadyExists);
			}

			// A file Windows will not say is there may be one, so nothing is recorded or made
			run.BeginCase("Create: a path that cannot be checked");
			std::string const hiddenFolder = folder.Join("Uncheckable Create");
			std::string const hiddenPath = folder.Join("Uncheckable Create\\Hidden.ini");
			if (CHECK(run, MakeUncheckableFile(hiddenFolder, hiddenPath)))
			{
				report = writer.Create(hiddenPath, NEW_INI);
				CHECK_EQUAL(run, report.outcome, IniWriteOutcome::WriteFailed);
				CHECK_EQUAL(run, report.reason, "whether a file is there could not be checked (access denied, error 5)");
				CHECK_EQUAL(run, report.windowsError, ERROR_ACCESS_DENIED);
				CHECK(run, !DoesPathExist(journalPath));
			}

			CHECK(run, RevealUncheckableFile(hiddenFolder, hiddenPath));
			CHECK_EQUAL(run, ReadTestFile(hiddenPath), OLD_INI);

			// Nothing was made, so the record goes with the failure
			run.BeginCase("Create: no folder for it");
			std::string const orphan = folder.Join("No Folder\\Orphan.ini");
			report = writer.Create(orphan, OLD_INI);
			CHECK_EQUAL(run, report.outcome, IniWriteOutcome::WriteFailed);
			CHECK_EQUAL(run, report.windowsError, ERROR_PATH_NOT_FOUND);
			CHECK(run, report.areOldBytesBack);
			CHECK(run, !DoesPathExist(orphan));
			CHECK(run, !DoesPathExist(journalPath));

			run.BeginCase("Create: bytes over 1 MiB are refused");
			std::string const huge = userFolder + "\\Huge.ini";
			report = writer.Create(huge, std::string(MAXIMUM_INI_BYTES + 1, 'x'));
			CHECK_EQUAL(run, report.outcome, IniWriteOutcome::WriteFailed);
			CHECK_EQUAL(run, report.reason, "the new file would be over 1 MiB");
			CHECK(run, !DoesPathExist(huge));

			// One record at a time, as for a write in place
			run.BeginCase("Create: an earlier write's record stops it");
			std::string const waiting = userFolder + "\\Waiting.ini";
			std::string reason;
			if (CHECK(run, PlantRecord(writer, JournalKind::Create, created, NEW_INI, "")))
			{
				std::string const recordBytes = ReadTestFile(journalPath);
				CheckUnfinished(run, writer.Create(waiting, NEW_INI));
				CHECK(run, !DoesPathExist(waiting));
				CHECK_EQUAL(run, ReadTestFile(journalPath), recordBytes);
				CHECK(run, DeleteOwnFile(journalPath, reason));
			}

			run.BeginCase("Create: no record, no file");
			std::string const unrecordedState = folder.Join("Unrecorded Create State");
			IniFileWriter unrecorded{ unrecordedState, folder.Join("Game Plugins"), userFolder };
			std::string const unmade = userFolder + "\\Unmade.ini";
			if (CHECK(run, MakeFolder(unrecordedState)) && CHECK(run, MakeFolder(MakeTemporaryPath(unrecorded.GetJournalPath()))))
			{
				report = unrecorded.Create(unmade, OLD_INI);
				CHECK_EQUAL(run, report.outcome, IniWriteOutcome::JournalFailed);
				CHECK_EQUAL(run, report.reason, "the write could not be recorded (access denied, error 5)");
				CHECK(run, !DoesPathExist(unmade));
			}
		}

		/** Writing a torn creation again, and putting a torn edit's backup back. */
		void TestRecoveryWrites(TestRun& run, TestFolder const& folder)
		{
			std::string const userFolder = folder.Join("User Plugins");
			IniFileWriter writer{ folder.Join("State"), folder.Join("Game Plugins"), userFolder };
			std::string const journalPath = writer.GetJournalPath();
			std::string reason;

			// The torn file holds only the start of the bytes meant for it, which nothing needs
			// back, so no copy of it is made
			run.BeginCase("RewriteCreation: written again, the record gone");
			std::string const torn = userFolder + "\\Torn.ini";
			if (CHECK(run, WriteTestFile(torn, CREATED_OFF.substr(0, 12))) && CHECK(run, PlantRecord(writer, JournalKind::Create, torn, CREATED_OFF, "")))
			{
				CheckWritten(run, writer.RewriteCreation(torn, CREATED_OFF), torn);
				CHECK_EQUAL(run, ReadTestFile(torn), CREATED_OFF);
				CHECK(run, !DoesPathExist(journalPath));
				CHECK(run, !DoesPathExist(writer.GetBackupPath(torn, BackupKind::Previous)));
				CHECK(run, !DoesPathExist(writer.GetBackupPath(torn, BackupKind::Original)));
				CHECK(run, !DoesPathExist(folder.Join("State\\Backups\\User\\Torn.torn.ini")));
			}

			// A file the player wrote there since the crash is copied aside before it goes
			run.BeginCase("RewriteCreation: a file the player wrote is copied aside first");
			std::string const fixed = userFolder + "\\Fixed.ini";
			if (CHECK(run, WriteTestFile(fixed, PLAYERS_FILE)) && CHECK(run, PlantRecord(writer, JournalKind::Create, fixed, CREATED_OFF, "")))
			{
				CheckWritten(run, writer.RewriteCreation(fixed, CREATED_OFF), fixed);
				CHECK_EQUAL(run, ReadTestFile(fixed), CREATED_OFF);
				CHECK_EQUAL(run, ReadTestFile(folder.Join("State\\Backups\\User\\Fixed.torn.ini")), PLAYERS_FILE);
				CHECK(run, !DoesPathExist(journalPath));
			}

			// Opening fails before anything is read, copied or recorded, so the record found at
			// the start stays as it was for the next start
			run.BeginCase("RewriteCreation: a read-only file keeps the record as it was");
			std::string const stuck = userFolder + "\\Stuck.ini";
			if (CHECK(run, WriteTestFile(stuck, "[Ad")) && CHECK(run, SetReadOnly(stuck, true)) && CHECK(run, PlantRecord(writer, JournalKind::Create, stuck, "older", "")))
			{
				IniWriteReport const report = writer.RewriteCreation(stuck, NEW_INI);
				CHECK_EQUAL(run, report.outcome, IniWriteOutcome::WriteFailed);
				CHECK_EQUAL(run, report.reason, "access denied (error 5)");
				CHECK(run, !report.areOldBytesBack);
				CHECK_EQUAL(run, ReadTestFile(stuck), "[Ad");
				CheckRecord(run, ReadTestFile(journalPath), JournalKind::Create, stuck, "older", "");
				CHECK(run, SetReadOnly(stuck, false));
			}

			// A write that fails after the record was replaced keeps the record of the new
			// bytes, and the file as it was, copied aside first
			run.BeginCase("RewriteCreation: a write that fails keeps a record of the new bytes");
			{
				HeldFile const locker(OpenForLock(stuck));
				OVERLAPPED range = {};
				if (CHECK(run, locker.IsOpen()) && CHECK(run, LockFirstByteShared(locker.Get(), range)))
				{
					IniWriteReport const report = writer.RewriteCreation(stuck, NEW_INI);
					CHECK_EQUAL(run, report.outcome, IniWriteOutcome::WriteFailed);
					CHECK_EQUAL(run, report.windowsError, ERROR_LOCK_VIOLATION);
					CHECK_EQUAL(run, report.reason, "part of the file is locked (error 33)");
					CHECK(run, !report.areOldBytesBack);
					CHECK_EQUAL(run, ReadTestFile(stuck), "[Ad");
					CHECK_EQUAL(run, ReadTestFile(folder.Join("State\\Backups\\User\\Stuck.torn.ini")), "[Ad");
					CheckRecord(run, ReadTestFile(journalPath), JournalKind::Create, stuck, NEW_INI, "");
					UnlockFileEx(locker.Get(), 0, 1, 0, &range);
				}
			}

			CHECK(run, DeleteOwnFile(journalPath, reason));

			// An edit's .previous goes back over the torn file, which is copied aside first; the
			// record is the caller's
			run.BeginCase("RestorePrevious: the backup put back, the record left");
			std::string const edited = userFolder + "\\Edited.ini";
			std::string const previousPath = writer.GetBackupPath(edited, BackupKind::Previous);
			std::string const tornBytes(TORN_INI);
			if (CHECK(run, WriteTestFile(edited, OLD_INI)) && CHECK_EQUAL(run, writer.WriteInPlace(edited, OLD_INI, NEW_INI).outcome, IniWriteOutcome::Written))
			{
				if (CHECK(run, WriteTestFile(edited, tornBytes)) && CHECK(run, PlantRecord(writer, JournalKind::Edit, edited, NEW_INI, previousPath)))
				{
					std::string const recordBytes = ReadTestFile(journalPath);
					CheckWritten(run, writer.RestorePrevious(edited, previousPath), edited);
					CHECK_EQUAL(run, ReadTestFile(edited), OLD_INI);
					CHECK_EQUAL(run, ReadTestFile(journalPath), recordBytes);
					CHECK_EQUAL(run, ReadTestFile(previousPath), OLD_INI);
					CHECK_EQUAL(run, ReadTestFile(folder.Join("State\\Backups\\User\\Edited.torn.ini")), tornBytes);
				}
			}

			CHECK(run, DeleteOwnFile(journalPath, reason));

			// The backup the record names is read, not one worked out again from this session's
			// folders: here both Plugins folders are the game's, which would send the target's
			// backups to Backups\Other
			run.BeginCase("RestorePrevious: the backup named, whatever this session's folders");
			IniFileWriter moved{ folder.Join("State"), folder.Join("Game Plugins"), folder.Join("Game Plugins") };
			CHECK(run, moved.GetBackupPath(edited, BackupKind::Previous) != previousPath);
			if (CHECK(run, WriteTestFile(edited, tornBytes)))
			{
				CheckWritten(run, moved.RestorePrevious(edited, previousPath), edited);
				CHECK_EQUAL(run, ReadTestFile(edited), OLD_INI);
			}

			// A target that holds the backup's bytes already is not written, nor copied aside
			run.BeginCase("RestorePrevious: the backup's bytes there already");
			std::string const settled = userFolder + "\\Settled.ini";
			std::string const settledBackup = folder.Join("Settled Backup.ini");
			if (CHECK(run, WriteTestFile(settled, OLD_INI)) && CHECK(run, WriteTestFile(settledBackup, OLD_INI)))
			{
				CheckWritten(run, writer.RestorePrevious(settled, settledBackup), settled);
				CHECK_EQUAL(run, ReadTestFile(settled), OLD_INI);
				CHECK(run, !DoesPathExist(folder.Join("State\\Backups\\User\\Settled.torn.ini")));
			}

			run.BeginCase("RestorePrevious: no backup");
			std::string const unbacked = userFolder + "\\Unbacked.ini";
			if (CHECK(run, WriteTestFile(unbacked, "torn")))
			{
				IniWriteReport const report = writer.RestorePrevious(unbacked, writer.GetBackupPath(unbacked, BackupKind::Previous));
				CHECK_EQUAL(run, report.outcome, IniWriteOutcome::WriteFailed);
				CHECK_EQUAL(run, report.reason, "the backup is missing");
				CHECK(run, !report.areOldBytesBack);
				CHECK_EQUAL(run, ReadTestFile(unbacked), "torn");
				CHECK(run, !DoesPathExist(folder.Join("State\\Backups\\User\\Unbacked.torn.ini")));
			}

			run.BeginCase("RestorePrevious: a read-only target");
			if (CHECK(run, WriteTestFile(edited, tornBytes)) && CHECK(run, SetReadOnly(edited, true)))
			{
				IniWriteReport const report = writer.RestorePrevious(edited, previousPath);
				CHECK_EQUAL(run, report.outcome, IniWriteOutcome::WriteFailed);
				CHECK_EQUAL(run, report.reason, "access denied (error 5)");
				CHECK(run, !report.areOldBytesBack);
				CHECK_EQUAL(run, ReadTestFile(edited), tornBytes);
				CHECK(run, SetReadOnly(edited, false));
			}

			// A write that fails after the copy leaves the target as it was and the record as
			// the caller had it
			run.BeginCase("RestorePrevious: a write that fails");
			if (CHECK(run, PlantRecord(writer, JournalKind::Edit, edited, NEW_INI, previousPath)))
			{
				std::string const recordBytes = ReadTestFile(journalPath);
				HeldFile const locker(OpenForLock(edited));
				OVERLAPPED range = {};
				if (CHECK(run, locker.IsOpen()) && CHECK(run, LockFirstByteShared(locker.Get(), range)))
				{
					IniWriteReport const report = writer.RestorePrevious(edited, previousPath);
					CHECK_EQUAL(run, report.outcome, IniWriteOutcome::WriteFailed);
					CHECK_EQUAL(run, report.windowsError, ERROR_LOCK_VIOLATION);
					CHECK(run, !report.areOldBytesBack);
					CHECK_EQUAL(run, ReadTestFile(edited), tornBytes);
					CHECK_EQUAL(run, ReadTestFile(journalPath), recordBytes);
					CHECK_EQUAL(run, ReadTestFile(folder.Join("State\\Backups\\User\\Edited.torn.ini")), tornBytes);
					UnlockFileEx(locker.Get(), 0, 1, 0, &range);
				}
			}

			CHECK(run, DeleteOwnFile(journalPath, reason));
		}
	}

	//// Public API

	void RunIniFilesTests(TestRun& run)
	{
		TestConversions(run);
		TestPathTexts(run);
		TestPathsAndErrors(run);
		TestBackupPaths(run);

		// The folder goes, with everything in it, when this function returns, whatever the
		// checks found
		run.BeginCase("IniFiles: a fresh folder under the temp folder");
		TestFolder const folder("IniFiles");
		if (!CHECK(run, folder.IsReady()))
		{
			return;
		}

		TestReadWholeFile(run, folder);
		TestOwnFiles(run, folder);
		TestLeftoverTemporaryFiles(run, folder);
		TestWriteInPlace(run, folder);
		TestWriteInPlaceFailures(run, folder);
		TestCreate(run, folder);
		TestRecoveryWrites(run, folder);
	}
}
