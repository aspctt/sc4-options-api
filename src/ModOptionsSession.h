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
#include "PluginDlls.h"
#include "QueueStore.h"

#include <string>
#include <string_view>

class cIGZCOM;

/**
 * What Mod Options keeps for the whole session, between the director's hooks and the window
 * (docs/mod-options.md 6.3 and 6.5): the folders, the queue and its writer, what the start
 * recovered, and the DLLs the session started with. One per process, as the game runs one
 * session; the director starts and finishes it, the window reads it.
 */
namespace optionsapi
{
	//// Types

	/** A DLL as the session found it once every plugin had loaded. */
	struct StartingPlugin
	{
		std::string path;

		// Whether its loader ini let the game load it then, and whether it did load
		bool wasEnabled = true;
		bool wasLoaded = false;
	};

	//// Public API

	/**
	 * Called from OnStart, unless the plugin was loaded late (G14): claims Mod Options for this
	 * copy of SC4 Options API, the first in the process (a second copy stays unstarted, with a
	 * warn naming its path); finds the folders; removes temporary files a crash left in the
	 * plugin's own folder; takes what the last close kept for the player into the start
	 * report; reads Pending.ini, recovers a torn write and applies what may be applied at the
	 * start (6.3), logging each step. It runs inside the game's loader, before PreAppInit
	 * starts the watchers. Does nothing the second time.
	 */
	void StartModOptionsSession(cIGZCOM& com);

	/**
	 * Called from PreFrameWorkInit, once every plugin has loaded: scans both folders, keeps each
	 * DLL as one this session started with, and logs each with what the COM says of it, which
	 * answers whether failed loads stay in the COM's list (11, question 4). A name in both
	 * folders and another copy of SC4 Options API each get a warn (8).
	 */
	void RecordStartingPlugins(cIGZCOM& com);

	/**
	 * Called from PostAppShutdown, after the game stopped both watchers: applies the queue
	 * (6.3) and keeps what the player must hear of it for the next start's page (8). With
	 * nothing queued, only empties a Pending.ini that still lists changes already saved.
	 * Never from AbortiveQuit, which writes nothing.
	 */
	void FinishModOptionsSession(void);

	/**
	 * Whether the session started: this copy runs Mod Options, and the folders and the
	 * plugin's own folder are known.
	 */
	bool IsModOptionsSessionStarted(void);

	/**
	 * The session's folders, writer and queue. Meant for a started session: before it starts
	 * the folders are empty and the writer's folder is a name Windows refuses, so anything
	 * written through it fails rather than landing somewhere unexpected.
	 */
	PluginFolders const& GetPluginFolders(void);
	IniFileWriter& GetIniFileWriter(void);
	QueueStore& GetQueueStore(void);

	/** What the start read, recovered and applied, for the Options API page. */
	QueueReport const& GetStartReport(void);

	/** A DLL as the session started with it, or null for one added since (6.5). */
	StartingPlugin const* FindStartingPlugin(std::string_view dllPath);
}
