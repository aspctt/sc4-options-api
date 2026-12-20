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

#include "SettingsSave.h"
#include "Declarations.h"
#include "IniDocument.h"
#include "ModOptionsPage.h"
#include "ModSwitches.h"
#include "PendingWrites.h"
#include "SettingValues.h"
#include "SettingsPage.h"
#include "TestHarness.h"

#include <stddef.h>

#include <string>
#include <string_view>
#include <utility>
#include <vector>

/*
 * What Accept writes for one file of a page (docs/mod-options.md 6.2, 6.3, 6.5 and 7.5), planned
 * from pages built as the window builds them (BuildSettingsPage) and files given as bytes: a
 * write in place that changes the edited lines and nothing else, line endings and a byte order
 * mark kept, Required and Hidden keys added only where missing, AddKey=no, a key someone else
 * changed left alone (or put back at its Default when Required), a change that would not read
 * back refused, the loader ini of a DLL that does not run queued, creations from sc4pac's copy
 * and from the declaration with their created keys and their own sentences, the files no
 * creation can make, the DLL's switch folded into each and checked against the copy a creation
 * is made from, a switch alone made as step 5 makes it, the queue's merging keeping a creation's
 * keys when a switch alone follows (the step 5 gap) and its source when the copy cannot be read
 * now, a file that appeared or went, a read-only queue, non-ASCII text, the rows' own rule for
 * the merging, and the queue's items re-keyed to their rows at the opening.
 */
namespace optionsapi
{
	//// Types

	namespace
	{
		/**
		 * One mod's files as the queue's merging asks about them, answering by the rows' own
		 * rules as SettingsFileState does (ModRegistry.h): a switch by the game's rule
		 * (IsSwitchEditHeld), a row's key by IsEditHeldByRow, anything else as not held. The
		 * files are the facts a test gives, so a merge sees them as the test says they are now.
		 */
		class RowFileState final : public TargetFileState
		{
		public:
			RowFileState(Declaration const& modDeclaration, std::string const& modDllPath);

			/** Says what a file holds now, replacing what was said of it before. */
			void SetFile(SettingsFileFacts const& file);

			bool IsHeldNow(std::string_view targetPath, PendingEdit const& edit) override;

		private:
			Declaration declaration;
			std::string dllPath;
			std::vector<SettingsFileFacts> files;
		};
	}

	//// Constants

	namespace
	{
		// Where the made-up mods keep their files, as the registry names them
		constexpr char const* FOLDER = "C:\\Games\\SimCity 4\\Plugins\\";

		// Every kind in one file and section for a DLL named Saver.dll, whose loader ini is
		// another file. Speed and Tag keep comments after their values; Fixed may not add its
		// key; Version and Strict are required, Strict with AddKey=no; Secret is hidden here and
		// Elsewhere is hidden in another file.
		constexpr std::string_view SAVER_DECLARATION =
			"[OptionsAPI]\n"
			"Format=1\n"
			"Name=Saver\n"
			"Dll=Saver.dll\n"
			"File=SaverSettings.ini\n"
			"Section=Main\n"
			"\n"
			"[Enabled]\n"
			"Kind=Checkbox\n"
			"Label=Enabled\n"
			"ReadOn=1\n"
			"ReadOff=0\n"
			"Default=true\n"
			"\n"
			"[Theme]\n"
			"Kind=Choice\n"
			"Label=Theme\n"
			"Choice=dark|Dark\n"
			"Choice=light|Light\n"
			"Default=dark\n"
			"\n"
			"[Scale]\n"
			"Kind=Number\n"
			"Label=Panel scale\n"
			"Minimum=0.50\n"
			"Maximum=3.00\n"
			"Step=0.05\n"
			"Default=1.00\n"
			"\n"
			"[Limit]\n"
			"Kind=Number\n"
			"Label=Limit\n"
			"Minimum=1\n"
			"Maximum=120\n"
			"Default=15\n"
			"\n"
			"[Speed]\n"
			"Kind=Number\n"
			"Label=Speed\n"
			"Minimum=1\n"
			"Maximum=10\n"
			"Default=5\n"
			"CommentsAfterValues=Keep\n"
			"\n"
			"[Caption]\n"
			"Kind=Text\n"
			"Label=Caption\n"
			"MaximumLength=32\n"
			"Default=Hello\n"
			"\n"
			"[Tag]\n"
			"Kind=Text\n"
			"Label=Tag\n"
			"Default=none\n"
			"CommentsAfterValues=Keep\n"
			"\n"
			"[Zones]\n"
			"Kind=Flags\n"
			"Label=Zones\n"
			"Flag=Residential\n"
			"Flag=Commercial|Shops\n"
			"Default=Residential\n"
			"\n"
			"[Fixed]\n"
			"Kind=Checkbox\n"
			"Label=Fixed\n"
			"AddKey=no\n"
			"Default=true\n"
			"\n"
			"[Version]\n"
			"Kind=Number\n"
			"Label=Version\n"
			"Minimum=1\n"
			"Maximum=9\n"
			"Default=1\n"
			"Required=yes\n"
			"\n"
			"[Strict]\n"
			"Kind=Checkbox\n"
			"Label=Strict\n"
			"Default=false\n"
			"Required=yes\n"
			"AddKey=no\n"
			"\n"
			"[Secret]\n"
			"Kind=Checkbox\n"
			"Label=Secret\n"
			"Default=false\n"
			"Hidden=yes\n"
			"\n"
			"[Elsewhere]\n"
			"Kind=Checkbox\n"
			"Label=Elsewhere\n"
			"File=SaverExtra.ini\n"
			"Default=true\n"
			"Hidden=yes\n";

		// A mod whose rows keep their values in its DLL's loader ini, which its declaration may
		// make: Fixed may not add its key, so a file made from the declaration lacks it, and
		// Rate gives way to an older OldRate key when the file holds one
		constexpr std::string_view LOADER_SAVER_DECLARATION =
			"[OptionsAPI]\n"
			"Format=1\n"
			"Name=Saver\n"
			"Dll=Saver.dll\n"
			"File=Saver.ini\n"
			"Section=Main\n"
			"CreateFile=Declaration\n"
			"\n"
			"[Limit]\n"
			"Kind=Number\n"
			"Label=Limit\n"
			"Minimum=1\n"
			"Maximum=120\n"
			"Default=15\n"
			"\n"
			"[Fixed]\n"
			"Kind=Checkbox\n"
			"Label=Fixed\n"
			"AddKey=no\n"
			"Default=true\n"
			"\n"
			"[Rate]\n"
			"Kind=Number\n"
			"Label=Rate\n"
			"Minimum=1\n"
			"Maximum=10\n"
			"Default=5\n"
			"BlockedByKey=OldRate\n";

		// SaverSettings.ini with every key, a comment, spaces around one '=' and a comment kept
		// after Speed's value
		constexpr std::string_view SAVER_FILE =
			"; Saver's settings\n"
			"[Main]\n"
			"Enabled = 1\n"
			"Theme=dark\n"
			"Scale=1.00\n"
			"Limit=15\n"
			"Speed=5 ; fast\n"
			"Caption=Hello\n"
			"Tag=none\n"
			"Zones=Residential\n"
			"Fixed=true\n"
			"Version=2\n"
			"Strict=false\n"
			"Secret=true\n";

		// SC4AutoSave 1.2 (4.7), the two rows its example leaves as a comment written out. Its
		// file is its DLL's loader ini, so a switch folds into it.
		constexpr std::string_view AUTO_SAVE_DECLARATION =
			"[OptionsAPI]\n"
			"Format=1\n"
			"Name=SC4AutoSave\n"
			"Dll=SC4AutoSave.dll\n"
			"MinimumVersion=1.2\n"
			"MaximumVersion=1.2\n"
			"File=SC4AutoSave.ini\n"
			"Section=AutoSave\n"
			"MatchCase=yes\n"
			"Required=yes\n"
			"FileRequired=yes\n"
			"Description=Saves the city you are playing every few minutes. It reads these settings at start.\n"
			"\n"
			"[IntervalInMinutes]\n"
			"Kind=Number\n"
			"Label=Save every\n"
			"Unit=minutes\n"
			"Minimum=1\n"
			"Maximum=120\n"
			"Default=15\n"
			"Style=Slider\n"
			"\n"
			"[FastSave]\n"
			"Kind=Checkbox\n"
			"Label=Fast save\n"
			"ReadOn=1\n"
			"ReadOff=0\n"
			"Default=true\n"
			"\n"
			"[IgnoreTimePaused]\n"
			"Kind=Checkbox\n"
			"Label=Leave out paused time\n"
			"ReadOn=1\n"
			"ReadOff=0\n"
			"Default=true\n"
			"\n"
			"[LogSaveEvents]\n"
			"Kind=Checkbox\n"
			"Label=Log save events\n"
			"ReadOn=1\n"
			"ReadOff=0\n"
			"Default=true\n"
			"Hidden=yes\n";

		// SC4AutoSave.ini with every key
		constexpr std::string_view AUTO_SAVE_FILE =
			"[AutoSave]\n"
			"IntervalInMinutes=15\n"
			"FastSave=true\n"
			"IgnoreTimePaused=true\n"
			"LogSaveEvents=true\n";

		// How a file created for SC4AutoSave from its declaration starts: the comment line and
		// the section header; the rows follow
		constexpr std::string_view AUTO_SAVE_CREATED_START =
			"; Created by SC4 Options API\n"
			"[AutoSave]\n";

		// Text outside ASCII, as UTF-8: "Gruesse" with its umlaut and sharp s, and "Cafe" with
		// its accent. Split so the escape before 'e' does not swallow it as a hex digit.
		constexpr char const* GREETING = "Gr\xC3\xBC\xC3\x9F" "e";
		constexpr char const* CAFE = "Caf\xC3\xA9";

		// The sentences of the save, as the player reads them
		constexpr char const* QUEUE_READ_ONLY_REFUSAL = "Pending.ini could not be read at this start, so this change cannot be kept until the next start. The Options API page says why.";
		constexpr char const* AUTO_SAVE_MISSING_REFUSAL = "SC4AutoSave.ini is missing, and SC4AutoSave needs the one it ships with.";
		constexpr char const* SAVER_ASCII_REFUSAL = "SaverSettings.ini does not hold UTF-8 text, so only plain ASCII can be saved here.";

		// The same for a file the close creates, which does not exist yet to hold anything: from
		// the declaration, and from sc4pac's copy without UTF-8
		constexpr char const* SAVER_CREATED_ASCII_REFUSAL = "SaverSettings.ini is created as plain ASCII, so only plain ASCII can be saved here.";
		constexpr char const* SAVER_COPY_ASCII_REFUSAL = "SaverSettings.ini is created from SaverSettings_sc4pacnew.ini, which holds no UTF-8, so only plain ASCII can be saved here.";

		// sc4pac's copies of SC4AutoSave.ini whose [Admin] the editor refuses: text after its
		// ']', and Enabled twice. Both pass IsPacnewUsable, as no mark hides the section.
		constexpr std::string_view AUTO_SAVE_COPY_TEXT_AFTER_ADMIN =
			"[AutoSave]\n"
			"IntervalInMinutes=20\n"
			"FastSave=1\n"
			"IgnoreTimePaused=1\n"
			"LogSaveEvents=1\n"
			"\n"
			"[Admin] ; sc4pac\n"
			"Enabled=true\n";
		constexpr std::string_view AUTO_SAVE_COPY_ENABLED_TWICE =
			"[AutoSave]\n"
			"IntervalInMinutes=20\n"
			"FastSave=1\n"
			"IgnoreTimePaused=1\n"
			"LogSaveEvents=1\n"
			"\n"
			"[Admin]\n"
			"Enabled=true\n"
			"Enabled=true\n";

		// A copy whose [Admin] the editor takes
		constexpr std::string_view AUTO_SAVE_COPY_CLEAN =
			"[AutoSave]\n"
			"IntervalInMinutes=20\n"
			"FastSave=1\n"
			"IgnoreTimePaused=1\n"
			"LogSaveEvents=1\n"
			"\n"
			"[Admin]\n"
			"Enabled=true\n";
	}

	//// Private Functions

	namespace
	{
		RowFileState::RowFileState(Declaration const& modDeclaration, std::string const& modDllPath)
			: declaration(modDeclaration)
			, dllPath(modDllPath)
		{
		}

		void RowFileState::SetFile(SettingsFileFacts const& file)
		{
			for (SettingsFileFacts& known : files)
			{
				if (IsSameName(known.path, file.path, NameMatch::IgnoringCase))
				{
					known = file;
					return;
				}
			}

			files.push_back(file);
		}

		bool RowFileState::IsHeldNow(std::string_view targetPath, PendingEdit const& edit)
		{
			SettingsFileFacts const* file = nullptr;
			for (SettingsFileFacts const& known : files)
			{
				if (IsSameName(known.path, targetPath, NameMatch::IgnoringCase))
				{
					file = &known;
				}
			}

			if (file == nullptr)
			{
				return false;
			}

			// The switch by the game's rule, from the file and its copy as they are now
			if (IsSwitchEdit(edit))
			{
				SwitchFacts facts;
				facts.dllPath = dllPath;
				facts.loaderIniPath = file->path;
				facts.hasLoaderIni = file->isPresent;
				facts.loaderIniBytes = file->bytes;
				facts.hasPacnew = file->hasPacnew && file->isPacnewRead;
				facts.pacnewBytes = file->pacnewBytes;
				return IsSwitchEditHeld(edit, facts);
			}

			// A row's key under the row's own match, as its mod finds it
			for (DeclaredSetting const& row : declaration.settings)
			{
				bool const isRowKey = IsSameName(row.file, file->name, NameMatch::IgnoringCase) && IsSameName(row.section, edit.section, row.match) && IsSameName(row.key, edit.key, row.match);
				if (isRowKey)
				{
					return IsEditHeldByRow(row, *file, edit.value);
				}
			}

			return false;
		}

		/** A declaration from text, for a DLL of a file name; checks it parsed with no row lost. */
		Declaration ParseText(TestRun& run, std::string_view text, std::string_view dllFileName)
		{
			DeclarationSource source;
			source.dllFileName = std::string(dllFileName);
			Declaration declaration;
			std::vector<DeclarationProblem> problems;
			CHECK(run, ParseDeclaration(text, source, declaration, problems));
			for (DeclarationProblem const& problem : problems)
			{
				if (!CHECK(run, problem.weight == ProblemWeight::Ignored || problem.weight == ProblemWeight::Corrected))
				{
					CHECK_EQUAL(run, problem.message, "(no row left out)");
				}
			}

			return declaration;
		}

		/** A file the registry read whole. */
		SettingsFileFacts MakePresentFile(std::string const& name, std::string_view bytes)
		{
			SettingsFileFacts facts;
			facts.name = name;
			facts.path = FOLDER + name;
			facts.isPresent = true;
			facts.isRead = true;
			facts.bytes = std::string(bytes);
			return facts;
		}

		/** A file that is not there, without sc4pac's copy. */
		SettingsFileFacts MakeMissingFile(std::string const& name)
		{
			SettingsFileFacts facts;
			facts.name = name;
			facts.path = FOLDER + name;
			return facts;
		}

		/** A missing file with sc4pac's copy beside it, read. */
		SettingsFileFacts MakeMissingWithCopy(std::string const& name, std::string_view copyBytes)
		{
			SettingsFileFacts facts = MakeMissingFile(name);
			facts.hasPacnew = true;
			facts.isPacnewRead = true;
			facts.pacnewBytes = std::string(copyBytes);
			return facts;
		}

		/** The same facts for the DLL's loader ini, as SC4AutoSave.ini is SC4AutoSave.dll's. */
		SettingsFileFacts AsLoaderIni(SettingsFileFacts facts)
		{
			facts.isLoaderIni = true;
			return facts;
		}

		/** The input of a running, known mod's page whose session started. */
		SettingsPageInput MakeInput(std::string const& modName, Declaration const& declaration, std::vector<SettingsFileFacts> files)
		{
			SettingsPageInput input;
			input.modName = modName;
			input.declaration = declaration;
			input.files = std::move(files);
			return input;
		}

		/** What a file's save needs besides its rows, for a running DLL in FOLDER. */
		FileSaveContext MakeContext(std::string const& dllFileName)
		{
			FileSaveContext context;
			context.dllPath = FOLDER + dllFileName;
			return context;
		}

		/** The same context with the DLL's switch changed. */
		FileSaveContext WithSwitch(FileSaveContext context, bool shouldBeOn)
		{
			context.isSwitchChanged = true;
			context.shouldBeOn = shouldBeOn;
			return context;
		}

		/** A declaration's row by its ID; checks it is there. */
		DeclaredSetting FindRow(TestRun& run, Declaration const& declaration, std::string_view settingId)
		{
			for (DeclaredSetting const& row : declaration.settings)
			{
				if (row.id == settingId)
				{
					return row;
				}
			}

			CHECK(run, !"The row is in the declaration");
			return DeclaredSetting();
		}

		/** The index of a page's declared row by its ID; the page's size when it is not there. */
		size_t IndexOf(std::vector<PageSetting> const& settings, std::string_view settingId)
		{
			for (size_t index = 0; index < settings.size(); ++index)
			{
				if (settings[index].role == SettingRole::Declared && IsSameName(settings[index].id, settingId, NameMatch::IgnoringCase))
				{
					return index;
				}
			}

			return settings.size();
		}

		/** Gives a page's row a value, as the window does on a click; checks the row is there. */
		void SetValue(TestRun& run, std::vector<PageSetting>& settings, std::string_view settingId, std::string const& value)
		{
			size_t const index = IndexOf(settings, settingId);
			if (CHECK(run, index < settings.size()))
			{
				settings[index].value = value;
			}
		}

		/** The page's host CreateFile row, or the page's size when it has none. */
		size_t IndexOfCreateFile(std::vector<PageSetting> const& settings)
		{
			for (size_t index = 0; index < settings.size(); ++index)
			{
				if (settings[index].role == SettingRole::CreateFileRow)
				{
					return index;
				}
			}

			return settings.size();
		}

		/** What became of one row of a plan, by its ID; checks it is among the plan's rows. */
		RowSave FindRowSave(TestRun& run, FileSavePlan const& plan, std::vector<PageSetting> const& settings, std::string_view settingId)
		{
			for (RowSave const& row : plan.rows)
			{
				PageSetting const& setting = settings[row.setting];
				if (setting.role == SettingRole::Declared && IsSameName(setting.id, settingId, NameMatch::IgnoringCase))
				{
					return row;
				}
			}

			CHECK(run, !"The row is among the plan's rows");
			return RowSave();
		}

		/** Checks what became of one row of a plan, by its ID. */
		void CheckRow(TestRun& run, FileSavePlan const& plan, std::vector<PageSetting> const& settings, std::string_view settingId, RowSaveResult result, std::string_view reason)
		{
			RowSave const row = FindRowSave(run, plan, settings, settingId);
			CHECK_EQUAL(run, row.result, result);
			CHECK_EQUAL(run, row.reason, reason);
		}

		/** Checks one queued edit's key, value and rules. */
		void CheckEdit(TestRun& run, PendingEdit const& edit, std::string_view section, std::string_view key, std::string_view value)
		{
			CHECK_EQUAL(run, edit.section, section);
			CHECK_EQUAL(run, edit.key, key);
			CHECK_EQUAL(run, edit.value, value);
		}

		/** Checks a list of edits against the keys and values expected, in order. */
		void CheckEdits(TestRun& run, std::vector<PendingEdit> const& edits, std::vector<PendingEdit> const& expected)
		{
			if (!CHECK_EQUAL(run, edits.size(), expected.size()))
			{
				for (PendingEdit const& edit : edits)
				{
					CHECK_EQUAL(run, edit.key + "=" + edit.value, "(listed)");
				}

				return;
			}

			for (size_t index = 0; index < edits.size(); ++index)
			{
				CheckEdit(run, edits[index], expected[index].section, expected[index].key, expected[index].value);
			}
		}

		/** Checks two queued items are the same in every part the queue keeps. */
		void CheckSameItem(TestRun& run, PendingItem const& item, PendingItem const& expected)
		{
			CHECK_EQUAL(run, item.targetPath, expected.targetPath);
			CHECK_EQUAL(run, item.dllPath, expected.dllPath);
			CHECK_EQUAL(run, item.source, expected.source);
			CHECK_EQUAL(run, item.isCreationRequested, expected.isCreationRequested);
			CheckEdits(run, item.createdKeys, expected.createdKeys);
			CheckEdits(run, item.requiredKeys, expected.requiredKeys);
			CheckEdits(run, item.edits, expected.edits);
			for (size_t index = 0; index < item.edits.size() && index < expected.edits.size(); ++index)
			{
				CHECK_EQUAL(run, item.edits[index].match, expected.edits[index].match);
				CHECK_EQUAL(run, item.edits[index].comments, expected.edits[index].comments);
			}
		}

		/** An edit of a key for CheckEdits, its rules left at their defaults. */
		PendingEdit Edit(std::string_view section, std::string_view key, std::string_view value)
		{
			PendingEdit edit;
			edit.section = std::string(section);
			edit.key = std::string(key);
			edit.value = std::string(value);
			return edit;
		}

		/**
		 * The value a row reads from the file the close creates from a queued item's
		 * declaration keys (BuildCreatedFile), or empty when the editor refuses that file.
		 */
		std::string ReadCreatedValue(TestRun& run, PendingItem const& item, DeclaredSetting const& row)
		{
			IniDocument created;
			IniRefusal refusal = IniRefusal::None;
			if (!CHECK(run, created.Load(BuildCreatedFile(item, FlushAction::CreateFromDeclaration), refusal)))
			{
				return std::string();
			}

			return ReadSettingFromDocument(row, created).reading.shownValue;
		}

		/** Saver's page for one SaverSettings.ini, running and known. */
		std::vector<PageSetting> BuildSaverPage(Declaration const& declaration, SettingsFileFacts const& file)
		{
			return BuildSettingsPage(MakeInput("Saver", declaration, { file })).settings;
		}

		/** SC4AutoSave's page for its SC4AutoSave.ini, the DLL running or not. */
		std::vector<PageSetting> BuildAutoSavePage(Declaration const& declaration, SettingsFileFacts const& file, bool isDllRunning)
		{
			SettingsPageInput input = MakeInput("SC4AutoSave", declaration, { file });
			input.isDllRunning = isDllRunning;
			return BuildSettingsPage(input).settings;
		}

		/** Nothing changed, or nothing of this file, or only rows that take no change: Nothing. */
		void TestNothingChanged(TestRun& run)
		{
			Declaration const declaration = ParseText(run, SAVER_DECLARATION, "Saver.dll");
			SettingsFileFacts const file = MakePresentFile("SaverSettings.ini", SAVER_FILE);

			run.BeginCase("PlanFileSave: a page as it opened saves nothing");
			std::vector<PageSetting> settings = BuildSaverPage(declaration, file);
			FileSavePlan plan = PlanFileSave(settings, declaration, file, MakeContext("Saver.dll"));
			CHECK_EQUAL(run, plan.kind, FileSaveKind::Nothing);
			CHECK_EQUAL(run, plan.targetPath, file.path);
			CHECK(run, plan.rows.empty());
			CHECK(run, !plan.hasSwitch);
			CHECK(run, plan.newBytes.empty());
			CHECK(run, plan.item.targetPath.empty());

			run.BeginCase("PlanFileSave: a value moved and back again is no change");
			SetValue(run, settings, "Enabled", "false");
			SetValue(run, settings, "Enabled", "1");
			SetValue(run, settings, "Scale", "1.0");
			plan = PlanFileSave(settings, declaration, file, MakeContext("Saver.dll"));
			CHECK_EQUAL(run, plan.kind, FileSaveKind::Nothing);
			CHECK(run, plan.rows.empty());

			run.BeginCase("PlanFileSave: a read-only row holding another value is left out");
			size_t const theme = IndexOf(settings, "Theme");
			settings[theme].value = "light";
			settings[theme].readOnlyReason = "SaverSettings.ini is read-only.";
			plan = PlanFileSave(settings, declaration, file, MakeContext("Saver.dll"));
			CHECK_EQUAL(run, plan.kind, FileSaveKind::Nothing);
			CHECK(run, plan.rows.empty());

			run.BeginCase("PlanFileSave: a changed row of another file is not this file's");
			settings[theme].readOnlyReason.clear();
			SettingsFileFacts const other = MakePresentFile("SaverExtra.ini", "[Main]\nTheme=dark\n");
			plan = PlanFileSave(settings, declaration, other, MakeContext("Saver.dll"));
			CHECK_EQUAL(run, plan.kind, FileSaveKind::Nothing);
			CHECK(run, plan.rows.empty());

			run.BeginCase("PlanFileSave: a switch for a file that is not the loader ini is not folded");
			settings[theme].value = "dark";
			plan = PlanFileSave(settings, declaration, file, WithSwitch(MakeContext("Saver.dll"), false));
			CHECK_EQUAL(run, plan.kind, FileSaveKind::Nothing);
			CHECK(run, !plan.hasSwitch);
		}

		/** A write in place changes the edited lines and nothing else (6.2 rule 7). */
		void TestWriteNow(TestRun& run)
		{
			Declaration const declaration = ParseText(run, SAVER_DECLARATION, "Saver.dll");
			SettingsFileFacts const file = MakePresentFile("SaverSettings.ini", SAVER_FILE);

			run.BeginCase("PlanFileSave: one choice changes one line");
			std::vector<PageSetting> settings = BuildSaverPage(declaration, file);
			SetValue(run, settings, "Theme", "light");
			FileSavePlan plan = PlanFileSave(settings, declaration, file, MakeContext("Saver.dll"));
			CHECK_EQUAL(run, plan.kind, FileSaveKind::WriteNow);
			CHECK_EQUAL(run, plan.readBytes, SAVER_FILE);
			CHECK_EQUAL(run, plan.newBytes,
				"; Saver's settings\n"
				"[Main]\n"
				"Enabled = 1\n"
				"Theme=light\n"
				"Scale=1.00\n"
				"Limit=15\n"
				"Speed=5 ; fast\n"
				"Caption=Hello\n"
				"Tag=none\n"
				"Zones=Residential\n"
				"Fixed=true\n"
				"Version=2\n"
				"Strict=false\n"
				"Secret=true\n");
			if (CHECK_EQUAL(run, plan.rows.size(), 1u))
			{
				CHECK_EQUAL(run, plan.rows[0].setting, IndexOf(settings, "Theme"));
			}

			CheckRow(run, plan, settings, "Theme", RowSaveResult::Saved, "");
			CHECK(run, plan.refusal.empty());
			CHECK(run, !plan.isCreation);

			// No queued item for the file, so nothing for the window to merge
			CHECK(run, plan.item.targetPath.empty());

			run.BeginCase("PlanFileSave: every kind spelled as its row writes it, spaces and a kept comment staying");
			settings = BuildSaverPage(declaration, file);
			SetValue(run, settings, "Enabled", "0");
			SetValue(run, settings, "Scale", "2.5");
			SetValue(run, settings, "Speed", "7");
			SetValue(run, settings, "Caption", "Bye");
			size_t const zones = IndexOf(settings, "Zones");
			settings[zones].value = ToggleFlag(settings[zones], "Commercial");
			plan = PlanFileSave(settings, declaration, file, MakeContext("Saver.dll"));
			CHECK_EQUAL(run, plan.kind, FileSaveKind::WriteNow);
			CHECK_EQUAL(run, plan.newBytes,
				"; Saver's settings\n"
				"[Main]\n"
				"Enabled = false\n"
				"Theme=dark\n"
				"Scale=2.50\n"
				"Limit=15\n"
				"Speed=7 ; fast\n"
				"Caption=Bye\n"
				"Tag=none\n"
				"Zones=Residential,Commercial\n"
				"Fixed=true\n"
				"Version=2\n"
				"Strict=false\n"
				"Secret=true\n");
			CHECK_EQUAL(run, plan.rows.size(), 5u);
			CheckRow(run, plan, settings, "Enabled", RowSaveResult::Saved, "");
			CheckRow(run, plan, settings, "Zones", RowSaveResult::Saved, "");

			run.BeginCase("PlanFileSave: a greyed row still saves its value");
			settings = BuildSaverPage(declaration, file);
			size_t const limit = IndexOf(settings, "Limit");
			settings[limit].greyedReason = "Needs Enabled on.";
			settings[limit].value = "30";
			plan = PlanFileSave(settings, declaration, file, MakeContext("Saver.dll"));
			CHECK_EQUAL(run, plan.kind, FileSaveKind::WriteNow);
			CheckRow(run, plan, settings, "Limit", RowSaveResult::Saved, "");
		}

		/** Each line keeps its ending, a byte order mark stays, a last line without one gains one only for a line after it (6.2 rules 2 and 3). */
		void TestLineEndingsAndMark(TestRun& run)
		{
			Declaration const declaration = ParseText(run, SAVER_DECLARATION, "Saver.dll");

			run.BeginCase("PlanFileSave: CRLF kept, an added key takes it, the mark stays");
			std::string const bytes = "\xEF\xBB\xBF; Saver\r\n[Main]\r\nTheme=dark\r\nVersion=1\r\nSecret=false\r\n";
			SettingsFileFacts const file = MakePresentFile("SaverSettings.ini", bytes);
			std::vector<PageSetting> settings = BuildSaverPage(declaration, file);
			SetValue(run, settings, "Theme", "light");
			SetValue(run, settings, "Limit", "30");
			FileSavePlan plan = PlanFileSave(settings, declaration, file, MakeContext("Saver.dll"));
			CHECK_EQUAL(run, plan.kind, FileSaveKind::WriteNow);
			CHECK_EQUAL(run, plan.newBytes, "\xEF\xBB\xBF; Saver\r\n[Main]\r\nTheme=light\r\nVersion=1\r\nSecret=false\r\nLimit=30\r\n");

			run.BeginCase("PlanFileSave: a last line without an ending stays so when only edited");
			SettingsFileFacts const unended = MakePresentFile("SaverSettings.ini", "[Main]\nVersion=1\nSecret=false\nTheme=dark");
			settings = BuildSaverPage(declaration, unended);
			SetValue(run, settings, "Theme", "light");
			plan = PlanFileSave(settings, declaration, unended, MakeContext("Saver.dll"));
			CHECK_EQUAL(run, plan.newBytes, "[Main]\nVersion=1\nSecret=false\nTheme=light");

			run.BeginCase("PlanFileSave: a last line without an ending gains one for a key added after it");
			settings = BuildSaverPage(declaration, unended);
			SetValue(run, settings, "Limit", "30");
			plan = PlanFileSave(settings, declaration, unended, MakeContext("Saver.dll"));
			CHECK_EQUAL(run, plan.newBytes, "[Main]\nVersion=1\nSecret=false\nTheme=dark\nLimit=30\n");
		}

		/** Required and Hidden keys go into a file written anyway, only where missing (6.2 rule 8). */
		void TestRequiredKeys(TestRun& run)
		{
			Declaration const saver = ParseText(run, SAVER_DECLARATION, "Saver.dll");
			Declaration const autoSave = ParseText(run, AUTO_SAVE_DECLARATION, "SC4AutoSave.dll");

			run.BeginCase("PlanFileSave: SC4AutoSave's partial file gets its missing keys at their defaults");
			SettingsFileFacts file = AsLoaderIni(MakePresentFile("SC4AutoSave.ini", "[AutoSave]\nIntervalInMinutes=15\nFastSave=1\n"));
			std::vector<PageSetting> settings = BuildAutoSavePage(autoSave, file, true);
			SetValue(run, settings, "IntervalInMinutes", "30");
			FileSavePlan plan = PlanFileSave(settings, autoSave, file, MakeContext("SC4AutoSave.dll"));
			CHECK_EQUAL(run, plan.kind, FileSaveKind::WriteNow);
			CHECK_EQUAL(run, plan.newBytes, "[AutoSave]\nIntervalInMinutes=30\nFastSave=1\nIgnoreTimePaused=true\nLogSaveEvents=true\n");

			run.BeginCase("PlanFileSave: a required key the file holds keeps its value");
			file = AsLoaderIni(MakePresentFile("SC4AutoSave.ini", "[AutoSave]\nIntervalInMinutes=15\nFastSave=1\nIgnoreTimePaused=0\nLogSaveEvents=0\n"));
			settings = BuildAutoSavePage(autoSave, file, true);
			SetValue(run, settings, "IntervalInMinutes", "30");
			plan = PlanFileSave(settings, autoSave, file, MakeContext("SC4AutoSave.dll"));
			CHECK_EQUAL(run, plan.newBytes, "[AutoSave]\nIntervalInMinutes=30\nFastSave=1\nIgnoreTimePaused=0\nLogSaveEvents=0\n");

			run.BeginCase("PlanFileSave: a Required row with AddKey=no and another file's Hidden row add nothing");
			file = MakePresentFile("SaverSettings.ini", "[Main]\nTheme=dark\n");
			settings = BuildSaverPage(saver, file);
			SetValue(run, settings, "Theme", "light");
			plan = PlanFileSave(settings, saver, file, MakeContext("Saver.dll"));
			CHECK_EQUAL(run, plan.kind, FileSaveKind::WriteNow);
			CHECK_EQUAL(run, plan.newBytes, "[Main]\nTheme=light\nVersion=1\nSecret=false\n");

			run.BeginCase("PlanFileSave: a file nothing is written into gets no required keys");
			PendingItem queued;
			queued.targetPath = file.path;
			queued.dllPath = FOLDER + std::string("Saver.dll");
			queued.edits.push_back(MakeRowEdit(FindRow(run, saver, "Theme"), "light"));
			SettingsPageInput input = MakeInput("Saver", saver, { file });
			input.queuedItems.push_back(queued);
			settings = BuildSettingsPage(input).settings;
			SetValue(run, settings, "Theme", "dark");
			FileSaveContext context = MakeContext("Saver.dll");
			context.queuedItem = &queued;
			plan = PlanFileSave(settings, saver, file, context);
			CHECK_EQUAL(run, plan.kind, FileSaveKind::Nothing);
			CHECK(run, plan.newBytes.empty());
			CheckRow(run, plan, settings, "Theme", RowSaveResult::Saved, "");
		}

		/**
		 * A value the file holds already is not written, by the row's own rules, and the queue's
		 * item for the file gets the edits so its merge drops a queued value of the same key
		 * rather than let the close write it back.
		 */
		void TestHeldValuesAndQueuedItem(TestRun& run)
		{
			Declaration const declaration = ParseText(run, SAVER_DECLARATION, "Saver.dll");
			SettingsFileFacts const file = MakePresentFile("SaverSettings.ini", SAVER_FILE);
			std::string const dllPath = FOLDER + std::string("Saver.dll");

			// The queue holds Enabled=false and Theme=light for the file, which an earlier Accept
			// queued while it was missing and the player has put in place since
			PendingItem queued;
			queued.targetPath = file.path;
			queued.dllPath = dllPath;
			queued.source = CreationSource::Declaration;
			queued.edits.push_back(MakeRowEdit(FindRow(run, declaration, "Enabled"), "false"));
			queued.edits.push_back(MakeRowEdit(FindRow(run, declaration, "Theme"), "light"));
			SettingsPageInput input = MakeInput("Saver", declaration, { file });
			input.queuedItems.push_back(queued);

			run.BeginCase("PlanFileSave: back to the file's 1 from the queue's false writes nothing");
			std::vector<PageSetting> settings = BuildSettingsPage(input).settings;
			CHECK_EQUAL(run, settings[IndexOf(settings, "Enabled")].value, "false");
			SetValue(run, settings, "Enabled", "true");
			FileSaveContext context = MakeContext("Saver.dll");
			context.queuedItem = &queued;
			FileSavePlan plan = PlanFileSave(settings, declaration, file, context);
			CHECK_EQUAL(run, plan.kind, FileSaveKind::Nothing);
			CheckRow(run, plan, settings, "Enabled", RowSaveResult::Saved, "");

			// The item still comes, so the merge drops the queued false as held
			CHECK_EQUAL(run, plan.item.targetPath, file.path);
			CHECK_EQUAL(run, plan.item.source, CreationSource::Declaration);
			CheckEdits(run, plan.item.edits, { Edit("Main", "Enabled", "true") });

			PendingWrites queue;
			RowFileState state(declaration, dllPath);
			state.SetFile(file);
			CHECK(run, queue.Add(queued, state));
			CHECK(run, queue.Add(plan.item, state));
			if (CHECK_EQUAL(run, queue.GetItems().size(), 1u))
			{
				CheckEdits(run, queue.GetItems()[0].edits, { Edit("Main", "Theme", "light") });
			}

			run.BeginCase("PlanFileSave: a write now merged after it keeps the queue's other key");
			settings = BuildSettingsPage(input).settings;
			SetValue(run, settings, "Scale", "2.00");
			plan = PlanFileSave(settings, declaration, file, context);
			CHECK_EQUAL(run, plan.kind, FileSaveKind::WriteNow);
			CheckEdits(run, plan.item.edits, { Edit("Main", "Scale", "2.00") });

			// After the write the file holds Scale=2.00: the merge drops that edit as held and
			// keeps both queued ones, which the file does not hold
			PendingWrites written;
			CHECK(run, written.Add(queued, state));
			state.SetFile(MakePresentFile("SaverSettings.ini", plan.newBytes));
			CHECK(run, written.Add(plan.item, state));
			if (CHECK_EQUAL(run, written.GetItems().size(), 1u))
			{
				CheckEdits(run, written.GetItems()[0].edits, { Edit("Main", "Enabled", "false"), Edit("Main", "Theme", "light") });
			}

			run.BeginCase("PlanFileSave: a number the file spells with fewer places is held by value");
			SettingsFileFacts const shorter = MakePresentFile("SaverSettings.ini", "[Main]\nScale=1.5\nVersion=1\nSecret=false\n");
			PendingItem queuedScale;
			queuedScale.targetPath = shorter.path;
			queuedScale.dllPath = dllPath;
			queuedScale.edits.push_back(MakeRowEdit(FindRow(run, declaration, "Scale"), "2.00"));
			SettingsPageInput scaleInput = MakeInput("Saver", declaration, { shorter });
			scaleInput.queuedItems.push_back(queuedScale);
			settings = BuildSettingsPage(scaleInput).settings;
			SetValue(run, settings, "Scale", "1.50");
			FileSaveContext scaleContext = MakeContext("Saver.dll");
			scaleContext.queuedItem = &queuedScale;
			plan = PlanFileSave(settings, declaration, shorter, scaleContext);
			CHECK_EQUAL(run, plan.kind, FileSaveKind::Nothing);
			CheckEdits(run, plan.item.edits, { Edit("Main", "Scale", "1.50") });
		}

		/** AddKey=no: a missing key is refused on its row, the rest of the file saved. */
		void TestAddKeyNo(TestRun& run)
		{
			Declaration const declaration = ParseText(run, SAVER_DECLARATION, "Saver.dll");

			run.BeginCase("PlanFileSave: AddKey=no refuses a key the file lacks, other rows written");
			SettingsFileFacts const file = MakePresentFile("SaverSettings.ini", "[Main]\nTheme=dark\nVersion=1\nSecret=false\n");
			std::vector<PageSetting> settings = BuildSaverPage(declaration, file);
			size_t const fixed = IndexOf(settings, "Fixed");
			std::string const pageReason = settings[fixed].readOnlyReason;
			CHECK_EQUAL(run, pageReason, "SaverSettings.ini has no Fixed, and Saver does not want it added, so Mod Options leaves it alone.");

			// The save's own guard, should a row reach it without the page's reason, in the
			// page's words, so a row refused at Accept reads as the page would have shown it
			settings[fixed].readOnlyReason.clear();
			settings[fixed].value = "false";
			SetValue(run, settings, "Theme", "light");
			FileSavePlan plan = PlanFileSave(settings, declaration, file, MakeContext("Saver.dll"));
			CHECK_EQUAL(run, plan.kind, FileSaveKind::WriteNow);
			CHECK_EQUAL(run, plan.newBytes, "[Main]\nTheme=light\nVersion=1\nSecret=false\n");
			CheckRow(run, plan, settings, "Fixed", RowSaveResult::Refused, "SaverSettings.ini has no Fixed, and Saver does not want it added, so Mod Options leaves it alone.");
			CheckRow(run, plan, settings, "Fixed", RowSaveResult::Refused, pageReason);
			CheckRow(run, plan, settings, "Theme", RowSaveResult::Saved, "");

			run.BeginCase("PlanFileSave: AddKey=no refuses a key sc4pac's copy lost since the opening");
			std::vector<PageSetting> fromCopy = BuildSaverPage(declaration, MakeMissingWithCopy("SaverSettings.ini", "[Main]\nFixed=true\n"));
			CHECK(run, fromCopy[IndexOf(fromCopy, "Fixed")].readOnlyReason.empty());
			SetValue(run, fromCopy, "Fixed", "false");
			FileSaveContext context = MakeContext("Saver.dll");
			context.wasPresentWhenOpened = false;
			plan = PlanFileSave(fromCopy, declaration, MakeMissingWithCopy("SaverSettings.ini", "[Main]\nTheme=dark\n"), context);
			CHECK_EQUAL(run, plan.kind, FileSaveKind::Nothing);
			CheckRow(run, plan, fromCopy, "Fixed", RowSaveResult::Refused, "SaverSettings_sc4pacnew.ini has no Fixed, and Saver does not want it added, so Mod Options leaves it alone.");

			// The page says the same of a copy that lacks the key when the window opens
			std::vector<PageSetting> const lacking = BuildSaverPage(declaration, MakeMissingWithCopy("SaverSettings.ini", "[Main]\nTheme=dark\n"));
			size_t const lackingFixed = IndexOf(lacking, "Fixed");
			if (CHECK(run, lackingFixed < lacking.size()))
			{
				CHECK_EQUAL(run, lacking[lackingFixed].readOnlyReason, FindRowSave(run, plan, fromCopy, "Fixed").reason);
			}

			// A loader ini whose sc4pac copy loads but cannot be used, a byte order mark before
			// its [Admin], under CreateFile=Declaration: the page reads its values from the copy,
			// but the file is made from the declaration, whose created keys leave Fixed out
			// whatever the copy holds. So the page says of Fixed what the save does, rather than
			// leaving the row editable or naming a copy the file is not made from.
			Declaration const loader = ParseText(run, LOADER_SAVER_DECLARATION, "Saver.dll");
			std::vector<std::pair<char const*, std::string_view>> const markedCopies = {
				{ "holding the key", "\xEF\xBB\xBF[Admin]\nEnabled=true\n[Main]\nLimit=15\nFixed=true\n" },
				{ "lacking the key", "\xEF\xBB\xBF[Admin]\nEnabled=true\n[Main]\nLimit=15\n" },
			};

			for (auto const& [name, copyBytes] : markedCopies)
			{
				run.BeginCase(std::string("PlanFileSave: AddKey=no in a file made from the declaration beside an unusable copy ") + name);
				SettingsFileFacts const marked = AsLoaderIni(MakeMissingWithCopy("Saver.ini", copyBytes));
				std::vector<PageSetting> markedSettings = BuildSaverPage(loader, marked);
				size_t const markedFixed = IndexOf(markedSettings, "Fixed");
				if (!CHECK(run, markedFixed < markedSettings.size()))
				{
					continue;
				}

				std::string const markedReason = markedSettings[markedFixed].readOnlyReason;
				CHECK_EQUAL(run, markedReason, "Saver.ini is created without Fixed, and Saver does not want it added, so Mod Options leaves it alone.");

				// The save's own guard, as above, refuses the row in the page's words
				markedSettings[markedFixed].readOnlyReason.clear();
				markedSettings[markedFixed].value = "false";
				SetValue(run, markedSettings, "Limit", "30");
				FileSaveContext markedContext = MakeContext("Saver.dll");
				markedContext.wasPresentWhenOpened = false;
				FileSavePlan const markedPlan = PlanFileSave(markedSettings, loader, marked, markedContext);
				CHECK_EQUAL(run, markedPlan.kind, FileSaveKind::Queue);
				CHECK_EQUAL(run, markedPlan.item.source, CreationSource::Declaration);
				CheckRow(run, markedPlan, markedSettings, "Fixed", RowSaveResult::Refused, markedReason);
				CheckEdits(run, markedPlan.item.edits, { Edit("Main", "Limit", "30") });
			}

			// The same file made from the declaration is judged by the declaration alone: the
			// unusable copy's own lines (a section twice, a key a row gives way to) are not in
			// the file the save writes into, so the page leaves those rows editable, as the save
			// writes them, rather than read-only for a quirk the file never has
			struct UnusableCopyLinesCase
			{
				char const* name = "";
				std::string_view copyBytes;
				char const* settingId = "";
				char const* newValue = "";
			};

			UnusableCopyLinesCase const unusableCopyLines[] = {
				{ .name = "[Main] twice", .copyBytes = "\xEF\xBB\xBF[Admin]\nEnabled=true\n[Main]\nLimit=15\n[Main]\nLimit=20\n", .settingId = "Limit", .newValue = "30" },
				{ .name = "a key the row gives way to", .copyBytes = "\xEF\xBB\xBF[Admin]\nEnabled=true\n[Main]\nLimit=15\nOldRate=3\n", .settingId = "Rate", .newValue = "7" },
			};

			for (UnusableCopyLinesCase const& lines : unusableCopyLines)
			{
				run.BeginCase(std::string("PlanFileSave: a file made from the declaration beside an unusable copy with ") + lines.name + ", page and save agree");
				SettingsFileFacts const marked = AsLoaderIni(MakeMissingWithCopy("Saver.ini", lines.copyBytes));
				std::vector<PageSetting> markedSettings = BuildSaverPage(loader, marked);
				size_t const index = IndexOf(markedSettings, lines.settingId);
				if (!CHECK(run, index < markedSettings.size()))
				{
					continue;
				}

				CHECK_EQUAL(run, markedSettings[index].readOnlyReason, "");
				markedSettings[index].value = lines.newValue;
				FileSaveContext markedContext = MakeContext("Saver.dll");
				markedContext.wasPresentWhenOpened = false;
				FileSavePlan const markedPlan = PlanFileSave(markedSettings, loader, marked, markedContext);
				CHECK_EQUAL(run, markedPlan.kind, FileSaveKind::Queue);
				CHECK_EQUAL(run, markedPlan.item.source, CreationSource::Declaration);
				CheckRow(run, markedPlan, markedSettings, lines.settingId, RowSaveResult::Saved, "");
				CheckEdits(run, markedPlan.item.edits, { Edit("Main", lines.settingId, lines.newValue) });
			}

			// A usable copy that holds Fixed makes the file, so the row is saved from it, but
			// the created keys kept as the close's fallback leave Fixed out. That is what tells
			// the flush the mod does not want the key added should it make the file from them
			// (QueueStore.cpp, CanAddEditKey): the edit is the only list naming it.
			run.BeginCase("PlanFileSave: AddKey=no saved from a copy holding its key, left out of the fallback's keys");
			SettingsFileFacts const holding = AsLoaderIni(MakeMissingWithCopy("Saver.ini", "[Admin]\nEnabled=true\n[Main]\nLimit=15\nFixed=true\n"));
			std::vector<PageSetting> holdingSettings = BuildSaverPage(loader, holding);
			size_t const holdingFixed = IndexOf(holdingSettings, "Fixed");
			if (CHECK(run, holdingFixed < holdingSettings.size()))
			{
				CHECK_EQUAL(run, holdingSettings[holdingFixed].readOnlyReason, "");
				holdingSettings[holdingFixed].value = "false";
				FileSaveContext holdingContext = MakeContext("Saver.dll");
				holdingContext.wasPresentWhenOpened = false;
				FileSavePlan const holdingPlan = PlanFileSave(holdingSettings, loader, holding, holdingContext);
				CHECK_EQUAL(run, holdingPlan.kind, FileSaveKind::Queue);
				CHECK_EQUAL(run, holdingPlan.item.source, CreationSource::Pacnew);
				CheckEdits(run, holdingPlan.item.edits, { Edit("Main", "Fixed", "false") });
				CheckEdits(run, holdingPlan.item.createdKeys, { Edit("Main", "Limit", "15"), Edit("Main", "Rate", "5") });
				CHECK(run, holdingPlan.item.requiredKeys.empty());
			}
		}

		/** A key someone else changed meanwhile is left as they wrote it (6.2 rule 9). */
		void TestChangedMeanwhile(TestRun& run)
		{
			Declaration const declaration = ParseText(run, SAVER_DECLARATION, "Saver.dll");
			SettingsFileFacts const opened = MakePresentFile("SaverSettings.ini", "[Main]\nTheme=dark\nLimit=15\nSpeed=5 ; fast\nVersion=1\nSecret=false\n");

			run.BeginCase("PlanFileSave: a value changed meanwhile is left, the other row written");
			std::vector<PageSetting> settings = BuildSaverPage(declaration, opened);
			SetValue(run, settings, "Limit", "30");
			SetValue(run, settings, "Theme", "light");
			SettingsFileFacts now = MakePresentFile("SaverSettings.ini", "[Main]\nTheme=dark\nLimit=20\nSpeed=5 ; fast\nVersion=1\nSecret=false\n");
			FileSavePlan plan = PlanFileSave(settings, declaration, now, MakeContext("Saver.dll"));
			CHECK_EQUAL(run, plan.kind, FileSaveKind::WriteNow);
			CHECK_EQUAL(run, plan.readBytes, now.bytes);
			CHECK_EQUAL(run, plan.newBytes, "[Main]\nTheme=light\nLimit=20\nSpeed=5 ; fast\nVersion=1\nSecret=false\n");
			CheckRow(run, plan, settings, "Limit", RowSaveResult::ChangedMeanwhile, "20");
			CheckRow(run, plan, settings, "Theme", RowSaveResult::Saved, "");

			run.BeginCase("PlanFileSave: a key removed meanwhile says so with an empty value");
			now = MakePresentFile("SaverSettings.ini", "[Main]\nTheme=dark\nSpeed=5 ; fast\nVersion=1\nSecret=false\n");
			plan = PlanFileSave(settings, declaration, now, MakeContext("Saver.dll"));
			CheckRow(run, plan, settings, "Limit", RowSaveResult::ChangedMeanwhile, "");
			CHECK_EQUAL(run, plan.newBytes, "[Main]\nTheme=light\nSpeed=5 ; fast\nVersion=1\nSecret=false\n");

			// Limit is neither Required nor Hidden, so its key stays gone
			CHECK(run, !FindRowSave(run, plan, settings, "Limit").isDefaultPutBack);
			CHECK(run, !FindRowSave(run, plan, settings, "Theme").isDefaultPutBack);

			run.BeginCase("PlanFileSave: a key added meanwhile is someone else's too");
			settings = BuildSaverPage(declaration, opened);
			SetValue(run, settings, "Caption", "Bye");
			now = MakePresentFile("SaverSettings.ini", "[Main]\nTheme=dark\nLimit=15\nSpeed=5 ; fast\nVersion=1\nSecret=false\nCaption=Hi\n");
			plan = PlanFileSave(settings, declaration, now, MakeContext("Saver.dll"));
			CHECK_EQUAL(run, plan.kind, FileSaveKind::Nothing);
			CheckRow(run, plan, settings, "Caption", RowSaveResult::ChangedMeanwhile, "Hi");

			run.BeginCase("PlanFileSave: a comment changed after a kept value is no change of the key");
			settings = BuildSaverPage(declaration, opened);
			SetValue(run, settings, "Speed", "7");
			now = MakePresentFile("SaverSettings.ini", "[Main]\nTheme=dark\nLimit=15\nSpeed=5 ; slow\nVersion=1\nSecret=false\n");
			plan = PlanFileSave(settings, declaration, now, MakeContext("Saver.dll"));
			CheckRow(run, plan, settings, "Speed", RowSaveResult::Saved, "");
			CHECK_EQUAL(run, plan.newBytes, "[Main]\nTheme=dark\nLimit=15\nSpeed=7 ; slow\nVersion=1\nSecret=false\n");

			run.BeginCase("PlanFileSave: the same value spelled another way meanwhile still counts as changed");
			settings = BuildSaverPage(declaration, MakePresentFile("SaverSettings.ini", "[Main]\nEnabled=true\nVersion=1\nSecret=false\n"));
			SetValue(run, settings, "Enabled", "false");
			now = MakePresentFile("SaverSettings.ini", "[Main]\nEnabled=1\nVersion=1\nSecret=false\n");
			plan = PlanFileSave(settings, declaration, now, MakeContext("Saver.dll"));
			CHECK_EQUAL(run, plan.kind, FileSaveKind::Nothing);
			CheckRow(run, plan, settings, "Enabled", RowSaveResult::ChangedMeanwhile, "1");
		}

		/**
		 * A Required key someone else removed meanwhile is put back at its Default when the file
		 * is written anyway (6.2 rule 8), and the row says so, as the notice must not claim it
		 * was left as the other program left it.
		 */
		void TestDefaultPutBack(TestRun& run)
		{
			Declaration const declaration = ParseText(run, AUTO_SAVE_DECLARATION, "SC4AutoSave.dll");
			SettingsFileFacts const opened = AsLoaderIni(MakePresentFile("SC4AutoSave.ini", "[AutoSave]\nIntervalInMinutes=30\nFastSave=true\nIgnoreTimePaused=true\nLogSaveEvents=true\n"));
			SettingsFileFacts const removed = AsLoaderIni(MakePresentFile("SC4AutoSave.ini", "[AutoSave]\nFastSave=true\nIgnoreTimePaused=true\nLogSaveEvents=true\n"));

			run.BeginCase("PlanFileSave: a Required key removed meanwhile comes back at its Default with another row's write");
			std::vector<PageSetting> settings = BuildAutoSavePage(declaration, opened, true);
			SetValue(run, settings, "IntervalInMinutes", "45");
			SetValue(run, settings, "FastSave", "false");
			FileSavePlan plan = PlanFileSave(settings, declaration, removed, MakeContext("SC4AutoSave.dll"));
			CHECK_EQUAL(run, plan.kind, FileSaveKind::WriteNow);
			CHECK_EQUAL(run, plan.newBytes, "[AutoSave]\nFastSave=false\nIgnoreTimePaused=true\nLogSaveEvents=true\nIntervalInMinutes=15\n");
			CheckRow(run, plan, settings, "IntervalInMinutes", RowSaveResult::ChangedMeanwhile, "");
			CHECK(run, FindRowSave(run, plan, settings, "IntervalInMinutes").isDefaultPutBack);
			CheckRow(run, plan, settings, "FastSave", RowSaveResult::Saved, "");
			CHECK(run, !FindRowSave(run, plan, settings, "FastSave").isDefaultPutBack);

			run.BeginCase("PlanFileSave: a Required key removed meanwhile stays gone when nothing else is written");
			settings = BuildAutoSavePage(declaration, opened, true);
			SetValue(run, settings, "IntervalInMinutes", "45");
			plan = PlanFileSave(settings, declaration, removed, MakeContext("SC4AutoSave.dll"));
			CHECK_EQUAL(run, plan.kind, FileSaveKind::Nothing);
			CheckRow(run, plan, settings, "IntervalInMinutes", RowSaveResult::ChangedMeanwhile, "");
			CHECK(run, !FindRowSave(run, plan, settings, "IntervalInMinutes").isDefaultPutBack);

			run.BeginCase("PlanFileSave: a Required key changed meanwhile, not removed, is not put back");
			settings = BuildAutoSavePage(declaration, opened, true);
			SetValue(run, settings, "IntervalInMinutes", "45");
			SetValue(run, settings, "FastSave", "false");
			SettingsFileFacts const changed = AsLoaderIni(MakePresentFile("SC4AutoSave.ini", "[AutoSave]\nIntervalInMinutes=20\nFastSave=true\nIgnoreTimePaused=true\nLogSaveEvents=true\n"));
			plan = PlanFileSave(settings, declaration, changed, MakeContext("SC4AutoSave.dll"));
			CheckRow(run, plan, settings, "IntervalInMinutes", RowSaveResult::ChangedMeanwhile, "20");
			CHECK(run, !FindRowSave(run, plan, settings, "IntervalInMinutes").isDefaultPutBack);

			run.BeginCase("PlanFileSave: a queued file puts a removed Required key back at the close the same way");
			FileSaveContext notRunning = MakeContext("SC4AutoSave.dll");
			notRunning.isDllRunning = false;
			settings = BuildAutoSavePage(declaration, opened, false);
			SetValue(run, settings, "IntervalInMinutes", "45");
			SetValue(run, settings, "FastSave", "false");
			plan = PlanFileSave(settings, declaration, removed, notRunning);
			CHECK_EQUAL(run, plan.kind, FileSaveKind::Queue);
			CheckEdits(run, plan.item.edits, { Edit("AutoSave", "FastSave", "false") });
			CHECK(run, FindRowSave(run, plan, settings, "IntervalInMinutes").isDefaultPutBack);

			run.BeginCase("PlanFileSave: a file refused whole puts nothing back");
			settings = BuildAutoSavePage(declaration, opened, true);
			SetValue(run, settings, "IntervalInMinutes", "45");

			// A value the checkbox cannot read back fails the whole file after the key is added
			SetValue(run, settings, "FastSave", "maybe");
			plan = PlanFileSave(settings, declaration, removed, MakeContext("SC4AutoSave.dll"));
			CHECK_EQUAL(run, plan.kind, FileSaveKind::Refused);
			CheckRow(run, plan, settings, "IntervalInMinutes", RowSaveResult::ChangedMeanwhile, "");
			CHECK(run, !FindRowSave(run, plan, settings, "IntervalInMinutes").isDefaultPutBack);
		}

		/** The editor's refusals fail their rows; a change that would not read back fails the file (6.2 rules 5, 6 and 9). */
		void TestRefusals(TestRun& run)
		{
			Declaration const declaration = ParseText(run, SAVER_DECLARATION, "Saver.dll");
			SettingsFileFacts const file = MakePresentFile("SaverSettings.ini", "[Main]\nTheme=dark\nLimit=15\nTag=none\nVersion=1\nSecret=false\n");

			run.BeginCase("PlanFileSave: a section twice now refuses the rows in it");
			std::vector<PageSetting> settings = BuildSaverPage(declaration, file);
			SetValue(run, settings, "Theme", "light");
			SettingsFileFacts now = MakePresentFile("SaverSettings.ini", "[Main]\nTheme=dark\nLimit=15\nTag=none\nVersion=1\nSecret=false\n[Main]\nLimit=3\n");
			FileSavePlan plan = PlanFileSave(settings, declaration, now, MakeContext("Saver.dll"));
			CHECK_EQUAL(run, plan.kind, FileSaveKind::Nothing);
			CheckRow(run, plan, settings, "Theme", RowSaveResult::Refused, "SaverSettings.ini has [Main] more than once, and mods disagree on which counts, so Mod Options leaves it alone.");

			run.BeginCase("PlanFileSave: a key twice now refuses its row alone");
			SetValue(run, settings, "Limit", "30");
			now = MakePresentFile("SaverSettings.ini", "[Main]\nTheme=dark\nTheme=light\nLimit=15\nTag=none\nVersion=1\nSecret=false\n");
			plan = PlanFileSave(settings, declaration, now, MakeContext("Saver.dll"));
			CHECK_EQUAL(run, plan.kind, FileSaveKind::WriteNow);
			CheckRow(run, plan, settings, "Theme", RowSaveResult::Refused, "SaverSettings.ini has Theme more than once in [Main], and mods disagree on which counts, so Mod Options leaves it alone.");
			CheckRow(run, plan, settings, "Limit", RowSaveResult::Saved, "");
			CHECK_EQUAL(run, plan.newBytes, "[Main]\nTheme=dark\nTheme=light\nLimit=30\nTag=none\nVersion=1\nSecret=false\n");

			run.BeginCase("PlanFileSave: a value the editor cannot write is refused on its row");
			settings = BuildSaverPage(declaration, file);
			SetValue(run, settings, "Tag", "a;b");
			plan = PlanFileSave(settings, declaration, file, MakeContext("Saver.dll"));
			CHECK_EQUAL(run, plan.kind, FileSaveKind::Nothing);
			CheckRow(run, plan, settings, "Tag", RowSaveResult::Refused, "This value cannot be written to an ini as it is.");

			run.BeginCase("PlanFileSave: a value that would not read back refuses the whole file");
			settings = BuildSaverPage(declaration, file);
			SetValue(run, settings, "Limit", "500");
			SetValue(run, settings, "Theme", "light");
			plan = PlanFileSave(settings, declaration, file, MakeContext("Saver.dll"));
			CHECK_EQUAL(run, plan.kind, FileSaveKind::Refused);
			CHECK_EQUAL(run, plan.refusal, "The change did not read back as intended, so SaverSettings.ini was left as it was.");
			CHECK(run, plan.newBytes.empty());
			CHECK(run, plan.readBytes.empty());
			CheckRow(run, plan, settings, "Limit", RowSaveResult::Refused, plan.refusal);
			CheckRow(run, plan, settings, "Theme", RowSaveResult::Refused, plan.refusal);

			run.BeginCase("PlanFileSave: a row refused on its own keeps its reason when the file is refused");
			SetValue(run, settings, "Tag", "a;b");
			plan = PlanFileSave(settings, declaration, file, MakeContext("Saver.dll"));
			CHECK_EQUAL(run, plan.kind, FileSaveKind::Refused);
			CheckRow(run, plan, settings, "Tag", RowSaveResult::Refused, "This value cannot be written to an ini as it is.");
		}

		/** A file that cannot be read or written now is refused whole, with the page's words (6.2 rule 1). */
		void TestFileRefusals(TestRun& run)
		{
			Declaration const declaration = ParseText(run, SAVER_DECLARATION, "Saver.dll");
			SettingsFileFacts const opened = MakePresentFile("SaverSettings.ini", SAVER_FILE);
			std::vector<PageSetting> settings = BuildSaverPage(declaration, opened);
			SetValue(run, settings, "Theme", "light");

			// Each file as read at Accept, and the sentence every changed row then fails with
			struct RefusedFile
			{
				char const* name = "";
				SettingsFileFacts file;
				char const* refusal = "";
			};

			std::vector<RefusedFile> cases;
			{
				SettingsFileFacts inUse = opened;
				inUse.isRead = false;
				inUse.bytes.clear();
				// The registry's words hold no brackets (SettingsFileFacts::readProblem)
				inUse.readProblem = "the file is in use, error 32";
				cases.push_back({ "in use", inUse, "SaverSettings.ini cannot be read: the file is in use, error 32." });

				SettingsFileFacts unknown = inUse;
				unknown.readProblem.clear();
				cases.push_back({ "not read without words", unknown, "SaverSettings.ini cannot be read." });

				SettingsFileFacts denied = inUse;
				denied.isAccessDenied = true;
				cases.push_back({ "access denied", denied, "SaverSettings.ini cannot be written: access denied." });

				SettingsFileFacts large = opened;
				large.bytes = std::string(MAXIMUM_INI_BYTES + 1, 'a');
				cases.push_back({ "over 1 MiB", large, "SaverSettings.ini is over 1 MiB." });

				// A UTF-16 byte order mark is enough for the editor to refuse the bytes
				SettingsFileFacts wide = opened;
				wide.bytes = std::string("\xFF\xFE", 2);
				cases.push_back({ "UTF-16", wide, "SaverSettings.ini is saved as UTF-16, which SC4 Options API does not edit." });

				SettingsFileFacts readOnly = opened;
				readOnly.isReadOnlyAttribute = true;
				cases.push_back({ "read-only attribute", readOnly, "SaverSettings.ini is read-only." });
			}

			for (RefusedFile const& refused : cases)
			{
				run.BeginCase(std::string("PlanFileSave: a file refused now, ") + refused.name);
				FileSavePlan const plan = PlanFileSave(settings, declaration, refused.file, MakeContext("Saver.dll"));
				CHECK_EQUAL(run, plan.kind, FileSaveKind::Refused);
				CHECK_EQUAL(run, plan.refusal, refused.refusal);
				CheckRow(run, plan, settings, "Theme", RowSaveResult::Refused, refused.refusal);
				CHECK(run, plan.newBytes.empty());
			}
		}

		/** The loader ini of a DLL that does not run is queued for the close (6.3). */
		void TestQueueForLoaderIni(TestRun& run)
		{
			Declaration const declaration = ParseText(run, AUTO_SAVE_DECLARATION, "SC4AutoSave.dll");
			SettingsFileFacts const file = AsLoaderIni(MakePresentFile("SC4AutoSave.ini", AUTO_SAVE_FILE));
			FileSaveContext context = MakeContext("SC4AutoSave.dll");
			context.isDllRunning = false;

			run.BeginCase("PlanFileSave: a DLL that does not run gets its loader ini queued");
			std::vector<PageSetting> settings = BuildAutoSavePage(declaration, file, false);
			SetValue(run, settings, "IntervalInMinutes", "30");
			FileSavePlan plan = PlanFileSave(settings, declaration, file, context);
			CHECK_EQUAL(run, plan.kind, FileSaveKind::Queue);
			CHECK(run, plan.newBytes.empty());
			CHECK(run, !plan.isCreation);
			CHECK_EQUAL(run, plan.item.targetPath, file.path);
			CHECK_EQUAL(run, plan.item.dllPath, context.dllPath);
			CHECK_EQUAL(run, plan.item.source, CreationSource::None);
			CHECK(run, plan.item.createdKeys.empty());
			CHECK(run, !plan.item.isCreationRequested);
			CheckEdits(run, plan.item.requiredKeys, { Edit("AutoSave", "IntervalInMinutes", "15"), Edit("AutoSave", "FastSave", "true"), Edit("AutoSave", "IgnoreTimePaused", "true"), Edit("AutoSave", "LogSaveEvents", "true") });
			CheckEdits(run, plan.item.edits, { Edit("AutoSave", "IntervalInMinutes", "30") });
			if (CHECK_EQUAL(run, plan.item.edits.size(), 1u))
			{
				CHECK_EQUAL(run, plan.item.edits[0].match, NameMatch::WithCase);
				CHECK_EQUAL(run, plan.item.edits[0].comments, CommentsAfterValues::Drop);
			}

			CheckRow(run, plan, settings, "IntervalInMinutes", RowSaveResult::Saved, "");

			run.BeginCase("PlanFileSave: a queued file still checks a key changed meanwhile");
			SettingsFileFacts const now = AsLoaderIni(MakePresentFile("SC4AutoSave.ini", "[AutoSave]\nIntervalInMinutes=45\nFastSave=true\nIgnoreTimePaused=true\nLogSaveEvents=true\n"));
			plan = PlanFileSave(settings, declaration, now, context);
			CHECK_EQUAL(run, plan.kind, FileSaveKind::Nothing);
			CheckRow(run, plan, settings, "IntervalInMinutes", RowSaveResult::ChangedMeanwhile, "45");

			run.BeginCase("PlanFileSave: a queued file the editor would refuse a row of says so at Accept");
			SettingsFileFacts const twice = AsLoaderIni(MakePresentFile("SC4AutoSave.ini", "[AutoSave]\nIntervalInMinutes=15\nIntervalInMinutes=15\n"));
			std::vector<PageSetting> twicePage = BuildAutoSavePage(declaration, twice, false);
			size_t const interval = IndexOf(twicePage, "IntervalInMinutes");
			twicePage[interval].readOnlyReason.clear();
			twicePage[interval].value = "30";
			plan = PlanFileSave(twicePage, declaration, twice, context);
			CHECK_EQUAL(run, plan.kind, FileSaveKind::Nothing);
			CheckRow(run, plan, twicePage, "IntervalInMinutes", RowSaveResult::Refused, "SC4AutoSave.ini has IntervalInMinutes more than once in [AutoSave], and mods disagree on which counts, so Mod Options leaves it alone.");
		}

		/** A missing file made from sc4pac's copy (6.3). */
		void TestCreationFromCopy(TestRun& run)
		{
			Declaration const autoSave = ParseText(run, AUTO_SAVE_DECLARATION, "SC4AutoSave.dll");
			Declaration const saver = ParseText(run, SAVER_DECLARATION, "Saver.dll");
			SettingsFileFacts const file = AsLoaderIni(MakeMissingWithCopy("SC4AutoSave.ini", "[AutoSave]\nIntervalInMinutes=20\nFastSave=0\n"));
			FileSaveContext context = MakeContext("SC4AutoSave.dll");
			context.wasPresentWhenOpened = false;

			run.BeginCase("PlanFileSave: a creation from the copy keeps the declaration's keys as its fallback");
			std::vector<PageSetting> settings = BuildAutoSavePage(autoSave, file, true);
			SetValue(run, settings, "FastSave", "true");
			FileSavePlan plan = PlanFileSave(settings, autoSave, file, context);
			CHECK_EQUAL(run, plan.kind, FileSaveKind::Queue);
			CHECK(run, plan.isCreation);
			CHECK_EQUAL(run, plan.item.targetPath, file.path);
			CHECK_EQUAL(run, plan.item.source, CreationSource::Pacnew);
			CHECK(run, !plan.item.isCreationRequested);
			CheckEdits(run, plan.item.createdKeys, { Edit("AutoSave", "IntervalInMinutes", "20"), Edit("AutoSave", "FastSave", "false"), Edit("AutoSave", "IgnoreTimePaused", "true") });
			CHECK_EQUAL(run, plan.item.requiredKeys.size(), 4u);
			CheckEdits(run, plan.item.edits, { Edit("AutoSave", "FastSave", "true") });
			CheckRow(run, plan, settings, "FastSave", RowSaveResult::Saved, "");

			run.BeginCase("PlanFileSave: the host row ticked alone asks for the file");
			settings = BuildAutoSavePage(autoSave, file, true);
			size_t const createFile = IndexOfCreateFile(settings);
			if (CHECK(run, createFile < settings.size()))
			{
				settings[createFile].value = settings[createFile].onWord;
				plan = PlanFileSave(settings, autoSave, file, context);
				CHECK_EQUAL(run, plan.kind, FileSaveKind::Queue);
				CHECK(run, plan.item.isCreationRequested);
				CHECK(run, plan.item.edits.empty());
				CHECK_EQUAL(run, plan.item.createdKeys.size(), 3u);
				if (CHECK_EQUAL(run, plan.rows.size(), 1u))
				{
					CHECK_EQUAL(run, plan.rows[0].setting, createFile);
					CHECK_EQUAL(run, plan.rows[0].result, RowSaveResult::Saved);
				}
			}

			run.BeginCase("PlanFileSave: PacnewOnly makes it from the copy without created keys");
			Declaration pacnewOnly = autoSave;
			pacnewOnly.createFile = CreateFileRule::PacnewOnly;
			settings = BuildAutoSavePage(pacnewOnly, file, true);
			SetValue(run, settings, "IntervalInMinutes", "30");
			plan = PlanFileSave(settings, pacnewOnly, file, context);
			CHECK_EQUAL(run, plan.kind, FileSaveKind::Queue);
			CHECK_EQUAL(run, plan.item.source, CreationSource::Pacnew);
			CHECK(run, plan.item.createdKeys.empty());
			CheckEdits(run, plan.item.edits, { Edit("AutoSave", "IntervalInMinutes", "30") });

			run.BeginCase("PlanFileSave: a copy that hides its [Admin] behind a mark is not used: the declaration makes the loader ini, with the copy's values");
			SettingsFileFacts const marked = AsLoaderIni(MakeMissingWithCopy("SC4AutoSave.ini", "\xEF\xBB\xBF[Admin]\nEnabled=true\n[AutoSave]\nIntervalInMinutes=20\n"));
			settings = BuildAutoSavePage(autoSave, marked, true);
			SetValue(run, settings, "IntervalInMinutes", "30");
			plan = PlanFileSave(settings, autoSave, marked, context);
			CHECK_EQUAL(run, plan.kind, FileSaveKind::Queue);
			CHECK_EQUAL(run, plan.item.source, CreationSource::Declaration);

			// The created keys hold what the page showed, the copy's values
			CheckEdits(run, plan.item.createdKeys, { Edit("AutoSave", "IntervalInMinutes", "20"), Edit("AutoSave", "FastSave", "true"), Edit("AutoSave", "IgnoreTimePaused", "true") });

			run.BeginCase("PlanFileSave: non-ASCII text goes into a copy holding UTF-8, not into one without");
			SettingsFileFacts const utf8Copy = MakeMissingWithCopy("SaverSettings.ini", std::string("[Main]\nCaption=") + GREETING + "\n");
			FileSaveContext saverContext = MakeContext("Saver.dll");
			saverContext.wasPresentWhenOpened = false;
			settings = BuildSaverPage(saver, utf8Copy);
			SetValue(run, settings, "Caption", CAFE);
			plan = PlanFileSave(settings, saver, utf8Copy, saverContext);
			CHECK_EQUAL(run, plan.kind, FileSaveKind::Queue);
			CheckEdits(run, plan.item.edits, { Edit("Main", "Caption", CAFE) });

			// Refused in terms of the creation, which names the copy, as the file is not there
			SettingsFileFacts const asciiCopy = MakeMissingWithCopy("SaverSettings.ini", "[Main]\nCaption=Hello\n");
			settings = BuildSaverPage(saver, asciiCopy);
			SetValue(run, settings, "Caption", CAFE);
			plan = PlanFileSave(settings, saver, asciiCopy, saverContext);
			CHECK_EQUAL(run, plan.kind, FileSaveKind::Nothing);
			CheckRow(run, plan, settings, "Caption", RowSaveResult::Refused, SAVER_COPY_ASCII_REFUSAL);

			run.BeginCase("PlanFileSave: a creation from the copy switched off takes the switch with its row and created keys");
			SettingsFileFacts const clean = AsLoaderIni(MakeMissingWithCopy("SC4AutoSave.ini", AUTO_SAVE_COPY_CLEAN));
			settings = BuildAutoSavePage(autoSave, clean, true);
			SetValue(run, settings, "IntervalInMinutes", "30");
			plan = PlanFileSave(settings, autoSave, clean, WithSwitch(context, false));
			CHECK_EQUAL(run, plan.kind, FileSaveKind::Queue);
			CHECK(run, plan.hasSwitch);
			CHECK_EQUAL(run, plan.switchRefusal, SwitchRefusal::None);
			CHECK(run, plan.switchRefusalFileName.empty());
			CHECK_EQUAL(run, plan.item.source, CreationSource::Pacnew);
			CheckEdits(run, plan.item.createdKeys, { Edit("AutoSave", "IntervalInMinutes", "20"), Edit("AutoSave", "FastSave", "true"), Edit("AutoSave", "IgnoreTimePaused", "true") });
			CheckEdits(run, plan.item.edits, { Edit("AutoSave", "IntervalInMinutes", "30"), Edit("Admin", "Enabled", "false") });

			// The flush applies the edits to the copy, and the game reads the file made as off
			IniDocument made;
			IniRefusal refusal = IniRefusal::None;
			if (CHECK(run, made.Load(AUTO_SAVE_COPY_CLEAN, refusal)))
			{
				RefusedWrites refused;
				CHECK(run, ApplyPendingEdits(made, plan.item, refused));
				CHECK(run, !IsEnabledForGame(made.Save()));
			}
		}

		/** A missing file made from the declaration, every created key at what the page showed (6.3). */
		void TestCreationFromDeclaration(TestRun& run)
		{
			Declaration const autoSave = ParseText(run, AUTO_SAVE_DECLARATION, "SC4AutoSave.dll");
			Declaration const saver = ParseText(run, SAVER_DECLARATION, "Saver.dll");
			SettingsFileFacts const file = AsLoaderIni(MakeMissingFile("SC4AutoSave.ini"));
			FileSaveContext context = MakeContext("SC4AutoSave.dll");
			context.wasPresentWhenOpened = false;

			run.BeginCase("PlanFileSave: SC4AutoSave's missing file is made from its declaration");
			std::vector<PageSetting> settings = BuildAutoSavePage(autoSave, file, true);
			SetValue(run, settings, "IntervalInMinutes", "30");
			FileSavePlan plan = PlanFileSave(settings, autoSave, file, context);
			CHECK_EQUAL(run, plan.kind, FileSaveKind::Queue);
			CHECK(run, plan.isCreation);
			CHECK_EQUAL(run, plan.item.source, CreationSource::Declaration);
			CheckEdits(run, plan.item.createdKeys, { Edit("AutoSave", "IntervalInMinutes", "15"), Edit("AutoSave", "FastSave", "true"), Edit("AutoSave", "IgnoreTimePaused", "true") });
			CheckEdits(run, plan.item.edits, { Edit("AutoSave", "IntervalInMinutes", "30") });
			CHECK_EQUAL(run, BuildCreatedFile(plan.item, FlushAction::CreateFromDeclaration), std::string(AUTO_SAVE_CREATED_START) + "IntervalInMinutes=30\nFastSave=true\nIgnoreTimePaused=true\nLogSaveEvents=true\n");

			run.BeginCase("PlanFileSave: created keys leave out Hidden rows, AddKey=no rows and other files");
			SettingsFileFacts const saverFile = MakeMissingFile("SaverSettings.ini");
			FileSaveContext saverContext = MakeContext("Saver.dll");
			saverContext.wasPresentWhenOpened = false;
			settings = BuildSaverPage(saver, saverFile);
			SetValue(run, settings, "Theme", "light");
			plan = PlanFileSave(settings, saver, saverFile, saverContext);
			CHECK_EQUAL(run, plan.kind, FileSaveKind::Queue);
			CheckEdits(run, plan.item.createdKeys, {
				Edit("Main", "Enabled", "true"),
				Edit("Main", "Theme", "dark"),
				Edit("Main", "Scale", "1.00"),
				Edit("Main", "Limit", "15"),
				Edit("Main", "Speed", "5"),
				Edit("Main", "Caption", "Hello"),
				Edit("Main", "Tag", "none"),
				Edit("Main", "Zones", "Residential"),
				Edit("Main", "Version", "1"),
			});
			CheckEdits(run, plan.item.requiredKeys, { Edit("Main", "Version", "1"), Edit("Main", "Secret", "false") });
			CheckEdits(run, plan.item.edits, { Edit("Main", "Theme", "light") });

			// Saver is no FileRequired mod, so its page has no host row and nothing is requested
			CHECK(run, !plan.item.isCreationRequested);

			run.BeginCase("PlanFileSave: a file made from the declaration takes plain ASCII only, said in terms of its creation");
			settings = BuildSaverPage(saver, saverFile);
			SetValue(run, settings, "Caption", GREETING);
			SetValue(run, settings, "Limit", "30");
			plan = PlanFileSave(settings, saver, saverFile, saverContext);
			CHECK_EQUAL(run, plan.kind, FileSaveKind::Queue);
			CheckRow(run, plan, settings, "Caption", RowSaveResult::Refused, SAVER_CREATED_ASCII_REFUSAL);
			CheckEdits(run, plan.item.edits, { Edit("Main", "Limit", "30") });

			run.BeginCase("PlanFileSave: AddKey=no in a file made from the declaration is a key it is created without");
			settings = BuildSaverPage(saver, saverFile);
			size_t const fixed = IndexOf(settings, "Fixed");
			if (CHECK(run, fixed < settings.size()))
			{
				// The save's own guard, should a row reach it without the page's reason, in the
				// page's words
				std::string const pageReason = settings[fixed].readOnlyReason;
				CHECK_EQUAL(run, pageReason, "SaverSettings.ini is created without Fixed, and Saver does not want it added, so Mod Options leaves it alone.");
				settings[fixed].readOnlyReason.clear();
				settings[fixed].value = "false";
				SetValue(run, settings, "Limit", "30");
				plan = PlanFileSave(settings, saver, saverFile, saverContext);
				CHECK_EQUAL(run, plan.kind, FileSaveKind::Queue);
				CheckRow(run, plan, settings, "Fixed", RowSaveResult::Refused, pageReason);
				CheckEdits(run, plan.item.edits, { Edit("Main", "Limit", "30") });
			}

			run.BeginCase("PlanFileSave: a creation that would not read back is refused in terms of the creation");
			settings = BuildSaverPage(saver, saverFile);
			SetValue(run, settings, "Limit", "500");
			plan = PlanFileSave(settings, saver, saverFile, saverContext);
			CHECK_EQUAL(run, plan.kind, FileSaveKind::Refused);
			CHECK_EQUAL(run, plan.refusal, "The change did not read back as intended, so SaverSettings.ini is not created with it.");
			CheckRow(run, plan, settings, "Limit", RowSaveResult::Refused, plan.refusal);
			CHECK(run, plan.item.targetPath.empty());

			run.BeginCase("PlanFileSave: a choice set back to what the missing file shows is no change");
			settings = BuildSaverPage(saver, saverFile);
			SetValue(run, settings, "Theme", "dark");
			plan = PlanFileSave(settings, saver, saverFile, saverContext);
			CHECK_EQUAL(run, plan.kind, FileSaveKind::Nothing);
			CHECK(run, plan.rows.empty());
		}

		/** A missing file no creation may make is refused, while a switch still goes alone (6.3, 6.5, CreateFile). */
		void TestCreationRefused(TestRun& run)
		{
			Declaration const autoSave = ParseText(run, AUTO_SAVE_DECLARATION, "SC4AutoSave.dll");
			FileSaveContext context = MakeContext("SC4AutoSave.dll");
			context.wasPresentWhenOpened = false;
			SettingsFileFacts const withCopy = AsLoaderIni(MakeMissingWithCopy("SC4AutoSave.ini", "[AutoSave]\nIntervalInMinutes=20\n"));
			SettingsFileFacts const withoutCopy = AsLoaderIni(MakeMissingFile("SC4AutoSave.ini"));

			run.BeginCase("PlanFileSave: PacnewOnly whose copy went since the opening is refused");
			Declaration pacnewOnly = autoSave;
			pacnewOnly.createFile = CreateFileRule::PacnewOnly;
			std::vector<PageSetting> settings = BuildAutoSavePage(pacnewOnly, withCopy, true);
			SetValue(run, settings, "IntervalInMinutes", "30");
			FileSavePlan plan = PlanFileSave(settings, pacnewOnly, withoutCopy, context);
			CHECK_EQUAL(run, plan.kind, FileSaveKind::Refused);
			CHECK_EQUAL(run, plan.refusal, AUTO_SAVE_MISSING_REFUSAL);
			CheckRow(run, plan, settings, "IntervalInMinutes", RowSaveResult::Refused, AUTO_SAVE_MISSING_REFUSAL);
			CHECK(run, plan.item.targetPath.empty());

			run.BeginCase("PlanFileSave: Never is refused, with sc4pac's copy or without");
			Declaration never = autoSave;
			never.createFile = CreateFileRule::Never;
			settings = BuildAutoSavePage(autoSave, withCopy, true);
			SetValue(run, settings, "IntervalInMinutes", "30");
			plan = PlanFileSave(settings, never, withCopy, context);
			CHECK_EQUAL(run, plan.kind, FileSaveKind::Refused);
			CHECK_EQUAL(run, plan.refusal, AUTO_SAVE_MISSING_REFUSAL);
			plan = PlanFileSave(settings, never, withoutCopy, context);
			CHECK_EQUAL(run, plan.refusal, AUTO_SAVE_MISSING_REFUSAL);

			run.BeginCase("PlanFileSave: the sentence names the mod by its Name, not by its DLL");
			Declaration named = never;
			named.name = "Auto Save";
			plan = PlanFileSave(settings, named, withoutCopy, context);
			CHECK_EQUAL(run, plan.refusal, "SC4AutoSave.ini is missing, and Auto Save needs the one it ships with.");

			run.BeginCase("PlanFileSave: without a Name the sentence names the DLL without its extension");
			Declaration unnamed = named;
			unnamed.name.clear();
			plan = PlanFileSave(settings, unnamed, withoutCopy, context);
			CHECK_EQUAL(run, plan.refusal, AUTO_SAVE_MISSING_REFUSAL);

			// Under Never a switch still goes, alone, as step 5's PlanSwitch makes it for the
			// DLL unfolded: from a usable copy, since a bare [Admin] file breaks SC4AutoSave once
			// it is switched on again (6.5)
			SwitchFacts facts;
			facts.dllPath = context.dllPath;
			facts.loaderIniPath = withCopy.path;
			facts.isLoaded = true;
			facts.hasPacnew = true;
			facts.pacnewBytes = withCopy.pacnewBytes;
			SwitchPlan const unfolded = PlanSwitch(facts, false);

			run.BeginCase("PlanFileSave: Never with a usable copy makes a switch off from the copy, the item step 5 makes");
			settings = BuildAutoSavePage(never, withCopy, true);
			plan = PlanFileSave(settings, never, withCopy, WithSwitch(context, false));
			CHECK_EQUAL(run, plan.kind, FileSaveKind::Queue);
			CHECK(run, plan.isCreation);
			CHECK(run, plan.hasSwitch);
			CHECK_EQUAL(run, unfolded.item.source, CreationSource::Pacnew);
			CheckSameItem(run, plan.item, unfolded.item);

			run.BeginCase("PlanFileSave: Never with a usable copy refuses the rows and still makes the switch from the copy");
			size_t const interval = IndexOf(settings, "IntervalInMinutes");
			if (CHECK(run, interval < settings.size()))
			{
				// The page shows the row read-only; the save's own guard, should it reach it
				CHECK(run, !settings[interval].readOnlyReason.empty());
				settings[interval].readOnlyReason.clear();
				settings[interval].value = "30";
				plan = PlanFileSave(settings, never, withCopy, WithSwitch(context, false));
				CHECK_EQUAL(run, plan.kind, FileSaveKind::Queue);
				CheckRow(run, plan, settings, "IntervalInMinutes", RowSaveResult::Refused, AUTO_SAVE_MISSING_REFUSAL);
				CheckSameItem(run, plan.item, unfolded.item);
			}

			run.BeginCase("PlanFileSave: Never without a copy makes a switch off from its edit alone");
			settings = BuildAutoSavePage(never, withoutCopy, true);
			plan = PlanFileSave(settings, never, withoutCopy, WithSwitch(context, false));
			CHECK_EQUAL(run, plan.kind, FileSaveKind::Queue);
			CHECK_EQUAL(run, plan.item.source, CreationSource::Edits);
			CheckEdits(run, plan.item.edits, { Edit("Admin", "Enabled", "false") });
		}

		/** The DLL's switch folded into its loader ini's write or item (6.5). */
		void TestSwitchFolded(TestRun& run)
		{
			Declaration const declaration = ParseText(run, AUTO_SAVE_DECLARATION, "SC4AutoSave.dll");
			SettingsFileFacts const file = AsLoaderIni(MakePresentFile("SC4AutoSave.ini", AUTO_SAVE_FILE));

			run.BeginCase("PlanFileSave: a row and the switch off written together");
			std::vector<PageSetting> settings = BuildAutoSavePage(declaration, file, true);
			SetValue(run, settings, "IntervalInMinutes", "30");
			FileSavePlan plan = PlanFileSave(settings, declaration, file, WithSwitch(MakeContext("SC4AutoSave.dll"), false));
			CHECK_EQUAL(run, plan.kind, FileSaveKind::WriteNow);
			CHECK(run, plan.hasSwitch);
			CHECK_EQUAL(run, plan.switchRefusal, SwitchRefusal::None);
			CHECK_EQUAL(run, plan.newBytes, "[AutoSave]\nIntervalInMinutes=30\nFastSave=true\nIgnoreTimePaused=true\nLogSaveEvents=true\n\n[Admin]\nEnabled=false\n");
			CHECK(run, !IsEnabledForGame(plan.newBytes));

			run.BeginCase("PlanFileSave: the switch alone, on, rewrites Enabled");
			SettingsFileFacts const off = AsLoaderIni(MakePresentFile("SC4AutoSave.ini", std::string(AUTO_SAVE_FILE) + "\n[Admin]\nEnabled=false\n"));
			settings = BuildAutoSavePage(declaration, off, true);
			plan = PlanFileSave(settings, declaration, off, WithSwitch(MakeContext("SC4AutoSave.dll"), true));
			CHECK_EQUAL(run, plan.kind, FileSaveKind::WriteNow);
			CHECK(run, plan.rows.empty());
			CHECK_EQUAL(run, plan.newBytes, std::string(AUTO_SAVE_FILE) + "\n[Admin]\nEnabled=true\n");

			run.BeginCase("PlanFileSave: the switch alone into a partial file adds its required keys");
			SettingsFileFacts const partial = AsLoaderIni(MakePresentFile("SC4AutoSave.ini", "[AutoSave]\nIntervalInMinutes=15\n"));
			settings = BuildAutoSavePage(declaration, partial, true);
			plan = PlanFileSave(settings, declaration, partial, WithSwitch(MakeContext("SC4AutoSave.dll"), false));
			CHECK_EQUAL(run, plan.newBytes, "[AutoSave]\nIntervalInMinutes=15\nFastSave=true\nIgnoreTimePaused=true\nLogSaveEvents=true\n\n[Admin]\nEnabled=false\n");

			run.BeginCase("PlanFileSave: a switch the file gives already writes nothing, its edit still given");
			SettingsFileFacts const on = AsLoaderIni(MakePresentFile("SC4AutoSave.ini", std::string(AUTO_SAVE_FILE) + "\n[Admin]\nEnabled=true\n"));
			PendingItem queued;
			queued.targetPath = on.path;
			queued.dllPath = FOLDER + std::string("SC4AutoSave.dll");
			queued.edits.push_back(MakeSwitchEdit(false));
			settings = BuildAutoSavePage(declaration, on, true);
			FileSaveContext context = WithSwitch(MakeContext("SC4AutoSave.dll"), true);
			context.queuedItem = &queued;
			plan = PlanFileSave(settings, declaration, on, context);
			CHECK_EQUAL(run, plan.kind, FileSaveKind::Nothing);
			CHECK(run, plan.hasSwitch);
			CHECK_EQUAL(run, plan.switchRefusal, SwitchRefusal::None);
			CheckEdits(run, plan.item.edits, { Edit("Admin", "Enabled", "true") });

			// No [Admin] reads as on, so switching on adds no section, and a file nothing is
			// written into gets none of its missing required keys either
			settings = BuildAutoSavePage(declaration, partial, true);
			plan = PlanFileSave(settings, declaration, partial, context);
			CHECK_EQUAL(run, plan.kind, FileSaveKind::Nothing);
			CHECK(run, plan.newBytes.empty());
			CheckEdits(run, plan.item.edits, { Edit("Admin", "Enabled", "true") });

			run.BeginCase("PlanFileSave: a switch the loader ini refuses leaves the rows to be written");
			SettingsFileFacts const twice = AsLoaderIni(MakePresentFile("SC4AutoSave.ini", std::string(AUTO_SAVE_FILE) + "\n[Admin]\nEnabled=true\nEnabled=true\n"));
			settings = BuildAutoSavePage(declaration, twice, true);
			SetValue(run, settings, "IntervalInMinutes", "30");
			plan = PlanFileSave(settings, declaration, twice, WithSwitch(MakeContext("SC4AutoSave.dll"), false));
			CHECK_EQUAL(run, plan.kind, FileSaveKind::WriteNow);
			CHECK(run, !plan.hasSwitch);
			CHECK_EQUAL(run, plan.switchRefusal, SwitchRefusal::DuplicateEnabled);
			CHECK_EQUAL(run, plan.newBytes, "[AutoSave]\nIntervalInMinutes=30\nFastSave=true\nIgnoreTimePaused=true\nLogSaveEvents=true\n\n[Admin]\nEnabled=true\nEnabled=true\n");
			CheckRow(run, plan, settings, "IntervalInMinutes", RowSaveResult::Saved, "");

			run.BeginCase("PlanFileSave: a refused switch alone leaves nothing to write");
			settings = BuildAutoSavePage(declaration, twice, true);
			plan = PlanFileSave(settings, declaration, twice, WithSwitch(MakeContext("SC4AutoSave.dll"), false));
			CHECK_EQUAL(run, plan.kind, FileSaveKind::Nothing);
			CHECK(run, !plan.hasSwitch);
			CHECK_EQUAL(run, plan.switchRefusal, SwitchRefusal::DuplicateEnabled);

			run.BeginCase("PlanFileSave: a file refused whole keeps the switch it carried");
			SettingsFileFacts readOnly = file;
			readOnly.isReadOnlyAttribute = true;
			settings = BuildAutoSavePage(declaration, file, true);
			SetValue(run, settings, "IntervalInMinutes", "30");
			plan = PlanFileSave(settings, declaration, readOnly, WithSwitch(MakeContext("SC4AutoSave.dll"), false));
			CHECK_EQUAL(run, plan.kind, FileSaveKind::Refused);
			CHECK_EQUAL(run, plan.refusal, "SC4AutoSave.ini is read-only.");
			CHECK(run, plan.hasSwitch);
			CHECK_EQUAL(run, plan.switchRefusal, SwitchRefusal::None);

			run.BeginCase("PlanFileSave: a DLL that does not run gets its rows and switch queued together");
			FileSaveContext notRunning = WithSwitch(MakeContext("SC4AutoSave.dll"), false);
			notRunning.isDllRunning = false;
			settings = BuildAutoSavePage(declaration, file, false);
			SetValue(run, settings, "FastSave", "false");
			plan = PlanFileSave(settings, declaration, file, notRunning);
			CHECK_EQUAL(run, plan.kind, FileSaveKind::Queue);
			CHECK_EQUAL(run, plan.item.source, CreationSource::None);
			CheckEdits(run, plan.item.edits, { Edit("AutoSave", "FastSave", "false"), Edit("Admin", "Enabled", "false") });

			run.BeginCase("PlanFileSave: a queued switch is refused on the bytes now as well");
			settings = BuildAutoSavePage(declaration, twice, false);
			SetValue(run, settings, "FastSave", "false");
			plan = PlanFileSave(settings, declaration, twice, notRunning);
			CHECK_EQUAL(run, plan.kind, FileSaveKind::Queue);
			CHECK(run, !plan.hasSwitch);
			CHECK_EQUAL(run, plan.switchRefusal, SwitchRefusal::DuplicateEnabled);
			CheckEdits(run, plan.item.edits, { Edit("AutoSave", "FastSave", "false") });

			run.BeginCase("PlanFileSave: a creation switched off takes Enabled=false with its created keys");
			SettingsFileFacts const missing = AsLoaderIni(MakeMissingFile("SC4AutoSave.ini"));
			FileSaveContext creation = WithSwitch(MakeContext("SC4AutoSave.dll"), false);
			creation.wasPresentWhenOpened = false;
			settings = BuildAutoSavePage(declaration, missing, true);
			plan = PlanFileSave(settings, declaration, missing, creation);
			CHECK_EQUAL(run, plan.kind, FileSaveKind::Queue);
			CHECK(run, plan.isCreation);
			CHECK_EQUAL(run, plan.item.source, CreationSource::Declaration);
			CHECK_EQUAL(run, plan.item.createdKeys.size(), 3u);
			CHECK_EQUAL(run, plan.item.requiredKeys.size(), 4u);
			CheckEdits(run, plan.item.edits, { Edit("Admin", "Enabled", "false") });
			CHECK_EQUAL(run, BuildCreatedFile(plan.item, FlushAction::CreateFromDeclaration), std::string(AUTO_SAVE_CREATED_START) + "IntervalInMinutes=15\nFastSave=true\nIgnoreTimePaused=true\nLogSaveEvents=true\n\n[Admin]\nEnabled=false\n");

			run.BeginCase("PlanFileSave: PacnewOnly without a copy makes the switch alone, its rows refused");
			Declaration pacnewOnly = declaration;
			pacnewOnly.createFile = CreateFileRule::PacnewOnly;
			settings = BuildAutoSavePage(pacnewOnly, AsLoaderIni(MakeMissingWithCopy("SC4AutoSave.ini", "[AutoSave]\nIntervalInMinutes=20\n")), true);
			plan = PlanFileSave(settings, pacnewOnly, missing, creation);
			CHECK_EQUAL(run, plan.kind, FileSaveKind::Queue);
			CHECK_EQUAL(run, plan.item.source, CreationSource::Edits);
			CHECK(run, plan.item.createdKeys.empty());
			CHECK(run, plan.item.requiredKeys.empty());
			CheckEdits(run, plan.item.edits, { Edit("Admin", "Enabled", "false") });

			SetValue(run, settings, "IntervalInMinutes", "30");
			plan = PlanFileSave(settings, pacnewOnly, missing, creation);
			CHECK_EQUAL(run, plan.kind, FileSaveKind::Queue);
			CheckRow(run, plan, settings, "IntervalInMinutes", RowSaveResult::Refused, AUTO_SAVE_MISSING_REFUSAL);
			CheckEdits(run, plan.item.edits, { Edit("Admin", "Enabled", "false") });

			run.BeginCase("PlanFileSave: a creation switched on alone is given, for the merge to drop");
			FileSaveContext onAgain = WithSwitch(MakeContext("SC4AutoSave.dll"), true);
			onAgain.wasPresentWhenOpened = false;
			settings = BuildAutoSavePage(declaration, missing, true);
			plan = PlanFileSave(settings, declaration, missing, onAgain);
			CHECK_EQUAL(run, plan.kind, FileSaveKind::Queue);
			CheckEdits(run, plan.item.edits, { Edit("Admin", "Enabled", "true") });
			PendingWrites queue;
			RowFileState state(declaration, FOLDER + std::string("SC4AutoSave.dll"));
			state.SetFile(missing);
			CHECK(run, queue.Add(plan.item, state));
			CHECK(run, queue.IsEmpty());
		}

		/**
		 * The step 5 gap: a settings creation queued, then a switch alone saved for the same
		 * file. Step 5's PlanSwitch gave an item without created keys, which the merge took in
		 * place of the queued item's, so the close would have made the file from the edits
		 * alone. Folded into the file's save, the switch's item carries the same keys.
		 */
		void TestSwitchAfterCreation(TestRun& run)
		{
			Declaration const declaration = ParseText(run, AUTO_SAVE_DECLARATION, "SC4AutoSave.dll");
			SettingsFileFacts const missing = AsLoaderIni(MakeMissingFile("SC4AutoSave.ini"));
			std::string const dllPath = FOLDER + std::string("SC4AutoSave.dll");
			RowFileState state(declaration, dllPath);
			state.SetFile(missing);
			PendingWrites queue;

			run.BeginCase("Step 5 gap: a settings creation queued at a first Accept");
			FileSaveContext context = MakeContext("SC4AutoSave.dll");
			context.wasPresentWhenOpened = false;
			std::vector<PageSetting> settings = BuildAutoSavePage(declaration, missing, true);
			SetValue(run, settings, "IntervalInMinutes", "30");
			FileSavePlan plan = PlanFileSave(settings, declaration, missing, context);
			CHECK_EQUAL(run, plan.kind, FileSaveKind::Queue);
			CHECK(run, queue.Add(plan.item, state));
			if (!CHECK_EQUAL(run, queue.GetItems().size(), 1u))
			{
				return;
			}

			run.BeginCase("Step 5 gap: the next opening shows the queued value, then a switch alone");
			SettingsPageInput input = MakeInput("SC4AutoSave", declaration, { missing });
			input.queuedItems = queue.GetItems();
			settings = BuildSettingsPage(input).settings;
			CHECK_EQUAL(run, settings[IndexOf(settings, "IntervalInMinutes")].value, "30");

			PendingItem const queued = queue.GetItems()[0];
			FileSaveContext switchContext = WithSwitch(context, false);
			switchContext.queuedItem = &queued;
			plan = PlanFileSave(settings, declaration, missing, switchContext);
			CHECK_EQUAL(run, plan.kind, FileSaveKind::Queue);
			CHECK(run, plan.rows.empty());
			CHECK_EQUAL(run, plan.item.source, CreationSource::Declaration);
			CHECK_EQUAL(run, plan.item.createdKeys.size(), 3u);
			CheckEdits(run, plan.item.edits, { Edit("Admin", "Enabled", "false") });

			// Step 5's own item for the same switch, merged into a copy of the queue, loses the
			// created keys: the gap this closes
			SwitchFacts facts;
			facts.dllPath = dllPath;
			facts.loaderIniPath = missing.path;
			facts.isLoaded = true;
			PendingWrites stepFive = queue;
			CHECK(run, stepFive.Add(PlanSwitch(facts, false).item, state));
			if (CHECK_EQUAL(run, stepFive.GetItems().size(), 1u))
			{
				CHECK(run, stepFive.GetItems()[0].createdKeys.empty());
				CHECK_EQUAL(run, stepFive.GetItems()[0].source, CreationSource::Edits);
			}

			run.BeginCase("Step 5 gap: merged with Add, the created keys stay and the file is made whole");
			CHECK(run, queue.Add(plan.item, state));
			if (CHECK_EQUAL(run, queue.GetItems().size(), 1u))
			{
				PendingItem const& merged = queue.GetItems()[0];
				CHECK_EQUAL(run, merged.source, CreationSource::Declaration);
				CHECK_EQUAL(run, merged.createdKeys.size(), 3u);
				CHECK_EQUAL(run, merged.requiredKeys.size(), 4u);
				CheckEdits(run, merged.edits, { Edit("AutoSave", "IntervalInMinutes", "30"), Edit("Admin", "Enabled", "false") });
				CHECK_EQUAL(run, BuildCreatedFile(merged, FlushAction::CreateFromDeclaration), std::string(AUTO_SAVE_CREATED_START) + "IntervalInMinutes=30\nFastSave=true\nIgnoreTimePaused=true\nLogSaveEvents=true\n\n[Admin]\nEnabled=false\n");
			}

			run.BeginCase("Step 5 gap: switched on again, the switch goes and the creation stays");
			PendingItem const switchedOff = queue.GetItems()[0];
			FileSaveContext onContext = WithSwitch(context, true);
			onContext.queuedItem = &switchedOff;
			input.queuedItems = queue.GetItems();
			settings = BuildSettingsPage(input).settings;
			plan = PlanFileSave(settings, declaration, missing, onContext);
			CHECK(run, queue.Add(plan.item, state));
			if (CHECK_EQUAL(run, queue.GetItems().size(), 1u))
			{
				CHECK_EQUAL(run, queue.GetItems()[0].createdKeys.size(), 3u);
				CheckEdits(run, queue.GetItems()[0].edits, { Edit("AutoSave", "IntervalInMinutes", "30") });
			}
		}

		/** Unticking the host row takes back a creation an earlier Accept asked for (6.3). */
		void TestCreationRequestTakenBack(TestRun& run)
		{
			Declaration const declaration = ParseText(run, AUTO_SAVE_DECLARATION, "SC4AutoSave.dll");
			SettingsFileFacts const missing = AsLoaderIni(MakeMissingFile("SC4AutoSave.ini"));
			std::string const dllPath = FOLDER + std::string("SC4AutoSave.dll");

			run.BeginCase("PlanFileSave: the host row unticked queues the request's withdrawal");
			PendingItem requested;
			requested.targetPath = missing.path;
			requested.dllPath = dllPath;
			requested.source = CreationSource::Declaration;
			requested.isCreationRequested = true;
			SettingsPageInput input = MakeInput("SC4AutoSave", declaration, { missing });
			input.queuedItems.push_back(requested);
			std::vector<PageSetting> settings = BuildSettingsPage(input).settings;
			size_t const createFile = IndexOfCreateFile(settings);
			if (!CHECK(run, createFile < settings.size()))
			{
				return;
			}

			CHECK(run, IsCheckboxOn(settings[createFile]));
			settings[createFile].value = settings[createFile].offWord;
			FileSaveContext context = MakeContext("SC4AutoSave.dll");
			context.wasPresentWhenOpened = false;
			context.queuedItem = &requested;
			FileSavePlan const plan = PlanFileSave(settings, declaration, missing, context);
			CHECK_EQUAL(run, plan.kind, FileSaveKind::Queue);
			CHECK(run, !plan.item.isCreationRequested);
			CHECK(run, plan.item.edits.empty());

			// Merged, the item with nothing left goes
			PendingWrites queue;
			RowFileState state(declaration, dllPath);
			state.SetFile(missing);
			CHECK(run, queue.Add(requested, state));
			CHECK_EQUAL(run, queue.GetItems().size(), 1u);
			CHECK(run, queue.Add(plan.item, state));
			CHECK(run, queue.IsEmpty());
		}

		/**
		 * A switch folded into a creation from sc4pac's copy together with anything else is
		 * checked against the copy, as the flush would drop it for good there; a switch alone
		 * is not, as the flush makes its file from the switch alone instead (6.5).
		 */
		void TestSwitchCheckedAgainstCopy(TestRun& run)
		{
			Declaration const declaration = ParseText(run, AUTO_SAVE_DECLARATION, "SC4AutoSave.dll");
			FileSaveContext context = WithSwitch(MakeContext("SC4AutoSave.dll"), false);
			context.wasPresentWhenOpened = false;

			// Each copy whose [Admin] the editor refuses, and the refusal it gives
			struct RefusingCopy
			{
				char const* name = "";
				std::string_view bytes;
				SwitchRefusal refusal = SwitchRefusal::None;
			};

			std::vector<RefusingCopy> const copies = {
				{ "text after [Admin]", AUTO_SAVE_COPY_TEXT_AFTER_ADMIN, SwitchRefusal::UnusualAdminHeader },
				{ "Enabled twice", AUTO_SAVE_COPY_ENABLED_TWICE, SwitchRefusal::DuplicateEnabled },
			};

			for (RefusingCopy const& copy : copies)
			{
				SettingsFileFacts const file = AsLoaderIni(MakeMissingWithCopy("SC4AutoSave.ini", copy.bytes));

				run.BeginCase(std::string("PlanFileSave: a row and a switch the copy refuses: the row makes the file, the switch fails naming the copy, ") + copy.name);
				std::vector<PageSetting> settings = BuildAutoSavePage(declaration, file, true);
				SetValue(run, settings, "IntervalInMinutes", "30");
				FileSavePlan plan = PlanFileSave(settings, declaration, file, context);
				CHECK_EQUAL(run, plan.kind, FileSaveKind::Queue);
				CHECK(run, plan.isCreation);
				CHECK_EQUAL(run, plan.item.source, CreationSource::Pacnew);
				CHECK(run, !plan.hasSwitch);
				CHECK_EQUAL(run, plan.switchRefusal, copy.refusal);
				CHECK_EQUAL(run, plan.switchRefusalFileName, "SC4AutoSave_sc4pacnew.ini");
				CheckEdits(run, plan.item.edits, { Edit("AutoSave", "IntervalInMinutes", "30") });
				CheckRow(run, plan, settings, "IntervalInMinutes", RowSaveResult::Saved, "");

				run.BeginCase(std::string("PlanFileSave: a switch alone is not checked against the copy, ") + copy.name);
				settings = BuildAutoSavePage(declaration, file, true);
				plan = PlanFileSave(settings, declaration, file, context);
				CHECK_EQUAL(run, plan.kind, FileSaveKind::Queue);
				CHECK(run, plan.hasSwitch);
				CHECK_EQUAL(run, plan.switchRefusal, SwitchRefusal::None);
				CHECK(run, plan.switchRefusalFileName.empty());
				CHECK_EQUAL(run, plan.item.source, CreationSource::Pacnew);
				CheckEdits(run, plan.item.edits, { Edit("Admin", "Enabled", "false") });
			}

			SettingsFileFacts const twice = AsLoaderIni(MakeMissingWithCopy("SC4AutoSave.ini", AUTO_SAVE_COPY_ENABLED_TWICE));

			run.BeginCase("PlanFileSave: the host row ticked with a switch the copy refuses still asks for the file");
			std::vector<PageSetting> settings = BuildAutoSavePage(declaration, twice, true);
			size_t const createFile = IndexOfCreateFile(settings);
			if (CHECK(run, createFile < settings.size()))
			{
				settings[createFile].value = settings[createFile].onWord;
				FileSavePlan const plan = PlanFileSave(settings, declaration, twice, context);
				CHECK_EQUAL(run, plan.kind, FileSaveKind::Queue);
				CHECK(run, plan.item.isCreationRequested);
				CHECK(run, plan.item.edits.empty());
				CHECK(run, !plan.hasSwitch);
				CHECK_EQUAL(run, plan.switchRefusal, SwitchRefusal::DuplicateEnabled);
			}

			run.BeginCase("PlanFileSave: a switch alone over a queued creation with a row is checked against the copy");
			PendingItem queued;
			queued.targetPath = twice.path;
			queued.dllPath = context.dllPath;
			queued.source = CreationSource::Pacnew;
			queued.edits.push_back(MakeRowEdit(FindRow(run, declaration, "IntervalInMinutes"), "30"));
			SettingsPageInput input = MakeInput("SC4AutoSave", declaration, { twice });
			input.queuedItems.push_back(queued);
			settings = BuildSettingsPage(input).settings;
			FileSaveContext queuedContext = context;
			queuedContext.queuedItem = &queued;
			FileSavePlan plan = PlanFileSave(settings, declaration, twice, queuedContext);
			CHECK_EQUAL(run, plan.kind, FileSaveKind::Nothing);
			CHECK(run, plan.rows.empty());
			CHECK(run, !plan.hasSwitch);
			CHECK_EQUAL(run, plan.switchRefusal, SwitchRefusal::DuplicateEnabled);
			CHECK_EQUAL(run, plan.switchRefusalFileName, "SC4AutoSave_sc4pacnew.ini");
			CHECK(run, plan.item.targetPath.empty());

			run.BeginCase("PlanFileSave: a switch a loader ini there refuses names that file");
			SettingsFileFacts const present = AsLoaderIni(MakePresentFile("SC4AutoSave.ini", std::string(AUTO_SAVE_FILE) + "\n[Admin]\nEnabled=true\nEnabled=true\n"));
			settings = BuildAutoSavePage(declaration, present, true);
			plan = PlanFileSave(settings, declaration, present, WithSwitch(MakeContext("SC4AutoSave.dll"), false));
			CHECK_EQUAL(run, plan.switchRefusal, SwitchRefusal::DuplicateEnabled);
			CHECK_EQUAL(run, plan.switchRefusalFileName, "SC4AutoSave.ini");
		}

		/**
		 * A switch where no settings file may be made now keeps the creation the queue holds for
		 * the file (6.3, 6.5): turned into a creation from its edits, the item would be made
		 * from the switch alone at the close, the queued rows' changes dropped, though the copy
		 * may be back by then and make the file whole with them.
		 */
		void TestSwitchKeepsQueuedCreation(TestRun& run)
		{
			Declaration declaration = ParseText(run, AUTO_SAVE_DECLARATION, "SC4AutoSave.dll");
			declaration.createFile = CreateFileRule::PacnewOnly;
			std::string const dllPath = FOLDER + std::string("SC4AutoSave.dll");
			SettingsFileFacts const withCopy = AsLoaderIni(MakeMissingWithCopy("SC4AutoSave.ini", AUTO_SAVE_COPY_CLEAN));
			FileSaveContext context = MakeContext("SC4AutoSave.dll");
			context.wasPresentWhenOpened = false;

			run.BeginCase("Queued creation kept: a first Accept queues a creation from the copy");
			std::vector<PageSetting> settings = BuildAutoSavePage(declaration, withCopy, true);
			SetValue(run, settings, "IntervalInMinutes", "30");
			FileSavePlan plan = PlanFileSave(settings, declaration, withCopy, context);
			CHECK_EQUAL(run, plan.kind, FileSaveKind::Queue);
			CHECK_EQUAL(run, plan.item.source, CreationSource::Pacnew);
			PendingWrites queue;
			RowFileState openedState(declaration, dllPath);
			openedState.SetFile(withCopy);
			CHECK(run, queue.Add(plan.item, openedState));
			if (!CHECK_EQUAL(run, queue.GetItems().size(), 1u))
			{
				return;
			}

			// The copy as a later Accept finds it: held open by another program, or gone
			SettingsFileFacts inUse = withCopy;
			inUse.isPacnewRead = false;
			inUse.pacnewBytes.clear();
			SettingsFileFacts gone = withCopy;
			gone.hasPacnew = false;
			gone.isPacnewRead = false;
			gone.pacnewBytes.clear();
			std::vector<std::pair<char const*, SettingsFileFacts>> const laterCopies = { { "in use", inUse }, { "gone", gone } };

			for (auto const& [name, now] : laterCopies)
			{
				run.BeginCase(std::string("Queued creation kept: switched off while the copy is ") + name);
				SettingsPageInput input = MakeInput("SC4AutoSave", declaration, { withCopy });
				input.queuedItems = queue.GetItems();
				settings = BuildSettingsPage(input).settings;
				PendingItem const queued = queue.GetItems()[0];
				FileSaveContext switchContext = WithSwitch(context, false);
				switchContext.queuedItem = &queued;
				plan = PlanFileSave(settings, declaration, now, switchContext);
				CHECK_EQUAL(run, plan.kind, FileSaveKind::Queue);
				CHECK(run, plan.hasSwitch);
				CHECK_EQUAL(run, plan.item.source, CreationSource::Pacnew);
				CheckEdits(run, plan.item.requiredKeys, queued.requiredKeys);
				CHECK(run, plan.item.createdKeys.empty());
				CheckEdits(run, plan.item.edits, { Edit("Admin", "Enabled", "false") });

				// Merged, the creation keeps its source and its row, and the close makes the file
				// from the copy when it is back, never from the edits alone
				PendingWrites merged = queue;
				RowFileState state(declaration, dllPath);
				state.SetFile(now);
				CHECK(run, merged.Add(plan.item, state));
				if (CHECK_EQUAL(run, merged.GetItems().size(), 1u))
				{
					PendingItem const& item = merged.GetItems()[0];
					CHECK_EQUAL(run, item.source, CreationSource::Pacnew);
					CheckEdits(run, item.edits, { Edit("AutoSave", "IntervalInMinutes", "30"), Edit("Admin", "Enabled", "false") });

					FlushFacts facts;
					facts.isDllPresent = true;
					facts.isPacnewPresent = true;
					CHECK_EQUAL(run, PlanFlush(item, facts), FlushAction::CreateFromPacnew);
				}
			}

			run.BeginCase("Queued creation kept: without a queued creation the switch is made from its edit alone");
			FileSaveContext alone = WithSwitch(context, false);
			settings = BuildAutoSavePage(declaration, withCopy, true);
			plan = PlanFileSave(settings, declaration, inUse, alone);
			CHECK_EQUAL(run, plan.kind, FileSaveKind::Queue);
			CHECK_EQUAL(run, plan.item.source, CreationSource::Edits);
			CHECK(run, plan.item.requiredKeys.empty());
		}

		/**
		 * The queue's items re-keyed to the rows they name at the opening, so the page, the
		 * merging and the close agree on a key whose row's rules changed since it was queued.
		 */
		void TestAlignQueuedEdits(TestRun& run)
		{
			Declaration const autoSave = ParseText(run, AUTO_SAVE_DECLARATION, "SC4AutoSave.dll");
			Declaration const saver = ParseText(run, SAVER_DECLARATION, "Saver.dll");
			std::string const autoSavePath = FOLDER + std::string("SC4AutoSave.ini");

			// An item an earlier session queued under other rules: SC4AutoSave matched case-blind
			// then, and FastSave was written as its file spells it
			PendingItem stale;
			stale.targetPath = autoSavePath;
			stale.dllPath = FOLDER + std::string("SC4AutoSave.dll");
			stale.source = CreationSource::None;
			{
				PendingEdit interval = Edit("autosave", "intervalinminutes", "60");
				interval.match = NameMatch::IgnoringCase;
				stale.edits.push_back(interval);
				stale.edits.push_back(Edit("AUTOSAVE", "FastSave", "1"));
				stale.edits.push_back(Edit("admin", "enabled", "false"));
				stale.edits.push_back(Edit("AutoSave", "Unknown", "5"));
				stale.edits.push_back(Edit("autosave", "ignoretimepaused", "maybe"));
			}

			run.BeginCase("AlignQueuedEdits: an IgnoringCase edit takes its MatchCase row's spelling and rules");
			PendingItem aligned = stale;
			CHECK(run, AlignQueuedEdits(aligned, autoSave));
			if (CHECK_EQUAL(run, aligned.edits.size(), 5u))
			{
				CheckEdit(run, aligned.edits[0], "AutoSave", "IntervalInMinutes", "60");
				CHECK_EQUAL(run, aligned.edits[0].match, NameMatch::WithCase);
				CHECK_EQUAL(run, aligned.edits[0].comments, CommentsAfterValues::Drop);

				run.BeginCase("AlignQueuedEdits: a value the row may store is spelled as the row writes it");
				CheckEdit(run, aligned.edits[1], "AutoSave", "FastSave", "true");
				CHECK_EQUAL(run, aligned.edits[1].match, NameMatch::WithCase);

				run.BeginCase("AlignQueuedEdits: the switch and a key no row names stay as they were");
				CheckEdit(run, aligned.edits[2], "admin", "enabled", "false");
				CHECK_EQUAL(run, aligned.edits[2].match, NameMatch::IgnoringCase);
				CheckEdit(run, aligned.edits[3], "AutoSave", "Unknown", "5");
				CHECK_EQUAL(run, aligned.edits[3].match, NameMatch::IgnoringCase);

				run.BeginCase("AlignQueuedEdits: a value the row cannot store keeps its text under the row's key");
				CheckEdit(run, aligned.edits[4], "AutoSave", "IgnoreTimePaused", "maybe");
			}

			run.BeginCase("AlignQueuedEdits: an item already as its rows make it changes nothing");
			PendingItem again = aligned;
			CHECK(run, !AlignQueuedEdits(again, autoSave));
			CheckSameItem(run, again, aligned);

			PendingItem made;
			made.targetPath = autoSavePath;
			made.edits.push_back(MakeRowEdit(FindRow(run, autoSave, "IntervalInMinutes"), "30"));
			made.edits.push_back(MakeSwitchEdit(false));
			CHECK(run, !AlignQueuedEdits(made, autoSave));

			run.BeginCase("AlignQueuedEdits: a row's comment rule comes with it");
			PendingItem speed;
			speed.targetPath = FOLDER + std::string("SaverSettings.ini");
			speed.edits.push_back(Edit("main", "speed", "7"));
			CHECK(run, AlignQueuedEdits(speed, saver));
			if (CHECK_EQUAL(run, speed.edits.size(), 1u))
			{
				CheckEdit(run, speed.edits[0], "Main", "Speed", "7");
				CHECK_EQUAL(run, speed.edits[0].comments, CommentsAfterValues::Keep);
			}

			run.BeginCase("AlignQueuedEdits: a row of another file does not take the edit");
			PendingItem elsewhere;
			elsewhere.targetPath = FOLDER + std::string("SaverExtra.ini");
			elsewhere.edits.push_back(Edit("main", "speed", "7"));
			CHECK(run, !AlignQueuedEdits(elsewhere, saver));
			CheckEdit(run, elsewhere.edits[0], "main", "speed", "7");

			run.BeginCase("AlignQueuedEdits: the page then shows the queued value, the value the close writes");
			SettingsFileFacts const file = AsLoaderIni(MakePresentFile("SC4AutoSave.ini", "[AutoSave]\nIntervalInMinutes=30\nFastSave=true\nIgnoreTimePaused=true\nLogSaveEvents=true\n"));
			PendingItem shown = stale;
			shown.edits.resize(1);
			CHECK(run, AlignQueuedEdits(shown, autoSave));
			SettingsPageInput input = MakeInput("SC4AutoSave", autoSave, { file });
			input.isDllRunning = false;
			input.queuedItems.push_back(shown);
			std::vector<PageSetting> const settings = BuildSettingsPage(input).settings;
			size_t const interval = IndexOf(settings, "IntervalInMinutes");
			if (CHECK(run, interval < settings.size()))
			{
				CHECK_EQUAL(run, settings[interval].value, "60");
			}

			IniDocument closed;
			IniRefusal refusal = IniRefusal::None;
			if (CHECK(run, closed.Load(file.bytes, refusal)))
			{
				RefusedWrites refused;
				CHECK(run, ApplyPendingEdits(closed, shown, refused));
				CHECK_EQUAL(run, closed.Save(), "[AutoSave]\nIntervalInMinutes=60\nFastSave=true\nIgnoreTimePaused=true\nLogSaveEvents=true\n");
			}

			// A creation an earlier session queued under other rules: its created and required
			// keys case-blind and spelled as the file once did, beside an edit made as the row
			// makes it now, and a created key and a required key no row names
			PendingItem creation;
			creation.targetPath = autoSavePath;
			creation.dllPath = FOLDER + std::string("SC4AutoSave.dll");
			creation.source = CreationSource::Declaration;
			creation.createdKeys.push_back(Edit("autosave", "intervalinminutes", "15"));
			creation.createdKeys.push_back(Edit("AUTOSAVE", "FastSave", "1"));
			creation.createdKeys.push_back(Edit("AutoSave", "IgnoreTimePaused", "true"));
			creation.createdKeys.push_back(Edit("AutoSave", "Unknown", "5"));
			creation.requiredKeys.push_back(Edit("autosave", "logsaveevents", "1"));
			creation.requiredKeys.push_back(Edit("AutoSave", "Other", "2"));
			creation.edits.push_back(MakeRowEdit(FindRow(run, autoSave, "IntervalInMinutes"), "60"));

			run.BeginCase("AlignQueuedEdits: created keys follow the rows' spelling and rules");
			PendingItem alignedCreation = creation;
			CHECK(run, AlignQueuedEdits(alignedCreation, autoSave));
			CheckEdits(run, alignedCreation.createdKeys, { Edit("AutoSave", "IntervalInMinutes", "15"), Edit("AutoSave", "FastSave", "true"), Edit("AutoSave", "IgnoreTimePaused", "true"), Edit("AutoSave", "Unknown", "5") });
			if (CHECK_EQUAL(run, alignedCreation.createdKeys.size(), 4u))
			{
				CHECK_EQUAL(run, alignedCreation.createdKeys[0].match, NameMatch::WithCase);
				CHECK_EQUAL(run, alignedCreation.createdKeys[1].match, NameMatch::WithCase);
				CHECK_EQUAL(run, alignedCreation.createdKeys[2].match, NameMatch::WithCase);
				CHECK_EQUAL(run, alignedCreation.createdKeys[3].match, NameMatch::IgnoringCase);
			}

			run.BeginCase("AlignQueuedEdits: required keys follow the rows' spelling and rules");
			CheckEdits(run, alignedCreation.requiredKeys, { Edit("AutoSave", "LogSaveEvents", "true"), Edit("AutoSave", "Other", "2") });
			if (CHECK_EQUAL(run, alignedCreation.requiredKeys.size(), 2u))
			{
				CHECK_EQUAL(run, alignedCreation.requiredKeys[0].match, NameMatch::WithCase);
				CHECK_EQUAL(run, alignedCreation.requiredKeys[1].match, NameMatch::IgnoringCase);
			}

			// The edit, made as the row makes it already, is left as it was
			CheckEdits(run, alignedCreation.edits, creation.edits);

			// The file the close makes from it: the stale spellings would put the section and
			// the edited key where SC4AutoSave, which matches case, does not look, so it would
			// run on WhenMissing rather than the 60 the page showed
			run.BeginCase("AlignQueuedEdits: the aligned creation is made as the mod reads it");
			DeclaredSetting const intervalRow = FindRow(run, autoSave, "IntervalInMinutes");
			CHECK(run, ReadCreatedValue(run, creation, intervalRow) != "60");
			CHECK_EQUAL(run, BuildCreatedFile(alignedCreation, FlushAction::CreateFromDeclaration), std::string(AUTO_SAVE_CREATED_START) + "IntervalInMinutes=60\nFastSave=true\nIgnoreTimePaused=true\nUnknown=5\nLogSaveEvents=true\nOther=2\n");
			CHECK_EQUAL(run, ReadCreatedValue(run, alignedCreation, intervalRow), "60");

			// Each list counts on its own, so a stale created or required key alone is a change
			// the window must merge and save
			run.BeginCase("AlignQueuedEdits: a stale created key alone is a change");
			PendingItem createdOnly = alignedCreation;
			createdOnly.createdKeys[0] = Edit("autosave", "intervalinminutes", "15");
			CHECK(run, AlignQueuedEdits(createdOnly, autoSave));
			CheckSameItem(run, createdOnly, alignedCreation);

			run.BeginCase("AlignQueuedEdits: a stale required key alone is a change");
			PendingItem requiredOnly = alignedCreation;
			requiredOnly.requiredKeys[0] = Edit("autosave", "logsaveevents", "1");
			CHECK(run, AlignQueuedEdits(requiredOnly, autoSave));
			CheckSameItem(run, requiredOnly, alignedCreation);

			run.BeginCase("AlignQueuedEdits: an aligned creation changes nothing");
			PendingItem againCreation = alignedCreation;
			CHECK(run, !AlignQueuedEdits(againCreation, autoSave));
			CheckSameItem(run, againCreation, alignedCreation);
		}

		/** A file that appeared or went while the window was open is refused whole. */
		void TestPresenceChanged(TestRun& run)
		{
			Declaration const declaration = ParseText(run, SAVER_DECLARATION, "Saver.dll");

			run.BeginCase("PlanFileSave: a file that appeared since the opening");
			std::vector<PageSetting> settings = BuildSaverPage(declaration, MakeMissingFile("SaverSettings.ini"));
			SetValue(run, settings, "Theme", "light");
			FileSaveContext context = MakeContext("Saver.dll");
			context.wasPresentWhenOpened = false;
			FileSavePlan plan = PlanFileSave(settings, declaration, MakePresentFile("SaverSettings.ini", SAVER_FILE), context);
			CHECK_EQUAL(run, plan.kind, FileSaveKind::Refused);
			CHECK_EQUAL(run, plan.refusal, "SaverSettings.ini appeared while Mod Options was open. Open Mod Options again to see it as it is now.");
			CheckRow(run, plan, settings, "Theme", RowSaveResult::Refused, plan.refusal);

			run.BeginCase("PlanFileSave: a file removed since the opening");
			settings = BuildSaverPage(declaration, MakePresentFile("SaverSettings.ini", SAVER_FILE));
			SetValue(run, settings, "Theme", "light");
			plan = PlanFileSave(settings, declaration, MakeMissingFile("SaverSettings.ini"), MakeContext("Saver.dll"));
			CHECK_EQUAL(run, plan.kind, FileSaveKind::Refused);
			CHECK_EQUAL(run, plan.refusal, "SaverSettings.ini was removed while Mod Options was open. Open Mod Options again to see it as it is now.");
			CHECK(run, plan.item.targetPath.empty());
		}

		/** A read-only queue refuses what needs it and nothing else (6.3). */
		void TestQueueReadOnly(TestRun& run)
		{
			Declaration const saver = ParseText(run, SAVER_DECLARATION, "Saver.dll");
			Declaration const autoSave = ParseText(run, AUTO_SAVE_DECLARATION, "SC4AutoSave.dll");

			run.BeginCase("PlanFileSave: a write now needs no queue");
			SettingsFileFacts const file = MakePresentFile("SaverSettings.ini", SAVER_FILE);
			std::vector<PageSetting> settings = BuildSaverPage(saver, file);
			SetValue(run, settings, "Theme", "light");
			FileSaveContext context = MakeContext("Saver.dll");
			context.isQueueReadOnly = true;
			FileSavePlan plan = PlanFileSave(settings, saver, file, context);
			CHECK_EQUAL(run, plan.kind, FileSaveKind::WriteNow);

			run.BeginCase("PlanFileSave: the loader ini of a DLL that does not run needs it");
			SettingsFileFacts const loaderIni = AsLoaderIni(MakePresentFile("SC4AutoSave.ini", AUTO_SAVE_FILE));
			settings = BuildAutoSavePage(autoSave, loaderIni, false);
			SetValue(run, settings, "IntervalInMinutes", "30");
			FileSaveContext notRunning = MakeContext("SC4AutoSave.dll");
			notRunning.isDllRunning = false;
			notRunning.isQueueReadOnly = true;
			plan = PlanFileSave(settings, autoSave, loaderIni, notRunning);
			CHECK_EQUAL(run, plan.kind, FileSaveKind::Refused);
			CHECK_EQUAL(run, plan.refusal, QUEUE_READ_ONLY_REFUSAL);
			CheckRow(run, plan, settings, "IntervalInMinutes", RowSaveResult::Refused, QUEUE_READ_ONLY_REFUSAL);

			run.BeginCase("PlanFileSave: a creation needs it");
			SettingsFileFacts const missing = MakeMissingFile("SaverSettings.ini");
			settings = BuildSaverPage(saver, missing);
			SetValue(run, settings, "Theme", "light");
			context.wasPresentWhenOpened = false;
			plan = PlanFileSave(settings, saver, missing, context);
			CHECK_EQUAL(run, plan.kind, FileSaveKind::Refused);
			CHECK_EQUAL(run, plan.refusal, QUEUE_READ_ONLY_REFUSAL);
		}

		/** Non-ASCII text goes only into a file holding UTF-8 (6.2 rule 4). */
		void TestNonAsciiText(TestRun& run)
		{
			Declaration const declaration = ParseText(run, SAVER_DECLARATION, "Saver.dll");

			run.BeginCase("PlanFileSave: a file of plain ASCII refuses the text, other rows written");
			SettingsFileFacts file = MakePresentFile("SaverSettings.ini", "[Main]\nCaption=Hello\nTheme=dark\nVersion=1\nSecret=false\n");
			std::vector<PageSetting> settings = BuildSaverPage(declaration, file);
			SetValue(run, settings, "Caption", GREETING);
			SetValue(run, settings, "Theme", "light");
			FileSavePlan plan = PlanFileSave(settings, declaration, file, MakeContext("Saver.dll"));
			CHECK_EQUAL(run, plan.kind, FileSaveKind::WriteNow);
			CheckRow(run, plan, settings, "Caption", RowSaveResult::Refused, SAVER_ASCII_REFUSAL);
			CheckRow(run, plan, settings, "Theme", RowSaveResult::Saved, "");
			CHECK_EQUAL(run, plan.newBytes, "[Main]\nCaption=Hello\nTheme=light\nVersion=1\nSecret=false\n");

			run.BeginCase("PlanFileSave: a file holding UTF-8 takes it");
			file = MakePresentFile("SaverSettings.ini", std::string("[Main]\nCaption=") + CAFE + "\nVersion=1\nSecret=false\n");
			settings = BuildSaverPage(declaration, file);
			SetValue(run, settings, "Caption", GREETING);
			plan = PlanFileSave(settings, declaration, file, MakeContext("Saver.dll"));
			CHECK_EQUAL(run, plan.kind, FileSaveKind::WriteNow);
			CHECK_EQUAL(run, plan.newBytes, std::string("[Main]\nCaption=") + GREETING + "\nVersion=1\nSecret=false\n");

			run.BeginCase("PlanFileSave: a byte order mark says UTF-8 too");
			file = MakePresentFile("SaverSettings.ini", "\xEF\xBB\xBF[Main]\nCaption=Hello\nVersion=1\nSecret=false\n");
			settings = BuildSaverPage(declaration, file);
			SetValue(run, settings, "Caption", GREETING);
			plan = PlanFileSave(settings, declaration, file, MakeContext("Saver.dll"));
			CHECK_EQUAL(run, plan.kind, FileSaveKind::WriteNow);
			CheckRow(run, plan, settings, "Caption", RowSaveResult::Saved, "");
		}

		/** The rows' own rule for the queue's merging, for every source of what a file holds. */
		void TestIsEditHeldByRow(TestRun& run)
		{
			Declaration const declaration = ParseText(run, SAVER_DECLARATION, "Saver.dll");
			DeclaredSetting const enabled = FindRow(run, declaration, "Enabled");
			DeclaredSetting const scale = FindRow(run, declaration, "Scale");

			run.BeginCase("IsEditHeldByRow: a file there, by the row's rules");
			SettingsFileFacts file = MakePresentFile("SaverSettings.ini", "[Main]\nEnabled=1\nScale=1.0\n");
			CHECK(run, IsEditHeldByRow(enabled, file, "true"));
			CHECK(run, IsEditHeldByRow(enabled, file, "1"));
			CHECK(run, !IsEditHeldByRow(enabled, file, "false"));
			CHECK(run, IsEditHeldByRow(scale, file, "1.00"));
			CHECK(run, !IsEditHeldByRow(scale, file, "1.05"));

			run.BeginCase("IsEditHeldByRow: a key a file there lacks holds WhenMissing");
			file = MakePresentFile("SaverSettings.ini", "[Main]\n");
			CHECK(run, IsEditHeldByRow(enabled, file, "true"));
			CHECK(run, !IsEditHeldByRow(enabled, file, "false"));

			run.BeginCase("IsEditHeldByRow: a file there that cannot be read or loaded holds nothing");
			SettingsFileFacts unread = MakePresentFile("SaverSettings.ini", "");
			unread.isRead = false;
			CHECK(run, !IsEditHeldByRow(enabled, unread, "true"));
			CHECK(run, !IsEditHeldByRow(enabled, MakePresentFile("SaverSettings.ini", std::string("\xFF\xFE", 2)), "true"));

			run.BeginCase("IsEditHeldByRow: a missing file holds its copy's value");
			CHECK(run, IsEditHeldByRow(enabled, MakeMissingWithCopy("SaverSettings.ini", "[Main]\nEnabled=0\n"), "false"));
			CHECK(run, !IsEditHeldByRow(enabled, MakeMissingWithCopy("SaverSettings.ini", "[Main]\nEnabled=0\n"), "true"));
			CHECK(run, IsEditHeldByRow(enabled, MakeMissingWithCopy("SaverSettings.ini", "[Main]\n"), "true"));

			run.BeginCase("IsEditHeldByRow: a missing file without a usable copy holds WhenMissing");
			CHECK(run, IsEditHeldByRow(enabled, MakeMissingFile("SaverSettings.ini"), "true"));
			CHECK(run, !IsEditHeldByRow(enabled, MakeMissingFile("SaverSettings.ini"), "false"));

			SettingsFileFacts copyNotRead = MakeMissingWithCopy("SaverSettings.ini", "[Main]\nEnabled=0\n");
			copyNotRead.isPacnewRead = false;
			CHECK(run, IsEditHeldByRow(enabled, copyNotRead, "true"));
			CHECK(run, IsEditHeldByRow(enabled, MakeMissingWithCopy("SaverSettings.ini", std::string("\xFF\xFE", 2)), "true"));
		}

		/** The queue's edit for a row's value, spelled and with the row's rules. */
		void TestMakeRowEdit(TestRun& run)
		{
			Declaration const saver = ParseText(run, SAVER_DECLARATION, "Saver.dll");
			Declaration const autoSave = ParseText(run, AUTO_SAVE_DECLARATION, "SC4AutoSave.dll");

			run.BeginCase("MakeRowEdit: spelled as the row writes it, with its rules");
			PendingEdit edit = MakeRowEdit(FindRow(run, saver, "Enabled"), "1");
			CheckEdit(run, edit, "Main", "Enabled", "true");
			CHECK_EQUAL(run, edit.match, NameMatch::IgnoringCase);
			CHECK_EQUAL(run, edit.comments, CommentsAfterValues::Drop);

			edit = MakeRowEdit(FindRow(run, saver, "Scale"), "2.5");
			CheckEdit(run, edit, "Main", "Scale", "2.50");

			edit = MakeRowEdit(FindRow(run, saver, "Speed"), "7");
			CHECK_EQUAL(run, edit.comments, CommentsAfterValues::Keep);

			edit = MakeRowEdit(FindRow(run, autoSave, "FastSave"), "0");
			CheckEdit(run, edit, "AutoSave", "FastSave", "false");
			CHECK_EQUAL(run, edit.match, NameMatch::WithCase);

			run.BeginCase("MakeRowEdit: a value the row cannot store stays as it is");
			edit = MakeRowEdit(FindRow(run, saver, "Theme"), "dracula");
			CheckEdit(run, edit, "Main", "Theme", "dracula");
		}
	}

	//// Public API

	void RunSettingsSaveTests(TestRun& run)
	{
		TestNothingChanged(run);
		TestWriteNow(run);
		TestLineEndingsAndMark(run);
		TestRequiredKeys(run);
		TestHeldValuesAndQueuedItem(run);
		TestAddKeyNo(run);
		TestChangedMeanwhile(run);
		TestDefaultPutBack(run);
		TestRefusals(run);
		TestFileRefusals(run);
		TestQueueForLoaderIni(run);
		TestCreationFromCopy(run);
		TestCreationFromDeclaration(run);
		TestCreationRefused(run);
		TestSwitchFolded(run);
		TestSwitchAfterCreation(run);
		TestCreationRequestTakenBack(run);
		TestSwitchCheckedAgainstCopy(run);
		TestSwitchKeepsQueuedCreation(run);
		TestAlignQueuedEdits(run);
		TestPresenceChanged(run);
		TestQueueReadOnly(run);
		TestNonAsciiText(run);
		TestIsEditHeldByRow(run);
		TestMakeRowEdit(run);
	}
}
