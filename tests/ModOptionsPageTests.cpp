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

#include "ModOptionsPage.h"
#include "Declarations.h"
#include "IniDocument.h"
#include "IniFiles.h"
#include "ModSwitches.h"
#include "PendingWrites.h"
#include "QueueStore.h"
#include "SettingsPage.h"
#include "TestHarness.h"
#include "version.h"

#include <stddef.h>

#include <string>
#include <vector>

/*
 * The mod list's marks (docs/mod-options.md 7.3): every state a mod can be in, the words after
 * its name, the marks for unsaved edits and failed saves, and its colour, red winning over
 * grey. Then the small helpers the window's pages use: whether a page has a setting that
 * stores a value, and the count of changes in words. Then the values of a row as the window
 * compares, ticks and toggles them, by the rules of the declaration's row behind it (2.3), and
 * the display lines each kind takes, a row that needs a newer plugin as its label alone
 * (4.6). Then every sentence the window shows, word for word, as the player reads them: the
 * notes of SC4 Options API's own page and of a DLL's page, which of them heads the page, a
 * switch's refusals, a failed write, the queue's sentences and the notice box's lines.
 */
namespace optionsapi
{
	//// Types

	namespace
	{
		/** A mod's facts and the mark the list must give it. */
		struct MarkCase
		{
			char const* name = "";
			ListMarkFacts facts;
			ListState state = ListState::Running;
			char const* suffix = "";
			ModMark colour = ModMark::Normal;
		};

		/** A setting kind that stores a value, and its name for the case. */
		struct StoringKind
		{
			SettingKind kind = SettingKind::Checkbox;
			char const* name = "";
		};

		/** One display line a page must show: its kind, its setting and item, a note's text. */
		struct ExpectedLine
		{
			LineKind kind = LineKind::Blank;
			size_t setting = 0;
			size_t item = 0;
			char const* text = "";
		};

		/**
		 * Wraps a note at each line break in its text, standing in for the window's ruler,
		 * which wraps by the width of the game's fonts, so a case says where its lines break.
		 */
		class LineBreakWrapper final : public NoteWrapper
		{
		public:
			std::vector<std::string> Wrap(std::string const& text) override;
		};

		/**
		 * Fits a text in the page notice while it has no more characters than a width, standing
		 * in for the window's ruler, which measures with the game's fonts, so a case says
		 * exactly where the notice's line ends.
		 */
		class LengthRuler final : public NoticeRuler
		{
		public:
			explicit LengthRuler(size_t width);

			bool FitsPageNotice(std::string const& text) override;

		private:
			size_t width = 0;
		};
	}

	//// Constants

	namespace
	{
		// The notes every page of a kind starts with, as the player reads them
		constexpr char const* VERSION_NOTE = "SC4 Options API " OPTIONS_API_VERSION_STRING ".";
		constexpr char const* NO_SESSION_NOTE = "SC4 Options API could not start Mod Options at this start, so nothing can be switched or saved until the next start. SC4OptionsAPI.log says why.";
		constexpr char const* NO_SETTINGS_NOTE = "SC4 Options API knows no settings for this mod. Its checkbox still switches it on or off at the next start.";
		constexpr char const* NO_SETTINGS_WITHOUT_SWITCH_NOTE = "SC4 Options API knows no settings for this mod.";
		constexpr char const* COPY_NOTE = "Another copy of SC4 Options API is installed here. Keep one: two copies change the same settings.";
		constexpr char const* BOTH_FOLDERS_NOTE = "The same DLL is in both Plugins folders. Keep one.";
		constexpr char const* CLEAN_LINE_NOTE = "Switching the mod off here writes a clean line.";
	}

	//// Private Functions

	namespace
	{
		std::vector<std::string> LineBreakWrapper::Wrap(std::string const& text)
		{
			// Every piece between breaks is a line, an empty one included, as a note's blank
			// line between paragraphs keeps its place
			std::vector<std::string> lines;
			size_t start = 0;
			size_t end = text.find('\n');
			while (end != std::string::npos)
			{
				lines.push_back(text.substr(start, end - start));
				start = end + 1;
				end = text.find('\n', start);
			}

			lines.push_back(text.substr(start));
			return lines;
		}

		LengthRuler::LengthRuler(size_t width)
			: width(width)
		{
		}

		bool LengthRuler::FitsPageNotice(std::string const& text)
		{
			return text.size() <= width;
		}

		/** Checks what the page notice shows of a note and what the note keeps below it. */
		void CheckSplit(TestRun& run, NoticeSplit const& split, std::string_view notice, std::string_view rest, bool isNoteWhole)
		{
			CHECK_EQUAL(run, split.notice, notice);
			CHECK_EQUAL(run, split.rest, rest);
			CHECK_EQUAL(run, split.isNoteWhole, isNoteWhole);
		}

		/** The facts of a mod in a given state; problems and marks are set by each case. */
		ListMarkFacts MakeFacts(bool isRunning, bool isOnAtNextStart, bool wasAddedAfterStart, bool wasOnAtStart)
		{
			ListMarkFacts facts;
			facts.isRunning = isRunning;
			facts.isOnAtNextStart = isOnAtNextStart;
			facts.wasAddedAfterStart = wasAddedAfterStart;
			facts.wasOnAtStart = wasOnAtStart;
			return facts;
		}

		/** The same facts, with other mods needing it. */
		ListMarkFacts MakeNeeded(ListMarkFacts facts)
		{
			facts.isNeededByOthers = true;
			return facts;
		}

		/** The same facts, with a problem on its page. */
		ListMarkFacts MakeProblem(ListMarkFacts facts)
		{
			facts.hasPageProblem = true;
			return facts;
		}

		/** The same facts, with edits waiting for Accept. */
		ListMarkFacts MakeUnsaved(ListMarkFacts facts)
		{
			facts.hasUnsavedEdits = true;
			return facts;
		}

		/** The same facts, with a save that failed. */
		ListMarkFacts MakeFailed(ListMarkFacts facts)
		{
			facts.hasFailedSave = true;
			return facts;
		}

		/** A setting of a kind, for the pages below. */
		PageSetting MakeSetting(SettingKind kind)
		{
			PageSetting setting;
			setting.kind = kind;
			return setting;
		}

		/** Every state, then the marks and colours that come on top of them. */
		void TestListMarks(TestRun& run)
		{
			// Running, not running, on and off at the next start, added since the start or not,
			// on or off at the start
			MarkCase const cases[] = {
				{ "Running, on", MakeFacts(true, true, false, true), ListState::Running, "", ModMark::Normal },
				{ "Running, off at the next start", MakeFacts(true, false, false, true), ListState::OffAtNextStart, " (off at next start)", ModMark::Grey },
				{ "Running, though off at the start", MakeFacts(true, true, false, false), ListState::Running, "", ModMark::Normal },
				{ "Running, loaded by the watcher after being added", MakeFacts(true, true, true, true), ListState::Running, "", ModMark::Normal },
				{ "Running, added since, off at the next start", MakeFacts(true, false, true, true), ListState::OffAtNextStart, " (off at next start)", ModMark::Grey },
				{ "Not running, switched on since the start", MakeFacts(false, true, false, false), ListState::OnAtNextStart, " (on at next start)", ModMark::Grey },
				{ "Not running, added since the start, on", MakeFacts(false, true, true, true), ListState::AddedAfterStart, " (new)", ModMark::Grey },
				{ "Not running, added since the start, off at it", MakeFacts(false, true, true, false), ListState::AddedAfterStart, " (new)", ModMark::Grey },
				{ "Not running, added since the start, off", MakeFacts(false, false, true, true), ListState::Off, " (off)", ModMark::Grey },
				{ "Not running, off at the start and off", MakeFacts(false, false, false, false), ListState::Off, " (off)", ModMark::Grey },
				{ "Not running, on at the start, switched off", MakeFacts(false, false, false, true), ListState::Off, " (off)", ModMark::Grey },
				{ "Not running, on at the start and on", MakeFacts(false, true, false, true), ListState::DidNotLoad, " (did not load)", ModMark::Grey },

				// A needed mod is a problem only once it is off
				{ "Needed, running and on", MakeNeeded(MakeFacts(true, true, false, true)), ListState::Running, "", ModMark::Normal },
				{ "Needed, running, off at the next start", MakeNeeded(MakeFacts(true, false, false, true)), ListState::OffAtNextStart, " (off at next start)", ModMark::Red },
				{ "Needed, not running, off", MakeNeeded(MakeFacts(false, false, false, false)), ListState::Off, " (off)", ModMark::Red },
				{ "Needed, did not load", MakeNeeded(MakeFacts(false, true, false, true)), ListState::DidNotLoad, " (did not load)", ModMark::Grey },

				// A problem on the page is red, over grey too
				{ "Problem, running and on", MakeProblem(MakeFacts(true, true, false, true)), ListState::Running, "", ModMark::Red },
				{ "Problem, not running, off", MakeProblem(MakeFacts(false, false, false, false)), ListState::Off, " (off)", ModMark::Red },
				{ "Problem, on at the next start", MakeProblem(MakeFacts(false, true, false, false)), ListState::OnAtNextStart, " (on at next start)", ModMark::Red },

				// Unsaved edits add " *" and keep the colour; a failed save adds " !" and is red
				{ "Unsaved, running", MakeUnsaved(MakeFacts(true, true, false, true)), ListState::Running, " *", ModMark::Normal },
				{ "Unsaved, off", MakeUnsaved(MakeFacts(false, false, false, false)), ListState::Off, " (off) *", ModMark::Grey },
				{ "Failed, running", MakeFailed(MakeFacts(true, true, false, true)), ListState::Running, " !", ModMark::Red },
				{ "Failed, off at the next start", MakeFailed(MakeFacts(true, false, false, true)), ListState::OffAtNextStart, " (off at next start) !", ModMark::Red },
				{ "Failed, on at the next start", MakeFailed(MakeFacts(false, true, false, false)), ListState::OnAtNextStart, " (on at next start) !", ModMark::Red },
				{ "Unsaved and failed", MakeFailed(MakeUnsaved(MakeFacts(false, true, true, true))), ListState::AddedAfterStart, " (new) * !", ModMark::Red },
				{ "Everything at once", MakeFailed(MakeUnsaved(MakeProblem(MakeNeeded(MakeFacts(false, false, false, true))))), ListState::Off, " (off) * !", ModMark::Red },
			};

			for (MarkCase const& markCase : cases)
			{
				run.BeginCase(std::string("List mark: ") + markCase.name);
				ListMark const mark = ChooseListMark(markCase.facts);
				CHECK_EQUAL(run, mark.state, markCase.state);
				CHECK_EQUAL(run, mark.suffix, markCase.suffix);
				CHECK_EQUAL(run, mark.colour, markCase.colour);
			}

			// SC4 Options API's own entry: running and on, as a default ListMarkFacts says
			run.BeginCase("List mark: the defaults");
			ListMark const mark = ChooseListMark(ListMarkFacts());
			CHECK_EQUAL(run, mark.state, ListState::Running);
			CHECK_EQUAL(run, mark.suffix, "");
			CHECK_EQUAL(run, mark.colour, ModMark::Normal);
		}

		/** A page has a setting that stores a value only with a kind other than heading and note. */
		void TestStoringSettings(TestRun& run)
		{
			run.BeginCase("Storing settings: an empty page");
			ModPage page;
			CHECK(run, !HasStoringSettings(page));

			run.BeginCase("Storing settings: headings and notes only");
			page.settings.push_back(MakeSetting(SettingKind::Heading));
			page.settings.push_back(MakeSetting(SettingKind::Note));
			page.settings.push_back(MakeSetting(SettingKind::Note));
			CHECK(run, !HasStoringSettings(page));

			// Each kind that stores a value, after the notes, counts on its own
			StoringKind const storingKinds[] = {
				{ SettingKind::Checkbox, "a checkbox" },
				{ SettingKind::Choice, "a choice" },
				{ SettingKind::Number, "a number" },
				{ SettingKind::Text, "a text" },
				{ SettingKind::Flags, "a set of flags" },
			};

			for (StoringKind const& storing : storingKinds)
			{
				run.BeginCase(std::string("Storing settings: ") + storing.name);
				ModPage withSetting = page;
				withSetting.settings.push_back(MakeSetting(storing.kind));
				CHECK(run, HasStoringSettings(withSetting));
			}
		}

		/** A page row of a kind, made from a declaration's row as BuildSettingsPage makes them. */
		PageSetting MakeRowSetting(DeclaredSetting row, std::string const& value)
		{
			PageSetting setting = MakePageSetting(row);
			setting.value = value;
			return setting;
		}

		/** A checkbox row with its own words, and words it reads besides, ignoring case. */
		DeclaredSetting MakeCheckboxRow(void)
		{
			DeclaredSetting row;
			row.kind = SettingKind::Checkbox;
			row.onWord = "on";
			row.offWord = "off";
			row.readOnWords = { "1", "enabled" };
			row.readOffWords = { "0", "disabled" };
			return row;
		}

		/** A set of flags with a separator of its own and a name kept without a checkbox. */
		DeclaredSetting MakeFlagsRow(void)
		{
			DeclaredSetting row;
			row.kind = SettingKind::Flags;
			row.separator = '+';
			row.items = { { "Residential", "Residential" }, { "Commercial", "Shops" }, { "KickOut", "" } };
			return row;
		}

		/** A checkbox reads and compares by its row's words and match (IsCheckboxValueOn). */
		void TestCheckboxValues(TestRun& run)
		{
			run.BeginCase("Row values: a checkbox's words");
			DeclaredSetting row = MakeCheckboxRow();
			CHECK(run, IsCheckboxOn(MakeRowSetting(row, "on")));
			CHECK(run, IsCheckboxOn(MakeRowSetting(row, "ON")));
			CHECK(run, IsCheckboxOn(MakeRowSetting(row, "1")));
			CHECK(run, IsCheckboxOn(MakeRowSetting(row, "Enabled")));
			CHECK(run, !IsCheckboxOn(MakeRowSetting(row, "off")));
			CHECK(run, !IsCheckboxOn(MakeRowSetting(row, "0")));
			CHECK(run, !IsCheckboxOn(MakeRowSetting(row, "true")));
			CHECK(run, !IsCheckboxOn(MakeRowSetting(row, "")));

			// Two words of the same state are one value, so a file's 1 is no change from on
			PageSetting const setting = MakeRowSetting(row, "on");
			CHECK(run, IsSameValue(setting, "1", "on"));
			CHECK(run, IsSameValue(setting, "disabled", "OFF"));
			CHECK(run, !IsSameValue(setting, "1", "off"));
			CHECK(run, !IsSameValue(setting, "maybe", "on"));
			CHECK(run, IsSameValue(setting, "maybe", "MAYBE"));

			// MatchCase=yes: only the words as written
			run.BeginCase("Row values: a checkbox with case");
			row.match = NameMatch::WithCase;
			CHECK(run, IsCheckboxOn(MakeRowSetting(row, "on")));
			CHECK(run, !IsCheckboxOn(MakeRowSetting(row, "On")));
			CHECK(run, !IsCheckboxOn(MakeRowSetting(row, "ENABLED")));
			PageSetting const withCase = MakeRowSetting(row, "on");
			CHECK(run, !IsSameValue(withCase, "On", "on"));
			CHECK(run, IsSameValue(withCase, "1", "on"));

			// The declaration's default words, as the host CreateFile row has them
			run.BeginCase("Row values: the default words");
			DeclaredSetting plain;
			plain.kind = SettingKind::Checkbox;
			CHECK(run, IsCheckboxOn(MakeRowSetting(plain, "true")));
			CHECK(run, IsCheckboxOn(MakeRowSetting(plain, "TRUE")));
			CHECK(run, !IsCheckboxOn(MakeRowSetting(plain, "false")));
			CHECK(run, !IsCheckboxOn(MakeRowSetting(plain, "1")));
		}

		/** Choices, numbers and text compare by their row's rules. */
		void TestOtherValues(TestRun& run)
		{
			run.BeginCase("Row values: a choice");
			DeclaredSetting choice;
			choice.kind = SettingKind::Choice;
			choice.items = { { "dark", "Dark" }, { "light", "Light" } };
			PageSetting setting = MakeRowSetting(choice, "dark");
			CHECK(run, IsSameValue(setting, "Dark", "dark"));
			CHECK(run, !IsSameValue(setting, "light", "dark"));
			choice.match = NameMatch::WithCase;
			setting = MakeRowSetting(choice, "dark");
			CHECK(run, !IsSameValue(setting, "Dark", "dark"));
			CHECK(run, IsSameValue(setting, "dark", "dark"));

			// By value within the row's places; more places equal only their own spelling
			run.BeginCase("Row values: a number");
			DeclaredSetting number;
			number.kind = SettingKind::Number;
			number.minimum = 50;
			number.maximum = 300;
			number.step = 5;
			number.decimals = 2;
			number.items = { { "screen", "Screen rate" } };
			setting = MakeRowSetting(number, "1.00");
			CHECK(run, IsSameValue(setting, "1.0", "1.00"));
			CHECK(run, IsSameValue(setting, "1", "1.00"));
			CHECK(run, !IsSameValue(setting, "1.005", "1.00"));
			CHECK(run, IsSameValue(setting, "1.005", "1.005"));
			CHECK(run, !IsSameValue(setting, "1.05", "1.00"));
			CHECK(run, IsSameValue(setting, "SCREEN", "screen"));
			CHECK(run, !IsSameValue(setting, "screen", "1.00"));

			// Text compares exactly, case and all
			run.BeginCase("Row values: a text");
			DeclaredSetting text;
			text.kind = SettingKind::Text;
			setting = MakeRowSetting(text, "Hello");
			CHECK(run, IsSameValue(setting, "Hello", "Hello"));
			CHECK(run, !IsSameValue(setting, "hello", "Hello"));
			CHECK(run, !IsSameValue(setting, "Hello ", "Hello"));
		}

		/** Flags hold names by the row's separator and match, and toggle in declaration order. */
		void TestFlagValues(TestRun& run)
		{
			run.BeginCase("Row values: flags held");
			DeclaredSetting row = MakeFlagsRow();
			PageSetting setting = MakeRowSetting(row, " commercial + kickout ");
			CHECK(run, HasFlag(setting, "Commercial"));
			CHECK(run, HasFlag(setting, "KickOut"));
			CHECK(run, !HasFlag(setting, "Residential"));
			CHECK(run, IsSameValue(setting, "Commercial+KickOut", "kickout+commercial+Commercial"));
			CHECK(run, !IsSameValue(setting, "Commercial", "Commercial+KickOut"));

			// A comma is no separator for this row, so the whole text is one name
			CHECK(run, !HasFlag(MakeRowSetting(row, "Residential,Commercial"), "Residential"));

			// Toggled names come out in declaration order, as declared, by the row's separator,
			// and the name without a checkbox stays
			run.BeginCase("Row values: flags toggled");
			CHECK_EQUAL(run, ToggleFlag(setting, "residential"), "Residential+Commercial+KickOut");
			CHECK_EQUAL(run, ToggleFlag(setting, "Commercial"), "KickOut");
			setting.value = "Commercial";
			CHECK_EQUAL(run, ToggleFlag(setting, "Commercial"), "");
			setting.value = "";
			CHECK_EQUAL(run, ToggleFlag(setting, "Commercial"), "Commercial");
			CHECK_EQUAL(run, ToggleFlag(setting, "Residential"), "Residential");

			// With case, a name in another case is not held, and toggling it adds nothing
			run.BeginCase("Row values: flags with case");
			row.match = NameMatch::WithCase;
			setting = MakeRowSetting(row, "Commercial+kickout");
			CHECK(run, HasFlag(setting, "Commercial"));
			CHECK(run, !HasFlag(setting, "commercial"));
			CHECK(run, !HasFlag(setting, "KickOut"));
			CHECK_EQUAL(run, ToggleFlag(setting, "Residential"), "Residential+Commercial");
			CHECK_EQUAL(run, ToggleFlag(setting, "residential"), "Commercial");
		}

		/** A row of a kind with a label, made as BuildSettingsPage makes rows. */
		DeclaredSetting MakeLabelledRow(SettingKind kind, char const* label)
		{
			DeclaredSetting row;
			row.kind = kind;
			row.label = label;
			return row;
		}

		/** Checks a page's display lines against the ones expected, in order. */
		void CheckLines(TestRun& run, std::vector<DisplayLine> const& lines, std::vector<ExpectedLine> const& expected)
		{
			if (!CHECK_EQUAL(run, lines.size(), expected.size()))
			{
				return;
			}

			for (size_t index = 0; index < lines.size(); ++index)
			{
				CHECK_EQUAL(run, lines[index].kind, expected[index].kind);
				CHECK_EQUAL(run, lines[index].setting, expected[index].setting);
				CHECK_EQUAL(run, lines[index].item, expected[index].item);
				CHECK_EQUAL(run, lines[index].text, expected[index].text);
			}
		}

		/** The lines each kind takes on a page (7.4), and a row needing a newer plugin's one line (4.6). */
		void TestDisplayLines(TestRun& run)
		{
			LineBreakWrapper wrapper;

			// One of each kind: a choice of three options is radio buttons, one styled as a
			// dropdown is one line, a number with names is a dropdown and its field, and a flag
			// without a label keeps its name off the page
			run.BeginCase("Display lines: every kind");
			DeclaredSetting radio = MakeLabelledRow(SettingKind::Choice, "Mode");
			radio.items = { { "Off", "Off" }, { "Shadow", "Log only" }, { "Auto", "On" } };
			DeclaredSetting dropdown = MakeLabelledRow(SettingKind::Choice, "Theme");
			dropdown.items = { { "dark", "Dark" }, { "light", "Light" } };
			dropdown.choiceStyle = ChoiceStyle::Dropdown;
			DeclaredSetting slider = MakeLabelledRow(SettingKind::Number, "Save every");
			slider.minimum = 1;
			slider.maximum = 120;
			DeclaredSetting field = slider;
			field.numberStyle = NumberStyle::Field;
			DeclaredSetting named = slider;
			named.items = { { "screen", "Screen rate" } };
			DeclaredSetting flags = MakeFlagsRow();
			flags.label = "Zones";

			ModPage page;
			page.settings = {
				MakeRowSetting(MakeLabelledRow(SettingKind::Heading, "Main settings"), ""),
				MakeRowSetting(MakeLabelledRow(SettingKind::Note, "First line\nSecond line"), ""),
				MakeRowSetting(MakeCheckboxRow(), "on"),
				MakeRowSetting(radio, "Off"),
				MakeRowSetting(dropdown, "dark"),
				MakeRowSetting(slider, "15"),
				MakeRowSetting(field, "15"),
				MakeRowSetting(named, "screen"),
				MakeRowSetting(MakeLabelledRow(SettingKind::Text, "Caption"), "Hello"),
				MakeRowSetting(flags, "Residential"),
				MakeRowSetting(MakeLabelledRow(SettingKind::Heading, "More settings"), ""),
			};

			CheckLines(run, BuildDisplayLines(page, wrapper), {
				{ LineKind::Heading, 0, 0, "" },
				{ LineKind::NoteLine, 1, 0, "First line" },
				{ LineKind::NoteLine, 1, 0, "Second line" },
				{ LineKind::Checkbox, 2, 0, "" },
				{ LineKind::RadioOption, 3, 0, "" },
				{ LineKind::RadioOption, 3, 1, "" },
				{ LineKind::RadioOption, 3, 2, "" },
				{ LineKind::Dropdown, 4, 0, "" },
				{ LineKind::Slider, 5, 0, "" },
				{ LineKind::Field, 6, 0, "" },
				{ LineKind::NamedNumber, 7, 0, "" },
				{ LineKind::Text, 8, 0, "" },
				{ LineKind::FlagName, 9, 0, "" },
				{ LineKind::FlagName, 9, 1, "" },
				{ LineKind::Blank, 10, 0, "" },
				{ LineKind::Heading, 10, 0, "" },
			});

			// A row this plugin cannot read in full is its label alone, whatever its kind: a
			// choice without items, a number without a range, an unknown kind kept as a
			// heading and a note each take one line, with no blank line before a heading
			run.BeginCase("Display lines: rows that need a newer plugin");
			std::vector<DeclaredSetting> newerRows = {
				MakeLabelledRow(SettingKind::Checkbox, "Later checkbox"),
				MakeLabelledRow(SettingKind::Choice, "Later choice"),
				MakeLabelledRow(SettingKind::Number, "Later number"),
				MakeLabelledRow(SettingKind::Heading, "Shortcut"),
				MakeLabelledRow(SettingKind::Note, "A later note\nin two lines"),
				MakeFlagsRow(),
			};

			page.settings = { MakeRowSetting(MakeCheckboxRow(), "on") };
			for (DeclaredSetting& row : newerRows)
			{
				row.needsNewerPlugin = true;
				page.settings.push_back(MakeRowSetting(row, ""));
			}

			CheckLines(run, BuildDisplayLines(page, wrapper), {
				{ LineKind::Checkbox, 0, 0, "" },
				{ LineKind::LabelOnly, 1, 0, "" },
				{ LineKind::LabelOnly, 2, 0, "" },
				{ LineKind::LabelOnly, 3, 0, "" },
				{ LineKind::LabelOnly, 4, 0, "" },
				{ LineKind::LabelOnly, 5, 0, "" },
				{ LineKind::LabelOnly, 6, 0, "" },
			});

			run.BeginCase("Display lines: an empty page");
			CheckLines(run, BuildDisplayLines(ModPage(), wrapper), {});
		}

		/** "1 change", else the plural, zero included. */
		void TestChangeCount(TestRun& run)
		{
			run.BeginCase("Change count");
			CHECK_EQUAL(run, DescribeChangeCount(0), "0 changes");
			CHECK_EQUAL(run, DescribeChangeCount(1), "1 change");
			CHECK_EQUAL(run, DescribeChangeCount(2), "2 changes");
			CHECK_EQUAL(run, DescribeChangeCount(11), "11 changes");
			CHECK_EQUAL(run, DescribeChangeCount(21), "21 changes");
			CHECK_EQUAL(run, DescribeChangeCount(1000000), "1000000 changes");
		}

		/** Checks a page's notes against the ones expected, in order, text and severity. */
		void CheckNotes(TestRun& run, std::vector<HostNote> const& notes, std::vector<HostNote> const& expected)
		{
			if (!CHECK_EQUAL(run, notes.size(), expected.size()))
			{
				return;
			}

			for (size_t index = 0; index < notes.size(); ++index)
			{
				CHECK_EQUAL(run, notes[index].text, expected[index].text);
				CHECK_EQUAL(run, notes[index].severity, expected[index].severity);
			}
		}

		/** The page notice is the most serious note, the first of its severity, never a plain one. */
		void TestPageNotice(TestRun& run)
		{
			run.BeginCase("Page notice: no notes");
			CHECK(run, FindPageNotice({}) == nullptr);

			run.BeginCase("Page notice: plain notes only");
			std::vector<HostNote> const plain = { { "A", NoteSeverity::Plain }, { "B", NoteSeverity::Plain } };
			CHECK(run, FindPageNotice(plain) == nullptr);

			run.BeginCase("Page notice: the first warning over information");
			std::vector<HostNote> const mixed = {
				{ "Plain", NoteSeverity::Plain },
				{ "First information", NoteSeverity::Information },
				{ "First warning", NoteSeverity::Warning },
				{ "Second information", NoteSeverity::Information },
				{ "Second warning", NoteSeverity::Warning },
			};
			HostNote const* notice = FindPageNotice(mixed);
			if (CHECK(run, notice != nullptr))
			{
				CHECK_EQUAL(run, notice->text, "First warning");
				CHECK_EQUAL(run, notice->severity, NoteSeverity::Warning);
			}

			run.BeginCase("Page notice: an error after a warning wins");
			std::vector<HostNote> const withError = { { "Warning", NoteSeverity::Warning }, { "First error", NoteSeverity::Error }, { "Second error", NoteSeverity::Error } };
			notice = FindPageNotice(withError);
			if (CHECK(run, notice != nullptr))
			{
				CHECK_EQUAL(run, notice->text, "First error");
			}
		}

		/** SC4 Options API's own page: folders, the session, the queue and the start's report. */
		void TestOptionsApiNotes(TestRun& run)
		{
			QueueReport const emptyReport{};

			run.BeginCase("Options API page: no session, no folders");
			OptionsApiPageFacts facts;
			CheckNotes(run, BuildOptionsApiNotes(facts, emptyReport), { { VERSION_NOTE, NoteSeverity::Plain }, { NO_SESSION_NOTE, NoteSeverity::Error } });

			// The folders show when they were found, though the session did not start; the
			// report says nothing then, as nothing was applied
			run.BeginCase("Options API page: no session, both folders found");
			facts.hasFolders = true;
			facts.gameFolder = "C:\\Games\\SimCity 4\\Plugins";
			facts.userFolder = "C:\\Users\\J\xC3\xBCrgen\\Documents\\SimCity 4\\Plugins";
			facts.waitingChanges = 2;
			QueueReport ignored;
			ignored.savedChanges = 1;
			ignored.problems.push_back("Ignored.");
			CheckNotes(run, BuildOptionsApiNotes(facts, ignored), {
				{ VERSION_NOTE, NoteSeverity::Plain },
				{ "The game's Plugins folder: C:\\Games\\SimCity 4\\Plugins", NoteSeverity::Plain },
				{ "Your Plugins folder: C:\\Users\\J\xC3\xBCrgen\\Documents\\SimCity 4\\Plugins", NoteSeverity::Plain },
				{ NO_SESSION_NOTE, NoteSeverity::Error },
			});

			run.BeginCase("Options API page: one folder, nothing to report");
			facts.isSessionStarted = true;
			facts.isSameFolder = true;
			facts.waitingChanges = 0;
			std::vector<HostNote> notes = BuildOptionsApiNotes(facts, emptyReport);
			CheckNotes(run, notes, { { VERSION_NOTE, NoteSeverity::Plain }, { "Both Plugins folders are C:\\Games\\SimCity 4\\Plugins.", NoteSeverity::Plain } });
			CHECK(run, FindPageNotice(notes) == nullptr);

			// One of each, in the singular; a DLL named twice in any case is said once
			run.BeginCase("Options API page: one change of each kind");
			facts.isSameFolder = false;
			facts.waitingChanges = 1;
			QueueReport report;
			report.savedChanges = 1;
			report.failedChanges = 1;
			report.heldChanges = 1;
			report.droppedForMissingDll = { "Gone.dll", "GONE.DLL", "Other.dll" };
			report.restoredFiles = { "Torn.ini" };
			report.virtualStoreFiles = { "Program.ini" };
			report.problems = { "Pending.ini could not be read (the file is in use, error 32), so the changes in it wait for the next start." };
			notes = BuildOptionsApiNotes(facts, report);
			CheckNotes(run, notes, {
				{ VERSION_NOTE, NoteSeverity::Plain },
				{ "The game's Plugins folder: C:\\Games\\SimCity 4\\Plugins", NoteSeverity::Plain },
				{ "Your Plugins folder: C:\\Users\\J\xC3\xBCrgen\\Documents\\SimCity 4\\Plugins", NoteSeverity::Plain },
				{ "1 change waits for the game to close.", NoteSeverity::Information },
				{ "1 change from the last session was saved at this start. Mods that started before SC4 Options API use it from the next start.", NoteSeverity::Information },
				{ "1 change could not be saved; it is tried again when the game closes.", NoteSeverity::Warning },
				{ "The changes for Gone.dll were dropped: Gone.dll is no longer installed.", NoteSeverity::Information },
				{ "The changes for Other.dll were dropped: Other.dll is no longer installed.", NoteSeverity::Information },
				{ "Torn.ini was being saved when the game stopped. SC4 Options API put back the version from before.", NoteSeverity::Warning },
				{ "Program.ini was saved for the game only: Windows keeps the change in its VirtualStore, so Notepad and sc4pac see the old file.", NoteSeverity::Information },
				{ "Pending.ini could not be read (the file is in use, error 32), so the changes in it wait for the next start.", NoteSeverity::Error },
			});

			HostNote const* const notice = FindPageNotice(notes);
			if (CHECK(run, notice != nullptr))
			{
				CHECK_EQUAL(run, notice->severity, NoteSeverity::Error);
			}

			run.BeginCase("Options API page: several changes");
			facts.waitingChanges = 3;
			QueueReport several;
			several.savedChanges = 2;
			several.failedChanges = 4;
			CheckNotes(run, BuildOptionsApiNotes(facts, several), {
				{ VERSION_NOTE, NoteSeverity::Plain },
				{ "The game's Plugins folder: C:\\Games\\SimCity 4\\Plugins", NoteSeverity::Plain },
				{ "Your Plugins folder: C:\\Users\\J\xC3\xBCrgen\\Documents\\SimCity 4\\Plugins", NoteSeverity::Plain },
				{ "3 changes wait for the game to close.", NoteSeverity::Information },
				{ "2 changes from the last session were saved at this start. Mods that started before SC4 Options API use them from the next start.", NoteSeverity::Information },
				{ "4 changes could not be saved; they are tried again when the game closes.", NoteSeverity::Warning },
			});

			// An unfinished save holds every write back until the next start, the close's too
			run.BeginCase("Options API page: changes waiting for an unfinished save");
			several.isWaitingForRepair = true;
			CheckNotes(run, BuildOptionsApiNotes(facts, several), {
				{ VERSION_NOTE, NoteSeverity::Plain },
				{ "The game's Plugins folder: C:\\Games\\SimCity 4\\Plugins", NoteSeverity::Plain },
				{ "Your Plugins folder: C:\\Users\\J\xC3\xBCrgen\\Documents\\SimCity 4\\Plugins", NoteSeverity::Plain },
				{ "3 changes wait for the game to close.", NoteSeverity::Information },
				{ "2 changes from the last session were saved at this start. Mods that started before SC4 Options API use them from the next start.", NoteSeverity::Information },
				{ "4 changes could not be saved; they are tried again at the next start.", NoteSeverity::Warning },
			});
		}

		/** The facts of a DLL named Foo, running, with nothing to say beyond its checkbox. */
		DllPageFacts MakeDllFacts(void)
		{
			DllPageFacts facts;
			facts.name = "Foo";
			return facts;
		}

		/** A DLL's page: its checkbox, its problems, this start and the last Accept. */
		void TestDllNotes(TestRun& run)
		{
			run.BeginCase("DLL page: nothing to say but the checkbox");
			std::vector<HostNote> notes = BuildDllNotes(MakeDllFacts());
			CheckNotes(run, notes, { { NO_SETTINGS_NOTE, NoteSeverity::Plain } });
			CHECK(run, FindPageNotice(notes) == nullptr);

			// Without a session no checkbox switches anything, so the page says so and leads
			// with it, and promises no clean line; a refusal found in the file still shows
			run.BeginCase("DLL page: no session");
			DllPageFacts facts = MakeDllFacts();
			facts.isSessionStarted = false;
			facts.isOnOnlyByComment = true;
			facts.switchProblem = "Foo.ini has [Admin] more than once, so programs disagree on which one counts. Keep one to switch the mod here.";
			notes = BuildDllNotes(facts);
			CheckNotes(run, notes, {
				{ NO_SETTINGS_WITHOUT_SWITCH_NOTE, NoteSeverity::Plain },
				{ NO_SESSION_NOTE, NoteSeverity::Error },
				{ facts.switchProblem, NoteSeverity::Error },
			});

			HostNote const* notice = FindPageNotice(notes);
			if (CHECK(run, notice != nullptr))
			{
				CHECK_EQUAL(run, notice->text, NO_SESSION_NOTE);
			}

			// Another copy of SC4 Options API has no checkbox, so nothing about switching it
			run.BeginCase("DLL page: another copy of SC4 Options API");
			facts = MakeDllFacts();
			facts.isOptionsApiCopy = true;
			facts.isInBothFolders = true;
			facts.isOnOnlyByComment = true;
			facts.switchProblem = "Not shown.";
			notes = BuildDllNotes(facts);
			CheckNotes(run, notes, { { COPY_NOTE, NoteSeverity::Warning }, { BOTH_FOLDERS_NOTE, NoteSeverity::Warning } });
			notice = FindPageNotice(notes);
			if (CHECK(run, notice != nullptr))
			{
				CHECK_EQUAL(run, notice->text, COPY_NOTE);
			}

			run.BeginCase("DLL page: another copy, without a session");
			facts.isSessionStarted = false;
			CheckNotes(run, BuildDllNotes(facts), { { COPY_NOTE, NoteSeverity::Warning }, { BOTH_FOLDERS_NOTE, NoteSeverity::Warning } });

			run.BeginCase("DLL page: both folders, a refusal and a comment after the value");
			facts = MakeDllFacts();
			facts.isInBothFolders = true;
			facts.isOnOnlyByComment = true;
			facts.switchProblem = "Problem.";
			CheckNotes(run, BuildDllNotes(facts), {
				{ NO_SETTINGS_NOTE, NoteSeverity::Plain },
				{ BOTH_FOLDERS_NOTE, NoteSeverity::Warning },
				{ "Problem.", NoteSeverity::Error },
				{ CLEAN_LINE_NOTE, NoteSeverity::Information },
			});

			run.BeginCase("DLL page: did not load");
			facts = MakeDllFacts();
			facts.state = ListState::DidNotLoad;
			CheckNotes(run, BuildDllNotes(facts), {
				{ NO_SETTINGS_NOTE, NoteSeverity::Plain },
				{ "Foo did not load at this start. SC4OptionsAPI.log lists every DLL the game loaded.", NoteSeverity::Warning },
			});

			// Put in a folder during play and not running: only a switch queued on here says it
			// runs from the next start, since one on by its file mostly failed to load already
			run.BeginCase("DLL page: added after the start, not running");
			facts.state = ListState::AddedAfterStart;
			CheckNotes(run, BuildDllNotes(facts), {
				{ NO_SETTINGS_NOTE, NoteSeverity::Plain },
				{ "Foo was put in a Plugins folder after the game started and is not running. The game tries to load it at the next start.", NoteSeverity::Information },
			});

			run.BeginCase("DLL page: added after the start, switched on in the queue");
			facts.isQueuedOn = true;
			CheckNotes(run, BuildDllNotes(facts), {
				{ NO_SETTINGS_NOTE, NoteSeverity::Plain },
				{ "Foo was put in a Plugins folder after the game started. It runs from the next start.", NoteSeverity::Information },
			});

			// The other states have their words in the list and no note of their own
			ListState const quietStates[] = { ListState::Running, ListState::OffAtNextStart, ListState::OnAtNextStart, ListState::Off };
			for (ListState const state : quietStates)
			{
				run.BeginCase("DLL page: a state the list's words say alone");
				facts = MakeDllFacts();
				facts.state = state;
				facts.isQueuedOn = true;
				CheckNotes(run, BuildDllNotes(facts), { { NO_SETTINGS_NOTE, NoteSeverity::Plain } });
			}

			run.BeginCase("DLL page: needed by other mods, on");
			facts = MakeDllFacts();
			facts.neededReason = "The Network Addon Mod's networks are built on it.";
			CheckNotes(run, BuildDllNotes(facts), { { NO_SETTINGS_NOTE, NoteSeverity::Plain } });

			run.BeginCase("DLL page: needed by other mods, off");
			facts.isOnAtNextStart = false;
			CheckNotes(run, BuildDllNotes(facts), {
				{ NO_SETTINGS_NOTE, NoteSeverity::Plain },
				{ "Foo is needed by other mods: The Network Addon Mod's networks are built on it. They may stop working while it is off.", NoteSeverity::Error },
			});

			run.BeginCase("DLL page: what the last Accept said");
			facts = MakeDllFacts();
			facts.savedNote = "Foo.ini is written when the game closes.";
			facts.failure = "Not saved: access denied (error 5).";
			CheckNotes(run, BuildDllNotes(facts), {
				{ NO_SETTINGS_NOTE, NoteSeverity::Plain },
				{ "Foo.ini is written when the game closes.", NoteSeverity::Information },
				{ "Not saved: access denied (error 5).", NoteSeverity::Error },
			});

			// A refusal at Accept is the sentence the switch's problem gives once the file is
			// read again, so it shows once; a different failure shows beside it
			run.BeginCase("DLL page: a failure the switch's problem already says");
			facts = MakeDllFacts();
			facts.switchProblem = "Foo.ini cannot be read (the file is in use, error 32), so the mod cannot be switched here.";
			facts.failure = facts.switchProblem;
			CheckNotes(run, BuildDllNotes(facts), { { NO_SETTINGS_NOTE, NoteSeverity::Plain }, { facts.switchProblem, NoteSeverity::Error } });

			run.BeginCase("DLL page: a failure other than the switch's problem");
			facts.failure = "This change cannot be kept: Pending.ini cannot hold it.";
			CheckNotes(run, BuildDllNotes(facts), {
				{ NO_SETTINGS_NOTE, NoteSeverity::Plain },
				{ facts.switchProblem, NoteSeverity::Error },
				{ "This change cannot be kept: Pending.ini cannot hold it.", NoteSeverity::Error },
			});

			// A mod with settings shows them below the notes, so the page never says it knows
			// none; everything else is said as before
			run.BeginCase("DLL page: a mod with settings");
			facts = MakeDllFacts();
			facts.hasSettings = true;
			notes = BuildDllNotes(facts);
			CheckNotes(run, notes, {});
			CHECK(run, FindPageNotice(notes) == nullptr);

			facts.isInBothFolders = true;
			facts.state = ListState::DidNotLoad;
			facts.savedNote = "Foo.ini is written when the game closes.";
			CheckNotes(run, BuildDllNotes(facts), {
				{ BOTH_FOLDERS_NOTE, NoteSeverity::Warning },
				{ "Foo did not load at this start. SC4OptionsAPI.log lists every DLL the game loaded.", NoteSeverity::Warning },
				{ "Foo.ini is written when the game closes.", NoteSeverity::Information },
			});

			run.BeginCase("DLL page: a mod with settings, no session");
			facts = MakeDllFacts();
			facts.hasSettings = true;
			facts.isSessionStarted = false;
			CheckNotes(run, BuildDllNotes(facts), { { NO_SESSION_NOTE, NoteSeverity::Error } });

			run.BeginCase("DLL page: another copy of SC4 Options API with settings");
			facts.isOptionsApiCopy = true;
			CheckNotes(run, BuildDllNotes(facts), { { COPY_NOTE, NoteSeverity::Warning } });
		}

		/** Every refusal names the file and what to fix; a file that cannot be read or written says why. */
		void TestSwitchSentences(TestRun& run)
		{
			run.BeginCase("Switch refusals");
			CHECK_EQUAL(run, DescribeSwitchRefusal(SwitchRefusal::None, "Foo.ini"), "");
			CHECK_EQUAL(run, DescribeSwitchRefusal(SwitchRefusal::Unreadable, "Foo.ini"), "Foo.ini is UTF-16 text, holds a NUL byte or is over 1 MiB, so SC4 Options API cannot edit it. Save it as plain text to switch the mod here.");
			CHECK_EQUAL(run, DescribeSwitchRefusal(SwitchRefusal::MarkBeforeAdmin, "Foo.ini"), "Foo.ini starts with a byte order mark right before [Admin], so the game cannot see that section. Save it without the mark to switch the mod here.");
			CHECK_EQUAL(run, DescribeSwitchRefusal(SwitchRefusal::UnusualAdminHeader, "Foo.ini"), "Foo.ini has spaces inside the brackets of [Admin] or text after them, which some programs cannot read. Write the line as [Admin] alone to switch the mod here.");
			CHECK_EQUAL(run, DescribeSwitchRefusal(SwitchRefusal::DuplicateAdmin, "Foo.ini"), "Foo.ini has [Admin] more than once, so programs disagree on which one counts. Keep one to switch the mod here.");
			CHECK_EQUAL(run, DescribeSwitchRefusal(SwitchRefusal::DuplicateEnabled, "Foo.ini"), "Foo.ini has Enabled more than once under [Admin], so programs disagree on which one counts. Keep one to switch the mod here.");
			CHECK_EQUAL(run, DescribeSwitchRefusal(SwitchRefusal::NotReadBack, "Foo.ini"), "SC4 Options API could not switch the mod in Foo.ini without changing other lines. Set Enabled under [Admin] to true or false by hand to switch it.");

			// The reason comes in DescribeReadFailureInsideBrackets' words, so no bracket opens
			// inside another, and the sentence is the one a settings page says of the same file
			run.BeginCase("A loader ini that is read-only or could not be read");
			CHECK_EQUAL(run, DescribeReadOnlyIni("Foo.ini"), "Foo.ini is read-only, so the mod cannot be switched here. Clear its read-only attribute to switch it.");
			CHECK_EQUAL(run, DescribeUnreadIni("Foo.ini", "the file is in use, error 32"), "Foo.ini cannot be read (the file is in use, error 32), so the mod cannot be switched here.");
			CHECK_EQUAL(run, DescribeUnreadIni("Foo.ini", "Windows error 1117"), "Foo.ini cannot be read (Windows error 1117), so the mod cannot be switched here.");
			CHECK_EQUAL(run, DescribeUnreadIni("Foo.ini", ""), "Foo.ini cannot be read, so the mod cannot be switched here.");
		}

		/** A write in place that failed: the writer's reason, or the outcome's, and the backup when the file may be damaged. */
		void TestWriteFailure(TestRun& run)
		{
			run.BeginCase("Write failure: the writer's reason");
			IniWriteReport report;
			report.outcome = IniWriteOutcome::WriteFailed;
			report.reason = "access denied (error 5)";
			CHECK_EQUAL(run, DescribeWriteFailure(report, "C:\\State\\Backups\\User\\Foo.previous.ini"), "Not saved: access denied (error 5).");

			report.reason = "the backup could not be made (access denied, error 5).";
			CHECK_EQUAL(run, DescribeWriteFailure(report, "C:\\State\\Backups\\User\\Foo.previous.ini"), "Not saved: the backup could not be made (access denied, error 5).");

			// Each outcome the writer left without words gets its own
			run.BeginCase("Write failure: the outcome's words");
			report.reason.clear();
			report.outcome = IniWriteOutcome::ChangedMeanwhile;
			CHECK_EQUAL(run, DescribeWriteFailure(report, ""), "Not saved: the file changed meanwhile.");
			report.outcome = IniWriteOutcome::BackupFailed;
			CHECK_EQUAL(run, DescribeWriteFailure(report, ""), "Not saved: the backup could not be made.");
			report.outcome = IniWriteOutcome::JournalFailed;
			CHECK_EQUAL(run, DescribeWriteFailure(report, ""), "Not saved: the journal could not be written.");
			report.outcome = IniWriteOutcome::UnfinishedWrite;
			CHECK_EQUAL(run, DescribeWriteFailure(report, ""), "Not saved: an earlier save is not finished; SC4 Options API repairs it at the next start.");
			report.outcome = IniWriteOutcome::ReadBackDiffered;
			CHECK_EQUAL(run, DescribeWriteFailure(report, ""), "Not saved: the file read back differently.");
			report.outcome = IniWriteOutcome::WriteFailed;
			CHECK_EQUAL(run, DescribeWriteFailure(report, ""), "Not saved: the file could not be written.");

			run.BeginCase("Write failure: the old bytes not back");
			report.reason = "part of the file is locked (error 33)";
			report.areOldBytesBack = false;
			CHECK_EQUAL(run, DescribeWriteFailure(report, "C:\\State\\Backups\\User\\Foo.previous.ini"), "Not saved: part of the file is locked (error 33). The file may be damaged; its backup is in C:\\State\\Backups\\User\\Foo.previous.ini.");
		}

		/** What the queue says: a refused change, what the close writes, the VirtualStore and a needed mod. */
		void TestQueueSentences(TestRun& run)
		{
			run.BeginCase("Queue failure");
			CHECK_EQUAL(run, DescribeQueueFailure("Pending.ini cannot hold it"), "This change cannot be kept: Pending.ini cannot hold it.");
			CHECK_EQUAL(run, DescribeQueueFailure("Pending.ini could not be saved (access denied, error 5)."), "This change cannot be kept: Pending.ini could not be saved (access denied, error 5).");

			// Only an item with no source edits a file in place; every source creates it
			run.BeginCase("Queued write");
			CHECK_EQUAL(run, DescribeQueuedWrite("Foo.ini", CreationSource::None), "Foo.ini is written when the game closes.");
			CHECK_EQUAL(run, DescribeQueuedWrite("Foo.ini", CreationSource::Pacnew), "Foo.ini is created when the game closes.");
			CHECK_EQUAL(run, DescribeQueuedWrite("Foo.ini", CreationSource::Declaration), "Foo.ini is created when the game closes.");
			CHECK_EQUAL(run, DescribeQueuedWrite("Foo.ini", CreationSource::Edits), "Foo.ini is created when the game closes.");

			run.BeginCase("VirtualStore write");
			CHECK_EQUAL(run, DescribeVirtualStoreWrite("C:\\Users\\Player\\AppData\\Local\\VirtualStore\\Program Files (x86)\\SimCity 4\\Plugins\\Foo.ini"), "Saved for the game only. Windows keeps this change in C:\\Users\\Player\\AppData\\Local\\VirtualStore\\Program Files (x86)\\SimCity 4\\Plugins\\Foo.ini; Notepad and sc4pac see the old file.");

			run.BeginCase("Needed mod");
			CHECK_EQUAL(run, DescribeNeededMod("NAM", "The Network Addon Mod's networks are built on it."), "NAM is needed by other mods: The Network Addon Mod's networks are built on it. They may stop working while it is off.");
		}

		/** The notice box lists the lines shown, then counts the rest. */
		/** The page notice and its note sharing the note's text (7.5), so nothing shows twice. */
		void TestNoticeSplit(TestRun& run)
		{
			// The read-only note of the run where its first sentence showed twice, in short
			constexpr char const* NOTE = "Abc.ini is read-only, so its settings cannot be changed. Clear its read-only attribute.";

			run.BeginCase("Notice split: the whole note fits");
			LengthRuler wide(200);
			CheckSplit(run, SplitPageNotice(NOTE, wide), NOTE, "", false);

			run.BeginCase("Notice split: whole sentences, the rest below");
			LengthRuler sentence(60);
			CheckSplit(run, SplitPageNotice(NOTE, sentence), "Abc.ini is read-only, so its settings cannot be changed.", "Clear its read-only attribute.", false);
			LengthRuler exact(56);
			CheckSplit(run, SplitPageNotice(NOTE, exact), "Abc.ini is read-only, so its settings cannot be changed.", "Clear its read-only attribute.", false);

			run.BeginCase("Notice split: a first sentence cut at a word, the note going on after it");
			LengthRuler narrow(30);
			CheckSplit(run, SplitPageNotice(NOTE, narrow), "Abc.ini is read-only, so...", "...its settings cannot be changed. Clear its read-only attribute.", false);
			LengthRuler oneShort(55);
			CheckSplit(run, SplitPageNotice(NOTE, oneShort), "Abc.ini is read-only, so its settings cannot be...", "...changed. Clear its read-only attribute.", false);

			// "Abc.ini is read-only, so..." needs 27, so at 26 the cut comes after the comma,
			// which is dropped rather than left hanging before the points
			run.BeginCase("Notice split: a comma before the cut dropped");
			LengthRuler afterComma(26);
			CheckSplit(run, SplitPageNotice(NOTE, afterComma), "Abc.ini is read-only...", "...so its settings cannot be changed. Clear its read-only attribute.", false);
			LengthRuler semicolon(20);
			CheckSplit(run, SplitPageNotice("First part; second part follows here.", semicolon), "First part...", "...second part follows here.", false);

			run.BeginCase("Notice split: a first word too wide leaves the note whole below");
			LengthRuler tiny(8);
			CheckSplit(run, SplitPageNotice(NOTE, tiny), "", "", true);
			CheckSplit(run, SplitPageNotice("Unbroken", tiny), "Unbroken", "", false);
			CheckSplit(run, SplitPageNotice("Unbrokenword", tiny), "", "", true);

			// The note is 87 characters: at 86 its last sentence, which ends the note without a
			// space after it, goes below; at 87 the whole note fits
			run.BeginCase("Notice split: the last sentence by one character");
			LengthRuler oneCharacterShort(86);
			CheckSplit(run, SplitPageNotice(NOTE, oneCharacterShort), "Abc.ini is read-only, so its settings cannot be changed.", "Clear its read-only attribute.", false);
			LengthRuler whole(87);
			CheckSplit(run, SplitPageNotice(NOTE, whole), NOTE, "", false);

			run.BeginCase("Replace note lines: the rest takes the note's place");
			LineBreakWrapper wrapper;
			std::vector<DisplayLine> const lines = {
				{ LineKind::NoteLine, 0, 0, "Abc.ini is read-only, so its" },
				{ LineKind::NoteLine, 0, 0, "settings cannot be changed." },
				{ LineKind::Blank, 1, 0, "" },
				{ LineKind::Heading, 1, 0, "" },
				{ LineKind::NoteLine, 2, 0, "Another note." },
				{ LineKind::Checkbox, 3, 0, "" },
			};
			CheckLines(run, ReplaceNoteLines(lines, 0, "...its settings\ncannot be changed.", wrapper), {
				{ LineKind::NoteLine, 0, 0, "...its settings" },
				{ LineKind::NoteLine, 0, 0, "cannot be changed." },
				{ LineKind::Blank, 1, 0, "" },
				{ LineKind::Heading, 1, 0, "" },
				{ LineKind::NoteLine, 2, 0, "Another note." },
				{ LineKind::Checkbox, 3, 0, "" },
			});
			CheckLines(run, ReplaceNoteLines(lines, 2, "Shorter.", wrapper), {
				{ LineKind::NoteLine, 0, 0, "Abc.ini is read-only, so its" },
				{ LineKind::NoteLine, 0, 0, "settings cannot be changed." },
				{ LineKind::Blank, 1, 0, "" },
				{ LineKind::Heading, 1, 0, "" },
				{ LineKind::NoteLine, 2, 0, "Shorter." },
				{ LineKind::Checkbox, 3, 0, "" },
			});

			run.BeginCase("Replace note lines: an empty rest takes the note away, nothing else");
			CheckLines(run, ReplaceNoteLines(lines, 0, "", wrapper), {
				{ LineKind::Blank, 1, 0, "" },
				{ LineKind::Heading, 1, 0, "" },
				{ LineKind::NoteLine, 2, 0, "Another note." },
				{ LineKind::Checkbox, 3, 0, "" },
			});

			// A heading's blank line carries the heading's index, so only the note's own lines
			// give way when the note shares an index with nothing else
			std::vector<DisplayLine> const withBlank = {
				{ LineKind::Blank, 0, 0, "" },
				{ LineKind::NoteLine, 1, 0, "Note." },
			};
			CheckLines(run, ReplaceNoteLines(withBlank, 0, "", wrapper), {
				{ LineKind::Blank, 0, 0, "" },
				{ LineKind::NoteLine, 1, 0, "Note." },
			});
		}

		void TestNoticeLines(TestRun& run)
		{
			std::vector<std::string> const six = { "A", "B", "C", "D", "E", "F" };

			run.BeginCase("Notice lines: none");
			CHECK_EQUAL(run, JoinNoticeLines({}, 0), "");
			CHECK_EQUAL(run, JoinNoticeLines({}, 4), "");

			run.BeginCase("Notice lines: all shown");
			CHECK_EQUAL(run, JoinNoticeLines({ "A" }, 1), "A");
			CHECK_EQUAL(run, JoinNoticeLines({ "A", "B", "C", "D" }, 4), "A\nB\nC\nD");
			CHECK_EQUAL(run, JoinNoticeLines({ "A", "B" }, 9), "A\nB");

			run.BeginCase("Notice lines: the rest counted");
			CHECK_EQUAL(run, JoinNoticeLines(six, 4), "A\nB\nC\nD\nand 2 more.");
			CHECK_EQUAL(run, JoinNoticeLines(six, 1), "A\nand 5 more.");
			CHECK_EQUAL(run, JoinNoticeLines({ "A", "B" }, 1), "A\nand 1 more.");

			// Nothing shown still counts the rest, on the first line
			run.BeginCase("Notice lines: none shown");
			CHECK_EQUAL(run, JoinNoticeLines(six, 0), "and 6 more.");

			run.BeginCase("Notice lines: an empty line keeps its place");
			CHECK_EQUAL(run, JoinNoticeLines({ "", "B" }, 2), "\nB");
		}

		/** The list's rows around the separator between mods with settings and without (7.3). */
		void TestListRows(TestRun& run)
		{
			// Options API and two mods with settings, then three without: the separator is
			// row 3, and the rows below it show the entry one above
			run.BeginCase("ListRows: a separator between mods with settings and without");
			{
				ListRows const rows(6, 3);
				CHECK_EQUAL(run, rows.CountRows(), 7u);
				CHECK(run, !rows.IsSeparator(2));
				CHECK(run, rows.IsSeparator(3));
				CHECK(run, !rows.IsSeparator(4));

				size_t entry = 99;
				CHECK(run, rows.FindEntry(0, entry) && entry == 0);
				CHECK(run, rows.FindEntry(2, entry) && entry == 2);
				CHECK(run, !rows.FindEntry(3, entry));
				CHECK(run, rows.FindEntry(4, entry) && entry == 3);
				CHECK(run, rows.FindEntry(6, entry) && entry == 5);
				CHECK(run, !rows.FindEntry(7, entry));

				CHECK_EQUAL(run, rows.RowOfEntry(0), 0u);
				CHECK_EQUAL(run, rows.RowOfEntry(2), 2u);
				CHECK_EQUAL(run, rows.RowOfEntry(3), 4u);
				CHECK_EQUAL(run, rows.RowOfEntry(5), 6u);
			}

			// Step 5's list: only Options API above, every DLL below
			run.BeginCase("ListRows: every DLL without settings, the separator under Options API");
			{
				ListRows const rows(4, 1);
				CHECK_EQUAL(run, rows.CountRows(), 5u);
				CHECK(run, rows.IsSeparator(1));
				CHECK_EQUAL(run, rows.RowOfEntry(1), 2u);
			}

			// Nothing to divide: no separator above everything, below everything or in an
			// empty list
			run.BeginCase("ListRows: no separator when one side is empty");
			{
				ListRows const allWith(4, 4);
				ListRows const allWithout(4, 0);
				ListRows const empty(0, 0);
				CHECK_EQUAL(run, allWith.CountRows(), 4u);
				CHECK_EQUAL(run, allWithout.CountRows(), 4u);
				CHECK_EQUAL(run, empty.CountRows(), 0u);

				size_t entry = 99;
				for (size_t row = 0; row < 4; ++row)
				{
					CHECK(run, !allWith.IsSeparator(row) && !allWithout.IsSeparator(row));
					CHECK(run, allWith.FindEntry(row, entry) && entry == row);
					CHECK_EQUAL(run, allWithout.RowOfEntry(row), row);
				}

				CHECK(run, !empty.FindEntry(0, entry));
			}
		}
	}

	//// Public API

	void RunModOptionsPageTests(TestRun& run)
	{
		TestListMarks(run);
		TestListRows(run);
		TestStoringSettings(run);
		TestCheckboxValues(run);
		TestOtherValues(run);
		TestFlagValues(run);
		TestDisplayLines(run);
		TestChangeCount(run);
		TestPageNotice(run);
		TestNoticeSplit(run);
		TestOptionsApiNotes(run);
		TestDllNotes(run);
		TestSwitchSentences(run);
		TestWriteFailure(run);
		TestQueueSentences(run);
		TestNoticeLines(run);
	}
}
