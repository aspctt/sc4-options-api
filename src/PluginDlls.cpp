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

// MinGW's headers hide Vista's calls, GetFinalPathNameByHandleW and CompareStringOrdinal among
// them, unless told the oldest Windows is Vista or later, and some of its builds default to XP.
// MSVC's SDK headers default to the newest version, so only MinGW is told, and only when the
// build said nothing, as in WindowsText.cpp. It must come before the first header, which fixes
// the default otherwise.
#if defined(__MINGW32__) && !defined(_WIN32_WINNT)
#define _WIN32_WINNT 0x0600
#endif

#include "PluginDlls.h"
#include "Logger.h"
#include "ModSwitches.h"
#include "PluginNames.h"
#include "WindowsText.h"

#include <cIGZApp.h>
#include <cIGZCOM.h>
#include <cIGZCOMLibrary.h>
#include <cIGZFrameWork.h>
#include <cISC4App.h>
#include <cRZAutoRefCount.h>
#include <cRZBaseString.h>
#include <cRZCOMDllDirector.h>

#include <windows.h>
#include <winver.h>

#include <algorithm>
#include <utility>
#include <wchar.h>

namespace optionsapi
{
	//// Types

	namespace
	{
		/**
		 * A file or folder handle from CreateFileW, closed when it goes out of scope, so every
		 * early return closes it too.
		 */
		class FileHandle
		{
		public:
			explicit FileHandle(HANDLE handle) : handle(handle)
			{
			}

			~FileHandle(void)
			{
				if (IsValid())
				{
					CloseHandle(handle);
				}
			}

			FileHandle(FileHandle const&) = delete;
			FileHandle& operator=(FileHandle const&) = delete;

			bool IsValid(void) const
			{
				return handle != INVALID_HANDLE_VALUE && handle != nullptr;
			}

			HANDLE Get(void) const
			{
				return handle;
			}

		private:
			HANDLE handle;
		};

		/**
		 * A search from FindFirstFileExW, closed with FindClose when it goes out of scope. A
		 * search handle is not a file handle: CloseHandle would leak it.
		 */
		class FindHandle
		{
		public:
			explicit FindHandle(HANDLE handle) : handle(handle)
			{
			}

			~FindHandle(void)
			{
				if (IsValid())
				{
					FindClose(handle);
				}
			}

			FindHandle(FindHandle const&) = delete;
			FindHandle& operator=(FindHandle const&) = delete;

			bool IsValid(void) const
			{
				return handle != INVALID_HANDLE_VALUE;
			}

			HANDLE Get(void) const
			{
				return handle;
			}

		private:
			HANDLE handle;
		};

		// One entry of a version resource's translation table: the language and code page
		// its strings are kept under
		struct VersionTranslation
		{
			WORD language;
			WORD codePage;
		};

		// A file as its volume knows it, whatever path names it: the volume's serial number and
		// the file's index on it (GetFileInformationByHandle). Two hard links to one file, or
		// one file named with '/' and doubled separators, give the same identity.
		struct FileIdentity
		{
			DWORD volumeSerialNumber = 0;
			DWORD fileIndexHigh = 0;
			DWORD fileIndexLow = 0;
		};

		// SC4 Options API's own DLL, found once per scan: its path as Windows loaded it, and
		// its identity when the file could be opened
		struct OwnDll
		{
			std::string path;
			bool hasIdentity = false;
			FileIdentity identity;
		};
	}

	//// Constants

	namespace
	{
		// The plugin's own folder inside the user folder, which holds the queue, the journal and
		// the backups (6.2 rule 10, 6.3): beside the player's Plugins folder rather than in it,
		// so no watcher of the game sees what is written there
		constexpr char const* STATE_FOLDER_NAME = "SC4OptionsAPI";

		// What the game's loader lists in each folder (0xB07EDC). FindFirstFileExW also matches
		// 8.3 short names, so each long name is checked again (HasDllExtension).
		constexpr wchar_t const* DLL_PATTERN = L"\\*.dll";

		// The room the version resource's string key takes, with its terminating NUL:
		// "\StringFileInfo\" (16), eight hexadecimal digits, "\OriginalFilename" (17)
		constexpr size_t VERSION_KEY_CAPACITY = 64;

		// The longest path Windows' wide calls take, in characters with the terminating NUL
		constexpr size_t LONGEST_PATH_CAPACITY = 32768;
	}

	//// Private Functions

	namespace
	{
		/**
		 * A text the game hands out, as the bytes it holds. The game keeps paths in UTF-8 on NT
		 * (GameTextToUtf8 reads them), so this is no text yet, only its bytes.
		 */
		std::string_view BytesOf(cRZBaseString const& text)
		{
			return std::string_view(text.ToChar(), text.Strlen());
		}

		/** The full path Windows resolves an open file or folder to, or empty when it cannot say. */
		std::wstring ReadFinalPath(HANDLE handle)
		{
			// Most paths fit MAX_PATH. A longer one, which a link can lead to, gets the room the
			// first call asks for: the length with its terminating NUL, where a success counts
			// the characters without it, so a result as large as the buffer means "too small".
			std::wstring path(MAX_PATH, L'\0');

			// The buffer's size fits a DWORD, as it is at most what Windows asked for
			DWORD length = GetFinalPathNameByHandleW(handle, path.data(), static_cast<DWORD>(path.size()), FILE_NAME_NORMALIZED | VOLUME_NAME_DOS);
			if (length >= path.size())
			{
				path.assign(length, L'\0');
				length = GetFinalPathNameByHandleW(handle, path.data(), static_cast<DWORD>(path.size()), FILE_NAME_NORMALIZED | VOLUME_NAME_DOS);
			}

			if (length == 0 || length >= path.size())
			{
				return std::wstring();
			}

			path.resize(length);
			return path;
		}

		/** A folder's full path as Windows resolves it, through links, or empty when it cannot be opened. */
		std::wstring ResolveFolder(std::string const& folder)
		{
			// A folder opens only with FILE_FLAG_BACKUP_SEMANTICS. Reading its attributes is all
			// GetFinalPathNameByHandleW needs, and sharing everything keeps it from getting in
			// the way of the game or a mod working in the folder.
			std::wstring const widePath = WidenUtf8(folder);
			FileHandle const handle(CreateFileW(widePath.c_str(), FILE_READ_ATTRIBUTES, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS, nullptr));
			if (!handle.IsValid())
			{
				return std::wstring();
			}

			return ReadFinalPath(handle.Get());
		}

		/**
		 * Whether both Plugins folders are one (G12): the same folder as Windows resolves each,
		 * which also sees through a link from one to the other. When either cannot be opened,
		 * as a missing user Plugins folder cannot, their texts decide.
		 */
		bool AreSameFolder(std::string const& firstFolder, std::string const& secondFolder)
		{
			std::wstring const firstFinal = ResolveFolder(firstFolder);
			std::wstring const secondFinal = ResolveFolder(secondFolder);
			if (firstFinal.empty() || secondFinal.empty())
			{
				return IsSamePathText(firstFolder, secondFolder);
			}

			return IsSamePathText(NarrowToUtf8(firstFinal), NarrowToUtf8(secondFinal));
		}

		/** Reads which file a path names, as its volume knows it; false when it cannot be opened. */
		bool ReadFileIdentity(std::string const& path, FileIdentity& outIdentity)
		{
			// Reading attributes is all GetFileInformationByHandle needs. Sharing everything
			// opens a DLL the game holds loaded, and keeps out of the way of a mod or an
			// installer working on the file meanwhile.
			std::wstring const widePath = WidenUtf8(path);
			FileHandle const handle(CreateFileW(widePath.c_str(), FILE_READ_ATTRIBUTES, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr));
			if (!handle.IsValid())
			{
				return false;
			}

			BY_HANDLE_FILE_INFORMATION information{};
			if (!GetFileInformationByHandle(handle.Get(), &information))
			{
				return false;
			}

			outIdentity.volumeSerialNumber = information.dwVolumeSerialNumber;
			outIdentity.fileIndexHigh = information.nFileIndexHigh;
			outIdentity.fileIndexLow = information.nFileIndexLow;
			return true;
		}

		/** Whether two identities are one file. */
		bool IsSameFile(FileIdentity const& first, FileIdentity const& second)
		{
			return first.volumeSerialNumber == second.volumeSerialNumber && first.fileIndexHigh == second.fileIndexHigh && first.fileIndexLow == second.fileIndexLow;
		}

		/** SC4 Options API's own DLL, with its identity when its file can be opened. */
		OwnDll FindOwnDll(void)
		{
			OwnDll ownDll;
			ownDll.path = FindOwnDllPath();
			ownDll.hasIdentity = !ownDll.path.empty() && ReadFileIdentity(ownDll.path, ownDll.identity);
			if (!ownDll.hasIdentity)
			{
				LogDebug("SC4 Options API's own DLL (\"%s\") could not be opened, so the scan leaves it out by its path alone.", ownDll.path.c_str());
			}

			return ownDll;
		}

		/**
		 * Whether this process holds a DLL now, by its path. The game frees a DLL whose load
		 * failed, but keeps one that loaded without a GZCOM director (seen in game: the probe
		 * without one was detached only as the process ended), and such a DLL runs from its
		 * DllMain, as SC4Fix does. The reference count is left alone, as nothing is kept.
		 */
		bool IsHeldByProcess(std::string const& dllPath)
		{
			HMODULE module = nullptr;
			return GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT, WidenUtf8(dllPath).c_str(), &module) != FALSE && module != nullptr;
		}

		/**
		 * Whether a DLL the scan found is SC4 Options API's own. By identity, which no
		 * spelling of a path changes: the game keeps -UserDir as typed, a doubled separator or
		 * a '/' after the root included, and builds each DLL's path from that text, while
		 * Windows names the module it loaded in its own form. The path texts decide only when
		 * either file cannot be opened.
		 */
		bool IsOwnDll(std::string const& dllPath, OwnDll const& ownDll)
		{
			FileIdentity identity;
			if (ownDll.hasIdentity && ReadFileIdentity(dllPath, identity))
			{
				return IsSameFile(identity, ownDll.identity);
			}

			return !ownDll.path.empty() && IsSamePathText(dllPath, ownDll.path);
		}

		/**
		 * Reads a DLL's version resource into it: the numeric FILEVERSION, and the
		 * OriginalFilename of its first translation. NAM, SC4SIM, the memo.* DLLs and DoE have
		 * none (6.5), which leaves hasVersion false.
		 */
		void ReadVersionResource(std::wstring const& path, PluginDll& outDll)
		{
			// Read the whole resource, as Windows documents it
			DWORD unused = 0;
			DWORD const size = GetFileVersionInfoSizeW(path.c_str(), &unused);
			if (size == 0)
			{
				return;
			}

			std::vector<uint8_t> versionData(size);
			if (!GetFileVersionInfoW(path.c_str(), 0, size, versionData.data()))
			{
				return;
			}

			// The numbers are in the fixed part at the root. VerQueryValueW hands out a pointer
			// into the data as a void pointer, which points at a VS_FIXEDFILEINFO for "\". Its
			// signature tells a real one from a resource whose fixed part is missing or damaged.
			VS_FIXEDFILEINFO* fixedInformation = nullptr;
			UINT fixedSize = 0;
			if (VerQueryValueW(versionData.data(), L"\\", reinterpret_cast<LPVOID*>(&fixedInformation), &fixedSize) && fixedInformation != nullptr && fixedSize >= sizeof(VS_FIXEDFILEINFO) && fixedInformation->dwSignature == VS_FFI_SIGNATURE)
			{
				outDll.hasVersion = true;
				outDll.version[0] = HIWORD(fixedInformation->dwFileVersionMS);
				outDll.version[1] = LOWORD(fixedInformation->dwFileVersionMS);
				outDll.version[2] = HIWORD(fixedInformation->dwFileVersionLS);
				outDll.version[3] = LOWORD(fixedInformation->dwFileVersionLS);
			}

			// The strings are kept under each language and code page the translation table
			// lists, and the first is the one Explorer shows. Here the pointer is to that table.
			VersionTranslation* translations = nullptr;
			UINT translationsSize = 0;
			if (!VerQueryValueW(versionData.data(), L"\\VarFileInfo\\Translation", reinterpret_cast<LPVOID*>(&translations), &translationsSize) || translations == nullptr || translationsSize < sizeof(VersionTranslation))
			{
				return;
			}

			// The key takes the language and code page as four hexadecimal digits each
			wchar_t key[VERSION_KEY_CAPACITY] = {};
			swprintf(key, VERSION_KEY_CAPACITY, L"\\StringFileInfo\\%04x%04x\\OriginalFilename", translations[0].language, translations[0].codePage);

			// Here the pointer is to the value's characters, and the length counts them with
			// their terminating NUL, which a damaged resource may leave out: the text is cut at
			// the first NUL within that length
			wchar_t* fileName = nullptr;
			UINT fileNameLength = 0;
			if (!VerQueryValueW(versionData.data(), key, reinterpret_cast<LPVOID*>(&fileName), &fileNameLength) || fileName == nullptr)
			{
				return;
			}

			std::wstring_view value(fileName, fileNameLength);
			value = value.substr(0, value.find(L'\0'));
			outDll.originalFileName = NarrowToUtf8(value);
		}

		/**
		 * Adds every *.dll at the top of one folder, as the game's loader lists it (0x451260),
		 * SC4 Options API's own DLL left out.
		 */
		void ScanFolder(std::string const& folder, PluginFolder whichFolder, OwnDll const& ownDll, ComLibraryList const& libraries, std::vector<PluginDll>& outDlls)
		{
			// List the folder. The error is read before anything else can change it.
			std::wstring const pattern = WidenUtf8(folder) + DLL_PATTERN;
			WIN32_FIND_DATAW found{};
			FindHandle const search(FindFirstFileExW(pattern.c_str(), FindExInfoBasic, &found, FindExSearchNameMatch, nullptr, 0));
			if (!search.IsValid())
			{
				// No DLL, or no folder: the player's Plugins folder need not exist
				DWORD const error = GetLastError();
				if (error == ERROR_FILE_NOT_FOUND || error == ERROR_PATH_NOT_FOUND)
				{
					LogDebug("No DLLs in %s.", folder.c_str());
					return;
				}

				LogWarn("The DLLs in %s could not be listed: %s.", folder.c_str(), DescribeWindowsError(error).c_str());
				return;
			}

			do
			{
				// Files only, and only those whose long name ends in .dll
				std::string fileName = NarrowToUtf8(found.cFileName);
				if ((found.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0 || !HasDllExtension(fileName))
				{
					continue;
				}

				// The path is built from the folder text and the name, as the game builds the
				// path it loads and lists (both UTF-8), so the two compare as text
				PluginDll dll;
				dll.fileName = std::move(fileName);
				dll.path = folder + "\\" + dll.fileName;
				if (IsOwnDll(dll.path, ownDll))
				{
					continue;
				}

				dll.loaderIniPath = LoaderIniPathOf(dll.path);
				dll.pacnewIniPath = PacnewPathOf(dll.loaderIniPath);
				dll.displayName = DisplayNameOf(dll.fileName);
				dll.folder = whichFolder;
				ReadVersionResource(WidenUtf8(dll.path), dll);
				dll.isOptionsApiCopy = IsNamedAsOptionsApi(dll);
				dll.isListed = libraries.IsListed(dll.path);
				dll.isLoaded = libraries.IsLoaded(dll.path) || (dll.isListed && IsHeldByProcess(dll.path));
				outDlls.push_back(std::move(dll));
			}
			while (FindNextFileW(search.Get(), &found));
		}
	}

	//// Public API

	ComLibraryList::ComLibraryList(cIGZCOM& com)
	{
		// Ask how many libraries there are, with no array to fill
		//
		// This is the game's array version (0x87B6C4) at slot 0x34, where its own folder loader
		// calls it (0x4513DE), because MSVC orders the two EnumerateLibraries overloads in
		// reverse in the table, as GraphicsOptionsGuard.cpp reads it. GCC lays them out in the
		// header's order and would call the other one, which with no function to call returns
		// at once: a MinGW build sees no library, which is fine for a build that is only
		// checked, never shipped.
		cIGZCOMLibrary** const noLibraries = nullptr;
		uint32_t count = 0;
		com.EnumerateLibraries(noLibraries, count);
		if (count == 0)
		{
			LogDebug("The game's COM lists no libraries.");
			return;
		}

		// Then fill one entry per library. The game fills no more than the count it is given
		// and sets it to how many it filled (0x87B6C4), so a library added meanwhile on the
		// watcher's thread cannot overrun the array. Each comes with a reference added, which
		// goes once its path is read.
		std::vector<cIGZCOMLibrary*> found(count, nullptr);
		uint32_t filled = count;
		com.EnumerateLibraries(found.data(), filled);

		size_t const filledCount = std::min<size_t>(filled, found.size());
		libraries.reserve(filledCount);
		for (size_t index = 0; index < filledCount; ++index)
		{
			cIGZCOMLibrary* const library = found[index];
			if (library == nullptr)
			{
				continue;
			}

			// The game keeps each path in UTF-8, as it listed and loaded it: its folder listing
			// turns each name it finds into UTF-8 (0x91B0A1), and its loader turns the path
			// into UTF-16 before loading it (0x87BA7E). Read as ANSI, any name outside ASCII
			// would never match the scan's path. A file that did not load has no module.
			cRZBaseString path;
			library->GetPath(path);
			Library entry;
			entry.path = GameTextToUtf8(BytesOf(path));
			entry.hasModule = library->GetHandle() != 0;
			library->Release();

			LogDebug("The game's COM lists %s%s.", entry.path.c_str(), entry.hasModule ? ", loaded" : ", without a module");
			libraries.push_back(std::move(entry));
		}
	}

	bool ComLibraryList::IsListed(std::string_view dllPath) const
	{
		for (Library const& library : libraries)
		{
			if (IsSamePathText(library.path, dllPath))
			{
				return true;
			}
		}

		return false;
	}

	bool ComLibraryList::IsLoaded(std::string_view dllPath) const
	{
		for (Library const& library : libraries)
		{
			if (library.hasModule && IsSamePathText(library.path, dllPath))
			{
				return true;
			}
		}

		return false;
	}

	bool FindPluginFolders(PluginFolders& outFolders)
	{
		// Reach the game's own interface through the framework's application object, as
		// PreferencesFile.cpp does
		cIGZFrameWork* const framework = RZGetFrameWork();
		cIGZApp* const application = (framework != nullptr) ? framework->Application() : nullptr;
		cRZAutoRefCount<cISC4App> sc4Application;
		if (application == nullptr || !application->QueryInterface(GZIID_cISC4App, sc4Application.AsPPVoid()))
		{
			LogDebug("The game's app is not up, so the Plugins folders are not known yet.");
			return false;
		}

		// The game's Plugins folder (slot 0xDC), the player's (0xEC) and the user folder
		// (0xE8), which follows -UserDir. The player's is built from the user folder the first
		// time it is asked for (0x449EA0), and the game reads -UserDir before it loads any
		// plugin (0x45265A), so it is right from our OnStart on.
		//
		// What the getters return is not read. Each ends by jumping to the FromChar of the
		// string it was handed (0x449E20, 0x449E80 and 0x449EA0 end in "jmp [vtable+10h]"), so
		// its bool is whatever that call leaves in AL. The vendored cRZBaseString::FromChar
		// returns nothing, and in a Release build leaves an address on this function's stack
		// there, whose low byte reads as false for some stack layouts: then Mod Options would
		// fail on every start of that setup, as the exe's stack is not randomised. The texts
		// decide instead.
		cRZBaseString gameFolderText;
		cRZBaseString userFolderText;
		cRZBaseString userDataFolderText;
		sc4Application->GetPluginDirectory(gameFolderText);
		sc4Application->GetUserPluginDirectory(userFolderText);
		sc4Application->GetUserDataDirectory(userDataFolderText);

		// Each text is UTF-8, as the game keeps its paths (ToFolderPath)
		PluginFolders folders;
		folders.game = ToFolderPath(BytesOf(gameFolderText));
		folders.user = ToFolderPath(BytesOf(userFolderText));
		std::string const userDataFolder = ToFolderPath(BytesOf(userDataFolderText));
		if (folders.game.empty() || folders.user.empty() || userDataFolder.empty())
		{
			LogDebug("The game named no Plugins folder (\"%s\"), no user Plugins folder (\"%s\") or no user folder (\"%s\").", folders.game.c_str(), folders.user.c_str(), userDataFolder.c_str());
			return false;
		}

		folders.state = userDataFolder + "\\" + STATE_FOLDER_NAME;
		folders.isSameFolder = AreSameFolder(folders.game, folders.user);
		outFolders = std::move(folders);
		return true;
	}

	std::vector<PluginDll> ScanPluginDlls(PluginFolders const& folders, ComLibraryList const& libraries)
	{
		// One folder that both names lead to is read once (G12). The game lists it twice, but
		// its second pass finds every path loaded already.
		OwnDll const ownDll = FindOwnDll();
		std::vector<PluginDll> dlls;
		ScanFolder(folders.game, PluginFolder::Game, ownDll, libraries, dlls);
		if (!folders.isSameFolder)
		{
			ScanFolder(folders.user, PluginFolder::User, ownDll, libraries, dlls);
		}

		MarkInBothFolders(dlls);
		std::sort(dlls.begin(), dlls.end(), IsListedBefore);
		LogDebug("Found %zu DLLs in the Plugins folders.", dlls.size());
		return dlls;
	}

	std::string FindOwnDllPath(void)
	{
		// Find this DLL from an address inside it, as Logger.cpp does. The lookup takes any
		// address in the module as a string pointer, so this function's address stands in
		// for one; it is only compared with the module's range, never read as text. The DLL
		// stays loaded until the game exits, so its reference count is left alone.
		HMODULE module = nullptr;
		DWORD const flags = GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT;
		if (!GetModuleHandleExW(flags, reinterpret_cast<LPCWSTR>(&FindOwnDllPath), &module))
		{
			return std::string();
		}

		// Most paths fit MAX_PATH. One that does not is cut to fill the buffer whole, and a
		// cut path could name another file, so a result as long as the buffer gets one more
		// try with room for the longest path Windows takes. Both sizes fit a DWORD.
		std::wstring path(MAX_PATH, L'\0');
		DWORD length = GetModuleFileNameW(module, path.data(), static_cast<DWORD>(path.size()));
		if (length >= path.size())
		{
			path.assign(LONGEST_PATH_CAPACITY, L'\0');
			length = GetModuleFileNameW(module, path.data(), static_cast<DWORD>(path.size()));
		}

		if (length == 0 || length >= path.size())
		{
			return std::string();
		}

		path.resize(length);
		return NarrowToUtf8(path);
	}
}
