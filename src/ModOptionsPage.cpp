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
#include "IniFiles.h"
#include "ModOptionsLayout.h"
#include "ModSwitches.h"
#include "PendingWrites.h"
#include "QueueStore.h"
#include "version.h"

#include <string.h>

#include <algorithm>
#include <string>
#include <string_view>

namespace optionsapi
{
	//// Constants

	namespace
	{
		// The most digits a number may have, the decimal places it is padded to included, so
		// its scaled value cannot pass 64 bits
		constexpr size_t MAXIMUM_DIGITS = 18;

		// The words after a mod's name in the list, one for each state but running
		// (docs/mod-options.md 7.3). A DLL added since the start says the least, as the list's
		// 162 pixels cut longer words into the name; its page says the whole sentence.
		constexpr char const* OFF_AT_NEXT_START_WORDS = " (off at next start)";
		constexpr char const* ON_AT_NEXT_START_WORDS = " (on at next start)";
		constexpr char const* ADDED_AFTER_START_WORDS = " (new)";
		constexpr char const* OFF_WORDS = " (off)";
		constexpr char const* DID_NOT_LOAD_WORDS = " (did not load)";

		// The marks after those words: edits waiting for Accept, then a save that failed
		constexpr char const* UNSAVED_EDITS_MARK = " *";
		constexpr char const* FAILED_SAVE_MARK = " !";

		// Where the page notice cuts a sentence and where its note goes on from (7.5), the same
		// three points the window shortens any text with
		constexpr std::string_view NOTICE_ELLIPSIS = "...";

		// The host notes of the pages (docs/mod-options.md 6.5 and 7.3). Without a session the
		// reason may be the folders or another copy of SC4 Options API that runs Mod Options
		// already, so the note points to the log, which names it, rather than guess.
		constexpr char const* OPTIONS_API_VERSION_NOTE = "SC4 Options API " OPTIONS_API_VERSION_STRING ".";
		constexpr char const* NO_SESSION_NOTE = "SC4 Options API could not start Mod Options at this start, so nothing can be switched or saved until the next start. SC4OptionsAPI.log says why.";
		constexpr char const* NO_SETTINGS_NOTE = "SC4 Options API knows no settings for this mod. Its checkbox still switches it on or off at the next start.";
		constexpr char const* NO_SETTINGS_WITHOUT_SWITCH_NOTE = "SC4 Options API knows no settings for this mod.";
		constexpr char const* OPTIONS_API_COPY_NOTE = "Another copy of SC4 Options API is installed here. Keep one: two copies change the same settings.";
		constexpr char const* BOTH_FOLDERS_NOTE = "The same DLL is in both Plugins folders. Keep one.";
		constexpr char const* CLEAN_LINE_NOTE = "Switching the mod off here writes a clean line.";
	}

	//// Private Functions

	namespace
	{
		/** Whether two texts are the same, ignoring the case of ASCII letters. */
		bool IsSameIgnoringCase(std::string const& first, std::string const& second)
		{
			return _stricmp(first.c_str(), second.c_str()) == 0;
		}

		/**
		 * Text that ends a sentence: a reason from another module, which may or may not end in
		 * a full stop, gets one.
		 */
		std::string EndSentence(std::string_view text)
		{
			std::string sentence(text);
			if (!sentence.empty() && sentence.back() != '.')
			{
				sentence.push_back('.');
			}

			return sentence;
		}

		/** The text without spaces and tabs at either end. */
		std::string Trim(std::string const& text)
		{
			size_t const first = text.find_first_not_of(" \t");
			if (first == std::string::npos)
			{
				return std::string();
			}

			size_t const last = text.find_last_not_of(" \t");
			return text.substr(first, last - first + 1);
		}

		/**
		 * The names a set of flags holds, as its row's mod splits them: at the row's separator,
		 * each trimmed, empty items left out (docs/mod-options.md 2.3). The views point into
		 * the value, which the caller keeps alive while it uses them.
		 */
		std::vector<std::string_view> SplitFlagNames(std::string_view value, char separator)
		{
			std::vector<std::string_view> names;
			size_t start = 0;
			while (start <= value.size())
			{
				size_t end = value.find(separator, start);
				if (end == std::string_view::npos)
				{
					end = value.size();
				}

				std::string_view const name = TrimSpaces(value.substr(start, end - start));
				if (!name.empty())
				{
					names.push_back(name);
				}

				start = end + 1;
			}

			return names;
		}

		/** Where a mod stands, from whether it runs, what the next start does and what this start did. */
		ListState ChooseListState(ListMarkFacts const& facts)
		{
			// A running mod only needs saying when the next start drops it. One put in a
			// Plugins folder during play that the game's watcher loaded runs like any other.
			if (facts.isRunning)
			{
				return facts.isOnAtNextStart ? ListState::Running : ListState::OffAtNextStart;
			}

			if (!facts.isOnAtNextStart)
			{
				return ListState::Off;
			}

			// On at the next start but not running: new since the start, switched on since the
			// start, or on all along and still not loaded, which its page explains
			if (facts.wasAddedAfterStart)
			{
				return ListState::AddedAfterStart;
			}

			return facts.wasOnAtStart ? ListState::DidNotLoad : ListState::OnAtNextStart;
		}

		/** The words a state puts after a mod's name, or none for a running mod. */
		char const* WordsOf(ListState state)
		{
			switch (state)
			{
			case ListState::OffAtNextStart:
				return OFF_AT_NEXT_START_WORDS;

			case ListState::OnAtNextStart:
				return ON_AT_NEXT_START_WORDS;

			case ListState::AddedAfterStart:
				return ADDED_AFTER_START_WORDS;

			case ListState::Off:
				return OFF_WORDS;

			case ListState::DidNotLoad:
				return DID_NOT_LOAD_WORDS;

			default:
				return "";
			}
		}

		/** Adds a choice's lines: one per option as radio buttons, else one dropdown. */
		void AddChoiceLines(PageSetting const& setting, size_t settingIndex, std::vector<DisplayLine>& lines)
		{
			if (!IsShownAsRadioButtons(setting))
			{
				lines.push_back({ LineKind::Dropdown, settingIndex, 0, std::string() });
				return;
			}

			for (size_t item = 0; item < setting.items.size(); ++item)
			{
				lines.push_back({ LineKind::RadioOption, settingIndex, item, std::string() });
			}
		}
	}

	//// Public API

	std::vector<DisplayLine> BuildDisplayLines(ModPage const& page, NoteWrapper& wrapper)
	{
		std::vector<DisplayLine> lines;
		for (size_t index = 0; index < page.settings.size(); ++index)
		{
			// A row this plugin cannot read in full has none of its kind's fields: a choice has
			// no items and a number no range, so any control drawn for it would show a value
			// that is not there. Its label alone stays, read-only, and its description says why
			// (4.6).
			PageSetting const& setting = page.settings[index];
			if (setting.row.needsNewerPlugin)
			{
				lines.push_back({ LineKind::LabelOnly, index, 0, std::string() });
				continue;
			}

			switch (setting.kind)
			{
			case SettingKind::Heading:
				// A blank line sets each heading off from what is above it, unless it is first
				if (!lines.empty())
				{
					lines.push_back({ LineKind::Blank, index, 0, std::string() });
				}

				lines.push_back({ LineKind::Heading, index, 0, std::string() });
				break;

			case SettingKind::Note:
				for (std::string const& noteLine : wrapper.Wrap(setting.label))
				{
					lines.push_back({ LineKind::NoteLine, index, 0, noteLine });
				}

				break;

			case SettingKind::Checkbox:
				lines.push_back({ LineKind::Checkbox, index, 0, std::string() });
				break;

			case SettingKind::Choice:
				AddChoiceLines(setting, index, lines);
				break;

			case SettingKind::Number:
				if (!setting.items.empty())
				{
					lines.push_back({ LineKind::NamedNumber, index, 0, std::string() });
				}
				else
				{
					lines.push_back({ IsShownWithSlider(setting) ? LineKind::Slider : LineKind::Field, index, 0, std::string() });
				}

				break;

			case SettingKind::Text:
				lines.push_back({ LineKind::Text, index, 0, std::string() });
				break;

			case SettingKind::Flags:
				// A flag with no label is kept when the file holds it, but has no checkbox
				for (size_t item = 0; item < setting.items.size(); ++item)
				{
					if (!setting.items[item].label.empty())
					{
						lines.push_back({ LineKind::FlagName, index, item, std::string() });
					}
				}

				break;
			}
		}

		return lines;
	}

	bool IsShownAsRadioButtons(PageSetting const& setting)
	{
		switch (setting.choiceStyle)
		{
		case ChoiceStyle::RadioButtons:
			return true;

		case ChoiceStyle::Dropdown:
			return false;

		default:
			return setting.items.size() >= 2 && setting.items.size() <= MAXIMUM_RADIO_OPTIONS;
		}
	}

	bool IsShownWithSlider(PageSetting const& setting)
	{
		int64_t const steps = CountSteps(setting);
		if (steps < 1 || steps > MAXIMUM_SLIDER_STEPS || setting.numberStyle == NumberStyle::Field)
		{
			return false;
		}

		// A wide field leaves the slider too little room to drag (docs/mod-options.md 7.4)
		int32_t const sliderWidth = FIELD_RIGHT - NumberFieldWidth(setting) - FIELD_GAP - PAGE_CONTROL_LEFT;
		return sliderWidth >= MINIMUM_SLIDER_WIDTH;
	}

	int32_t NumberFieldWidth(PageSetting const& setting)
	{
		// At most 20 characters a number, so the count fits an int32_t exactly
		size_t const characters = std::max(FormatScaledNumber(setting.minimum, setting.decimals).size(), FormatScaledNumber(setting.maximum, setting.decimals).size());
		return std::max(FIELD_MINIMUM_WIDTH, static_cast<int32_t>(characters) * FIELD_PIXELS_PER_CHARACTER + FIELD_PIXELS_PER_CHARACTER);
	}

	int64_t CountSteps(PageSetting const& setting)
	{
		if (setting.step <= 0 || setting.maximum < setting.minimum)
		{
			return 0;
		}

		return (setting.maximum - setting.minimum) / setting.step;
	}

	bool ParseScaledNumber(std::string const& text, uint32_t decimals, int64_t& outValue)
	{
		// An optional minus, whole digits, then a point and at most the setting's decimal places
		size_t position = 0;
		bool const isNegative = !text.empty() && text[0] == '-';
		if (isNegative)
		{
			++position;
		}

		int64_t value = 0;
		size_t digits = 0;
		while (position < text.size() && text[position] >= '0' && text[position] <= '9')
		{
			value = value * 10 + (text[position] - '0');
			++digits;
			++position;
		}

		uint32_t places = 0;
		if (position < text.size() && text[position] == '.')
		{
			++position;
			while (position < text.size() && text[position] >= '0' && text[position] <= '9')
			{
				if (places == decimals)
				{
					return false;
				}

				value = value * 10 + (text[position] - '0');
				++places;
				++digits;
				++position;
			}
		}

		// The padding below counts towards the limit, or a short number with many places
		// would pass 64 bits
		if (digits == 0 || digits + (decimals - places) > MAXIMUM_DIGITS || position != text.size())
		{
			return false;
		}

		// Fewer places than the setting has count as zeros after them
		for (; places < decimals; ++places)
		{
			value *= 10;
		}

		outValue = isNegative ? -value : value;
		return true;
	}

	bool ParseTypedNumber(std::string const& text, uint32_t decimals, int64_t& outValue)
	{
		std::string const trimmed = Trim(text);

		// Up to the setting's places it is a number as a file writes it; the first place past
		// them decides the rounding, and the rest are left out
		size_t const point = trimmed.find('.');
		std::string kept = trimmed;
		char roundingDigit = '0';
		if (point != std::string::npos && trimmed.size() - point - 1 > decimals)
		{
			kept = trimmed.substr(0, point + 1 + decimals);
			roundingDigit = trimmed[point + 1 + decimals];
			for (size_t index = point + 1 + decimals; index < trimmed.size(); ++index)
			{
				if (trimmed[index] < '0' || trimmed[index] > '9')
				{
					return false;
				}
			}

			// "1." with no places left reads as "1"
			if (kept.back() == '.')
			{
				kept.pop_back();
			}
		}

		int64_t value = 0;
		if (!ParseScaledNumber(kept, decimals, value))
		{
			return false;
		}

		if (roundingDigit >= '5')
		{
			value += (!kept.empty() && kept[0] == '-') ? -1 : 1;
		}

		outValue = value;
		return true;
	}

	std::string FormatScaledNumber(int64_t value, uint32_t decimals)
	{
		// The size of the value without its sign, which holds even the most negative int64_t:
		// one is added back after the negation, which would otherwise overflow
		bool const isNegative = value < 0;
		uint64_t magnitude = isNegative ? static_cast<uint64_t>(-(value + 1)) + 1 : static_cast<uint64_t>(value);

		// The digits from the last, the decimal places first, then at least one whole digit. A
		// digit from 0 to 9 added to '0' is a character, so the casts below are exact.
		std::string reversed;
		for (uint32_t place = 0; place < decimals; ++place)
		{
			reversed.push_back(static_cast<char>('0' + magnitude % 10));
			magnitude /= 10;
		}

		if (decimals > 0)
		{
			reversed.push_back('.');
		}

		do
		{
			reversed.push_back(static_cast<char>('0' + magnitude % 10));
			magnitude /= 10;
		} while (magnitude > 0);

		if (isNegative)
		{
			reversed.push_back('-');
		}

		return std::string(reversed.rbegin(), reversed.rend());
	}

	bool IsSameValue(PageSetting const& setting, std::string const& first, std::string const& second)
	{
		// The row's own rules, which Accept compares and the save checks by too, so the page
		// never counts as a change what the save would not write (6.2 rule 8)
		return IsSameSettingValue(setting.row, first, second);
	}

	bool IsCheckboxOn(PageSetting const& setting)
	{
		// The row's On word and its ReadOn words, under its match, so a file's 1 or on shows
		// ticked as its mod reads it
		return IsCheckboxValueOn(setting.row, setting.value);
	}

	bool HasFlag(PageSetting const& setting, std::string const& name)
	{
		for (std::string_view const held : SplitFlagNames(setting.value, setting.row.separator))
		{
			if (IsSameName(held, name, setting.row.match))
			{
				return true;
			}
		}

		return false;
	}

	std::string ToggleFlag(PageSetting const& setting, std::string const& name)
	{
		bool const wasHeld = HasFlag(setting, name);

		// Every name the row declares that the set keeps, in declaration order, so the written
		// value does not depend on the order the boxes were ticked in. The row's own items,
		// not the display's, which hold the same names for a set: names declared without a
		// checkbox ("KickOut|") are among them and stay when the set holds them.
		DeclaredSetting const& row = setting.row;
		std::string value;
		for (ChoiceItem const& item : row.items)
		{
			bool const isHeld = IsSameName(item.value, name, row.match) ? !wasHeld : HasFlag(setting, item.value);
			if (!isHeld)
			{
				continue;
			}

			if (!value.empty())
			{
				value.push_back(row.separator);
			}

			value.append(item.value);
		}

		// Spelled as the row writes it, which for declared names is the join above already
		return SpellSettingValue(row, value);
	}

	ListMark ChooseListMark(ListMarkFacts const& facts)
	{
		ListMark mark;
		mark.state = ChooseListState(facts);

		// The state's words first, so a shortened name never hides them, then the marks
		mark.suffix = WordsOf(mark.state);
		if (facts.hasUnsavedEdits)
		{
			mark.suffix.append(UNSAVED_EDITS_MARK);
		}

		if (facts.hasFailedSave)
		{
			mark.suffix.append(FAILED_SAVE_MARK);
		}

		// Red wins over grey: a mod that is off and has a problem must not look merely off. A
		// needed mod only becomes a problem once it is off, since the mods needing it may stop
		// working then (docs/mod-options.md 6.5).
		bool const isNeededAndOff = facts.isNeededByOthers && !facts.isOnAtNextStart;
		if (facts.hasPageProblem || facts.hasFailedSave || isNeededAndOff)
		{
			mark.colour = ModMark::Red;
		}
		else if (!facts.isRunning || !facts.isOnAtNextStart)
		{
			mark.colour = ModMark::Grey;
		}

		return mark;
	}

	ListRows::ListRows(size_t entries, size_t firstWithoutSettings) : entryCount(entries)
	{
		// A separator with nothing above it, or nothing below, would divide nothing
		hasSeparator = firstWithoutSettings > 0 && firstWithoutSettings < entryCount;
		separatorRow = hasSeparator ? firstWithoutSettings : 0;
	}

	size_t ListRows::CountRows(void) const
	{
		return entryCount + (hasSeparator ? 1 : 0);
	}

	bool ListRows::IsSeparator(size_t row) const
	{
		return hasSeparator && row == separatorRow;
	}

	bool ListRows::FindEntry(size_t row, size_t& outEntry) const
	{
		if (row >= CountRows() || IsSeparator(row))
		{
			return false;
		}

		// Rows below the separator show the entry one above them
		outEntry = (hasSeparator && row > separatorRow) ? row - 1 : row;
		return true;
	}

	size_t ListRows::RowOfEntry(size_t entry) const
	{
		return (hasSeparator && entry >= separatorRow) ? entry + 1 : entry;
	}

	bool HasStoringSettings(ModPage const& page)
	{
		for (PageSetting const& setting : page.settings)
		{
			if (setting.kind != SettingKind::Heading && setting.kind != SettingKind::Note)
			{
				return true;
			}
		}

		return false;
	}

	std::string DescribeChangeCount(size_t count)
	{
		return std::to_string(count) + ((count == 1) ? " change" : " changes");
	}

	HostNote const* FindPageNotice(std::vector<HostNote> const& notes)
	{
		// Only a more serious note takes over, so the first of a severity stays
		HostNote const* notice = nullptr;
		for (HostNote const& note : notes)
		{
			NoteSeverity const shown = (notice != nullptr) ? notice->severity : NoteSeverity::Plain;
			if (note.severity > shown)
			{
				notice = &note;
			}
		}

		return notice;
	}

	NoticeSplit SplitPageNotice(std::string const& note, NoticeRuler& ruler)
	{
		NoticeSplit split;
		if (ruler.FitsPageNotice(note))
		{
			split.notice = note;
			return split;
		}

		// As many whole sentences as fit. Widths only grow with each sentence, so the first that
		// does not fit ends the search.
		size_t noticeLength = 0;
		for (size_t sentenceEnd = note.find(". "); sentenceEnd != std::string::npos; sentenceEnd = note.find(". ", sentenceEnd + 2))
		{
			if (!ruler.FitsPageNotice(note.substr(0, sentenceEnd + 1)))
			{
				break;
			}

			noticeLength = sentenceEnd + 1;
		}

		if (noticeLength > 0)
		{
			// The rest starts after the space that ended the notice's last sentence
			split.notice = note.substr(0, noticeLength);
			split.rest = note.substr(noticeLength + 1);
			return split;
		}

		// A first sentence too long for the line: the longest run of whole words that fits with
		// "...", without a mark left hanging before it. Shortening that sentence in the notice
		// and keeping the note whole below still showed most of it twice (the read-only note,
		// seen in game, 2026-12-20), so the note goes on from the cut instead.
		size_t cutSpace = std::string::npos;
		for (size_t space = note.find(' '); space != std::string::npos; space = note.find(' ', space + 1))
		{
			std::string words = note.substr(0, space);
			while (!words.empty() && (words.back() == ',' || words.back() == ';' || words.back() == ':' || words.back() == ' '))
			{
				words.pop_back();
			}

			if (words.empty())
			{
				continue;
			}

			std::string candidate = words + std::string(NOTICE_ELLIPSIS);
			if (!ruler.FitsPageNotice(candidate))
			{
				break;
			}

			split.notice = std::move(candidate);
			cutSpace = space;
		}

		// Only a first word too wide for the line leaves the note whole below
		if (cutSpace == std::string::npos)
		{
			split.notice.clear();
			split.isNoteWhole = true;
			return split;
		}

		split.rest = std::string(NOTICE_ELLIPSIS) + note.substr(cutSpace + 1);
		return split;
	}

	std::vector<DisplayLine> ReplaceNoteLines(std::vector<DisplayLine> const& lines, size_t noteIndex, std::string const& text, NoteWrapper& wrapper)
	{
		// The note's first line marks its place, and its other lines go with it
		std::vector<DisplayLine> keptLines;
		bool hasPlacedText = false;
		for (DisplayLine const& line : lines)
		{
			if (line.setting != noteIndex || line.kind != LineKind::NoteLine)
			{
				keptLines.push_back(line);
				continue;
			}

			if (hasPlacedText)
			{
				continue;
			}

			hasPlacedText = true;
			if (text.empty())
			{
				continue;
			}

			for (std::string const& textLine : wrapper.Wrap(text))
			{
				keptLines.push_back({ LineKind::NoteLine, noteIndex, 0, textLine });
			}
		}

		return keptLines;
	}

	std::vector<HostNote> BuildOptionsApiNotes(OptionsApiPageFacts const& facts, QueueReport const& report)
	{
		// The version and the folders it works in, which a bug report needs first
		std::vector<HostNote> notes;
		notes.push_back({ OPTIONS_API_VERSION_NOTE, NoteSeverity::Plain });
		if (facts.hasFolders && facts.isSameFolder)
		{
			notes.push_back({ "Both Plugins folders are " + facts.gameFolder + ".", NoteSeverity::Plain });
		}
		else if (facts.hasFolders)
		{
			notes.push_back({ "The game's Plugins folder: " + facts.gameFolder, NoteSeverity::Plain });
			notes.push_back({ "Your Plugins folder: " + facts.userFolder, NoteSeverity::Plain });
		}

		if (!facts.isSessionStarted)
		{
			notes.push_back({ NO_SESSION_NOTE, NoteSeverity::Error });
			return notes;
		}

		// What waits for the game's close, then what this start did with what the last session
		// left (6.3), with a sentence of its own for one change
		size_t const waiting = facts.waitingChanges;
		if (waiting > 0)
		{
			notes.push_back({ DescribeChangeCount(waiting) + ((waiting == 1) ? " waits" : " wait") + " for the game to close.", NoteSeverity::Information });
		}

		if (report.savedChanges > 0)
		{
			bool const isOne = report.savedChanges == 1;
			notes.push_back({ DescribeChangeCount(report.savedChanges) + " from the last session " + (isOne ? "was" : "were") + " saved at this start. Mods that started before SC4 Options API use " + (isOne ? "it" : "them") + " from the next start.", NoteSeverity::Information });
		}

		if (report.failedChanges > 0)
		{
			bool const isOne = report.failedChanges == 1;
			// While an unfinished save waits for the next start, nothing is written at the close
			// either, so the sentence names the start
			char const* const nextTry = report.isWaitingForRepair ? " tried again at the next start." : " tried again when the game closes.";
			notes.push_back({ DescribeChangeCount(report.failedChanges) + " could not be saved; " + (isOne ? "it is" : "they are") + nextTry, NoteSeverity::Warning });
		}

		// The report names a DLL once per dropped file, without counting its changes, so each
		// DLL gets one sentence without a count, the first spelling of its name kept
		std::vector<std::string> droppedNames;
		for (std::string const& name : report.droppedForMissingDll)
		{
			bool isListed = false;
			for (std::string const& listed : droppedNames)
			{
				isListed = isListed || IsSameIgnoringCase(listed, name);
			}

			if (!isListed)
			{
				droppedNames.push_back(name);
				notes.push_back({ "The changes for " + name + " were dropped: " + name + " is no longer installed.", NoteSeverity::Information });
			}
		}

		for (std::string const& name : report.restoredFiles)
		{
			notes.push_back({ name + " was being saved when the game stopped. SC4 Options API put back the version from before.", NoteSeverity::Warning });
		}

		for (std::string const& name : report.virtualStoreFiles)
		{
			notes.push_back({ name + " was saved for the game only: Windows keeps the change in its VirtualStore, so Notepad and sc4pac see the old file.", NoteSeverity::Information });
		}

		for (std::string const& problem : report.problems)
		{
			notes.push_back({ problem, NoteSeverity::Error });
		}

		return notes;
	}

	std::vector<HostNote> BuildDllNotes(DllPageFacts const& facts)
	{
		// What the checkbox does. Another copy of SC4 Options API has none, as switching it
		// could switch this copy off too, and without a session no checkbox saves anything, so
		// the page says why rather than promise a switch. A mod with settings shows them below
		// these notes, so the page does not say it knows none (7.3).
		std::vector<HostNote> notes;
		if (facts.isOptionsApiCopy)
		{
			notes.push_back({ OPTIONS_API_COPY_NOTE, NoteSeverity::Warning });
		}
		else if (facts.isSessionStarted)
		{
			if (!facts.hasSettings)
			{
				notes.push_back({ NO_SETTINGS_NOTE, NoteSeverity::Plain });
			}
		}
		else
		{
			if (!facts.hasSettings)
			{
				notes.push_back({ NO_SETTINGS_WITHOUT_SWITCH_NOTE, NoteSeverity::Plain });
			}

			notes.push_back({ NO_SESSION_NOTE, NoteSeverity::Error });
		}

		if (facts.isInBothFolders)
		{
			notes.push_back({ BOTH_FOLDERS_NOTE, NoteSeverity::Warning });
		}

		if (!facts.switchProblem.empty() && !facts.isOptionsApiCopy)
		{
			notes.push_back({ facts.switchProblem, NoteSeverity::Error });
		}

		// The clean line is a promise about a switch made here, which needs a checkbox and a session
		if (facts.isOnOnlyByComment && facts.isSessionStarted && !facts.isOptionsApiCopy)
		{
			notes.push_back({ CLEAN_LINE_NOTE, NoteSeverity::Information });
		}

		// The list's words for these two states are short or cut, so the page says them whole.
		// A DLL put in a folder during play that is on and not running mostly failed to load
		// there, as the game's watcher loads an enabled one within moments, so only a switch
		// queued on here promises that it runs; otherwise the next start only tries it.
		if (facts.state == ListState::DidNotLoad)
		{
			notes.push_back({ facts.name + " did not load at this start. SC4OptionsAPI.log lists every DLL the game loaded.", NoteSeverity::Warning });
		}
		else if (facts.state == ListState::AddedAfterStart && facts.isQueuedOn)
		{
			notes.push_back({ facts.name + " was put in a Plugins folder after the game started. It runs from the next start.", NoteSeverity::Information });
		}
		else if (facts.state == ListState::AddedAfterStart)
		{
			notes.push_back({ facts.name + " was put in a Plugins folder after the game started and is not running. The game tries to load it at the next start.", NoteSeverity::Information });
		}

		if (!facts.neededReason.empty() && !facts.isOnAtNextStart)
		{
			notes.push_back({ DescribeNeededMod(facts.name, facts.neededReason), NoteSeverity::Error });
		}

		if (!facts.savedNote.empty())
		{
			notes.push_back({ facts.savedNote, NoteSeverity::Information });
		}

		// A refusal or a read failure at Accept is the same sentence the switch's problem says
		// once the files are read again, which the page already shows
		if (!facts.failure.empty() && facts.failure != facts.switchProblem)
		{
			notes.push_back({ facts.failure, NoteSeverity::Error });
		}

		return notes;
	}

	std::string DescribeSwitchRefusal(SwitchRefusal refusal, std::string_view iniName)
	{
		std::string const name(iniName);
		switch (refusal)
		{
		case SwitchRefusal::Unreadable:
			return name + " is UTF-16 text, holds a NUL byte or is over 1 MiB, so SC4 Options API cannot edit it. Save it as plain text to switch the mod here.";

		case SwitchRefusal::MarkBeforeAdmin:
			return name + " starts with a byte order mark right before [Admin], so the game cannot see that section. Save it without the mark to switch the mod here.";

		case SwitchRefusal::UnusualAdminHeader:
			return name + " has spaces inside the brackets of [Admin] or text after them, which some programs cannot read. Write the line as [Admin] alone to switch the mod here.";

		case SwitchRefusal::DuplicateAdmin:
			return name + " has [Admin] more than once, so programs disagree on which one counts. Keep one to switch the mod here.";

		case SwitchRefusal::DuplicateEnabled:
			return name + " has Enabled more than once under [Admin], so programs disagree on which one counts. Keep one to switch the mod here.";

		case SwitchRefusal::NotReadBack:
			return "SC4 Options API could not switch the mod in " + name + " without changing other lines. Set Enabled under [Admin] to true or false by hand to switch it.";

		default:
			return std::string();
		}
	}

	std::string DescribeReadOnlyIni(std::string_view iniName)
	{
		return std::string(iniName) + " is read-only, so the mod cannot be switched here. Clear its read-only attribute to switch it.";
	}

	std::string DescribeUnreadIni(std::string_view iniName, std::string_view reason)
	{
		// The words a settings page uses for the same file (SettingsPage.cpp), so a mod whose
		// switch and settings share the file never reads two forms of one problem. The reason
		// comes without brackets of its own, as DescribeReadFailureInsideBrackets words it, so
		// none opens inside another; a reason Windows left empty leaves the brackets out, as
		// empty ones would read as a mistake.
		std::string const name(iniName);
		if (reason.empty())
		{
			return name + " cannot be read, so the mod cannot be switched here.";
		}

		return name + " cannot be read (" + std::string(reason) + "), so the mod cannot be switched here.";
	}

	std::string DescribeWriteFailure(IniWriteReport const& report, std::string_view backupPath)
	{
		// The writer gives its reason in words; these cover an outcome it left without one
		std::string reason = report.reason;
		if (reason.empty())
		{
			switch (report.outcome)
			{
			case IniWriteOutcome::ChangedMeanwhile:
				reason = "the file changed meanwhile";
				break;

			case IniWriteOutcome::BackupFailed:
				reason = "the backup could not be made";
				break;

			case IniWriteOutcome::JournalFailed:
				reason = "the journal could not be written";
				break;

			case IniWriteOutcome::UnfinishedWrite:
				reason = "an earlier save is not finished; SC4 Options API repairs it at the next start";
				break;

			case IniWriteOutcome::ReadBackDiffered:
				reason = "the file read back differently";
				break;

			default:
				reason = "the file could not be written";
				break;
			}
		}

		std::string text = "Not saved: " + EndSentence(reason);
		if (!report.areOldBytesBack)
		{
			text.append(" The file may be damaged; its backup is in " + std::string(backupPath) + ".");
		}

		return text;
	}

	std::string DescribeQueueFailure(std::string_view reason)
	{
		return "This change cannot be kept: " + EndSentence(reason);
	}

	std::string DescribeQueuedWrite(std::string_view iniName, CreationSource source)
	{
		char const* const ending = (source == CreationSource::None) ? " is written when the game closes." : " is created when the game closes.";
		return std::string(iniName) + ending;
	}

	std::string DescribeVirtualStoreWrite(std::string_view finalPath)
	{
		return "Saved for the game only. Windows keeps this change in " + std::string(finalPath) + "; Notepad and sc4pac see the old file.";
	}

	std::string DescribeNeededMod(std::string_view name, std::string_view reason)
	{
		return std::string(name) + " is needed by other mods: " + std::string(reason) + " They may stop working while it is off.";
	}

	std::string JoinNoticeLines(std::vector<std::string> const& noticeLines, size_t shownCount)
	{
		// One line each, joined by line breaks, so an empty line still takes its place
		size_t const shown = std::min(shownCount, noticeLines.size());
		std::string text;
		for (size_t index = 0; index < shown; ++index)
		{
			if (index > 0)
			{
				text.push_back('\n');
			}

			text.append(noticeLines[index]);
		}

		// The rest counted on a line of their own, which is the first line when none is shown
		if (shown < noticeLines.size())
		{
			if (shown > 0)
			{
				text.push_back('\n');
			}

			text.append("and " + std::to_string(noticeLines.size() - shown) + " more.");
		}

		return text;
	}
}
