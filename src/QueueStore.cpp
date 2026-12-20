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

#include "QueueStore.h"

#include "FileHash.h"
#include "IniDocument.h"
#include "Logger.h"
#include "ModOptionsPage.h"
#include "ModSwitches.h"
#include "WindowsText.h"
#include "WriteJournal.h"

#include <windows.h>

#include <stdint.h>

#include <algorithm>
#include <string>
#include <utility>
#include <vector>

/*
 * The queue's files on disk and what the start and the close do with them (docs/mod-options.md
 * 6.3). The pure rules live elsewhere and are only called here: merging and the text of
 * Pending.ini in PendingWrites, what a switch reads as in ModSwitches, the torn-write decision
 * in WriteJournal; the bytes move through IniFiles. What this file adds is the order of the
 * steps, what each failure does to the item, and the sentences the Options API page shows.
 *
 * A failure that may pass (a file in use, a check Windows could not answer) never drops or
 * gives anything up: the item stays queued, or the write record stays for the next start.
 * Only what no later try can change (a DLL gone, a file no reader takes) is dropped, and so is
 * an edit the file being built cannot take: one the editor refuses, or a key the mod does not
 * want added that the file lacks (CanAddEditKey). The one drop made ahead of a write is that
 * of the settings edits a file made from the DLL's switch alone leaves out: Pending.ini loses
 * them before the file is there (CreateTarget), so a file made without them never gets them
 * later from a Pending.ini that lagged behind. A key the mod does not want added needs no
 * such save: a lagging Pending.ini that brings its edit back to a file made without it finds
 * the key missing, and the edit is dropped again rather than written.
 */
namespace optionsapi
{
	//// Types

	namespace
	{
		/** What writing one queued item did, which decides whether it stays queued. */
		enum class ItemResult : uint32_t
		{
			// The target holds every edit left in the item, written now or held already
			Written,

			// Reading, checking or writing failed: the item stays queued for the next try
			Failed,

			// Its DLL or the source of its creation is gone, so nothing can ever be written
			// for it: the item leaves the queue
			Dropped,

			// The editor refused every edit the item had, each dropped with its problem
			// sentence, so nothing the player asked for is left to write: the item leaves the
			// queue, but an edit held back at the start does not go with it
			Emptied,
		};

		/** What building the bytes of a write gave. */
		enum class BuildResult : uint32_t
		{
			// The bytes are built, holding the item's edits
			Built,

			// The bytes are built, but the editor refused every edit the item had: they hold
			// only its required keys, or the source unchanged
			Emptied,

			// The source could not be read now (in use, access denied, any other read
			// failure), which a later try may get past
			SourceNotRead,

			// The source is gone, over 1 MiB, or holds what the editor refuses (UTF-16, NUL
			// bytes): no later try reads it as it is
			SourceRefused,

			// The edited text would change more than the edited lines, or an edit would not
			// read back as queued
			NotReadBack,
		};

		/**
		 * Why a creation's bytes hold the item's switch edits alone (MakeSwitchAlone), its
		 * other edits and any creation request left out (6.5).
		 */
		enum class SwitchAloneCause : uint32_t
		{
			// The bytes hold the whole item
			None,

			// sc4pac's copy the file was to be created from is gone, and the item kept no
			// created keys to fall back to
			CopyGone,

			// sc4pac's copy is there but cannot give the file: the editor refuses it, a byte
			// order mark hides its [Admin], or the switch cannot be written into it
			CopyUnusable,

			// A creation from the edits, which is the switch's own (CreationSource::Edits)
			FromEdits,

			// The loader ini the item was to be edited in (CreationSource::None) was there at
			// Accept and is gone now, so the switch makes it again rather than be lost
			TargetGone,
		};

		/** The bytes built for a write, or why none were. */
		struct BuiltBytes
		{
			BuildResult result = BuildResult::NotReadBack;
			std::string bytes;

			// Why nothing was built, in words that end a sentence of the log or the page, file
			// names only: "SC4AutoSave_sc4pacnew.ini could not be read (the file is in use,
			// error 32)"
			std::string failureWords;

			// Set when the bytes hold the item's switch alone, so the caller drops the settings
			// edits the file leaves out and says why (CreateTarget, RewriteTornCreation)
			SwitchAloneCause switchAloneCause = SwitchAloneCause::None;
		};

		/**
		 * A file state that says no edit is held, so PendingWrites::Add keeps an item exactly as
		 * it comes. Apply and recovery build the queue that stays from items already merged;
		 * asking the disk again there could drop an edit whose write just failed.
		 */
		class NothingHeld final : public TargetFileState
		{
		public:
			bool IsHeldNow(std::string_view, PendingEdit const&) override
			{
				return false;
			}
		};
	}

	//// Constants

	namespace
	{
		// The queue's file in the plugin's own folder, and the name a queue that is not one of
		// ours is moved to, so a later save cannot overwrite what the player may want back
		constexpr std::string_view QUEUE_FILE_NAME = "Pending.ini";
		constexpr std::string_view UNREADABLE_QUEUE_FILE_NAME = "Pending.unreadable.ini";

		// What a close found that only the next start's page can tell the player (8)
		constexpr std::string_view CLOSE_REPORT_FILE_NAME = "LastClose.ini";

		// LastClose.ini's text: its section and format first, then one line per entry, each
		// "<key>=<value>" ending in LF, the keys below in any number and order
		constexpr std::string_view CLOSE_REPORT_START = "[LastClose]\nFormat=1\n";
		constexpr std::string_view DROPPED_KEY = "Dropped";
		constexpr std::string_view VIRTUAL_STORE_KEY = "VirtualStore";
		constexpr std::string_view PROBLEM_KEY = "Problem";

		// What a value of LastClose.ini may not hold: a line break would end its line early
		// and a NUL its text, so the file would read back as something else
		constexpr std::string_view LINE_BREAKING_BYTES = std::string_view("\r\n\0", 3);

		// How often Load reads Pending.ini again when a read fails for a reason that may pass,
		// and how long it waits before each: a scanner or a sync program holding the file
		// for a moment lets go within that, and the start waits at most 300 ms, on a failure
		// alone
		constexpr size_t QUEUE_READ_RETRIES = 3;
		constexpr DWORD QUEUE_READ_RETRY_WAIT_MILLISECONDS = 100;

		// Why Replace refuses while the store is read-only, for the window's "This change
		// cannot be kept: <reason>."
		constexpr std::string_view READ_ONLY_REASON = "Pending.ini could not be read when the game started";

		// The end of every sentence about a write record kept for the next start. IniFileWriter
		// writes no mod's file while the record is there (UnfinishedWrite), which the player
		// would otherwise meet unexplained at every Accept.
		constexpr std::string_view RECORD_KEPT_SENTENCE = "SC4 Options API tries again at the next start and writes no mod's file until then.";

		// Paths are built with backslashes, as Windows writes them
		constexpr char PATH_SEPARATOR = '\\';
	}

	//// Private Functions

	namespace
	{
		/** A file in the plugin's own folder. */
		std::string JoinStatePath(std::string const& stateFolder, std::string_view fileName)
		{
			std::string path = stateFolder;
			path.push_back(PATH_SEPARATOR);
			path.append(fileName);
			return path;
		}

		/** "file" for one, "files" for any other count, for the log. */
		char const* FilesWord(size_t count)
		{
			return count == 1 ? "file" : "files";
		}

		/** Why the editor refuses bytes, in a few words for the log. */
		char const* DescribeLoadRefusal(IniRefusal refusal)
		{
			return refusal == IniRefusal::TooLarge ? "it is over 1 MiB" : "it holds UTF-16 or NUL bytes";
		}

		/**
		 * Whether a failed read may work on a later try: the file is there but in use, access
		 * was denied, or anything else went wrong. No file, or one over 1 MiB, stays so; a read
		 * that worked has nothing to retry.
		 */
		bool CanReadWorkLater(FileRead const& read)
		{
			return read.result != FileReadResult::Read && read.result != FileReadResult::Missing && read.result != FileReadResult::TooLarge;
		}

		/** Whether a folder, not a file, is at a path. */
		bool IsFolderAt(std::string const& path)
		{
			DWORD const attributes = GetFileAttributesW(WidenUtf8(path).c_str());
			return attributes != INVALID_FILE_ATTRIBUTES && (attributes & FILE_ATTRIBUTE_DIRECTORY) != 0;
		}

		/**
		 * Reads Pending.ini, trying again a few times after a short wait when the read fails
		 * for a reason that may pass (6.3): an antivirus or a sync program that holds the file
		 * for a moment at the start would otherwise hold the queue a crash left back until the
		 * next start, and make the store read-only for this whole session.
		 */
		FileRead ReadQueueFile(std::string const& path)
		{
			FileRead read = ReadWholeFile(path);
			for (size_t retry = 0; retry < QUEUE_READ_RETRIES && CanReadWorkLater(read); ++retry)
			{
				Sleep(QUEUE_READ_RETRY_WAIT_MILLISECONDS);
				read = ReadWholeFile(path);
			}

			return read;
		}

		/**
		 * Removes the journal's record once recovery is done with it, and says in the log
		 * whether it went. A failure is only logged: the next start finds the record again and
		 * decides anew from what the files hold then; until then IniFileWriter writes nothing.
		 */
		void ForgetRecord(std::string const& journalPath)
		{
			std::string reason;
			if (!DeleteOwnFile(journalPath, reason))
			{
				LogWarn("The write record %s stays, as it could not be deleted: %s. The next start checks it again.", journalPath.c_str(), reason.c_str());
				return;
			}

			LogInfo("Removed the write record %s.", journalPath.c_str());
		}

		/**
		 * Moves a queue that is not one of ours to Pending.unreadable.ini, replacing an older
		 * one, and says so in the report. Moved rather than deleted or left: the next Accept
		 * would save over it, and the player may want its changes back by hand. The reason is
		 * already in the comma form, as it sits inside brackets.
		 */
		void SetAsideQueue(std::string const& queuePath, std::string const& unreadablePath, std::string const& reason, QueueReport& report)
		{
			if (MoveFileExW(WidenUtf8(queuePath).c_str(), WidenUtf8(unreadablePath).c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH))
			{
				report.problems.push_back("Pending.ini could not be read (" + reason + "), so the changes in it were set aside as Pending.unreadable.ini.");
				LogWarn("%s could not be read (%s), so it was moved to %s.", queuePath.c_str(), reason.c_str(), unreadablePath.c_str());
				return;
			}

			// The file stays where it is, so the page must not say it was set aside: the next
			// save replaces it, which the player should hear before making a change. The error
			// is taken before anything else can change it.
			std::string const moveWords = DescribeWindowsErrorInsideBrackets(GetLastError());
			report.problems.push_back("Pending.ini could not be read (" + reason + ") or set aside as Pending.unreadable.ini (" + moveWords + "), so the next change saved replaces it.");
			LogError("%s could not be read (%s), and moving it to %s failed too (%s).", queuePath.c_str(), reason.c_str(), unreadablePath.c_str(), moveWords.c_str());
		}

		/**
		 * Adds a list of a report's entries to LastClose.ini's text, one "<key>=<value>" line
		 * each. A value holding a line break or a NUL, or an empty one, is left out with a
		 * warn, as it would not read back as it was; so is any entry past 1 MiB of text, which
		 * TakeCloseReport could not read at all.
		 */
		void AppendCloseEntries(std::string& text, std::string_view key, std::vector<std::string> const& values, size_t& entryCount)
		{
			std::string const keyText(key);
			for (std::string const& value : values)
			{
				if (value.empty() || value.find_first_of(LINE_BREAKING_BYTES) != std::string::npos)
				{
					LogWarn("Not kept for the next start: a %s entry that is empty or holds a line break or NUL.", keyText.c_str());
					continue;
				}

				// Key, '=', value and LF
				if (text.size() + key.size() + value.size() + 2 > MAXIMUM_INI_BYTES)
				{
					LogWarn("Not kept for the next start: a %s entry past the 1 MiB the file is read to.", keyText.c_str());
					continue;
				}

				text.append(key);
				text.push_back('=');
				text.append(value);
				text.push_back('\n');
				++entryCount;
			}
		}

		/**
		 * Reads LastClose.ini's text into a report's lists. False, adding nothing, for text
		 * SaveCloseReport did not write: another start or format, an unknown key, an empty
		 * value, a CR or NUL in one, or a last line without its LF.
		 */
		bool LoadCloseReport(std::string_view bytes, QueueReport& outReport)
		{
			if (!bytes.starts_with(CLOSE_REPORT_START))
			{
				return false;
			}

			// Read whole into a report of its own first, so a refusal halfway adds nothing
			QueueReport loaded;
			std::string_view rest = bytes.substr(CLOSE_REPORT_START.size());
			while (!rest.empty())
			{
				size_t const end = rest.find('\n');
				if (end == std::string_view::npos)
				{
					return false;
				}

				std::string_view const line = rest.substr(0, end);
				rest.remove_prefix(end + 1);

				// The value is everything after the first '=', as a problem sentence may hold one
				size_t const equals = line.find('=');
				if (equals == std::string_view::npos || equals + 1 == line.size())
				{
					return false;
				}

				std::string_view const key = line.substr(0, equals);
				std::string value(line.substr(equals + 1));
				if (value.find_first_of(LINE_BREAKING_BYTES) != std::string::npos)
				{
					return false;
				}

				if (key == DROPPED_KEY)
				{
					loaded.droppedForMissingDll.push_back(std::move(value));
				}
				else if (key == VIRTUAL_STORE_KEY)
				{
					loaded.virtualStoreFiles.push_back(std::move(value));
				}
				else if (key == PROBLEM_KEY)
				{
					loaded.problems.push_back(std::move(value));
				}
				else
				{
					return false;
				}
			}

			outReport.droppedForMissingDll.insert(outReport.droppedForMissingDll.end(), loaded.droppedForMissingDll.begin(), loaded.droppedForMissingDll.end());
			outReport.virtualStoreFiles.insert(outReport.virtualStoreFiles.end(), loaded.virtualStoreFiles.begin(), loaded.virtualStoreFiles.end());
			outReport.problems.insert(outReport.problems.end(), loaded.problems.begin(), loaded.problems.end());
			return true;
		}

		/**
		 * Why the editor refused an edit, read from the file as loaded, in words that end the
		 * page's sentence. ApplyPendingEdits adds every missing key, so a refusal comes from
		 * one of the read-only states of 6.2 rules 5 and 6, else from text no reader would
		 * read back as written.
		 */
		std::string DescribeEditRefusal(IniDocument const& document, PendingEdit const& edit)
		{
			switch (document.FindKey(edit.section, edit.key, edit.match).state)
			{
			case IniKeyState::UnusualHeader:
				return "its [" + edit.section + "] header has spaces inside the brackets or text after them";

			case IniKeyState::DuplicateSection:
				return "it holds [" + edit.section + "] twice";

			case IniKeyState::DuplicateKey:
				return "it holds " + edit.key + " twice in [" + edit.section + "]";

			case IniKeyState::Found:
			case IniKeyState::MissingKey:
			case IniKeyState::MissingSection:
				break;
			}

			return "the value cannot be written there as it is";
		}

		/**
		 * Takes the edits the editor refused out of an item for good (6.3): no later try could
		 * write them into the same file, and keeping them would fail the whole item at every
		 * start and close. Each gets a problem sentence and a warning naming the file,
		 * section, key and value. A refused required key is only logged: it is no change the
		 * player made, and the file is written without it, as one without the key runs today.
		 */
		void DropRefusedEdits(PendingItem& item, IniDocument const& document, RefusedWrites const& refused, QueueReport& report)
		{
			for (size_t const index : refused.requiredKeys)
			{
				if (index < item.requiredKeys.size())
				{
					PendingEdit const& required = item.requiredKeys[index];
					LogWarn("Not added to %s: the required key %s=%s in [%s] (%s).", item.targetPath.c_str(), required.key.c_str(), required.value.c_str(), required.section.c_str(), DescribeEditRefusal(document, required).c_str());
				}
			}

			if (refused.edits.empty())
			{
				return;
			}

			// Marked by index first, as the list names them by their place in the item
			std::vector<bool> isRefused(item.edits.size(), false);
			for (size_t const index : refused.edits)
			{
				if (index < isRefused.size())
				{
					isRefused[index] = true;
				}
			}

			std::string const fileName(FileNameOf(item.targetPath));
			std::vector<PendingEdit> kept;
			for (size_t index = 0; index < item.edits.size(); ++index)
			{
				PendingEdit& edit = item.edits[index];
				if (!isRefused[index])
				{
					kept.push_back(std::move(edit));
					continue;
				}

				std::string const why = DescribeEditRefusal(document, edit);
				report.problems.push_back("The change to " + edit.key + " in [" + edit.section + "] of " + fileName + " was dropped: " + why + ". Fix the file, then make the change again.");
				LogWarn("Dropped the queued change %s=%s in [%s] of %s: %s.", edit.key.c_str(), edit.value.c_str(), edit.section.c_str(), item.targetPath.c_str(), why.c_str());
			}

			item.edits = std::move(kept);
		}

		/**
		 * Whether every edit an item kept reads back from the edited file as its row reads it
		 * (6.2 rule 9): a switch by the game's own rule, so the DLL does at the next start what
		 * the box showed; any other key through its comment rule, byte for byte.
		 */
		bool DoEditsReadBack(IniDocument const& edited, std::string_view newBytes, PendingItem const& item)
		{
			bool const isEnabledForGame = IsEnabledForGame(newBytes);
			for (PendingEdit const& edit : item.edits)
			{
				if (IsSwitchEdit(edit))
				{
					if (isEnabledForGame != IsSwitchValueOn(edit.value))
					{
						return false;
					}

					continue;
				}

				IniKeyLookup const lookup = edited.FindKey(edit.section, edit.key, edit.match);
				if (!lookup.hasValue || ReadAsMod(lookup.value, edit.comments) != edit.value)
				{
					return false;
				}
			}

			return true;
		}

		/**
		 * Whether an item's target is its DLL's loader ini, by the path ignoring ASCII case as
		 * SplitForStart compares it: only there is [Admin] Enabled the DLL's switch (6.5).
		 */
		bool IsLoaderIniItem(PendingItem const& item)
		{
			return IsSameName(item.targetPath, LoaderIniPathOf(item.dllPath), NameMatch::IgnoringCase);
		}

		/**
		 * Whether an item switches its DLL, alone or beside settings edits: its target is the
		 * DLL's loader ini and one of its edits is [Admin] Enabled. Such an item is never stuck
		 * on its _sc4pacnew copy (decision 3 of plan step 5's fixes): a file it cannot be made
		 * from gives way to the created keys or the switch alone (BuildSwitchFromPacnew).
		 */
		bool HasSwitch(PendingItem const& item)
		{
			return IsLoaderIniItem(item) && std::any_of(item.edits.begin(), item.edits.end(), IsSwitchEdit);
		}

		/**
		 * Whether an item switches its DLL off: its last switch edit reads off by the game's
		 * rule. The queue's merging keeps one edit per key, so the last is the only one.
		 */
		bool IsSwitchingOff(PendingItem const& item)
		{
			std::vector<PendingEdit>::const_reverse_iterator const last = std::find_if(item.edits.rbegin(), item.edits.rend(), IsSwitchEdit);
			return HasSwitch(item) && last != item.edits.rend() && !IsSwitchValueOn(last->value);
		}

		/**
		 * Whether an item holds an edit other than its switch, which a file made from the
		 * switch alone leaves out.
		 */
		bool HasLeftOutEdits(PendingItem const& item)
		{
			return !std::all_of(item.edits.begin(), item.edits.end(), IsSwitchEdit);
		}

		/**
		 * A copy of an item holding its switch edits alone, which is all a file created from
		 * the edits may hold (6.5). Such a file is the DLL's loader ini (PlanItemFlush plans it
		 * for no other), made because nothing may give the mod's settings file: sc4pac's copy
		 * is gone or cannot be used, or the mod lets no one but its own install make it. A
		 * settings edit written into it would make a partial settings file, which the mod may
		 * misread as it would a bare [Admin] file. Its created and required keys stay, as
		 * BuildCreatedFile leaves both out of such a file anyway.
		 */
		PendingItem MakeSwitchAlone(PendingItem const& item)
		{
			PendingItem switchAlone = item;
			switchAlone.edits.clear();
			for (PendingEdit const& edit : item.edits)
			{
				if (IsSwitchEdit(edit))
				{
					switchAlone.edits.push_back(edit);
				}
			}

			return switchAlone;
		}

		/**
		 * Why a file holds an item's switch alone, in words that end "X.ini was created with
		 * the switch alone, as ...": sc4pac's copy gone or unusable since Accept, a creation
		 * from the edits, which is the switch's own for a mod whose settings file SC4 Options
		 * API may not make (6.5), or a loader ini removed since Accept. The copy's words also
		 * say why a file made from the declaration's keys stands in for the copy
		 * (LeaveOutUnaddableEdits).
		 */
		std::string DescribeSwitchAloneCause(PendingItem const& item, SwitchAloneCause cause)
		{
			std::string const pacnewName(FileNameOf(PacnewPathOf(item.targetPath)));
			switch (cause)
			{
			case SwitchAloneCause::CopyGone:
				return pacnewName + ", which it was to be created from, was gone";

			case SwitchAloneCause::CopyUnusable:
				return pacnewName + ", which it was to be created from, could not be used";

			case SwitchAloneCause::FromEdits:
				return "SC4 Options API may only create it to switch the mod";

			case SwitchAloneCause::TargetGone:
				return "the file there before was removed";

			case SwitchAloneCause::None:
				break;
			}

			return std::string();
		}

		/**
		 * The mod's name as an item knows it, for the page's sentences: its DLL's file name
		 * without the extension, as the queue keeps no declaration.
		 */
		std::string FindDllName(PendingItem const& item)
		{
			std::string_view name = FileNameOf(item.dllPath);
			size_t const dot = name.rfind('.');
			if (dot != std::string_view::npos)
			{
				name = name.substr(0, dot);
			}

			return std::string(name);
		}

		/**
		 * Whether a list of an item's keys names an edit's section and key, ignoring ASCII case
		 * as the queue's merging compares them: a declaration never has two rows of one file
		 * whose section and key differ only in case.
		 */
		bool HasKey(std::vector<PendingEdit> const& keys, PendingEdit const& edit)
		{
			for (PendingEdit const& listed : keys)
			{
				if (IsSameName(listed.section, edit.section, NameMatch::IgnoringCase) && IsSameName(listed.key, edit.key, NameMatch::IgnoringCase))
				{
					return true;
				}
			}

			return false;
		}

		/**
		 * Whether the mod lets an item's edit add its key to a file that lacks it (6.2 rule 8).
		 * The queue keeps no row's AddKey, but an item that kept created keys
		 * (CreateFile=Declaration) carries the answer: its created keys name every row of the
		 * file that may add its key and is not Hidden, and its required keys every Hidden or
		 * Required one that may, so an edit of any other key is a row's with AddKey=no. Such an
		 * edit is queued only where the file or sc4pac's copy held the key at Accept
		 * (SettingsSave.cpp), so a file made from the declaration's keys, or one that lost the
		 * key since, must not get it from the queue: the mod would read a key it does not want
		 * added. An item without created keys has no list to judge by, and keeps the editor's
		 * rule of adding every missing key; the switch is the game's own, added wherever it is
		 * missing (6.5).
		 */
		bool CanAddEditKey(PendingItem const& item, PendingEdit const& edit)
		{
			if (IsSwitchEdit(edit) || item.createdKeys.empty())
			{
				return true;
			}

			return HasKey(item.createdKeys, edit) || HasKey(item.requiredKeys, edit);
		}

		/**
		 * Drops the edits a document cannot take without adding a key the mod does not want
		 * added (CanAddEditKey): the key, or its section, missing from the file edited in place
		 * or from sc4pac's copy a creation is made from. The editor adds every missing key it
		 * is given (ApplyPendingEdits), so they go before it runs. Each gets a problem sentence
		 * and a warning, and leaves the item for good: written in place a second time, as after
		 * a Pending.ini that lagged behind the file, the key would still be missing.
		 */
		void DropUnaddableEdits(PendingItem& item, IniDocument const& document, std::string_view documentPath, QueueReport& report)
		{
			std::string const fileName(FileNameOf(item.targetPath));
			std::string const documentName(FileNameOf(documentPath));
			std::vector<PendingEdit> kept;
			for (PendingEdit const& edit : item.edits)
			{
				IniKeyState const state = document.FindKey(edit.section, edit.key, edit.match).state;
				bool const isMissing = state == IniKeyState::MissingKey || state == IniKeyState::MissingSection;
				if (!isMissing || CanAddEditKey(item, edit))
				{
					kept.push_back(edit);
					continue;
				}

				report.problems.push_back("The change to " + edit.key + " in [" + edit.section + "] of " + fileName + " was dropped: " + documentName + " has no " + edit.key + ", and " + FindDllName(item) + " does not want it added.");
				LogWarn("Dropped the queued change %s=%s in [%s] of %s: %s lacks the key, and the item's created and required keys leave it out, so the mod does not want it added.", edit.key.c_str(), edit.value.c_str(), edit.section.c_str(), item.targetPath.c_str(), documentName.c_str());
			}

			item.edits = std::move(kept);
		}

		/** An item without the edits of keys the mod does not want added (CanAddEditKey). */
		PendingItem WithoutUnaddableEdits(PendingItem const& item)
		{
			PendingItem kept = item;
			kept.edits.clear();
			for (PendingEdit const& edit : item.edits)
			{
				if (CanAddEditKey(item, edit))
				{
					kept.edits.push_back(edit);
				}
			}

			return kept;
		}

		/**
		 * Leaves the edits of keys the mod does not want added (CanAddEditKey) out of an item
		 * whose file is made from the declaration's keys. BuildCreatedFile writes every edit it
		 * is given, and such a key is never among the created ones, so the file is made without
		 * it, as the page says of a file the declaration makes (6.3). That happens to an item
		 * that was to be made from sc4pac's copy, which held the key at Accept, when the copy is
		 * gone or cannot give the file now (cause CopyGone or CopyUnusable, None for an item the
		 * declaration makes, with no copy to name). Each edit left out gets a problem sentence
		 * and a warning, and leaves the item for good.
		 */
		void LeaveOutUnaddableEdits(PendingItem& item, SwitchAloneCause cause, QueueReport& report)
		{
			PendingItem kept = WithoutUnaddableEdits(item);
			if (kept.edits.size() == item.edits.size())
			{
				return;
			}

			std::string const fileName(FileNameOf(item.targetPath));
			std::string const lead = (cause == SwitchAloneCause::None) ? std::string() : DescribeSwitchAloneCause(item, cause) + ", so ";
			for (PendingEdit const& edit : item.edits)
			{
				if (CanAddEditKey(item, edit))
				{
					continue;
				}

				report.problems.push_back("The change to " + edit.key + " in [" + edit.section + "] of " + fileName + " was dropped: " + lead + fileName + " is created without " + edit.key + ", and " + FindDllName(item) + " does not want it added.");
				LogWarn("Dropped the queued change %s=%s in [%s] of %s: the file is made from the declaration's keys, which leave the key out, so the mod does not want it added.", edit.key.c_str(), edit.value.c_str(), edit.section.c_str(), item.targetPath.c_str());
			}

			item = std::move(kept);
		}

		/**
		 * Logs each edit MakeSwitchAlone leaves out of an item, once Pending.ini holds the item
		 * reduced to its switch (SaveSwitchAlone): they are changes the player made, dropped
		 * for good, so the log names each with why. The page's one sentence for the file comes
		 * once the creation's outcome is known (NoteSwitchAloneCreated, NoteLeftOutDropped).
		 */
		void LogLeftOutEdits(PendingItem const& item, std::string const& why)
		{
			for (PendingEdit const& edit : item.edits)
			{
				if (!IsSwitchEdit(edit))
				{
					LogWarn("Dropped the queued change %s=%s in [%s] of %s: the file is made with the switch alone, as %s.", edit.key.c_str(), edit.value.c_str(), edit.section.c_str(), item.targetPath.c_str(), why.c_str());
				}
			}
		}

		/**
		 * The page's sentence once a file was created from an item's switch alone (6.5), the
		 * item as it was queued: the settings changes it dropped, else a creation the player
		 * asked for on the host row, which the file now made does not honour. Nothing for a
		 * switch alone that asked for nothing more, as the file is what the player asked for.
		 */
		void NoteSwitchAloneCreated(PendingItem const& queued, SwitchAloneCause cause, QueueReport& report)
		{
			std::string const fileName(FileNameOf(queued.targetPath));
			std::string const why = DescribeSwitchAloneCause(queued, cause);
			if (HasLeftOutEdits(queued))
			{
				report.problems.push_back(fileName + " was created with the switch alone, as " + why + ". The settings changes waiting for it were dropped. Make them again in Mod Options.");
				return;
			}

			if (queued.isCreationRequested)
			{
				report.problems.push_back(fileName + " was created with the switch alone, as " + why + ", so it holds none of " + FindDllName(queued) + "'s settings.");
				LogWarn("%s was created with the switch alone, as %s, so the creation asked for on its page does not hold the mod's settings.", queued.targetPath.c_str(), why.c_str());
			}
		}

		/**
		 * The page's sentence for the settings edits dropped from an item reduced to its switch
		 * (SaveSwitchAlone), the item as it was queued, when its file was not created from the
		 * switch then: the creation failed, a file of that name appeared, or a torn file is
		 * left for an in-place write. Worded to hold whatever the file does next, as the edits
		 * are gone from Pending.ini for good.
		 */
		void NoteLeftOutDropped(PendingItem const& queued, SwitchAloneCause cause, QueueReport& report)
		{
			report.problems.push_back("The settings changes waiting for " + std::string(FileNameOf(queued.targetPath)) + " were dropped, as " + DescribeSwitchAloneCause(queued, cause) + ". Make them again in Mod Options.");
		}

		/**
		 * Saves Pending.ini with one target's item reduced to its switch edits
		 * (MakeSwitchAlone), every other item as the store holds it, in its order (6.3). Called
		 * before a file is made from that switch alone, so the settings edits it leaves out are
		 * gone from Pending.ini before the file is there: neither a crash nor a Pending.ini that
		 * cannot be saved after can bring them back to be written into the bare file in place at
		 * the next start, which would make the partial settings file the switch alone avoids.
		 * False with the reason when it was not saved, the store and its file as they were.
		 */
		bool SaveSwitchAlone(QueueStore& store, std::string_view targetPath, std::string& outReason)
		{
			// Rebuilt item by item rather than merged, as Add keeps the edits of other keys an
			// item already holds. A reduced item is never larger than the one it replaces, so
			// Add refuses nothing the queue held, but a refusal is no save either.
			PendingWrites reduced;
			NothingHeld state;
			for (PendingItem const& queued : store.GetQueue().GetItems())
			{
				bool const isTarget = IsSameName(queued.targetPath, targetPath, NameMatch::IgnoringCase);
				if (!reduced.Add(isTarget ? MakeSwitchAlone(queued) : queued, state))
				{
					outReason = "an item could not be kept in it";
					return false;
				}
			}

			return store.Replace(reduced, outReason);
		}

		/**
		 * Applies an item's edits and required keys to a file's bytes (6.2 rules 7 to 9): the
		 * target's own for a write in place, the _sc4pacnew copy's for a creation from it.
		 * Edits the editor refuses are dropped from the item for good, and so are edits of keys
		 * the mod does not want added that the source lacks (DropUnaddableEdits). The result is
		 * checked before anything is written: no line but the edited ones may change, and every
		 * edit must read back as queued. Only the drops are logged: the caller knows what the
		 * bytes were for.
		 */
		BuiltBytes BuildEditedBytes(PendingItem& item, std::string_view sourcePath, std::string_view sourceBytes, QueueReport& report)
		{
			BuiltBytes built;
			IniDocument loaded;
			IniRefusal refusal = IniRefusal::None;
			if (!loaded.Load(sourceBytes, refusal))
			{
				built.result = BuildResult::SourceRefused;
				built.failureWords = std::string(FileNameOf(sourcePath)) + " cannot be edited (" + DescribeLoadRefusal(refusal) + ")";
				return built;
			}

			// Whether the item came with edits, so an item that never had any (a creation kept
			// for an edit held back at the start) is not taken for one emptied by refusals
			bool const hasQueuedEdits = !item.edits.empty();
			DropUnaddableEdits(item, loaded, sourcePath, report);
			IniDocument edited = loaded;
			RefusedWrites refused;
			ApplyPendingEdits(edited, item, refused);
			DropRefusedEdits(item, loaded, refused, report);

			std::string newBytes = edited.Save();
			if (!IsFaithfulEdit(loaded, edited) || !DoEditsReadBack(edited, newBytes, item))
			{
				built.result = BuildResult::NotReadBack;
				built.failureWords = "the edited text of " + std::string(FileNameOf(sourcePath)) + " would not read back as queued";
				return built;
			}

			built.bytes = std::move(newBytes);
			bool const isEmptied = hasQueuedEdits && item.edits.empty() && !item.isCreationRequested;
			built.result = isEmptied ? BuildResult::Emptied : BuildResult::Built;
			return built;
		}

		/**
		 * A creation's bytes from the current _sc4pacnew copy, with the item's edits
		 * applied (6.3).
		 */
		BuiltBytes BuildFromPacnew(PendingItem& item, QueueReport& report)
		{
			std::string const pacnewPath = PacnewPathOf(item.targetPath);
			FileRead const pacnew = ReadWholeFile(pacnewPath);
			if (pacnew.result == FileReadResult::Read)
			{
				return BuildEditedBytes(item, pacnewPath, pacnew.bytes, report);
			}

			// Gone since the flush checked, or over 1 MiB, stays so; anything else may pass
			BuiltBytes built;
			built.result = CanReadWorkLater(pacnew) ? BuildResult::SourceNotRead : BuildResult::SourceRefused;
			built.failureWords = std::string(FileNameOf(pacnewPath)) + " could not be read (" + DescribeReadFailureInsideBrackets(pacnew) + ")";
			return built;
		}

		/**
		 * A creation's bytes from the item's created keys (BuildCreatedFile), for an item the
		 * declaration makes, or one that was to be made from sc4pac's copy when the copy is gone
		 * or cannot give the file (cause, as LeaveOutUnaddableEdits takes it). Edits of keys the
		 * mod does not want added are left out first. An item they leave with nothing the player
		 * asked for is emptied rather than made into a file of the created keys alone, which
		 * nobody asked for.
		 */
		BuiltBytes BuildFromCreatedKeys(PendingItem& item, SwitchAloneCause cause, QueueReport& report)
		{
			bool const hasQueuedEdits = !item.edits.empty();
			LeaveOutUnaddableEdits(item, cause, report);

			BuiltBytes built;
			built.bytes = BuildCreatedFile(item, FlushAction::CreateFromDeclaration);
			bool const isEmptied = hasQueuedEdits && item.edits.empty() && !item.isCreationRequested;
			built.result = isEmptied ? BuildResult::Emptied : BuildResult::Built;
			return built;
		}

		/**
		 * The bytes for a settings creation from its _sc4pacnew copy, without the DLL's switch:
		 * the copy with the edits applied (BuildFromPacnew). A copy no later try can read as it
		 * is (over 1 MiB, UTF-16 or NUL bytes, or gone since the flush checked) gives way to the
		 * item's created keys when it kept them, as a copy gone by the check does (PlanFlush):
		 * failing instead, the item would fail at every start and close, its changes never
		 * made, while the file it falls back to is right there. Without created keys it fails
		 * and stays queued, as the copy may be fixed or come back.
		 */
		BuiltBytes BuildSettingsFromPacnew(PendingItem& item, QueueReport& report)
		{
			BuiltBytes const fromCopy = BuildFromPacnew(item, report);
			if (fromCopy.result != BuildResult::SourceRefused || item.createdKeys.empty())
			{
				return fromCopy;
			}

			// Named as the copy stands now, for the sentence of any edit the file leaves out
			LogInfo("Creating %s from the declaration's keys: %s.", item.targetPath.c_str(), fromCopy.failureWords.c_str());
			bool const isCopyGone = GetPathState(PacnewPathOf(item.targetPath)) == PathState::Missing;
			return BuildFromCreatedKeys(item, isCopyGone ? SwitchAloneCause::CopyGone : SwitchAloneCause::CopyUnusable, report);
		}

		/**
		 * The bytes for an item that switches its DLL, alone or beside settings edits, created
		 * from its _sc4pacnew copy (6.5): from the copy when it is usable and the switch is
		 * written into it and reads back. Else, so a switch is never stuck on its copy, which
		 * would fail it at every start and close, the file is made as when the copy is gone:
		 * from the declaration's keys when the item kept them (CreateFile=Declaration), else
		 * from the switch alone, [Admin] and Enabled, as for a DLL without a copy, any settings
		 * edits beside it left out (CreateTarget drops them). Switched off, the DLL needs none
		 * of the settings the copy held; switched on again later, the file made here is edited
		 * in place. Only a copy that cannot be read now waits for a later try, as it may give
		 * the file whole then.
		 */
		BuiltBytes BuildSwitchFromPacnew(PendingItem& item, QueueReport& report)
		{
			std::string const pacnewPath = PacnewPathOf(item.targetPath);
			std::string const pacnewName(FileNameOf(pacnewPath));
			FileRead const pacnew = ReadWholeFile(pacnewPath);
			if (CanReadWorkLater(pacnew))
			{
				BuiltBytes waiting;
				waiting.result = BuildResult::SourceNotRead;
				waiting.failureWords = pacnewName + " could not be read (" + DescribeReadFailureInsideBrackets(pacnew) + ")";
				return waiting;
			}

			// Why the copy cannot give the file, for the log line of the fallback below
			std::string whyNotFromCopy;
			if (pacnew.result != FileReadResult::Read)
			{
				whyNotFromCopy = pacnewName + " could not be read (" + DescribeReadFailureInsideBrackets(pacnew) + ")";
			}
			else if (!IsPacnewUsable(pacnew.bytes))
			{
				whyNotFromCopy = pacnewName + " holds UTF-16 or NUL bytes, or a byte order mark hides its [Admin] from the game";
			}
			else
			{
				// Built on a copy of the item, so the fallback starts from the item as queued,
				// and a switch the editor refuses in the copy names no problem for a file that
				// is then made without the copy. A settings edit the copy refuses beside a
				// switch it takes is dropped with its sentence, as from any copy. The switch
				// must still be there: a copy that refuses it ([Admin] twice, say) would make a
				// file that leaves the DLL loading, the player's switch lost.
				PendingItem attempt = item;
				QueueReport attemptReport;
				BuiltBytes built = BuildEditedBytes(attempt, pacnewPath, pacnew.bytes, attemptReport);
				if (built.result == BuildResult::Built && HasSwitch(attempt))
				{
					item = std::move(attempt);
					report.problems.insert(report.problems.end(), attemptReport.problems.begin(), attemptReport.problems.end());
					return built;
				}

				bool const isSwitchRefused = built.result == BuildResult::Built || built.result == BuildResult::Emptied;
				whyNotFromCopy = isSwitchRefused ? "the switch cannot be written into " + pacnewName : built.failureWords;
			}

			// The created keys first, as for a copy gone (PlanFlush): a whole settings file
			// rather than a bare [Admin] one, which breaks a mod like SC4AutoSave once it is
			// switched on again. The switch is never left out, so such an item is never emptied.
			SwitchAloneCause const cause = (pacnew.result == FileReadResult::Missing) ? SwitchAloneCause::CopyGone : SwitchAloneCause::CopyUnusable;
			if (!item.createdKeys.empty())
			{
				LogInfo("Creating %s from the declaration's keys: %s.", item.targetPath.c_str(), whyNotFromCopy.c_str());
				return BuildFromCreatedKeys(item, cause, report);
			}

			LogInfo("Creating %s from its switch alone: %s.", item.targetPath.c_str(), whyNotFromCopy.c_str());
			BuiltBytes fallback;
			fallback.result = BuildResult::Built;
			fallback.bytes = BuildCreatedFile(MakeSwitchAlone(item), FlushAction::CreateFromEdits);
			fallback.switchAloneCause = cause;
			return fallback;
		}

		/**
		 * Why a creation from the edits holds the item's switch alone (PlanItemFlush plans it):
		 * the switch's own source, a loader ini removed since Accept, or sc4pac's copy gone
		 * with no created keys to fall back to.
		 */
		SwitchAloneCause FindFromEditsCause(PendingItem const& item)
		{
			switch (item.source)
			{
			case CreationSource::Edits:
				return SwitchAloneCause::FromEdits;

			case CreationSource::None:
				return SwitchAloneCause::TargetGone;

			case CreationSource::Pacnew:
			case CreationSource::Declaration:
				break;
			}

			return SwitchAloneCause::CopyGone;
		}

		/**
		 * The bytes a queued creation writes (6.3): the current _sc4pacnew copy with the edits
		 * applied, for an item with the DLL's switch the fallback above, else the created keys
		 * for a copy no try can read; the file BuildCreatedFile makes from the created keys,
		 * edits of keys the mod does not want added left out; or the switch alone for a
		 * creation from the edits. The item keeps the edits a file of the switch alone leaves
		 * out, and the bytes say so (switchAloneCause): the caller drops them once Pending.ini
		 * is saved without them (CreateTarget, RewriteTornCreation).
		 */
		BuiltBytes BuildCreationBytes(PendingItem& item, FlushAction action, QueueReport& report)
		{
			if (action == FlushAction::CreateFromPacnew)
			{
				return HasSwitch(item) ? BuildSwitchFromPacnew(item, report) : BuildSettingsFromPacnew(item, report);
			}

			// From the created keys: the item's own source, or for one that was to be made from
			// sc4pac's copy, the fallback PlanFlush takes when the copy is gone
			if (action != FlushAction::CreateFromEdits)
			{
				SwitchAloneCause const cause = (item.source == CreationSource::Pacnew) ? SwitchAloneCause::CopyGone : SwitchAloneCause::None;
				return BuildFromCreatedKeys(item, cause, report);
			}

			// From the edits: the switch's own source, or an item whose copy or loader ini is
			// gone, planned so by PlanItemFlush rather than dropped
			BuiltBytes built;
			built.result = BuildResult::Built;
			built.bytes = BuildCreatedFile(MakeSwitchAlone(item), action);
			built.switchAloneCause = FindFromEditsCause(item);
			return built;
		}

		/** Notes a write Windows put in the VirtualStore, for the Options API page (6.3). */
		void NoteVirtualStore(IniWriteReport const& written, std::string const& targetPath, QueueReport& report)
		{
			if (written.isInVirtualStore)
			{
				report.virtualStoreFiles.push_back(std::string(FileNameOf(targetPath)));
			}
		}

		/**
		 * Writes an item into its existing target in place (6.2), as the flush does whatever
		 * the item meant to create it from (G11). A target holding every edit already is not
		 * written, so a mod watching its file time sleeps on (rule 8).
		 */
		ItemResult EditTargetInPlace(IniFileWriter& writer, PendingItem& item, QueueReport& report)
		{
			FileRead const target = ReadWholeFile(item.targetPath);
			if (target.result != FileReadResult::Read)
			{
				LogWarn("Not saved %s: it could not be read (%s), so the change stays queued.", item.targetPath.c_str(), DescribeReadFailureInsideBrackets(target).c_str());
				return ItemResult::Failed;
			}

			BuiltBytes const built = BuildEditedBytes(item, item.targetPath, target.bytes, report);
			switch (built.result)
			{
			case BuildResult::Built:
				break;

			case BuildResult::Emptied:
				return ItemResult::Emptied;

			case BuildResult::SourceNotRead:
			case BuildResult::SourceRefused:
			case BuildResult::NotReadBack:
				LogWarn("Not saved %s: %s, so nothing was written and the change stays queued.", item.targetPath.c_str(), built.failureWords.c_str());
				return ItemResult::Failed;
			}

			if (built.bytes == target.bytes)
			{
				LogInfo("%s holds the queued changes already, so it was not written.", item.targetPath.c_str());
				return ItemResult::Written;
			}

			// The writer logs the write, its backups and any failure with the Windows error. An
			// unfinished earlier save (UnfinishedWrite) fails it too, and it waits like any other.
			IniWriteReport const written = writer.WriteInPlace(item.targetPath, target.bytes, built.bytes);
			if (written.outcome != IniWriteOutcome::Written)
			{
				LogWarn("Not saved %s: %s. The change stays queued.", item.targetPath.c_str(), written.reason.c_str());
				return ItemResult::Failed;
			}

			NoteVirtualStore(written, item.targetPath, report);
			return ItemResult::Written;
		}

		/**
		 * Creates an item's missing target (6.3). A file of that name that appeared after the
		 * check is never written over by a creation: the item is written into it in place
		 * instead, once, as the flush would have done had it been there already.
		 *
		 * A file made from the switch alone leaves the item's settings edits out. Pending.ini is
		 * saved without them first (SaveSwitchAlone), so they are gone before the file is
		 * there: written after, a save that fails or a crash would leave them listed, and the
		 * next start, finding the bare file, would write them into it in place, making the
		 * partial settings file the switch alone avoids. A save that fails creates nothing this
		 * time, the item failing whole, so nothing the player asked for is lost. Saved, the
		 * edits are dropped for good, whatever the creation does next.
		 */
		ItemResult CreateTarget(IniFileWriter& writer, QueueStore& store, PendingItem& item, FlushAction action, QueueReport& report)
		{
			BuiltBytes const built = BuildCreationBytes(item, action, report);
			switch (built.result)
			{
			case BuildResult::Built:
				break;

			case BuildResult::Emptied:
				return ItemResult::Emptied;

			case BuildResult::SourceNotRead:
			case BuildResult::SourceRefused:
			case BuildResult::NotReadBack:
				LogWarn("Not created %s: %s, so the change stays queued.", item.targetPath.c_str(), built.failureWords.c_str());
				return ItemResult::Failed;
			}

			// The item as queued, for the sentence about what the file leaves out
			PendingItem const queued = item;
			bool const isLeavingOut = built.switchAloneCause != SwitchAloneCause::None && HasLeftOutEdits(item);
			if (isLeavingOut)
			{
				std::string reason;
				if (!SaveSwitchAlone(store, item.targetPath, reason))
				{
					report.problems.push_back(std::string(FileNameOf(item.targetPath)) + " was not created this time, as Pending.ini could not be saved first: " + reason + ".");
					LogWarn("Not created %s: it is made with the switch alone, and Pending.ini could not be saved without the settings changes it leaves out first (%s). The change stays queued whole.", item.targetPath.c_str(), reason.c_str());
					return ItemResult::Failed;
				}

				// The item counts only what is written from here on, and nothing waits for a
				// file made without its settings edits
				LogLeftOutEdits(item, DescribeSwitchAloneCause(queued, built.switchAloneCause));
				item = MakeSwitchAlone(item);
			}

			IniWriteReport const created = writer.Create(item.targetPath, built.bytes);
			if (created.outcome == IniWriteOutcome::AlreadyExists)
			{
				LogInfo("%s appeared before it could be created, so the queued changes go into it in place.", item.targetPath.c_str());
				if (isLeavingOut)
				{
					NoteLeftOutDropped(queued, built.switchAloneCause, report);
				}

				return EditTargetInPlace(writer, item, report);
			}

			if (created.outcome != IniWriteOutcome::Written)
			{
				LogWarn("Not created %s: %s. The change stays queued.", item.targetPath.c_str(), created.reason.c_str());
				if (isLeavingOut)
				{
					NoteLeftOutDropped(queued, built.switchAloneCause, report);
				}

				return ItemResult::Failed;
			}

			if (built.switchAloneCause != SwitchAloneCause::None)
			{
				NoteSwitchAloneCreated(queued, built.switchAloneCause, report);
			}

			NoteVirtualStore(created, item.targetPath, report);
			return ItemResult::Written;
		}

		/**
		 * The page's sentence for an item dropped because its file is missing and nothing may
		 * make it.
		 */
		std::string DescribeSourceGone(PendingItem const& item)
		{
			std::string const fileName(FileNameOf(item.targetPath));
			if (item.source == CreationSource::Pacnew)
			{
				return fileName + " is missing, and " + std::string(FileNameOf(PacnewPathOf(item.targetPath))) + ", which it was to be created from, is gone too, so the changes waiting for it were dropped.";
			}

			// A creation from the edits that holds no switch: such a file is made only to switch
			// its mod (6.5), never from settings edits alone
			if (item.source == CreationSource::Edits)
			{
				return fileName + " is missing, and SC4 Options API may only create it to switch the mod, so the settings changes waiting for it were dropped.";
			}

			return fileName + " is gone, so the changes waiting for it were dropped.";
		}

		/**
		 * The flush's plan for an item (6.3, G11), with two exceptions for the DLL's switch
		 * (6.5). An item that switches its DLL is created from the switch alone rather than
		 * dropped when nothing else may make its file: its _sc4pacnew copy gone with no created
		 * keys to fall back to. Dropping it would lose a switch off the player asked for, and
		 * the DLL would go on loading without a loader ini. Any settings edits beside the
		 * switch are dropped then, as there is nothing left to make the settings file from
		 * (CreateTarget, which saves Pending.ini without them first). A loader ini that was
		 * there to be edited in place at Accept and is removed since is made again only for a
		 * switch off: from sc4pac's copy when there is one (BuildSwitchFromPacnew, which falls
		 * back to the switch alone), as 6.5 makes a missing loader ini, else from the switch
		 * alone. A switch on needs no file, as a DLL without a loader ini loads, so it goes
		 * with the item, which IsSwitchEditHeld would also call held. And a creation from the
		 * edits that holds no switch is dropped, as such a file is made only to switch its mod:
		 * settings edits alone would make a partial settings file.
		 */
		FlushAction PlanItemFlush(PendingItem const& item, FlushFacts const& facts)
		{
			FlushAction const action = PlanFlush(item, facts);
			if (action == FlushAction::DropSourceGone && item.source == CreationSource::Pacnew && HasSwitch(item))
			{
				LogInfo("%s is gone, so %s is created from its switch alone.", PacnewPathOf(item.targetPath).c_str(), item.targetPath.c_str());
				return FlushAction::CreateFromEdits;
			}

			if (action == FlushAction::DropSourceGone && item.source == CreationSource::None && IsSwitchingOff(item))
			{
				if (facts.isPacnewPresent)
				{
					LogInfo("%s was removed since its changes were queued, so it is created from %s to switch its DLL off.", item.targetPath.c_str(), PacnewPathOf(item.targetPath).c_str());
					return FlushAction::CreateFromPacnew;
				}

				LogInfo("%s was removed since its changes were queued, so it is created from its switch alone.", item.targetPath.c_str());
				return FlushAction::CreateFromEdits;
			}

			if (action == FlushAction::CreateFromEdits && !HasSwitch(item))
			{
				return FlushAction::DropSourceGone;
			}

			return action;
		}

		/**
		 * Keeps an item queued because Windows could not say whether one of its files is there
		 * (access denied on a folder above, a network that did not answer): taken as missing,
		 * it would drop the player's change for good, or create a file over one.
		 */
		ItemResult KeepUnchecked(PendingItem const& item, std::string const& uncheckedPath)
		{
			LogWarn("Not saved %s: whether %s is there could not be checked, so the change stays queued.", item.targetPath.c_str(), uncheckedPath.c_str());
			return ItemResult::Failed;
		}

		/**
		 * Writes one queued item as the flush does (6.3, G11): its facts first, then
		 * PlanFlush. The store is the one applying it, whose Pending.ini a creation from the
		 * switch alone saves first (CreateTarget).
		 */
		ItemResult WriteItem(IniFileWriter& writer, QueueStore& store, PendingItem& item, QueueReport& report)
		{
			// Whether each file is there, by what Windows says. A DLL gone drops the item
			// whatever else holds, so only a DLL that is there needs the target checked, and only
			// a missing target created from sc4pac's copy needs that copy checked.
			FlushFacts facts;
			PathState const dllState = GetPathState(item.dllPath);
			if (dllState == PathState::Unknown)
			{
				return KeepUnchecked(item, item.dllPath);
			}

			facts.isDllPresent = dllState == PathState::Present;
			PathState const targetState = GetPathState(item.targetPath);
			if (facts.isDllPresent && targetState == PathState::Unknown)
			{
				return KeepUnchecked(item, item.targetPath);
			}

			facts.isTargetPresent = targetState == PathState::Present;
			std::string const pacnewPath = PacnewPathOf(item.targetPath);
			PathState const pacnewState = GetPathState(pacnewPath);
			bool const isPacnewAsked = facts.isDllPresent && !facts.isTargetPresent && item.source == CreationSource::Pacnew;
			if (isPacnewAsked && pacnewState == PathState::Unknown)
			{
				return KeepUnchecked(item, pacnewPath);
			}

			facts.isPacnewPresent = pacnewState == PathState::Present;
			FlushAction const action = PlanItemFlush(item, facts);
			switch (action)
			{
			case FlushAction::DropDllGone:
				report.droppedForMissingDll.push_back(std::string(FileNameOf(item.dllPath)));
				LogInfo("Dropped the queued changes for %s: %s is no longer installed.", item.targetPath.c_str(), item.dllPath.c_str());
				return ItemResult::Dropped;

			case FlushAction::DropSourceGone:
				report.problems.push_back(DescribeSourceGone(item));
				LogWarn("Dropped the queued changes for %s: the file is missing and there is nothing left to create it from.", item.targetPath.c_str());
				return ItemResult::Dropped;

			case FlushAction::EditInPlace:
				return EditTargetInPlace(writer, item, report);

			case FlushAction::CreateFromPacnew:
			case FlushAction::CreateFromDeclaration:
			case FlushAction::CreateFromEdits:
				return CreateTarget(writer, store, item, action, report);
			}

			// An action no enumerator names: the item is kept untouched for a later version
			return ItemResult::Failed;
		}

		/**
		 * Puts an item into the queue that stays, unmerged. It came from the queue held, so
		 * Pending.ini can always give it back; a refusal would lose it, so it is said aloud.
		 * False when it was refused.
		 */
		bool KeepItem(PendingWrites& remaining, PendingItem const& item, QueueReport& report)
		{
			NothingHeld state;
			if (remaining.Add(item, state))
			{
				return true;
			}

			report.problems.push_back("The changes waiting for " + std::string(FileNameOf(item.targetPath)) + " could not be kept in Pending.ini, so they were dropped.");
			LogError("The queued changes for %s could not be kept in the queue, so they were dropped.", item.targetPath.c_str());
			return false;
		}

		/**
		 * Counts and logs the edits held back at the start as waiting for this session's close
		 * (6.3, after a crash), once they are truly kept: a held edit whose item was dropped
		 * waits for nothing, and counting it would make the start's summary say otherwise.
		 */
		void NoteHeld(PendingItem const& held, QueueReport& report)
		{
			report.heldChanges += held.edits.size();
			LogInfo("%s did not load at this start, so switching it on in %s waits for the game to close.", held.dllPath.c_str(), held.targetPath.c_str());
		}

		/** Keeps the edits held back at the start as an item of their own, counted as held. */
		void KeepHeld(PendingWrites& remaining, PendingItem const& held, QueueReport& report)
		{
			if (KeepItem(remaining, held, report))
			{
				NoteHeld(held, report);
			}
		}

		/** Whether a build gave bytes a creation can be made whole from. */
		bool IsBuilt(BuiltBytes const& built)
		{
			return built.result == BuildResult::Built || built.result == BuildResult::Emptied;
		}

		/** Whether a byte is NUL, for std::all_of. */
		bool IsNulByte(char byte)
		{
			return byte == '\0';
		}

		/**
		 * Whether a torn creation's file holds NUL bytes alone, and no more of them than the
		 * record's length: what a power cut leaves where written bytes should be, which
		 * DecideTornWrite's own comment says only the length can recognise (WriteJournal.cpp).
		 * No comparison of bytes takes it for the start of the creation, and the editor
		 * refuses NUL bytes, so left for an in-place write it would fail at every start and
		 * close, a switch in it never made.
		 */
		bool IsZeroFilled(std::string_view foundBytes, uint64_t recordLength)
		{
			return foundBytes.size() <= recordLength && std::all_of(foundBytes.begin(), foundBytes.end(), IsNulByte);
		}

		/**
		 * Whether found bytes are the start of the file an item that was to be made from
		 * sc4pac's copy got from its created keys instead (BuildFromCreatedKeys), as the close
		 * makes it from the whole item, or the start's Apply from the part it writes now, an
		 * Enabled=true held back. The copy may be back by the next start, and the bytes built
		 * again then come from it, so only this tells such a torn file from one put there
		 * since. Taken for a foreign file, it would be edited in place with the edits alone,
		 * every created key past the tear lost.
		 */
		bool IsStartOfCreatedKeysFile(PendingItem const& whole, PendingItem const& now, std::string_view foundBytes)
		{
			if (whole.source != CreationSource::Pacnew || whole.createdKeys.empty())
			{
				return false;
			}

			return BuildCreatedFile(WithoutUnaddableEdits(whole), FlushAction::CreateFromDeclaration).starts_with(foundBytes)
				|| BuildCreatedFile(WithoutUnaddableEdits(now), FlushAction::CreateFromDeclaration).starts_with(foundBytes);
		}

		/**
		 * Plans and builds a creation as the flush would for an item whose target is missing
		 * and whose DLL is there (6.3). A plan that creates nothing (its source gone, nothing
		 * to fall back to) builds nothing, which counts as a source no try can read.
		 */
		BuiltBytes BuildMissingTarget(PendingItem& item, FlushFacts const& facts, QueueReport& report)
		{
			FlushAction const action = PlanItemFlush(item, facts);
			bool const isCreation = action == FlushAction::CreateFromPacnew || action == FlushAction::CreateFromDeclaration || action == FlushAction::CreateFromEdits;
			if (!isCreation)
			{
				BuiltBytes nothing;
				nothing.result = BuildResult::SourceRefused;
				return nothing;
			}

			return BuildCreationBytes(item, action, report);
		}

		/**
		 * Writes a creation the last session left half done again, from its queued item (6.3,
		 * torn writes), and gives back the queue without that item. False, with the queue
		 * unchanged but for an item reduced to its switch (below), when it was not written; a
		 * problem sentence then says why, and the record stays for the next start when what
		 * the creation needs cannot be read or saved now, or goes when nothing could ever make
		 * the file again.
		 *
		 * A torn creation is the start of the bytes it was to write, so a file that is not the
		 * start of the bytes built again now was put there since the game stopped: most likely
		 * the player renamed X_sc4pacnew.ini over it, as sc4pac's notes ask. It is left as it is
		 * and the record goes, a problem sentence says so, and the queued item, whole, edits it
		 * in place at the flush as any file that is there (G11). Rewriting it would replace the
		 * mod's own settings with a bare [Admin] file whenever the copy it was to be made from
		 * is gone. Other bytes count as the creation's start too, whatever became of sc4pac's
		 * copy since: those the close builds for the whole item; for an item with the DLL's
		 * switch, the file of its switch alone (6.5); for one that was to be made from the copy
		 * and kept created keys, the file those make (IsStartOfCreatedKeysFile); and NUL bytes
		 * alone, a power cut's (IsZeroFilled). A copy back by now then makes it whole from the
		 * copy, rather than leaving a bare or partial start for the item's edits to be written
		 * into.
		 *
		 * Recovery runs at the start, inside the game's loader, so the item is split as Apply
		 * at the start splits it, as though its DLL were not listed: an Enabled=true for the
		 * DLL whose loader ini this is stays queued, and Apply then writes it now or holds it
		 * for the close by the COM's list. Rewritten with it, a DLL the loader passed already
		 * would stay unloaded but enabled until the first file name change mid-session. That
		 * holds for a file of the switch alone too, which is then made without its switch on.
		 *
		 * A file made whole from the switch alone leaves the item's settings edits out, as at
		 * the close (CreateTarget): Pending.ini is saved with the item reduced to its switch
		 * before the file is written, so the edits never go into the bare file later. A save
		 * that fails keeps the record and writes nothing. A file left as not this creation's
		 * keeps the item whole, as the file there may well take its settings. What building
		 * the bytes said of the item's edits (an edit the copy refuses, a key the mod does not
		 * want added) is told only once the file is written, as only then do those edits
		 * leave the queue.
		 */
		bool RewriteTornCreation(IniFileWriter& writer, QueueStore& store, JournalRecord const& record, std::string const& foundBytes, QueueReport& report, PendingWrites& outQueue)
		{
			std::string const fileName(FileNameOf(record.targetPath));
			std::string const journalPath = writer.GetJournalPath();

			// The found length for the log, whose %llu takes an unsigned long long: a size_t is
			// at most that wide, so the value is kept whole
			unsigned long long const foundLength = static_cast<unsigned long long>(foundBytes.size());

			// A copy of the queue held, as saving the item reduced below replaces the store's,
			// and the item found in it must stay where it is
			PendingWrites const queue = store.GetQueue();

			// The item the creation was made for, by the path as NTFS compares names
			PendingItem const* queued = nullptr;
			for (PendingItem const& item : queue.GetItems())
			{
				if (IsSamePathText(item.targetPath, record.targetPath))
				{
					queued = &item;
					break;
				}
			}

			// Without it nothing says what the file should hold. It is left as it is, and the
			// record goes, as keeping it would repeat this at every start.
			if (queued == nullptr)
			{
				report.problems.push_back(fileName + " was being created when the game stopped, and the change it was made for is no longer queued, so it was left as it is. It may be incomplete.");
				LogWarn("%s was being created when the game stopped, but no queued item names it, so it was left as it is (intended %llu bytes, found %llu).", record.targetPath.c_str(), record.length, foundLength);
				ForgetRecord(journalPath);
				return false;
			}

			// The part written now, and an Enabled=true held back with the rest of the queue
			PendingItem const whole = *queued;
			PendingItem now;
			PendingItem held;
			bool const isHolding = SplitForStart(whole, false, now, held);

			// Judged before the builds below, which may drop edits from the part written now
			bool const isStartOfCreatedKeys = IsStartOfCreatedKeysFile(whole, now, foundBytes);

			// Built as the creation would build it, the torn file taken as missing, and the DLL
			// as present: the file is there half made, and making it whole is what the record
			// is kept for, whatever became of the DLL since. A copy Windows cannot say is there
			// may be there: the record waits for a start that can tell.
			std::string const pacnewPath = PacnewPathOf(whole.targetPath);
			PathState const pacnewState = GetPathState(pacnewPath);
			FlushFacts facts;
			facts.isDllPresent = true;
			facts.isTargetPresent = false;
			facts.isPacnewPresent = pacnewState == PathState::Present;

			// What the close builds for the whole item, which alone tells a file made from the
			// switch alone: the part written now may have lost its switch to the hold. Built on
			// its own copy, with its sentences kept out of the report, as the part written now
			// is built again below when the two differ. The part written now keeps its
			// sentences aside too, until the file is written (above).
			BuiltBytes built;
			BuiltBytes closeBuilt;
			QueueReport buildReport;
			if (whole.source == CreationSource::Pacnew && pacnewState == PathState::Unknown)
			{
				built.result = BuildResult::SourceNotRead;
				built.failureWords = "whether " + std::string(FileNameOf(pacnewPath)) + " is there could not be checked";
			}
			else if (!isHolding)
			{
				built = BuildMissingTarget(now, facts, buildReport);
				closeBuilt = built;
			}
			else
			{
				PendingItem closeItem = whole;
				QueueReport closeReport;
				closeBuilt = BuildMissingTarget(closeItem, facts, closeReport);
				if (closeBuilt.switchAloneCause != SwitchAloneCause::None)
				{
					// The file the close made, without the switch on the hold keeps back: the
					// comment line alone when that switch was the item's only one
					built.result = BuildResult::Built;
					built.bytes = BuildCreatedFile(MakeSwitchAlone(now), FlushAction::CreateFromEdits);
					built.switchAloneCause = closeBuilt.switchAloneCause;
				}
				else
				{
					built = BuildMissingTarget(now, facts, buildReport);
				}
			}

			// What it is made from cannot be read now: the record stays, so the next start makes
			// it whole, and nothing edits the half-made file in place meanwhile
			if (built.result == BuildResult::SourceNotRead)
			{
				report.problems.push_back(fileName + " was being created when the game stopped, and " + built.failureWords + ". " + std::string(RECORD_KEPT_SENTENCE));
				LogWarn("%s was being created when the game stopped, and %s, so its write record stays for the next start.", record.targetPath.c_str(), built.failureWords.c_str());
				return false;
			}

			// Nothing can make it again as it is. An emptied build still makes the file whole:
			// it is there half made already, and its source with the required keys is what the
			// creation would have left.
			if (!IsBuilt(built))
			{
				report.problems.push_back(fileName + " was being created when the game stopped, and SC4 Options API could not make it again from the queued change, so it was left as it is. It may be incomplete.");
				LogError("%s was being created when the game stopped and could not be built again from its queued item, so it was left as it is.", record.targetPath.c_str());
				ForgetRecord(journalPath);
				return false;
			}

			// Whether the file there is the start of what this creation writes (above)
			bool const isStartOfBuilt = built.bytes.starts_with(foundBytes);
			bool const isStartOfClose = IsBuilt(closeBuilt) && closeBuilt.bytes.starts_with(foundBytes);
			bool const isStartOfSwitchAlone = HasSwitch(whole) && BuildCreatedFile(MakeSwitchAlone(whole), FlushAction::CreateFromEdits).starts_with(foundBytes);
			bool const isTornStart = isStartOfBuilt || isStartOfClose || isStartOfSwitchAlone || isStartOfCreatedKeys || IsZeroFilled(foundBytes, record.length);

			// Not the start of what it would be made of: someone put this file there since the
			// game stopped, so it is theirs. The record goes, and the item, still queued whole,
			// edits it in place at the flush. Its settings edits stay even when the file built
			// now would be the switch alone: that file is not the one there, and the one there,
			// sc4pac's copy renamed over it, say, takes them as any file there does.
			if (!isTornStart)
			{
				report.problems.push_back(fileName + " was being created when the game stopped, and the file there now is not the one it was making, so it was left as it is, and the waiting changes are made in it instead.");
				LogWarn("%s was being created when the game stopped, but it does not hold the start of the file the creation makes (intended %llu bytes, found %llu), so it was put there since and was left as it is. Its queued changes are made in it in place.", record.targetPath.c_str(), record.length, foundLength);
				ForgetRecord(journalPath);
				return false;
			}

			// The item's settings edits go before the file is made whole from the switch alone:
			// saved so first, or nothing is done this start
			SwitchAloneCause const cause = built.switchAloneCause;
			bool const isLeavingOut = cause != SwitchAloneCause::None && HasLeftOutEdits(whole);
			if (isLeavingOut)
			{
				std::string reason;
				if (!SaveSwitchAlone(store, whole.targetPath, reason))
				{
					report.problems.push_back(fileName + " was being created when the game stopped, and Pending.ini could not be saved first: " + reason + ". " + std::string(RECORD_KEPT_SENTENCE));
					LogWarn("%s was being created when the game stopped, and Pending.ini could not be saved without the settings changes its file of the switch alone leaves out (%s), so its write record stays for the next start.", record.targetPath.c_str(), reason.c_str());
					return false;
				}

				LogLeftOutEdits(whole, DescribeSwitchAloneCause(whole, cause));
			}

			// The writer replaces the record with one for these bytes first, and removes it once
			// they read back. On a failure it keeps it for the next start, and meanwhile writes
			// nothing else (UnfinishedWrite), so the record is never replaced by another write.
			IniWriteReport const written = writer.RewriteCreation(record.targetPath, built.bytes);
			if (written.outcome != IniWriteOutcome::Written)
			{
				report.problems.push_back(fileName + " was being created when the game stopped, and writing it again failed: " + written.reason + ". It may be incomplete. " + std::string(RECORD_KEPT_SENTENCE));
				if (isLeavingOut)
				{
					NoteLeftOutDropped(whole, cause, report);
				}

				LogError("%s was being created when the game stopped, and writing it again failed: %s. Its write record stays for the next start.", record.targetPath.c_str(), written.reason.c_str());
				return false;
			}

			// What the build said of the edits written now holds from here: they leave the queue
			report.problems.insert(report.problems.end(), buildReport.problems.begin(), buildReport.problems.end());

			// Made whole from its switch alone, as the creation it repairs was: said as the close
			// would have said it, and counted as what was written
			PendingItem writtenPart = now;
			if (cause != SwitchAloneCause::None)
			{
				writtenPart = MakeSwitchAlone(now);
				NoteSwitchAloneCreated(whole, cause, report);
			}

			report.savedChanges += CountItemChanges(writtenPart);
			NoteVirtualStore(written, record.targetPath, report);
			LogWarn("%s was being created when the game stopped; wrote it again from its queued change (intended %llu bytes, found %llu).", fileName.c_str(), record.length, foundLength);

			// The item leaves the queue, but for the part held back
			outQueue = queue;
			outQueue.Remove(whole.targetPath);
			if (isHolding)
			{
				KeepItem(outQueue, held, report);
			}

			return true;
		}
	}

	//// Public API

	QueueStore::QueueStore(IniFileWriter& writer) : writer(writer)
	{
	}

	std::string QueueStore::GetQueuePath(void) const
	{
		return JoinStatePath(writer.GetStateFolder(), QUEUE_FILE_NAME);
	}

	bool QueueStore::Load(QueueReport& report)
	{
		// Whatever happens below, the queue held is only what this read gives
		queue = PendingWrites();
		isReadOnly = false;
		isFileBehind = false;

		std::string const path = GetQueuePath();
		FileRead const read = ReadQueueFile(path);
		if (read.result == FileReadResult::Missing)
		{
			LogDebug("No queue at %s: nothing waits from the last session.", path.c_str());
			return true;
		}

		// Held by another program, denied, or failing otherwise even after a few tries: the
		// queue is likely whole, so it is kept where it is for the next start, and nothing this
		// session may overwrite it (6.3)
		if (CanReadWorkLater(read))
		{
			std::string const words = DescribeReadFailureInsideBrackets(read);
			isReadOnly = true;
			report.problems.push_back("Pending.ini could not be read (" + words + "), so the changes in it wait for the next start, and no change can be queued until then.");
			LogWarn("%s could not be read (%s), so it stays as it is for the next start, and nothing replaces it this session.", path.c_str(), words.c_str());
			return false;
		}

		// Over 1 MiB, which no queue this plugin saves reaches (PendingWrites::Add)
		if (read.result != FileReadResult::Read)
		{
			SetAsideQueue(path, JoinStatePath(writer.GetStateFolder(), UNREADABLE_QUEUE_FILE_NAME), DescribeReadFailureInsideBrackets(read), report);
			return false;
		}

		// An item Load skips is named in its problems while the rest is kept: one damaged
		// item costs that item, not the queue
		PendingWrites loaded;
		std::vector<std::string> problems;
		if (loaded.Load(read.bytes, problems))
		{
			for (std::string const& problem : problems)
			{
				report.problems.push_back("Pending.ini, " + problem + ".");
				LogWarn("%s, %s.", path.c_str(), problem.c_str());
			}

			queue = std::move(loaded);
			LogInfo("Read %s: changes for %zu %s wait from the last session.", path.c_str(), queue.GetItems().size(), FilesWord(queue.GetItems().size()));
			return true;
		}

		// The text Load gives for a whole refusal is for the log; the page names it plainly
		for (std::string const& problem : problems)
		{
			LogWarn("%s (%s).", problem.c_str(), path.c_str());
		}

		SetAsideQueue(path, JoinStatePath(writer.GetStateFolder(), UNREADABLE_QUEUE_FILE_NAME), "it is not a queue SC4 Options API can read", report);
		return false;
	}

	bool QueueStore::IsReadOnly(void) const
	{
		return isReadOnly;
	}

	bool QueueStore::IsFileBehind(void) const
	{
		return isFileBehind;
	}

	PendingWrites const& QueueStore::GetQueue(void) const
	{
		return queue;
	}

	bool QueueStore::Replace(PendingWrites const& newQueue, std::string& outReason)
	{
		// Pending.ini could not be read at the start, so the queue held does not hold what the
		// file does: saving it would lose the changes the file keeps for the next start
		std::string const path = GetQueuePath();
		if (isReadOnly)
		{
			outReason = READ_ONLY_REASON;
			LogWarn("Not saved %s: it could not be read when the game started, so it is kept as it is for the next start.", path.c_str());
			return false;
		}

		// An empty queue leaves no file, so the plugin's folder is not made for nothing and
		// the next start finds nothing to read. The IniFiles calls log their own failures.
		bool const isSaved = newQueue.IsEmpty() ? DeleteOwnFile(path, outReason) : ReplaceFileWhole(path, newQueue.Save(), outReason);
		if (!isSaved)
		{
			return false;
		}

		queue = newQueue;
		isFileBehind = false;
		LogDebug("Saved the queue: changes for %zu %s wait for the game to close.", queue.GetItems().size(), FilesWord(queue.GetItems().size()));
		return true;
	}

	bool QueueStore::SaveCloseReport(QueueReport const& report, std::string& outReason)
	{
		// Only what the next start's page must say: the counts are not kept, as failed items
		// stay queued and the start's own Apply reports them again
		outReason.clear();
		std::string const path = JoinStatePath(writer.GetStateFolder(), CLOSE_REPORT_FILE_NAME);
		if (report.droppedForMissingDll.empty() && report.virtualStoreFiles.empty() && report.problems.empty())
		{
			return true;
		}

		// A LastClose.ini still there was not taken at this start, as it could not be read
		// then: its entries go first, so the next start tells both closes. One that cannot be
		// read now either is kept as it is, and this close's entries are only in the log,
		// rather than replacing what an earlier close found unread.
		QueueReport kept;
		if (GetPathState(path) != PathState::Missing)
		{
			FileRead const earlier = ReadWholeFile(path);
			if (earlier.result != FileReadResult::Read || !LoadCloseReport(earlier.bytes, kept))
			{
				outReason = "LastClose.ini from an earlier close could not be read, so it was kept as it is";
				return false;
			}
		}

		std::string text(CLOSE_REPORT_START);
		size_t entryCount = 0;
		AppendCloseEntries(text, DROPPED_KEY, kept.droppedForMissingDll, entryCount);
		AppendCloseEntries(text, DROPPED_KEY, report.droppedForMissingDll, entryCount);
		AppendCloseEntries(text, VIRTUAL_STORE_KEY, kept.virtualStoreFiles, entryCount);
		AppendCloseEntries(text, VIRTUAL_STORE_KEY, report.virtualStoreFiles, entryCount);
		AppendCloseEntries(text, PROBLEM_KEY, kept.problems, entryCount);
		AppendCloseEntries(text, PROBLEM_KEY, report.problems, entryCount);
		if (entryCount == 0)
		{
			return true;
		}

		if (!ReplaceFileWhole(path, text, outReason))
		{
			return false;
		}

		LogInfo("Kept what the close found for the next start in %s (%zu %s).", path.c_str(), entryCount, entryCount == 1 ? "entry" : "entries");
		return true;
	}

	void QueueStore::TakeCloseReport(QueueReport& report)
	{
		std::string const path = JoinStatePath(writer.GetStateFolder(), CLOSE_REPORT_FILE_NAME);
		FileRead const read = ReadWholeFile(path);
		if (read.result == FileReadResult::Missing)
		{
			return;
		}

		// One that cannot be read now stays for the next start, which tells it then
		if (CanReadWorkLater(read))
		{
			LogWarn("%s could not be read (%s), so what the last close found waits for the next start.", path.c_str(), DescribeReadFailureInsideBrackets(read).c_str());
			return;
		}

		if (read.result == FileReadResult::Read && LoadCloseReport(read.bytes, report))
		{
			LogInfo("Read what the last close found from %s.", path.c_str());
		}
		else
		{
			LogWarn("%s is not a file SC4 Options API wrote, so it is deleted unread.", path.c_str());
		}

		// Told once: a file left behind would tell the same at every start
		std::string reason;
		if (!DeleteOwnFile(path, reason))
		{
			LogWarn("%s could not be deleted, so the next start tells what it holds again: %s.", path.c_str(), reason.c_str());
		}
	}

	void QueueStore::RecoverTornWrite(QueueReport& report)
	{
		std::string const journalPath = writer.GetJournalPath();
		FileRead const journal = ReadWholeFile(journalPath);
		if (journal.result == FileReadResult::Missing)
		{
			return;
		}

		// A record that cannot be read now may still name a file to repair: it stays for the
		// next start, and IniFileWriter writes nothing meanwhile, so no write replaces it
		if (CanReadWorkLater(journal))
		{
			std::string const words = DescribeReadFailureInsideBrackets(journal);
			report.problems.push_back("Writing.ini could not be read (" + words + "), so a file the game may have stopped writing halfway was not checked. " + std::string(RECORD_KEPT_SENTENCE));
			LogWarn("The write record %s could not be read (%s), so it stays for the next start, which checks the write it records.", journalPath.c_str(), words.c_str());
			return;
		}

		// Read and refused, or over 1 MiB: no record this plugin wrote, and it names no file to
		// check. It goes, or the same message would come at every start and no write would
		// ever be made again.
		JournalRecord record;
		if (journal.result != FileReadResult::Read || !LoadJournalRecord(journal.bytes, record))
		{
			std::string const reason = journal.result == FileReadResult::Read ? std::string("it is not a record SC4 Options API wrote") : DescribeReadFailureInsideBrackets(journal);
			report.problems.push_back("Writing.ini could not be read (" + reason + "), so a file the game may have stopped writing halfway was not checked.");
			LogWarn("The write record %s could not be read (%s), so the write it records was not checked.", journalPath.c_str(), reason.c_str());
			ForgetRecord(journalPath);
			return;
		}

		// Over 1 MiB, or a folder: no write of this plugin leaves either, as it writes at most
		// 1 MiB, in place over a file it read whole, so someone put it there since the game
		// stopped. It is kept, as TargetReplaced keeps a creation's file. Waiting for it to be
		// read would hold every write back at every start.
		FileRead const target = ReadWholeFile(record.targetPath);
		bool const isFolder = target.result == FileReadResult::Failed && IsFolderAt(record.targetPath);
		if (target.result == FileReadResult::TooLarge || isFolder)
		{
			LogWarn("%s is %s, which the write recorded for it never leaves, so it was put there since the game stopped and was left as it is.", record.targetPath.c_str(), isFolder ? "a folder" : "over 1 MiB");
			ForgetRecord(journalPath);
			return;
		}

		// What the target and its backup hold now. A target that is there but cannot be read
		// or hashed cannot be judged, and waits for the next start (DecideTornWrite).
		TornWriteFacts facts;
		facts.isTargetPresent = target.result != FileReadResult::Missing;
		if (target.result == FileReadResult::Read && HashBytesSha256(target.bytes, facts.targetSha256))
		{
			facts.wasTargetRead = true;
			facts.targetLength = target.bytes.size();
		}

		// The backup the record names, which is where the writer made it; a creation has none.
		// A check that fails counts as there: putting it back then reads it, and a failure
		// keeps the record, where taking it for gone would give the file up for good.
		facts.isBackupPresent = record.kind == JournalKind::Edit && GetPathState(record.backupPath) != PathState::Missing;

		std::string const fileName(FileNameOf(record.targetPath));
		switch (DecideTornWrite(record, facts))
		{
		case TornWriteAction::KeepTarget:
			LogInfo("%s holds the bytes meant for it, so its write finished before the game stopped.", record.targetPath.c_str());
			ForgetRecord(journalPath);
			return;

		case TornWriteAction::TargetMissing:
			LogInfo("%s is not there, so the write recorded for it has nothing to repair.", record.targetPath.c_str());
			ForgetRecord(journalPath);
			return;

		case TornWriteAction::RetryLater:
		{
			// Never overwritten blind, and the record stays: the backup or the queued item that
			// repairs it is still there for a start that can read it. A target read but not
			// hashed has no Windows error to name.
			std::string const readWords = target.result == FileReadResult::Read ? std::string("it could not be hashed") : DescribeReadFailureInsideBrackets(target);
			std::string problem = record.kind == JournalKind::Edit
				? fileName + " was being saved when the game stopped, and it cannot be read now (" + readWords + "). Its backup is " + record.backupPath + ". "
				: fileName + " was being created when the game stopped, and it cannot be read now (" + readWords + "). ";
			problem.append(RECORD_KEPT_SENTENCE);
			report.problems.push_back(problem);
			LogWarn("%s cannot be read now (%s), so its write record stays for the next start.", record.targetPath.c_str(), readWords.c_str());
			return;
		}

		case TornWriteAction::TargetReplaced:
			// The queued item, if any, edits it in place at the flush, as for any file there (G11)
			LogWarn("%s is longer than the creation recorded for it (intended %llu bytes, found %llu), so it was put there since the game stopped and was left as it is.", record.targetPath.c_str(), record.length, facts.targetLength);
			ForgetRecord(journalPath);
			return;

		case TornWriteAction::RestoreBackup:
		{
			// Holding its backup's bytes already, as after a write whose old bytes went back
			// but could not be checked (IniFiles.h, WriteInPlace): nothing stopped halfway and
			// nothing is put back, so the page says nothing of it
			FileRead const backup = ReadWholeFile(record.backupPath);
			if (backup.result == FileReadResult::Read && backup.bytes == target.bytes)
			{
				LogInfo("%s holds the version from before its write already, the bytes of %s.", record.targetPath.c_str(), record.backupPath.c_str());
				ForgetRecord(journalPath);
				return;
			}

			// The record stays until the backup is back, so a second crash puts it back again.
			// The writer's reason may hold brackets of its own, so it follows a colon.
			IniWriteReport const restored = writer.RestorePrevious(record.targetPath, record.backupPath);
			if (restored.outcome != IniWriteOutcome::Written)
			{
				report.problems.push_back(fileName + " was being saved when the game stopped, and putting back the version from before failed: " + restored.reason + ". It may be damaged; its backup is " + record.backupPath + ". " + std::string(RECORD_KEPT_SENTENCE));
				LogError("%s was being saved when the game stopped, and putting back %s failed: %s. Kept the write record, so the next start tries again.", record.targetPath.c_str(), record.backupPath.c_str(), restored.reason.c_str());
				return;
			}

			ForgetRecord(journalPath);
			report.restoredFiles.push_back(fileName);
			LogWarn("%s was being saved when the game stopped; put back the version from before (intended %llu bytes, found %llu).", fileName.c_str(), record.length, facts.targetLength);
			return;
		}

		case TornWriteAction::RewriteCreation:
		{
			// The queued item is what the file is made from, and Pending.ini could not be read:
			// the record waits for a start that can read it, rather than going for want of an
			// item the file still holds
			if (isReadOnly)
			{
				report.problems.push_back(fileName + " was being created when the game stopped, and the change it is made from is in Pending.ini, which could not be read. " + std::string(RECORD_KEPT_SENTENCE));
				LogWarn("%s was being created when the game stopped, and Pending.ini could not be read, so its write record stays for the next start.", record.targetPath.c_str());
				return;
			}

			// Saved here, as Apply does not follow when nothing else waits. A queue that cannot
			// be saved still loses the item in memory, so Apply does not write it twice. The
			// file keeps it as it was before the rewrite: whole for a file made from a copy or
			// the declaration, which the next start finds holding its edits and drops then;
			// reduced to its switch for a file made from the switch alone, saved so before the
			// rewrite (RewriteTornCreation), so no settings edit the file left out comes back to
			// be written into it.
			PendingWrites rest;
			if (!RewriteTornCreation(writer, *this, record, target.bytes, report, rest))
			{
				return;
			}

			std::string reason;
			if (!Replace(rest, reason))
			{
				report.problems.push_back("Pending.ini could not be saved: " + reason + ". It may still list changes that were saved.");
				LogError("The queue %s could not be saved after a creation was written again: %s.", GetQueuePath().c_str(), reason.c_str());
				queue = std::move(rest);
				isFileBehind = true;
			}

			return;
		}

		case TornWriteAction::LeaveDamaged:
		{
			// Read, but its backup is gone: nothing can be done for it. The record goes too, or
			// the same message would come at every start; the page tells the player, who can
			// fix the file.
			std::string const problem = fileName + " was being saved when the game stopped, and its backup is gone, so SC4 Options API could not put back the version from before. It may be damaged.";
			report.problems.push_back(problem);
			LogError("Left %s as it is: %s", record.targetPath.c_str(), problem.c_str());
			ForgetRecord(journalPath);
			return;
		}
		}

		// A decision no enumerator names: the record stays for a version that knows it
		LogWarn("The write record %s was left for a later version: its decision is unknown.", journalPath.c_str());
	}

	void QueueStore::Apply(QueueMoment moment, LibraryList const& libraries, QueueReport& report)
	{
		// Pending.ini could not be read, so the queue held is empty, and saving it after would
		// delete the changes the file keeps for the next start
		if (isReadOnly)
		{
			LogDebug("The queue was not applied: Pending.ini could not be read when the game started.");
			return;
		}

		// The queue that stays is built anew, item by item in the queue's order: failed items
		// whole, held edits as their own items, everything written or dropped left out
		PendingWrites remaining;

		// A write record recovery had to keep, or one a failed write this session left: no
		// write may be made until the next start has repaired it (UnfinishedWrite), so the
		// queue waits whole, unread. Reading it would let a torn file that holds an edit by
		// chance count as saved, while the next start puts its backup back over it.
		std::string const journalPath = writer.GetJournalPath();
		if (GetPathState(journalPath) != PathState::Missing)
		{
			for (PendingItem const& queued : queue.GetItems())
			{
				report.failedChanges += CountItemChanges(queued);
			}

			remaining = queue;
			LogWarn("Nothing queued was written: the write record %s of an earlier save is still there, so the queue waits until the next start has repaired it.", journalPath.c_str());
		}
		else
		{
			// Gone through as it was when Apply began: a creation from the switch alone saves
			// the queue first (CreateTarget), which replaces the one held
			PendingWrites const applying = queue;
			for (PendingItem const& queued : applying.GetItems())
			{
				// At the start an Enabled=true for a DLL the COM does not list waits for the
				// close (6.3, after a crash); everything else is written now
				PendingItem now = queued;
				PendingItem held;
				bool const isHolding = moment == QueueMoment::Start && SplitForStart(queued, libraries.IsListed(queued.dllPath), now, held);

				// Nothing but held edits: no write now (ModSwitches.h, SplitForStart)
				bool const isNothingNow = now.edits.empty() && !now.isCreationRequested && now.source == CreationSource::None;
				if (isHolding && isNothingNow)
				{
					KeepHeld(remaining, held, report);
					continue;
				}

				switch (WriteItem(writer, *this, now, report))
				{
				case ItemResult::Written:
					report.savedChanges += CountItemChanges(now);
					LogInfo("Saved %s queued for %s.", DescribeChangeCount(CountItemChanges(now)).c_str(), now.targetPath.c_str());
					if (isHolding)
					{
						KeepHeld(remaining, held, report);
					}

					break;

				// A held edit was for its target too, which went with the DLL or the source, so
				// it waits for nothing and is not counted
				case ItemResult::Dropped:
					break;

				// The refused edits are named already; a held one still waits for its turn
				case ItemResult::Emptied:
					if (isHolding)
					{
						KeepHeld(remaining, held, report);
					}

					break;

				// Kept whole, but for the edits refused for good, so the next try writes the
				// same; the held edits ride along and still wait for the close
				case ItemResult::Failed:
					report.failedChanges += CountItemChanges(now);
					now.edits.insert(now.edits.end(), held.edits.begin(), held.edits.end());
					if (KeepItem(remaining, now, report) && isHolding)
					{
						NoteHeld(held, report);
					}

					break;
				}
			}
		}

		// Kept in memory even when it cannot be saved, so the window shows what truly waits.
		// Pending.ini then still lists items already written or dropped, which the next start
		// would write again over whatever the player chose since, so the store notes the file
		// is behind. After the start's Apply, the window's next Accept or the close saves it
		// even unchanged. After the close's own Apply nothing does, so the next start writes
		// again what it still lists: an item written in place is found held and dropped, and a
		// file made from the switch alone was preceded by a save with its item reduced to the
		// switch (CreateTarget), so the settings edits it left out never come back to be
		// written into it.
		std::string reason;
		if (!Replace(remaining, reason))
		{
			report.problems.push_back("Pending.ini could not be saved: " + reason + ". It may still list changes that were saved.");
			LogError("The queue %s could not be saved after it was applied: %s.", GetQueuePath().c_str(), reason.c_str());
			queue = std::move(remaining);
			isFileBehind = true;
		}

		// A record found at the beginning, or one a failed write left on the way, holds every
		// later write back until the next start repairs it, the close's included
		report.isWaitingForRepair = GetPathState(journalPath) != PathState::Missing;
	}

	bool DiskFileState::IsHeldNow(std::string_view targetPath, PendingEdit const& edit)
	{
		// A file that is there but cannot be read cannot answer: the edit is kept, which
		// writes at worst what the file holds already
		std::string const path(targetPath);
		FileRead const target = ReadWholeFile(path);
		bool const isTargetMissing = target.result == FileReadResult::Missing;
		if (!isTargetMissing && target.result != FileReadResult::Read)
		{
			return false;
		}

		// A switch by the game's own rule (6.5): what the ini gives, or for a missing one what
		// a creation from sc4pac's usable copy would give, else on
		if (IsSwitchEdit(edit))
		{
			SwitchFacts facts;
			facts.loaderIniPath = path;
			facts.hasLoaderIni = !isTargetMissing;
			facts.loaderIniBytes = target.bytes;
			if (isTargetMissing)
			{
				// A copy over 1 MiB is no usable copy, as one the editor refuses; one that cannot
				// be read now cannot answer
				FileRead const pacnew = ReadWholeFile(PacnewPathOf(path));
				if (CanReadWorkLater(pacnew))
				{
					return false;
				}

				facts.hasPacnew = pacnew.result == FileReadResult::Read;
				facts.pacnewBytes = pacnew.bytes;
			}

			return IsSwitchEditHeld(edit, facts);
		}

		// Any other key by its text alone: held only when the file holds the same value text,
		// read through the edit's comment rule. A row's own rules (a checkbox's 1 holding its
		// true, a missing key holding WhenMissing) are SettingsFileState's (ModRegistry.h), which
		// the window uses at Accept and which asks this only for keys no row names. The
		// opening's pruning asks this for every key, so an edit a row would call held may stay
		// queued, which writes at worst the same value in the row's spelling. A missing file
		// holds nothing yet.
		if (isTargetMissing)
		{
			return false;
		}

		IniDocument document;
		IniRefusal refusal = IniRefusal::None;
		if (!document.Load(target.bytes, refusal))
		{
			return false;
		}

		IniKeyLookup const lookup = document.FindKey(edit.section, edit.key, edit.match);
		return lookup.hasValue && ReadAsMod(lookup.value, edit.comments) == edit.value;
	}
}
