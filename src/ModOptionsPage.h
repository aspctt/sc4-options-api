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
#include "SettingKinds.h"
#include "SettingValues.h"

#include <stddef.h>
#include <stdint.h>

#include <string>
#include <string_view>
#include <vector>

/**
 * A mod's page in the Mod Options window, as the window shows it: its settings, their values
 * while the window is open, the display lines the page's pooled rows show
 * (docs/mod-options.md 2.2 and 7.4), the words after its name in the list (7.3), and the
 * sentences the window shows about switches, saves and the start (6.5, 7.5 and 8).
 *
 * Nothing here calls the game, or any other module's code, so it can be tested on its own. A
 * value is kept as text, the way the mod's ini spells it, and numbers are read as whole numbers
 * scaled by their decimal places, so no rounding of floating point can change what is written.
 */
namespace optionsapi
{
	//// Types

	// The storage modules' types the sentences below are built from. Declared here rather than
	// included, so the pure page code does not take in the file and queue modules' whole
	// interfaces. Each enum is declared with the underlying type its own header gives it,
	// which the compiler holds them to.
	struct IniWriteReport;
	struct QueueReport;
	enum class SwitchRefusal : uint32_t;
	enum class CreationSource : uint32_t;

	/** What a row of a page is, besides one of the mod's own settings. */
	enum class SettingRole : uint32_t
	{
		// A row of the mod's declaration, whose value lives in its ini
		Declared,

		// A host note SC4 Options API puts at the top of the page: kind Note, storing nothing
		HostNote,

		// The host checkbox "Create X.ini with the settings below" of a FileRequired page whose
		// file is missing (docs/mod-options.md 6.3): ticked, Accept queues the file's creation
		// even without other changes. Its value is its row's on or off word. Not named
		// CreateFile, which windows.h defines as a macro for CreateFileA or CreateFileW.
		CreateFileRow,
	};

	/** One setting of a page, and its value while the window is open. */
	struct PageSetting
	{
		std::string id;
		SettingKind kind = SettingKind::Checkbox;
		std::string label;
		std::string description;
		uint32_t indent = 0;

		// A choice's options, a number's named values, or a set's flag names
		std::vector<ChoiceItem> items;
		ChoiceStyle choiceStyle = ChoiceStyle::Automatic;
		NumberStyle numberStyle = NumberStyle::Automatic;

		// A number's range and step, scaled by 10 to the power of its decimal places
		int64_t minimum = 0;
		int64_t maximum = 0;
		int64_t step = 1;
		uint32_t decimals = 0;
		std::string unit;

		// A checkbox's two words, as the ini spells them
		std::string onWord = "true";
		std::string offWord = "false";

		// The most bytes a text may hold
		uint32_t maximumLength = 260;

		// The value as the ini spells it: the default, the one the window opened with, and the
		// one chosen since
		std::string defaultValue;
		std::string openedValue;
		std::string value;

		// Whether a change waits for the next start: the row's Effect is NextStart, its mod does
		// not run this session, or its file is written only when the game closes (2.4)
		bool isNextStart = true;

		// What the row is, and the declaration's row behind it, whose rules read, compare and
		// spell its values (SettingValues.h). A copy, so a page needs nothing else kept alive.
		// The display fields above are filled from it, except that items may end with one
		// more, the "Other: <value>" entry for a choice value the row does not list (4.5),
		// which the row's own items never hold. A host CreateFile row has a checkbox row made
		// up for it.
		SettingRole role = SettingRole::Declared;
		DeclaredSetting row;

		// The file the value lives in, by its full path, as the page's SettingsFileFacts name
		// it; empty for headings, notes and host notes
		std::string filePath;

		// What the file held for the row's key when the window opened, before the queue's
		// value was laid over it: whether the key was there, and its value after the row's
		// comment rule. Accept compares the file with it to find a key someone else changed
		// meanwhile, which it leaves as they wrote it (6.2 rule 9).
		StoredKey openedFileKey;

		// The value this session runs with (2.4): what the row showed when the game started,
		// moved on after an Accept saved it as a Now row. Unknown for a mod added since the
		// start, or a row its declaration did not have then.
		bool hasRunningValue = false;
		std::string runningValue;

		// Why the row cannot be changed, as a whole sentence, or empty. A read-only row shows
		// its value greyed and keeps it.
		std::string readOnlyReason;

		// Whether a Text row may only take plain ASCII, as its file does not hold UTF-8, or the
		// file the close creates will not (6.2 rule 4), and the sentence CheckTypedText refuses
		// other text with: "X.ini does not hold UTF-8 text, so only plain ASCII can be saved
		// here.", or for a missing file how the close creates it, as the file is not there to
		// hold anything. Empty in a row made by hand, which then gets the first sentence.
		bool isAsciiOnly = false;
		std::string asciiOnlyReason;

		// Why the row is greyed by its EnabledBy condition with the values chosen now
		// (SettingsPage.h, RefreshGreyedSettings), or empty. A greyed row keeps and saves its
		// value (2.5).
		std::string greyedReason;

		// What the description says of the file's value when the row did not read it as
		// expected (4.5): beyond the range, more precise, or not a value the mod reads
		std::string valueNote;

		// The description's effect line: "Takes effect at the next start.", the EffectNote,
		// or "Takes effect at the next start: X.ini is written when the game closes."; empty
		// for a Now row without a note
		std::string effectText;

		// The description's last line, where the value lives: "Saved in SC4AutoSave.ini,
		// [AutoSave], IntervalInMinutes."
		std::string placeText;

		// Why the last Accept could not save the row ("Not saved: <reason>"), or empty
		std::string failure;
	};

	/** A mod's page. */
	struct ModPage
	{
		std::string name;
		std::string facts;
		std::string description;
		std::vector<PageSetting> settings;
	};

	/** How a mod's name is drawn in the list. */
	enum class ModMark : uint32_t
	{
		// Running, and on at the next start
		Normal,

		// Off, or not running this session
		Grey,

		// Its page has a problem, which its page says; wins over grey
		Red,
	};

	/** One entry of the mod list: the mod, its switch and its page. */
	struct ModEntry
	{
		std::string name;

		// Whether it has an on and off switch, which every DLL but SC4 Options API has, and
		// whether it is on at the next start
		bool hasSwitch = true;
		bool isOn = true;
		bool wasOnWhenOpened = true;

		ModPage page;
	};

	/**
	 * Where a mod in the list stands, this session and at the next start, which the words after
	 * its name say (docs/mod-options.md 7.3). A switched-off mod stays listed until the next
	 * start, so the list says what the next start does rather than hiding it.
	 */
	enum class ListState : uint32_t
	{
		// Running, and on at the next start: no words
		Running,

		// Running, and off at the next start: " (off at next start)"
		OffAtNextStart,

		// Not running, and on at the next start, having been off at this start: " (on at
		// next start)"
		OnAtNextStart,

		// Not running, and on at the next start, put in a Plugins folder after the game
		// started: " (new)", short enough for the list's 162 pixels to keep most of the name.
		// Its page says the whole of it.
		AddedAfterStart,

		// Not running, and off at the next start: " (off)"
		Off,

		// Not running, though it was on at this start and still is: " (did not load)"
		DidNotLoad,
	};

	/** What the list knows of a mod, from which the words after its name and its colour follow. */
	struct ListMarkFacts
	{
		// Whether it runs this session: the game's COM lists it with a module
		bool isRunning = true;

		// Whether the game loads it at the next start, as its checkbox shows now
		bool isOnAtNextStart = true;

		// Whether it was put in a Plugins folder after the game started, so this start never
		// saw it, and whether its loader ini let the game load it at this start
		bool wasAddedAfterStart = false;
		bool wasOnAtStart = true;

		// Whether other mods need it (docs/mod-options.md 6.5), which makes it off a problem
		bool isNeededByOthers = false;

		// Whether its page reports a problem of its own: a switch its loader ini refuses, a
		// file that cannot be read, a start that went wrong
		bool hasPageProblem = false;

		// Whether settings on its page changed and wait for Accept
		bool hasUnsavedEdits = false;

		// Whether an Accept of this opening failed to save it
		bool hasFailedSave = false;
	};

	/** How a mod's name is drawn in the list: its state, the words after it and its colour. */
	struct ListMark
	{
		ListState state = ListState::Running;

		// The words after the name, each starting with a space: the state's, then " *" for
		// unsaved edits, then " !" for a failed save
		std::string suffix;

		ModMark colour = ModMark::Normal;
	};

	/**
	 * How serious a host note on a page is. The page notice under the mod's name shows the
	 * most serious one, error before warning before information (docs/mod-options.md 7.5);
	 * a plain note only explains the page and never heads it.
	 */
	enum class NoteSeverity : uint32_t
	{
		Plain,
		Information,
		Warning,
		Error,
	};

	/** One host note of a page, before the page wraps it into display lines. */
	struct HostNote
	{
		std::string text;
		NoteSeverity severity = NoteSeverity::Plain;
	};

	/** What SC4 Options API's own page tells of this start, besides the start's report. */
	struct OptionsApiPageFacts
	{
		// Whether Mod Options started this session. Without it nothing can be switched or
		// saved, and the start did nothing to report.
		bool isSessionStarted = false;

		// Both Plugins folders, when they could be found, and whether they are one folder
		bool hasFolders = false;
		std::string gameFolder;
		std::string userFolder;
		bool isSameFolder = false;

		// The edits the queue holds now, one per key, which wait for the game to close
		size_t waitingChanges = 0;
	};

	/** What a DLL's page tells of it (docs/mod-options.md 6.5 and 7.3), as the window found it. */
	struct DllPageFacts
	{
		// The DLL's display name, which its sentences use, without the folder the list adds to
		// a DLL in both Plugins folders
		std::string name;

		// Whether Mod Options started this session: without it no checkbox switches anything
		bool isSessionStarted = true;

		// Whether SC4 Options API knows settings for it, which its page shows below these
		// notes; without, the page says the checkbox is all there is
		bool hasSettings = false;

		// Whether it is another copy of SC4 Options API, listed without a switch, since two
		// copies would change the same settings
		bool isOptionsApiCopy = false;

		// Whether a DLL of the same file name is in the other Plugins folder too
		bool isInBothFolders = false;

		// Where it stands, as the words after its name in the list say
		ListState state = ListState::Running;

		// Why its switch cannot be saved, a whole sentence naming the file, or empty
		std::string switchProblem;

		// Whether its Enabled reads as on to the game only because of text after the value,
		// such as "Enabled=false ; old note", which a switch here writes as a clean line
		bool isOnOnlyByComment = false;

		// Why other mods need it, or empty, and whether it is on at the next start: a needed
		// mod switched off says what may stop working
		std::string neededReason;
		bool isOnAtNextStart = true;

		// Whether the queue holds an Enabled=true for its loader ini, which the game's close
		// writes, so it is switched on for the next start rather than only left on
		bool isQueuedOn = false;

		// What the last Accept of this opening said of its switch: where the change went, and
		// why it failed
		std::string savedNote;
		std::string failure;
	};

	/** What one display line of a page is. */
	enum class LineKind : uint32_t
	{
		Blank,
		Heading,
		NoteLine,
		Checkbox,
		RadioOption,
		Dropdown,
		FlagName,
		Slider,
		Field,
		NamedNumber,
		Text,

		// A row that needs a newer SC4 Options API, whatever its kind: its label alone, with
		// no control, since its kind's fields were never read (4.6). Last, so a switch with a
		// default draws it as a label with nothing after it.
		LabelOnly,
	};

	/** One line of a page, shown in one pooled row. */
	struct DisplayLine
	{
		LineKind kind = LineKind::Blank;

		// The setting the line belongs to, and for a radio option or a flag, which item
		size_t setting = 0;
		size_t item = 0;

		// A note line's own text, already wrapped
		std::string text;
	};

	/**
	 * Splits a note's text into lines that fit the page. The window measures text with the
	 * game's fonts, which only it can reach, so it lends a wrapper of its own.
	 */
	class NoteWrapper
	{
	public:
		virtual std::vector<std::string> Wrap(std::string const& text) = 0;

	protected:
		~NoteWrapper(void) = default;
	};

	/**
	 * Tells whether a text fits the page notice's one line. The window measures text with the
	 * game's fonts, which only it can reach, so it lends a ruler of its own.
	 */
	class NoticeRuler
	{
	public:
		virtual bool FitsPageNotice(std::string const& text) = 0;

	protected:
		~NoticeRuler(void) = default;
	};

	/** How the page notice and the note it came from share that note's text (7.5). */
	struct NoticeSplit
	{
		// The notice's text: the note's first whole sentences, or its first words with "..."
		// after them
		std::string notice;

		// What the note keeps below the notice: the sentences after the notice's, or "..." and
		// the rest of the sentence the notice was cut in; empty when the notice holds it all
		std::string rest;

		// The note's first word alone does not fit the line, so the window shortens the whole
		// note for the notice and the note stays whole below; notice and rest are then empty
		bool isNoteWhole = false;
	};

	/**
	 * The mod list's rows (docs/mod-options.md 7.3): the entries in their order, with a
	 * separator line between those SC4 Options API knows settings for and those it knows none
	 * for, so the mods a player can change here come first. The entries must be ordered
	 * already, every one with settings before every one without; the separator stands before
	 * the first without, when there is one and an entry comes before it.
	 */
	class ListRows
	{
	public:
		ListRows(void) = default;

		/**
		 * Rows for a number of entries, the first without settings at firstWithoutSettings
		 * (the number of entries when every one has some)
		 */
		ListRows(size_t entries, size_t firstWithoutSettings);

		/** How many rows the list scrolls through, the separator included. */
		size_t CountRows(void) const;

		/** Whether a row is the separator. */
		bool IsSeparator(size_t row) const;

		/** The entry a row shows. False for the separator and for a row past the end. */
		bool FindEntry(size_t row, size_t& outEntry) const;

		/** The row an entry is shown in. */
		size_t RowOfEntry(size_t entry) const;

	private:
		size_t entryCount = 0;
		size_t separatorRow = 0;
		bool hasSeparator = false;
	};

	//// Constants

	// The most options a choice shows as radio buttons before it becomes a dropdown
	constexpr size_t MAXIMUM_RADIO_OPTIONS = 4;

	// The most steps a slider has before a number is shown as a field alone: a 160 pixel track
	// cannot reach more values than that by dragging
	constexpr int64_t MAXIMUM_SLIDER_STEPS = 2000;

	//// Public API

	/**
	 * The lines a page shows, top to bottom. Notes are wrapped by the wrapper given. A row that
	 * needs a newer SC4 Options API is one LabelOnly line, whatever its kind (4.6).
	 */
	std::vector<DisplayLine> BuildDisplayLines(ModPage const& page, NoteWrapper& wrapper);

	/** Whether a choice is drawn as radio buttons, after its style and its number of options. */
	bool IsShownAsRadioButtons(PageSetting const& setting);

	/**
	 * Whether a number is drawn with a slider, after its style, its number of steps and the
	 * room its field leaves the slider.
	 */
	bool IsShownWithSlider(PageSetting const& setting);

	/** How wide a number's field is drawn, from the longest value it can hold. */
	int32_t NumberFieldWidth(PageSetting const& setting);

	/** How many steps a number has from its minimum to its maximum. */
	int64_t CountSteps(PageSetting const& setting);

	/**
	 * Reads a number as the setting writes it, into a whole number scaled by its decimal
	 * places. False for text that is not a plain decimal number, or has more decimal places.
	 */
	bool ParseScaledNumber(std::string const& text, uint32_t decimals, int64_t& outValue);

	/**
	 * Reads a number a player typed, more forgiving than a file: spaces around it are left
	 * out, and decimal places past the setting's are rounded, half away from zero. False for
	 * text that is no number.
	 */
	bool ParseTypedNumber(std::string const& text, uint32_t decimals, int64_t& outValue);

	/** Writes a scaled number with exactly its decimal places, as the ini gets it. */
	std::string FormatScaledNumber(int64_t value, uint32_t decimals);

	/**
	 * Whether two values of a setting mean the same, as the setting's mod reads them, by its
	 * row's rules (IsSameSettingValue): words without case unless MatchCase, numbers by value
	 * and flags as sets, so a spelling the window did not change never counts as a change.
	 */
	bool IsSameValue(PageSetting const& setting, std::string const& first, std::string const& second);

	/** Whether a checkbox's value reads as on, by its row's words (IsCheckboxValueOn). */
	bool IsCheckboxOn(PageSetting const& setting);

	/** Whether a set of flags holds a name, compared as the row compares names. */
	bool HasFlag(PageSetting const& setting, std::string const& name);

	/**
	 * The setting's value with one flag added or removed, spelled as the row writes it: the
	 * names in declaration order, joined by its separator. Names the file holds without a
	 * checkbox ("KickOut|") stay.
	 */
	std::string ToggleFlag(PageSetting const& setting, std::string const& name);

	/**
	 * How the list shows a mod (docs/mod-options.md 7.3): the words after its name, then grey
	 * for a mod not running or off at the next start, and red for one whose page has a
	 * problem, a failed save or a needed mod switched off. Red wins over grey.
	 */
	ListMark ChooseListMark(ListMarkFacts const& facts);

	/**
	 * Whether a page has a setting that stores a value; headings and notes store none. The
	 * window no longer greys Default Settings by this alone: its own check also needs a row
	 * that takes a change (IsSettingEditable), which a read-only page lacks.
	 */
	bool HasStoringSettings(ModPage const& page);

	/** "1 change" or "3 changes", for the window's sentences and the log. */
	std::string DescribeChangeCount(size_t count);

	/**
	 * The page notice among a page's host notes: the most serious one, the first of its
	 * severity winning, or null when every note is plain.
	 */
	HostNote const* FindPageNotice(std::vector<HostNote> const& notes);

	/**
	 * Shares a note's text between the page notice's one line and the note below it (7.5): as
	 * many whole sentences as fit go in the notice, the rest staying below, so no sentence shows
	 * twice. A first sentence too long for the line is cut at the last word that fits, the
	 * notice ending in "..." and the note going on after "...", with a comma, semicolon or colon
	 * left before the cut dropped.
	 */
	NoticeSplit SplitPageNotice(std::string const& note, NoticeRuler& ruler);

	/**
	 * A page's lines with one note's lines given way to a text wrapped as a note is, in the
	 * same place, or to nothing when the text is empty. Other lines stay as they are.
	 */
	std::vector<DisplayLine> ReplaceNoteLines(std::vector<DisplayLine> const& lines, size_t noteIndex, std::string const& text, NoteWrapper& wrapper);

	/**
	 * SC4 Options API's own page (docs/mod-options.md 6.3 and 8): its version and folders, then,
	 * for a started session, what waits for the game's close and what the start did with what
	 * the last session left, one sentence for one change; without a session, why nothing can be
	 * switched or saved.
	 */
	std::vector<HostNote> BuildOptionsApiNotes(OptionsApiPageFacts const& facts, QueueReport const& report);

	/**
	 * A DLL's page without settings (docs/mod-options.md 6.5 and 7.3): what its checkbox does,
	 * why it cannot be switched, what this start did with it, and what the last Accept said. A
	 * failure the switch's problem already says is not said twice.
	 */
	std::vector<HostNote> BuildDllNotes(DllPageFacts const& facts);

	/**
	 * Why a loader ini refuses a switch, naming the file and what to fix (docs/mod-options.md
	 * 6.5). Empty for no refusal.
	 */
	std::string DescribeSwitchRefusal(SwitchRefusal refusal, std::string_view iniName);

	/** Why a read-only loader ini cannot be switched, and what to change (6.2 rule 1). */
	std::string DescribeReadOnlyIni(std::string_view iniName);

	/**
	 * Why a loader ini that could not be read cannot be switched, in the words a settings page
	 * uses for the same file: "Foo.ini cannot be read (the file is in use, error 32), so the
	 * mod cannot be switched here." The reason is DescribeReadFailureInsideBrackets' words,
	 * which hold no brackets of their own; without one the brackets are left out.
	 */
	std::string DescribeUnreadIni(std::string_view iniName, std::string_view reason);

	/**
	 * Why a write in place failed, as the page says it: "Not saved: <reason>.", then where the
	 * backup is when the old bytes could not be put back either (docs/mod-options.md 7.5).
	 */
	std::string DescribeWriteFailure(IniWriteReport const& report, std::string_view backupPath);

	/** Why a change that needs the queue was refused: "This change cannot be kept: <reason>." (8) */
	std::string DescribeQueueFailure(std::string_view reason);

	/**
	 * What a queued switch does at the game's close: "X.ini is written when the game closes.",
	 * or "created" for a file the item creates.
	 */
	std::string DescribeQueuedWrite(std::string_view iniName, CreationSource source);

	/** Where a write in place went when Windows put it in the VirtualStore (6.3). */
	std::string DescribeVirtualStoreWrite(std::string_view finalPath);

	/** The notice that asks before a needed DLL goes off, which its page repeats once it is off (6.5). */
	std::string DescribeNeededMod(std::string_view name, std::string_view reason);

	/**
	 * The notice box's text (docs/mod-options.md 7.5): the first lines given, one to a line,
	 * then "and N more." for the rest.
	 */
	std::string JoinNoticeLines(std::vector<std::string> const& noticeLines, size_t shownCount);
}
