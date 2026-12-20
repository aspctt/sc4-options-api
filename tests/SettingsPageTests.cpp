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

#include "SettingsPage.h"
#include "Declarations.h"
#include "IniDocument.h"
#include "ModOptionsPage.h"
#include "PendingWrites.h"
#include "SettingValues.h"
#include "SettingsSave.h"
#include "TestHarness.h"

#include <stddef.h>

#include <initializer_list>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

/*
 * A mod's page with settings (docs/mod-options.md 4.5, 6.2, 6.3, 7.4 and 7.5), built from
 * declarations and file bytes in memory: what each kind shows for every value 4.5 lists, every
 * reason a row is read-only and which comes first, the host notes in their order with their
 * severities and which of them turn the mod red, the queue's value over the file's, the key as
 * the file held it, the host "Create X.ini" row, when a change takes effect in each case, the
 * fallback key of DoE's reserves, the greying of EnabledBy chains, Default Settings, the rows
 * waiting for the next start, the running values, a typed text, and SC4AutoSave's page of 4.7
 * from a partial file.
 */
namespace optionsapi
{
	//// Constants

	namespace
	{
		// Where the made-up mods keep their files, as the registry names them
		constexpr char const* FOLDER = "C:\\Games\\SimCity 4\\Plugins\\";

		// Every kind and the fields 4.5 reads by, in one file and section, for a DLL named
		// Kinds.dll. Scale has two places, so 7.5 is beyond its range and 1.005 more precise;
		// Caption takes at most 8 bytes; Zones keeps KickOut without a checkbox.
		constexpr std::string_view KINDS_DECLARATION =
			"[OptionsAPI]\n"
			"Format=1\n"
			"Name=Kinds\n"
			"Dll=Kinds.dll\n"
			"File=Kinds.ini\n"
			"Section=Main\n"
			"\n"
			"[Title]\n"
			"Kind=Heading\n"
			"Label=Main settings\n"
			"\n"
			"[About]\n"
			"Kind=Note\n"
			"Label=A note about the mod.\n"
			"\n"
			"[Enabled]\n"
			"Kind=Checkbox\n"
			"Label=Enabled\n"
			"On=on\n"
			"Off=off\n"
			"ReadOn=1,yes\n"
			"ReadOff=0,no\n"
			"Default=on\n"
			"\n"
			"[Theme]\n"
			"Kind=Choice\n"
			"Label=Theme\n"
			"Style=Dropdown\n"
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
			"BlockedByKey=ScaleFactor\n"
			"\n"
			"[Limit]\n"
			"Kind=Number\n"
			"Label=Frame rate limit\n"
			"Unit=fps\n"
			"Style=Field\n"
			"Minimum=10\n"
			"Maximum=1000\n"
			"Choice=screen|Screen rate\n"
			"Choice=off|No limit\n"
			"Default=screen\n"
			"\n"
			"[Caption]\n"
			"Kind=Text\n"
			"Label=Caption\n"
			"MaximumLength=8\n"
			"Default=Hello\n"
			"\n"
			"[Zones]\n"
			"Kind=Flags\n"
			"Label=Zones\n"
			"Flag=Residential\n"
			"Flag=Commercial|Shops\n"
			"Flag=KickOut|\n"
			"Default=Residential\n"
			"\n"
			"[Fixed]\n"
			"Kind=Checkbox\n"
			"Label=Fixed\n"
			"AddKey=no\n"
			"Default=true\n"
			"\n"
			"[Manual]\n"
			"Kind=Checkbox\n"
			"Label=Manual\n"
			"Default=false\n"
			"EnabledBy=!Enabled\n";

		// When a change takes effect, for a DLL named Effects.dll: NextStart and Now rows, each
		// with and without an EffectNote
		constexpr std::string_view EFFECTS_DECLARATION =
			"[OptionsAPI]\n"
			"Format=1\n"
			"Name=Effects\n"
			"Dll=Effects.dll\n"
			"File=Effects.ini\n"
			"Section=Main\n"
			"\n"
			"[Later]\n"
			"Kind=Checkbox\n"
			"Label=Later\n"
			"Default=true\n"
			"\n"
			"[LaterNoted]\n"
			"Kind=Checkbox\n"
			"Label=Later noted\n"
			"Default=true\n"
			"EffectNote=Read when a city loads.\n"
			"\n"
			"[Live]\n"
			"Kind=Checkbox\n"
			"Label=Live\n"
			"Default=true\n"
			"Effect=Now\n"
			"\n"
			"[LiveNoted]\n"
			"Kind=Checkbox\n"
			"Label=Live noted\n"
			"Default=true\n"
			"Effect=Now\n"
			"EffectNote=Applied at once.\n";

		// SC4AutoSave 1.2 (4.7), the two rows its example leaves as a comment written out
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
			"Description=Saves without updating the region view's picture of the city, which is quicker.\n"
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

		// Department of Efficiency 1.0.3's rows of 6.4 that greying, the fallback key and
		// BlockedByKey need, as its entry gives them: the education and health family and the
		// start of the power family. The demolition mode is Hidden here, which the real entry's
		// is not, so a heading can name a row the page does not show.
		constexpr std::string_view DEPARTMENT_DECLARATION =
			"[OptionsAPI]\n"
			"Format=1\n"
			"Name=Department of Efficiency\n"
			"Dll=DepartmentEfficiency.dll\n"
			"File=DepartmentEfficiency.ini\n"
			"FileRequired=yes\n"
			"CreateFile=PacnewOnly\n"
			"Effect=Now\n"
			"MatchCase=yes\n"
			"\n"
			"[EducationHeading]\n"
			"Kind=Heading\n"
			"Label=Education and health\n"
			"\n"
			"[FinanceMode]\n"
			"Kind=Choice\n"
			"Label=Mode\n"
			"Section=AutoFinance\n"
			"Key=Mode\n"
			"EffectNote=Department of Efficiency reads this at the start of the next game month, and when a city loads.\n"
			"Style=RadioButtons\n"
			"Choice=Off\n"
			"Choice=Shadow|Log only\n"
			"Choice=Auto|On\n"
			"Default=Auto\n"
			"WhenMissing=Off\n"
			"\n"
			"[Education]\n"
			"Kind=Checkbox\n"
			"Label=Manage education\n"
			"Section=AutoFinance\n"
			"EffectNote=Department of Efficiency reads this at the start of the next game month, and when a city loads.\n"
			"Default=true\n"
			"EnabledBy=FinanceMode:Shadow,Auto\n"
			"\n"
			"[EducationReserve]\n"
			"Kind=Number\n"
			"Label=Education reserve\n"
			"Section=AutoFinance\n"
			"Key=EducationReservePercent\n"
			"EffectNote=Department of Efficiency reads this at the start of the next game month, and when a city loads.\n"
			"Unit=%\n"
			"Minimum=0\n"
			"Maximum=50\n"
			"Default=5\n"
			"WhenMissingKey=ReservePercent\n"
			"EnabledBy=Education\n"
			"Indent=1\n"
			"\n"
			"[UtilityHeading]\n"
			"Kind=Heading\n"
			"Label=Power, water and sanitation\n"
			"\n"
			"[UtilityWatch]\n"
			"Kind=Checkbox\n"
			"Label=Watch power, water and sanitation\n"
			"Section=UtilityResearch\n"
			"Key=Enabled\n"
			"Default=true\n"
			"\n"
			"[UtilityMode]\n"
			"Kind=Choice\n"
			"Label=Mode\n"
			"Section=UtilityResearch\n"
			"Key=Mode\n"
			"Style=RadioButtons\n"
			"Choice=Off\n"
			"Choice=Shadow|Log only\n"
			"Choice=Auto|On\n"
			"Default=Auto\n"
			"WhenMissing=Off\n"
			"EnabledBy=UtilityWatch\n"
			"\n"
			"[UnifiedAuto]\n"
			"Kind=Checkbox\n"
			"Label=Allow automatic management\n"
			"Section=UtilityResearch\n"
			"Key=EnableUnifiedAuto\n"
			"Default=true\n"
			"WhenMissing=false\n"
			"EnabledBy=UtilityMode:Auto\n"
			"\n"
			"[AutoPower]\n"
			"Kind=Checkbox\n"
			"Label=Manage power\n"
			"Section=UtilityResearch\n"
			"Default=true\n"
			"WhenMissing=false\n"
			"EnabledBy=UtilityMode:Shadow,Auto\n"
			"\n"
			"[PowerReserve]\n"
			"Kind=Number\n"
			"Label=Power reserve\n"
			"Section=UtilityResearch\n"
			"Key=PowerReservePercent\n"
			"Unit=%\n"
			"Minimum=10\n"
			"Maximum=50\n"
			"Default=20\n"
			"EnabledBy=AutoPower\n"
			"BlockedByKey=PowerReserve\n"
			"Indent=1\n"
			"\n"
			"[DemolitionMode]\n"
			"Kind=Choice\n"
			"Label=Mode\n"
			"Section=LotDemolition\n"
			"Key=Mode\n"
			"Choice=Off\n"
			"Choice=Shadow|Log only\n"
			"Choice=Auto|On\n"
			"Default=Off\n"
			"Hidden=yes\n"
			"\n"
			"[DemolitionHeading]\n"
			"Kind=Heading\n"
			"Label=Lot demolition\n"
			"EnabledBy=DemolitionMode:Shadow,Auto\n";

		// A choice whose condition lists all three of another's values, so only a value it
		// does not list greys it, and a heading greyed by a checkbox
		constexpr std::string_view CONDITIONS_DECLARATION =
			"[OptionsAPI]\n"
			"Format=1\n"
			"Name=Conditions\n"
			"Dll=Conditions.dll\n"
			"File=Conditions.ini\n"
			"Section=Main\n"
			"\n"
			"[Mode]\n"
			"Kind=Choice\n"
			"Label=Mode\n"
			"Choice=Off\n"
			"Choice=Shadow|Log only\n"
			"Choice=Auto|On\n"
			"Default=Off\n"
			"\n"
			"[Detail]\n"
			"Kind=Checkbox\n"
			"Label=Detail\n"
			"Default=true\n"
			"EnabledBy=Mode:Off,Shadow,Auto\n"
			"\n"
			"[Extras]\n"
			"Kind=Checkbox\n"
			"Label=Extras\n"
			"Default=false\n"
			"\n"
			"[ExtrasHeading]\n"
			"Kind=Heading\n"
			"Label=Extra settings\n"
			"EnabledBy=Extras\n"
			"\n"
			"[ExtraLevel]\n"
			"Kind=Number\n"
			"Label=Extra level\n"
			"Minimum=1\n"
			"Maximum=9\n"
			"Default=3\n"
			"EnabledBy=Extras\n";

		// Rows in several files, one the DLL's loader ini, for the notes and their order
		constexpr std::string_view FILES_DECLARATION =
			"[OptionsAPI]\n"
			"Format=1\n"
			"Name=Multi\n"
			"Dll=Multi.dll\n"
			"Section=Main\n"
			"\n"
			"[InCopy]\n"
			"Kind=Checkbox\n"
			"Label=In copy\n"
			"File=A.ini\n"
			"Default=true\n"
			"\n"
			"[InNew]\n"
			"Kind=Checkbox\n"
			"Label=In new\n"
			"File=B.ini\n"
			"Default=true\n"
			"\n"
			"[InLoader]\n"
			"Kind=Checkbox\n"
			"Label=In loader\n"
			"File=Multi.ini\n"
			"Default=true\n"
			"\n"
			"[InReadOnly]\n"
			"Kind=Checkbox\n"
			"Label=In read-only\n"
			"File=C.ini\n"
			"Default=true\n"
			"\n"
			"[InUse]\n"
			"Kind=Checkbox\n"
			"Label=In use\n"
			"File=D.ini\n"
			"Default=true\n";

		// What the read-only reasons and notes say, as the player reads them
		constexpr char const* NO_SESSION_REASON = "Mod Options could not start this session, so nothing can be saved. See SC4OptionsAPI.log.";
		constexpr char const* QUEUE_READ_ONLY_REASON = "Pending.ini could not be read at this start, so changes that wait for the game to close cannot be kept until the next start. The Options API page says why.";
		constexpr char const* NEXT_START_TEXT = "Takes effect at the next start.";
		constexpr char const* DEPARTMENT_MONTH_NOTE = "Department of Efficiency reads this at the start of the next game month, and when a city loads.";
	}

	//// Private Functions

	namespace
	{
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
				CHECK(run, problem.weight == ProblemWeight::Ignored || problem.weight == ProblemWeight::Corrected);
			}

			return declaration;
		}

		/** A file the registry read whole. */
		SettingsFileFacts MakePresentFile(std::string const& name, std::string bytes)
		{
			SettingsFileFacts facts;
			facts.name = name;
			facts.path = FOLDER + name;
			facts.isPresent = true;
			facts.isRead = true;
			facts.bytes = std::move(bytes);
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
		SettingsFileFacts MakeMissingWithCopy(std::string const& name, std::string bytes)
		{
			SettingsFileFacts facts = MakeMissingFile(name);
			facts.hasPacnew = true;
			facts.isPacnewRead = true;
			facts.pacnewBytes = std::move(bytes);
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

		/** A queued item for a target file with one edit. */
		PendingItem MakeQueuedItem(std::string const& targetPath, std::string const& section, std::string const& key, std::string const& value)
		{
			PendingItem item;
			item.targetPath = targetPath;
			item.dllPath = FOLDER + std::string("Kinds.dll");
			item.edits.push_back({ section, key, value, NameMatch::IgnoringCase, CommentsAfterValues::Drop });
			return item;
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

		/** A page's row by its ID, ignoring case; checks it is there. A copy, so cases may change it. */
		PageSetting GetSetting(TestRun& run, std::vector<PageSetting> const& settings, std::string_view settingId)
		{
			for (PageSetting const& setting : settings)
			{
				if (setting.role == SettingRole::Declared && IsSameName(setting.id, settingId, NameMatch::IgnoringCase))
				{
					return setting;
				}
			}

			CHECK(run, !"The row is on the page");
			return PageSetting();
		}

		/** The index of a page's row by its ID; the page's size when it is not there. */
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

		/** The page of Kinds.dll for one Kinds.ini, running and known. */
		SettingsPage BuildKindsPage(TestRun& run, std::string bytes)
		{
			Declaration const declaration = ParseText(run, KINDS_DECLARATION, "Kinds.dll");
			return BuildSettingsPage(MakeInput("Kinds", declaration, { MakePresentFile("Kinds.ini", std::move(bytes)) }));
		}

		/** Checks a page's notes against the ones expected, in order, text and severity. */
		void CheckNotes(TestRun& run, std::vector<HostNote> const& notes, std::vector<HostNote> const& expected)
		{
			if (!CHECK_EQUAL(run, notes.size(), expected.size()))
			{
				for (HostNote const& note : notes)
				{
					CHECK_EQUAL(run, note.text, "(listed)");
				}

				return;
			}

			for (size_t index = 0; index < notes.size(); ++index)
			{
				CHECK_EQUAL(run, notes[index].text, expected[index].text);
				CHECK_EQUAL(run, notes[index].severity, expected[index].severity);
			}
		}

		/** MakePageSetting fills every display field from the row and keeps the row. */
		void TestMakePageSetting(TestRun& run)
		{
			Declaration const declaration = ParseText(run, KINDS_DECLARATION, "Kinds.dll");

			run.BeginCase("MakePageSetting: a number with places and a unit");
			DeclaredSetting row = FindRow(run, declaration, "Scale");
			row.unit = "x";
			row.indent = 2;
			row.description = "How large the panels are.";
			row.numberStyle = NumberStyle::Slider;
			PageSetting setting = MakePageSetting(row);
			CHECK_EQUAL(run, setting.id, "Scale");
			CHECK_EQUAL(run, setting.kind, SettingKind::Number);
			CHECK_EQUAL(run, setting.label, "Panel scale");
			CHECK_EQUAL(run, setting.description, "How large the panels are.");
			CHECK_EQUAL(run, setting.indent, 2u);
			CHECK_EQUAL(run, setting.numberStyle, NumberStyle::Slider);
			CHECK_EQUAL(run, setting.minimum, 50);
			CHECK_EQUAL(run, setting.maximum, 300);
			CHECK_EQUAL(run, setting.step, 5);
			CHECK_EQUAL(run, setting.decimals, 2u);
			CHECK_EQUAL(run, setting.unit, "x");
			CHECK_EQUAL(run, setting.defaultValue, "1.00");
			CHECK_EQUAL(run, setting.row.id, "Scale");
			CHECK_EQUAL(run, setting.row.key, "Scale");
			CHECK_EQUAL(run, setting.row.blockedByKeys.size(), 1u);

			// Nothing read yet: no value, no file, the role of a declaration's row
			CHECK_EQUAL(run, setting.value, "");
			CHECK_EQUAL(run, setting.openedValue, "");
			CHECK_EQUAL(run, setting.filePath, "");
			CHECK_EQUAL(run, setting.role, SettingRole::Declared);
			CHECK_EQUAL(run, setting.readOnlyReason, "");

			run.BeginCase("MakePageSetting: a checkbox's words, a choice's items, a text's length");
			setting = MakePageSetting(FindRow(run, declaration, "Enabled"));
			CHECK_EQUAL(run, setting.id, "Enabled");
			CHECK_EQUAL(run, setting.kind, SettingKind::Checkbox);
			CHECK_EQUAL(run, setting.onWord, "on");
			CHECK_EQUAL(run, setting.offWord, "off");
			CHECK_EQUAL(run, setting.defaultValue, "on");
			CHECK_EQUAL(run, setting.row.readOnWords.size(), 2u);

			setting = MakePageSetting(FindRow(run, declaration, "Theme"));
			CHECK_EQUAL(run, setting.choiceStyle, ChoiceStyle::Dropdown);
			if (CHECK_EQUAL(run, setting.items.size(), 2u))
			{
				CHECK_EQUAL(run, setting.items[1].value, "light");
				CHECK_EQUAL(run, setting.items[1].label, "Light");
			}

			setting = MakePageSetting(FindRow(run, declaration, "Limit"));
			CHECK_EQUAL(run, setting.unit, "fps");
			CHECK_EQUAL(run, setting.numberStyle, NumberStyle::Field);
			CHECK_EQUAL(run, setting.items.size(), 2u);
			CHECK_EQUAL(run, setting.defaultValue, "screen");

			setting = MakePageSetting(FindRow(run, declaration, "Caption"));
			CHECK_EQUAL(run, setting.kind, SettingKind::Text);
			CHECK_EQUAL(run, setting.maximumLength, 8u);
			CHECK_EQUAL(run, setting.defaultValue, "Hello");

			setting = MakePageSetting(FindRow(run, declaration, "Zones"));
			CHECK_EQUAL(run, setting.kind, SettingKind::Flags);
			if (CHECK_EQUAL(run, setting.items.size(), 3u))
			{
				CHECK_EQUAL(run, setting.items[1].label, "Shops");
				CHECK_EQUAL(run, setting.items[2].value, "KickOut");
				CHECK_EQUAL(run, setting.items[2].label, "");
			}

			setting = MakePageSetting(FindRow(run, declaration, "Manual"));
			CHECK_EQUAL(run, setting.row.enabledBy.settingId, "Enabled");
			CHECK(run, setting.row.enabledBy.isNegated);
		}

		/** What each kind shows for every value of 4.5. */
		void TestValueStates(TestRun& run)
		{
			run.BeginCase("4.5: readable values of every kind");
			SettingsPage page = BuildKindsPage(run, "[Main]\nEnabled=1\nTheme=Light\nScale=1.5\nLimit=OFF\nCaption=Hi there\nZones=Commercial, residential\n");
			CHECK_EQUAL(run, GetSetting(run, page.settings, "Enabled").value, "on");
			CHECK_EQUAL(run, GetSetting(run, page.settings, "Theme").value, "light");
			CHECK_EQUAL(run, GetSetting(run, page.settings, "Scale").value, "1.50");
			CHECK_EQUAL(run, GetSetting(run, page.settings, "Limit").value, "off");
			CHECK_EQUAL(run, GetSetting(run, page.settings, "Caption").value, "Hi there");
			CHECK_EQUAL(run, GetSetting(run, page.settings, "Zones").value, "Residential,Commercial");
			for (PageSetting const& setting : page.settings)
			{
				CHECK_EQUAL(run, setting.valueNote, "");
				CHECK_EQUAL(run, setting.value, setting.openedValue);
			}

			CheckNotes(run, page.notes, {});
			CHECK(run, !page.hasProblem);

			// Headings and notes store nothing and are shown first, in order
			run.BeginCase("4.5: headings and notes");
			if (CHECK(run, page.settings.size() >= 2))
			{
				CHECK_EQUAL(run, page.settings[0].kind, SettingKind::Heading);
				CHECK_EQUAL(run, page.settings[0].label, "Main settings");
				CHECK_EQUAL(run, page.settings[0].filePath, "");
				CHECK_EQUAL(run, page.settings[0].placeText, "");
				CHECK_EQUAL(run, page.settings[1].kind, SettingKind::Note);
				CHECK_EQUAL(run, page.settings[1].label, "A note about the mod.");
				CHECK(run, !IsSettingEditable(page.settings[0]));
				CHECK(run, !IsSettingChanged(page.settings[1]));
			}

			// Missing keys show WhenMissing, which is the Default without a WhenMissing
			run.BeginCase("4.5: no key");
			page = BuildKindsPage(run, "[Main]\n");
			CHECK_EQUAL(run, GetSetting(run, page.settings, "Enabled").value, "on");
			CHECK_EQUAL(run, GetSetting(run, page.settings, "Theme").value, "dark");
			CHECK_EQUAL(run, GetSetting(run, page.settings, "Scale").value, "1.00");
			CHECK_EQUAL(run, GetSetting(run, page.settings, "Limit").value, "screen");
			CHECK_EQUAL(run, GetSetting(run, page.settings, "Caption").value, "Hello");
			CHECK_EQUAL(run, GetSetting(run, page.settings, "Zones").value, "Residential");
			CHECK(run, !GetSetting(run, page.settings, "Enabled").openedFileKey.isPresent);

			run.BeginCase("4.5: a number beyond the range");
			page = BuildKindsPage(run, "[Main]\nScale=7.5\n");
			PageSetting setting = GetSetting(run, page.settings, "Scale");
			CHECK_EQUAL(run, setting.value, "7.5");
			CHECK_EQUAL(run, setting.valueNote, "Beyond what this menu offers (0.50 to 3.00). It stays until you change it.");
			CHECK_EQUAL(run, setting.readOnlyReason, "");

			run.BeginCase("4.5: a number more precise than the row");
			page = BuildKindsPage(run, "[Main]\nScale=1.005\n");
			setting = GetSetting(run, page.settings, "Scale");
			CHECK_EQUAL(run, setting.value, "1.005");
			CHECK_EQUAL(run, setting.valueNote, "More precise than this menu offers. It stays until you change it.");

			// The value stays the file's, and an entry of its own is selected
			run.BeginCase("4.5: a choice the row does not list");
			page = BuildKindsPage(run, "[Main]\nTheme=dracula\n");
			setting = GetSetting(run, page.settings, "Theme");
			CHECK_EQUAL(run, setting.value, "dracula");
			CHECK_EQUAL(run, setting.valueNote, "");
			if (CHECK_EQUAL(run, setting.items.size(), 3u))
			{
				CHECK_EQUAL(run, setting.items[2].value, "dracula");
				CHECK_EQUAL(run, setting.items[2].label, "Other: dracula");
			}

			CHECK_EQUAL(run, setting.row.items.size(), 2u);
			CHECK(run, IsSettingEditable(setting));
			CHECK(run, !IsSettingChanged(setting));
			setting.value = "dark";
			CHECK(run, IsSettingChanged(setting));

			run.BeginCase("4.5: values the row does not read");
			page = BuildKindsPage(run, "[Main]\nEnabled=maybe\nScale=60 ; note\nTheme=\n");
			setting = GetSetting(run, page.settings, "Enabled");
			CHECK_EQUAL(run, setting.value, "on");
			CHECK_EQUAL(run, setting.valueNote, "The file holds 'maybe', which Kinds does not read. Choose a value to fix it.");
			setting = GetSetting(run, page.settings, "Scale");
			CHECK_EQUAL(run, setting.value, "1.00");
			CHECK_EQUAL(run, setting.valueNote, "The file holds '60 ; note', which Kinds does not read. Choose a value to fix it.");
			setting = GetSetting(run, page.settings, "Theme");
			CHECK_EQUAL(run, setting.value, "dark");
			CHECK_EQUAL(run, setting.valueNote, "The file holds '', which Kinds does not read. Choose a value to fix it.");
			CHECK_EQUAL(run, setting.items.size(), 2u);

			// A name declared without a checkbox is kept; an unknown one makes the row read-only
			run.BeginCase("4.5: flags kept without a checkbox, and an unknown name");
			page = BuildKindsPage(run, "[Main]\nZones=kickout,Residential\n");
			setting = GetSetting(run, page.settings, "Zones");
			CHECK_EQUAL(run, setting.value, "Residential,KickOut");
			CHECK_EQUAL(run, setting.readOnlyReason, "");
			page = BuildKindsPage(run, "[Main]\nZones=Residential,Parks,Farms\n");
			setting = GetSetting(run, page.settings, "Zones");
			CHECK_EQUAL(run, setting.value, "Residential,Parks,Farms");
			CHECK_EQUAL(run, setting.readOnlyReason, "The file lists 'Parks', which this menu does not know, so Mod Options leaves it alone.");
			CHECK(run, !IsSettingEditable(setting));
		}

		/** Every reason a row is read-only, and which comes first. */
		void TestReadOnlyReasons(TestRun& run)
		{
			Declaration const declaration = ParseText(run, KINDS_DECLARATION, "Kinds.dll");
			std::string const bytes = "[Main]\nEnabled=on\nFixed=true\n";

			run.BeginCase("Read-only: nothing when all is well");
			SettingsPage page = BuildSettingsPage(MakeInput("Kinds", declaration, { MakePresentFile("Kinds.ini", bytes) }));
			for (PageSetting const& setting : page.settings)
			{
				CHECK_EQUAL(run, setting.readOnlyReason, "");
			}

			// The session first, then the build, whatever else is wrong
			run.BeginCase("Read-only: no session");
			SettingsPageInput input = MakeInput("Kinds", declaration, { MakePresentFile("Kinds.ini", "[ Main ]\nEnabled=on\n") });
			input.isSessionStarted = false;
			input.isKnownBuild = false;
			page = BuildSettingsPage(input);
			CHECK_EQUAL(run, GetSetting(run, page.settings, "Enabled").readOnlyReason, NO_SESSION_REASON);
			CHECK_EQUAL(run, GetSetting(run, page.settings, "Zones").readOnlyReason, NO_SESSION_REASON);
			CHECK_EQUAL(run, GetSetting(run, page.settings, "Title").readOnlyReason, "");
			CHECK_EQUAL(run, GetSetting(run, page.settings, "About").readOnlyReason, "");

			// A DLL without a version is a build, as the page note says, so the rows never send
			// the player after another version of a DLL that is checked by its hash alone
			run.BeginCase("Read-only: an unknown build");
			input.isSessionStarted = true;
			page = BuildSettingsPage(input);
			CHECK_EQUAL(run, GetSetting(run, page.settings, "Enabled").readOnlyReason, "This build of Kinds is not one SC4 Options API knows.");
			input.versionText = "2.0.0.0";
			page = BuildSettingsPage(input);
			CHECK_EQUAL(run, GetSetting(run, page.settings, "Enabled").readOnlyReason, "This version of Kinds is not one SC4 Options API knows.");

			// The file before anything in it. The registry words a failed read without brackets
			// of its own (DescribeReadFailureInsideBrackets), as the note puts it in brackets.
			run.BeginCase("Read-only: a file that could not be read");
			SettingsFileFacts unread = MakePresentFile("Kinds.ini", "");
			unread.isRead = false;
			unread.readProblem = "the file is in use, error 32";
			page = BuildSettingsPage(MakeInput("Kinds", declaration, { unread }));
			PageSetting setting = GetSetting(run, page.settings, "Enabled");
			CHECK_EQUAL(run, setting.readOnlyReason, "Kinds.ini cannot be read.");
			CHECK_EQUAL(run, setting.value, "on");
			CHECK(run, !setting.openedFileKey.isPresent);
			CHECK_EQUAL(run, setting.filePath, std::string(FOLDER) + "Kinds.ini");

			run.BeginCase("Read-only: over 1 MiB, and UTF-16");
			page = BuildSettingsPage(MakeInput("Kinds", declaration, { MakePresentFile("Kinds.ini", std::string(MAXIMUM_INI_BYTES + 1, 'a')) }));
			CHECK_EQUAL(run, GetSetting(run, page.settings, "Enabled").readOnlyReason, "Kinds.ini is over 1 MiB.");
			page = BuildSettingsPage(MakeInput("Kinds", declaration, { MakePresentFile("Kinds.ini", std::string("\xFF\xFE[\0M\0]\0", 8)) }));
			CHECK_EQUAL(run, GetSetting(run, page.settings, "Enabled").readOnlyReason, "Kinds.ini is saved as UTF-16, which SC4 Options API does not edit.");

			run.BeginCase("Read-only: the read-only attribute");
			SettingsFileFacts readOnly = MakePresentFile("Kinds.ini", bytes);
			readOnly.isReadOnlyAttribute = true;
			page = BuildSettingsPage(MakeInput("Kinds", declaration, { readOnly }));
			setting = GetSetting(run, page.settings, "Enabled");
			CHECK_EQUAL(run, setting.readOnlyReason, "Kinds.ini is read-only.");
			CHECK(run, setting.openedFileKey.isPresent);

			// Access denied on the read names itself as the write refusal it also is; the
			// registry gives it only for a read Windows refused, never with the bytes
			run.BeginCase("Read-only: access denied");
			SettingsFileFacts denied = MakePresentFile("Kinds.ini", "");
			denied.isRead = false;
			denied.isAccessDenied = true;
			denied.readProblem = "access denied, error 5";
			page = BuildSettingsPage(MakeInput("Kinds", declaration, { denied }));
			CHECK_EQUAL(run, GetSetting(run, page.settings, "Enabled").readOnlyReason, "Kinds.ini cannot be written: access denied.");

			run.BeginCase("Read-only: a missing file that cannot be made");
			Declaration never = declaration;
			never.createFile = CreateFileRule::Never;
			page = BuildSettingsPage(MakeInput("Kinds", never, { MakeMissingWithCopy("Kinds.ini", bytes) }));
			CHECK_EQUAL(run, GetSetting(run, page.settings, "Enabled").readOnlyReason, "Kinds.ini is missing.");
			Declaration pacnewOnly = declaration;
			pacnewOnly.createFile = CreateFileRule::PacnewOnly;
			page = BuildSettingsPage(MakeInput("Kinds", pacnewOnly, { MakeMissingFile("Kinds.ini") }));
			CHECK_EQUAL(run, GetSetting(run, page.settings, "Enabled").readOnlyReason, "Kinds.ini is missing.");

			// A copy that cannot be read is no copy
			SettingsFileFacts unreadCopy = MakeMissingWithCopy("Kinds.ini", bytes);
			unreadCopy.isPacnewRead = false;
			page = BuildSettingsPage(MakeInput("Kinds", pacnewOnly, { unreadCopy }));
			CHECK_EQUAL(run, GetSetting(run, page.settings, "Enabled").readOnlyReason, "Kinds.ini is missing.");

			run.BeginCase("Read-only: a missing file that can be made");
			page = BuildSettingsPage(MakeInput("Kinds", pacnewOnly, { MakeMissingWithCopy("Kinds.ini", bytes) }));
			CHECK_EQUAL(run, GetSetting(run, page.settings, "Enabled").readOnlyReason, "");
			page = BuildSettingsPage(MakeInput("Kinds", declaration, { MakeMissingFile("Kinds.ini") }));
			CHECK_EQUAL(run, GetSetting(run, page.settings, "Enabled").readOnlyReason, "");

			run.BeginCase("Read-only: an unusual header");
			page = BuildKindsPage(run, "[ Main ]\nEnabled=on\n");
			CHECK_EQUAL(run, GetSetting(run, page.settings, "Enabled").readOnlyReason, "The [Main] line in Kinds.ini has spaces inside its brackets or text after them, so Kinds may not see that section. Mod Options leaves it alone.");
			page = BuildKindsPage(run, "[Main] ; settings\nEnabled=on\n");
			CHECK_EQUAL(run, GetSetting(run, page.settings, "Theme").readOnlyReason, "The [Main] line in Kinds.ini has spaces inside its brackets or text after them, so Kinds may not see that section. Mod Options leaves it alone.");

			run.BeginCase("Read-only: a duplicate section");
			page = BuildKindsPage(run, "[Main]\nEnabled=on\n[Main]\nTheme=dark\n");
			CHECK_EQUAL(run, GetSetting(run, page.settings, "Theme").readOnlyReason, "Kinds.ini has [Main] more than once, and mods disagree on which counts, so Mod Options leaves it alone.");

			// Only the duplicated key's row
			run.BeginCase("Read-only: a duplicate key");
			page = BuildKindsPage(run, "[Main]\nEnabled=on\nTheme=dark\nenabled=off\nFixed=true\n");
			CHECK_EQUAL(run, GetSetting(run, page.settings, "Enabled").readOnlyReason, "Kinds.ini has Enabled more than once in [Main], and mods disagree on which counts, so Mod Options leaves it alone.");
			CHECK_EQUAL(run, GetSetting(run, page.settings, "Enabled").value, "on");
			CHECK_EQUAL(run, GetSetting(run, page.settings, "Theme").readOnlyReason, "");

			// AddKey=no: a key that is missing, or whose section is, stays missing
			run.BeginCase("Read-only: a key the mod does not want added");
			page = BuildKindsPage(run, "[Main]\nEnabled=on\n");
			CHECK_EQUAL(run, GetSetting(run, page.settings, "Fixed").readOnlyReason, "Kinds.ini has no Fixed, and Kinds does not want it added, so Mod Options leaves it alone.");
			CHECK_EQUAL(run, GetSetting(run, page.settings, "Enabled").readOnlyReason, "");
			page = BuildKindsPage(run, "[Other]\nFixed=true\n");
			CHECK_EQUAL(run, GetSetting(run, page.settings, "Fixed").readOnlyReason, "Kinds.ini has no Fixed, and Kinds does not want it added, so Mod Options leaves it alone.");
			page = BuildKindsPage(run, "[Main]\nfixed=false\n");
			CHECK_EQUAL(run, GetSetting(run, page.settings, "Fixed").readOnlyReason, "");
			CHECK_EQUAL(run, GetSetting(run, page.settings, "Fixed").value, "false");

			// A file made from the declaration leaves such a key out, which the sentence says
			// of the file as the close makes it, since it is not there to hold anything; a
			// copy without the key gives it none either
			page = BuildSettingsPage(MakeInput("Kinds", declaration, { MakeMissingFile("Kinds.ini") }));
			CHECK_EQUAL(run, GetSetting(run, page.settings, "Fixed").readOnlyReason, "Kinds.ini is created without Fixed, and Kinds does not want it added, so Mod Options leaves it alone.");
			page = BuildSettingsPage(MakeInput("Kinds", declaration, { MakeMissingWithCopy("Kinds.ini", "[Main]\nEnabled=on\n") }));
			CHECK_EQUAL(run, GetSetting(run, page.settings, "Fixed").readOnlyReason, "Kinds_sc4pacnew.ini has no Fixed, and Kinds does not want it added, so Mod Options leaves it alone.");
			page = BuildSettingsPage(MakeInput("Kinds", declaration, { MakeMissingWithCopy("Kinds.ini", bytes) }));
			CHECK_EQUAL(run, GetSetting(run, page.settings, "Fixed").readOnlyReason, "");

			run.BeginCase("Read-only: a key that blocks the row");
			page = BuildKindsPage(run, "[Main]\nScale=1.00\nscalefactor=1.2\n");
			CHECK_EQUAL(run, GetSetting(run, page.settings, "Scale").readOnlyReason, "The file sets ScaleFactor for this, so Mod Options leaves it alone.");
			page = BuildKindsPage(run, "[Main]\nScale=1.00\n[Other]\nScaleFactor=1.2\n");
			CHECK_EQUAL(run, GetSetting(run, page.settings, "Scale").readOnlyReason, "");

			// The text is shown with '?' for the bytes that are not UTF-8
			run.BeginCase("Read-only: text that is not UTF-8");
			page = BuildKindsPage(run, "[Main]\nCaption=Caf\xE9\n");
			setting = GetSetting(run, page.settings, "Caption");
			CHECK_EQUAL(run, setting.readOnlyReason, "Kinds.ini holds text here that is not UTF-8, so Mod Options leaves it alone.");
			CHECK_EQUAL(run, setting.value, "Caf?");
			CHECK_EQUAL(run, setting.openedFileKey.value, "Caf\xE9");
			page = BuildKindsPage(run, "[Main]\nCaption=Caf\xC3\xA9\n");
			CHECK_EQUAL(run, GetSetting(run, page.settings, "Caption").readOnlyReason, "");

			// The queue is needed only by rows the close writes
			run.BeginCase("Read-only: the queue cannot be saved");
			input = MakeInput("Kinds", declaration, { MakeMissingFile("Kinds.ini") });
			input.isQueueReadOnly = true;
			page = BuildSettingsPage(input);
			CHECK_EQUAL(run, GetSetting(run, page.settings, "Enabled").readOnlyReason, QUEUE_READ_ONLY_REASON);
			SettingsFileFacts loaderIni = MakePresentFile("Kinds.ini", bytes);
			loaderIni.isLoaderIni = true;
			input = MakeInput("Kinds", declaration, { loaderIni });
			input.isQueueReadOnly = true;
			input.isDllRunning = false;
			page = BuildSettingsPage(input);
			CHECK_EQUAL(run, GetSetting(run, page.settings, "Enabled").readOnlyReason, QUEUE_READ_ONLY_REASON);
			input.isDllRunning = true;
			page = BuildSettingsPage(input);
			CHECK_EQUAL(run, GetSetting(run, page.settings, "Enabled").readOnlyReason, "");
			input = MakeInput("Kinds", declaration, { MakePresentFile("Kinds.ini", bytes) });
			input.isQueueReadOnly = true;
			input.isDllRunning = false;
			page = BuildSettingsPage(input);
			CHECK_EQUAL(run, GetSetting(run, page.settings, "Enabled").readOnlyReason, "");

			// A row the registry gave no file for
			run.BeginCase("Read-only: a file the registry did not give");
			page = BuildSettingsPage(MakeInput("Kinds", declaration, {}));
			CHECK_EQUAL(run, GetSetting(run, page.settings, "Enabled").readOnlyReason, "Kinds.ini cannot be read.");
			CHECK_EQUAL(run, GetSetting(run, page.settings, "Enabled").filePath, "");

			// A row that needs a newer plugin shows its label alone
			run.BeginCase("Read-only: a row that needs a newer plugin");
			Declaration const newer = ParseText(run, "[OptionsAPI]\nFormat=1\nDll=Kinds.dll\nSection=Kinds\n[Later]\nKind=Key\nLabel=Shortcut\n[Level]\nKind=Checkbox\nLabel=Level two\nMinimumLevel=2\nDefault=true\n[Plain]\nKind=Checkbox\nLabel=Plain\nDefault=true\n", "Kinds.dll");
			page = BuildSettingsPage(MakeInput("Kinds", newer, { MakePresentFile("Kinds.ini", "[Kinds]\nLevel=false\n") }));
			if (CHECK_EQUAL(run, page.settings.size(), 3u))
			{
				CHECK_EQUAL(run, page.settings[0].label, "Shortcut");
				CHECK_EQUAL(run, page.settings[0].readOnlyReason, "Needs a newer SC4 Options API.");
				CHECK_EQUAL(run, page.settings[1].label, "Level two");
				CHECK_EQUAL(run, page.settings[1].readOnlyReason, "Needs a newer SC4 Options API.");
				CHECK_EQUAL(run, page.settings[1].value, "");
				CHECK_EQUAL(run, page.settings[1].filePath, "");
				CHECK(run, !IsSettingEditable(page.settings[1]));
				CHECK(run, !IsWaitingForNextStart(page.settings[1]));
				CHECK_EQUAL(run, page.settings[2].readOnlyReason, "");
			}

			CHECK(run, !page.hasProblem);

			// A row under a condition on such a row needs a newer plugin too (4.6), and stays
			// with that reason alone: the condition's row has no value to grey it by, so a
			// checkbox read as off must not add "Needs Level two on."
			run.BeginCase("Read-only: a row whose condition needs a newer plugin");
			Declaration const dependent = ParseText(run, "[OptionsAPI]\nFormat=1\nDll=Kinds.dll\nSection=Kinds\n[Level]\nKind=Checkbox\nLabel=Level two\nMinimumLevel=2\nDefault=true\n[Child]\nKind=Checkbox\nLabel=Child\nDefault=true\nEnabledBy=Level\n[Plain]\nKind=Checkbox\nLabel=Plain\nDefault=true\nEnabledBy=!Child\n", "Kinds.dll");
			page = BuildSettingsPage(MakeInput("Kinds", dependent, { MakePresentFile("Kinds.ini", "[Kinds]\n") }));
			if (CHECK_EQUAL(run, page.settings.size(), 3u))
			{
				CHECK(run, page.settings[1].row.needsNewerPlugin);
				CHECK_EQUAL(run, page.settings[1].row.enabledBy.settingId, "Level");
				CHECK_EQUAL(run, page.settings[1].readOnlyReason, "Needs a newer SC4 Options API.");
				CHECK_EQUAL(run, page.settings[1].greyedReason, "");

				// And so down the chain: a row under that row is one too
				CHECK(run, page.settings[2].row.needsNewerPlugin);
				CHECK_EQUAL(run, page.settings[2].greyedReason, "");
			}
		}

		/** The host notes in their order and severities, and which turn the mod red. */
		void TestNotes(TestRun& run)
		{
			Declaration const declaration = ParseText(run, FILES_DECLARATION, "Multi.dll");

			// One of each note a file can have, with the build and the declaration's, for a
			// DLL that does not run: they come kind by kind, file by file
			run.BeginCase("Notes: every note in its order");
			SettingsFileFacts readOnly = MakePresentFile("C.ini", "[Main]\nInReadOnly=true\n");
			readOnly.isReadOnlyAttribute = true;
			SettingsFileFacts inUse = MakePresentFile("D.ini", "");
			inUse.isRead = false;
			inUse.readProblem = "the file is in use, error 32";
			SettingsFileFacts loaderIni = MakePresentFile("Multi.ini", "\xEF\xBB\xBF[Main]\nInLoader=true\nstray text\n[Admin]\nEnabled=true\n[admin]\n[Main]\n");
			loaderIni.isLoaderIni = true;
			SettingsPageInput input = MakeInput("Multi", declaration, {
				MakeMissingWithCopy("A.ini", "[Main]\nInCopy=false\n"),
				MakeMissingFile("B.ini"),
				loaderIni,
				readOnly,
				inUse,
			});
			input.isDllRunning = false;
			input.isKnownBuild = false;
			input.versionText = "1.3.0.0";
			input.rowsLeftOut = 2;
			input.declarationFileName = "Multi.OptionsAPI.ini";
			input.unusedDeclarationNotes = { "Multi.OptionsAPI_sc4pacnew.ini was not used: line 2, Format: 2 is not a format this plugin reads. See SC4OptionsAPI.log." };
			SettingsPage page = BuildSettingsPage(input);
			CheckNotes(run, page.notes, {
				{ "A.ini is missing, so Multi runs without its settings. sc4pac installed A_sc4pacnew.ini; your changes create A.ini from it when the game closes.", NoteSeverity::Warning },
				{ "B.ini does not exist yet. Your changes create it when the game closes.", NoteSeverity::Information },
				{ "Multi is not running, so changes to it are saved when the game closes.", NoteSeverity::Information },
				{ "C.ini is read-only, so its settings cannot be changed here. Clear its read-only attribute in its Properties to change them.", NoteSeverity::Error },
				{ "D.ini cannot be read (the file is in use, error 32), so its settings cannot be changed here.", NoteSeverity::Error },
				{ "Multi.ini starts with a byte order mark, which some mods cannot read.", NoteSeverity::Warning },
				{ "Multi.ini has a line that is not a setting (line 3). It stays as it is.", NoteSeverity::Information },
				{ "Multi.ini has a section more than once (line 6). Mod Options leaves the settings in it alone.", NoteSeverity::Information },
				{ "2 settings in Multi.OptionsAPI.ini were left out; see SC4OptionsAPI.log.", NoteSeverity::Warning },
				{ "This version of Multi (1.3.0.0) is not one SC4 Options API knows, so its settings are shown but cannot be changed here.", NoteSeverity::Warning },
				{ "Multi.OptionsAPI_sc4pacnew.ini was not used: line 2, Format: 2 is not a format this plugin reads. See SC4OptionsAPI.log.", NoteSeverity::Warning },
			});
			CHECK(run, page.hasProblem);

			// The row's own duplicate is its read-only reason, not a note
			run.BeginCase("Notes: the row's own duplicate section");
			CHECK_EQUAL(run, GetSetting(run, page.settings, "InLoader").readOnlyReason, "This version of Multi is not one SC4 Options API knows.");
			input.isKnownBuild = true;
			page = BuildSettingsPage(input);
			CHECK_EQUAL(run, GetSetting(run, page.settings, "InLoader").readOnlyReason, "Multi.ini has [Main] more than once, and mods disagree on which counts, so Mod Options leaves it alone.");

			// Notes that only explain leave the mod's name as it is
			run.BeginCase("Notes: a copy, a new file, a mark and stray lines are no problem");
			loaderIni.bytes = "\xEF\xBB\xBF[Main]\nInLoader=true\nstray\n1\n2\n3\n4\n5\n6\n";
			input = MakeInput("Multi", declaration, { MakeMissingWithCopy("A.ini", "[Main]\n"), MakeMissingFile("B.ini"), loaderIni });
			input.isDllRunning = false;
			page = BuildSettingsPage(input);
			CheckNotes(run, page.notes, {
				{ "A.ini is missing, so Multi runs without its settings. sc4pac installed A_sc4pacnew.ini; your changes create A.ini from it when the game closes.", NoteSeverity::Warning },
				{ "B.ini does not exist yet. Your changes create it when the game closes.", NoteSeverity::Information },
				{ "Multi is not running, so changes to it are saved when the game closes.", NoteSeverity::Information },
				{ "Multi.ini starts with a byte order mark, which some mods cannot read.", NoteSeverity::Warning },
				{ "Multi.ini has lines that are not settings (line 3, line 4, line 5, line 6, line 7 and 2 more). They stay as they are.", NoteSeverity::Information },
			});
			CHECK(run, !page.hasProblem);

			// The duplicates note counts sections, not lines: one section three times is still
			// one, and two sections twice each are two, which the sentence says in the plural
			run.BeginCase("Notes: one section repeated, and two");
			loaderIni.bytes = "[Main]\nInLoader=true\n[Other]\n[Other]\n[other]\n";
			page = BuildSettingsPage(MakeInput("Multi", declaration, { loaderIni }));
			CheckNotes(run, page.notes, { { "Multi.ini has a section more than once (line 4, line 5). Mod Options leaves the settings in it alone.", NoteSeverity::Information } });
			loaderIni.bytes = "[Main]\nInLoader=true\n[A]\n[B]\n[A]\n[B]\n[A]\n";
			page = BuildSettingsPage(MakeInput("Multi", declaration, { loaderIni }));
			CheckNotes(run, page.notes, { { "Multi.ini has sections more than once (line 5, line 6, line 7). Mod Options leaves the settings in them alone.", NoteSeverity::Information } });

			// Multi's rows read names ignoring case, so [b] repeats [B] to its mod
			loaderIni.bytes = "[Main]\nInLoader=true\n[A]\n[B]\n[A]\n[b]\n";
			page = BuildSettingsPage(MakeInput("Multi", declaration, { loaderIni }));
			CheckNotes(run, page.notes, { { "Multi.ini has sections more than once (line 5, line 6). Mod Options leaves the settings in them alone.", NoteSeverity::Information } });
			CHECK(run, !page.hasProblem);

			// A missing file that cannot be made is a problem, with a copy or without
			run.BeginCase("Notes: a missing file that cannot be made");
			Declaration never = declaration;
			never.createFile = CreateFileRule::Never;
			page = BuildSettingsPage(MakeInput("Multi", never, { MakeMissingWithCopy("A.ini", "[Main]\n") }));
			CheckNotes(run, page.notes, { { "A.ini is missing, and Multi needs the one it ships with. Reinstall Multi to get it back.", NoteSeverity::Error } });
			CHECK(run, page.hasProblem);
			Declaration pacnewOnly = declaration;
			pacnewOnly.createFile = CreateFileRule::PacnewOnly;
			page = BuildSettingsPage(MakeInput("Multi", pacnewOnly, { MakeMissingFile("B.ini") }));
			CheckNotes(run, page.notes, { { "B.ini is missing, and Multi needs the one it ships with. Reinstall Multi to get it back.", NoteSeverity::Error } });
			page = BuildSettingsPage(MakeInput("Multi", pacnewOnly, { MakeMissingWithCopy("A.ini", "[Main]\n") }));
			CHECK_EQUAL(run, page.notes.size(), 1u);
			CHECK(run, !page.hasProblem);

			// A loader ini's copy whose [Admin] hides behind a mark cannot be what the file is
			// made from, so the declaration makes it, or nothing does
			run.BeginCase("Notes: a loader ini's copy that is not usable");
			SettingsFileFacts loaderCopy = MakeMissingWithCopy("Multi.ini", "\xEF\xBB\xBF[Admin]\nEnabled=true\n[Main]\nInLoader=false\n");
			loaderCopy.isLoaderIni = true;
			page = BuildSettingsPage(MakeInput("Multi", declaration, { loaderCopy }));
			CheckNotes(run, page.notes, { { "Multi.ini does not exist yet. Your changes create it when the game closes.", NoteSeverity::Information } });
			CHECK_EQUAL(run, GetSetting(run, page.settings, "InLoader").value, "false");
			page = BuildSettingsPage(MakeInput("Multi", pacnewOnly, { loaderCopy }));
			CheckNotes(run, page.notes, { { "Multi.ini is missing, and Multi needs the one it ships with. Reinstall Multi to get it back.", NoteSeverity::Error } });

			run.BeginCase("Notes: files that cannot be read or written");
			SettingsFileFacts denied = MakePresentFile("A.ini", "");
			denied.isRead = false;
			denied.isAccessDenied = true;
			SettingsFileFacts unknown = MakePresentFile("B.ini", "");
			unknown.isRead = false;
			page = BuildSettingsPage(MakeInput("Multi", declaration, {
				denied,
				unknown,
				MakePresentFile("Multi.ini", std::string(MAXIMUM_INI_BYTES + 1, ' ')),
				MakePresentFile("C.ini", std::string("[\0", 2)),
			}));
			CheckNotes(run, page.notes, {
				{ "A.ini cannot be written: access denied. Move the mod to Documents\\SimCity 4\\Plugins, or fix the folder's permissions.", NoteSeverity::Error },
				{ "B.ini cannot be read, so its settings cannot be changed here.", NoteSeverity::Error },
				{ "Multi.ini is over 1 MiB. Its settings cannot be changed here.", NoteSeverity::Error },
				{ "C.ini is saved as UTF-16, which SC4 Options API does not edit. Its settings cannot be changed here.", NoteSeverity::Error },
			});
			CHECK(run, page.hasProblem);

			// The loader ini also holds the switch, which the same problem stops, so one
			// sentence says both and the window leaves out the switch's own note; the rows
			// keep their short reasons
			run.BeginCase("Notes: a loader ini that cannot be read or written");
			SettingsFileFacts loaderReadOnly = MakePresentFile("Multi.ini", "[Main]\nInLoader=true\n");
			loaderReadOnly.isLoaderIni = true;
			loaderReadOnly.isReadOnlyAttribute = true;
			page = BuildSettingsPage(MakeInput("Multi", declaration, { loaderReadOnly }));
			CheckNotes(run, page.notes, { { "Multi.ini is read-only, so its settings cannot be changed and the mod cannot be switched here. Clear its read-only attribute in its Properties to change them.", NoteSeverity::Error } });
			CHECK_EQUAL(run, GetSetting(run, page.settings, "InLoader").readOnlyReason, "Multi.ini is read-only.");
			CHECK(run, page.hasProblem);

			SettingsFileFacts loaderInUse = MakePresentFile("Multi.ini", "");
			loaderInUse.isLoaderIni = true;
			loaderInUse.isRead = false;
			loaderInUse.readProblem = "the file is in use, error 32";
			page = BuildSettingsPage(MakeInput("Multi", declaration, { loaderInUse }));
			CheckNotes(run, page.notes, { { "Multi.ini cannot be read (the file is in use, error 32), so its settings cannot be changed and the mod cannot be switched here.", NoteSeverity::Error } });
			loaderInUse.readProblem.clear();
			page = BuildSettingsPage(MakeInput("Multi", declaration, { loaderInUse }));
			CheckNotes(run, page.notes, { { "Multi.ini cannot be read, so its settings cannot be changed and the mod cannot be switched here.", NoteSeverity::Error } });

			SettingsFileFacts loaderDenied = loaderInUse;
			loaderDenied.isAccessDenied = true;
			loaderDenied.readProblem = "access denied, error 5";
			page = BuildSettingsPage(MakeInput("Multi", declaration, { loaderDenied }));
			CheckNotes(run, page.notes, { { "Multi.ini cannot be written: access denied, so its settings cannot be changed and the mod cannot be switched here. Move the mod to Documents\\SimCity 4\\Plugins, or fix the folder's permissions.", NoteSeverity::Error } });

			SettingsFileFacts loaderLarge = MakePresentFile("Multi.ini", std::string(MAXIMUM_INI_BYTES + 1, ' '));
			loaderLarge.isLoaderIni = true;
			page = BuildSettingsPage(MakeInput("Multi", declaration, { loaderLarge }));
			CheckNotes(run, page.notes, { { "Multi.ini is over 1 MiB, so its settings cannot be changed and the mod cannot be switched here.", NoteSeverity::Error } });

			SettingsFileFacts loaderUtf16 = MakePresentFile("Multi.ini", std::string("\xFF\xFE[\0M\0]\0", 8));
			loaderUtf16.isLoaderIni = true;
			page = BuildSettingsPage(MakeInput("Multi", declaration, { loaderUtf16 }));
			CheckNotes(run, page.notes, { { "Multi.ini is saved as UTF-16, which SC4 Options API does not edit, so its settings cannot be changed and the mod cannot be switched here.", NoteSeverity::Error } });
			CHECK_EQUAL(run, GetSetting(run, page.settings, "InLoader").readOnlyReason, "Multi.ini is saved as UTF-16, which SC4 Options API does not edit.");

			// SC4 Options API's own DLL has no switch, though SC4OptionsAPI.ini is its loader
			// ini by name, so its note speaks of the settings alone
			run.BeginCase("Notes: SC4 Options API's own ini");
			Declaration const own = ParseText(run, "[OptionsAPI]\nFormat=1\nName=SC4 Options API\nDll=SC4OptionsAPI.dll\nFile=SC4OptionsAPI.ini\nSection=Logging\n[LogLevel]\nKind=Checkbox\nLabel=Log\nDefault=true\n", "SC4OptionsAPI.dll");
			SettingsFileFacts ownIni = MakePresentFile("SC4OptionsAPI.ini", "[Logging]\nLogLevel=true\n");
			ownIni.isLoaderIni = true;
			ownIni.isReadOnlyAttribute = true;
			page = BuildSettingsPage(MakeInput("SC4 Options API", own, { ownIni }));
			CheckNotes(run, page.notes, { { "SC4OptionsAPI.ini is read-only, so its settings cannot be changed here. Clear its read-only attribute in its Properties to change them.", NoteSeverity::Error } });
			Declaration ownOtherCase = own;
			ownOtherCase.dll = "sc4optionsapi.DLL";
			page = BuildSettingsPage(MakeInput("SC4 Options API", ownOtherCase, { ownIni }));
			CheckNotes(run, page.notes, { { "SC4OptionsAPI.ini is read-only, so its settings cannot be changed here. Clear its read-only attribute in its Properties to change them.", NoteSeverity::Error } });

			// A running DLL's loader ini is written at once, so no note says otherwise
			run.BeginCase("Notes: a running DLL's loader ini");
			loaderIni = MakePresentFile("Multi.ini", "[Main]\nInLoader=true\n");
			loaderIni.isLoaderIni = true;
			page = BuildSettingsPage(MakeInput("Multi", declaration, { loaderIni }));
			CheckNotes(run, page.notes, {});

			run.BeginCase("Notes: the built-in entry's rows left out, one of them");
			input = MakeInput("Multi", declaration, {});
			input.rowsLeftOut = 1;
			page = BuildSettingsPage(input);
			CheckNotes(run, page.notes, { { "1 setting of SC4 Options API's entry for Multi was left out; see SC4OptionsAPI.log.", NoteSeverity::Warning } });
			CHECK(run, page.hasProblem);
			input.declarationFileName = "Multi.OptionsAPI.ini";
			page = BuildSettingsPage(input);
			CheckNotes(run, page.notes, { { "1 setting in Multi.OptionsAPI.ini was left out; see SC4OptionsAPI.log.", NoteSeverity::Warning } });
			input.rowsLeftOut = 3;
			input.declarationFileName.clear();
			page = BuildSettingsPage(input);
			CheckNotes(run, page.notes, { { "3 settings of SC4 Options API's entry for Multi were left out; see SC4OptionsAPI.log.", NoteSeverity::Warning } });

			run.BeginCase("Notes: a build without a version");
			input = MakeInput("Multi", declaration, {});
			input.isKnownBuild = false;
			page = BuildSettingsPage(input);
			CheckNotes(run, page.notes, { { "This build of Multi is not one SC4 Options API knows, so its settings are shown but cannot be changed here.", NoteSeverity::Warning } });
			CHECK(run, page.hasProblem);

			run.BeginCase("Notes: a declaration file not used");
			input = MakeInput("Multi", declaration, {});
			input.unusedDeclarationNotes = { "First.", "Second." };
			page = BuildSettingsPage(input);
			CheckNotes(run, page.notes, { { "First.", NoteSeverity::Warning }, { "Second.", NoteSeverity::Warning } });
			CHECK(run, page.hasProblem);

			// A newer level shows no rows, and nothing about files or a build that it would not
			// show anyway
			run.BeginCase("Notes: a declaration that needs a newer plugin");
			Declaration const newer = ParseText(run, "[OptionsAPI]\nFormat=1\nDll=Multi.dll\nMinimumLevel=2\n[Row]\nKind=Checkbox\nLabel=Row\nDefault=true\n", "Multi.dll");
			CHECK(run, newer.needsNewerPlugin);
			input = MakeInput("Multi", newer, { MakeMissingFile("Multi.ini") });
			input.isKnownBuild = false;
			input.unusedDeclarationNotes = { "Unused." };
			page = BuildSettingsPage(input);
			CheckNotes(run, page.notes, { { "These settings need a newer SC4 Options API.", NoteSeverity::Warning }, { "Unused.", NoteSeverity::Warning } });
			CHECK(run, page.settings.empty());
			CHECK(run, page.hasProblem);
		}

		/** The queue's value is shown over the file's; the file's key is kept as the file held it. */
		void TestQueuedValues(TestRun& run)
		{
			Declaration const declaration = ParseText(run, KINDS_DECLARATION, "Kinds.dll");
			std::string const path = std::string(FOLDER) + "Kinds.ini";

			run.BeginCase("Queue: the queued value over the file's");
			SettingsPageInput input = MakeInput("Kinds", declaration, { MakePresentFile("Kinds.ini", "[Main]\nEnabled=on ; old\nScale=9\n") });
			input.queuedItems.push_back(MakeQueuedItem("c:\\games\\simcity 4\\plugins\\KINDS.INI", "main", "ENABLED", "off"));
			input.queuedItems.back().edits.push_back({ "Main", "Scale", "2.00", NameMatch::IgnoringCase, CommentsAfterValues::Drop });
			SettingsPage page = BuildSettingsPage(input);
			PageSetting setting = GetSetting(run, page.settings, "Enabled");
			CHECK_EQUAL(run, setting.value, "off");
			CHECK_EQUAL(run, setting.openedValue, "off");
			CHECK(run, setting.openedFileKey.isPresent);
			CHECK_EQUAL(run, setting.openedFileKey.value, "on ; old");
			CHECK(run, !IsSettingChanged(setting));

			// The note speaks of the file's value, which the queue replaced
			setting = GetSetting(run, page.settings, "Scale");
			CHECK_EQUAL(run, setting.value, "2.00");
			CHECK_EQUAL(run, setting.valueNote, "");
			CHECK_EQUAL(run, setting.openedFileKey.value, "9");

			// Another file's item, or another key, changes nothing
			run.BeginCase("Queue: another file's item");
			input.queuedItems = { MakeQueuedItem(std::string(FOLDER) + "Other.ini", "Main", "Enabled", "off") };
			page = BuildSettingsPage(input);
			CHECK_EQUAL(run, GetSetting(run, page.settings, "Enabled").value, "on");
			CHECK_EQUAL(run, GetSetting(run, page.settings, "Scale").valueNote, "Beyond what this menu offers (0.50 to 3.00). It stays until you change it.");

			// Keys compare under the row's match, SC4AutoSave's with case, and the queue holds
			// its edits under the rows' rules, as MakeRowEdit makes them and the window aligns an
			// older item before any page is built (AlignQueuedEdits). An edit spelled in
			// another case is then another key: the close adds it as a line of its own, which
			// SC4AutoSave never reads, so the page shows the file's value, as the mod will read.
			run.BeginCase("Queue: keys under the row's match");
			Declaration const autoSave = ParseText(run, AUTO_SAVE_DECLARATION, "SC4AutoSave.dll");
			input = MakeInput("SC4AutoSave", autoSave, { MakePresentFile("SC4AutoSave.ini", "[AutoSave]\nIntervalInMinutes=30\nFastSave=1\nIgnoreTimePaused=1\nLogSaveEvents=0\n") });
			PendingItem autoSaveItem;
			autoSaveItem.targetPath = std::string(FOLDER) + "SC4AutoSave.ini";
			autoSaveItem.dllPath = std::string(FOLDER) + "SC4AutoSave.dll";
			autoSaveItem.edits.push_back({ "AutoSave", "IntervalInMinutes", "60", NameMatch::WithCase, CommentsAfterValues::Drop });
			autoSaveItem.edits.push_back({ "AutoSave", "FastSave", "false", NameMatch::WithCase, CommentsAfterValues::Drop });
			autoSaveItem.edits.push_back({ "AutoSave", "ignoretimepaused", "false", NameMatch::WithCase, CommentsAfterValues::Drop });
			input.queuedItems.push_back(autoSaveItem);
			page = BuildSettingsPage(input);
			CHECK_EQUAL(run, GetSetting(run, page.settings, "IntervalInMinutes").value, "60");
			CHECK_EQUAL(run, GetSetting(run, page.settings, "IntervalInMinutes").openedFileKey.value, "30");
			CHECK_EQUAL(run, GetSetting(run, page.settings, "FastSave").value, "false");
			CHECK_EQUAL(run, GetSetting(run, page.settings, "FastSave").openedFileKey.value, "1");
			CHECK_EQUAL(run, GetSetting(run, page.settings, "IgnoreTimePaused").value, "true");

			// The section too: [autosave] is another section to SC4AutoSave
			input.queuedItems.front().edits = { { "autosave", "IntervalInMinutes", "60", NameMatch::WithCase, CommentsAfterValues::Drop } };
			page = BuildSettingsPage(input);
			CHECK_EQUAL(run, GetSetting(run, page.settings, "IntervalInMinutes").value, "30");

			// An item an earlier session left under other rules (a declaration changed since)
			// is aligned to the rows before the page is built, as the window does at the
			// opening: the close then replaces IntervalInMinutes in place, and the page shows
			// that value rather than the file's
			run.BeginCase("Queue: an older item aligned to the rows");
			PendingItem olderItem;
			olderItem.targetPath = std::string(FOLDER) + "SC4AutoSave.ini";
			olderItem.dllPath = std::string(FOLDER) + "SC4AutoSave.dll";
			olderItem.edits.push_back({ "autosave", "intervalinminutes", "60", NameMatch::IgnoringCase, CommentsAfterValues::Drop });
			CHECK(run, AlignQueuedEdits(olderItem, autoSave));
			input.queuedItems = { olderItem };
			page = BuildSettingsPage(input);
			CHECK_EQUAL(run, GetSetting(run, page.settings, "IntervalInMinutes").value, "60");
			CHECK_EQUAL(run, GetSetting(run, page.settings, "IntervalInMinutes").openedFileKey.value, "30");
			CHECK(run, !IsSettingChanged(GetSetting(run, page.settings, "IntervalInMinutes")));

			// A missing file: the copy's value under the queue's, and no key from either
			run.BeginCase("Queue: a missing file with a copy");
			input = MakeInput("Kinds", declaration, { MakeMissingWithCopy("Kinds.ini", "[Main]\nEnabled=0\nTheme=light\n") });
			input.queuedItems.push_back(MakeQueuedItem(path, "Main", "Enabled", "on"));
			page = BuildSettingsPage(input);
			setting = GetSetting(run, page.settings, "Enabled");
			CHECK_EQUAL(run, setting.value, "on");
			CHECK(run, !setting.openedFileKey.isPresent);
			CHECK_EQUAL(run, setting.openedFileKey.value, "");
			setting = GetSetting(run, page.settings, "Theme");
			CHECK_EQUAL(run, setting.value, "light");
			CHECK(run, !setting.openedFileKey.isPresent);
			CHECK_EQUAL(run, setting.filePath, path);
		}

		/** The host "Create X.ini with the settings below" row of a FileRequired page (6.3). */
		void TestCreateFileRow(TestRun& run)
		{
			Declaration const autoSave = ParseText(run, AUTO_SAVE_DECLARATION, "SC4AutoSave.dll");
			std::string const path = std::string(FOLDER) + "SC4AutoSave.ini";

			run.BeginCase("CreateFile: a missing file with sc4pac's copy");
			SettingsPageInput input = MakeInput("SC4AutoSave", autoSave, { MakeMissingWithCopy("SC4AutoSave.ini", "[AutoSave]\nIntervalInMinutes=20\nFastSave=0\nIgnoreTimePaused=1\nLogSaveEvents=0\n") });
			SettingsPage page = BuildSettingsPage(input);
			if (CHECK_EQUAL(run, page.settings.size(), 4u))
			{
				PageSetting createFile = page.settings[0];
				CHECK_EQUAL(run, createFile.role, SettingRole::CreateFileRow);
				CHECK_EQUAL(run, createFile.kind, SettingKind::Checkbox);
				CHECK_EQUAL(run, createFile.id, "");
				CHECK_EQUAL(run, createFile.label, "Create SC4AutoSave.ini with the settings below");
				CHECK_EQUAL(run, createFile.description, "SC4AutoSave does not run without SC4AutoSave.ini. Ticked, Accept creates it when the game closes, from sc4pac's copy when there is one.");
				CHECK_EQUAL(run, createFile.onWord, "true");
				CHECK_EQUAL(run, createFile.offWord, "false");
				CHECK(run, createFile.isNextStart);
				CHECK_EQUAL(run, createFile.effectText, "Takes effect at the next start: SC4AutoSave.ini is created when the game closes.");
				CHECK_EQUAL(run, createFile.filePath, path);
				CHECK_EQUAL(run, createFile.value, "false");
				CHECK_EQUAL(run, createFile.openedValue, "false");
				CHECK_EQUAL(run, createFile.readOnlyReason, "");
				CHECK(run, IsSettingEditable(createFile));
				CHECK(run, !IsSettingChanged(createFile));
				CHECK(run, !IsWaitingForNextStart(createFile));

				// Ticked, it is a change, but never a value waiting for the next start
				createFile.value = IsCheckboxOn(createFile) ? createFile.offWord : createFile.onWord;
				CHECK_EQUAL(run, createFile.value, "true");
				CHECK(run, IsSettingChanged(createFile));
				CHECK(run, !IsWaitingForNextStart(createFile));
				CHECK_EQUAL(run, page.settings[1].id, "IntervalInMinutes");
				CHECK_EQUAL(run, page.settings[1].value, "20");
			}

			CheckNotes(run, page.notes, { { "SC4AutoSave.ini is missing, so SC4AutoSave runs without its settings. sc4pac installed SC4AutoSave_sc4pacnew.ini; your changes create SC4AutoSave.ini from it when the game closes.", NoteSeverity::Warning } });
			CHECK(run, !page.hasProblem);

			run.BeginCase("CreateFile: ticked by an earlier Accept");
			PendingItem requested;
			requested.targetPath = path;
			requested.source = CreationSource::Pacnew;
			requested.isCreationRequested = true;
			input.queuedItems.push_back(requested);
			page = BuildSettingsPage(input);
			if (CHECK(run, !page.settings.empty()))
			{
				CHECK_EQUAL(run, page.settings[0].value, "true");
				CHECK_EQUAL(run, page.settings[0].openedValue, "true");
				CHECK(run, !IsSettingChanged(page.settings[0]));
			}

			// From the declaration when there is no copy
			run.BeginCase("CreateFile: a missing file without a copy");
			page = BuildSettingsPage(MakeInput("SC4AutoSave", autoSave, { MakeMissingFile("SC4AutoSave.ini") }));
			if (CHECK(run, !page.settings.empty()))
			{
				CHECK_EQUAL(run, page.settings[0].role, SettingRole::CreateFileRow);
				CHECK_EQUAL(run, page.settings[0].effectText, "Takes effect at the next start: SC4AutoSave.ini is created when the game closes.");
			}

			// Read-only with the page: no session, an unknown build, a queue that cannot be saved
			run.BeginCase("CreateFile: read-only");
			input = MakeInput("SC4AutoSave", autoSave, { MakeMissingFile("SC4AutoSave.ini") });
			input.isQueueReadOnly = true;
			page = BuildSettingsPage(input);
			if (CHECK(run, !page.settings.empty()))
			{
				CHECK_EQUAL(run, page.settings[0].readOnlyReason, QUEUE_READ_ONLY_REASON);
				CHECK(run, !IsSettingEditable(page.settings[0]));
			}

			// In the page note's words: a version when the DLL has one, else a build
			input.isKnownBuild = false;
			page = BuildSettingsPage(input);
			if (CHECK(run, !page.settings.empty()))
			{
				CHECK_EQUAL(run, page.settings[0].readOnlyReason, "This build of SC4AutoSave is not one SC4 Options API knows.");
			}

			input.versionText = "1.3.0.0";
			page = BuildSettingsPage(input);
			if (CHECK(run, !page.settings.empty()))
			{
				CHECK_EQUAL(run, page.settings[0].readOnlyReason, "This version of SC4AutoSave is not one SC4 Options API knows.");
			}

			input.isSessionStarted = false;
			page = BuildSettingsPage(input);
			if (CHECK(run, !page.settings.empty()))
			{
				CHECK_EQUAL(run, page.settings[0].readOnlyReason, NO_SESSION_REASON);
			}

			// None for a file that is there, a page that does not require it, or a file that
			// cannot be made
			run.BeginCase("CreateFile: no row");
			page = BuildSettingsPage(MakeInput("SC4AutoSave", autoSave, { MakePresentFile("SC4AutoSave.ini", "[AutoSave]\n") }));
			CHECK_EQUAL(run, page.settings.size(), 3u);
			for (PageSetting const& setting : page.settings)
			{
				CHECK_EQUAL(run, setting.role, SettingRole::Declared);
			}

			Declaration optional = autoSave;
			optional.isFileRequired = false;
			page = BuildSettingsPage(MakeInput("SC4AutoSave", optional, { MakeMissingFile("SC4AutoSave.ini") }));
			CHECK_EQUAL(run, page.settings.size(), 3u);

			Declaration const department = ParseText(run, DEPARTMENT_DECLARATION, "DepartmentEfficiency.dll");
			page = BuildSettingsPage(MakeInput("Department of Efficiency", department, { MakeMissingFile("DepartmentEfficiency.ini") }));
			CHECK_EQUAL(run, page.settings.front().role, SettingRole::Declared);
			CheckNotes(run, page.notes, { { "DepartmentEfficiency.ini is missing, and Department of Efficiency needs the one it ships with. Reinstall Department of Efficiency to get it back.", NoteSeverity::Error } });
			for (PageSetting const& setting : page.settings)
			{
				bool const isStoring = setting.kind != SettingKind::Heading && setting.kind != SettingKind::Note;
				CHECK_EQUAL(run, setting.readOnlyReason, isStoring ? "DepartmentEfficiency.ini is missing." : "");
			}

			// PacnewOnly with the copy is made from it, so DoE gets the row
			page = BuildSettingsPage(MakeInput("Department of Efficiency", department, { MakeMissingWithCopy("DepartmentEfficiency.ini", "[AutoFinance]\nMode=Auto\n") }));
			if (CHECK(run, !page.settings.empty()))
			{
				CHECK_EQUAL(run, page.settings[0].role, SettingRole::CreateFileRow);
				CHECK_EQUAL(run, page.settings[0].label, "Create DepartmentEfficiency.ini with the settings below");
			}
		}

		/** isNextStart and the effect line in each case of 2.4 and 6.3. */
		void TestEffects(TestRun& run)
		{
			Declaration const declaration = ParseText(run, EFFECTS_DECLARATION, "Effects.dll");
			std::string const bytes = "[Main]\nLater=true\nLaterNoted=true\nLive=true\nLiveNoted=true\n";

			run.BeginCase("Effect: a running DLL's file written now");
			SettingsPage page = BuildSettingsPage(MakeInput("Effects", declaration, { MakePresentFile("Effects.ini", bytes) }));
			PageSetting setting = GetSetting(run, page.settings, "Later");
			CHECK(run, setting.isNextStart);
			CHECK_EQUAL(run, setting.effectText, NEXT_START_TEXT);
			CHECK_EQUAL(run, setting.placeText, "Saved in Effects.ini, [Main], Later.");
			setting = GetSetting(run, page.settings, "LaterNoted");
			CHECK(run, setting.isNextStart);
			CHECK_EQUAL(run, setting.effectText, "Read when a city loads.");
			setting = GetSetting(run, page.settings, "Live");
			CHECK(run, !setting.isNextStart);
			CHECK_EQUAL(run, setting.effectText, "");
			setting = GetSetting(run, page.settings, "LiveNoted");
			CHECK(run, !setting.isNextStart);
			CHECK_EQUAL(run, setting.effectText, "Applied at once.");

			// A Now row waits for the next start when its mod is not there to hear it, and its
			// note, which says how the running mod takes the change, gives way to the plain
			// sentence; a NextStart row's note still says when the mod reads it
			run.BeginCase("Effect: a DLL that does not run");
			SettingsPageInput input = MakeInput("Effects", declaration, { MakePresentFile("Effects.ini", bytes) });
			input.isDllRunning = false;
			page = BuildSettingsPage(input);
			setting = GetSetting(run, page.settings, "Live");
			CHECK(run, setting.isNextStart);
			CHECK_EQUAL(run, setting.effectText, NEXT_START_TEXT);
			setting = GetSetting(run, page.settings, "LiveNoted");
			CHECK(run, setting.isNextStart);
			CHECK_EQUAL(run, setting.effectText, NEXT_START_TEXT);
			setting = GetSetting(run, page.settings, "LaterNoted");
			CHECK(run, setting.isNextStart);
			CHECK_EQUAL(run, setting.effectText, "Read when a city loads.");
			CheckNotes(run, page.notes, {});

			// The close writes the loader ini of a DLL that does not run, whatever the row says
			run.BeginCase("Effect: the loader ini of a DLL that does not run");
			SettingsFileFacts loaderIni = MakePresentFile("Effects.ini", bytes);
			loaderIni.isLoaderIni = true;
			input = MakeInput("Effects", declaration, { loaderIni });
			input.isDllRunning = false;
			page = BuildSettingsPage(input);
			for (char const* const settingId : { "Later", "LaterNoted", "Live", "LiveNoted" })
			{
				setting = GetSetting(run, page.settings, settingId);
				CHECK(run, setting.isNextStart);
				CHECK_EQUAL(run, setting.effectText, "Takes effect at the next start: Effects.ini is written when the game closes.");
			}

			CheckNotes(run, page.notes, { { "Effects is not running, so changes to it are saved when the game closes.", NoteSeverity::Information } });

			run.BeginCase("Effect: the loader ini of a running DLL");
			input.isDllRunning = true;
			page = BuildSettingsPage(input);
			CHECK(run, !GetSetting(run, page.settings, "Live").isNextStart);
			CHECK_EQUAL(run, GetSetting(run, page.settings, "Later").effectText, NEXT_START_TEXT);

			run.BeginCase("Effect: a file the close creates");
			page = BuildSettingsPage(MakeInput("Effects", declaration, { MakeMissingFile("Effects.ini") }));
			for (char const* const settingId : { "Later", "LaterNoted", "Live", "LiveNoted" })
			{
				setting = GetSetting(run, page.settings, settingId);
				CHECK(run, setting.isNextStart);
				CHECK_EQUAL(run, setting.effectText, "Takes effect at the next start: Effects.ini is created when the game closes.");
			}

			page = BuildSettingsPage(MakeInput("Effects", declaration, { MakeMissingWithCopy("Effects.ini", "[Main]\nLive=false\n") }));
			setting = GetSetting(run, page.settings, "Live");
			CHECK_EQUAL(run, setting.effectText, "Takes effect at the next start: Effects.ini is created when the game closes.");
			CHECK_EQUAL(run, setting.value, "false");
		}

		/** DoE's reserves fall back to ReservePercent while their own key is missing (2.3). */
		void TestWhenMissingKey(TestRun& run)
		{
			Declaration const department = ParseText(run, DEPARTMENT_DECLARATION, "DepartmentEfficiency.dll");

			run.BeginCase("WhenMissingKey: the shared reserve");
			SettingsPage page = BuildSettingsPage(MakeInput("Department of Efficiency", department, { MakePresentFile("DepartmentEfficiency.ini", "[AutoFinance]\nMode=Auto\nReservePercent=7\n") }));
			PageSetting setting = GetSetting(run, page.settings, "EducationReserve");
			CHECK_EQUAL(run, setting.value, "7");
			CHECK(run, !setting.openedFileKey.isPresent);
			CHECK_EQUAL(run, setting.placeText, "Saved in DepartmentEfficiency.ini, [AutoFinance], EducationReservePercent.");
			CHECK_EQUAL(run, setting.effectText, DEPARTMENT_MONTH_NOTE);
			CHECK(run, !setting.isNextStart);

			run.BeginCase("WhenMissingKey: the family's own key wins");
			page = BuildSettingsPage(MakeInput("Department of Efficiency", department, { MakePresentFile("DepartmentEfficiency.ini", "[AutoFinance]\nMode=Auto\nReservePercent=7\nEducationReservePercent=12\n") }));
			setting = GetSetting(run, page.settings, "EducationReserve");
			CHECK_EQUAL(run, setting.value, "12");
			CHECK_EQUAL(run, setting.openedFileKey.value, "12");

			// With case, as DoE's [AutoFinance] reads; an unreadable fallback leaves WhenMissing
			run.BeginCase("WhenMissingKey: neither key, or one the row does not read");
			page = BuildSettingsPage(MakeInput("Department of Efficiency", department, { MakePresentFile("DepartmentEfficiency.ini", "[AutoFinance]\nMode=Auto\nreservepercent=7\n") }));
			CHECK_EQUAL(run, GetSetting(run, page.settings, "EducationReserve").value, "5");
			page = BuildSettingsPage(MakeInput("Department of Efficiency", department, { MakePresentFile("DepartmentEfficiency.ini", "[AutoFinance]\nMode=Auto\nReservePercent=80\n") }));
			CHECK_EQUAL(run, GetSetting(run, page.settings, "EducationReserve").value, "5");

			// The factor spelling blocks the percent row (2.5)
			run.BeginCase("BlockedByKey: DoE's factor spelling");
			page = BuildSettingsPage(MakeInput("Department of Efficiency", department, { MakePresentFile("DepartmentEfficiency.ini", "[UtilityResearch]\nEnabled=true\nMode=Auto\nAutoPower=true\nPowerReserve=1.20\n") }));
			setting = GetSetting(run, page.settings, "PowerReserve");
			CHECK_EQUAL(run, setting.readOnlyReason, "The file sets PowerReserve for this, so Mod Options leaves it alone.");
			CHECK_EQUAL(run, setting.value, "20");
		}

		/** EnabledBy: chains, negation and choices, and the reasons (2.5). */
		void TestGreying(TestRun& run)
		{
			Declaration const department = ParseText(run, DEPARTMENT_DECLARATION, "DepartmentEfficiency.dll");

			// Mode off greys the family, and the reserve takes its parent's reason
			run.BeginCase("Greying: a chain from a choice");
			SettingsPage page = BuildSettingsPage(MakeInput("Department of Efficiency", department, { MakePresentFile("DepartmentEfficiency.ini", "[AutoFinance]\nMode=Off\n[UtilityResearch]\nEnabled=true\nMode=Shadow\nAutoPower=false\n") }));
			CHECK_EQUAL(run, GetSetting(run, page.settings, "FinanceMode").greyedReason, "");
			CHECK_EQUAL(run, GetSetting(run, page.settings, "Education").greyedReason, "Needs Mode set to Log only or On.");
			CHECK_EQUAL(run, GetSetting(run, page.settings, "EducationReserve").greyedReason, "Needs Mode set to Log only or On.");
			CHECK(run, !IsSettingEditable(GetSetting(run, page.settings, "Education")));

			// One value, the label of the choice's item
			run.BeginCase("Greying: one value of a choice");
			CHECK_EQUAL(run, GetSetting(run, page.settings, "UnifiedAuto").greyedReason, "Needs Mode set to On.");
			CHECK_EQUAL(run, GetSetting(run, page.settings, "AutoPower").greyedReason, "");
			CHECK_EQUAL(run, GetSetting(run, page.settings, "PowerReserve").greyedReason, "Needs Manage power on.");

			// A change of a value, then a refresh, lifts the grey and moves it
			run.BeginCase("Greying: after a change");
			size_t const financeMode = IndexOf(page.settings, "FinanceMode");
			size_t const education = IndexOf(page.settings, "Education");
			if (CHECK(run, financeMode < page.settings.size() && education < page.settings.size()))
			{
				page.settings[financeMode].value = "Auto";
				RefreshGreyedSettings(page.settings);
				CHECK_EQUAL(run, GetSetting(run, page.settings, "Education").greyedReason, "");
				CHECK_EQUAL(run, GetSetting(run, page.settings, "EducationReserve").greyedReason, "");
				page.settings[education].value = "false";
				RefreshGreyedSettings(page.settings);
				CHECK_EQUAL(run, GetSetting(run, page.settings, "EducationReserve").greyedReason, "Needs Manage education on.");

				// The choice compares as its row does: DoE's [AutoFinance] with case
				page.settings[financeMode].value = "auto";
				RefreshGreyedSettings(page.settings);
				CHECK_EQUAL(run, GetSetting(run, page.settings, "Education").greyedReason, "Needs Mode set to Log only or On.");
			}

			// A chain three deep, from a checkbox at its root
			run.BeginCase("Greying: a chain from a checkbox");
			size_t const watch = IndexOf(page.settings, "UtilityWatch");
			if (CHECK(run, watch < page.settings.size()))
			{
				page.settings[watch].value = "false";
				RefreshGreyedSettings(page.settings);
				CHECK_EQUAL(run, GetSetting(run, page.settings, "UtilityMode").greyedReason, "Needs Watch power, water and sanitation on.");
				CHECK_EQUAL(run, GetSetting(run, page.settings, "AutoPower").greyedReason, "Needs Watch power, water and sanitation on.");
				CHECK_EQUAL(run, GetSetting(run, page.settings, "PowerReserve").greyedReason, "Needs Watch power, water and sanitation on.");
			}

			// A condition naming no row on the page is left alone
			run.BeginCase("Greying: a condition's row not on the page");
			CHECK_EQUAL(run, GetSetting(run, page.settings, "DemolitionHeading").greyedReason, "");

			run.BeginCase("Greying: negation");
			SettingsPage kinds = BuildKindsPage(run, "[Main]\nEnabled=yes\n");
			CHECK_EQUAL(run, GetSetting(run, kinds.settings, "Manual").greyedReason, "Needs Enabled off.");
			kinds = BuildKindsPage(run, "[Main]\nEnabled=no\n");
			CHECK_EQUAL(run, GetSetting(run, kinds.settings, "Manual").greyedReason, "");

			// Every value listed, so only one the row does not list greys it, and a heading
			// greys like any row
			run.BeginCase("Greying: three values, and a heading");
			Declaration const conditions = ParseText(run, CONDITIONS_DECLARATION, "Conditions.dll");
			page = BuildSettingsPage(MakeInput("Conditions", conditions, { MakePresentFile("Conditions.ini", "[Main]\nMode=Later\n") }));
			CHECK_EQUAL(run, GetSetting(run, page.settings, "Detail").greyedReason, "Needs Mode set to Off, Log only or On.");
			CHECK_EQUAL(run, GetSetting(run, page.settings, "ExtrasHeading").greyedReason, "Needs Extras on.");
			CHECK_EQUAL(run, GetSetting(run, page.settings, "ExtraLevel").greyedReason, "Needs Extras on.");
			page = BuildSettingsPage(MakeInput("Conditions", conditions, { MakePresentFile("Conditions.ini", "[Main]\nMode=Shadow\nExtras=true\n") }));
			CHECK_EQUAL(run, GetSetting(run, page.settings, "Detail").greyedReason, "");
			CHECK_EQUAL(run, GetSetting(run, page.settings, "ExtrasHeading").greyedReason, "");

			// The window puts its host notes above the rows; only a declaration's row is a
			// condition, even one whose ID happens to match
			run.BeginCase("Greying: host notes above the rows");
			page = BuildSettingsPage(MakeInput("Conditions", conditions, { MakePresentFile("Conditions.ini", "[Main]\nExtras=false\n") }));
			PageSetting hostNote;
			hostNote.role = SettingRole::HostNote;
			hostNote.kind = SettingKind::Note;
			hostNote.id = "Extras";
			hostNote.label = "A host note.";
			page.settings.insert(page.settings.begin(), hostNote);
			RefreshGreyedSettings(page.settings);
			CHECK_EQUAL(run, page.settings[0].greyedReason, "");
			CHECK_EQUAL(run, GetSetting(run, page.settings, "ExtraLevel").greyedReason, "Needs Extras on.");

			// Greyed rows keep and save their values, and read-only ones keep their reason too
			run.BeginCase("Greying: a greyed row keeps its value");
			page = BuildSettingsPage(MakeInput("Conditions", conditions, { MakePresentFile("Conditions.ini", "[Main]\nExtraLevel=7\n") }));
			PageSetting level = GetSetting(run, page.settings, "ExtraLevel");
			CHECK_EQUAL(run, level.value, "7");
			CHECK_EQUAL(run, level.greyedReason, "Needs Extras on.");
			CHECK(run, !IsSettingEditable(level));
			level.value = "9";
			CHECK(run, IsSettingChanged(level));
		}

		/** Default Settings: storing rows take their Default, greyed included, read-only not. */
		void TestResetToDefaults(TestRun& run)
		{
			run.BeginCase("Default Settings: the page's values back to their defaults");
			SettingsPage page = BuildKindsPage(run, "[Main]\nEnabled=off\nTheme=dracula\nScale=1.25\nLimit=500\nCaption=Bye\nZones=Residential,Parks\nFixed=false\nManual=true\n");
			CHECK_EQUAL(run, GetSetting(run, page.settings, "Manual").greyedReason, "");
			CHECK(run, ResetSettingsToDefaults(page.settings));
			CHECK_EQUAL(run, GetSetting(run, page.settings, "Enabled").value, "on");
			CHECK_EQUAL(run, GetSetting(run, page.settings, "Theme").value, "dark");
			CHECK_EQUAL(run, GetSetting(run, page.settings, "Scale").value, "1.00");
			CHECK_EQUAL(run, GetSetting(run, page.settings, "Limit").value, "screen");
			CHECK_EQUAL(run, GetSetting(run, page.settings, "Caption").value, "Hello");
			CHECK_EQUAL(run, GetSetting(run, page.settings, "Fixed").value, "true");

			// The read-only row keeps the file's value; the greying follows the new values,
			// and the now greyed row took its default too
			CHECK_EQUAL(run, GetSetting(run, page.settings, "Zones").value, "Residential,Parks");
			CHECK_EQUAL(run, GetSetting(run, page.settings, "Manual").value, "false");
			CHECK_EQUAL(run, GetSetting(run, page.settings, "Manual").greyedReason, "Needs Enabled off.");
			CHECK(run, IsSettingChanged(GetSetting(run, page.settings, "Enabled")));

			run.BeginCase("Default Settings: nothing left to change");
			CHECK(run, !ResetSettingsToDefaults(page.settings));

			// A greyed row's value goes back too, as its condition may come back
			run.BeginCase("Default Settings: a greyed row");
			Declaration const conditions = ParseText(run, CONDITIONS_DECLARATION, "Conditions.dll");
			page = BuildSettingsPage(MakeInput("Conditions", conditions, { MakePresentFile("Conditions.ini", "[Main]\nExtraLevel=7\n") }));
			CHECK(run, ResetSettingsToDefaults(page.settings));
			CHECK_EQUAL(run, GetSetting(run, page.settings, "ExtraLevel").value, "3");

			// Equal by the row's rules is no change: 1.0 is 1.00, and 1 is on
			run.BeginCase("Default Settings: values equal to the defaults by the row's rules");
			page = BuildKindsPage(run, "[Main]\nEnabled=1\nScale=1.0\n");
			size_t const scale = IndexOf(page.settings, "Scale");
			size_t const enabled = IndexOf(page.settings, "Enabled");
			if (CHECK(run, scale < page.settings.size() && enabled < page.settings.size()))
			{
				page.settings[scale].value = "1.0";
				page.settings[enabled].value = "1";
				CHECK(run, !ResetSettingsToDefaults(page.settings));
				CHECK_EQUAL(run, page.settings[scale].value, "1.0");
				CHECK_EQUAL(run, page.settings[enabled].value, "1");
			}

			// The host CreateFile row stays as the player left it
			run.BeginCase("Default Settings: the host row stays");
			Declaration const autoSave = ParseText(run, AUTO_SAVE_DECLARATION, "SC4AutoSave.dll");
			page = BuildSettingsPage(MakeInput("SC4AutoSave", autoSave, { MakeMissingFile("SC4AutoSave.ini") }));
			if (CHECK(run, !page.settings.empty()))
			{
				page.settings[0].value = "true";
				CHECK(run, !ResetSettingsToDefaults(page.settings));
				CHECK_EQUAL(run, page.settings[0].value, "true");
			}
		}

		/** The "*" of rows waiting for the next start, and the description's line for them. */
		void TestWaiting(TestRun& run)
		{
			Declaration const autoSave = ParseText(run, AUTO_SAVE_DECLARATION, "SC4AutoSave.dll");

			run.BeginCase("Waiting: nothing changed");
			SettingsPageInput input = MakeInput("SC4AutoSave", autoSave, { MakePresentFile("SC4AutoSave.ini", "[AutoSave]\nIntervalInMinutes=30\nFastSave=1\nIgnoreTimePaused=0\n") });
			input.runningValues = ReadFileValues(autoSave, input.files);
			SettingsPage page = BuildSettingsPage(input);
			for (PageSetting const& setting : page.settings)
			{
				CHECK(run, setting.hasRunningValue);
				CHECK(run, !IsWaitingForNextStart(setting));
			}

			CHECK_EQUAL(run, DescribeWaitingSettings(page.settings), "");

			run.BeginCase("Waiting: changed rows");
			size_t const interval = IndexOf(page.settings, "IntervalInMinutes");
			size_t const fastSave = IndexOf(page.settings, "FastSave");
			if (CHECK(run, interval < page.settings.size() && fastSave < page.settings.size()))
			{
				page.settings[interval].value = "45";
				page.settings[fastSave].value = "false";
				CHECK(run, IsWaitingForNextStart(page.settings[interval]));
				CHECK_EQUAL(run, DescribeWaitingSettings(page.settings), "* Takes effect at the next start: Save every, Fast save.");

				// Back to the running value, written as the file has it or not, is no wait
				page.settings[interval].value = "30";
				page.settings[fastSave].value = "1";
				CHECK_EQUAL(run, DescribeWaitingSettings(page.settings), "");
			}

			// Saved at an earlier Accept: the file holds it, but the session runs on the old one
			run.BeginCase("Waiting: saved earlier this session");
			input.runningValues = { { "intervalinminutes", "15" } };
			page = BuildSettingsPage(input);
			PageSetting setting = GetSetting(run, page.settings, "IntervalInMinutes");
			CHECK(run, setting.hasRunningValue);
			CHECK_EQUAL(run, setting.runningValue, "15");
			CHECK(run, IsWaitingForNextStart(setting));
			CHECK(run, !IsSettingChanged(setting));
			CHECK_EQUAL(run, DescribeWaitingSettings(page.settings), "* Takes effect at the next start: Save every.");

			// No running value, as for a mod added since the start: against the opened value
			CHECK(run, !GetSetting(run, page.settings, "FastSave").hasRunningValue);
			CHECK(run, !IsWaitingForNextStart(GetSetting(run, page.settings, "FastSave")));

			// A Now row of a running DLL takes effect at once
			run.BeginCase("Waiting: a Now row");
			Declaration const effects = ParseText(run, EFFECTS_DECLARATION, "Effects.dll");
			page = BuildSettingsPage(MakeInput("Effects", effects, { MakePresentFile("Effects.ini", "[Main]\n") }));
			setting = GetSetting(run, page.settings, "Live");
			setting.value = "false";
			CHECK(run, IsSettingChanged(setting));
			CHECK(run, !IsWaitingForNextStart(setting));
		}

		/** The values the session starts with, from the files alone. */
		void TestReadFileValues(TestRun& run)
		{
			Declaration const autoSave = ParseText(run, AUTO_SAVE_DECLARATION, "SC4AutoSave.dll");

			// Every storing row, hidden ones too, in declaration order, as the page shows them
			run.BeginCase("ReadFileValues: a file that is there");
			std::vector<RunningValue> values = ReadFileValues(autoSave, { MakePresentFile("SC4AutoSave.ini", "[AutoSave]\nIntervalInMinutes=30\nFastSave=1\nLogSaveEvents=0\n") });
			if (CHECK_EQUAL(run, values.size(), 4u))
			{
				CHECK_EQUAL(run, values[0].settingId, "IntervalInMinutes");
				CHECK_EQUAL(run, values[0].value, "30");
				CHECK_EQUAL(run, values[1].settingId, "FastSave");
				CHECK_EQUAL(run, values[1].value, "true");
				CHECK_EQUAL(run, values[2].value, "true");
				CHECK_EQUAL(run, values[3].settingId, "LogSaveEvents");
				CHECK_EQUAL(run, values[3].value, "false");
			}

			run.BeginCase("ReadFileValues: a missing file, with and without a copy");
			values = ReadFileValues(autoSave, { MakeMissingWithCopy("SC4AutoSave.ini", "[AutoSave]\nIntervalInMinutes=20\n") });
			if (CHECK_EQUAL(run, values.size(), 4u))
			{
				CHECK_EQUAL(run, values[0].value, "20");
				CHECK_EQUAL(run, values[1].value, "true");
			}

			values = ReadFileValues(autoSave, { MakeMissingFile("SC4AutoSave.ini") });
			if (CHECK_EQUAL(run, values.size(), 4u))
			{
				CHECK_EQUAL(run, values[0].value, "15");
			}

			run.BeginCase("ReadFileValues: a file that could not be read");
			SettingsFileFacts unread = MakePresentFile("SC4AutoSave.ini", "");
			unread.isRead = false;
			CHECK_EQUAL(run, ReadFileValues(autoSave, { unread }).size(), 0u);
			CHECK_EQUAL(run, ReadFileValues(autoSave, { MakePresentFile("SC4AutoSave.ini", std::string("A\0B", 3)) }).size(), 0u);
			CHECK_EQUAL(run, ReadFileValues(autoSave, {}).size(), 0u);

			// Headings and notes store nothing; text not UTF-8 as the page shows it
			run.BeginCase("ReadFileValues: rows that store nothing, and text");
			Declaration const kinds = ParseText(run, KINDS_DECLARATION, "Kinds.dll");
			values = ReadFileValues(kinds, { MakePresentFile("Kinds.ini", "[Main]\nCaption=Caf\xE9\n") });
			CHECK_EQUAL(run, values.size(), 8u);
			for (RunningValue const& value : values)
			{
				CHECK(run, value.settingId != "Title" && value.settingId != "About");
				if (value.settingId == "Caption")
				{
					CHECK_EQUAL(run, value.value, "Caf?");
				}
			}

			SettingsPageInput input = MakeInput("Kinds", kinds, { MakePresentFile("Kinds.ini", "[Main]\nCaption=Caf\xE9\n") });
			input.runningValues = values;
			SettingsPage const page = BuildSettingsPage(input);
			CHECK(run, !IsWaitingForNextStart(GetSetting(run, page.settings, "Caption")));
		}

		/** A Text row's typed value: trimmed, or refused with the sentence the description shows. */
		void TestTypedText(TestRun& run)
		{
			run.BeginCase("Typed text: accepted, trimmed");
			SettingsPage page = BuildKindsPage(run, "[Main]\nCaption=Hi\n");
			PageSetting caption = GetSetting(run, page.settings, "Caption");
			CHECK(run, caption.isAsciiOnly);
			std::string value = "unchanged";
			std::string refusal = "unchanged";
			CHECK(run, CheckTypedText(caption, "  Welcome ", value, refusal));
			CHECK_EQUAL(run, value, "Welcome");
			CHECK_EQUAL(run, refusal, "");
			CHECK(run, CheckTypedText(caption, "", value, refusal));
			CHECK_EQUAL(run, value, "");

			run.BeginCase("Typed text: too long");
			value = "unchanged";
			CHECK(run, !CheckTypedText(caption, "123456789", value, refusal));
			CHECK_EQUAL(run, refusal, "Enter at most 8 characters.");
			CHECK_EQUAL(run, value, "unchanged");
			CHECK(run, CheckTypedText(caption, " 12345678 ", value, refusal));

			// MaximumLength counts bytes, so a text with letters outside plain ASCII is told
			// no number of characters: 8 characters here are 9 bytes. The field's own byte limit
			// stops most such text before it gets here, so the check is called directly.
			run.BeginCase("Typed text: too long with letters outside English");
			SettingsPage utf8Page = BuildKindsPage(run, "\xEF\xBB\xBF[Main]\nCaption=Hi\n");
			PageSetting utf8Caption = GetSetting(run, utf8Page.settings, "Caption");
			CHECK(run, !utf8Caption.isAsciiOnly);
			CHECK(run, !CheckTypedText(utf8Caption, "abcdef\xC3\xA9g", value, refusal));
			CHECK_EQUAL(run, refusal, "This text is too long. Letters outside English take more room.");
			CHECK(run, !CheckTypedText(utf8Caption, "abcdefghi", value, refusal));
			CHECK_EQUAL(run, refusal, "Enter at most 8 characters.");
			CHECK(run, CheckTypedText(utf8Caption, "abcde\xC3\xA9g", value, refusal));
			CHECK_EQUAL(run, value, "abcde\xC3\xA9g");

			// The length is checked before the encoding, so an ASCII-only row says the same
			CHECK(run, !CheckTypedText(caption, "abcdef\xC3\xA9g", value, refusal));
			CHECK_EQUAL(run, refusal, "This text is too long. Letters outside English take more room.");

			run.BeginCase("Typed text: quotes and control characters");
			CHECK(run, !CheckTypedText(caption, "\"Hi\"", value, refusal));
			CHECK_EQUAL(run, refusal, "Leave out control characters, spaces or quotes at either end.");
			CHECK(run, !CheckTypedText(caption, "a\tb", value, refusal));
			CHECK_EQUAL(run, refusal, "Leave out control characters, spaces or quotes at either end.");
			CHECK(run, CheckTypedText(caption, "a;b#c", value, refusal));

			// Under Keep the mod cuts at ';' and '#'
			run.BeginCase("Typed text: comment starts under Keep");
			PageSetting keep = caption;
			keep.row.comments = CommentsAfterValues::Keep;
			CHECK(run, !CheckTypedText(keep, "a;b", value, refusal));
			CHECK_EQUAL(run, refusal, "Leave out control characters, spaces or quotes at either end, and ';' and '#'.");

			// Plain ASCII only where the file holds no UTF-8
			run.BeginCase("Typed text: non-ASCII");
			CHECK(run, !CheckTypedText(caption, "Caf\xC3\xA9", value, refusal));
			CHECK_EQUAL(run, refusal, "Kinds.ini does not hold UTF-8 text, so only plain ASCII can be saved here.");
			page = BuildKindsPage(run, "\xEF\xBB\xBF[Main]\nCaption=Hi\n");
			caption = GetSetting(run, page.settings, "Caption");
			CHECK(run, !caption.isAsciiOnly);
			CHECK(run, CheckTypedText(caption, "Caf\xC3\xA9", value, refusal));
			CHECK_EQUAL(run, value, "Caf\xC3\xA9");
			page = BuildKindsPage(run, "[Main]\nCaption=Gr\xC3\xBC\xC3\x9F" "e\n");
			CHECK(run, !GetSetting(run, page.settings, "Caption").isAsciiOnly);

			// A file the close makes is ASCII, unless it is copied from a copy holding UTF-8.
			// It is not there to hold anything, so the refusal says how the close makes it.
			run.BeginCase("Typed text: a file the close makes");
			Declaration const declaration = ParseText(run, KINDS_DECLARATION, "Kinds.dll");
			page = BuildSettingsPage(MakeInput("Kinds", declaration, { MakeMissingFile("Kinds.ini") }));
			caption = GetSetting(run, page.settings, "Caption");
			CHECK(run, caption.isAsciiOnly);
			CHECK(run, !CheckTypedText(caption, "Caf\xC3\xA9", value, refusal));
			CHECK_EQUAL(run, refusal, "Kinds.ini is created as plain ASCII, so only plain ASCII can be saved here.");
			page = BuildSettingsPage(MakeInput("Kinds", declaration, { MakeMissingWithCopy("Kinds.ini", "[Main]\n") }));
			caption = GetSetting(run, page.settings, "Caption");
			CHECK(run, caption.isAsciiOnly);
			CHECK(run, !CheckTypedText(caption, "Caf\xC3\xA9", value, refusal));
			CHECK_EQUAL(run, refusal, "Kinds.ini is created from Kinds_sc4pacnew.ini, which holds no UTF-8, so only plain ASCII can be saved here.");
			page = BuildSettingsPage(MakeInput("Kinds", declaration, { MakeMissingWithCopy("Kinds.ini", "\xEF\xBB\xBF[Main]\n") }));
			caption = GetSetting(run, page.settings, "Caption");
			CHECK(run, !caption.isAsciiOnly);
			CHECK_EQUAL(run, caption.asciiOnlyReason, "");
			CHECK(run, CheckTypedText(caption, "Caf\xC3\xA9", value, refusal));

			// A copy the close does not make the file from is no help, though it holds UTF-8: a
			// loader ini's copy hiding its [Admin] behind the mark is not used, so the
			// declaration makes the file, as plain ASCII
			SettingsFileFacts loaderCopy = MakeMissingWithCopy("Kinds.ini", "\xEF\xBB\xBF[Admin]\nEnabled=true\n[Main]\n");
			loaderCopy.isLoaderIni = true;
			page = BuildSettingsPage(MakeInput("Kinds", declaration, { loaderCopy }));
			caption = GetSetting(run, page.settings, "Caption");
			CHECK(run, caption.isAsciiOnly);
			CHECK_EQUAL(run, caption.asciiOnlyReason, "Kinds.ini is created as plain ASCII, so only plain ASCII can be saved here.");

			// Only text rows are held to ASCII
			CHECK(run, !GetSetting(run, page.settings, "Theme").isAsciiOnly);
			CHECK_EQUAL(run, GetSetting(run, page.settings, "Theme").asciiOnlyReason, "");

			// A row made by hand has no sentence of its own, so it gets the file's
			run.BeginCase("Typed text: a row made by hand");
			PageSetting handMade = MakePageSetting(FindRow(run, declaration, "Caption"));
			handMade.isAsciiOnly = true;
			CHECK(run, !CheckTypedText(handMade, "Caf\xC3\xA9", value, refusal));
			CHECK_EQUAL(run, refusal, "Kinds.ini does not hold UTF-8 text, so only plain ASCII can be saved here.");
		}

		/** SC4AutoSave's page of 4.7 from a partial file, as sc4pac's users often have it. */
		void TestAutoSavePage(TestRun& run)
		{
			Declaration const autoSave = ParseText(run, AUTO_SAVE_DECLARATION, "SC4AutoSave.dll");
			std::string const path = std::string(FOLDER) + "SC4AutoSave.ini";

			run.BeginCase("SC4AutoSave: a partial file");
			SettingsPage page = BuildSettingsPage(MakeInput("SC4AutoSave", autoSave, { MakePresentFile("SC4AutoSave.ini", "[AutoSave]\r\nIntervalInMinutes=30\r\n") }));
			CheckNotes(run, page.notes, {});
			CHECK(run, !page.hasProblem);
			if (CHECK_EQUAL(run, page.settings.size(), 3u))
			{
				PageSetting const& interval = page.settings[0];
				CHECK_EQUAL(run, interval.id, "IntervalInMinutes");
				CHECK_EQUAL(run, interval.label, "Save every");
				CHECK_EQUAL(run, interval.unit, "minutes");
				CHECK_EQUAL(run, interval.numberStyle, NumberStyle::Slider);
				CHECK_EQUAL(run, interval.value, "30");
				CHECK_EQUAL(run, interval.openedValue, "30");
				CHECK_EQUAL(run, interval.defaultValue, "15");
				CHECK(run, interval.openedFileKey.isPresent);
				CHECK_EQUAL(run, interval.openedFileKey.value, "30");
				CHECK_EQUAL(run, interval.filePath, path);
				CHECK(run, interval.isNextStart);
				CHECK_EQUAL(run, interval.effectText, NEXT_START_TEXT);
				CHECK_EQUAL(run, interval.placeText, "Saved in SC4AutoSave.ini, [AutoSave], IntervalInMinutes.");
				CHECK_EQUAL(run, interval.readOnlyReason, "");
				CHECK_EQUAL(run, interval.greyedReason, "");
				CHECK(run, IsSettingEditable(interval));

				// The missing keys show their WhenMissing, here their Default: SC4AutoSave fails
				// without them, which the save repairs by adding them as Required keys
				PageSetting const& fastSave = page.settings[1];
				CHECK_EQUAL(run, fastSave.id, "FastSave");
				CHECK_EQUAL(run, fastSave.value, "true");
				CHECK(run, !fastSave.openedFileKey.isPresent);
				CHECK_EQUAL(run, fastSave.description, "Saves without updating the region view's picture of the city, which is quicker.");
				CHECK_EQUAL(run, fastSave.placeText, "Saved in SC4AutoSave.ini, [AutoSave], FastSave.");
				CHECK_EQUAL(run, page.settings[2].id, "IgnoreTimePaused");
				CHECK_EQUAL(run, page.settings[2].label, "Leave out paused time");
			}

			// Names and words with case, as boost reads them
			run.BeginCase("SC4AutoSave: names and words with case");
			page = BuildSettingsPage(MakeInput("SC4AutoSave", autoSave, { MakePresentFile("SC4AutoSave.ini", "[AutoSave]\nintervalinminutes=30\nFastSave=True\nIgnoreTimePaused=0\n") }));
			CHECK_EQUAL(run, GetSetting(run, page.settings, "IntervalInMinutes").value, "15");
			CHECK(run, !GetSetting(run, page.settings, "IntervalInMinutes").openedFileKey.isPresent);
			CHECK_EQUAL(run, GetSetting(run, page.settings, "FastSave").value, "true");
			CHECK_EQUAL(run, GetSetting(run, page.settings, "FastSave").valueNote, "The file holds 'True', which SC4AutoSave does not read. Choose a value to fix it.");
			CHECK_EQUAL(run, GetSetting(run, page.settings, "IgnoreTimePaused").value, "false");
			CheckNotes(run, page.notes, {});

			// An unknown version: shown, but nothing can be changed
			run.BeginCase("SC4AutoSave: version 1.3");
			SettingsPageInput input = MakeInput("SC4AutoSave", autoSave, { MakePresentFile("SC4AutoSave.ini", "[AutoSave]\nIntervalInMinutes=30\n") });
			input.isKnownBuild = false;
			input.versionText = "1.3.0.0";
			page = BuildSettingsPage(input);
			CheckNotes(run, page.notes, { { "This version of SC4AutoSave (1.3.0.0) is not one SC4 Options API knows, so its settings are shown but cannot be changed here.", NoteSeverity::Warning } });
			CHECK(run, page.hasProblem);
			for (PageSetting const& setting : page.settings)
			{
				CHECK_EQUAL(run, setting.readOnlyReason, "This version of SC4AutoSave is not one SC4 Options API knows.");
				CHECK(run, !IsSettingEditable(setting));
			}

			CHECK_EQUAL(run, GetSetting(run, page.settings, "IntervalInMinutes").value, "30");
		}

		/** Which rows take a change, and which count as one, by role and kind. */
		void TestEditableAndChanged(TestRun& run)
		{
			run.BeginCase("Editable and changed: roles and kinds");
			SettingsPage page = BuildKindsPage(run, "[Main]\nEnabled=on\n");
			PageSetting enabled = GetSetting(run, page.settings, "Enabled");
			CHECK(run, IsSettingEditable(enabled));
			CHECK(run, !IsSettingChanged(enabled));

			// The row's own words: a ReadOn word is the same state, so no change
			enabled.value = "1";
			CHECK(run, !IsSettingChanged(enabled));
			enabled.value = "off";
			CHECK(run, IsSettingChanged(enabled));

			// A host note never takes a change
			PageSetting note;
			note.role = SettingRole::HostNote;
			note.kind = SettingKind::Note;
			note.label = "A host note.";
			CHECK(run, !IsSettingEditable(note));
			CHECK(run, !IsSettingChanged(note));
			CHECK(run, !IsWaitingForNextStart(note));

			// Nor does a declaration's heading or note, whatever a hand-made row holds
			DeclaredSetting headingRow;
			headingRow.kind = SettingKind::Heading;
			PageSetting heading = MakePageSetting(headingRow);
			heading.value = "x";
			CHECK(run, heading.isNextStart);
			CHECK(run, !IsSettingEditable(heading));
			CHECK(run, !IsSettingChanged(heading));
			CHECK(run, !IsWaitingForNextStart(heading));

			// Greyed or read-only, it keeps its value and takes no change
			enabled.greyedReason = "Needs something on.";
			CHECK(run, !IsSettingEditable(enabled));
			enabled.greyedReason.clear();
			enabled.readOnlyReason = "Kinds.ini is read-only.";
			CHECK(run, !IsSettingEditable(enabled));
		}
	}

	//// Public API

	void RunSettingsPageTests(TestRun& run)
	{
		TestMakePageSetting(run);
		TestValueStates(run);
		TestReadOnlyReasons(run);
		TestNotes(run);
		TestQueuedValues(run);
		TestCreateFileRow(run);
		TestEffects(run);
		TestWhenMissingKey(run);
		TestGreying(run);
		TestResetToDefaults(run);
		TestWaiting(run);
		TestReadFileValues(run);
		TestTypedText(run);
		TestAutoSavePage(run);
		TestEditableAndChanged(run);
	}
}
