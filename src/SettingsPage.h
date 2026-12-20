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
#include "PendingWrites.h"

#include <stddef.h>

#include <string>
#include <vector>

/**
 * A mod's settings as its page shows them (docs/mod-options.md 2.3, 4.5, 6.2, 6.3, 7.4 and
 * 7.5): each row of its declaration with the value its file holds, or the value the queue
 * will write over it, what the row cannot read, why it cannot be changed, when a change takes
 * effect, and the page's host notes about its files, its declaration and its build. Also what
 * changes while the window is open: the greying of EnabledBy, Default Settings, and which rows
 * changed or wait for the next start.
 *
 * Pure: the files come in as bytes the window read (ModRegistry.h, ReadSettingsFiles), so
 * tests/ builds every page from bytes in memory.
 */
namespace optionsapi
{
	//// Types

	/** One file a page's rows keep their values in, as read for the page. */
	struct SettingsFileFacts
	{
		// As the rows' File names it ("SC4AutoSave.ini"), and its full path beside the DLL
		std::string name;
		std::string path;

		// Whether it is the DLL's loader ini, which the game's loader reads for a DLL it has
		// not loaded, so it is then written only when the game closes (6.3)
		bool isLoaderIni = false;

		// Whether Windows says a file is there, and whether it was read whole. A file that is
		// there but was not read says why in readProblem, in a few words that read both after
		// "cannot be read:" and inside the page note's brackets ("the file is in use, error 32",
		// "it is over 1 MiB"), so they hold no brackets of their own
		// (DescribeReadFailureInsideBrackets).
		bool isPresent = false;
		bool isRead = false;
		std::string bytes;
		std::string readProblem;

		// Its read-only attribute, which makes its rows read-only though it was read (6.2 rule
		// 1). And whether Windows refused to read it with access denied, isRead then being
		// false: the page words that as a write refusal ("cannot be written: access denied"),
		// as a write would be refused too. No file is opened for writing to find out more,
		// as that can wake a mod's file watcher.
		bool isReadOnlyAttribute = false;
		bool isAccessDenied = false;

		// sc4pac's copy beside it, <name>_sc4pacnew.ini (6.3), and whether it was read
		bool hasPacnew = false;
		bool isPacnewRead = false;
		std::string pacnewBytes;
	};

	/** A row's value as the session started with it (2.4), by the row's ID. */
	struct RunningValue
	{
		std::string settingId;
		std::string value;
	};

	/** Everything a mod's page with settings is built from. */
	struct SettingsPageInput
	{
		// The mod's name as the page's sentences say it: the declaration's Name, else the
		// DLL's display name
		std::string modName;

		// The declaration in use, and the file it came from ("SC4Foo.OptionsAPI.ini"), empty
		// for a built-in entry
		Declaration declaration;
		std::string declarationFileName;

		// How many rows the declaration in use left out (problems of weight RowLeftOut), and a
		// whole sentence for each declaration file beside the DLL that was not used
		size_t rowsLeftOut = 0;
		std::vector<std::string> unusedDeclarationNotes;

		// Whether the DLL's build is one the declaration was checked against (IsKnownBuild),
		// and its version as the note says it ("1.3.0.0"), empty without a version resource
		bool isKnownBuild = true;
		std::string versionText;

		// Whether the DLL runs this session (PluginDll::isLoaded). SC4 Options API's own page
		// always does.
		bool isDllRunning = true;

		// Whether Mod Options runs this session, and whether Pending.ini could not be read at
		// this start, which keeps the queue from being saved (QueueStore::IsReadOnly)
		bool isSessionStarted = true;
		bool isQueueReadOnly = false;

		// Each file the rows use, read at the opening, one per name
		std::vector<SettingsFileFacts> files;

		// The queue's items for those files as this opening holds the queue, whose values the
		// page shows over the files' (6.3)
		std::vector<PendingItem> queuedItems;

		// The values the session started with, by row ID; empty for a mod added since
		std::vector<RunningValue> runningValues;
	};

	/** The settings part of a mod's page, built. */
	struct SettingsPage
	{
		// The host notes about its files, its declaration and its build, in the order of 7.4,
		// each with its severity; FindPageNotice picks the page notice among them. A file that
		// cannot be read or written and is the DLL's loader ini keeps the switch from being
		// saved too, so its note says both ("...so its settings cannot be changed and the mod
		// cannot be switched here."), and the window leaves out the switch's own note for that
		// file. SC4 Options API's own page has no switch, so its note says only the first.
		std::vector<HostNote> notes;

		// The host CreateFile row when one applies, then the declaration's rows in their order,
		// Hidden rows left out
		std::vector<PageSetting> settings;

		// Whether the page has a problem that turns the mod's name red (7.3): a file that
		// cannot be read or written, a build the declaration does not know, rows left out, a
		// declaration file not used
		bool hasProblem = false;
	};

	//// Public API

	/**
	 * Builds a mod's page from its declaration and its files (7.4). Each storing row reads its
	 * file with ReadSettingFromDocument, or sc4pac's copy while the file is missing, or
	 * WhenMissing when neither has it, then shows the queue's value for its key when the queue
	 * holds one (6.3). A row is read-only, with its reason, for a file that cannot be read or
	 * written, an unusual header or a duplicate (6.2 rules 5 and 6), a missing key with
	 * AddKey=no, a BlockedByKey present, a flag name it does not know, a file that cannot be
	 * made (CreateFile), an unknown build, a row needing a newer plugin, a session that did not
	 * start, or a queue that cannot be saved when the row's file waits for the close. A choice
	 * value the row does not list gets the "Other: <value>" entry, selected. Greying follows
	 * (RefreshGreyedSettings).
	 */
	SettingsPage BuildSettingsPage(SettingsPageInput const& input);

	/**
	 * The page row of a declaration's row, its display fields filled from it, its value
	 * still empty: what BuildSettingsPage starts each row from, and what tests make rows with.
	 */
	PageSetting MakePageSetting(DeclaredSetting const& row);

	/**
	 * The values the rows show from the files alone, without the queue, by row ID: what the
	 * session keeps as running values at the start (2.4). Rows that store nothing, and rows
	 * whose file could not be read, are left out.
	 */
	std::vector<RunningValue> ReadFileValues(Declaration const& declaration, std::vector<SettingsFileFacts> const& files);

	/**
	 * Greys each row whose EnabledBy does not hold with the values chosen now, or whose
	 * condition names a row that is greyed itself, so chains work as DoE's own walk does
	 * (2.5), and words why in greyedReason; clears the reason on every other row. Call it
	 * after building a page and after every change of a value.
	 */
	void RefreshGreyedSettings(std::vector<PageSetting>& settings);

	/** Whether a row takes a change now: it stores a value, and is neither read-only nor greyed. */
	bool IsSettingEditable(PageSetting const& setting);

	/**
	 * Whether a row's value differs from the one the window opened with, by its row's rules:
	 * a change Accept saves. The host CreateFile row counts either way: ticked, it asks for
	 * the file; unticked, it withdraws a request an earlier Accept queued.
	 */
	bool IsSettingChanged(PageSetting const& setting);

	/**
	 * Whether a row shows "*" (7.4): its change waits for the next start (isNextStart), and its
	 * value differs from the running value, or from the opened one when the running value is
	 * unknown.
	 */
	bool IsWaitingForNextStart(PageSetting const& setting);

	/**
	 * Default Settings (7.5): every storing declared row that is not read-only takes its
	 * Default, greyed rows included, as their condition may come back; the host CreateFile row
	 * stays. Refreshes the greying after. True when any value changed.
	 */
	bool ResetSettingsToDefaults(std::vector<PageSetting>& settings);

	/**
	 * What the description says over no row about the rows waiting for the next start:
	 * "* Takes effect at the next start: Save every, Fast save." Empty when none waits.
	 */
	std::string DescribeWaitingSettings(std::vector<PageSetting> const& settings);

	/**
	 * Checks a Text row's typed value (7.4, Text; 6.2 rule 4): the trimmed text when the row
	 * may store it, else false with the sentence the description shows.
	 */
	bool CheckTypedText(PageSetting const& setting, std::string const& text, std::string& outValue, std::string& outRefusal);
}
