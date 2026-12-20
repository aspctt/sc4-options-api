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

#include "ModOptionsSession.h"
#include "IniDocument.h"
#include "Logger.h"
#include "ModOptionsPage.h"
#include "ModRegistry.h"
#include "WindowsText.h"

#include <windows.h>

#include <utility>
#include <vector>

namespace optionsapi
{
	//// Types

	namespace
	{
		/**
		 * The library list the close hands the queue. At PostAppShutdown the game has stopped
		 * both watchers, so every item is written whatever the COM says (6.3), and the queue
		 * never asks; it lists nothing.
		 */
		class NoLibraries final : public LibraryList
		{
		public:
			bool IsListed(std::string_view) const override
			{
				return false;
			}
		};
	}

	//// Constants

	namespace
	{
		// The folders the writer holds until the session knows its own: '<' and '>' are not
		// allowed in a Windows name, so every path built on it fails to open or create. With
		// an empty folder instead, a write asked for too early would land at the root of the
		// current drive ("\Writing.ini").
		constexpr char const* NO_FOLDER = "<no folder>";

		// The start of the named object the first copy of SC4 Options API in a process makes,
		// followed by the process id. Local, as only this process needs to see it.
		constexpr wchar_t const* SESSION_OBJECT_PREFIX = L"Local\\SC4OptionsAPI.ModOptions.";
	}

	//// State

	namespace
	{
		// Each step runs once per session, as the game runs one
		bool wasStartTried = false;
		bool isStarted = false;
		bool wereStartingPluginsRecorded = false;
		bool isFinished = false;

		// The thread OnStart ran on, the game's main thread (gzcom-services.md 2.1)
		DWORD mainThreadId = 0;

		// The named object that keeps a second copy of SC4 Options API from running Mod
		// Options in this process. Held open until the process ends, as the name lives only
		// while a handle to it is open.
		HANDLE sessionObject = nullptr;

		PluginFolders folders;

		// The writer takes the real folders when the session starts. The store keeps a
		// reference to it, so it is assigned in place rather than made anew.
		IniFileWriter writer(NO_FOLDER, NO_FOLDER, NO_FOLDER);
		QueueStore store(writer);

		QueueReport startReport;
		std::vector<StartingPlugin> startingPlugins;
	}

	//// Private Functions

	namespace
	{
		/**
		 * Whether the caller runs on the game's main thread, where OnStart ran. Not asked yet:
		 * plan step 8's API refuses calls from other threads with it (3.4).
		 */
		[[maybe_unused]] bool IsOnMainThread(void)
		{
			return mainThreadId != 0 && GetCurrentThreadId() == mainThreadId;
		}

		/** Logs what applying the queue at the start did, as one line. */
		void LogStartSummary(QueueReport const& report)
		{
			// "Applied 3 changes from the last session at the start; 1 waits for the game to
			// close." Drops, restores and problems have their own lines from the queue.
			std::string summary = "Applied " + DescribeChangeCount(report.savedChanges) + " from the last session at the start";
			if (report.failedChanges > 0)
			{
				// An unfinished save holds every write back until the next start, the close's too
				char const* const nextTry = report.isWaitingForRepair ? " tried again at the next start" : " tried again when the game closes";
				summary += "; " + std::to_string(report.failedChanges) + " could not be saved and " + ((report.failedChanges == 1) ? "is" : "are") + nextTry;
			}

			if (report.heldChanges > 0)
			{
				summary += "; " + std::to_string(report.heldChanges) + " " + ((report.heldChanges == 1) ? "waits" : "wait") + " for the game to close";
			}

			LogInfo("%s.", summary.c_str());
		}

		/** Logs what applying the queue as the game closed did, as one line. */
		void LogCloseSummary(QueueReport const& report)
		{
			// A failed item stays queued, so the next start tries it again (6.3)
			std::string summary = "Applied " + DescribeChangeCount(report.savedChanges) + " as the game closed";
			if (report.failedChanges > 0)
			{
				summary += "; " + std::to_string(report.failedChanges) + " could not be saved and " + ((report.failedChanges == 1) ? "is" : "are") + " tried again at the next start";
			}

			LogInfo("%s.", summary.c_str());
		}

		/**
		 * Makes this process's Mod Options object, which only the first copy of SC4 Options API
		 * to start gets. Two copies, one in each Plugins folder, both load and both start: each
		 * would hold its own queue of the same Pending.ini, so one could write an item at the
		 * close that the other's window had just dropped. False for a later copy, which then
		 * leaves Mod Options to the first.
		 */
		bool ClaimModOptions(void)
		{
			// The error is read at once: CreateMutexW sets ERROR_ALREADY_EXISTS on success too,
			// when it opened the object another copy made
			std::wstring const name = SESSION_OBJECT_PREFIX + std::to_wstring(GetCurrentProcessId());
			HANDLE const object = CreateMutexW(nullptr, FALSE, name.c_str());
			DWORD const error = GetLastError();
			if (object == nullptr)
			{
				// Without the object nothing tells copies apart, and one copy is by far the
				// likelier, so this one goes on
				LogWarn("Mod Options could not check for another copy of SC4 Options API in the game, so this one runs it: %s.", DescribeWindowsError(error).c_str());
				return true;
			}

			if (error == ERROR_ALREADY_EXISTS)
			{
				CloseHandle(object);
				LogWarn("Another copy of SC4 Options API runs Mod Options in this game, so the copy at %s leaves it alone. Keep one: two copies change the same settings.", FindOwnDllPath().c_str());
				return false;
			}

			sessionObject = object;
			return true;
		}
	}

	//// Public API

	void StartModOptionsSession(cIGZCOM& com)
	{
		if (wasStartTried)
		{
			return;
		}

		wasStartTried = true;

		// OnStart runs on the game's main thread, inside its loader, so this is the thread
		// every later call is checked against
		mainThreadId = GetCurrentThreadId();

		// One copy per process runs Mod Options, the first to start
		if (!ClaimModOptions())
		{
			return;
		}

		// Find the folders. Without them nothing can be read or written, and the window says so.
		PluginFolders found;
		if (!FindPluginFolders(found))
		{
			LogWarn("Mod Options could not find the Plugins folders or the user folder, so it cannot switch mods or save changes this session.");
			return;
		}

		folders = std::move(found);
		LogDebug("The game's Plugins folder is %s and yours is %s%s. SC4 Options API keeps its own files in %s.", folders.game.c_str(), folders.user.c_str(), folders.isSameFolder ? ", the same folder" : "", folders.state.c_str());

		// One folder that both names lead to is passed twice, as the writer asks: the DLL list
		// then reads it under the game's name only, so every path in it compares as that one
		writer = IniFileWriter(folders.state, folders.game, folders.isSameFolder ? folders.game : folders.user);
		isStarted = true;

		// A temporary file a crash left between writing one of the plugin's own files and
		// moving it into place holds nothing the next write needs (6.3, the queue)
		RemoveLeftoverTemporaryFiles(folders.state);

		// What the last close found that the player must still hear (dropped items, the
		// VirtualStore, problems), which only the start's page can tell them (8)
		store.TakeCloseReport(startReport);

		// Read the queue the last session left, then finish or undo a write it left half
		// done, which for a creation needs the queue's item. A queue that is not one of ours is
		// set aside, and one that cannot be read now is kept for the next start with the store
		// read-only; either leaves the queue empty, and the report says why.
		store.Load(startReport);
		store.RecoverTornWrite(startReport);
		if (store.GetQueue().IsEmpty())
		{
			return;
		}

		// The last session ended with changes still queued, so it crashed or was killed before
		// its close. This runs inside the game's loader, before PreAppInit starts the folder
		// watchers, so the queue may be written now (6.3, after a crash), all but an
		// Enabled=true for a DLL the loader may have passed already, which waits for the close.
		ComLibraryList const libraries(com);
		store.Apply(QueueMoment::Start, libraries, startReport);
		LogStartSummary(startReport);
	}

	void RecordStartingPlugins(cIGZCOM& com)
	{
		if (!isStarted || wereStartingPluginsRecorded)
		{
			return;
		}

		wereStartingPluginsRecorded = true;

		// Every plugin has loaded by now, so the COM's list says which did
		ComLibraryList const libraries(com);
		std::vector<PluginDll> const dlls = ScanPluginDlls(folders, libraries);
		startingPlugins.reserve(dlls.size());
		for (PluginDll const& dll : dlls)
		{
			// Read the loader ini the game's way. A missing ini loads the DLL, and so does one
			// that cannot be read here: the game only leaves a DLL out for an Enabled it reads
			// as off.
			FileRead const loaderIni = ReadWholeFile(dll.loaderIniPath);
			StartingPlugin plugin;
			plugin.path = dll.path;
			plugin.wasEnabled = loaderIni.result != FileReadResult::Read || IsEnabledForGame(loaderIni.bytes);
			plugin.wasLoaded = dll.isLoaded;

			// One line per DLL, which tells whether a DLL that failed to load stays in the
			// COM's list (11, question 4) and gives the player the list the page points to
			char const* const folderWords = (dll.folder == PluginFolder::Game) ? "game folder" : "your folder";
			char const* const listedWords = dll.isListed ? "listed" : "not listed";
			if (plugin.wasLoaded)
			{
				LogInfo("Plugin %s (%s): %s, loaded, %s.", dll.fileName.c_str(), folderWords, listedWords, plugin.wasEnabled ? "enabled" : "disabled");
			}
			else if (plugin.wasEnabled)
			{
				LogInfo("Plugin %s (%s): %s, enabled: it did not load.", dll.fileName.c_str(), folderWords, listedWords);
			}
			else
			{
				LogInfo("Plugin %s (%s): %s, disabled.", dll.fileName.c_str(), folderWords, listedWords);
			}

			// What the page notes for the player is a warn here too (8), so a log read for
			// support shows it. A name in both folders is said once, at the game's copy, which
			// the list puts first.
			if (dll.isInBothFolders && dll.folder == PluginFolder::Game)
			{
				LogWarn("%s is in both Plugins folders; keep one.", dll.fileName.c_str());
			}

			if (dll.isOptionsApiCopy)
			{
				LogWarn("%s is another copy of SC4 Options API. Keep one: two copies change the same settings.", dll.path.c_str());
			}

			startingPlugins.push_back(std::move(plugin));
		}

		// What each mod's rows show now is what it runs with this session (2.4): the window
		// marks a chosen value "*" only while it differs from that, so the values are kept
		// now, before any Accept writes a file.
		//
		// A start that applied the queue (after a crash) wrote its files before this, so a mod
		// that read its file earlier, at its own OnStart, shows the written value as running;
		// 6.3 accepts that. Our own log row is not read from SC4OptionsAPI.ini here: the
		// registry keeps the level the director opened the log at (GetLogLevel), which such a
		// start may have changed in the file after the log was opened.
		RecordRunningValues(dlls, FindOwnDllPath());
	}

	void FinishModOptionsSession(void)
	{
		if (!isStarted || isFinished)
		{
			return;
		}

		isFinished = true;
		if (store.GetQueue().IsEmpty())
		{
			// Nothing to write, but Pending.ini may still list items already written or
			// dropped, when saving the queue after them failed: the next start would write
			// them again over whatever the player chose since. So the file is brought in line
			// now (QueueStore::IsFileBehind).
			if (store.IsFileBehind())
			{
				std::string reason;
				if (store.Replace(PendingWrites(), reason))
				{
					LogInfo("Emptied Pending.ini, which still listed changes already saved.");
				}
				else
				{
					LogError("Pending.ini still lists changes already saved, and could not be emptied: %s. The next start writes them again.", reason.c_str());
				}
			}

			return;
		}

		// The game's own PreAppShutdown, which runs after every hook's, stopped both watchers,
		// so every item may be written now, the loader inis of DLLs that did not load among them
		NoLibraries const libraries;
		QueueReport report;
		store.Apply(QueueMoment::Close, libraries, report);
		LogCloseSummary(report);

		// The page is gone by now, so what the player must hear (dropped items, the
		// VirtualStore, problems) is kept for the next start's page (8). Nothing is written
		// when there is nothing to say.
		std::string reason;
		if (!store.SaveCloseReport(report, reason))
		{
			LogWarn("What the close found could not be kept for the next start: %s.", reason.c_str());
		}
	}

	bool IsModOptionsSessionStarted(void)
	{
		return isStarted;
	}

	PluginFolders const& GetPluginFolders(void)
	{
		return folders;
	}

	IniFileWriter& GetIniFileWriter(void)
	{
		return writer;
	}

	QueueStore& GetQueueStore(void)
	{
		return store;
	}

	QueueReport const& GetStartReport(void)
	{
		return startReport;
	}

	StartingPlugin const* FindStartingPlugin(std::string_view dllPath)
	{
		// Paths compare as NTFS compares names. Both come from the same folder texts, as the
		// window scans with the session's folders.
		for (StartingPlugin const& plugin : startingPlugins)
		{
			if (IsSamePathText(plugin.path, dllPath))
			{
				return &plugin;
			}
		}

		return nullptr;
	}
}
