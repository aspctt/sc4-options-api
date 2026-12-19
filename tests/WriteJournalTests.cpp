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

#include "TestHarness.h"
#include "WriteJournal.h"

#include <stdint.h>

#include <string>
#include <string_view>

/*
 * The write journal's record (docs/mod-options.md 6.3, torn writes): Writing.ini's text as
 * Save writes it, round trips with paths holding what an ini line would otherwise cut at,
 * every text Load refuses, and DecideTornWrite's whole table. Each refused text is one of the
 * two records below with one part replaced, so a case shows only what it breaks.
 */
namespace optionsapi
{
	using namespace std::string_view_literals;

	//// Types

	namespace
	{
		/** Which of the two records a refused text starts from. */
		enum class RecordBase : uint32_t
		{
			Edit,
			Create,
		};

		/** A text Load must refuse: a record with one part replaced. */
		struct RefusedRecord
		{
			char const* name = "";
			RecordBase base = RecordBase::Edit;
			std::string_view from;
			std::string_view to;
		};

		/** What DecideTornWrite must decide for a record's kind and what is on disk. */
		struct DecisionCase
		{
			char const* name = "";
			JournalKind kind = JournalKind::Edit;
			bool isTargetPresent = false;
			bool wasTargetRead = false;
			uint64_t targetLength = 0;
			std::string_view targetSha256;
			bool isBackupPresent = false;
			TornWriteAction action = TornWriteAction::KeepTarget;
		};
	}

	//// Constants

	namespace
	{
		// The SHA-256 of "abc" and of no bytes, as HashBytesSha256 writes them
		constexpr std::string_view ABC_SHA256 = "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad";
		constexpr std::string_view EMPTY_SHA256 = "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855";

		// A target in the game's Plugins folder and its backup in the plugin's own folder
		constexpr std::string_view AUTOSAVE_INI = "C:\\Games\\SimCity 4\\Plugins\\SC4AutoSave.ini";
		constexpr std::string_view AUTOSAVE_BACKUP = "C:\\Users\\J\\Documents\\SimCity 4\\SC4OptionsAPI\\Backups\\Game\\SC4AutoSave.previous.ini";

		// A record of an edit, as Save writes one
		constexpr std::string_view EDIT_RECORD =
			"[Write]\n"
			"Format=1\n"
			"Kind=Edit\n"
			"Target=C:\\Games\\SimCity 4\\Plugins\\SC4AutoSave.ini\n"
			"Length=3\n"
			"Sha256=ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad\n"
			"Backup=C:\\Users\\J\\Documents\\SimCity 4\\SC4OptionsAPI\\Backups\\Game\\SC4AutoSave.previous.ini\n";

		// A record of a creation, which names no backup
		constexpr std::string_view CREATE_RECORD =
			"[Write]\n"
			"Format=1\n"
			"Kind=Create\n"
			"Target=C:\\Games\\SimCity 4\\Plugins\\SC4AutoSave.ini\n"
			"Length=0\n"
			"Sha256=e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855\n";

		// A path with each character an ini reader might cut a value at, spaces at both ends
		// and UTF-8: Load keeps everything after a line's first '='
		constexpr std::string_view AWKWARD_TARGET = " C:\\Mods=Old; really #2\\J\xC3\xBC" "rgen = Pr\xC3\xB6" "be.ini ";
		constexpr std::string_view AWKWARD_BACKUP = "C:\\State;1\\Backups\\Other\\=Pr\xC3\xB6" "be.previous.ini#";

		// Texts Load must refuse, each the edit or creation record with one part replaced
		constexpr RefusedRecord REFUSED_RECORDS[] = {
			{ "Empty", RecordBase::Edit, EDIT_RECORD, "" },
			{ "Only the header", RecordBase::Edit, EDIT_RECORD, "[Write]\n" },
			{ "No header", RecordBase::Edit, "[Write]\n", "" },
			{ "The header in another case", RecordBase::Edit, "[Write]\n", "[write]\n" },
			{ "The header with a space after it", RecordBase::Edit, "[Write]\n", "[Write] \n" },
			{ "A byte order mark before the header", RecordBase::Edit, "[Write]\n", "\xEF\xBB\xBF[Write]\n" },
			{ "A comment before the header", RecordBase::Edit, "[Write]\n", "; note\n[Write]\n" },
			{ "A blank line", RecordBase::Edit, "Format=1\n", "Format=1\n\n" },
			{ "A comment line", RecordBase::Edit, "Format=1\n", "Format=1\n; note\n" },
			{ "A second header", RecordBase::Edit, "Format=1\n", "Format=1\n[Write]\n" },
			{ "A line without '='", RecordBase::Edit, "Format=1\n", "Format=1\nStray\n" },
			{ "No final line ending", RecordBase::Edit, "previous.ini\n", "previous.ini" },
			{ "CRLF endings", RecordBase::Create, CREATE_RECORD, "[Write]\r\nFormat=1\r\nKind=Create\r\nTarget=C:\\a.ini\r\nLength=0\r\nSha256=e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855\r\n" },
			{ "An unknown key", RecordBase::Edit, "Format=1\n", "Format=1\nExtra=1\n" },
			{ "A key in another case", RecordBase::Edit, "Target=", "target=" },
			{ "Spaces around '='", RecordBase::Edit, "Format=1", "Format = 1" },
			{ "Format twice", RecordBase::Edit, "Format=1\n", "Format=1\nFormat=1\n" },
			{ "Kind twice", RecordBase::Edit, "Kind=Edit\n", "Kind=Edit\nKind=Edit\n" },
			{ "Target twice", RecordBase::Edit, "Length=3\n", "Length=3\nTarget=C:\\Other.ini\n" },
			{ "Length twice", RecordBase::Edit, "Length=3\n", "Length=3\nLength=3\n" },
			{ "Sha256 twice", RecordBase::Create, "Length=0\n", "Length=0\nSha256=e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855\n" },
			{ "Backup twice", RecordBase::Edit, "Length=3\n", "Length=3\nBackup=C:\\Other.previous.ini\n" },
			{ "No Format", RecordBase::Edit, "Format=1\n", "" },
			{ "No Kind", RecordBase::Edit, "Kind=Edit\n", "" },
			{ "No Target", RecordBase::Edit, "Target=C:\\Games\\SimCity 4\\Plugins\\SC4AutoSave.ini\n", "" },
			{ "No Length", RecordBase::Edit, "Length=3\n", "" },
			{ "No Sha256", RecordBase::Edit, "Sha256=ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad\n", "" },
			{ "An edit without Backup", RecordBase::Edit, "Backup=C:\\Users\\J\\Documents\\SimCity 4\\SC4OptionsAPI\\Backups\\Game\\SC4AutoSave.previous.ini\n", "" },
			{ "Format 2", RecordBase::Edit, "Format=1", "Format=2" },
			{ "Format 01", RecordBase::Edit, "Format=1", "Format=01" },
			{ "Format empty", RecordBase::Edit, "Format=1", "Format=" },
			{ "Kind in another case", RecordBase::Edit, "Kind=Edit", "Kind=edit" },
			{ "Kind unknown", RecordBase::Edit, "Kind=Edit", "Kind=Delete" },
			{ "Kind empty", RecordBase::Edit, "Kind=Edit", "Kind=" },
			{ "Target empty", RecordBase::Edit, "Target=C:\\Games\\SimCity 4\\Plugins\\SC4AutoSave.ini", "Target=" },
			{ "Target with a NUL", RecordBase::Edit, "SC4AutoSave.ini\nLength", "SC4Auto\0Save.ini\nLength"sv },
			{ "Target with a CR", RecordBase::Edit, "SC4AutoSave.ini\nLength", "SC4AutoSave.ini\r\nLength" },
			{ "Backup with a CR", RecordBase::Edit, "previous.ini\n", "previous.ini\r\n" },
			{ "Backup with a NUL", RecordBase::Edit, "previous.ini\n", "previous\0.ini\n"sv },
			{ "Length empty", RecordBase::Edit, "Length=3", "Length=" },
			{ "Length negative", RecordBase::Edit, "Length=3", "Length=-3" },
			{ "Length with a plus", RecordBase::Edit, "Length=3", "Length=+3" },
			{ "Length with a fraction", RecordBase::Edit, "Length=3", "Length=3.0" },
			{ "Length with a space before", RecordBase::Edit, "Length=3", "Length= 3" },
			{ "Length with a space after", RecordBase::Edit, "Length=3", "Length=3 " },
			{ "Length in hexadecimal", RecordBase::Edit, "Length=3", "Length=0x3" },
			{ "Length in words", RecordBase::Edit, "Length=3", "Length=three" },
			{ "Length past 64 bits", RecordBase::Edit, "Length=3", "Length=18446744073709551616" },
			{ "Sha256 of 63 digits", RecordBase::Edit, "15ad\n", "15a\n" },
			{ "Sha256 of 65 digits", RecordBase::Edit, "15ad\n", "15ad0\n" },
			{ "Sha256 in upper case", RecordBase::Edit, "ba7816bf", "BA7816BF" },
			{ "Sha256 with a letter past f", RecordBase::Edit, "ba7816bf", "ga7816bf" },
			{ "Sha256 empty", RecordBase::Edit, "Sha256=ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad", "Sha256=" },
			{ "An edit's Backup empty", RecordBase::Edit, "Backup=C:\\Users\\J\\Documents\\SimCity 4\\SC4OptionsAPI\\Backups\\Game\\SC4AutoSave.previous.ini", "Backup=" },
			{ "A creation with a Backup", RecordBase::Create, "Length=0\n", "Length=0\nBackup=C:\\Backups\\SC4AutoSave.previous.ini\n" },
			{ "A creation with an empty Backup", RecordBase::Create, "Length=0\n", "Length=0\nBackup=\n" },
		};

		// DecideTornWrite's table: every kind against every state the target and its backup
		// can be in. The record each case is judged against holds "abc": 3 bytes, ABC_SHA256.
		// A target there but not read keeps its record for a later start, whatever its backup;
		// a creation's target longer than the bytes meant for it is a file put there since.
		constexpr DecisionCase DECISION_CASES[] = {
			{ "Edit: target missing, backup there", JournalKind::Edit, false, false, 0, "", true, TornWriteAction::TargetMissing },
			{ "Edit: target missing, no backup", JournalKind::Edit, false, false, 0, "", false, TornWriteAction::TargetMissing },
			{ "Create: target missing", JournalKind::Create, false, false, 0, "", false, TornWriteAction::TargetMissing },
			{ "Edit: target not read, backup there", JournalKind::Edit, true, false, 0, "", true, TornWriteAction::RetryLater },
			{ "Edit: target not read, no backup", JournalKind::Edit, true, false, 0, "", false, TornWriteAction::RetryLater },
			{ "Create: target not read", JournalKind::Create, true, false, 0, "", false, TornWriteAction::RetryLater },
			{ "Create: target not read, a length left from before", JournalKind::Create, true, false, 9, "", false, TornWriteAction::RetryLater },
			{ "Edit: target as meant, backup there", JournalKind::Edit, true, true, 3, ABC_SHA256, true, TornWriteAction::KeepTarget },
			{ "Edit: target as meant, no backup", JournalKind::Edit, true, true, 3, ABC_SHA256, false, TornWriteAction::KeepTarget },
			{ "Create: target as meant", JournalKind::Create, true, true, 3, ABC_SHA256, false, TornWriteAction::KeepTarget },
			{ "Edit: other bytes of the same length, backup there", JournalKind::Edit, true, true, 3, EMPTY_SHA256, true, TornWriteAction::RestoreBackup },
			{ "Edit: other bytes of the same length, no backup", JournalKind::Edit, true, true, 3, EMPTY_SHA256, false, TornWriteAction::LeaveDamaged },
			{ "Edit: half the bytes, backup there", JournalKind::Edit, true, true, 1, EMPTY_SHA256, true, TornWriteAction::RestoreBackup },
			{ "Edit: half the bytes, no backup", JournalKind::Edit, true, true, 1, EMPTY_SHA256, false, TornWriteAction::LeaveDamaged },
			{ "Edit: the hash meant at another length, backup there", JournalKind::Edit, true, true, 4, ABC_SHA256, true, TornWriteAction::RestoreBackup },
			{ "Edit: an empty file, backup there", JournalKind::Edit, true, true, 0, EMPTY_SHA256, true, TornWriteAction::RestoreBackup },
			{ "Edit: a longer file, backup there", JournalKind::Edit, true, true, 9, EMPTY_SHA256, true, TornWriteAction::RestoreBackup },
			{ "Edit: a longer file, no backup", JournalKind::Edit, true, true, 9, EMPTY_SHA256, false, TornWriteAction::LeaveDamaged },
			{ "Create: other bytes of the same length", JournalKind::Create, true, true, 3, EMPTY_SHA256, false, TornWriteAction::RewriteCreation },
			{ "Create: half the bytes", JournalKind::Create, true, true, 1, EMPTY_SHA256, false, TornWriteAction::RewriteCreation },
			{ "Create: half the bytes, a backup there all the same", JournalKind::Create, true, true, 1, EMPTY_SHA256, true, TornWriteAction::RewriteCreation },
			{ "Create: an empty file", JournalKind::Create, true, true, 0, EMPTY_SHA256, false, TornWriteAction::RewriteCreation },
			{ "Create: one byte longer is a file put there since", JournalKind::Create, true, true, 4, EMPTY_SHA256, false, TornWriteAction::TargetReplaced },
			{ "Create: a much longer file", JournalKind::Create, true, true, 4096, EMPTY_SHA256, false, TornWriteAction::TargetReplaced },
			{ "Create: the hash meant at a greater length", JournalKind::Create, true, true, 4, ABC_SHA256, false, TornWriteAction::TargetReplaced },
		};
	}

	//// Private Functions

	namespace
	{
		/** A record with every field set. */
		JournalRecord MakeRecord(JournalKind kind, std::string_view targetPath, uint64_t length, std::string_view sha256, std::string_view backupPath)
		{
			JournalRecord record;
			record.kind = kind;
			record.targetPath = targetPath;
			record.length = length;
			record.sha256 = sha256;
			record.backupPath = backupPath;
			return record;
		}

		/** A record holding something in every field, to see Load empty it. */
		JournalRecord MakeFilledRecord(void)
		{
			return MakeRecord(JournalKind::Create, "C:\\Left.ini", 99, "left", "C:\\Left.previous.ini");
		}

		/** Checks every field of a record. */
		void CheckRecord(TestRun& run, JournalRecord const& record, JournalRecord const& expected)
		{
			CHECK_EQUAL(run, record.kind, expected.kind);
			CHECK_EQUAL(run, record.targetPath, expected.targetPath);
			CHECK_EQUAL(run, record.length, expected.length);
			CHECK_EQUAL(run, record.sha256, expected.sha256);
			CHECK_EQUAL(run, record.backupPath, expected.backupPath);
		}

		/** Checks that a record is empty, as a refused Load leaves it. */
		void CheckEmpty(TestRun& run, JournalRecord const& record)
		{
			CheckRecord(run, record, JournalRecord());
		}

		/** Save's text for an edit and for a creation. */
		void TestSave(TestRun& run)
		{
			run.BeginCase("Save: an edit");
			CHECK_EQUAL(run, SaveJournalRecord(MakeRecord(JournalKind::Edit, AUTOSAVE_INI, 3, ABC_SHA256, AUTOSAVE_BACKUP)), EDIT_RECORD);

			// A creation writes no Backup line, even when the record holds a path there
			run.BeginCase("Save: a creation");
			CHECK_EQUAL(run, SaveJournalRecord(MakeRecord(JournalKind::Create, AUTOSAVE_INI, 0, EMPTY_SHA256, "")), CREATE_RECORD);
			CHECK_EQUAL(run, SaveJournalRecord(MakeRecord(JournalKind::Create, AUTOSAVE_INI, 0, EMPTY_SHA256, AUTOSAVE_BACKUP)), CREATE_RECORD);

			run.BeginCase("Save: the largest length");
			std::string const largest = SaveJournalRecord(MakeRecord(JournalKind::Create, AUTOSAVE_INI, UINT64_MAX, EMPTY_SHA256, ""));
			CHECK(run, largest.find("\nLength=18446744073709551615\n") != std::string::npos);
		}

		/** Load reading back what Save wrote, and the records written by hand above. */
		void TestRoundTrips(TestRun& run)
		{
			run.BeginCase("Load: an edit");
			JournalRecord record = MakeFilledRecord();
			CHECK(run, LoadJournalRecord(EDIT_RECORD, record));
			CheckRecord(run, record, MakeRecord(JournalKind::Edit, AUTOSAVE_INI, 3, ABC_SHA256, AUTOSAVE_BACKUP));

			run.BeginCase("Load: a creation");
			record = MakeFilledRecord();
			CHECK(run, LoadJournalRecord(CREATE_RECORD, record));
			CheckRecord(run, record, MakeRecord(JournalKind::Create, AUTOSAVE_INI, 0, EMPTY_SHA256, ""));

			// Everything after a line's first '=' is the value, untrimmed and uncut, so paths
			// with '=', ';', '#', spaces and UTF-8 come back byte for byte
			run.BeginCase("Save and Load: paths with '=', ';', '#', spaces and UTF-8");
			JournalRecord const awkward = MakeRecord(JournalKind::Edit, AWKWARD_TARGET, 12345, ABC_SHA256, AWKWARD_BACKUP);
			record = MakeFilledRecord();
			CHECK(run, LoadJournalRecord(SaveJournalRecord(awkward), record));
			CheckRecord(run, record, awkward);

			run.BeginCase("Save and Load: a creation with an awkward path");
			JournalRecord const awkwardCreation = MakeRecord(JournalKind::Create, AWKWARD_TARGET, 7, EMPTY_SHA256, "");
			record = MakeFilledRecord();
			CHECK(run, LoadJournalRecord(SaveJournalRecord(awkwardCreation), record));
			CheckRecord(run, record, awkwardCreation);

			run.BeginCase("Save and Load: the largest length");
			JournalRecord const largest = MakeRecord(JournalKind::Edit, AUTOSAVE_INI, UINT64_MAX, ABC_SHA256, AUTOSAVE_BACKUP);
			record = MakeFilledRecord();
			CHECK(run, LoadJournalRecord(SaveJournalRecord(largest), record));
			CheckRecord(run, record, largest);

			// The keys are found by name, so their order does not matter
			run.BeginCase("Load: keys in another order");
			std::string_view const reordered =
				"[Write]\n"
				"Backup=C:\\B.previous.ini\n"
				"Sha256=ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad\n"
				"Length=3\n"
				"Target=C:\\B.ini\n"
				"Kind=Edit\n"
				"Format=1\n";
			record = MakeFilledRecord();
			CHECK(run, LoadJournalRecord(reordered, record));
			CheckRecord(run, record, MakeRecord(JournalKind::Edit, "C:\\B.ini", 3, ABC_SHA256, "C:\\B.previous.ini"));

			run.BeginCase("Load: leading zeros in a length");
			std::string zeros(EDIT_RECORD);
			zeros.replace(zeros.find("Length=3"), 8, "Length=003");
			record = MakeFilledRecord();
			CHECK(run, LoadJournalRecord(zeros, record));
			CHECK_EQUAL(run, record.length, 3);
		}

		/** Every text Load refuses, each leaving the record empty. */
		void TestRefusals(TestRun& run)
		{
			for (RefusedRecord const& refused : REFUSED_RECORDS)
			{
				run.BeginCase(std::string("Load refuses: ") + refused.name);
				std::string bytes(refused.base == RecordBase::Edit ? EDIT_RECORD : CREATE_RECORD);

				// A replacement that finds nothing would test the record unchanged, so it fails
				// the case rather than passing it by accident
				size_t const position = bytes.find(refused.from);
				if (!CHECK(run, position != std::string::npos))
				{
					continue;
				}

				bytes.replace(position, refused.from.size(), refused.to);
				JournalRecord record = MakeFilledRecord();
				CHECK(run, !LoadJournalRecord(bytes, record));
				CheckEmpty(run, record);
			}
		}

		/** DecideTornWrite's whole table. */
		void TestDecisions(TestRun& run)
		{
			for (DecisionCase const& decision : DECISION_CASES)
			{
				run.BeginCase(std::string("DecideTornWrite: ") + decision.name);
				std::string_view const backup = decision.kind == JournalKind::Edit ? AUTOSAVE_BACKUP : std::string_view();
				JournalRecord const record = MakeRecord(decision.kind, AUTOSAVE_INI, 3, ABC_SHA256, backup);

				TornWriteFacts facts;
				facts.isTargetPresent = decision.isTargetPresent;
				facts.wasTargetRead = decision.wasTargetRead;
				facts.targetLength = decision.targetLength;
				facts.targetSha256 = decision.targetSha256;
				facts.isBackupPresent = decision.isBackupPresent;
				CHECK_EQUAL(run, DecideTornWrite(record, facts), decision.action);
			}

			// A record of no bytes is kept when the target is empty, as an empty file is what
			// it meant
			run.BeginCase("DecideTornWrite: an empty file meant and found");
			TornWriteFacts empty;
			empty.isTargetPresent = true;
			empty.wasTargetRead = true;
			empty.targetSha256 = EMPTY_SHA256;
			CHECK_EQUAL(run, DecideTornWrite(MakeRecord(JournalKind::Edit, AUTOSAVE_INI, 0, EMPTY_SHA256, AUTOSAVE_BACKUP), empty), TornWriteAction::KeepTarget);
			CHECK_EQUAL(run, DecideTornWrite(MakeRecord(JournalKind::Create, AUTOSAVE_INI, 0, EMPTY_SHA256, ""), empty), TornWriteAction::KeepTarget);
		}
	}

	//// Public API

	void RunWriteJournalTests(TestRun& run)
	{
		TestSave(run);
		TestRoundTrips(run);
		TestRefusals(run);
		TestDecisions(run);
	}
}
