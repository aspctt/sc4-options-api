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
// oldest Windows is Vista or later, as src/IniFiles.cpp explains. It must come before the
// first header, as tests/TestFiles.h includes <windows.h>.
#if defined(__MINGW32__) && !defined(_WIN32_WINNT)
#define _WIN32_WINNT 0x0600
#endif

#include "IniDocument.h"
#include "IniFiles.h"
#include "ModSwitches.h"
#include "PendingWrites.h"
#include "QueueStore.h"
#include "TestFiles.h"
#include "TestHarness.h"
#include "WindowsText.h"
#include "WriteJournal.h"

#include <windows.h>

#include <stdint.h>

#include <string>
#include <string_view>
#include <utility>
#include <vector>

/*
 * The queue on disk (docs/mod-options.md 6.3): Pending.ini read, set aside when it is not one
 * of ours, kept read-only when it cannot be read now, saved and deleted; what a close keeps
 * for the next start; the queue applied at the close for each thing the flush can do with an
 * item, a switch created alone or from its created keys when its _sc4pacnew copy cannot give
 * the file or its loader ini was removed, the settings edits beside it dropped once Pending.ini
 * is saved without them, which comes first, a settings creation whose copy no try can read made
 * from its created keys, a key the mod does not want added never added, a creation from the
 * edits never made a partial settings file, and a creation the player asked for said when it
 * holds the switch alone, and at the start with an Enabled=true held back for a DLL the COM
 * does not list; a write the last session left half done, recovered for each decision, a file
 * of the switch alone or of the created keys among them whatever became of its copy, NUL bytes
 * a power cut left, and a file put there since keeping its whole item; and what the window's
 * merging asks the disk.
 *
 * Every case has a folder of its own under a fresh folder in the temp folder
 * (tests/TestFiles.h), with a game's and a player's Plugins folder and the plugin's own folder
 * beside them, which the tests remove with everything in it when they end, whatever they
 * found. The game's COM list is a fake that lists the paths a case gives it.
 *
 * What cannot be made to happen here: a creation finding a file of its name that appeared
 * after the flush checked (Create's AlreadyExists, retried in place), as the check and the
 * creation run back to back with nothing in between that a test could reach.
 */
namespace optionsapi
{
	using namespace std::string_view_literals;

	//// Types

	namespace
	{
		/**
		 * One case's folders, writer and queue, in a folder of its own under the test folder:
		 * <case>\Game\Plugins, <case>\User\Plugins and <case>\User\SC4OptionsAPI, the last made
		 * only when the code under test first writes to it, as in the game.
		 */
		class QueueBench
		{
		public:
			QueueBench(TestFolder const& folder, std::string_view name);

			QueueBench(QueueBench const&) = delete;
			QueueBench& operator=(QueueBench const&) = delete;

			/** Whether both Plugins folders were made. */
			bool IsReady(void) const;

			/**
			 * A path in the game's Plugins folder, the player's, or the plugin's own
			 * folder.
			 */
			std::string Game(std::string_view fileName) const;
			std::string User(std::string_view fileName) const;
			std::string State(std::string_view fileName) const;

			std::string const& GetGameFolder(void) const;
			std::string const& GetStateFolder(void) const;
			IniFileWriter& GetWriter(void);
			QueueStore& GetStore(void);

		private:
			// Declared in the order the constructor fills them: the writer takes the folders,
			// and the store a reference to the writer
			std::string root;
			std::string gameFolder;
			std::string userFolder;
			std::string stateFolder;
			bool isReady = false;
			IniFileWriter writer;
			QueueStore store;
		};

		/** The game's COM library list as a case sets it: the DLL paths it lists. */
		class ListedLibraries final : public LibraryList
		{
		public:
			explicit ListedLibraries(std::vector<std::string> paths) : listedPaths(std::move(paths))
			{
			}

			bool IsListed(std::string_view dllPath) const override
			{
				for (std::string const& listed : listedPaths)
				{
					if (IsSamePathText(listed, dllPath))
					{
						return true;
					}
				}

				return false;
			}

		private:
			std::vector<std::string> listedPaths;
		};

		/**
		 * A file state that holds nothing, so PendingWrites::Add keeps a case's items as
		 * given.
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
		// A DLL's bytes: the queue only asks whether the file is there
		constexpr std::string_view DLL_BYTES = "MZ";

		// A loader ini switched on and off, with CRLF endings as most mods' files have
		constexpr std::string_view ON_INI = "[Admin]\r\nEnabled=true\r\n";
		constexpr std::string_view OFF_INI = "[Admin]\r\nEnabled=false\r\n";

		// sc4pac's copy of a loader ini that holds the mod's settings too, as SC4AutoSave's does,
		// with the mod on, then off, and the copy off with a setting changed
		constexpr std::string_view PACNEW_ON = "[AutoSave]\r\nIntervalInMinutes=15\r\n\r\n[Admin]\r\nEnabled=true\r\n";
		constexpr std::string_view PACNEW_OFF = "[AutoSave]\r\nIntervalInMinutes=15\r\n\r\n[Admin]\r\nEnabled=false\r\n";
		constexpr std::string_view PACNEW_OFF_30 = "[AutoSave]\r\nIntervalInMinutes=30\r\n\r\n[Admin]\r\nEnabled=false\r\n";
		constexpr std::string_view PACNEW_ON_30 = "[AutoSave]\r\nIntervalInMinutes=30\r\n\r\n[Admin]\r\nEnabled=true\r\n";

		// Copies of sc4pac's file no switch can be created from: UTF-16, which the editor
		// refuses; a byte order mark right before [Admin], which hides it from the game; and
		// [Admin] twice, where the editor refuses to write the switch
		constexpr std::string_view UTF16_PACNEW = "\xFF\xFE[\0A\0]\0"sv;
		constexpr std::string_view MARKED_PACNEW = "\xEF\xBB\xBF[Admin]\r\nEnabled=true\r\n\r\n[AutoSave]\r\nIntervalInMinutes=15\r\n";
		constexpr std::string_view TWICE_PACNEW = "[Admin]\nEnabled=true\n[Admin]\nOther=1\n";

		// A file created from edits alone, a loader ini switched off or on (6.5)
		constexpr std::string_view CREATED_OFF = "; Created by SC4 Options API\n[Admin]\nEnabled=false\n";
		constexpr std::string_view CREATED_ON = "; Created by SC4 Options API\n[Admin]\nEnabled=true\n";

		// A file created from the switch alone at the start, its Enabled=true held back for the
		// close (6.3, after a crash), and the same once the held switch is written into it
		constexpr std::string_view CREATED_NOTHING = "; Created by SC4 Options API\n";
		constexpr std::string_view CREATED_NOTHING_ON = "; Created by SC4 Options API\n\n[Admin]\nEnabled=true\n";

		// A mod's settings file before and after two writes, each a different length, and the
		// second write cut short. The cut is written out rather than made by Tear: the first
		// halves of the two writes are the same bytes, so Tear would give the first write back.
		constexpr std::string_view OLD_SETTINGS = "[Settings]\r\nInterval=15\r\n";
		constexpr std::string_view NEW_SETTINGS = "[Settings]\r\nInterval=30\r\nFast=1\r\n";
		constexpr std::string_view NEWER_SETTINGS = "[Settings]\r\nInterval=5\r\n";
		constexpr std::string_view TORN_SETTINGS = "[Settings]\r\nInterval=5\r\n\nFast=1\r\n";

		// A loader ini that also holds settings, at three versions, and the third cut short
		constexpr std::string_view PROBE_V1 = "[Admin]\r\nEnabled=true\r\n[Probe]\r\nLevel=1\r\n";
		constexpr std::string_view PROBE_V2 = "[Admin]\r\nEnabled=true\r\n[Probe]\r\nLevel=2\r\n";
		constexpr std::string_view PROBE_V3 = "[Admin]\r\nEnabled=true\r\n[Probe]\r\nLevel=3\r\n";
		constexpr std::string_view PROBE_TORN = "[Admin]\r\nEnabled=true\r\n[Pro";
		constexpr std::string_view PROBE_V2_OFF = "[Admin]\r\nEnabled=false\r\n[Probe]\r\nLevel=2\r\n";

		// The end of every page sentence about a write record kept for the next start
		constexpr std::string_view RECORD_KEPT = "SC4 Options API tries again at the next start and writes no mod's file until then.";
	}

	//// Private Functions

	namespace
	{
		QueueBench::QueueBench(TestFolder const& folder, std::string_view name)
			: root(folder.Join(name)), gameFolder(JoinPath(root, "Game\\Plugins")), userFolder(JoinPath(root, "User\\Plugins")), stateFolder(JoinPath(root, "User\\SC4OptionsAPI")), writer(stateFolder, gameFolder, userFolder), store(writer)
		{
			isReady = folder.IsReady()
				&& MakeFolder(root)
				&& MakeFolder(JoinPath(root, "Game"))
				&& MakeFolder(gameFolder)
				&& MakeFolder(JoinPath(root, "User"))
				&& MakeFolder(userFolder);
		}

		bool QueueBench::IsReady(void) const
		{
			return isReady;
		}

		std::string QueueBench::Game(std::string_view fileName) const
		{
			return JoinPath(gameFolder, fileName);
		}

		std::string QueueBench::User(std::string_view fileName) const
		{
			return JoinPath(userFolder, fileName);
		}

		std::string QueueBench::State(std::string_view fileName) const
		{
			return JoinPath(stateFolder, fileName);
		}

		std::string const& QueueBench::GetGameFolder(void) const
		{
			return gameFolder;
		}

		std::string const& QueueBench::GetStateFolder(void) const
		{
			return stateFolder;
		}

		IniFileWriter& QueueBench::GetWriter(void)
		{
			return writer;
		}

		QueueStore& QueueBench::GetStore(void)
		{
			return store;
		}

		/**
		 * Opens a file sharing reads alone, as a program that reads it may hold it: no
		 * one can move or delete it meanwhile.
		 */
		HANDLE HoldSharingReads(std::string const& path)
		{
			return CreateFileW(WidenUtf8(path).c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
		}

		/**
		 * A security descriptor with a protected, empty access list, which grants nobody
		 * anything, as tests/IniFilesTests.cpp makes one.
		 */
		bool DescribeNoAccess(ACL& acl, SECURITY_DESCRIPTOR& descriptor)
		{
			// The ACL's size, the size of the struct, fits a DWORD exactly
			return InitializeAcl(&acl, static_cast<DWORD>(sizeof(acl)), ACL_REVISION)
				&& InitializeSecurityDescriptor(&descriptor, SECURITY_DESCRIPTOR_REVISION)
				&& SetSecurityDescriptorDacl(&descriptor, TRUE, &acl, FALSE)
				&& SetSecurityDescriptorControl(&descriptor, SE_DACL_PROTECTED, SE_DACL_PROTECTED);
		}

		/** Gives an existing file or folder an access list that grants nobody anything. */
		bool DenyAccess(std::string const& path)
		{
			ACL acl = {};
			SECURITY_DESCRIPTOR descriptor = {};
			return DescribeNoAccess(acl, descriptor) && SetFileSecurityW(WidenUtf8(path).c_str(), DACL_SECURITY_INFORMATION, &descriptor);
		}

		/**
		 * Gives a file or folder DenyAccess closed an access list that grants everything again:
		 * its owner may always change it, so the folder can be removed after.
		 */
		bool AllowAccess(std::string const& path)
		{
			SECURITY_DESCRIPTOR descriptor = {};
			return InitializeSecurityDescriptor(&descriptor, SECURITY_DESCRIPTOR_REVISION)
				&& SetSecurityDescriptorDacl(&descriptor, TRUE, nullptr, FALSE)
				&& SetFileSecurityW(WidenUtf8(path).c_str(), DACL_SECURITY_INFORMATION, &descriptor);
		}

		/**
		 * A DLL whose presence Windows will not tell (GetPathState gives Unknown): denied
		 * itself, in a folder of its own that is denied too. Either alone still tells.
		 */
		bool MakeUncheckableDll(std::string const& folderPath, std::string const& dllPath)
		{
			return MakeFolder(folderPath) && WriteTestFile(dllPath, DLL_BYTES) && DenyAccess(dllPath) && DenyAccess(folderPath);
		}

		/** Undoes MakeUncheckableDll, the folder first, as the DLL is reached through it. */
		bool RevealUncheckableDll(std::string const& folderPath, std::string const& dllPath)
		{
			return AllowAccess(folderPath) && AllowAccess(dllPath);
		}

		/**
		 * Lines of text joined with LF, so a list compares with CHECK_EQUAL and shows
		 * whole.
		 */
		std::string JoinLines(std::vector<std::string> const& lines)
		{
			std::string joined;
			for (size_t index = 0; index < lines.size(); ++index)
			{
				if (index > 0)
				{
					joined.push_back('\n');
				}

				joined.append(lines[index]);
			}

			return joined;
		}

		/** An edit with names ignoring case, as most rows have them. */
		PendingEdit MakeEdit(std::string_view section, std::string_view key, std::string_view value, CommentsAfterValues comments)
		{
			PendingEdit edit;
			edit.section = section;
			edit.key = key;
			edit.value = value;
			edit.match = NameMatch::IgnoringCase;
			edit.comments = comments;
			return edit;
		}

		/**
		 * An item for a target and its DLL, with edits, nothing created and no creation
		 * asked for.
		 */
		PendingItem MakeItem(std::string const& targetPath, std::string const& dllPath, CreationSource source, std::vector<PendingEdit> edits)
		{
			PendingItem item;
			item.targetPath = targetPath;
			item.dllPath = dllPath;
			item.source = source;
			item.edits = std::move(edits);
			return item;
		}

		/** The switch of a DLL's loader ini as PlanSwitch queues it. */
		PendingItem MakeSwitchItem(std::string const& dllPath, CreationSource source, bool isOn)
		{
			return MakeItem(LoaderIniPathOf(dllPath), dllPath, source, { MakeSwitchEdit(isOn) });
		}

		/** A settings edit for a DLL's loader ini, as SC4AutoSave keeps its settings there. */
		PendingItem MakeSettingsItem(std::string const& dllPath, CreationSource source)
		{
			return MakeItem(LoaderIniPathOf(dllPath), dllPath, source, { MakeEdit("AutoSave", "IntervalInMinutes", "30", CommentsAfterValues::Drop) });
		}

		/** A queue holding items as given, in their order. */
		PendingWrites MakeQueue(std::vector<PendingItem> const& items)
		{
			PendingWrites queue;
			NothingHeld state;
			for (PendingItem const& item : items)
			{
				queue.Add(item, state);
			}

			return queue;
		}

		/** Saves items as a case's queue, applies it at a moment and gives back what it did. */
		QueueReport SaveAndApply(TestRun& run, QueueBench& bench, std::vector<PendingItem> const& items, QueueMoment moment, LibraryList const& libraries)
		{
			std::string reason;
			CHECK(run, bench.GetStore().Replace(MakeQueue(items), reason));

			QueueReport report;
			bench.GetStore().Apply(moment, libraries, report);
			return report;
		}

		/** Checks the counts of a report. */
		void CheckCounts(TestRun& run, QueueReport const& report, size_t savedChanges, size_t failedChanges, size_t heldChanges)
		{
			CHECK_EQUAL(run, report.savedChanges, savedChanges);
			CHECK_EQUAL(run, report.failedChanges, failedChanges);
			CHECK_EQUAL(run, report.heldChanges, heldChanges);
		}

		/** Checks a case's queue is empty, with no Pending.ini and no write record left. */
		void CheckQueueGone(TestRun& run, QueueBench& bench)
		{
			CHECK(run, bench.GetStore().GetQueue().IsEmpty());
			CHECK_EQUAL(run, ReadTestFile(bench.State("Pending.ini")), NO_FILE);
			CHECK_EQUAL(run, ReadTestFile(bench.State("Writing.ini")), NO_FILE);
		}

		/**
		 * Checks a case's queue holds items, in memory and in Pending.ini, with no write
		 * record left.
		 */
		void CheckQueueHolds(TestRun& run, QueueBench& bench, std::vector<PendingItem> const& items)
		{
			std::string const expected = MakeQueue(items).Save();
			CHECK_EQUAL(run, bench.GetStore().GetQueue().Save(), expected);
			CHECK_EQUAL(run, ReadTestFile(bench.State("Pending.ini")), expected);
			CHECK_EQUAL(run, ReadTestFile(bench.State("Writing.ini")), NO_FILE);
		}

		/**
		 * Pending.ini read, set aside when it is not one of ours, kept when it cannot be
		 * read now.
		 */
		void TestLoad(TestRun& run, TestFolder const& folder)
		{
			run.BeginCase("QueueStore Load: the case's folders");
			QueueBench bench(folder, "Load");
			if (!CHECK(run, bench.IsReady()))
			{
				return;
			}

			QueueStore& store = bench.GetStore();
			std::string const queuePath = bench.State("Pending.ini");
			std::string const unreadablePath = bench.State("Pending.unreadable.ini");

			// The plugin's folder is made only when something is written to it
			run.BeginCase("QueueStore Load: no Pending.ini is an empty queue");
			{
				QueueReport report;
				CHECK_EQUAL(run, store.GetQueuePath(), queuePath);
				CHECK(run, store.Load(report));
				CHECK(run, store.GetQueue().IsEmpty());
				CHECK(run, !store.IsReadOnly());
				CHECK_EQUAL(run, JoinLines(report.problems), "");
				CHECK(run, !DoesPathExist(bench.GetStateFolder()));
			}

			// Read by a store of its own, as the next start reads what this one saved
			run.BeginCase("QueueStore Load: a queue Replace saved reads back");
			PendingItem sourced = MakeSwitchItem(bench.User("SC4AutoSave.dll"), CreationSource::Pacnew, false);
			sourced.createdKeys.push_back(MakeEdit("AutoSave", "IntervalInMinutes", "15", CommentsAfterValues::Drop));
			sourced.requiredKeys.push_back(MakeEdit("AutoSave", "FastSave", "0", CommentsAfterValues::Keep));
			PendingWrites const saved = MakeQueue({ MakeSwitchItem(bench.Game("Probe.dll"), CreationSource::None, true), sourced });
			std::string reason;
			if (CHECK(run, store.Replace(saved, reason)))
			{
				QueueStore reader(bench.GetWriter());
				QueueReport report;
				CHECK(run, reader.Load(report));
				CHECK_EQUAL(run, reader.GetQueue().Save(), saved.Save());
				CHECK_EQUAL(run, reader.GetQueue().GetItems().size(), 2);
				CHECK_EQUAL(run, JoinLines(report.problems), "");
				CHECK_EQUAL(run, ReadTestFile(queuePath), saved.Save());
			}

			// One damaged item costs that item, named in the problems, not the queue
			run.BeginCase("QueueStore Load: a damaged item is skipped and named");
			std::string const damagedTarget = bench.Game("Damaged.ini");
			std::string const damaged = saved.Save() + "\n[File]\nTarget=" + damagedTarget + "\nSource=None\nCreationRequested=no\n\n[Edit]\nSection=Admin\nKey=Enabled\nValue=false\nMatch=IgnoringCase\nComments=Drop\n";
			if (CHECK(run, WriteTestFile(queuePath, damaged)))
			{
				QueueReport report;
				CHECK(run, store.Load(report));
				CHECK_EQUAL(run, store.GetQueue().Save(), saved.Save());
				if (CHECK_EQUAL(run, report.problems.size(), 1))
				{
					std::string const& problem = report.problems.front();
					CHECK(run, problem.starts_with("Pending.ini, line "));
					CHECK(run, problem.ends_with(": [File] for " + damagedTarget + " skipped: it has no Dll."));
				}

				CHECK_EQUAL(run, ReadTestFile(queuePath), damaged);
			}

			// Moved aside, replacing an older one, so a later save cannot overwrite it; the queue
			// held before is gone, so nothing flushes items that were not read from the file
			run.BeginCase("QueueStore Load: a file that is no queue is set aside");
			if (CHECK(run, WriteTestFile(queuePath, "garbage")) && CHECK(run, WriteTestFile(unreadablePath, "older")))
			{
				QueueReport report;
				CHECK(run, !store.Load(report));
				CHECK(run, store.GetQueue().IsEmpty());
				CHECK(run, !store.IsReadOnly());
				CHECK_EQUAL(run, JoinLines(report.problems), "Pending.ini could not be read (it is not a queue SC4 Options API can read), so the changes in it were set aside as Pending.unreadable.ini.");
				CHECK_EQUAL(run, ReadTestFile(queuePath), NO_FILE);
				CHECK_EQUAL(run, ReadTestFile(unreadablePath), "garbage");
			}

			run.BeginCase("QueueStore Load: UTF-16 is set aside");
			if (CHECK(run, WriteTestFile(queuePath, "\xFF\xFE[\0Q\0]\0"sv)))
			{
				QueueReport report;
				CHECK(run, !store.Load(report));
				CHECK_EQUAL(run, JoinLines(report.problems), "Pending.ini could not be read (it is not a queue SC4 Options API can read), so the changes in it were set aside as Pending.unreadable.ini.");
				CHECK_EQUAL(run, ReadTestFile(queuePath), NO_FILE);
				CHECK_EQUAL(run, ReadTestFile(unreadablePath), "\xFF\xFE[\0Q\0]\0"sv);
			}

			// No queue this plugin saves passes 1 MiB, so one that does is no queue of ours
			run.BeginCase("QueueStore Load: a file over 1 MiB is set aside");
			if (CHECK(run, WriteTestFile(queuePath, std::string(MAXIMUM_INI_BYTES + 1, ';'))))
			{
				QueueReport report;
				CHECK(run, !store.Load(report));
				CHECK(run, !store.IsReadOnly());
				CHECK_EQUAL(run, JoinLines(report.problems), "Pending.ini could not be read (it is over 1 MiB), so the changes in it were set aside as Pending.unreadable.ini.");
				CHECK_EQUAL(run, ReadTestFile(queuePath), NO_FILE);
				CHECK_EQUAL(run, ReadTestFile(unreadablePath).size(), MAXIMUM_INI_BYTES + 1);
			}

			// Read, but held by a program that lets no one move it: the page says the next save
			// replaces it rather than that it was set aside
			run.BeginCase("QueueStore Load: a file that is no queue and cannot be moved");
			if (CHECK(run, WriteTestFile(queuePath, "garbage")))
			{
				HeldFile const holder(HoldSharingReads(queuePath));
				if (CHECK(run, holder.IsOpen()))
				{
					QueueReport report;
					CHECK(run, !store.Load(report));
					CHECK(run, !store.IsReadOnly());
					CHECK_EQUAL(run, JoinLines(report.problems), "Pending.ini could not be read (it is not a queue SC4 Options API can read) or set aside as Pending.unreadable.ini (the file is in use, error 32), so the next change saved replaces it.");
					CHECK_EQUAL(run, ReadTestFile(queuePath), "garbage");
				}
			}

			// Held without sharing, it cannot be read even after the retries. It is likely
			// whole, so it stays where it is and the store refuses to save over it this session.
			run.BeginCase("QueueStore Load: a queue held by another program stays, read-only");
			if (CHECK(run, WriteTestFile(queuePath, saved.Save())))
			{
				{
					HeldFile const holder(HoldWithoutSharing(queuePath));
					if (CHECK(run, holder.IsOpen()))
					{
						QueueReport report;
						CHECK(run, !store.Load(report));
						CHECK(run, store.GetQueue().IsEmpty());
						CHECK(run, store.IsReadOnly());
						CHECK_EQUAL(run, JoinLines(report.problems), "Pending.ini could not be read (the file is in use, error 32), so the changes in it wait for the next start, and no change can be queued until then.");
					}
				}

				// Once let go, nothing this session overwrites or deletes it: Replace refuses with
				// the reason the window shows, and Apply does nothing at all
				std::string refusal;
				CHECK(run, !store.Replace(MakeQueue({ MakeSwitchItem(bench.Game("Other.dll"), CreationSource::None, false) }), refusal));
				CHECK_EQUAL(run, refusal, "Pending.ini could not be read when the game started");
				CHECK(run, !store.Replace(PendingWrites(), refusal));
				QueueReport applyReport;
				store.Apply(QueueMoment::Close, ListedLibraries({}), applyReport);
				CheckCounts(run, applyReport, 0, 0, 0);
				CHECK_EQUAL(run, ReadTestFile(queuePath), saved.Save());

				// The next start reads it as usual
				QueueStore nextStart(bench.GetWriter());
				QueueReport nextReport;
				CHECK(run, nextStart.Load(nextReport));
				CHECK(run, !nextStart.IsReadOnly());
				CHECK_EQUAL(run, nextStart.GetQueue().Save(), saved.Save());
			}
		}

		/** Pending.ini saved whole, deleted for an empty queue, and a failure keeping both. */
		void TestReplace(TestRun& run, TestFolder const& folder)
		{
			run.BeginCase("QueueStore Replace: the case's folders");
			QueueBench bench(folder, "Replace");
			if (!CHECK(run, bench.IsReady()))
			{
				return;
			}

			QueueStore& store = bench.GetStore();
			std::string const queuePath = bench.State("Pending.ini");
			PendingWrites const first = MakeQueue({ MakeSwitchItem(bench.Game("First.dll"), CreationSource::None, false) });
			PendingWrites const second = MakeQueue({ MakeSwitchItem(bench.Game("Second.dll"), CreationSource::Edits, false) });
			std::string reason = "left over";

			// An empty queue makes no folder for nothing
			run.BeginCase("QueueStore Replace: an empty queue with no file");
			CHECK(run, store.Replace(PendingWrites(), reason));
			CHECK_EQUAL(run, reason, "");
			CHECK(run, !DoesPathExist(bench.GetStateFolder()));

			// The folder made, the file whole, no temporary file left beside it
			run.BeginCase("QueueStore Replace: the queue saved whole and held");
			if (CHECK(run, store.Replace(first, reason)))
			{
				CHECK_EQUAL(run, reason, "");
				CHECK_EQUAL(run, store.GetQueue().Save(), first.Save());
				CHECK_EQUAL(run, ReadTestFile(queuePath), first.Save());
				CHECK_EQUAL(run, CountEntries(bench.GetStateFolder()), 1);
			}

			run.BeginCase("QueueStore Replace: replaced by a new queue");
			if (CHECK(run, store.Replace(second, reason)))
			{
				CHECK_EQUAL(run, store.GetQueue().Save(), second.Save());
				CHECK_EQUAL(run, ReadTestFile(queuePath), second.Save());
				CHECK_EQUAL(run, CountEntries(bench.GetStateFolder()), 1);
			}

			// A read-only Pending.ini can be neither replaced nor deleted: the queue held and the
			// file stay as they were, so the window can refuse the changes that needed it
			run.BeginCase("QueueStore Replace: a failure keeps the queue and the file");
			if (CHECK(run, SetReadOnly(queuePath, true)))
			{
				CHECK(run, !store.Replace(first, reason));
				CHECK_EQUAL(run, reason, "access denied (error 5)");
				CHECK_EQUAL(run, store.GetQueue().Save(), second.Save());
				CHECK_EQUAL(run, ReadTestFile(queuePath), second.Save());

				CHECK(run, !store.Replace(PendingWrites(), reason));
				CHECK_EQUAL(run, reason, "access denied (error 5)");
				CHECK_EQUAL(run, store.GetQueue().Save(), second.Save());
				CHECK_EQUAL(run, ReadTestFile(queuePath), second.Save());
				CHECK(run, SetReadOnly(queuePath, false));
			}

			run.BeginCase("QueueStore Replace: an empty queue deletes Pending.ini");
			CHECK(run, store.Replace(PendingWrites(), reason));
			CHECK_EQUAL(run, reason, "");
			CHECK(run, store.GetQueue().IsEmpty());
			CHECK_EQUAL(run, ReadTestFile(queuePath), NO_FILE);
		}

		/**
		 * What a close keeps for the next start's page (8), and what that start takes
		 * from it.
		 */
		void TestCloseReport(TestRun& run, TestFolder const& folder)
		{
			run.BeginCase("QueueStore close report: the case's folders");
			QueueBench bench(folder, "CloseReport");
			if (!CHECK(run, bench.IsReady()))
			{
				return;
			}

			QueueStore& store = bench.GetStore();
			std::string const reportPath = bench.State("LastClose.ini");
			std::string reason = "left over";

			// Nothing to say leaves no file, and no folder made for it
			run.BeginCase("QueueStore SaveCloseReport: nothing to say writes nothing");
			{
				QueueReport counted;
				counted.savedChanges = 3;
				counted.failedChanges = 1;
				counted.restoredFiles.push_back("Restored.ini");
				CHECK(run, store.SaveCloseReport(counted, reason));
				CHECK_EQUAL(run, reason, "");
				CHECK(run, !DoesPathExist(bench.GetStateFolder()));
			}

			run.BeginCase("QueueStore TakeCloseReport: no file adds nothing");
			{
				QueueReport report;
				store.TakeCloseReport(report);
				CHECK_EQUAL(run, JoinLines(report.problems), "");
				CHECK_EQUAL(run, JoinLines(report.droppedForMissingDll), "");
			}

			// One line per entry, in the order of the lists, values whole after the first '='.
			// A value with a line break or a NUL would not read back, so it is left out.
			run.BeginCase("QueueStore SaveCloseReport: the file's text");
			QueueReport closed;
			closed.droppedForMissingDll = { "Gone.dll", "Also Gone.dll" };
			closed.virtualStoreFiles = { "Stored.ini" };
			closed.problems = { "A sentence with = and ; and # in it.", "Broken\nacross lines.", "Broken\racross lines.", std::string("With a \0 in it.", 15), "" };
			closed.savedChanges = 2;
			std::string const expectedText = "[LastClose]\nFormat=1\nDropped=Gone.dll\nDropped=Also Gone.dll\nVirtualStore=Stored.ini\nProblem=A sentence with = and ; and # in it.\n";
			if (CHECK(run, store.SaveCloseReport(closed, reason)))
			{
				CHECK_EQUAL(run, reason, "");
				CHECK_EQUAL(run, ReadTestFile(reportPath), expectedText);
				CHECK_EQUAL(run, CountEntries(bench.GetStateFolder()), 1);
			}

			// Added after what the start's report holds already, then deleted: told once
			run.BeginCase("QueueStore TakeCloseReport: added to the start's report, then deleted");
			{
				QueueStore nextStart(bench.GetWriter());
				QueueReport report;
				report.problems.push_back("Already there.");
				nextStart.TakeCloseReport(report);
				CHECK_EQUAL(run, JoinLines(report.droppedForMissingDll), "Gone.dll\nAlso Gone.dll");
				CHECK_EQUAL(run, JoinLines(report.virtualStoreFiles), "Stored.ini");
				CHECK_EQUAL(run, JoinLines(report.problems), "Already there.\nA sentence with = and ; and # in it.");
				CHECK_EQUAL(run, ReadTestFile(reportPath), NO_FILE);

				QueueReport again;
				nextStart.TakeCloseReport(again);
				CHECK_EQUAL(run, JoinLines(again.droppedForMissingDll), "");
			}

			// Held without sharing: kept for the next start, which tells it then
			run.BeginCase("QueueStore TakeCloseReport: a file that cannot be read now stays");
			if (CHECK(run, WriteTestFile(reportPath, expectedText)))
			{
				{
					HeldFile const holder(HoldWithoutSharing(reportPath));
					if (CHECK(run, holder.IsOpen()))
					{
						QueueReport report;
						store.TakeCloseReport(report);
						CHECK_EQUAL(run, JoinLines(report.droppedForMissingDll), "");
					}
				}

				CHECK_EQUAL(run, ReadTestFile(reportPath), expectedText);
				QueueReport report;
				store.TakeCloseReport(report);
				CHECK_EQUAL(run, JoinLines(report.droppedForMissingDll), "Gone.dll\nAlso Gone.dll");
				CHECK_EQUAL(run, ReadTestFile(reportPath), NO_FILE);
			}

			// A file the start could not take is still there at the close: its entries go first,
			// so the next start tells both closes
			run.BeginCase("QueueStore SaveCloseReport: an earlier close's file still there goes first");
			if (CHECK(run, WriteTestFile(reportPath, expectedText)))
			{
				QueueReport later;
				later.droppedForMissingDll = { "New.dll" };
				later.problems = { "A later sentence." };
				CHECK(run, store.SaveCloseReport(later, reason));
				CHECK_EQUAL(run, ReadTestFile(reportPath), "[LastClose]\nFormat=1\nDropped=Gone.dll\nDropped=Also Gone.dll\nDropped=New.dll\nVirtualStore=Stored.ini\nProblem=A sentence with = and ; and # in it.\nProblem=A later sentence.\n");
				std::string deleteReason;
				CHECK(run, DeleteOwnFile(reportPath, deleteReason));
			}

			// One that cannot be read at the close either is kept as it is, not replaced, and
			// the save says why
			run.BeginCase("QueueStore SaveCloseReport: an earlier file that cannot be read is kept");
			if (CHECK(run, WriteTestFile(reportPath, expectedText)))
			{
				QueueReport later;
				later.droppedForMissingDll = { "New.dll" };
				{
					HeldFile const holder(HoldWithoutSharing(reportPath));
					if (CHECK(run, holder.IsOpen()))
					{
						CHECK(run, !store.SaveCloseReport(later, reason));
						CHECK_EQUAL(run, reason, "LastClose.ini from an earlier close could not be read, so it was kept as it is");
					}
				}

				CHECK_EQUAL(run, ReadTestFile(reportPath), expectedText);
				std::string deleteReason;
				CHECK(run, DeleteOwnFile(reportPath, deleteReason));
			}

			// Anything else is no file this plugin wrote: deleted, and nothing of it told, not
			// even the lines before the one that gives it away
			struct ForeignCase
			{
				char const* name = "";
				std::string_view bytes;
			};

			ForeignCase const foreignCases[] = {
				{ .name = "another format", .bytes = "[LastClose]\nFormat=2\nDropped=Gone.dll\n" },
				{ .name = "an unknown key", .bytes = "[LastClose]\nFormat=1\nDropped=Gone.dll\nKept=Gone.dll\n" },
				{ .name = "an empty value", .bytes = "[LastClose]\nFormat=1\nDropped=Gone.dll\nProblem=\n" },
				{ .name = "CRLF endings", .bytes = "[LastClose]\r\nFormat=1\r\nDropped=Gone.dll\r\n" },
				{ .name = "a CR in a value", .bytes = "[LastClose]\nFormat=1\nDropped=Gone.dll\r\n" },
				{ .name = "a last line without its LF", .bytes = "[LastClose]\nFormat=1\nDropped=Gone.dll" },
				{ .name = "a line without '='", .bytes = "[LastClose]\nFormat=1\nDropped\n" },
				{ .name = "UTF-16", .bytes = "\xFF\xFE[\0L\0]\0"sv },
			};

			for (ForeignCase const& foreign : foreignCases)
			{
				run.BeginCase(std::string("QueueStore TakeCloseReport: deleted unread, ") + foreign.name);
				if (CHECK(run, WriteTestFile(reportPath, foreign.bytes)))
				{
					QueueReport report;
					store.TakeCloseReport(report);
					CHECK_EQUAL(run, JoinLines(report.droppedForMissingDll), "");
					CHECK_EQUAL(run, JoinLines(report.problems), "");
					CHECK_EQUAL(run, ReadTestFile(reportPath), NO_FILE);
				}
			}

			// A file that only names nothing is still one of ours, and goes
			run.BeginCase("QueueStore TakeCloseReport: a file with no entries");
			if (CHECK(run, WriteTestFile(reportPath, "[LastClose]\nFormat=1\n")))
			{
				QueueReport report;
				store.TakeCloseReport(report);
				CHECK_EQUAL(run, JoinLines(report.problems), "");
				CHECK_EQUAL(run, ReadTestFile(reportPath), NO_FILE);
			}
		}

		/**
		 * The queue applied at the close: each thing the flush can do with an item (6.3,
		 * G11).
		 */
		void TestApplyAtClose(TestRun& run, TestFolder const& folder)
		{
			// The close never asks the list, so it lists nothing, as the session's does
			ListedLibraries const noLibraries({});

			// The loader ini of a DLL that is there, written in place after its backups
			run.BeginCase("QueueStore Apply at the close: edited in place");
			{
				QueueBench bench(folder, "Close-InPlace");
				std::string const dll = bench.Game("InPlace.dll");
				std::string const ini = bench.Game("InPlace.ini");
				if (CHECK(run, bench.IsReady()) && CHECK(run, WriteTestFile(dll, DLL_BYTES)) && CHECK(run, WriteTestFile(ini, ON_INI)))
				{
					QueueReport const report = SaveAndApply(run, bench, { MakeSwitchItem(dll, CreationSource::None, false) }, QueueMoment::Close, noLibraries);
					CHECK_EQUAL(run, ReadTestFile(ini), OFF_INI);
					CHECK_EQUAL(run, ReadTestFile(bench.State("Backups\\Game\\InPlace.original.ini")), ON_INI);
					CHECK_EQUAL(run, ReadTestFile(bench.State("Backups\\Game\\InPlace.previous.ini")), ON_INI);
					CheckCounts(run, report, 1, 0, 0);
					CHECK_EQUAL(run, JoinLines(report.problems), "");
					CHECK_EQUAL(run, JoinLines(report.virtualStoreFiles), "");
					CheckQueueGone(run, bench);
				}
			}

			// A copy of sc4pac's file with the edit applied; the copy itself is never renamed or
			// changed, so sc4pac's uninstall and repair keep working
			run.BeginCase("QueueStore Apply at the close: created from _sc4pacnew");
			{
				QueueBench bench(folder, "Close-Pacnew");
				std::string const dll = bench.User("SC4AutoSave.dll");
				std::string const pacnew = bench.User("SC4AutoSave_sc4pacnew.ini");
				if (CHECK(run, bench.IsReady()) && CHECK(run, WriteTestFile(dll, DLL_BYTES)) && CHECK(run, WriteTestFile(pacnew, PACNEW_ON)))
				{
					QueueReport const report = SaveAndApply(run, bench, { MakeSwitchItem(dll, CreationSource::Pacnew, false) }, QueueMoment::Close, noLibraries);
					CHECK_EQUAL(run, ReadTestFile(bench.User("SC4AutoSave.ini")), PACNEW_OFF);
					CHECK_EQUAL(run, ReadTestFile(pacnew), PACNEW_ON);
					CHECK(run, !DoesPathExist(bench.State("Backups")));
					CheckCounts(run, report, 1, 0, 0);
					CHECK_EQUAL(run, JoinLines(report.problems), "");
					CheckQueueGone(run, bench);
				}
			}

			// A switch never sticks on a copy that cannot give the file (6.5, decision 3 of the
			// fixes): one the editor refuses, one whose [Admin] the game cannot see, one where the
			// switch cannot be written, and one gone since Accept each give way to the switch
			// alone. Off, the DLL needs none of the settings the copy held.
			struct UnusableCopyCase
			{
				char const* name = "";
				char const* folderName = "";
				std::string_view bytes;
				bool isPresent = true;
			};

			UnusableCopyCase const unusableCopies[] = {
				{ .name = "UTF-16", .folderName = "Close-SwitchAlone-Utf16", .bytes = UTF16_PACNEW, .isPresent = true },
				{ .name = "a mark before [Admin]", .folderName = "Close-SwitchAlone-Marked", .bytes = MARKED_PACNEW, .isPresent = true },
				{ .name = "[Admin] twice", .folderName = "Close-SwitchAlone-Twice", .bytes = TWICE_PACNEW, .isPresent = true },
				{ .name = "gone", .folderName = "Close-SwitchAlone-Gone", .bytes = "", .isPresent = false },
			};

			for (UnusableCopyCase const& copy : unusableCopies)
			{
				run.BeginCase(std::string("QueueStore Apply at the close: a switch off created alone, its copy ") + copy.name);
				QueueBench bench(folder, copy.folderName);
				std::string const dll = bench.User("Switched.dll");
				std::string const pacnew = bench.User("Switched_sc4pacnew.ini");
				bool const isReady = CHECK(run, bench.IsReady())
					&& CHECK(run, WriteTestFile(dll, DLL_BYTES))
					&& (!copy.isPresent || CHECK(run, WriteTestFile(pacnew, copy.bytes)));
				if (isReady)
				{
					QueueReport const report = SaveAndApply(run, bench, { MakeSwitchItem(dll, CreationSource::Pacnew, false) }, QueueMoment::Close, noLibraries);
					CHECK_EQUAL(run, ReadTestFile(bench.User("Switched.ini")), CREATED_OFF);
					CHECK_EQUAL(run, ReadTestFile(pacnew), copy.isPresent ? copy.bytes : NO_FILE);
					CheckCounts(run, report, 1, 0, 0);
					CHECK_EQUAL(run, JoinLines(report.problems), "");
					CheckQueueGone(run, bench);
				}
			}

			// A copy that cannot be read now may give the file whole later, so the switch waits
			run.BeginCase("QueueStore Apply at the close: a switch whose copy is held waits");
			{
				QueueBench bench(folder, "Close-SwitchCopyHeld");
				std::string const dll = bench.User("Held.dll");
				std::string const pacnew = bench.User("Held_sc4pacnew.ini");
				PendingItem const item = MakeSwitchItem(dll, CreationSource::Pacnew, false);
				if (CHECK(run, bench.IsReady()) && CHECK(run, WriteTestFile(dll, DLL_BYTES)) && CHECK(run, WriteTestFile(pacnew, PACNEW_ON)))
				{
					QueueReport report;
					{
						HeldFile const holder(HoldWithoutSharing(pacnew));
						if (CHECK(run, holder.IsOpen()))
						{
							report = SaveAndApply(run, bench, { item }, QueueMoment::Close, noLibraries);
						}
					}

					CHECK_EQUAL(run, ReadTestFile(bench.User("Held.ini")), NO_FILE);
					CheckCounts(run, report, 0, 1, 0);
					CheckQueueHolds(run, bench, { item });
				}
			}

			// Anything but a switch alone keeps today's rule: an unreadable copy fails the item,
			// which stays queued, and a gone one drops it with its sentence
			run.BeginCase("QueueStore Apply at the close: a settings edit from an unreadable copy stays");
			{
				QueueBench bench(folder, "Close-SettingsCopyRefused");
				std::string const dll = bench.User("Settings.dll");
				PendingItem const item = MakeSettingsItem(dll, CreationSource::Pacnew);
				if (CHECK(run, bench.IsReady()) && CHECK(run, WriteTestFile(dll, DLL_BYTES)) && CHECK(run, WriteTestFile(bench.User("Settings_sc4pacnew.ini"), UTF16_PACNEW)))
				{
					QueueReport const report = SaveAndApply(run, bench, { item }, QueueMoment::Close, noLibraries);
					CHECK_EQUAL(run, ReadTestFile(bench.User("Settings.ini")), NO_FILE);
					CheckCounts(run, report, 0, 1, 0);
					CheckQueueHolds(run, bench, { item });
				}
			}

			run.BeginCase("QueueStore Apply at the close: a settings edit dropped, its source gone");
			{
				QueueBench bench(folder, "Close-SourceGone");
				std::string const dll = bench.User("Lost.dll");
				if (CHECK(run, bench.IsReady()) && CHECK(run, WriteTestFile(dll, DLL_BYTES)))
				{
					QueueReport const report = SaveAndApply(run, bench, { MakeSettingsItem(dll, CreationSource::Pacnew) }, QueueMoment::Close, noLibraries);
					CHECK_EQUAL(run, ReadTestFile(bench.User("Lost.ini")), NO_FILE);
					CHECK_EQUAL(run, JoinLines(report.problems), "Lost.ini is missing, and Lost_sc4pacnew.ini, which it was to be created from, is gone too, so the changes waiting for it were dropped.");
					CHECK_EQUAL(run, JoinLines(report.droppedForMissingDll), "");
					CheckCounts(run, report, 0, 0, 0);
					CheckQueueGone(run, bench);
				}
			}

			// A switch folded into a settings creation from sc4pac's copy (6.5), the copy gone
			// by the close with no created keys to fall back to (PacnewOnly): the switch is kept,
			// made alone, and the settings edits beside it are dropped with one sentence. The
			// required key is left out too, as from any file made from the edits. Either way
			// round and either way switched, so the order the Accepts left is no matter.
			struct SwitchBesideSettingsCase
			{
				char const* name = "";
				char const* folderName = "";
				bool isOn = false;
				bool isSwitchFirst = false;
				std::string_view createdBytes;
			};

			SwitchBesideSettingsCase const switchBesideSettings[] = {
				{ .name = "off, after the settings", .folderName = "Close-SwitchBeside-Off", .isOn = false, .isSwitchFirst = false, .createdBytes = CREATED_OFF },
				{ .name = "on, before the settings", .folderName = "Close-SwitchBeside-On", .isOn = true, .isSwitchFirst = true, .createdBytes = CREATED_ON },
			};

			for (SwitchBesideSettingsCase const& beside : switchBesideSettings)
			{
				run.BeginCase(std::string("QueueStore Apply at the close: a switch beside settings made alone, its copy gone, ") + beside.name);
				QueueBench bench(folder, beside.folderName);
				std::string const dll = bench.User("Mixed.dll");
				if (CHECK(run, bench.IsReady()) && CHECK(run, WriteTestFile(dll, DLL_BYTES)))
				{
					PendingItem item = MakeSettingsItem(dll, CreationSource::Pacnew);
					item.edits.insert(beside.isSwitchFirst ? item.edits.begin() : item.edits.end(), MakeSwitchEdit(beside.isOn));
					item.requiredKeys = { MakeEdit("AutoSave", "FastSave", "true", CommentsAfterValues::Drop) };
					QueueReport const report = SaveAndApply(run, bench, { item }, QueueMoment::Close, noLibraries);
					CHECK_EQUAL(run, ReadTestFile(bench.User("Mixed.ini")), beside.createdBytes);
					CHECK_EQUAL(run, JoinLines(report.problems), "Mixed.ini was created with the switch alone, as Mixed_sc4pacnew.ini, which it was to be created from, was gone. The settings changes waiting for it were dropped. Make them again in Mod Options.");
					CHECK_EQUAL(run, JoinLines(report.droppedForMissingDll), "");
					CheckCounts(run, report, 1, 0, 0);
					CheckQueueGone(run, bench);
				}
			}

			// Created keys kept for CreateFile=Declaration still come first: the copy gone, the
			// file is made whole from them, the settings and the switch in place, nothing dropped
			run.BeginCase("QueueStore Apply at the close: a switch beside settings, its copy gone, made from the created keys");
			{
				QueueBench bench(folder, "Close-SwitchBeside-Declared");
				std::string const dll = bench.User("Declared.dll");
				if (CHECK(run, bench.IsReady()) && CHECK(run, WriteTestFile(dll, DLL_BYTES)))
				{
					PendingItem item = MakeSettingsItem(dll, CreationSource::Pacnew);
					item.edits.push_back(MakeSwitchEdit(false));
					item.createdKeys = { MakeEdit("AutoSave", "IntervalInMinutes", "15", CommentsAfterValues::Drop), MakeEdit("AutoSave", "FastSave", "true", CommentsAfterValues::Drop) };
					QueueReport const report = SaveAndApply(run, bench, { item }, QueueMoment::Close, noLibraries);
					CHECK_EQUAL(run, ReadTestFile(bench.User("Declared.ini")), "; Created by SC4 Options API\n[AutoSave]\nIntervalInMinutes=30\nFastSave=true\n\n[Admin]\nEnabled=false\n");
					CHECK_EQUAL(run, JoinLines(report.problems), "");
					CheckCounts(run, report, 2, 0, 0);
					CheckQueueGone(run, bench);
				}
			}

			// A creation from the edits is the switch's own (6.5), but a switch saved alone after
			// a settings creation was queued (plan step 5's switch path, for a build the
			// declaration does not know) gives the merged item that source with the settings edit
			// still in it. The file is made from the switch alone, never as a partial settings
			// file, and the settings edit is dropped with its sentence.
			run.BeginCase("QueueStore Apply at the close: a creation from the edits writes the switch alone");
			{
				QueueBench bench(folder, "Close-Edits-SwitchAlone");
				std::string const dll = bench.Game("Merged.dll");
				if (CHECK(run, bench.IsReady()) && CHECK(run, WriteTestFile(dll, DLL_BYTES)))
				{
					PendingItem item = MakeSettingsItem(dll, CreationSource::Edits);
					item.edits.push_back(MakeSwitchEdit(false));
					QueueReport const report = SaveAndApply(run, bench, { item }, QueueMoment::Close, noLibraries);
					CHECK_EQUAL(run, ReadTestFile(bench.Game("Merged.ini")), CREATED_OFF);
					CHECK_EQUAL(run, JoinLines(report.problems), "Merged.ini was created with the switch alone, as SC4 Options API may only create it to switch the mod. The settings changes waiting for it were dropped. Make them again in Mod Options.");
					CheckCounts(run, report, 1, 0, 0);
					CheckQueueGone(run, bench);
				}
			}

			// Switched back on after that, the switch goes as held and the settings edit stays
			// alone under the same source: nothing may make the file, so nothing is made
			run.BeginCase("QueueStore Apply at the close: a creation from the edits without a switch is dropped");
			{
				QueueBench bench(folder, "Close-Edits-NoSwitch");
				std::string const dll = bench.Game("Stray.dll");
				if (CHECK(run, bench.IsReady()) && CHECK(run, WriteTestFile(dll, DLL_BYTES)))
				{
					QueueReport const report = SaveAndApply(run, bench, { MakeSettingsItem(dll, CreationSource::Edits) }, QueueMoment::Close, noLibraries);
					CHECK_EQUAL(run, ReadTestFile(bench.Game("Stray.ini")), NO_FILE);
					CHECK_EQUAL(run, JoinLines(report.problems), "Stray.ini is missing, and SC4 Options API may only create it to switch the mod, so the settings changes waiting for it were dropped.");
					CHECK_EQUAL(run, JoinLines(report.droppedForMissingDll), "");
					CheckCounts(run, report, 0, 0, 0);
					CheckQueueGone(run, bench);
				}
			}

			// Pending.ini is saved with the item reduced to its switch before the file is made,
			// so the settings edits are gone for good once that save is done: a creation that
			// fails after it keeps the switch alone queued, and the page says the settings
			// changes were dropped, as no later try will
			run.BeginCase("QueueStore Apply at the close: a failed creation from the switch alone keeps the switch");
			{
				QueueBench bench(folder, "Close-SwitchBeside-Failed");
				std::string const dll = bench.User("Mixed.dll");
				PendingItem item = MakeSettingsItem(dll, CreationSource::Pacnew);
				item.edits.push_back(MakeSwitchEdit(false));

				// A folder where the write record's temporary file goes ("<name>.<process
				// id>.tmp", as IniFiles.cpp names it): the record cannot be made, so the
				// creation fails before it writes anything, and Writing.ini is never there to
				// hold the queue back whole instead
				std::string const recordTemporary = bench.State("Writing.ini." + std::to_string(GetCurrentProcessId()) + ".tmp");
				std::string reason;
				bool const isReady = CHECK(run, bench.IsReady())
					&& CHECK(run, WriteTestFile(dll, DLL_BYTES))
					&& CHECK(run, bench.GetStore().Replace(MakeQueue({ item }), reason))
					&& CHECK(run, MakeFolder(recordTemporary));
				if (isReady)
				{
					QueueReport report;
					bench.GetStore().Apply(QueueMoment::Close, noLibraries, report);
					CHECK_EQUAL(run, ReadTestFile(bench.User("Mixed.ini")), NO_FILE);
					CHECK_EQUAL(run, JoinLines(report.problems), "The settings changes waiting for Mixed.ini were dropped, as Mixed_sc4pacnew.ini, which it was to be created from, was gone. Make them again in Mod Options.");
					CheckCounts(run, report, 0, 1, 0);
					CheckQueueHolds(run, bench, { MakeSwitchItem(dll, CreationSource::Pacnew, false) });
				}
			}

			// The review's case: Pending.ini cannot be saved at the close (another program holds
			// it), so had the file been made from the switch alone, Pending.ini would still list
			// the settings edits it left out, and the next start, finding the bare file, would
			// write them into it in place, a partial settings file. The save of the item reduced
			// to its switch comes first, so its failure creates nothing this time, the item
			// failing whole; the next start then makes the file from the switch alone.
			struct SaveFirstCase
			{
				char const* name = "";
				char const* folderName = "";
				CreationSource source = CreationSource::None;
				char const* droppedSentence = "";
			};

			SaveFirstCase const saveFirstCases[] = {
				{ .name = "its copy gone", .folderName = "Close-SaveFirst-Pacnew", .source = CreationSource::Pacnew, .droppedSentence = "Mixed.ini was created with the switch alone, as Mixed_sc4pacnew.ini, which it was to be created from, was gone. The settings changes waiting for it were dropped. Make them again in Mod Options." },
				{ .name = "from the edits", .folderName = "Close-SaveFirst-Edits", .source = CreationSource::Edits, .droppedSentence = "Mixed.ini was created with the switch alone, as SC4 Options API may only create it to switch the mod. The settings changes waiting for it were dropped. Make them again in Mod Options." },
			};

			for (SaveFirstCase const& saveFirst : saveFirstCases)
			{
				run.BeginCase(std::string("QueueStore Apply at the close: no switch alone made while Pending.ini cannot be saved, ") + saveFirst.name);
				QueueBench bench(folder, saveFirst.folderName);
				std::string const dll = bench.User("Mixed.dll");
				std::string const target = bench.User("Mixed.ini");
				PendingItem item = MakeSettingsItem(dll, saveFirst.source);
				item.edits.push_back(MakeSwitchEdit(false));
				std::string reason;
				bool const isReady = CHECK(run, bench.IsReady())
					&& CHECK(run, WriteTestFile(dll, DLL_BYTES))
					&& CHECK(run, bench.GetStore().Replace(MakeQueue({ item }), reason));
				if (!isReady)
				{
					continue;
				}

				QueueReport closeReport;
				{
					HeldFile const holder(HoldSharingReads(bench.State("Pending.ini")));
					if (CHECK(run, holder.IsOpen()))
					{
						bench.GetStore().Apply(QueueMoment::Close, noLibraries, closeReport);
					}
				}

				CHECK_EQUAL(run, ReadTestFile(target), NO_FILE);
				CHECK_EQUAL(run, JoinLines(closeReport.problems), "Mixed.ini was not created this time, as Pending.ini could not be saved first: access denied (error 5).\nPending.ini could not be saved: access denied (error 5). It may still list changes that were saved.");
				CheckCounts(run, closeReport, 0, 2, 0);
				CHECK_EQUAL(run, ReadTestFile(bench.State("Pending.ini")), MakeQueue({ item }).Save());

				// The next start reads the same Pending.ini and makes the file then, from the
				// switch alone, its settings edits dropped and said
				QueueStore nextStart(bench.GetWriter());
				QueueReport startReport;
				CHECK(run, nextStart.Load(startReport));
				nextStart.RecoverTornWrite(startReport);
				nextStart.Apply(QueueMoment::Start, noLibraries, startReport);
				CHECK_EQUAL(run, ReadTestFile(target), CREATED_OFF);
				CHECK_EQUAL(run, JoinLines(startReport.problems), saveFirst.droppedSentence);
				CheckCounts(run, startReport, 1, 0, 0);
				CHECK(run, nextStart.GetQueue().IsEmpty());
				CHECK_EQUAL(run, ReadTestFile(bench.State("Pending.ini")), NO_FILE);
			}

			// A switch beside settings whose copy is there at the close but cannot give the file
			// (6.5): the copy changed since Accept, as an sc4pac update may change it. The switch
			// is never lost to it: made alone, as for a copy gone, the settings edits dropped
			// and said, or from the created keys when the item kept them.
			for (UnusableCopyCase const& copy : unusableCopies)
			{
				if (!copy.isPresent)
				{
					continue;
				}

				run.BeginCase(std::string("QueueStore Apply at the close: a switch beside settings made alone, its copy ") + copy.name);
				QueueBench bench(folder, std::string(copy.folderName) + "-Beside");
				std::string const dll = bench.User("Mixed.dll");
				std::string const pacnew = bench.User("Mixed_sc4pacnew.ini");
				if (CHECK(run, bench.IsReady()) && CHECK(run, WriteTestFile(dll, DLL_BYTES)) && CHECK(run, WriteTestFile(pacnew, copy.bytes)))
				{
					PendingItem item = MakeSettingsItem(dll, CreationSource::Pacnew);
					item.edits.push_back(MakeSwitchEdit(false));
					QueueReport const report = SaveAndApply(run, bench, { item }, QueueMoment::Close, noLibraries);
					CHECK_EQUAL(run, ReadTestFile(bench.User("Mixed.ini")), CREATED_OFF);
					CHECK_EQUAL(run, ReadTestFile(pacnew), copy.bytes);
					CHECK_EQUAL(run, JoinLines(report.problems), "Mixed.ini was created with the switch alone, as Mixed_sc4pacnew.ini, which it was to be created from, could not be used. The settings changes waiting for it were dropped. Make them again in Mod Options.");
					CheckCounts(run, report, 1, 0, 0);
					CheckQueueGone(run, bench);
				}

				run.BeginCase(std::string("QueueStore Apply at the close: a switch beside settings made from the created keys, its copy ") + copy.name);
				QueueBench declared(folder, std::string(copy.folderName) + "-Declared");
				std::string const declaredDll = declared.User("Declared.dll");
				if (CHECK(run, declared.IsReady()) && CHECK(run, WriteTestFile(declaredDll, DLL_BYTES)) && CHECK(run, WriteTestFile(declared.User("Declared_sc4pacnew.ini"), copy.bytes)))
				{
					PendingItem item = MakeSettingsItem(declaredDll, CreationSource::Pacnew);
					item.edits.push_back(MakeSwitchEdit(false));
					item.createdKeys = { MakeEdit("AutoSave", "IntervalInMinutes", "15", CommentsAfterValues::Drop), MakeEdit("AutoSave", "FastSave", "true", CommentsAfterValues::Drop) };
					QueueReport const report = SaveAndApply(run, declared, { item }, QueueMoment::Close, noLibraries);
					CHECK_EQUAL(run, ReadTestFile(declared.User("Declared.ini")), "; Created by SC4 Options API\n[AutoSave]\nIntervalInMinutes=30\nFastSave=true\n\n[Admin]\nEnabled=false\n");
					CHECK_EQUAL(run, JoinLines(report.problems), "");
					CheckCounts(run, report, 2, 0, 0);
					CheckQueueGone(run, declared);
				}
			}

			// A switch alone falls back the same way: the created keys a folded switch kept come
			// before the bare [Admin] file, as they do for a copy gone (PlanFlush)
			run.BeginCase("QueueStore Apply at the close: a switch alone made from the created keys, its copy UTF-16");
			{
				QueueBench bench(folder, "Close-SwitchOnly-Utf16-Declared");
				std::string const dll = bench.User("Declared.dll");
				if (CHECK(run, bench.IsReady()) && CHECK(run, WriteTestFile(dll, DLL_BYTES)) && CHECK(run, WriteTestFile(bench.User("Declared_sc4pacnew.ini"), UTF16_PACNEW)))
				{
					PendingItem item = MakeSwitchItem(dll, CreationSource::Pacnew, false);
					item.createdKeys = { MakeEdit("AutoSave", "IntervalInMinutes", "15", CommentsAfterValues::Drop) };
					QueueReport const report = SaveAndApply(run, bench, { item }, QueueMoment::Close, noLibraries);
					CHECK_EQUAL(run, ReadTestFile(bench.User("Declared.ini")), "; Created by SC4 Options API\n[AutoSave]\nIntervalInMinutes=15\n\n[Admin]\nEnabled=false\n");
					CHECK_EQUAL(run, JoinLines(report.problems), "");
					CheckCounts(run, report, 1, 0, 0);
					CheckQueueGone(run, bench);
				}
			}

			// Settings alone whose copy is there but no try can read as it is (UTF-16 since an
			// sc4pac update, say) fall back to the created keys as for a copy gone, rather than
			// fail at every start and close while the file they fall back to is right there
			run.BeginCase("QueueStore Apply at the close: a settings creation made from the created keys, its copy UTF-16");
			{
				QueueBench bench(folder, "Close-SettingsOnly-Utf16-Declared");
				std::string const dll = bench.User("Declared.dll");
				if (CHECK(run, bench.IsReady()) && CHECK(run, WriteTestFile(dll, DLL_BYTES)) && CHECK(run, WriteTestFile(bench.User("Declared_sc4pacnew.ini"), UTF16_PACNEW)))
				{
					PendingItem item = MakeSettingsItem(dll, CreationSource::Pacnew);
					item.createdKeys = { MakeEdit("AutoSave", "IntervalInMinutes", "15", CommentsAfterValues::Drop), MakeEdit("AutoSave", "FastSave", "true", CommentsAfterValues::Drop) };
					QueueReport const report = SaveAndApply(run, bench, { item }, QueueMoment::Close, noLibraries);
					CHECK_EQUAL(run, ReadTestFile(bench.User("Declared.ini")), "; Created by SC4 Options API\n[AutoSave]\nIntervalInMinutes=30\nFastSave=true\n");
					CHECK_EQUAL(run, JoinLines(report.problems), "");
					CheckCounts(run, report, 1, 0, 0);
					CheckQueueGone(run, bench);
				}
			}

			// A row with AddKey=no may be saved from sc4pac's copy when the copy holds its key,
			// but its key is never among the created keys (SettingsSave.cpp). When the file is
			// made from those instead, the copy gone or unusable by the close, the edit is left
			// out and said, so the file never holds a key the mod does not want added; one left
			// with nothing the player asked for makes no file at all.
			struct UnaddableCase
			{
				char const* name = "";
				char const* folderName = "";
				bool hasSettings = false;
				bool hasSwitch = false;
				std::string_view copyBytes;
				bool isCopyPresent = false;
				std::string_view createdBytes;
				char const* sentence = "";
				size_t savedChanges = 0;
			};

			UnaddableCase const unaddableCases[] = {
				{ .name = "its copy gone", .folderName = "Close-Unaddable-Gone", .hasSettings = true, .hasSwitch = false, .copyBytes = "", .isCopyPresent = false, .createdBytes = "; Created by SC4 Options API\n[AutoSave]\nIntervalInMinutes=30\n", .sentence = "The change to Fixed in [AutoSave] of Fixing.ini was dropped: Fixing_sc4pacnew.ini, which it was to be created from, was gone, so Fixing.ini is created without Fixed, and Fixing does not want it added.", .savedChanges = 1 },
				{ .name = "its copy UTF-16, a switch beside it", .folderName = "Close-Unaddable-Utf16", .hasSettings = true, .hasSwitch = true, .copyBytes = UTF16_PACNEW, .isCopyPresent = true, .createdBytes = "; Created by SC4 Options API\n[AutoSave]\nIntervalInMinutes=30\n\n[Admin]\nEnabled=false\n", .sentence = "The change to Fixed in [AutoSave] of Fixing.ini was dropped: Fixing_sc4pacnew.ini, which it was to be created from, could not be used, so Fixing.ini is created without Fixed, and Fixing does not want it added.", .savedChanges = 2 },
				{ .name = "its copy gone, nothing else asked for", .folderName = "Close-Unaddable-Alone", .hasSettings = false, .hasSwitch = false, .copyBytes = "", .isCopyPresent = false, .createdBytes = NO_FILE, .sentence = "The change to Fixed in [AutoSave] of Fixing.ini was dropped: Fixing_sc4pacnew.ini, which it was to be created from, was gone, so Fixing.ini is created without Fixed, and Fixing does not want it added.", .savedChanges = 0 },
			};

			for (UnaddableCase const& unaddable : unaddableCases)
			{
				run.BeginCase(std::string("QueueStore Apply at the close: a key the mod does not want added left out of the created keys' file, ") + unaddable.name);
				QueueBench bench(folder, unaddable.folderName);
				std::string const dll = bench.User("Fixing.dll");
				bool const isReady = CHECK(run, bench.IsReady())
					&& CHECK(run, WriteTestFile(dll, DLL_BYTES))
					&& (!unaddable.isCopyPresent || CHECK(run, WriteTestFile(bench.User("Fixing_sc4pacnew.ini"), unaddable.copyBytes)));
				if (!isReady)
				{
					continue;
				}

				PendingItem item = unaddable.hasSettings ? MakeSettingsItem(dll, CreationSource::Pacnew) : MakeItem(LoaderIniPathOf(dll), dll, CreationSource::Pacnew, {});
				item.edits.push_back(MakeEdit("AutoSave", "Fixed", "false", CommentsAfterValues::Drop));
				if (unaddable.hasSwitch)
				{
					item.edits.push_back(MakeSwitchEdit(false));
				}

				item.createdKeys = { MakeEdit("AutoSave", "IntervalInMinutes", "15", CommentsAfterValues::Drop) };
				QueueReport const report = SaveAndApply(run, bench, { item }, QueueMoment::Close, noLibraries);
				CHECK_EQUAL(run, ReadTestFile(bench.User("Fixing.ini")), unaddable.createdBytes);
				CHECK_EQUAL(run, JoinLines(report.problems), unaddable.sentence);
				CheckCounts(run, report, unaddable.savedChanges, 0, 0);
				CheckQueueGone(run, bench);
			}

			// Pending.ini lagged behind a file made without such a key (its save failed after the
			// close, or the game crashed before it), so the next start finds the file there and
			// the edit still queued. The editor adds every missing key, so the edit is dropped
			// first, rather than add the key the file was made without.
			run.BeginCase("QueueStore Apply at the start: a key the mod does not want added is not added in place");
			{
				QueueBench bench(folder, "Start-Unaddable-InPlace");
				std::string const dll = bench.User("Fixing.dll");
				std::string const target = bench.User("Fixing.ini");
				std::string_view const made = "; Created by SC4 Options API\n[AutoSave]\nIntervalInMinutes=30\n";
				if (CHECK(run, bench.IsReady()) && CHECK(run, WriteTestFile(dll, DLL_BYTES)) && CHECK(run, WriteTestFile(target, made)))
				{
					PendingItem item = MakeSettingsItem(dll, CreationSource::Pacnew);
					item.edits.push_back(MakeEdit("AutoSave", "Fixed", "false", CommentsAfterValues::Drop));
					item.createdKeys = { MakeEdit("AutoSave", "IntervalInMinutes", "15", CommentsAfterValues::Drop) };
					ListedLibraries const libraries({ dll });
					QueueReport const report = SaveAndApply(run, bench, { item }, QueueMoment::Start, libraries);
					CHECK_EQUAL(run, ReadTestFile(target), made);
					CHECK_EQUAL(run, JoinLines(report.problems), "The change to Fixed in [AutoSave] of Fixing.ini was dropped: Fixing.ini has no Fixed, and Fixing does not want it added.");
					CheckCounts(run, report, 1, 0, 0);
					CheckQueueGone(run, bench);
				}
			}

			// A switch queued in place for the loader ini of a DLL that does not run, the ini
			// removed before the close: the switch is never lost to it, as the DLL would then
			// load without an ini. The file is made again from the switch alone, any settings
			// edits beside it dropped and said, as for a copy gone.
			struct RemovedIniCase
			{
				char const* name = "";
				char const* folderName = "";
				bool hasSettings = false;
				char const* sentence = "";
			};

			RemovedIniCase const removedIniCases[] = {
				{ .name = "a switch alone", .folderName = "Close-Removed-Switch", .hasSettings = false, .sentence = "" },
				{ .name = "a switch beside settings", .folderName = "Close-Removed-Mixed", .hasSettings = true, .sentence = "Removed.ini was created with the switch alone, as the file there before was removed. The settings changes waiting for it were dropped. Make them again in Mod Options." },
			};

			for (RemovedIniCase const& removed : removedIniCases)
			{
				run.BeginCase(std::string("QueueStore Apply at the close: a switch for a loader ini removed since made alone, ") + removed.name);
				QueueBench bench(folder, removed.folderName);
				std::string const dll = bench.Game("Removed.dll");
				if (!CHECK(run, bench.IsReady()) || !CHECK(run, WriteTestFile(dll, DLL_BYTES)))
				{
					continue;
				}

				PendingItem item = removed.hasSettings ? MakeSettingsItem(dll, CreationSource::None) : MakeItem(LoaderIniPathOf(dll), dll, CreationSource::None, {});
				item.edits.push_back(MakeSwitchEdit(false));
				QueueReport const report = SaveAndApply(run, bench, { item }, QueueMoment::Close, noLibraries);
				CHECK_EQUAL(run, ReadTestFile(bench.Game("Removed.ini")), CREATED_OFF);
				CHECK_EQUAL(run, JoinLines(report.problems), removed.sentence);
				CheckCounts(run, report, 1, 0, 0);
				CheckQueueGone(run, bench);
			}

			// A switch on needs no file: a DLL without a loader ini loads, so nothing is made,
			// and the settings beside it go with the item, said as for settings alone
			run.BeginCase("QueueStore Apply at the close: a switch on for a loader ini removed since makes no file");
			{
				QueueBench bench(folder, "Close-Removed-On");
				std::string const dll = bench.Game("Removed.dll");
				if (CHECK(run, bench.IsReady()) && CHECK(run, WriteTestFile(dll, DLL_BYTES)))
				{
					PendingItem item = MakeSettingsItem(dll, CreationSource::None);
					item.edits.push_back(MakeSwitchEdit(true));
					QueueReport const report = SaveAndApply(run, bench, { item }, QueueMoment::Close, noLibraries);
					CHECK_EQUAL(run, ReadTestFile(bench.Game("Removed.ini")), NO_FILE);
					CHECK_EQUAL(run, JoinLines(report.problems), "Removed.ini is gone, so the changes waiting for it were dropped.");
					CheckCounts(run, report, 0, 0, 0);
					CheckQueueGone(run, bench);
				}
			}

			// A switch off with sc4pac's copy beside the removed ini: made from the copy, as 6.5
			// makes a missing loader ini, so the settings beside the switch are kept too
			run.BeginCase("QueueStore Apply at the close: a switch off for a loader ini removed since is made from its copy");
			{
				QueueBench bench(folder, "Close-Removed-Copy");
				std::string const dll = bench.Game("Removed.dll");
				if (CHECK(run, bench.IsReady()) && CHECK(run, WriteTestFile(dll, DLL_BYTES)) && CHECK(run, WriteTestFile(bench.Game("Removed_sc4pacnew.ini"), PACNEW_ON)))
				{
					PendingItem item = MakeSettingsItem(dll, CreationSource::None);
					item.edits.push_back(MakeSwitchEdit(false));
					QueueReport const report = SaveAndApply(run, bench, { item }, QueueMoment::Close, noLibraries);
					CHECK_EQUAL(run, ReadTestFile(bench.Game("Removed.ini")), PACNEW_OFF_30);
					CHECK_EQUAL(run, JoinLines(report.problems), "");
					CheckCounts(run, report, 2, 0, 0);
					CheckQueueGone(run, bench);
				}
			}

			// Without a switch nothing may make it: dropped and said, as before
			run.BeginCase("QueueStore Apply at the close: settings for a loader ini removed since are dropped");
			{
				QueueBench bench(folder, "Close-Removed-Settings");
				std::string const dll = bench.Game("Removed.dll");
				if (CHECK(run, bench.IsReady()) && CHECK(run, WriteTestFile(dll, DLL_BYTES)))
				{
					QueueReport const report = SaveAndApply(run, bench, { MakeSettingsItem(dll, CreationSource::None) }, QueueMoment::Close, noLibraries);
					CHECK_EQUAL(run, ReadTestFile(bench.Game("Removed.ini")), NO_FILE);
					CHECK_EQUAL(run, JoinLines(report.problems), "Removed.ini is gone, so the changes waiting for it were dropped.");
					CheckCounts(run, report, 0, 0, 0);
					CheckQueueGone(run, bench);
				}
			}

			// The host row's "Create X.ini with the settings below" ticked beside a switch, on a
			// page whose file only sc4pac's copy may give: with the copy gone or unusable the
			// file holds the switch alone, which the page must say, as the player asked for the
			// mod's settings and the mod needs them
			struct RequestedCase
			{
				char const* name = "";
				char const* folderName = "";
				bool isCopyPresent = false;
				char const* sentence = "";
			};

			RequestedCase const requestedCases[] = {
				{ .name = "its copy gone", .folderName = "Close-Requested-Gone", .isCopyPresent = false, .sentence = "Mixed.ini was created with the switch alone, as Mixed_sc4pacnew.ini, which it was to be created from, was gone, so it holds none of Mixed's settings." },
				{ .name = "its copy UTF-16", .folderName = "Close-Requested-Utf16", .isCopyPresent = true, .sentence = "Mixed.ini was created with the switch alone, as Mixed_sc4pacnew.ini, which it was to be created from, could not be used, so it holds none of Mixed's settings." },
			};

			for (RequestedCase const& requested : requestedCases)
			{
				run.BeginCase(std::string("QueueStore Apply at the close: a creation asked for, made with the switch alone, ") + requested.name);
				QueueBench bench(folder, requested.folderName);
				std::string const dll = bench.User("Mixed.dll");
				bool const isReady = CHECK(run, bench.IsReady())
					&& CHECK(run, WriteTestFile(dll, DLL_BYTES))
					&& (!requested.isCopyPresent || CHECK(run, WriteTestFile(bench.User("Mixed_sc4pacnew.ini"), UTF16_PACNEW)));
				if (isReady)
				{
					PendingItem item = MakeSwitchItem(dll, CreationSource::Pacnew, false);
					item.isCreationRequested = true;
					QueueReport const report = SaveAndApply(run, bench, { item }, QueueMoment::Close, noLibraries);
					CHECK_EQUAL(run, ReadTestFile(bench.User("Mixed.ini")), CREATED_OFF);
					CHECK_EQUAL(run, JoinLines(report.problems), requested.sentence);
					CheckCounts(run, report, 1, 0, 0);
					CheckQueueGone(run, bench);
				}
			}

			// The created keys at the values the page showed, the edit over its key, then a
			// required key neither gave
			run.BeginCase("QueueStore Apply at the close: created from the declaration's keys");
			{
				QueueBench bench(folder, "Close-Declaration");
				std::string const dll = bench.Game("Declared.dll");
				std::string const ini = bench.Game("Declared.ini");
				if (CHECK(run, bench.IsReady()) && CHECK(run, WriteTestFile(dll, DLL_BYTES)))
				{
					PendingItem item = MakeItem(ini, dll, CreationSource::Declaration, { MakeEdit("Settings", "B", "5", CommentsAfterValues::Drop) });
					item.createdKeys = { MakeEdit("Settings", "A", "1", CommentsAfterValues::Drop), MakeEdit("Settings", "B", "2", CommentsAfterValues::Drop) };
					item.requiredKeys = { MakeEdit("Settings", "C", "3", CommentsAfterValues::Drop) };
					QueueReport const report = SaveAndApply(run, bench, { item }, QueueMoment::Close, noLibraries);
					CHECK_EQUAL(run, ReadTestFile(ini), "; Created by SC4 Options API\n[Settings]\nA=1\nB=5\nC=3\n");
					CheckCounts(run, report, 1, 0, 0);
					CheckQueueGone(run, bench);
				}
			}

			// [Admin] and Enabled=false alone, for a DLL without an ini or a copy (6.5)
			run.BeginCase("QueueStore Apply at the close: created from the edits alone");
			{
				QueueBench bench(folder, "Close-Edits");
				std::string const dll = bench.Game("Bare.dll");
				if (CHECK(run, bench.IsReady()) && CHECK(run, WriteTestFile(dll, DLL_BYTES)))
				{
					QueueReport const report = SaveAndApply(run, bench, { MakeSwitchItem(dll, CreationSource::Edits, false) }, QueueMoment::Close, noLibraries);
					CHECK_EQUAL(run, ReadTestFile(bench.Game("Bare.ini")), CREATED_OFF);
					CheckCounts(run, report, 1, 0, 0);
					CheckQueueGone(run, bench);
				}
			}

			// Named for the page once per item, and nothing created for a DLL that is gone
			run.BeginCase("QueueStore Apply at the close: dropped, its DLL gone");
			{
				QueueBench bench(folder, "Close-DllGone");
				std::string const dll = bench.User("Gone.dll");
				if (CHECK(run, bench.IsReady()))
				{
					QueueReport const report = SaveAndApply(run, bench, { MakeSwitchItem(dll, CreationSource::Edits, false) }, QueueMoment::Close, noLibraries);
					CHECK_EQUAL(run, ReadTestFile(bench.User("Gone.ini")), NO_FILE);
					CHECK_EQUAL(run, JoinLines(report.droppedForMissingDll), "Gone.dll");
					CHECK_EQUAL(run, JoinLines(report.problems), "");
					CheckCounts(run, report, 0, 0, 0);
					CheckQueueGone(run, bench);
				}
			}

			// A DLL Windows will not say is there may be there: the item waits rather than being
			// dropped for good, and goes through once the DLL can be seen again
			run.BeginCase("QueueStore Apply at the close: a DLL that cannot be checked keeps its item");
			{
				QueueBench bench(folder, "Close-DllUnchecked");
				std::string const hiddenFolder = bench.Game("Hidden");
				std::string const dll = bench.Game("Hidden\\Probe.dll");
				std::string const ini = bench.Game("Probe.ini");
				PendingItem const item = MakeItem(ini, dll, CreationSource::None, { MakeSwitchEdit(false) });
				if (CHECK(run, bench.IsReady()) && CHECK(run, WriteTestFile(ini, ON_INI)) && CHECK(run, MakeUncheckableDll(hiddenFolder, dll)))
				{
					CHECK_EQUAL(run, GetPathState(dll), PathState::Unknown);
					QueueReport const report = SaveAndApply(run, bench, { item }, QueueMoment::Close, noLibraries);
					CHECK_EQUAL(run, ReadTestFile(ini), ON_INI);
					CHECK_EQUAL(run, JoinLines(report.droppedForMissingDll), "");
					CheckCounts(run, report, 0, 1, 0);
					CheckQueueHolds(run, bench, { item });
				}

				if (CHECK(run, RevealUncheckableDll(hiddenFolder, dll)))
				{
					QueueReport report;
					bench.GetStore().Apply(QueueMoment::Close, noLibraries, report);
					CHECK_EQUAL(run, ReadTestFile(ini), OFF_INI);
					CheckCounts(run, report, 1, 0, 0);
					CheckQueueGone(run, bench);
				}
			}

			// The edit refused for good is dropped with its sentence; the rest is written
			run.BeginCase("QueueStore Apply at the close: a refused edit dropped, the rest written");
			{
				QueueBench bench(folder, "Close-Refused");
				std::string const dll = bench.Game("Twice.dll");
				std::string const ini = bench.Game("Twice.ini");
				if (CHECK(run, bench.IsReady()) && CHECK(run, WriteTestFile(dll, DLL_BYTES)) && CHECK(run, WriteTestFile(ini, "[Settings]\nA=1\n[Settings]\nA=2\n[Admin]\nEnabled=true\n")))
				{
					PendingItem const item = MakeItem(ini, dll, CreationSource::None, { MakeEdit("Settings", "A", "5", CommentsAfterValues::Drop), MakeSwitchEdit(false) });
					QueueReport const report = SaveAndApply(run, bench, { item }, QueueMoment::Close, noLibraries);
					CHECK_EQUAL(run, ReadTestFile(ini), "[Settings]\nA=1\n[Settings]\nA=2\n[Admin]\nEnabled=false\n");
					CHECK_EQUAL(run, JoinLines(report.problems), "The change to A in [Settings] of Twice.ini was dropped: it holds [Settings] twice. Fix the file, then make the change again.");
					CheckCounts(run, report, 1, 0, 0);
					CheckQueueGone(run, bench);
				}
			}

			// Nothing the player asked for is left: no write, no backup, the item gone
			run.BeginCase("QueueStore Apply at the close: every edit refused");
			{
				QueueBench bench(folder, "Close-AllRefused");
				std::string const dll = bench.Game("Refused.dll");
				std::string const ini = bench.Game("Refused.ini");
				std::string const bytes = "[Admin]\nEnabled=true\nEnabled=true\n";
				if (CHECK(run, bench.IsReady()) && CHECK(run, WriteTestFile(dll, DLL_BYTES)) && CHECK(run, WriteTestFile(ini, bytes)))
				{
					QueueReport const report = SaveAndApply(run, bench, { MakeSwitchItem(dll, CreationSource::None, false) }, QueueMoment::Close, noLibraries);
					CHECK_EQUAL(run, ReadTestFile(ini), bytes);
					CHECK(run, !DoesPathExist(bench.State("Backups")));
					CHECK_EQUAL(run, JoinLines(report.problems), "The change to Enabled in [Admin] of Refused.ini was dropped: it holds Enabled twice in [Admin]. Fix the file, then make the change again.");
					CheckCounts(run, report, 0, 0, 0);
					CheckQueueGone(run, bench);
				}
			}

			// A file holding the queued value is not written, so its time stays, but the change
			// counts as saved and leaves the queue
			run.BeginCase("QueueStore Apply at the close: held already, nothing written");
			{
				QueueBench bench(folder, "Close-Held");
				std::string const dll = bench.Game("Same.dll");
				std::string const ini = bench.Game("Same.ini");
				if (CHECK(run, bench.IsReady()) && CHECK(run, WriteTestFile(dll, DLL_BYTES)) && CHECK(run, WriteTestFile(ini, OFF_INI)))
				{
					QueueReport const report = SaveAndApply(run, bench, { MakeSwitchItem(dll, CreationSource::None, false) }, QueueMoment::Close, noLibraries);
					CHECK_EQUAL(run, ReadTestFile(ini), OFF_INI);
					CHECK(run, !DoesPathExist(bench.State("Backups")));
					CheckCounts(run, report, 1, 0, 0);
					CheckQueueGone(run, bench);
				}
			}

			// A byte order mark hides [Admin] from the game, so Enabled=false written there would
			// leave the DLL on: the edit does not read back, nothing is written, the item stays
			run.BeginCase("QueueStore Apply at the close: an edit that would not read back stays");
			{
				QueueBench bench(folder, "Close-NotReadBack");
				std::string const dll = bench.Game("Marked.dll");
				std::string const ini = bench.Game("Marked.ini");
				std::string const bytes = "\xEF\xBB\xBF[Admin]\nEnabled=true\n";
				if (CHECK(run, bench.IsReady()) && CHECK(run, WriteTestFile(dll, DLL_BYTES)) && CHECK(run, WriteTestFile(ini, bytes)))
				{
					PendingItem const item = MakeSwitchItem(dll, CreationSource::None, false);
					QueueReport const report = SaveAndApply(run, bench, { item }, QueueMoment::Close, noLibraries);
					CHECK_EQUAL(run, ReadTestFile(ini), bytes);
					CheckCounts(run, report, 0, 1, 0);
					CheckQueueHolds(run, bench, { item });
				}
			}

			// In order: the failed item stays whole and Pending.ini holds it alone after
			run.BeginCase("QueueStore Apply at the close: a failed write keeps its item");
			{
				QueueBench bench(folder, "Close-Failed");
				std::string const lockedDll = bench.Game("Locked.dll");
				std::string const lockedIni = bench.Game("Locked.ini");
				std::string const fineDll = bench.Game("Fine.dll");
				std::string const fineIni = bench.Game("Fine.ini");
				bool const isReady = CHECK(run, bench.IsReady())
					&& CHECK(run, WriteTestFile(lockedDll, DLL_BYTES))
					&& CHECK(run, WriteTestFile(lockedIni, ON_INI))
					&& CHECK(run, SetReadOnly(lockedIni, true))
					&& CHECK(run, WriteTestFile(fineDll, DLL_BYTES))
					&& CHECK(run, WriteTestFile(fineIni, ON_INI));
				if (isReady)
				{
					PendingItem const locked = MakeSwitchItem(lockedDll, CreationSource::None, false);
					PendingItem const fine = MakeSwitchItem(fineDll, CreationSource::None, false);
					QueueReport const report = SaveAndApply(run, bench, { locked, fine }, QueueMoment::Close, noLibraries);
					CHECK_EQUAL(run, ReadTestFile(lockedIni), ON_INI);
					CHECK_EQUAL(run, ReadTestFile(fineIni), OFF_INI);
					CheckCounts(run, report, 1, 1, 0);
					CHECK_EQUAL(run, JoinLines(report.problems), "");
					CheckQueueHolds(run, bench, { locked });
				}

				SetReadOnly(lockedIni, false);
			}

			// A write record left for the next start stops every write (UnfinishedWrite), so the
			// queue waits whole, unread, and the record stays as it is. Here the file the record
			// names holds the queued switch off by chance: taken as saved, the item would go, and
			// the next start would put the backup, on, back over it and lose the switch.
			run.BeginCase("QueueStore Apply at the close: nothing done while a write record waits");
			{
				QueueBench bench(folder, "Close-RecordWaits");
				IniFileWriter& writer = bench.GetWriter();
				std::string const dll = bench.Game("Waiting.dll");
				std::string const ini = bench.Game("Waiting.ini");
				std::string const previousPath = bench.State("Backups\\Game\\Waiting.previous.ini");
				PendingItem const item = MakeSwitchItem(dll, CreationSource::None, false);
				ListedLibraries const libraries({ dll });
				bool const isReady = CHECK(run, bench.IsReady())
					&& CHECK(run, WriteTestFile(dll, DLL_BYTES))
					&& CHECK(run, WriteTestFile(ini, ON_INI))
					&& CHECK_EQUAL(run, writer.WriteInPlace(ini, ON_INI, OFF_INI).outcome, IniWriteOutcome::Written)
					&& CHECK_EQUAL(run, ReadTestFile(previousPath), ON_INI)
					&& CHECK(run, PlantRecord(writer, JournalKind::Edit, ini, PROBE_V3, previousPath));
				if (isReady)
				{
					std::string const recordBytes = ReadTestFile(writer.GetJournalPath());
					QueueReport const report = SaveAndApply(run, bench, { item }, QueueMoment::Close, noLibraries);
					CHECK_EQUAL(run, ReadTestFile(ini), OFF_INI);
					CheckCounts(run, report, 0, 1, 0);
					CHECK(run, report.isWaitingForRepair);
					CHECK_EQUAL(run, bench.GetStore().GetQueue().Save(), MakeQueue({ item }).Save());
					CHECK_EQUAL(run, ReadTestFile(bench.State("Pending.ini")), MakeQueue({ item }).Save());
					CHECK_EQUAL(run, ReadTestFile(writer.GetJournalPath()), recordBytes);

					// The next start puts the backup back, then writes the switch off for good
					QueueStore nextStart(writer);
					QueueReport nextReport;
					CHECK(run, nextStart.Load(nextReport));
					nextStart.RecoverTornWrite(nextReport);
					CHECK_EQUAL(run, ReadTestFile(ini), ON_INI);
					nextStart.Apply(QueueMoment::Start, libraries, nextReport);
					CHECK_EQUAL(run, ReadTestFile(ini), OFF_INI);
					CHECK(run, nextStart.GetQueue().IsEmpty());
					CHECK(run, !nextReport.isWaitingForRepair);
				}
			}

			// The writes stand; the queue in memory says what truly waits, the page says the file
			// may still list what was saved, and the store notes the file is behind until a save
			// brings it in line
			run.BeginCase("QueueStore Apply at the close: Pending.ini cannot be saved after");
			{
				QueueBench bench(folder, "Close-QueueReadOnly");
				std::string const dll = bench.Game("Fine.dll");
				std::string const ini = bench.Game("Fine.ini");
				std::string const queuePath = bench.State("Pending.ini");
				PendingItem const item = MakeSwitchItem(dll, CreationSource::None, false);
				std::string reason;
				bool const isReady = CHECK(run, bench.IsReady())
					&& CHECK(run, WriteTestFile(dll, DLL_BYTES))
					&& CHECK(run, WriteTestFile(ini, ON_INI))
					&& CHECK(run, bench.GetStore().Replace(MakeQueue({ item }), reason))
					&& CHECK(run, SetReadOnly(queuePath, true));
				if (isReady)
				{
					CHECK(run, !bench.GetStore().IsFileBehind());
					QueueReport report;
					bench.GetStore().Apply(QueueMoment::Close, noLibraries, report);
					CHECK_EQUAL(run, ReadTestFile(ini), OFF_INI);
					CheckCounts(run, report, 1, 0, 0);
					CHECK_EQUAL(run, JoinLines(report.problems), "Pending.ini could not be saved: access denied (error 5). It may still list changes that were saved.");
					CHECK(run, bench.GetStore().GetQueue().IsEmpty());
					CHECK(run, bench.GetStore().IsFileBehind());
					CHECK_EQUAL(run, ReadTestFile(queuePath), MakeQueue({ item }).Save());

					// Saved unchanged once it can be, which is what the window's next Accept does
					CHECK(run, SetReadOnly(queuePath, false));
					CHECK(run, bench.GetStore().Replace(PendingWrites(), reason));
					CHECK(run, !bench.GetStore().IsFileBehind());
					CHECK_EQUAL(run, ReadTestFile(queuePath), NO_FILE);
				}

				SetReadOnly(queuePath, false);
			}

			// The close writes every item, an Enabled=true for a DLL that did not load included
			run.BeginCase("QueueStore Apply at the close: nothing is held");
			{
				QueueBench bench(folder, "Close-NoHold");
				std::string const dll = bench.Game("Late.dll");
				std::string const ini = bench.Game("Late.ini");
				if (CHECK(run, bench.IsReady()) && CHECK(run, WriteTestFile(dll, DLL_BYTES)) && CHECK(run, WriteTestFile(ini, OFF_INI)))
				{
					QueueReport const report = SaveAndApply(run, bench, { MakeSwitchItem(dll, CreationSource::None, true) }, QueueMoment::Close, noLibraries);
					CHECK_EQUAL(run, ReadTestFile(ini), ON_INI);
					CheckCounts(run, report, 1, 0, 0);
					CheckQueueGone(run, bench);
				}
			}
		}

		/**
		 * The queue applied at the start, after a crash: Enabled=true held for an
		 * unlisted DLL (6.3).
		 */
		void TestApplyAtStart(TestRun& run, TestFolder const& folder)
		{
			ListedLibraries const noLibraries({});

			// The loader may have passed the DLL already, so switching it on waits for the close
			run.BeginCase("QueueStore Apply at the start: Enabled=true held for an unlisted DLL");
			{
				QueueBench bench(folder, "Start-Held");
				std::string const dll = bench.Game("Late.dll");
				std::string const ini = bench.Game("Late.ini");
				if (CHECK(run, bench.IsReady()) && CHECK(run, WriteTestFile(dll, DLL_BYTES)) && CHECK(run, WriteTestFile(ini, OFF_INI)))
				{
					PendingItem const item = MakeSwitchItem(dll, CreationSource::None, true);
					QueueReport const report = SaveAndApply(run, bench, { item }, QueueMoment::Start, noLibraries);
					CHECK_EQUAL(run, ReadTestFile(ini), OFF_INI);
					CheckCounts(run, report, 0, 0, 1);
					CheckQueueHolds(run, bench, { item });

					// The close that follows writes it
					QueueReport closeReport;
					bench.GetStore().Apply(QueueMoment::Close, noLibraries, closeReport);
					CHECK_EQUAL(run, ReadTestFile(ini), ON_INI);
					CheckCounts(run, closeReport, 1, 0, 0);
					CheckQueueGone(run, bench);
				}
			}

			// A listed DLL is past the loader for good, so the start writes it
			run.BeginCase("QueueStore Apply at the start: Enabled=true written for a listed DLL");
			{
				QueueBench bench(folder, "Start-Listed");
				std::string const dll = bench.Game("Listed.dll");
				std::string const ini = bench.Game("Listed.ini");
				if (CHECK(run, bench.IsReady()) && CHECK(run, WriteTestFile(dll, DLL_BYTES)) && CHECK(run, WriteTestFile(ini, OFF_INI)))
				{
					ListedLibraries const libraries({ dll });
					QueueReport const report = SaveAndApply(run, bench, { MakeSwitchItem(dll, CreationSource::None, true) }, QueueMoment::Start, libraries);
					CHECK_EQUAL(run, ReadTestFile(ini), ON_INI);
					CheckCounts(run, report, 1, 0, 0);
					CheckQueueGone(run, bench);
				}
			}

			// Off keeps the DLL out whenever the loader reads the file
			run.BeginCase("QueueStore Apply at the start: Enabled=false written for an unlisted DLL");
			{
				QueueBench bench(folder, "Start-Off");
				std::string const dll = bench.Game("Off.dll");
				std::string const ini = bench.Game("Off.ini");
				if (CHECK(run, bench.IsReady()) && CHECK(run, WriteTestFile(dll, DLL_BYTES)) && CHECK(run, WriteTestFile(ini, ON_INI)))
				{
					QueueReport const report = SaveAndApply(run, bench, { MakeSwitchItem(dll, CreationSource::None, false) }, QueueMoment::Start, noLibraries);
					CHECK_EQUAL(run, ReadTestFile(ini), OFF_INI);
					CheckCounts(run, report, 1, 0, 0);
					CheckQueueGone(run, bench);
				}
			}

			// The item's other edit goes now; its switch waits as an item of its own
			run.BeginCase("QueueStore Apply at the start: the rest written, Enabled=true held");
			{
				QueueBench bench(folder, "Start-Split");
				std::string const dll = bench.User("Split.dll");
				std::string const ini = bench.User("Split.ini");
				if (CHECK(run, bench.IsReady()) && CHECK(run, WriteTestFile(dll, DLL_BYTES)) && CHECK(run, WriteTestFile(ini, "[Admin]\nEnabled=false\n[Settings]\nA=1\n")))
				{
					PendingItem const item = MakeItem(ini, dll, CreationSource::None, { MakeEdit("Settings", "A", "2", CommentsAfterValues::Drop), MakeSwitchEdit(true) });
					QueueReport const report = SaveAndApply(run, bench, { item }, QueueMoment::Start, noLibraries);
					CHECK_EQUAL(run, ReadTestFile(ini), "[Admin]\nEnabled=false\n[Settings]\nA=2\n");
					CheckCounts(run, report, 1, 0, 1);
					CheckQueueHolds(run, bench, { MakeSwitchItem(dll, CreationSource::None, true) });
				}
			}

			// A held switch whose item is dropped with its DLL waits for nothing, so it is not
			// counted as waiting, and the start's summary says nothing waits
			run.BeginCase("QueueStore Apply at the start: a held switch dropped with its DLL is not held");
			{
				QueueBench bench(folder, "Start-HeldDropped");
				std::string const dll = bench.Game("Gone.dll");
				std::string const ini = bench.Game("Gone.ini");
				if (CHECK(run, bench.IsReady()) && CHECK(run, WriteTestFile(ini, "[Admin]\nEnabled=false\n[Settings]\nA=1\n")))
				{
					PendingItem const item = MakeItem(ini, dll, CreationSource::None, { MakeEdit("Settings", "A", "2", CommentsAfterValues::Drop), MakeSwitchEdit(true) });
					QueueReport const report = SaveAndApply(run, bench, { item }, QueueMoment::Start, noLibraries);
					CHECK_EQUAL(run, ReadTestFile(ini), "[Admin]\nEnabled=false\n[Settings]\nA=1\n");
					CheckCounts(run, report, 0, 0, 0);
					CHECK_EQUAL(run, JoinLines(report.droppedForMissingDll), "Gone.dll");
					CheckQueueGone(run, bench);
				}
			}

			// A failed write keeps the item whole, its held switch with it, which still waits for
			// the close and is counted so
			run.BeginCase("QueueStore Apply at the start: a held switch rides along with a failed item");
			{
				QueueBench bench(folder, "Start-HeldFailed");
				std::string const dll = bench.Game("Stuck.dll");
				std::string const ini = bench.Game("Stuck.ini");
				std::string const bytes = "[Admin]\nEnabled=false\n[Settings]\nA=1\n";
				bool const isReady = CHECK(run, bench.IsReady())
					&& CHECK(run, WriteTestFile(dll, DLL_BYTES))
					&& CHECK(run, WriteTestFile(ini, bytes))
					&& CHECK(run, SetReadOnly(ini, true));
				if (isReady)
				{
					PendingItem const item = MakeItem(ini, dll, CreationSource::None, { MakeEdit("Settings", "A", "2", CommentsAfterValues::Drop), MakeSwitchEdit(true) });
					QueueReport const report = SaveAndApply(run, bench, { item }, QueueMoment::Start, noLibraries);
					CHECK_EQUAL(run, ReadTestFile(ini), bytes);
					CheckCounts(run, report, 0, 1, 1);
					CheckQueueHolds(run, bench, { item });
				}

				SetReadOnly(ini, false);
			}

			// The creation goes now, from sc4pac's copy as it is, so the switch held back has a
			// file to be written into in place at the close
			run.BeginCase("QueueStore Apply at the start: a held switch's creation made now");
			{
				QueueBench bench(folder, "Start-HeldCreation");
				std::string const dll = bench.Game("SC4AutoSave.dll");
				std::string const ini = bench.Game("SC4AutoSave.ini");
				if (CHECK(run, bench.IsReady()) && CHECK(run, WriteTestFile(dll, DLL_BYTES)) && CHECK(run, WriteTestFile(bench.Game("SC4AutoSave_sc4pacnew.ini"), PACNEW_OFF)))
				{
					QueueReport const report = SaveAndApply(run, bench, { MakeSwitchItem(dll, CreationSource::Pacnew, true) }, QueueMoment::Start, noLibraries);
					CHECK_EQUAL(run, ReadTestFile(ini), PACNEW_OFF);
					CheckCounts(run, report, 0, 0, 1);
					CheckQueueHolds(run, bench, { MakeSwitchItem(dll, CreationSource::None, true) });

					QueueReport closeReport;
					bench.GetStore().Apply(QueueMoment::Close, noLibraries, closeReport);
					CHECK_EQUAL(run, ReadTestFile(ini), PACNEW_ON);
					CheckCounts(run, closeReport, 1, 0, 0);
					CheckQueueGone(run, bench);
				}
			}

			// Only a DLL's own loader ini is read by the loader, so another file holds nothing back
			run.BeginCase("QueueStore Apply at the start: another file's Enabled is written");
			{
				QueueBench bench(folder, "Start-OtherFile");
				std::string const dll = bench.Game("Other.dll");
				std::string const settings = bench.Game("OtherSettings.ini");
				if (CHECK(run, bench.IsReady()) && CHECK(run, WriteTestFile(dll, DLL_BYTES)) && CHECK(run, WriteTestFile(settings, OFF_INI)))
				{
					QueueReport const report = SaveAndApply(run, bench, { MakeItem(settings, dll, CreationSource::None, { MakeSwitchEdit(true) }) }, QueueMoment::Start, noLibraries);
					CHECK_EQUAL(run, ReadTestFile(settings), ON_INI);
					CheckCounts(run, report, 1, 0, 0);
					CheckQueueGone(run, bench);
				}
			}
		}

		/**
		 * A write record that cannot be used, and an edit the last session left half done
		 * (6.3).
		 */
		void TestEditRecovery(TestRun& run, TestFolder const& folder)
		{
			run.BeginCase("QueueStore RecoverTornWrite: no record does nothing");
			{
				QueueBench bench(folder, "Recover-None");
				if (CHECK(run, bench.IsReady()))
				{
					QueueReport report;
					bench.GetStore().RecoverTornWrite(report);
					CheckCounts(run, report, 0, 0, 0);
					CHECK_EQUAL(run, JoinLines(report.problems), "");
					CHECK(run, !DoesPathExist(bench.GetStateFolder()));
				}
			}

			// It names no file to check, and goes, or the message would come at every start and
			// every write would wait for it
			run.BeginCase("QueueStore RecoverTornWrite: a record SC4 Options API did not write");
			{
				QueueBench bench(folder, "Recover-Foreign");
				std::string reason;
				if (CHECK(run, bench.IsReady()) && CHECK(run, ReplaceFileWhole(bench.GetWriter().GetJournalPath(), "[Write]\nFormat=2\n", reason)))
				{
					QueueReport report;
					bench.GetStore().RecoverTornWrite(report);
					CHECK_EQUAL(run, JoinLines(report.problems), "Writing.ini could not be read (it is not a record SC4 Options API wrote), so a file the game may have stopped writing halfway was not checked.");
					CHECK_EQUAL(run, ReadTestFile(bench.GetWriter().GetJournalPath()), NO_FILE);
				}
			}

			run.BeginCase("QueueStore RecoverTornWrite: a record over 1 MiB");
			{
				QueueBench bench(folder, "Recover-RecordTooLarge");
				std::string reason;
				if (CHECK(run, bench.IsReady()) && CHECK(run, ReplaceFileWhole(bench.GetWriter().GetJournalPath(), std::string(MAXIMUM_INI_BYTES + 1, ';'), reason)))
				{
					QueueReport report;
					bench.GetStore().RecoverTornWrite(report);
					CHECK_EQUAL(run, JoinLines(report.problems), "Writing.ini could not be read (it is over 1 MiB), so a file the game may have stopped writing halfway was not checked.");
					CHECK_EQUAL(run, ReadTestFile(bench.GetWriter().GetJournalPath()), NO_FILE);
				}
			}

			// A record that cannot be read now may still name a file to repair: it stays, and the
			// next start, which can read it, repairs the file
			run.BeginCase("QueueStore RecoverTornWrite: a record held by another program stays");
			{
				QueueBench bench(folder, "Recover-RecordHeld");
				IniFileWriter& writer = bench.GetWriter();
				std::string const target = bench.User("Later.ini");
				bool const isReady = CHECK(run, bench.IsReady())
					&& CHECK(run, WriteTestFile(target, OLD_SETTINGS))
					&& CHECK_EQUAL(run, writer.WriteInPlace(target, OLD_SETTINGS, NEW_SETTINGS).outcome, IniWriteOutcome::Written)
					&& CHECK(run, WriteTestFile(target, TORN_SETTINGS))
					&& CHECK(run, PlantRecord(writer, JournalKind::Edit, target, NEWER_SETTINGS, writer.GetBackupPath(target, BackupKind::Previous)));
				if (isReady)
				{
					std::string const recordBytes = ReadTestFile(writer.GetJournalPath());
					{
						HeldFile const holder(HoldWithoutSharing(writer.GetJournalPath()));
						if (CHECK(run, holder.IsOpen()))
						{
							QueueReport report;
							bench.GetStore().RecoverTornWrite(report);
							CHECK_EQUAL(run, JoinLines(report.problems), "Writing.ini could not be read (the file is in use, error 32), so a file the game may have stopped writing halfway was not checked. " + std::string(RECORD_KEPT));
						}
					}

					CHECK_EQUAL(run, ReadTestFile(writer.GetJournalPath()), recordBytes);
					CHECK_EQUAL(run, ReadTestFile(target), TORN_SETTINGS);

					QueueReport nextReport;
					bench.GetStore().RecoverTornWrite(nextReport);
					CHECK_EQUAL(run, ReadTestFile(target), OLD_SETTINGS);
					CHECK_EQUAL(run, JoinLines(nextReport.restoredFiles), "Later.ini");
					CHECK_EQUAL(run, ReadTestFile(writer.GetJournalPath()), NO_FILE);
				}
			}

			// The write finished and only removing its record did not
			run.BeginCase("QueueStore RecoverTornWrite: the target holds the bytes meant for it");
			{
				QueueBench bench(folder, "Recover-Keep");
				std::string const target = bench.User("Kept.ini");
				bool const isReady = CHECK(run, bench.IsReady())
					&& CHECK(run, WriteTestFile(target, NEW_SETTINGS))
					&& CHECK(run, PlantRecord(bench.GetWriter(), JournalKind::Edit, target, NEW_SETTINGS, bench.GetWriter().GetBackupPath(target, BackupKind::Previous)));
				if (isReady)
				{
					QueueReport report;
					bench.GetStore().RecoverTornWrite(report);
					CHECK_EQUAL(run, ReadTestFile(target), NEW_SETTINGS);
					CHECK_EQUAL(run, ReadTestFile(bench.GetWriter().GetJournalPath()), NO_FILE);
					CHECK_EQUAL(run, JoinLines(report.problems), "");
					CHECK_EQUAL(run, JoinLines(report.restoredFiles), "");
				}
			}

			// An edit that stopped halfway: its .previous goes back over it, in place, after the
			// torn bytes were copied aside
			run.BeginCase("QueueStore RecoverTornWrite: an edit put back from its backup");
			{
				QueueBench bench(folder, "Recover-Restore");
				IniFileWriter& writer = bench.GetWriter();
				std::string const target = bench.User("Torn.ini");
				bool const isReady = CHECK(run, bench.IsReady())
					&& CHECK(run, WriteTestFile(target, OLD_SETTINGS))
					&& CHECK_EQUAL(run, writer.WriteInPlace(target, OLD_SETTINGS, NEW_SETTINGS).outcome, IniWriteOutcome::Written)
					&& CHECK(run, WriteTestFile(target, TORN_SETTINGS))
					&& CHECK(run, PlantRecord(writer, JournalKind::Edit, target, NEWER_SETTINGS, writer.GetBackupPath(target, BackupKind::Previous)));
				if (isReady)
				{
					QueueReport report;
					bench.GetStore().RecoverTornWrite(report);
					CHECK_EQUAL(run, ReadTestFile(target), OLD_SETTINGS);
					CHECK_EQUAL(run, ReadTestFile(bench.State("Backups\\User\\Torn.torn.ini")), TORN_SETTINGS);
					CHECK_EQUAL(run, JoinLines(report.restoredFiles), "Torn.ini");
					CHECK_EQUAL(run, JoinLines(report.problems), "");
					CHECK_EQUAL(run, ReadTestFile(writer.GetJournalPath()), NO_FILE);
				}
			}

			// The backup is the one the record names, which the writer that made it chose, even
			// when this start's writer would work out another: here the folders are passed as one
			// folder twice, which would send the file's backups to Backups\Other
			run.BeginCase("QueueStore RecoverTornWrite: the record's own backup, whatever the folders now");
			{
				QueueBench bench(folder, "Recover-RecordBackup");
				IniFileWriter& writer = bench.GetWriter();
				std::string const target = bench.User("Moved.ini");
				std::string const previousPath = bench.State("Backups\\User\\Moved.previous.ini");
				bool const isReady = CHECK(run, bench.IsReady())
					&& CHECK(run, WriteTestFile(target, OLD_SETTINGS))
					&& CHECK_EQUAL(run, writer.WriteInPlace(target, OLD_SETTINGS, NEW_SETTINGS).outcome, IniWriteOutcome::Written)
					&& CHECK_EQUAL(run, ReadTestFile(previousPath), OLD_SETTINGS)
					&& CHECK(run, WriteTestFile(target, TORN_SETTINGS))
					&& CHECK(run, PlantRecord(writer, JournalKind::Edit, target, NEWER_SETTINGS, previousPath));
				if (isReady)
				{
					IniFileWriter nextWriter(bench.GetStateFolder(), bench.GetGameFolder(), bench.GetGameFolder());
					CHECK(run, nextWriter.GetBackupPath(target, BackupKind::Previous) != previousPath);
					QueueStore nextStore(nextWriter);
					QueueReport report;
					nextStore.RecoverTornWrite(report);
					CHECK_EQUAL(run, ReadTestFile(target), OLD_SETTINGS);
					CHECK_EQUAL(run, JoinLines(report.restoredFiles), "Moved.ini");
					CHECK_EQUAL(run, JoinLines(report.problems), "");
					CHECK_EQUAL(run, ReadTestFile(writer.GetJournalPath()), NO_FILE);
				}
			}

			// The old bytes went back but could not be checked: nothing stopped halfway, nothing
			// is put back or copied aside, and the page says nothing of it
			run.BeginCase("QueueStore RecoverTornWrite: the target holds its backup's bytes already");
			{
				QueueBench bench(folder, "Recover-BackAlready");
				IniFileWriter& writer = bench.GetWriter();
				std::string const target = bench.User("Back.ini");
				bool const isReady = CHECK(run, bench.IsReady())
					&& CHECK(run, WriteTestFile(target, OLD_SETTINGS))
					&& CHECK_EQUAL(run, writer.WriteInPlace(target, OLD_SETTINGS, NEW_SETTINGS).outcome, IniWriteOutcome::Written)
					&& CHECK(run, WriteTestFile(target, OLD_SETTINGS))
					&& CHECK(run, PlantRecord(writer, JournalKind::Edit, target, NEW_SETTINGS, writer.GetBackupPath(target, BackupKind::Previous)));
				if (isReady)
				{
					QueueReport report;
					bench.GetStore().RecoverTornWrite(report);
					CHECK_EQUAL(run, ReadTestFile(target), OLD_SETTINGS);
					CHECK_EQUAL(run, ReadTestFile(bench.State("Backups\\User\\Back.torn.ini")), NO_FILE);
					CHECK_EQUAL(run, JoinLines(report.restoredFiles), "");
					CHECK_EQUAL(run, JoinLines(report.problems), "");
					CHECK_EQUAL(run, ReadTestFile(writer.GetJournalPath()), NO_FILE);
				}
			}

			// Putting it back failed: the record stays, so the next start tries again. The
			// writer's reason follows a colon, as it may hold brackets of its own.
			run.BeginCase("QueueStore RecoverTornWrite: putting the backup back fails");
			{
				QueueBench bench(folder, "Recover-RestoreFails");
				IniFileWriter& writer = bench.GetWriter();
				std::string const target = bench.User("Stuck.ini");
				std::string const previousPath = writer.GetBackupPath(target, BackupKind::Previous);
				bool const isReady = CHECK(run, bench.IsReady())
					&& CHECK(run, WriteTestFile(target, OLD_SETTINGS))
					&& CHECK_EQUAL(run, writer.WriteInPlace(target, OLD_SETTINGS, NEW_SETTINGS).outcome, IniWriteOutcome::Written)
					&& CHECK(run, WriteTestFile(target, TORN_SETTINGS))
					&& CHECK(run, PlantRecord(writer, JournalKind::Edit, target, NEWER_SETTINGS, previousPath))
					&& CHECK(run, SetReadOnly(target, true));
				if (isReady)
				{
					std::string const recordBytes = ReadTestFile(writer.GetJournalPath());
					QueueReport report;
					bench.GetStore().RecoverTornWrite(report);
					CHECK_EQUAL(run, ReadTestFile(target), TORN_SETTINGS);
					CHECK_EQUAL(run, JoinLines(report.problems), "Stuck.ini was being saved when the game stopped, and putting back the version from before failed: access denied (error 5). It may be damaged; its backup is " + previousPath + ". " + std::string(RECORD_KEPT));
					CHECK_EQUAL(run, JoinLines(report.restoredFiles), "");
					CHECK_EQUAL(run, ReadTestFile(writer.GetJournalPath()), recordBytes);
				}

				SetReadOnly(target, false);
			}

			// No backup to put back: left as it is, said, and the record goes
			run.BeginCase("QueueStore RecoverTornWrite: an edit without its backup is left");
			{
				QueueBench bench(folder, "Recover-NoBackup");
				std::string const target = bench.Game("Unbacked.ini");
				bool const isReady = CHECK(run, bench.IsReady())
					&& CHECK(run, WriteTestFile(target, TORN_SETTINGS))
					&& CHECK(run, PlantRecord(bench.GetWriter(), JournalKind::Edit, target, NEWER_SETTINGS, bench.GetWriter().GetBackupPath(target, BackupKind::Previous)));
				if (isReady)
				{
					QueueReport report;
					bench.GetStore().RecoverTornWrite(report);
					CHECK_EQUAL(run, ReadTestFile(target), TORN_SETTINGS);
					CHECK_EQUAL(run, JoinLines(report.problems), "Unbacked.ini was being saved when the game stopped, and its backup is gone, so SC4 Options API could not put back the version from before. It may be damaged.");
					CHECK_EQUAL(run, ReadTestFile(bench.GetWriter().GetJournalPath()), NO_FILE);
				}
			}

			// A target that cannot be read now cannot be judged and is never written over blind;
			// the record stays with its backup named, and the next start that can read it puts
			// the backup back
			run.BeginCase("QueueStore RecoverTornWrite: a target that cannot be read now waits");
			{
				QueueBench bench(folder, "Recover-Busy");
				IniFileWriter& writer = bench.GetWriter();
				std::string const target = bench.Game("Busy.ini");
				std::string const previousPath = writer.GetBackupPath(target, BackupKind::Previous);
				bool const isReady = CHECK(run, bench.IsReady())
					&& CHECK(run, WriteTestFile(target, OLD_SETTINGS))
					&& CHECK_EQUAL(run, writer.WriteInPlace(target, OLD_SETTINGS, NEW_SETTINGS).outcome, IniWriteOutcome::Written)
					&& CHECK(run, WriteTestFile(target, TORN_SETTINGS))
					&& CHECK(run, PlantRecord(writer, JournalKind::Edit, target, NEWER_SETTINGS, previousPath));
				if (isReady)
				{
					std::string const recordBytes = ReadTestFile(writer.GetJournalPath());
					QueueReport report;
					{
						HeldFile const holder(HoldWithoutSharing(target));
						if (CHECK(run, holder.IsOpen()))
						{
							bench.GetStore().RecoverTornWrite(report);
						}
					}

					CHECK_EQUAL(run, ReadTestFile(target), TORN_SETTINGS);
					CHECK_EQUAL(run, JoinLines(report.problems), "Busy.ini was being saved when the game stopped, and it cannot be read now (the file is in use, error 32). Its backup is " + previousPath + ". " + std::string(RECORD_KEPT));
					CHECK_EQUAL(run, ReadTestFile(writer.GetJournalPath()), recordBytes);

					QueueReport nextReport;
					bench.GetStore().RecoverTornWrite(nextReport);
					CHECK_EQUAL(run, ReadTestFile(target), OLD_SETTINGS);
					CHECK_EQUAL(run, JoinLines(nextReport.restoredFiles), "Busy.ini");
					CHECK_EQUAL(run, ReadTestFile(writer.GetJournalPath()), NO_FILE);
				}
			}

			// Review queue Q3: a torn edit the start could not read must not be written in place
			// by the same start, whose backup step would put the torn bytes over the only good
			// .previous. The record stays, every write waits, and the next start repairs it
			// before the queued switch goes in.
			run.BeginCase("QueueStore RecoverTornWrite: a waiting repair keeps the backup from the start's writes");
			{
				QueueBench bench(folder, "Recover-WaitThenApply");
				IniFileWriter& writer = bench.GetWriter();
				std::string const dll = bench.Game("Probe.dll");
				std::string const ini = bench.Game("Probe.ini");
				std::string const previousPath = bench.State("Backups\\Game\\Probe.previous.ini");
				PendingItem const item = MakeSwitchItem(dll, CreationSource::None, false);
				ListedLibraries const libraries({ dll });
				std::string reason;
				bool const isReady = CHECK(run, bench.IsReady())
					&& CHECK(run, WriteTestFile(dll, DLL_BYTES))
					&& CHECK(run, WriteTestFile(ini, PROBE_V1))
					&& CHECK_EQUAL(run, writer.WriteInPlace(ini, PROBE_V1, PROBE_V2).outcome, IniWriteOutcome::Written)
					&& CHECK_EQUAL(run, writer.WriteInPlace(ini, PROBE_V2, PROBE_V3).outcome, IniWriteOutcome::Written)
					&& CHECK_EQUAL(run, ReadTestFile(previousPath), PROBE_V2)
					&& CHECK(run, WriteTestFile(ini, PROBE_TORN))
					&& CHECK(run, PlantRecord(writer, JournalKind::Edit, ini, PROBE_V3, previousPath))
					&& CHECK(run, bench.GetStore().Replace(MakeQueue({ item }), reason));
				if (isReady)
				{
					QueueReport report;
					{
						HeldFile const holder(HoldWithoutSharing(ini));
						if (CHECK(run, holder.IsOpen()))
						{
							bench.GetStore().RecoverTornWrite(report);
						}
					}

					// The start's own writes wait, and so does any write the window tries
					bench.GetStore().Apply(QueueMoment::Start, libraries, report);
					CheckCounts(run, report, 0, 1, 0);
					CHECK_EQUAL(run, ReadTestFile(ini), PROBE_TORN);
					CHECK_EQUAL(run, ReadTestFile(previousPath), PROBE_V2);
					CHECK_EQUAL(run, writer.WriteInPlace(ini, PROBE_TORN, PROBE_V1).outcome, IniWriteOutcome::UnfinishedWrite);
					CHECK_EQUAL(run, bench.GetStore().GetQueue().Save(), MakeQueue({ item }).Save());

					// The next start puts the backup back, then writes the switch into it
					QueueStore nextStart(writer);
					QueueReport nextReport;
					CHECK(run, nextStart.Load(nextReport));
					nextStart.RecoverTornWrite(nextReport);
					CHECK_EQUAL(run, ReadTestFile(ini), PROBE_V2);
					CHECK_EQUAL(run, JoinLines(nextReport.restoredFiles), "Probe.ini");
					nextStart.Apply(QueueMoment::Start, libraries, nextReport);
					CHECK_EQUAL(run, ReadTestFile(ini), PROBE_V2_OFF);
					CHECK_EQUAL(run, ReadTestFile(previousPath), PROBE_V2);
					CHECK_EQUAL(run, nextReport.savedChanges, 1);
					CHECK(run, nextStart.GetQueue().IsEmpty());
					CHECK_EQUAL(run, ReadTestFile(writer.GetJournalPath()), NO_FILE);
				}
			}

			// Over 1 MiB, or a folder: no write of this plugin leaves either, so the file was put
			// there since and is kept, and the record goes rather than hold every write back
			run.BeginCase("QueueStore RecoverTornWrite: an edit's target over 1 MiB is kept");
			{
				QueueBench bench(folder, "Recover-TargetTooLarge");
				std::string const target = bench.User("Large.ini");
				std::string const large(MAXIMUM_INI_BYTES + 1, ';');
				std::string const previousPath = bench.State("Backups\\User\\Large.previous.ini");
				std::string reason;
				bool const isReady = CHECK(run, bench.IsReady())
					&& CHECK(run, WriteTestFile(target, large))
					&& CHECK(run, ReplaceFileWhole(previousPath, OLD_SETTINGS, reason))
					&& CHECK(run, PlantRecord(bench.GetWriter(), JournalKind::Edit, target, NEW_SETTINGS, previousPath));
				if (isReady)
				{
					QueueReport report;
					bench.GetStore().RecoverTornWrite(report);
					CHECK_EQUAL(run, ReadTestFile(target).size(), large.size());
					CHECK_EQUAL(run, JoinLines(report.problems), "");
					CHECK_EQUAL(run, JoinLines(report.restoredFiles), "");
					CHECK_EQUAL(run, ReadTestFile(bench.GetWriter().GetJournalPath()), NO_FILE);
				}
			}

			run.BeginCase("QueueStore RecoverTornWrite: a folder at the target is kept");
			{
				QueueBench bench(folder, "Recover-TargetFolder");
				std::string const target = bench.User("Folder.ini");
				bool const isReady = CHECK(run, bench.IsReady())
					&& CHECK(run, MakeFolder(target))
					&& CHECK(run, PlantRecord(bench.GetWriter(), JournalKind::Edit, target, NEW_SETTINGS, bench.GetWriter().GetBackupPath(target, BackupKind::Previous)));
				if (isReady)
				{
					QueueReport report;
					bench.GetStore().RecoverTornWrite(report);
					CHECK_EQUAL(run, GetPathState(target), PathState::Present);
					CHECK_EQUAL(run, JoinLines(report.problems), "");
					CHECK_EQUAL(run, ReadTestFile(bench.GetWriter().GetJournalPath()), NO_FILE);
				}
			}

			// A creation that never reached the disk is made as usual by its queued item
			run.BeginCase("QueueStore RecoverTornWrite: the target is not there");
			{
				QueueBench bench(folder, "Recover-Missing");
				std::string const target = bench.Game("Never.ini");
				if (CHECK(run, bench.IsReady()) && CHECK(run, PlantRecord(bench.GetWriter(), JournalKind::Create, target, CREATED_OFF, std::string())))
				{
					QueueReport report;
					bench.GetStore().RecoverTornWrite(report);
					CHECK_EQUAL(run, ReadTestFile(target), NO_FILE);
					CHECK_EQUAL(run, JoinLines(report.problems), "");
					CHECK_EQUAL(run, ReadTestFile(bench.GetWriter().GetJournalPath()), NO_FILE);
				}
			}
		}

		/** A creation the last session left half done, for each way recovery can end (6.3). */
		void TestCreationRecovery(TestRun& run, TestFolder const& folder)
		{
			// Written again whole from its item, which then leaves the queue, saved at once
			run.BeginCase("QueueStore RecoverTornWrite: a creation written again from its item");
			{
				QueueBench bench(folder, "Recover-Creation");
				std::string const dll = bench.Game("Made.dll");
				std::string const target = bench.Game("Made.ini");
				std::string reason;
				bool const isReady = CHECK(run, bench.IsReady())
					&& CHECK(run, WriteTestFile(dll, DLL_BYTES))
					&& CHECK(run, bench.GetStore().Replace(MakeQueue({ MakeSwitchItem(dll, CreationSource::Edits, false) }), reason))
					&& CHECK(run, WriteTestFile(target, CREATED_OFF.substr(0, CREATED_OFF.size() / 2)))
					&& CHECK(run, PlantRecord(bench.GetWriter(), JournalKind::Create, target, CREATED_OFF, std::string()));
				if (isReady)
				{
					QueueReport report;
					bench.GetStore().RecoverTornWrite(report);
					CHECK_EQUAL(run, ReadTestFile(target), CREATED_OFF);
					CheckCounts(run, report, 1, 0, 0);
					CHECK_EQUAL(run, JoinLines(report.problems), "");
					CheckQueueGone(run, bench);
				}
			}

			// From sc4pac's copy as it is now; an Enabled=true for the DLL's loader ini is held
			// back as Apply at the start would hold it, and the start's Apply then writes it for
			// a DLL the COM lists
			run.BeginCase("QueueStore RecoverTornWrite: a creation from _sc4pacnew, its switch held");
			{
				QueueBench bench(folder, "Recover-PacnewHeld");
				std::string const dll = bench.User("SC4AutoSave.dll");
				std::string const target = bench.User("SC4AutoSave.ini");
				PendingItem const item = MakeItem(target, dll, CreationSource::Pacnew, { MakeEdit("AutoSave", "IntervalInMinutes", "30", CommentsAfterValues::Drop), MakeSwitchEdit(true) });
				std::string reason;
				bool const isReady = CHECK(run, bench.IsReady())
					&& CHECK(run, WriteTestFile(dll, DLL_BYTES))
					&& CHECK(run, WriteTestFile(bench.User("SC4AutoSave_sc4pacnew.ini"), PACNEW_OFF))
					&& CHECK(run, bench.GetStore().Replace(MakeQueue({ item }), reason))
					&& CHECK(run, WriteTestFile(target, PACNEW_ON_30.substr(0, PACNEW_ON_30.size() / 2)))
					&& CHECK(run, PlantRecord(bench.GetWriter(), JournalKind::Create, target, PACNEW_ON_30, std::string()));
				if (isReady)
				{
					QueueReport report;
					bench.GetStore().RecoverTornWrite(report);
					CHECK_EQUAL(run, ReadTestFile(target), PACNEW_OFF_30);
					CheckCounts(run, report, 1, 0, 0);
					CHECK_EQUAL(run, JoinLines(report.problems), "");
					CheckQueueHolds(run, bench, { MakeSwitchItem(dll, CreationSource::None, true) });

					ListedLibraries const libraries({ dll });
					QueueReport startReport;
					bench.GetStore().Apply(QueueMoment::Start, libraries, startReport);
					CHECK_EQUAL(run, ReadTestFile(target), PACNEW_ON_30);
					CheckCounts(run, startReport, 1, 0, 0);
					CheckQueueGone(run, bench);
				}
			}

			// Nothing says what it should hold, so it is left, said, and the record goes
			run.BeginCase("QueueStore RecoverTornWrite: a creation without a queued item");
			{
				QueueBench bench(folder, "Recover-Orphan");
				std::string const target = bench.Game("Orphan.ini");
				std::string const torn(CREATED_OFF.substr(0, CREATED_OFF.size() / 2));
				bool const isReady = CHECK(run, bench.IsReady())
					&& CHECK(run, WriteTestFile(target, torn))
					&& CHECK(run, PlantRecord(bench.GetWriter(), JournalKind::Create, target, CREATED_OFF, std::string()));
				if (isReady)
				{
					QueueReport report;
					bench.GetStore().RecoverTornWrite(report);
					CHECK_EQUAL(run, ReadTestFile(target), torn);
					CHECK_EQUAL(run, JoinLines(report.problems), "Orphan.ini was being created when the game stopped, and the change it was made for is no longer queued, so it was left as it is. It may be incomplete.");
					CHECK_EQUAL(run, ReadTestFile(bench.GetWriter().GetJournalPath()), NO_FILE);
				}
			}

			// A settings edit whose copy is gone, with nothing else to build it from: left,
			// said, the record gone, the item kept for the start's Apply, which finds the file
			// there and edits it in place
			run.BeginCase("QueueStore RecoverTornWrite: a creation with nothing to build it from");
			{
				QueueBench bench(folder, "Recover-NoSource");
				std::string const dll = bench.Game("Sourceless.dll");
				std::string const target = bench.Game("Sourceless.ini");
				std::string const torn(PACNEW_OFF_30.substr(0, PACNEW_OFF_30.size() / 2));
				PendingItem const item = MakeSettingsItem(dll, CreationSource::Pacnew);
				std::string reason;
				bool const isReady = CHECK(run, bench.IsReady())
					&& CHECK(run, WriteTestFile(dll, DLL_BYTES))
					&& CHECK(run, bench.GetStore().Replace(MakeQueue({ item }), reason))
					&& CHECK(run, WriteTestFile(target, torn))
					&& CHECK(run, PlantRecord(bench.GetWriter(), JournalKind::Create, target, PACNEW_OFF_30, std::string()));
				if (isReady)
				{
					QueueReport report;
					bench.GetStore().RecoverTornWrite(report);
					CHECK_EQUAL(run, ReadTestFile(target), torn);
					CHECK_EQUAL(run, JoinLines(report.problems), "Sourceless.ini was being created when the game stopped, and SC4 Options API could not make it again from the queued change, so it was left as it is. It may be incomplete.");
					CHECK_EQUAL(run, ReadTestFile(bench.GetWriter().GetJournalPath()), NO_FILE);
					CHECK_EQUAL(run, bench.GetStore().GetQueue().Save(), MakeQueue({ item }).Save());
				}
			}

			// A switch beside settings whose copy was gone was being made from the switch alone:
			// built again the same way, the torn start matches, so it is made whole, and the
			// settings edits it left out are dropped as the close would have dropped them
			run.BeginCase("QueueStore RecoverTornWrite: a switch beside settings made again from the switch alone");
			{
				QueueBench bench(folder, "Recover-SwitchBeside");
				std::string const dll = bench.Game("Mixed.dll");
				std::string const target = bench.Game("Mixed.ini");
				PendingItem item = MakeSettingsItem(dll, CreationSource::Pacnew);
				item.edits.push_back(MakeSwitchEdit(false));
				std::string reason;
				bool const isReady = CHECK(run, bench.IsReady())
					&& CHECK(run, WriteTestFile(dll, DLL_BYTES))
					&& CHECK(run, bench.GetStore().Replace(MakeQueue({ item }), reason))
					&& CHECK(run, WriteTestFile(target, CREATED_OFF.substr(0, CREATED_OFF.size() / 2)))
					&& CHECK(run, PlantRecord(bench.GetWriter(), JournalKind::Create, target, CREATED_OFF, std::string()));
				if (isReady)
				{
					QueueReport report;
					bench.GetStore().RecoverTornWrite(report);
					CHECK_EQUAL(run, ReadTestFile(target), CREATED_OFF);
					CheckCounts(run, report, 1, 0, 0);
					CHECK_EQUAL(run, JoinLines(report.problems), "Mixed.ini was created with the switch alone, as Mixed_sc4pacnew.ini, which it was to be created from, was gone. The settings changes waiting for it were dropped. Make them again in Mod Options.");
					CheckQueueGone(run, bench);
				}
			}

			// A switch alone whose copy is gone would now be made from the switch (6.5), but the
			// torn start is no start of those bytes, so the file is no longer taken for the
			// creation's: kept, said, the record gone, the item left for the flush to make its
			// switch in place
			run.BeginCase("QueueStore RecoverTornWrite: a switch's torn creation whose copy is gone is kept");
			{
				QueueBench bench(folder, "Recover-SwitchAlone");
				std::string const dll = bench.Game("Alone.dll");
				std::string const target = bench.Game("Alone.ini");
				std::string const torn(PACNEW_OFF.substr(0, PACNEW_OFF.size() / 2));
				PendingItem const item = MakeSwitchItem(dll, CreationSource::Pacnew, false);
				std::string reason;
				bool const isReady = CHECK(run, bench.IsReady())
					&& CHECK(run, WriteTestFile(dll, DLL_BYTES))
					&& CHECK(run, bench.GetStore().Replace(MakeQueue({ item }), reason))
					&& CHECK(run, WriteTestFile(target, torn))
					&& CHECK(run, PlantRecord(bench.GetWriter(), JournalKind::Create, target, PACNEW_OFF, std::string()));
				if (isReady)
				{
					QueueReport report;
					bench.GetStore().RecoverTornWrite(report);
					CHECK_EQUAL(run, ReadTestFile(target), torn);
					CHECK_EQUAL(run, ReadTestFile(bench.State("Backups\\Game\\Alone.torn.ini")), NO_FILE);
					CheckCounts(run, report, 0, 0, 0);
					CHECK_EQUAL(run, JoinLines(report.problems), "Alone.ini was being created when the game stopped, and the file there now is not the one it was making, so it was left as it is, and the waiting changes are made in it instead.");
					CHECK_EQUAL(run, ReadTestFile(bench.GetWriter().GetJournalPath()), NO_FILE);
					CHECK_EQUAL(run, bench.GetStore().GetQueue().Save(), MakeQueue({ item }).Save());
				}
			}

			// A switch on beside settings whose copy was gone was being made from the switch alone
			// at the close. The start holds an Enabled=true back for a DLL the COM may not list,
			// so the file is made whole without it, the comment line alone, the settings edits
			// dropped as the close would have dropped them, and the switch waits as its own
			// item: written by the start for a listed DLL, else by the close.
			struct TornSwitchOnCase
			{
				char const* name = "";
				char const* folderName = "";
				bool isListed = false;
			};

			TornSwitchOnCase const tornSwitchOnCases[] = {
				{ .name = "listed at the start", .folderName = "Recover-SwitchOn-Listed", .isListed = true },
				{ .name = "not listed at the start", .folderName = "Recover-SwitchOn-Unlisted", .isListed = false },
			};

			for (TornSwitchOnCase const& switchOn : tornSwitchOnCases)
			{
				run.BeginCase(std::string("QueueStore RecoverTornWrite: a switch on beside settings made again without its switch, ") + switchOn.name);
				QueueBench bench(folder, switchOn.folderName);
				std::string const dll = bench.Game("Mixed.dll");
				std::string const target = bench.Game("Mixed.ini");
				PendingItem item = MakeSettingsItem(dll, CreationSource::Pacnew);
				item.edits.push_back(MakeSwitchEdit(true));
				std::string reason;
				bool const isReady = CHECK(run, bench.IsReady())
					&& CHECK(run, WriteTestFile(dll, DLL_BYTES))
					&& CHECK(run, bench.GetStore().Replace(MakeQueue({ item }), reason))
					&& CHECK(run, WriteTestFile(target, CREATED_ON.substr(0, CREATED_ON.size() / 2)))
					&& CHECK(run, PlantRecord(bench.GetWriter(), JournalKind::Create, target, CREATED_ON, std::string()));
				if (!isReady)
				{
					continue;
				}

				QueueReport report;
				bench.GetStore().RecoverTornWrite(report);
				CHECK_EQUAL(run, ReadTestFile(target), CREATED_NOTHING);
				CheckCounts(run, report, 0, 0, 0);
				CHECK_EQUAL(run, JoinLines(report.problems), "Mixed.ini was created with the switch alone, as Mixed_sc4pacnew.ini, which it was to be created from, was gone. The settings changes waiting for it were dropped. Make them again in Mod Options.");
				CheckQueueHolds(run, bench, { MakeSwitchItem(dll, CreationSource::None, true) });

				ListedLibraries const startLibraries(switchOn.isListed ? std::vector<std::string>{ dll } : std::vector<std::string>{});
				QueueReport startReport;
				bench.GetStore().Apply(QueueMoment::Start, startLibraries, startReport);
				if (switchOn.isListed)
				{
					CHECK_EQUAL(run, ReadTestFile(target), CREATED_NOTHING_ON);
					CheckCounts(run, startReport, 1, 0, 0);
					CheckQueueGone(run, bench);
					continue;
				}

				CHECK_EQUAL(run, ReadTestFile(target), CREATED_NOTHING);
				CheckCounts(run, startReport, 0, 0, 1);
				CheckQueueHolds(run, bench, { MakeSwitchItem(dll, CreationSource::None, true) });

				QueueReport closeReport;
				bench.GetStore().Apply(QueueMoment::Close, startLibraries, closeReport);
				CHECK_EQUAL(run, ReadTestFile(target), CREATED_NOTHING_ON);
				CheckCounts(run, closeReport, 1, 0, 0);
				CheckQueueGone(run, bench);
			}

			// The close made the file from the switch alone while sc4pac's copy was gone, and the
			// copy is back by the next start: the torn bare start is still this creation's, not
			// a file put there since, so it is made whole from the copy now, rather than left for
			// the settings edits to be written into it. Switched on, the switch is held back as
			// from any copy, and the start's Apply writes it for a listed DLL.
			struct CopyBackCase
			{
				char const* name = "";
				char const* folderName = "";
				bool hasSettings = false;
				bool isOn = false;
				std::string_view copyBytes;
				std::string_view createdBytes;
				std::string_view recoveredBytes;
				size_t recoveredChanges = 0;
			};

			CopyBackCase const copyBackCases[] = {
				{ .name = "a switch off beside settings", .folderName = "Recover-CopyBack-Mixed", .hasSettings = true, .isOn = false, .copyBytes = PACNEW_ON, .createdBytes = CREATED_OFF, .recoveredBytes = PACNEW_OFF_30, .recoveredChanges = 2 },
				{ .name = "a switch off alone", .folderName = "Recover-CopyBack-Alone", .hasSettings = false, .isOn = false, .copyBytes = PACNEW_ON, .createdBytes = CREATED_OFF, .recoveredBytes = PACNEW_OFF, .recoveredChanges = 1 },
				{ .name = "a switch on beside settings", .folderName = "Recover-CopyBack-On", .hasSettings = true, .isOn = true, .copyBytes = PACNEW_OFF, .createdBytes = CREATED_ON, .recoveredBytes = PACNEW_OFF_30, .recoveredChanges = 1 },
			};

			for (CopyBackCase const& copyBack : copyBackCases)
			{
				run.BeginCase(std::string("QueueStore RecoverTornWrite: a torn creation from the switch alone made from its copy back since, ") + copyBack.name);
				QueueBench bench(folder, copyBack.folderName);
				std::string const dll = bench.Game("Mixed.dll");
				std::string const target = bench.Game("Mixed.ini");
				std::string const torn(copyBack.createdBytes.substr(0, copyBack.createdBytes.size() / 2));
				PendingItem item = copyBack.hasSettings ? MakeSettingsItem(dll, CreationSource::Pacnew) : MakeItem(LoaderIniPathOf(dll), dll, CreationSource::Pacnew, {});
				item.edits.push_back(MakeSwitchEdit(copyBack.isOn));
				std::string reason;
				bool const isReady = CHECK(run, bench.IsReady())
					&& CHECK(run, WriteTestFile(dll, DLL_BYTES))
					&& CHECK(run, WriteTestFile(bench.Game("Mixed_sc4pacnew.ini"), copyBack.copyBytes))
					&& CHECK(run, bench.GetStore().Replace(MakeQueue({ item }), reason))
					&& CHECK(run, WriteTestFile(target, torn))
					&& CHECK(run, PlantRecord(bench.GetWriter(), JournalKind::Create, target, copyBack.createdBytes, std::string()));
				if (!isReady)
				{
					continue;
				}

				QueueReport report;
				bench.GetStore().RecoverTornWrite(report);
				CHECK_EQUAL(run, ReadTestFile(target), copyBack.recoveredBytes);
				CHECK_EQUAL(run, ReadTestFile(bench.State("Backups\\Game\\Mixed.torn.ini")), torn);
				CheckCounts(run, report, copyBack.recoveredChanges, 0, 0);
				CHECK_EQUAL(run, JoinLines(report.problems), "");
				if (!copyBack.isOn)
				{
					CheckQueueGone(run, bench);
					continue;
				}

				CheckQueueHolds(run, bench, { MakeSwitchItem(dll, CreationSource::None, true) });
				ListedLibraries const libraries({ dll });
				QueueReport startReport;
				bench.GetStore().Apply(QueueMoment::Start, libraries, startReport);
				CHECK_EQUAL(run, ReadTestFile(target), PACNEW_ON_30);
				CheckCounts(run, startReport, 1, 0, 0);
				CheckQueueGone(run, bench);
			}

			// The close made the file from the created keys while sc4pac's copy was gone, and the
			// copy is back by the next start, so the file built again now comes from the copy.
			// The torn start is still this creation's: made whole from the copy, not left as a
			// foreign file to take the edits alone, which would lose every created key past the
			// tear. Switched on, the switch is held back as from any copy.
			struct CreatedKeysBackCase
			{
				char const* name = "";
				char const* folderName = "";
				bool hasSwitch = false;
				bool isOn = false;
				std::string_view copyBytes;
				std::string_view recoveredBytes;
				size_t recoveredChanges = 0;
			};

			CreatedKeysBackCase const createdKeysBackCases[] = {
				{ .name = "settings alone", .folderName = "Recover-CreatedBack-Settings", .hasSwitch = false, .isOn = false, .copyBytes = PACNEW_ON, .recoveredBytes = PACNEW_ON_30, .recoveredChanges = 1 },
				{ .name = "a switch off beside settings", .folderName = "Recover-CreatedBack-Off", .hasSwitch = true, .isOn = false, .copyBytes = PACNEW_ON, .recoveredBytes = PACNEW_OFF_30, .recoveredChanges = 2 },
				{ .name = "a switch on beside settings", .folderName = "Recover-CreatedBack-On", .hasSwitch = true, .isOn = true, .copyBytes = PACNEW_OFF, .recoveredBytes = PACNEW_OFF_30, .recoveredChanges = 1 },
			};

			for (CreatedKeysBackCase const& createdBack : createdKeysBackCases)
			{
				run.BeginCase(std::string("QueueStore RecoverTornWrite: a torn creation from the created keys made from its copy back since, ") + createdBack.name);
				QueueBench bench(folder, createdBack.folderName);
				std::string const dll = bench.Game("Mixed.dll");
				std::string const target = bench.Game("Mixed.ini");
				PendingItem item = MakeSettingsItem(dll, CreationSource::Pacnew);
				if (createdBack.hasSwitch)
				{
					item.edits.push_back(MakeSwitchEdit(createdBack.isOn));
				}

				item.createdKeys = { MakeEdit("AutoSave", "IntervalInMinutes", "15", CommentsAfterValues::Drop), MakeEdit("AutoSave", "FastSave", "0", CommentsAfterValues::Drop) };
				std::string const closeBytes = BuildCreatedFile(item, FlushAction::CreateFromDeclaration);
				std::string const torn = closeBytes.substr(0, closeBytes.size() / 2);
				std::string reason;
				bool const isReady = CHECK(run, bench.IsReady())
					&& CHECK(run, WriteTestFile(dll, DLL_BYTES))
					&& CHECK(run, WriteTestFile(bench.Game("Mixed_sc4pacnew.ini"), createdBack.copyBytes))
					&& CHECK(run, bench.GetStore().Replace(MakeQueue({ item }), reason))
					&& CHECK(run, WriteTestFile(target, torn))
					&& CHECK(run, PlantRecord(bench.GetWriter(), JournalKind::Create, target, closeBytes, std::string()));
				if (!isReady)
				{
					continue;
				}

				QueueReport report;
				bench.GetStore().RecoverTornWrite(report);
				CHECK_EQUAL(run, ReadTestFile(target), createdBack.recoveredBytes);
				CHECK_EQUAL(run, ReadTestFile(bench.State("Backups\\Game\\Mixed.torn.ini")), torn);
				CheckCounts(run, report, createdBack.recoveredChanges, 0, 0);
				CHECK_EQUAL(run, JoinLines(report.problems), "");
				if (!createdBack.isOn)
				{
					CheckQueueGone(run, bench);
					continue;
				}

				CheckQueueHolds(run, bench, { MakeSwitchItem(dll, CreationSource::None, true) });
				ListedLibraries const libraries({ dll });
				QueueReport startReport;
				bench.GetStore().Apply(QueueMoment::Start, libraries, startReport);
				CHECK_EQUAL(run, ReadTestFile(target), PACNEW_ON_30);
				CheckCounts(run, startReport, 1, 0, 0);
				CheckQueueGone(run, bench);
			}

			// A power cut leaves NUL bytes where the creation's bytes should be, which no
			// comparison of bytes takes for its start, and which the editor refuses. Left for an
			// in-place write, the switch in it would fail at every start and close, the DLL
			// loading on. No longer than the record, it is made whole from the item instead.
			// A switch off alone whose copy is gone (as Pending.ini holds it once reduced), and
			// a settings edit made from sc4pac's copy
			struct ZeroFilledCase
			{
				char const* name = "";
				char const* folderName = "";
				bool isSettingsFromCopy = false;
				std::string_view closeBytes;
			};

			ZeroFilledCase const zeroFilledCases[] = {
				{ .name = "a switch alone, its copy gone", .folderName = "Recover-Zeros-Switch", .isSettingsFromCopy = false, .closeBytes = CREATED_OFF },
				{ .name = "settings from sc4pac's copy", .folderName = "Recover-Zeros-Settings", .isSettingsFromCopy = true, .closeBytes = PACNEW_ON_30 },
			};

			for (ZeroFilledCase const& zeroFilled : zeroFilledCases)
			{
				run.BeginCase(std::string("QueueStore RecoverTornWrite: a torn creation of NUL bytes alone made again, ") + zeroFilled.name);
				QueueBench bench(folder, zeroFilled.folderName);
				std::string const dll = bench.Game("Zeroed.dll");
				std::string const target = bench.Game("Zeroed.ini");
				std::string const zeros(zeroFilled.closeBytes.size() / 2, '\0');
				PendingItem const item = zeroFilled.isSettingsFromCopy ? MakeSettingsItem(dll, CreationSource::Pacnew) : MakeSwitchItem(dll, CreationSource::Pacnew, false);
				std::string reason;
				bool const isReady = CHECK(run, bench.IsReady())
					&& CHECK(run, WriteTestFile(dll, DLL_BYTES))
					&& (!zeroFilled.isSettingsFromCopy || CHECK(run, WriteTestFile(bench.Game("Zeroed_sc4pacnew.ini"), PACNEW_ON)))
					&& CHECK(run, bench.GetStore().Replace(MakeQueue({ item }), reason))
					&& CHECK(run, WriteTestFile(target, zeros))
					&& CHECK(run, PlantRecord(bench.GetWriter(), JournalKind::Create, target, zeroFilled.closeBytes, std::string()));
				if (!isReady)
				{
					continue;
				}

				QueueReport report;
				bench.GetStore().RecoverTornWrite(report);
				CHECK_EQUAL(run, ReadTestFile(target), zeroFilled.closeBytes);
				CHECK_EQUAL(run, ReadTestFile(bench.State("Backups\\Game\\Zeroed.torn.ini")), zeros);
				CheckCounts(run, report, 1, 0, 0);
				CHECK_EQUAL(run, JoinLines(report.problems), "");
				CheckQueueGone(run, bench);
			}

			// sc4pac's copy is there but cannot give the file, so the close was making it from
			// the switch alone, as for a copy gone: made whole the same way, said the same way
			run.BeginCase("QueueStore RecoverTornWrite: a switch beside settings made again alone, its copy UTF-16");
			{
				QueueBench bench(folder, "Recover-SwitchBeside-Utf16");
				std::string const dll = bench.Game("Mixed.dll");
				std::string const target = bench.Game("Mixed.ini");
				PendingItem item = MakeSettingsItem(dll, CreationSource::Pacnew);
				item.edits.push_back(MakeSwitchEdit(false));
				std::string reason;
				bool const isReady = CHECK(run, bench.IsReady())
					&& CHECK(run, WriteTestFile(dll, DLL_BYTES))
					&& CHECK(run, WriteTestFile(bench.Game("Mixed_sc4pacnew.ini"), UTF16_PACNEW))
					&& CHECK(run, bench.GetStore().Replace(MakeQueue({ item }), reason))
					&& CHECK(run, WriteTestFile(target, CREATED_OFF.substr(0, CREATED_OFF.size() / 2)))
					&& CHECK(run, PlantRecord(bench.GetWriter(), JournalKind::Create, target, CREATED_OFF, std::string()));
				if (isReady)
				{
					QueueReport report;
					bench.GetStore().RecoverTornWrite(report);
					CHECK_EQUAL(run, ReadTestFile(target), CREATED_OFF);
					CheckCounts(run, report, 1, 0, 0);
					CHECK_EQUAL(run, JoinLines(report.problems), "Mixed.ini was created with the switch alone, as Mixed_sc4pacnew.ini, which it was to be created from, could not be used. The settings changes waiting for it were dropped. Make them again in Mod Options.");
					CheckQueueGone(run, bench);
				}
			}

			// A switch beside settings that would now be made from the switch alone, whose torn
			// file is not the start of that file: sc4pac's copy gave it before it went, or the
			// player renamed the copy over it. It is left for an in-place write as any file put
			// there since, and the item stays whole: the file there takes the settings edits as
			// any file there does, and the edit of a key cut short is made again whole, so
			// nothing the player asked for is dropped for a file that was never to be bare.
			struct ForeignTornCase
			{
				char const* name = "";
				char const* folderName = "";
				std::string_view found;
			};

			ForeignTornCase const foreignTornCases[] = {
				{ .name = "a creation from the copy torn before the copy went", .folderName = "Recover-Foreign-Torn", .found = PACNEW_OFF_30.substr(0, PACNEW_OFF_30.size() / 2) },
				{ .name = "the copy renamed over the torn file", .folderName = "Recover-Foreign-Renamed", .found = PACNEW_ON },
			};

			for (ForeignTornCase const& foreign : foreignTornCases)
			{
				run.BeginCase(std::string("QueueStore RecoverTornWrite: a torn file not this creation's keeps its whole item, ") + foreign.name);
				QueueBench bench(folder, foreign.folderName);
				std::string const dll = bench.Game("Mixed.dll");
				std::string const target = bench.Game("Mixed.ini");
				PendingItem item = MakeSettingsItem(dll, CreationSource::Pacnew);
				item.edits.push_back(MakeSwitchEdit(false));
				std::string reason;
				bool const isReady = CHECK(run, bench.IsReady())
					&& CHECK(run, WriteTestFile(dll, DLL_BYTES))
					&& CHECK(run, bench.GetStore().Replace(MakeQueue({ item }), reason))
					&& CHECK(run, WriteTestFile(target, foreign.found))
					&& CHECK(run, PlantRecord(bench.GetWriter(), JournalKind::Create, target, PACNEW_OFF_30, std::string()));
				if (!isReady)
				{
					continue;
				}

				QueueReport report;
				bench.GetStore().RecoverTornWrite(report);
				CHECK_EQUAL(run, ReadTestFile(target), foreign.found);
				CheckCounts(run, report, 0, 0, 0);
				CHECK_EQUAL(run, JoinLines(report.problems), "Mixed.ini was being created when the game stopped, and the file there now is not the one it was making, so it was left as it is, and the waiting changes are made in it instead.");
				CheckQueueHolds(run, bench, { item });

				ListedLibraries const noLibraries({});
				QueueReport closeReport;
				bench.GetStore().Apply(QueueMoment::Close, noLibraries, closeReport);
				CHECK_EQUAL(run, ReadTestFile(target), PACNEW_OFF_30);
				CheckCounts(run, closeReport, 2, 0, 0);
				CHECK_EQUAL(run, JoinLines(closeReport.problems), "");
				CheckQueueGone(run, bench);
			}

			// Pending.ini cannot be saved with the item reduced to its switch (another program
			// holds it): nothing is made whole this start, the record stays, so no settings edit
			// the file of the switch alone leaves out can be left listed beside it; the next
			// start makes it whole once it can save
			run.BeginCase("QueueStore RecoverTornWrite: a switch alone not made again while Pending.ini cannot be saved");
			{
				QueueBench bench(folder, "Recover-SaveFirst");
				std::string const dll = bench.Game("Mixed.dll");
				std::string const target = bench.Game("Mixed.ini");
				std::string const torn(CREATED_OFF.substr(0, CREATED_OFF.size() / 2));
				PendingItem item = MakeSettingsItem(dll, CreationSource::Pacnew);
				item.edits.push_back(MakeSwitchEdit(false));
				std::string reason;
				bool const isReady = CHECK(run, bench.IsReady())
					&& CHECK(run, WriteTestFile(dll, DLL_BYTES))
					&& CHECK(run, bench.GetStore().Replace(MakeQueue({ item }), reason))
					&& CHECK(run, WriteTestFile(target, torn))
					&& CHECK(run, PlantRecord(bench.GetWriter(), JournalKind::Create, target, CREATED_OFF, std::string()));
				if (isReady)
				{
					std::string const recordBytes = ReadTestFile(bench.GetWriter().GetJournalPath());
					QueueReport report;
					{
						HeldFile const holder(HoldSharingReads(bench.State("Pending.ini")));
						if (CHECK(run, holder.IsOpen()))
						{
							bench.GetStore().RecoverTornWrite(report);
						}
					}

					CHECK_EQUAL(run, ReadTestFile(target), torn);
					CHECK_EQUAL(run, JoinLines(report.problems), "Mixed.ini was being created when the game stopped, and Pending.ini could not be saved first: access denied (error 5). " + std::string(RECORD_KEPT));
					CHECK_EQUAL(run, ReadTestFile(bench.GetWriter().GetJournalPath()), recordBytes);
					CHECK_EQUAL(run, ReadTestFile(bench.State("Pending.ini")), MakeQueue({ item }).Save());
					CHECK_EQUAL(run, bench.GetStore().GetQueue().Save(), MakeQueue({ item }).Save());

					QueueReport nextReport;
					bench.GetStore().RecoverTornWrite(nextReport);
					CHECK_EQUAL(run, ReadTestFile(target), CREATED_OFF);
					CheckCounts(run, nextReport, 1, 0, 0);
					CHECK_EQUAL(run, JoinLines(nextReport.problems), "Mixed.ini was created with the switch alone, as Mixed_sc4pacnew.ini, which it was to be created from, was gone. The settings changes waiting for it were dropped. Make them again in Mod Options.");
					CheckQueueGone(run, bench);
				}
			}

			// The review's case: a switch off made from sc4pac's copy tore, then the player
			// renamed the copy over the torn file, as sc4pac's notes ask. The file is shorter
			// than the creation recorded, so only its bytes show it is the player's: kept, and
			// the flush makes the switch in it, so the mod keeps its settings
			run.BeginCase("QueueStore RecoverTornWrite: sc4pac's copy renamed over a torn creation is kept");
			{
				QueueBench bench(folder, "Recover-Renamed");
				std::string const dll = bench.User("SC4AutoSave.dll");
				std::string const target = bench.User("SC4AutoSave.ini");
				PendingItem const item = MakeSwitchItem(dll, CreationSource::Pacnew, false);
				std::string reason;
				bool const isReady = CHECK(run, bench.IsReady())
					&& CHECK(run, WriteTestFile(dll, DLL_BYTES))
					&& CHECK(run, bench.GetStore().Replace(MakeQueue({ item }), reason))
					&& CHECK(run, WriteTestFile(target, PACNEW_ON))
					&& CHECK(run, PlantRecord(bench.GetWriter(), JournalKind::Create, target, PACNEW_OFF, std::string()));
				if (isReady)
				{
					QueueReport report;
					bench.GetStore().RecoverTornWrite(report);
					CHECK_EQUAL(run, ReadTestFile(target), PACNEW_ON);
					CHECK_EQUAL(run, ReadTestFile(bench.GetWriter().GetJournalPath()), NO_FILE);
					CHECK_EQUAL(run, bench.GetStore().GetQueue().Save(), MakeQueue({ item }).Save());

					ListedLibraries const libraries({ dll });
					QueueReport closeReport;
					bench.GetStore().Apply(QueueMoment::Close, libraries, closeReport);
					CHECK_EQUAL(run, ReadTestFile(target), PACNEW_OFF);
					CheckCounts(run, closeReport, 1, 0, 0);
					CheckQueueGone(run, bench);
				}
			}

			// Longer than the bytes meant for it, so no torn start of them but a file put there
			// since, as sc4pac's copy renamed over it: kept, the record gone, and the queued
			// item edits it in place at the flush
			run.BeginCase("QueueStore RecoverTornWrite: a creation's target replaced since is kept");
			{
				QueueBench bench(folder, "Recover-Replaced");
				std::string const dll = bench.Game("Replaced.dll");
				std::string const target = bench.Game("Replaced.ini");
				PendingItem const item = MakeSwitchItem(dll, CreationSource::Edits, false);
				std::string reason;
				bool const isReady = CHECK(run, bench.IsReady())
					&& CHECK(run, WriteTestFile(dll, DLL_BYTES))
					&& CHECK(run, bench.GetStore().Replace(MakeQueue({ item }), reason))
					&& CHECK(run, WriteTestFile(target, PACNEW_ON))
					&& CHECK(run, PlantRecord(bench.GetWriter(), JournalKind::Create, target, CREATED_OFF, std::string()));
				if (isReady)
				{
					QueueReport report;
					bench.GetStore().RecoverTornWrite(report);
					CHECK_EQUAL(run, ReadTestFile(target), PACNEW_ON);
					CHECK_EQUAL(run, JoinLines(report.problems), "");
					CHECK_EQUAL(run, ReadTestFile(bench.GetWriter().GetJournalPath()), NO_FILE);
					CHECK_EQUAL(run, bench.GetStore().GetQueue().Save(), MakeQueue({ item }).Save());
				}
			}

			// A creation's target that cannot be read now waits with its record, as an edit's does
			run.BeginCase("QueueStore RecoverTornWrite: a creation's target that cannot be read now waits");
			{
				QueueBench bench(folder, "Recover-CreationBusy");
				std::string const dll = bench.Game("Busy.dll");
				std::string const target = bench.Game("Busy.ini");
				std::string reason;
				bool const isReady = CHECK(run, bench.IsReady())
					&& CHECK(run, WriteTestFile(dll, DLL_BYTES))
					&& CHECK(run, bench.GetStore().Replace(MakeQueue({ MakeSwitchItem(dll, CreationSource::Edits, false) }), reason))
					&& CHECK(run, WriteTestFile(target, CREATED_OFF.substr(0, CREATED_OFF.size() / 2)))
					&& CHECK(run, PlantRecord(bench.GetWriter(), JournalKind::Create, target, CREATED_OFF, std::string()));
				if (isReady)
				{
					std::string const recordBytes = ReadTestFile(bench.GetWriter().GetJournalPath());
					QueueReport report;
					{
						HeldFile const holder(HoldWithoutSharing(target));
						if (CHECK(run, holder.IsOpen()))
						{
							bench.GetStore().RecoverTornWrite(report);
						}
					}

					CHECK_EQUAL(run, JoinLines(report.problems), "Busy.ini was being created when the game stopped, and it cannot be read now (the file is in use, error 32). " + std::string(RECORD_KEPT));
					CHECK_EQUAL(run, ReadTestFile(bench.GetWriter().GetJournalPath()), recordBytes);

					QueueReport nextReport;
					bench.GetStore().RecoverTornWrite(nextReport);
					CHECK_EQUAL(run, ReadTestFile(target), CREATED_OFF);
					CheckQueueGone(run, bench);
				}
			}

			// sc4pac's copy cannot be read now: it may give the file whole at the next start, so
			// the record waits rather than the half-made file being edited in place
			run.BeginCase("QueueStore RecoverTornWrite: a creation whose copy cannot be read now waits");
			{
				QueueBench bench(folder, "Recover-CopyBusy");
				std::string const dll = bench.User("SC4AutoSave.dll");
				std::string const target = bench.User("SC4AutoSave.ini");
				std::string const pacnew = bench.User("SC4AutoSave_sc4pacnew.ini");
				std::string reason;
				bool const isReady = CHECK(run, bench.IsReady())
					&& CHECK(run, WriteTestFile(dll, DLL_BYTES))
					&& CHECK(run, WriteTestFile(pacnew, PACNEW_ON))
					&& CHECK(run, bench.GetStore().Replace(MakeQueue({ MakeSwitchItem(dll, CreationSource::Pacnew, false) }), reason))
					&& CHECK(run, WriteTestFile(target, PACNEW_OFF.substr(0, PACNEW_OFF.size() / 2)))
					&& CHECK(run, PlantRecord(bench.GetWriter(), JournalKind::Create, target, PACNEW_OFF, std::string()));
				if (isReady)
				{
					std::string const recordBytes = ReadTestFile(bench.GetWriter().GetJournalPath());
					QueueReport report;
					{
						HeldFile const holder(HoldWithoutSharing(pacnew));
						if (CHECK(run, holder.IsOpen()))
						{
							bench.GetStore().RecoverTornWrite(report);
						}
					}

					CHECK_EQUAL(run, JoinLines(report.problems), "SC4AutoSave.ini was being created when the game stopped, and SC4AutoSave_sc4pacnew.ini could not be read (the file is in use, error 32). " + std::string(RECORD_KEPT));
					CHECK_EQUAL(run, ReadTestFile(bench.GetWriter().GetJournalPath()), recordBytes);

					QueueReport nextReport;
					bench.GetStore().RecoverTornWrite(nextReport);
					CHECK_EQUAL(run, ReadTestFile(target), PACNEW_OFF);
					CHECK_EQUAL(run, ReadTestFile(bench.State("Backups\\User\\SC4AutoSave.torn.ini")), NO_FILE);
					CheckQueueGone(run, bench);
				}
			}

			// Pending.ini could not be read, so the item the file is made from is unknown this
			// start: the record waits for one that can read it
			run.BeginCase("QueueStore RecoverTornWrite: a creation waits while Pending.ini cannot be read");
			{
				QueueBench bench(folder, "Recover-QueueUnread");
				std::string const dll = bench.Game("Unread.dll");
				std::string const target = bench.Game("Unread.ini");
				std::string reason;
				bool const isReady = CHECK(run, bench.IsReady())
					&& CHECK(run, WriteTestFile(dll, DLL_BYTES))
					&& CHECK(run, bench.GetStore().Replace(MakeQueue({ MakeSwitchItem(dll, CreationSource::Edits, false) }), reason))
					&& CHECK(run, WriteTestFile(target, CREATED_OFF.substr(0, CREATED_OFF.size() / 2)))
					&& CHECK(run, PlantRecord(bench.GetWriter(), JournalKind::Create, target, CREATED_OFF, std::string()));
				if (isReady)
				{
					std::string const recordBytes = ReadTestFile(bench.GetWriter().GetJournalPath());
					QueueStore thisStart(bench.GetWriter());
					QueueReport report;
					{
						HeldFile const holder(HoldWithoutSharing(bench.State("Pending.ini")));
						if (CHECK(run, holder.IsOpen()))
						{
							CHECK(run, !thisStart.Load(report));
						}
					}

					report.problems.clear();
					thisStart.RecoverTornWrite(report);
					CHECK_EQUAL(run, JoinLines(report.problems), "Unread.ini was being created when the game stopped, and the change it is made from is in Pending.ini, which could not be read. " + std::string(RECORD_KEPT));
					CHECK_EQUAL(run, ReadTestFile(bench.GetWriter().GetJournalPath()), recordBytes);
					CHECK_EQUAL(run, ReadTestFile(target), CREATED_OFF.substr(0, CREATED_OFF.size() / 2));
				}
			}

			// Writing it again failed: the record stays for the next start
			run.BeginCase("QueueStore RecoverTornWrite: writing a creation again fails");
			{
				QueueBench bench(folder, "Recover-RewriteFails");
				std::string const dll = bench.Game("Locked.dll");
				std::string const target = bench.Game("Locked.ini");
				std::string const torn(CREATED_OFF.substr(0, CREATED_OFF.size() / 2));
				PendingItem const item = MakeSwitchItem(dll, CreationSource::Edits, false);
				std::string reason;
				bool const isReady = CHECK(run, bench.IsReady())
					&& CHECK(run, WriteTestFile(dll, DLL_BYTES))
					&& CHECK(run, bench.GetStore().Replace(MakeQueue({ item }), reason))
					&& CHECK(run, WriteTestFile(target, torn))
					&& CHECK(run, PlantRecord(bench.GetWriter(), JournalKind::Create, target, CREATED_OFF, std::string()))
					&& CHECK(run, SetReadOnly(target, true));
				if (isReady)
				{
					std::string const recordBytes = ReadTestFile(bench.GetWriter().GetJournalPath());
					QueueReport report;
					bench.GetStore().RecoverTornWrite(report);
					CHECK_EQUAL(run, ReadTestFile(target), torn);
					CHECK_EQUAL(run, JoinLines(report.problems), "Locked.ini was being created when the game stopped, and writing it again failed: access denied (error 5). It may be incomplete. " + std::string(RECORD_KEPT));
					CHECK_EQUAL(run, ReadTestFile(bench.GetWriter().GetJournalPath()), recordBytes);
					CHECK_EQUAL(run, bench.GetStore().GetQueue().Save(), MakeQueue({ item }).Save());
				}

				SetReadOnly(target, false);
			}
		}

		/**
		 * What the window's merging asks the disk at Accept (PendingWrites.h,
		 * TargetFileState).
		 */
		void TestDiskFileState(TestRun& run, TestFolder const& folder)
		{
			run.BeginCase("DiskFileState: the case's folders");
			QueueBench bench(folder, "DiskFileState");
			if (!CHECK(run, bench.IsReady()))
			{
				return;
			}

			DiskFileState state;
			std::string const ini = bench.Game("Switch.ini");
			std::string const pacnew = bench.Game("Switch_sc4pacnew.ini");
			PendingEdit const switchOn = MakeSwitchEdit(true);
			PendingEdit const switchOff = MakeSwitchEdit(false);

			// No ini loads the DLL
			run.BeginCase("DiskFileState: a switch, no ini and no copy");
			CHECK(run, state.IsHeldNow(ini, switchOn));
			CHECK(run, !state.IsHeldNow(ini, switchOff));

			// Still no ini, so off needs its file made; on must go into a creation from the copy,
			// which would bring the copy's off with it
			run.BeginCase("DiskFileState: a switch, no ini, a copy that is off");
			if (CHECK(run, WriteTestFile(pacnew, PACNEW_OFF)))
			{
				CHECK(run, !state.IsHeldNow(ini, switchOff));
				CHECK(run, !state.IsHeldNow(ini, switchOn));
			}

			// A copy no switch is made from answers nothing: the DLL loads without an ini
			run.BeginCase("DiskFileState: a switch, no ini, a copy that is not usable");
			if (CHECK(run, WriteTestFile(pacnew, "\xEF\xBB\xBF[Admin]\r\nEnabled=false\r\n")))
			{
				CHECK(run, state.IsHeldNow(ini, switchOn));
				CHECK(run, !state.IsHeldNow(ini, switchOff));
			}

			if (CHECK(run, WriteTestFile(pacnew, UTF16_PACNEW)))
			{
				CHECK(run, state.IsHeldNow(ini, switchOn));
				CHECK(run, !state.IsHeldNow(ini, switchOff));
			}

			run.BeginCase("DiskFileState: a switch, no ini, a copy over 1 MiB");
			if (CHECK(run, WriteTestFile(pacnew, "[Admin]\nEnabled=false\n" + std::string(MAXIMUM_INI_BYTES, ';'))))
			{
				CHECK(run, state.IsHeldNow(ini, switchOn));
				CHECK(run, !state.IsHeldNow(ini, switchOff));
			}

			// A copy that cannot be read now cannot answer, so the edit is kept
			run.BeginCase("DiskFileState: a switch, no ini, a copy held by another program");
			if (CHECK(run, WriteTestFile(pacnew, PACNEW_ON)))
			{
				HeldFile const holder(HoldWithoutSharing(pacnew));
				if (CHECK(run, holder.IsOpen()))
				{
					CHECK(run, !state.IsHeldNow(ini, switchOn));
					CHECK(run, !state.IsHeldNow(ini, switchOff));
				}
			}

			// The ini decides once it is there, whatever the copy says
			run.BeginCase("DiskFileState: a switch, an ini that is on");
			if (CHECK(run, WriteTestFile(pacnew, PACNEW_OFF)) && CHECK(run, WriteTestFile(ini, ON_INI)))
			{
				CHECK(run, state.IsHeldNow(ini, switchOn));
				CHECK(run, !state.IsHeldNow(ini, switchOff));
			}

			// The game reads a comment after the value as part of it, so this is on
			run.BeginCase("DiskFileState: a switch, Enabled=false ; note");
			if (CHECK(run, WriteTestFile(ini, "[Admin]\r\nEnabled=false ; old note\r\n")))
			{
				CHECK(run, state.IsHeldNow(ini, switchOn));
				CHECK(run, !state.IsHeldNow(ini, switchOff));
			}

			// A file that cannot be read answers nothing, so the edit is kept
			run.BeginCase("DiskFileState: a switch, an ini held by another program");
			if (CHECK(run, WriteTestFile(ini, OFF_INI)))
			{
				HeldFile const holder(HoldWithoutSharing(ini));
				if (CHECK(run, holder.IsOpen()))
				{
					CHECK(run, !state.IsHeldNow(ini, switchOn));
					CHECK(run, !state.IsHeldNow(ini, switchOff));
				}
			}

			// Any other key: the same value text, read by the edit's comment rule
			std::string const settings = bench.User("Settings.ini");
			PendingEdit const kept = MakeEdit("Settings", "Interval", "30", CommentsAfterValues::Keep);
			PendingEdit const dropped = MakeEdit("Settings", "Interval", "30", CommentsAfterValues::Drop);

			run.BeginCase("DiskFileState: another key in a missing file");
			CHECK(run, !state.IsHeldNow(settings, kept));

			run.BeginCase("DiskFileState: another key, by its comment rule");
			if (CHECK(run, WriteTestFile(settings, "[Settings]\r\nInterval=30 ; minutes\r\n")))
			{
				CHECK(run, state.IsHeldNow(settings, kept));
				CHECK(run, !state.IsHeldNow(settings, dropped));
				CHECK(run, !state.IsHeldNow(settings, MakeEdit("Settings", "Interval", "31", CommentsAfterValues::Keep)));
				CHECK(run, !state.IsHeldNow(settings, MakeEdit("Settings", "Missing", "", CommentsAfterValues::Keep)));
				CHECK(run, !state.IsHeldNow(settings, MakeEdit("Other", "Interval", "30", CommentsAfterValues::Keep)));
			}

			run.BeginCase("DiskFileState: another key, names by the edit's match");
			{
				PendingEdit ignoringCase = MakeEdit("SETTINGS", "interval", "30", CommentsAfterValues::Keep);
				CHECK(run, state.IsHeldNow(settings, ignoringCase));
				PendingEdit withCase = ignoringCase;
				withCase.match = NameMatch::WithCase;
				CHECK(run, !state.IsHeldNow(settings, withCase));
			}

			run.BeginCase("DiskFileState: another key in a file the editor refuses");
			if (CHECK(run, WriteTestFile(settings, "\xFF\xFE[\0S\0]\0"sv)))
			{
				CHECK(run, !state.IsHeldNow(settings, kept));
			}

			// The window's merging with it: switching off then on again leaves nothing queued
			run.BeginCase("DiskFileState: off then on through the queue's merging");
			std::string const dll = bench.Game("Merged.dll");
			if (CHECK(run, WriteTestFile(bench.Game("Merged.ini"), ON_INI)))
			{
				PendingWrites queue;
				CHECK(run, queue.Add(MakeSwitchItem(dll, CreationSource::None, false), state));
				CHECK_EQUAL(run, queue.GetItems().size(), 1);
				CHECK(run, queue.Add(MakeSwitchItem(dll, CreationSource::None, true), state));
				CHECK(run, queue.IsEmpty());
			}

			// A DLL without an ini whose copy is off: off queues a creation, and on again leaves
			// the creation with on, which the copy alone would not give
			run.BeginCase("DiskFileState: off then on for a DLL without an ini, its copy off");
			std::string const copiedDll = bench.Game("Copied.dll");
			if (CHECK(run, WriteTestFile(bench.Game("Copied_sc4pacnew.ini"), PACNEW_OFF)))
			{
				PendingWrites queue;
				CHECK(run, queue.Add(MakeSwitchItem(copiedDll, CreationSource::Pacnew, false), state));
				CHECK_EQUAL(run, queue.Save(), MakeQueue({ MakeSwitchItem(copiedDll, CreationSource::Pacnew, false) }).Save());
				CHECK(run, queue.Add(MakeSwitchItem(copiedDll, CreationSource::Pacnew, true), state));
				CHECK_EQUAL(run, queue.Save(), MakeQueue({ MakeSwitchItem(copiedDll, CreationSource::Pacnew, true) }).Save());
			}
		}
	}

	//// Public API

	void RunQueueStoreTests(TestRun& run)
	{
		// The folder goes, with everything in it, when this function returns, whatever the
		// checks found
		run.BeginCase("QueueStore: a fresh folder under the temp folder");
		TestFolder const folder("QueueStore");
		if (!CHECK(run, folder.IsReady()))
		{
			return;
		}

		TestLoad(run, folder);
		TestReplace(run, folder);
		TestCloseReport(run, folder);
		TestApplyAtClose(run, folder);
		TestApplyAtStart(run, folder);
		TestEditRecovery(run, folder);
		TestCreationRecovery(run, folder);
		TestDiskFileState(run, folder);
	}
}
