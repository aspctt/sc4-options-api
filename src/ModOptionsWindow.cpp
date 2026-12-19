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

#include "ModOptionsWindow.h"
#include "BuiltInDeclarations.h"
#include "GameDialogs.h"
#include "IniDocument.h"
#include "IniFiles.h"
#include "Logger.h"
#include "ModOptionsLayout.h"
#include "ModOptionsPage.h"
#include "ModOptionsScript.h"
#include "ModOptionsSession.h"
#include "ModSwitches.h"
#include "PendingWrites.h"
#include "PluginDlls.h"
#include "QueueStore.h"
#include "SC4Version.h"
#include "UIScripts.h"
#include "WindowsText.h"

#include <cGZMessage.h>
#include <cIGZApp.h>
#include <cIGZCOM.h>
#include <cIGZFrameWork.h>
#include <cIGZWin.h>
#include <cIGZWinBtn.h>
#include <cIGZWinCombo.h>
#include <cIGZWinGen.h>
#include <cIGZWinMessageFilter.h>
#include <cIGZWinMgr.h>
#include <cIGZWinScrollbar.h>
#include <cIGZWinSlider.h>
#include <cIGZWinSpinner.h>
#include <cIGZWinText.h>
#include <cIGZWinTextEdit.h>
#include <cISC4App.h>
#include <cRZAutoRefCount.h>
#include <cRZBaseString.h>
#include <cRZBaseWinProc.h>
#include <cRZCOMDllDirector.h>

#include <windows.h>

#include <algorithm>
#include <stddef.h>
#include <stdint.h>
#include <stdlib.h>
#include <string>
#include <string_view>
#include <vector>

namespace optionsapi
{
	//// Types

	namespace
	{
		/** Where a pooled control sits: its row and which part of the row it is. */
		struct PoolPlace
		{
			uint32_t row;
			uint32_t part;
		};

		/** What the notice box shows, which decides its buttons and what they do. */
		enum class NoticeKind : uint32_t
		{
			// Hidden
			None,

			// "Turn Off" or "Keep On", for a DLL other mods need (docs/mod-options.md 6.5)
			NeededMod,

			// The switches an Accept could not save, then what the others did; "OK" leaves the
			// window open
			Failures,

			// The switches that wait for the game's close or went to the VirtualStore; "OK"
			// closes the window
			Saved,
		};

		/** What saving one switch at Accept did. */
		enum class SwitchSave : uint32_t
		{
			// Written in place now
			Written,

			// Written in place now, and the opposite switch the queue still held for the same
			// file taken out of the candidate queue, which Accept must then save: left in
			// Pending.ini, the close would write it back over this one
			WrittenOverQueue,

			// Merged into the queue, which Accept saves once every switch is through
			Queued,

			// Not saved; the entry's failure says why
			Failed,
		};

		/**
		 * One entry of the mod list as the window keeps it: the entry the pure page code knows,
		 * and for a DLL what its switch needs (docs/mod-options.md 6.5).
		 */
		struct ListedMod
		{
			ModEntry entry;

			// Whether the entry is a DLL with a switch; SC4 Options API's own entry is not
			bool isDll = false;
			PluginDll dll;

			// The DLL's loader ini and sc4pac's copy of it, as last read: at the opening, or at
			// the last Accept that switched it
			SwitchFacts facts;

			// What the session knows of this start: whether the DLL was put in a Plugins folder
			// since, and whether its loader ini let the game load it then
			bool wasAddedAfterStart = false;
			bool wasOnAtStart = true;

			// Why the loader ini cannot be written, found when reading it, and why the switch
			// cannot be saved, which adds what the editor and the game's rule refuse
			std::string readProblem;
			std::string switchProblem;

			// Whether its page has a problem of its own, which turns its name red
			bool hasPageProblem = false;

			// Whether its checkbox takes clicks: not when its loader ini refuses the switch, nor
			// without a session, unless the box is pending, so it can go back. Another copy of
			// SC4 Options API has no checkbox at all (ModEntry::hasSwitch).
			bool canSwitch = false;

			// Why other mods need it, the end of the notice that asks before it goes off, or
			// empty for a DLL no mod is known to need
			std::string neededReason;

			// Whether its Enabled reads as on to the game only because of text after the value,
			// such as "Enabled=false ; old note", which a switch here writes as a clean line
			bool isOnOnlyByComment = false;

			// What the last Accept of this opening said of its switch: why it failed, or where
			// the change went when that needs saying
			std::string failure;
			std::string savedNote;

			// The page notice: the most serious of its page's notes, or empty
			std::string notice;
		};

		/**
		 * Measures text with a hidden, unwrapped label in the page's body font: notes are
		 * wrapped a word at a time while the line still fits, and names too wide for their
		 * place are shortened with "...". Only the window can measure, since only it reaches
		 * the game's fonts.
		 */
		class cRuler final : public NoteWrapper
		{
		public:
			/** Measures with this label from now on, or with nothing for null. */
			void SetLabel(cIGZWin* label);

			std::vector<std::string> Wrap(std::string const& text) override;

			/** The text, or as much of it as fits the width with "..." after it. */
			std::string Shorten(std::string const& text, int32_t width);

			/**
			 * The text with words after it that must stay, as a list name keeps its state: the
			 * text gives way first, shortened with "...", and only when the words leave it too
			 * little room are both shortened as one.
			 */
			std::string ShortenBefore(std::string const& text, std::string const& kept, int32_t width);

		private:
			/** How wide one line of text is, in pixels. */
			int32_t MeasureWidth(std::string const& text);

			cIGZWin* label = nullptr;
		};

		/**
		 * Catches the mouse wheel over the window, which the game gives to the deepest window
		 * under the pointer and lets go no further: the boxes pass it on to the panel, and the
		 * controls in them ask this filter first (controls-check.md 12).
		 *
		 * There is one, for the whole process, so its reference count only says how many
		 * windows hold it and never frees it.
		 */
		class cWheelFilter final : public cIGZWinMessageFilter
		{
		public:
			bool QueryInterface(uint32_t interfaceId, void** object) override;
			uint32_t AddRef(void) override;
			uint32_t Release(void) override;

			/** Hands the wheel to the window. Defined with the state it reads. */
			bool DoMessage(cIGZWin* window, cGZMessage& message) override;

		private:
			uint32_t referenceCount = 0;
		};

		/**
		 * The window procedure of the Mod Options window, and the window and its mods while it
		 * is open.
		 *
		 * The window shows any number of mods and settings through two pools of rows, filled
		 * again whenever the list or the page scrolls or another mod is chosen
		 * (docs/mod-options.md 7.3 and 7.4). There is only ever one, made on the heap and held
		 * by the plugin, since its base class deletes it when the last reference goes.
		 */
		class cModOptionsWinProc final : public cRZBaseWinProc
		{
		public:
			//// Public API

			/** Builds the window and runs it until it is closed. Does nothing while it is open. */
			void Run(void);

			bool DoWinProcMessage(cIGZWin* window, cGZMessage& message) override;

			/** Scrolls the box under the pointer by one row per notch. True when it took the turn. */
			bool ScrollByWheel(int32_t turn);

			/**
			 * Follows the pointer over a pooled control, which a control's filter hears: over a
			 * page row's control the description shows that row's setting. Each mouse message
			 * type is logged once per kind of control, to learn which ones reach the filters
			 * (docs/mod-options.md 9, step 2).
			 */
			void FollowPointer(cIGZWin* control, uint32_t messageType);

		private:
			//// Private Functions

			/** Finds every pooled control and points its messages at the window. */
			bool TakeControls(void);

			/** Has a control report to the window procedure, and the wheel filter look at it first. */
			cIGZWin* TakeControl(uint32_t controlId);

			/**
			 * Reads the list for an opening: SC4 Options API's own entry, then every DLL in both
			 * Plugins folders as they are now, each with its switch and its page
			 * (docs/mod-options.md 6.5 and 7.3).
			 */
			void LoadMods(void);

			/** A DLL's entry as this opening finds it: its switch, what the start did, its page. */
			ListedMod MakeDllEntry(PluginDll const& dll);

			/** The queue's item for a file, as this opening holds the queue, or null. */
			PendingItem const* FindQueuedItem(std::string const& targetPath) const;

			/** Where the mod shown last sits in the list read for this opening. */
			size_t FindShownMod(void) const;

			/** Fills SC4 Options API's own page: its version, its folders and what the start did. */
			void BuildOptionsApiPage(void);

			/** Flips a DLL's switch, unless other mods need it, in which case the notice asks first. */
			void OnSwitchClicked(size_t modIndex);

			/** Flips a DLL's switch for the next start, and shows its row and page again. */
			void FlipSwitch(size_t modIndex);

			/**
			 * Saves one changed switch at Accept (docs/mod-options.md 6.5): reads the loader ini
			 * and sc4pac's copy again, then writes in place now, adds to the candidate queue, or
			 * fails with the reason on the entry. A write in place also takes any switch the
			 * candidate still holds for that file out of it, so the close cannot undo the write.
			 */
			SwitchSave SaveSwitch(ListedMod& mod, PendingWrites& candidate, TargetFileState& state);

			/**
			 * Shows the notice box over the panel, listing at most four lines, fewer when they
			 * would run past its text area, and "and N more." for the rest. Its buttons follow
			 * the kind. While it shows, every other click and the wheel are ignored.
			 */
			void ShowNotice(NoticeKind kind, std::vector<std::string> const& noticeLines);

			/** Acts on a notice button, or on Escape as the right-hand one, then hides the notice. */
			void AnswerNotice(uint32_t buttonId);

			void HideNotice(void);
			bool IsNoticeShown(void) const;

			/**
			 * Puts a scrollbar or a page row back the way the window has it, after the player
			 * moved it while the notice showed.
			 */
			void PutBack(uint32_t controlId);

			/** Shows the mod list from its first shown row. */
			void ShowList(void);

			/** Shows a mod's page, and its description in the box below. */
			void SelectMod(size_t modIndex);

			/** Shows the page from its first shown line. */
			void ShowPage(void);

			/** Fills one pooled row of the page with its line, or hides it. */
			void ShowPageRow(uint32_t row);

			/** Sets a scrollbar to scroll lineCount lines of which visibleCount show, or hides it. */
			void ShowScrollbar(uint32_t scrollbarId, size_t lineCount, size_t visibleCount, size_t firstLine);

			/** Fills the description box: a setting's when one is given, else the mod's. */
			void ShowDescription(PageSetting const* setting);

			/** Shows "*" on a row whose value changed and waits for the next start. */
			void ShowMarker(uint32_t row, PageSetting const& setting);

			/** How many values differ from what the window opened with, and switches flipped. */
			size_t CountChanges(void) const;

			/** Acts on a button: a list row's switch or name, a setting's box, or the bottom row. */
			void OnClick(uint32_t controlId);

			/** Follows the pointer onto and off a row, for the description. */
			void OnHover(uint32_t controlId, bool isOver);

			/** Takes a slider's or scrollbar's new position. */
			void OnSliderMoved(uint32_t controlId);

			/** Takes a dropdown's new choice. */
			void OnDropdownChanged(uint32_t controlId);

			/** Takes the arrows' new step. */
			void OnArrowsChanged(uint32_t controlId, int32_t stepIndex);

			/** Reads a field's text into its setting, or puts the setting's value back. */
			void CommitField(cIGZWinTextEdit* field);

			/** Answers a key that reached the window. True when it was used. */
			bool OnKey(uint32_t key);

			/** Moves the focus to the window itself, which commits a field being typed in. */
			void FocusWindow(void);

			/** The setting and line behind a pooled page row, or null for an empty row. */
			DisplayLine const* LineOfRow(uint32_t row) const;
			PageSetting* SettingOfRow(uint32_t row);

			/**
			 * Saves every changed switch (docs/mod-options.md 6.5 and 7.5), then saves the queue
			 * once. Failures keep their pending boxes and the window open, listed in the notice;
			 * otherwise the notice says what waits for the game's close, or the window closes.
			 */
			void Accept(void);

			/** Puts the shown page's settings back to their defaults, without saving. */
			void ResetPage(void);

			/** Ends the modal loop, once. Run takes the window down after the loop returns. */
			void Close(void);

			//// State

			/** The open window, held with a reference while it runs, or null. */
			cIGZWin* window = nullptr;

			/** Whether Accept, Cancel or Escape already asked the modal loop to end. */
			bool wasCloseRequested = false;

			/** Whether the window opened before, so it returns to the mod shown last. */
			bool hasOpenedBefore = false;

			/** The setting the description shows, so the pointer moving within a row redraws nothing. */
			PageSetting const* describedSetting = nullptr;

			/** Which mouse message types each kind of page control passed to its filter. */
			uint32_t loggedPointerTypes[static_cast<uint32_t>(PagePart::Count)] = {};

			/** Measures text for notes and shortened names. */
			cRuler ruler;

			/**
			 * Whether the window is setting its own controls. Their setters send the same
			 * messages a player's changes do, which are ignored meanwhile.
			 */
			bool isFilling = false;

			// The pooled controls, found once the window is built. The window owns them, so
			// they are only valid while it is open.
			cIGZWin* listParts[LIST_ROW_COUNT][static_cast<uint32_t>(ListPart::Count)] = {};
			cIGZWin* pageParts[PAGE_ROW_COUNT][static_cast<uint32_t>(PagePart::Count)] = {};
			cIGZWin* listBox = nullptr;
			cIGZWin* pageBox = nullptr;
			cIGZWin* listSelection = nullptr;
			cIGZWin* listSeparator = nullptr;
			cIGZWin* modName = nullptr;
			cIGZWin* facts = nullptr;
			cIGZWin* pageNotice = nullptr;
			cIGZWin* description = nullptr;
			cIGZWin* defaultSettingsButton = nullptr;
			cIGZWin* notice = nullptr;
			cIGZWin* noticeText = nullptr;
			cIGZWin* noticeLeftButton = nullptr;
			cIGZWin* noticeRightButton = nullptr;

			// The mods shown, which mod is chosen and which list row and page line show first
			std::vector<ListedMod> mods;

			// Which entry each list row shows, with the separator between mods with settings
			// and those without (7.3)
			ListRows listRows;
			size_t selectedMod = 0;
			size_t firstListRow = 0;
			std::vector<DisplayLine> lines;
			size_t firstPageLine = 0;

			/**
			 * The mod shown last, by its DLL's path, or empty for SC4 Options API's own page, so
			 * a later opening finds it again wherever the list now has it
			 */
			std::string shownModPath;

			// The Plugins folders this opening listed, and whether they could be found
			PluginFolders folders;
			bool hasFolders = false;

			/**
			 * The queue as this opening shows it: the session's, with edits back to what their
			 * files hold now dropped in memory, then each Accept's switches once they are saved
			 * (docs/mod-options.md 6.3)
			 */
			PendingWrites queue;

			// What the notice box shows, and for a needed DLL, which entry it asks about
			NoticeKind noticeKind = NoticeKind::None;
			size_t noticeMod = 0;
		};
	}

	//// Constants

	namespace
	{
		// The version the window manager's behaviour below was read in
		constexpr uint16_t SUPPORTED_GAME_VERSION = 641;

		// A command message's first value from a button: clicked, and the pointer onto (1) or
		// off (0) it as the third value (controls.md 4)
		constexpr uint32_t BUTTON_CLICKED = 0x287259F6;
		constexpr uint32_t BUTTON_HOVERED = 0x287259F9;

		// A command message's first value from a slider or scrollbar, while dragged and once
		// let go, and from a dropdown whose choice changed (controls.md 1)
		constexpr uint32_t SLIDER_MOVED = 0x887113A3;
		constexpr uint32_t SLIDER_RELEASED = 0x887113A4;
		constexpr uint32_t DROPDOWN_CHANGED = 0xE8711255;

		// Message types of their own: the arrows' new value, with their ID first and the value
		// second, and a field's Enter and lost focus, with the field's interface first
		// (controls.md 1, which corrects gzcom-dll's spinner message)
		constexpr uint32_t ARROWS_CHANGED_TYPE = 0x682876C9;
		constexpr uint32_t FIELD_KEY_TYPE = 0x9B1552D5;
		constexpr uint32_t FIELD_FOCUS_LOST_TYPE = 0x9B1552D9;

		// The keys the window answers itself
		constexpr uint32_t KEY_ENTER = 0x0D;
		constexpr uint32_t KEY_ESCAPE = 0x1B;
		constexpr uint32_t KEY_SPACE = 0x20;

		// The result the window ends its modal loop with, as the stock windows do
		constexpr uint32_t DIALOG_RESULT = 1;

		// The page box's description: its area, to put back after measuring, and the most it
		// may grow to before its text is cut short
		constexpr int32_t DESCRIPTION_LEFT = 10;
		constexpr int32_t DESCRIPTION_TOP = 374;
		constexpr int32_t DESCRIPTION_RIGHT = 500;
		constexpr int32_t DESCRIPTION_BOTTOM = 466;

		// What a shortened text ends with
		constexpr char const* ELLIPSIS = "...";

		// The most bytes a number's field takes, more than any number in range needs
		constexpr uint32_t NUMBER_FIELD_MAXIMUM_LENGTH = 24;

		// What a dropdown offers beside a number's named values, to type a number instead
		constexpr char const* NUMBER_CHOICE_LABEL = "Number";

		// The game sends 300 for one notch of the wheel, which moves one row here
		constexpr int32_t WHEEL_TURN_PER_ROW = 300;

		// The least room a list name keeps before its state's words, about five characters
		// and the ellipsis; past that both are shortened as one
		constexpr int32_t MINIMUM_SHORTENED_TEXT_WIDTH = 40;

		// SC4 Options API's own entry: its name in the list, on its page, and its description
		constexpr char const* OPTIONS_API_ENTRY_NAME = "Options API";
		constexpr char const* OPTIONS_API_PAGE_NAME = "SC4 Options API";
		constexpr char const* OPTIONS_API_DESCRIPTION = "What SC4 Options API found at this start: its folders, and the changes that wait for the game to close.";

		// Why a switch that needs the queue cannot be saved while Pending.ini could not be read
		// at this start: the store keeps that file as it is until the next start reads it
		// again, and refuses every save of the queue meanwhile. The Options API page has the
		// read's own reason.
		constexpr char const* QUEUE_NOT_READ_PROBLEM = "Pending.ini could not be read at this start, so no mod can be switched here until the next start: a change waiting in it could undo the switch. The Options API page says why.";

		// Why a switch could not be merged into the queue: Pending.ini would refuse the item
		// (PendingWrites::Add)
		constexpr char const* QUEUE_FULL_REASON = "Pending.ini cannot hold it";

		// The notice box's buttons: a needed DLL's two answers, and the one of a report
		constexpr char const* TURN_OFF_CAPTION = "Turn Off";
		constexpr char const* KEEP_ON_CAPTION = "Keep On";
		constexpr char const* OK_CAPTION = "OK";

		// The most lines the notice box lists before "and N more." (docs/mod-options.md 7.5)
		constexpr size_t MAXIMUM_NOTICE_LINES = 4;
	}

	//// State

	namespace
	{
		// The toolbar button and the cheat open the window with no way to pass the plugin
		// anything, so the window procedure is held here, once per process like the window it
		// runs. Its base class deletes it when the last reference goes (cRZUnknown), so it is
		// made on the heap, and this reference keeps it alive while windows take and drop theirs.
		cRZAutoRefCount<cModOptionsWinProc> winProc;

		// The filter every pooled control asks first, held for the process
		cWheelFilter wheelFilter;

		bool isInstalled = false;
	}

	//// Private Functions

	namespace
	{
		/** Where a control of the page's pool sits, or false for another control. */
		bool FindPagePlace(uint32_t controlId, PoolPlace& outPlace)
		{
			if (controlId < PAGE_ROW_FIRST_ID || controlId >= PAGE_ROW_FIRST_ID + PAGE_ROW_ID_STRIDE * PAGE_ROW_COUNT)
			{
				return false;
			}

			uint32_t const offset = controlId - PAGE_ROW_FIRST_ID;
			outPlace = { offset / PAGE_ROW_ID_STRIDE, offset % PAGE_ROW_ID_STRIDE };
			return outPlace.part < static_cast<uint32_t>(PagePart::Count);
		}

		/** Where a control of the list's pool sits, or false for another control. */
		bool FindListPlace(uint32_t controlId, PoolPlace& outPlace)
		{
			if (controlId < LIST_ROW_FIRST_ID || controlId >= LIST_ROW_FIRST_ID + LIST_ROW_ID_STRIDE * LIST_ROW_COUNT)
			{
				return false;
			}

			uint32_t const offset = controlId - LIST_ROW_FIRST_ID;
			outPlace = { offset / LIST_ROW_ID_STRIDE, offset % LIST_ROW_ID_STRIDE };
			return outPlace.part < static_cast<uint32_t>(ListPart::Count);
		}

		/** Sets a window's caption from UTF-8 text, as every text in the window is set. */
		void SetText(cIGZWin* control, std::string const& text)
		{
			control->SetCaption(cRZBaseString(text.c_str()));
		}

		/** Ticks or clears a checkbox or radio button, as the Play Options window does. */
		void SetTicked(cIGZWin* control, bool isTicked)
		{
			cRZAutoRefCount<cIGZWinBtn> button;
			if (!control->QueryInterface(GZIID_cIGZWinBtn, button.AsPPVoid()))
			{
				return;
			}

			if (isTicked)
			{
				button->ToggleOn();
			}
			else
			{
				button->ToggleOff();
			}
		}

		/**
		 * A label for a dropdown's list, which reads a leading '#' as a colour code: a doubled
		 * one shows as a single '#' (controls.md 1.2).
		 */
		std::string DropdownText(std::string const& label)
		{
			if (!label.empty() && label[0] == '#')
			{
				return "#" + label;
			}

			return label;
		}

		/** A setting's label as its row shows it, with its unit in brackets. */
		std::string LabelText(PageSetting const& setting)
		{
			return setting.unit.empty() ? setting.label : setting.label + " (" + setting.unit + ")";
		}

		/**
		 * Why a typed text cannot be saved, or nothing when it can. No ini line holds a control
		 * character, and GetPrivateProfileString strips spaces and a pair of quotes at either
		 * end, so the mod would read another value than the one shown (docs/mod-options.md 7.4).
		 */
		std::string RefuseText(std::string const& text)
		{
			for (char const character : text)
			{
				if (static_cast<unsigned char>(character) < 0x20)
				{
					return "The text cannot hold tabs or line breaks.";
				}
			}

			if (!text.empty() && (text.front() == ' ' || text.back() == ' ' || text.front() == '"' || text.back() == '"'))
			{
				return "Spaces and quotes at either end of the text are not kept by the mod, so they cannot be saved.";
			}

			return std::string();
		}

		/** Whether a number's value is one of its named values, rather than a number. */
		bool IsNamedValue(PageSetting const& setting)
		{
			for (ChoiceItem const& item : setting.items)
			{
				if (_stricmp(item.value.c_str(), setting.value.c_str()) == 0)
				{
					return true;
				}
			}

			return false;
		}

		/**
		 * A number's step from its minimum, for the slider and the arrows. A value that is not
		 * a number, such as a named one, counts as the minimum.
		 */
		int64_t StepIndexOf(PageSetting const& setting)
		{
			int64_t value = 0;
			if (setting.step <= 0 || !ParseScaledNumber(setting.value, setting.decimals, value))
			{
				return 0;
			}

			int64_t const clamped = std::min(std::max(value, setting.minimum), setting.maximum);
			return (clamped - setting.minimum) / setting.step;
		}

		/**
		 * A count or index of steps as the game's slider and arrows take it. The format caps
		 * a number at 2147483647 steps (docs/mod-options.md 4.4); clamped here as well, so the
		 * narrowing below is always exact.
		 */
		int32_t ToControlSteps(int64_t steps)
		{
			return static_cast<int32_t>(std::min<int64_t>(std::max<int64_t>(steps, 0), INT32_MAX));
		}

		/** A window's left and top on the screen, from its own and every parent's offsets. */
		void FindScreenPosition(cIGZWin* control, int32_t& outLeft, int32_t& outTop)
		{
			outLeft = 0;
			outTop = 0;
			for (cIGZWin* step = control; step != nullptr; step = step->GetParentWin())
			{
				outLeft += step->GetL();
				outTop += step->GetT();
			}
		}

		/** Whether the pointer is over a window, in the game's own screen coordinates. */
		bool IsPointerOver(cIGZWin* control, POINT const& pointer)
		{
			int32_t left = 0;
			int32_t top = 0;
			FindScreenPosition(control, left, top);
			return pointer.x >= left && pointer.x < left + control->GetW() && pointer.y >= top && pointer.y < top + control->GetH();
		}

		/** The item a queue holds for a file, the paths compared as Windows compares names, or null. */
		PendingItem const* FindItemFor(PendingWrites const& queued, std::string_view targetPath)
		{
			for (PendingItem const& item : queued.GetItems())
			{
				if (IsSamePathText(item.targetPath, targetPath))
				{
					return &item;
				}
			}

			return nullptr;
		}

		/**
		 * The switch a queued item holds, its last [Admin] Enabled edit, which is what the
		 * game's close writes, or null when it holds none or there is no item.
		 */
		PendingEdit const* FindSwitchEdit(PendingItem const* item)
		{
			if (item == nullptr)
			{
				return nullptr;
			}

			PendingEdit const* found = nullptr;
			for (PendingEdit const& edit : item->edits)
			{
				if (IsSwitchEdit(edit))
				{
					found = &edit;
				}
			}

			return found;
		}

		/**
		 * Whether SC4 Options API knows settings for an entry, which puts it above the list's
		 * separator (7.3)
		 */
		bool HasKnownSettings(ListedMod const& mod)
		{
			return HasStoringSettings(mod.entry.page);
		}

		/**
		 * Whether the session's queue refuses to be saved: Pending.ini could not be read at this
		 * start, so the store keeps it untouched until the next start reads it again.
		 */
		bool IsQueueReadOnly(void)
		{
			return IsModOptionsSessionStarted() && GetQueueStore().IsReadOnly();
		}

		/**
		 * Reads a DLL's loader ini and sc4pac's copy of it into the entry's switch facts, as a
		 * switch needs them now (docs/mod-options.md 6.2 rule 9), and notes in readProblem why
		 * the loader ini cannot be written, if it cannot. False when the loader ini is there
		 * but its bytes could not be read, so what it says is unknown.
		 */
		bool ReadSwitchState(ListedMod& mod)
		{
			SwitchFacts& switchFacts = mod.facts;
			switchFacts = SwitchFacts();
			switchFacts.dllPath = mod.dll.path;
			switchFacts.loaderIniPath = mod.dll.loaderIniPath;
			switchFacts.isLoaded = mod.dll.isLoaded;
			mod.readProblem.clear();

			// sc4pac's copy counts as there even when it cannot be read now. The game's close
			// reads it again, and the queue's flush makes a file holding the switch alone when
			// the copy is gone or cannot be used then, for an item that only switches the DLL.
			// Counting it missing now would queue that bare [Admin] file at once, which breaks a
			// mod keeping its settings in the same file (6.5) even when the copy could be read
			// by the close.
			FileRead const pacnew = ReadWholeFile(mod.dll.pacnewIniPath);
			switchFacts.hasPacnew = pacnew.result != FileReadResult::Missing;
			switchFacts.pacnewBytes = pacnew.bytes;
			if (switchFacts.hasPacnew && pacnew.result != FileReadResult::Read)
			{
				LogWarn("Mod Options could not read %s: %s. It is read again when the game closes.", mod.dll.pacnewIniPath.c_str(), DescribeReadFailure(pacnew).c_str());
			}

			std::string_view const iniName = FileNameOf(mod.dll.loaderIniPath);
			FileRead const loaderIni = ReadWholeFile(mod.dll.loaderIniPath);
			switch (loaderIni.result)
			{
			case FileReadResult::Missing:
				return true;

			case FileReadResult::Read:
				switchFacts.hasLoaderIni = true;
				switchFacts.loaderIniBytes = loaderIni.bytes;

				// A read-only file cannot be opened for writing, so the switch would only fail at
				// Accept or at the close (6.2 rule 1)
				if (loaderIni.isReadOnly)
				{
					mod.readProblem = DescribeReadOnlyIni(iniName);
				}

				return true;

			case FileReadResult::TooLarge:
				// The editor refuses it as it would refuse UTF-16, which the same sentence covers
				switchFacts.hasLoaderIni = true;
				mod.readProblem = DescribeSwitchRefusal(SwitchRefusal::Unreadable, iniName);
				return false;

			default:
				switchFacts.hasLoaderIni = true;
				mod.readProblem = DescribeUnreadIni(iniName, DescribeReadFailure(loaderIni));
				return false;
			}
		}

		/**
		 * Works out from the entry's facts whether its switch can be saved, and what its page
		 * says of the file. It reads no file, so a flip calls it again on the facts it has, and
		 * an Accept after reading them afresh.
		 */
		void CheckSwitch(ListedMod& mod)
		{
			// Another copy of SC4 Options API has no checkbox, so nothing about switching it
			// applies; its page says to keep one copy instead
			if (!mod.entry.hasSwitch)
			{
				mod.switchProblem.clear();
				mod.isOnOnlyByComment = false;
				mod.hasPageProblem = false;
				mod.canSwitch = false;
				return;
			}

			// A file that could not be read stands; otherwise the switch the box would make is
			// planned on the bytes, which refuses a loader ini the editor or the game would
			// misread whichever way it goes (6.5). While Pending.ini could not be read, no
			// switch is saved at all, written now or queued: the unread file may hold a switch
			// for the same ini, which the next start would write over the player's choice. It
			// is refused the same way, at the opening rather than at Accept.
			mod.switchProblem = mod.readProblem;
			if (mod.switchProblem.empty())
			{
				SwitchPlan const plan = PlanSwitch(mod.facts, !mod.entry.isOn);
				if (plan.write == SwitchWrite::Refused)
				{
					mod.switchProblem = DescribeSwitchRefusal(plan.refusal, FileNameOf(mod.dll.loaderIniPath));
				}
				else if (IsQueueReadOnly())
				{
					mod.switchProblem = QUEUE_NOT_READ_PROBLEM;
				}
			}

			// "Enabled=false ; note" reads as on to the game, whose value is the whole text, and
			// as off to a reader that cuts comments; a switch here writes the clean word (6.5)
			mod.isOnOnlyByComment = false;
			if (mod.facts.hasLoaderIni && IsEnabledForGame(mod.facts.loaderIniBytes))
			{
				IniDocument document;
				IniRefusal refusal = IniRefusal::None;
				if (document.Load(mod.facts.loaderIniBytes, refusal))
				{
					IniKeyLookup const lookup = document.FindKey(SWITCH_SECTION, SWITCH_KEY, NameMatch::IgnoringCase);
					mod.isOnOnlyByComment = lookup.hasValue && !IsSwitchValueOn(CutComment(lookup.value));
				}
			}

			// A refused box is greyed as the page's greyed rows are, but one left pending by a
			// failed Accept can still go back to how it opened
			mod.hasPageProblem = !mod.switchProblem.empty();
			bool const isPending = mod.entry.isOn != mod.entry.wasOnWhenOpened;
			mod.canSwitch = IsModOptionsSessionStarted() && (mod.switchProblem.empty() || isPending);
		}

		/** What the list needs to know of an entry to mark and colour its name. */
		ListMarkFacts MakeListMarkFacts(ListedMod const& mod)
		{
			ListMarkFacts markFacts;
			markFacts.isRunning = !mod.isDll || mod.dll.isLoaded;
			markFacts.isOnAtNextStart = mod.entry.isOn;
			markFacts.wasAddedAfterStart = mod.wasAddedAfterStart;
			markFacts.wasOnAtStart = mod.wasOnAtStart;
			markFacts.isNeededByOthers = !mod.neededReason.empty();
			markFacts.hasPageProblem = mod.hasPageProblem;
			markFacts.hasFailedSave = !mod.failure.empty();

			for (PageSetting const& setting : mod.entry.page.settings)
			{
				markFacts.hasUnsavedEdits = markFacts.hasUnsavedEdits || !IsSameValue(setting, setting.value, setting.openedValue);
			}

			return markFacts;
		}

		/** A page's host note, as a setting the page wraps into display lines. */
		PageSetting MakeNoteSetting(std::string const& text)
		{
			PageSetting setting;
			setting.kind = SettingKind::Note;
			setting.label = text;
			return setting;
		}

		/**
		 * Puts host notes on an entry's page, in order, and the most serious of them in its
		 * page notice (FindPageNotice). Gives back that severity. Every note stays on the page
		 * in full, as the notice is one line and may be shortened.
		 */
		NoteSeverity SetPageNotes(ListedMod& mod, std::vector<HostNote> const& notes)
		{
			for (HostNote const& note : notes)
			{
				mod.entry.page.settings.push_back(MakeNoteSetting(note.text));
			}

			HostNote const* const notice = FindPageNotice(notes);
			mod.notice = (notice != nullptr) ? notice->text : std::string();
			return (notice != nullptr) ? notice->severity : NoteSeverity::Plain;
		}

		/**
		 * Fills a DLL's page, which has no settings until declarations are read
		 * (docs/mod-options.md 9, step 6): the facts line, and host notes on what its switch
		 * can do and what this start did with it (6.5 and 7.3), as BuildDllNotes words them.
		 * The queue is the one the window shows, which says whether a switch waits for the close.
		 */
		void BuildDllPage(ListedMod& mod, PendingWrites const& queued)
		{
			ModPage& page = mod.entry.page;
			page = ModPage();
			page.name = mod.entry.name;
			page.facts = DescribePluginDll(mod.dll);
			page.description = mod.dll.path;

			// A switch queued on is what makes a DLL put in a folder during play run from the
			// next start; without one, that start only tries it
			PendingEdit const* const queuedSwitch = FindSwitchEdit(FindItemFor(queued, mod.dll.loaderIniPath));

			DllPageFacts pageFacts;
			pageFacts.name = mod.dll.displayName;
			pageFacts.isSessionStarted = IsModOptionsSessionStarted();
			pageFacts.isOptionsApiCopy = mod.dll.isOptionsApiCopy;
			pageFacts.isInBothFolders = mod.dll.isInBothFolders;
			pageFacts.state = ChooseListMark(MakeListMarkFacts(mod)).state;
			pageFacts.switchProblem = mod.switchProblem;
			pageFacts.isOnOnlyByComment = mod.isOnOnlyByComment;
			pageFacts.neededReason = mod.neededReason;
			pageFacts.isOnAtNextStart = mod.entry.isOn;
			pageFacts.isQueuedOn = queuedSwitch != nullptr && IsSwitchValueOn(queuedSwitch->value);
			pageFacts.savedNote = mod.savedNote;
			pageFacts.failure = mod.failure;
			SetPageNotes(mod, BuildDllNotes(pageFacts));
		}

		/** How many edits a queue holds, one per key, as the page counts changes. */
		size_t CountQueuedEdits(PendingWrites const& queued)
		{
			size_t count = 0;
			for (PendingItem const& item : queued.GetItems())
			{
				count += item.edits.size();
			}

			return count;
		}

		/**
		 * What a queued switch does at the game's close, for the notice and the page
		 * (DescribeQueuedWrite). Empty when the queue holds no switch of this direction for the
		 * file, as when switching a mod back on dropped a change still waiting
		 * (docs/mod-options.md 6.3, merging).
		 */
		std::string DescribeQueuedSwitch(ListedMod const& mod, PendingWrites const& queued)
		{
			PendingItem const* const item = FindItemFor(queued, mod.dll.loaderIniPath);
			PendingEdit const* const edit = FindSwitchEdit(item);
			if (edit == nullptr || IsSwitchValueOn(edit->value) != mod.entry.isOn)
			{
				return std::string();
			}

			return DescribeQueuedWrite(FileNameOf(item->targetPath), item->source);
		}

		void cRuler::SetLabel(cIGZWin* newLabel)
		{
			label = newLabel;
		}

		int32_t cRuler::MeasureWidth(std::string const& text)
		{
			// Unwrapped, the label grows to its text (controls.md 4)
			cRZAutoRefCount<cIGZWinText> labelText;
			if (label == nullptr || !label->QueryInterface(GZIID_cIGZWinText, labelText.AsPPVoid()))
			{
				return 0;
			}

			SetText(label, text);
			labelText->FitWindowToText(false, false);
			return label->GetW();
		}

		std::string cRuler::Shorten(std::string const& text, int32_t width)
		{
			if (MeasureWidth(text) <= width)
			{
				return text;
			}

			// A whole character less each time, until the text and the ellipsis fit. A UTF-8
			// character ends in bytes 10xxxxxx after its first, which go with it.
			std::string shortened = text;
			while (!shortened.empty())
			{
				while (!shortened.empty() && (static_cast<unsigned char>(shortened.back()) & 0xC0) == 0x80)
				{
					shortened.pop_back();
				}

				if (!shortened.empty())
				{
					shortened.pop_back();
				}

				std::string const candidate = shortened + ELLIPSIS;
				if (MeasureWidth(candidate) <= width)
				{
					return candidate;
				}
			}

			return ELLIPSIS;
		}

		std::string cRuler::ShortenBefore(std::string const& text, std::string const& kept, int32_t width)
		{
			if (kept.empty())
			{
				return Shorten(text, width);
			}

			std::string const whole = text + kept;
			if (MeasureWidth(whole) <= width)
			{
				return whole;
			}

			// Words too wide to leave the text a few characters, such as " (off at next start) !"
			// after a long name in the list's 162 pixels, are cut with it rather than crowd it out
			int32_t const room = width - MeasureWidth(kept);
			if (room < MINIMUM_SHORTENED_TEXT_WIDTH)
			{
				return Shorten(whole, width);
			}

			return Shorten(text, room) + kept;
		}

		std::vector<std::string> cRuler::Wrap(std::string const& text)
		{
			// Words join the line while it fits, and a word too long for any line gets one of
			// its own rather than being split
			std::vector<std::string> wrapped;
			std::string line;
			size_t start = 0;
			while (start < text.size())
			{
				size_t end = text.find(' ', start);
				if (end == std::string::npos)
				{
					end = text.size();
				}

				std::string const word = text.substr(start, end - start);
				std::string const candidate = line.empty() ? word : line + " " + word;
				if (!line.empty() && MeasureWidth(candidate) > PAGE_HEADING_WIDTH)
				{
					wrapped.push_back(line);
					line = word;
				}
				else
				{
					line = candidate;
				}

				start = end + 1;
			}

			if (!line.empty())
			{
				wrapped.push_back(line);
			}

			return wrapped;
		}

		bool cWheelFilter::QueryInterface(uint32_t interfaceId, void** object)
		{
			if (interfaceId != GZIID_cIGZWinMessageFilter && interfaceId != GZIID_cIGZUnknown)
			{
				*object = nullptr;
				return false;
			}

			*object = static_cast<cIGZWinMessageFilter*>(this);
			AddRef();
			return true;
		}

		uint32_t cWheelFilter::AddRef(void)
		{
			return ++referenceCount;
		}

		uint32_t cWheelFilter::Release(void)
		{
			if (referenceCount > 0)
			{
				--referenceCount;
			}

			return referenceCount;
		}

		bool cWheelFilter::DoMessage(cIGZWin* window, cGZMessage& message)
		{
			// The pointer's other messages are only looked at, and go on as usual
			if (message.dwMessageType >= cIGZWin::tWinProcMessageTypes::MouseDownL && message.dwMessageType <= cIGZWin::tWinProcMessageTypes::MouseMove)
			{
				winProc->FollowPointer(window, message.dwMessageType);
				return false;
			}

			// Every other message goes on as usual. One that comes before each paint would stop
			// the paint if it were taken (controls.md 2.4).
			if (message.dwMessageType != cIGZWin::tWinProcMessageTypes::MouseWheel)
			{
				return false;
			}

			// The turn is the low half of the third value, signed: 300 a notch, positive away
			// from the player (0x99CE61)
			int32_t const turn = static_cast<int16_t>(message.dwData3 & 0xFFFF);
			return winProc->ScrollByWheel(turn);
		}
	}

	//// Public API

	void cModOptionsWinProc::Run(void)
	{
		if (window != nullptr)
		{
			return;
		}

		// Find the app and its windows
		cIGZApp* const gzApplication = RZGetFrameWork()->Application();
		cRZAutoRefCount<cISC4App> sc4Application;
		if (gzApplication == nullptr || !gzApplication->QueryInterface(GZIID_cISC4App, sc4Application.AsPPVoid()))
		{
			LogWarn("The game's app is not up yet, so the Mod Options window was not opened.");
			return;
		}

		cIGZWin* const mainWindow = sc4Application->GetMainWindow();
		cIGZWinMgr* const manager = (mainWindow != nullptr) ? mainWindow->GetWindowManager() : nullptr;
		if (manager == nullptr)
		{
			LogWarn("The game has no window manager yet, so the Mod Options window was not opened.");
			return;
		}

		DWORD const buildStart = GetTickCount();
		window = CreateWindowFromUIScript(MOD_OPTIONS_SCRIPT_INSTANCE, MOD_OPTIONS_ROOT_ID);
		if (window == nullptr)
		{
			return;
		}

		LogDebug("The Mod Options window took %lu ms to build.", static_cast<unsigned long>(GetTickCount() - buildStart));

		wasCloseRequested = false;
		isFilling = false;
		noticeKind = NoticeKind::None;
		ruler.SetLabel(nullptr);

		cRZAutoRefCount<cIGZWinGen> windowGeneric;
		if (window->QueryInterface(GZIID_cIGZWinGen, windowGeneric.AsPPVoid()))
		{
			windowGeneric->SetWinProc(this);
		}

		if (!TakeControls())
		{
			manager->DestroyWindow(window);
			window->Release();
			window = nullptr;
			ruler.SetLabel(nullptr);
			return;
		}

		// Cover the screen with the backdrop and centre the panel on it, as the Play Options
		// window does
		cIGZWin* const parent = window->GetParentWin();
		cIGZWin* const screen = (parent != nullptr) ? parent : mainWindow;
		window->SetSize(screen->GetW(), screen->GetH());

		cIGZWin* const panel = window->GetChildWindowFromID(MOD_OPTIONS_PANEL_ID);
		if (panel != nullptr)
		{
			panel->GZWinMoveTo((window->GetW() - panel->GetW()) / 2, (window->GetH() - panel->GetH()) / 2);
		}

		// Run it modal as the game runs its own dialogs: paused, with the focus, which goes
		// back where it was after. The focus is read before filling the window, which moves it.
		PauseForDialog(true);
		cIGZWin* const previousFocus = manager->GZGetFocus();

		// The mods as they are now, read afresh at each opening (docs/mod-options.md 7.3). The
		// first opening shows SC4 Options API's own page, a later one the mod shown last,
		// scrolled into view.
		LoadMods();
		size_t const shownMod = hasOpenedBefore ? FindShownMod() : 0;
		size_t const shownRow = listRows.RowOfEntry(shownMod);
		firstListRow = (shownRow >= LIST_ROW_COUNT) ? shownRow - LIST_ROW_COUNT + 1 : 0;
		hasOpenedBefore = true;
		describedSetting = nullptr;
		SelectMod(shownMod);
		manager->GZSetFocus(window);

		LogInfo("Opened the Mod Options window.");
		manager->DoModalWin(window);

		// Take the window down whatever ended the loop, outside its own click: the manager puts
		// off destroying a window while it is busy (0x9DC4AC), as the Graphic Options window
		// found
		// Anything else that ended the loop drops the changes, which the log counts
		if (!wasCloseRequested)
		{
			LogWarn("Mod Options closed without Accept or Cancel; %zu changes were dropped.", CountChanges());
		}

		if (manager->IsWindowValid(window))
		{
			manager->DestroyWindow(window);
		}

		LogInfo("Closed the Mod Options window.");

		if (previousFocus != nullptr && manager->IsWindowValid(previousFocus))
		{
			manager->GZSetFocus(previousFocus);
		}

		PauseForDialog(false);
		window->Release();
		window = nullptr;
		ruler.SetLabel(nullptr);
		describedSetting = nullptr;
		noticeKind = NoticeKind::None;
		mods.clear();
		lines.clear();
		queue = PendingWrites();
	}

	bool cModOptionsWinProc::DoWinProcMessage(cIGZWin* /* messageWindow */, cGZMessage& message)
	{
		// Nothing is open to act on once the window is gone, nor once it is closing
		if (window == nullptr || wasCloseRequested)
		{
			return false;
		}

		switch (message.dwMessageType)
		{
		case cIGZWin::tWinProcMessageTypes::Command:
			break;

		case cIGZWin::tWinProcMessageTypes::KeyDown:
			return OnKey(message.dwData1);

		case ARROWS_CHANGED_TYPE:
			if (!isFilling)
			{
				// The value is the step, a signed number carried in an unsigned field
				OnArrowsChanged(message.dwData1, static_cast<int32_t>(message.dwData2));
			}

			return true;

		case FIELD_KEY_TYPE:
		case FIELD_FOCUS_LOST_TYPE:
		{
			// A refill hides the field that has the focus, which loses it there and then: the
			// window is putting the setting's own value back, so nothing is read (controls.md
			// 1.3). Every deliberate commit moves the focus outside a refill.
			if (isFilling)
			{
				return true;
			}

			// The field's interface, passed as a number, which a pointer is in this 32-bit
			// process. Enter commits as losing the focus does; the arrow keys are not asked for.
			cIGZWinTextEdit* const field = reinterpret_cast<cIGZWinTextEdit*>(static_cast<uintptr_t>(message.dwData1));
			if (message.dwMessageType == FIELD_FOCUS_LOST_TYPE || message.dwData2 == KEY_ENTER)
			{
				CommitField(field);
				if (message.dwMessageType == FIELD_KEY_TYPE)
				{
					FocusWindow();
				}
			}

			return true;
		}

		default:
			return false;
		}

		// A command: which control sent it is its second value
		uint32_t const controlId = message.dwData2;
		switch (message.dwData1)
		{
		case BUTTON_CLICKED:
			OnClick(controlId);
			return true;

		case BUTTON_HOVERED:
			OnHover(controlId, message.dwData3 != 0);
			return true;

		case SLIDER_MOVED:
		case SLIDER_RELEASED:
			if (!isFilling)
			{
				OnSliderMoved(controlId);
			}

			return true;

		case DROPDOWN_CHANGED:
			if (!isFilling)
			{
				OnDropdownChanged(controlId);
			}

			return true;

		default:
			return false;
		}
	}

	bool cModOptionsWinProc::ScrollByWheel(int32_t turn)
	{
		if (window == nullptr || turn == 0)
		{
			return false;
		}

		// The notice box over the panel waits for an answer: taken, so nothing beneath scrolls
		if (IsNoticeShown())
		{
			return true;
		}

		// The box under the pointer scrolls, found by where the pointer is rather than which
		// window was asked, since the boxes hand the wheel to the panel. The game keeps the
		// pointer in its own screen's coordinates (cIGZWinMgr slot 0x84, 0x9DB006), which hold
		// in a window or under a wrapper that scales the screen.
		cIGZWinMgr* const manager = window->GetWindowManager();
		POINT pointer = {};
		int32_t pointerX = 0;
		int32_t pointerY = 0;
		if (manager == nullptr || !manager->GetCursorScreenPosition(pointerX, pointerY))
		{
			return false;
		}

		pointer.x = pointerX;
		pointer.y = pointerY;

		int32_t const rows = std::max(1, std::abs(turn) / WHEEL_TURN_PER_ROW);
		int32_t const offset = (turn > 0) ? -rows : rows;

		if (IsPointerOver(listBox, pointer))
		{
			size_t const rowCount = listRows.CountRows();
			size_t const last = (rowCount > LIST_ROW_COUNT) ? rowCount - LIST_ROW_COUNT : 0;
			int64_t const wanted = static_cast<int64_t>(firstListRow) + offset;
			firstListRow = static_cast<size_t>(std::min<int64_t>(std::max<int64_t>(wanted, 0), static_cast<int64_t>(last)));
			ShowList();
			return true;
		}

		if (IsPointerOver(pageBox, pointer))
		{
			size_t const last = (lines.size() > PAGE_ROW_COUNT) ? lines.size() - PAGE_ROW_COUNT : 0;
			int64_t const wanted = static_cast<int64_t>(firstPageLine) + offset;
			size_t const first = static_cast<size_t>(std::min<int64_t>(std::max<int64_t>(wanted, 0), static_cast<int64_t>(last)));
			if (first != firstPageLine)
			{
				FocusWindow();
				firstPageLine = first;
				ShowPage();
			}

			return true;
		}

		return false;
	}

	bool cModOptionsWinProc::TakeControls(void)
	{
		// The panel catches the wheel the boxes hand on
		cIGZWin* const panel = window->GetChildWindowFromID(MOD_OPTIONS_PANEL_ID);
		listBox = window->GetChildWindowFromIDRecursive(MOD_OPTIONS_LIST_BOX_ID);
		pageBox = window->GetChildWindowFromIDRecursive(MOD_OPTIONS_PAGE_BOX_ID);
		listSelection = window->GetChildWindowFromIDRecursive(MOD_OPTIONS_LIST_SELECTION_ID);
		listSeparator = window->GetChildWindowFromIDRecursive(MOD_OPTIONS_LIST_SEPARATOR_ID);
		modName = window->GetChildWindowFromIDRecursive(MOD_OPTIONS_MOD_NAME_ID);
		facts = window->GetChildWindowFromIDRecursive(MOD_OPTIONS_FACTS_ID);
		pageNotice = window->GetChildWindowFromIDRecursive(MOD_OPTIONS_PAGE_NOTICE_ID);
		description = window->GetChildWindowFromIDRecursive(MOD_OPTIONS_DESCRIPTION_ID);
		notice = window->GetChildWindowFromIDRecursive(MOD_OPTIONS_NOTICE_ID);
		noticeText = window->GetChildWindowFromIDRecursive(MOD_OPTIONS_NOTICE_TEXT_ID);
		cIGZWin* const rulerLabel = window->GetChildWindowFromIDRecursive(MOD_OPTIONS_RULER_ID);
		if (panel == nullptr || listBox == nullptr || pageBox == nullptr || listSelection == nullptr || listSeparator == nullptr || modName == nullptr || facts == nullptr || pageNotice == nullptr || description == nullptr || notice == nullptr || noticeText == nullptr || rulerLabel == nullptr)
		{
			LogWarn("The Mod Options window is missing one of its fixed controls, so it was not opened.");
			return false;
		}

		ruler.SetLabel(rulerLabel);
		panel->AddMessageFilter(&wheelFilter);

		// Default Settings is greyed on a page without settings, and the notice's buttons
		// get their captions when it shows
		defaultSettingsButton = TakeControl(MOD_OPTIONS_DEFAULT_SETTINGS_ID);
		noticeLeftButton = TakeControl(MOD_OPTIONS_NOTICE_LEFT_BUTTON_ID);
		noticeRightButton = TakeControl(MOD_OPTIONS_NOTICE_RIGHT_BUTTON_ID);
		bool isComplete = TakeControl(MOD_OPTIONS_ACCEPT_ID) != nullptr && TakeControl(MOD_OPTIONS_CANCEL_ID) != nullptr && defaultSettingsButton != nullptr;
		isComplete = noticeLeftButton != nullptr && noticeRightButton != nullptr && isComplete;
		isComplete = TakeControl(MOD_OPTIONS_LIST_SCROLLBAR_ID) != nullptr && isComplete;
		isComplete = TakeControl(MOD_OPTIONS_PAGE_SCROLLBAR_ID) != nullptr && isComplete;

		for (uint32_t row = 0; row < LIST_ROW_COUNT; ++row)
		{
			for (uint32_t part = 0; part < static_cast<uint32_t>(ListPart::Count); ++part)
			{
				listParts[row][part] = TakeControl(ListPartId(row, static_cast<ListPart>(part)));
				isComplete = listParts[row][part] != nullptr && isComplete;
			}
		}

		for (uint32_t row = 0; row < PAGE_ROW_COUNT; ++row)
		{
			for (uint32_t part = 0; part < static_cast<uint32_t>(PagePart::Count); ++part)
			{
				pageParts[row][part] = TakeControl(PagePartId(row, static_cast<PagePart>(part)));
				isComplete = pageParts[row][part] != nullptr && isComplete;
			}

			// The fields tell the window when Enter is pressed in them and when they lose the
			// focus, which is when typed text counts (controls.md 1.3). Two flags combined
			// make an int, cast back to the enum, whose fixed type holds any combination;
			// SetFlag sets every bit it is given (0x9BC81C).
			cRZAutoRefCount<cIGZWinTextEdit> field;
			cIGZWin* const fieldWindow = pageParts[row][static_cast<uint32_t>(PagePart::Field)];
			if (fieldWindow != nullptr && fieldWindow->QueryInterface(GZIID_cIGZWinTextEdit, field.AsPPVoid()))
			{
				field->SetFlag(static_cast<cIGZWinTextEdit::TextEditFlags>(cIGZWinTextEdit::TextEditFlag_NotifyOnReturn | cIGZWinTextEdit::TextEditFlag_NotifyOnFocusLost));
			}
		}

		if (!isComplete)
		{
			LogWarn("The Mod Options window is missing some of its controls, so it was not opened.");
		}

		return isComplete;
	}

	cIGZWin* cModOptionsWinProc::TakeControl(uint32_t controlId)
	{
		// A control reports to its notification target, which is not the root by default: a
		// control left alone tells its box, which has no window procedure, and the click is lost
		cIGZWin* const control = window->GetChildWindowFromIDRecursive(controlId);
		if (control == nullptr)
		{
			LogWarn("The Mod Options window has no control 0x%08X.", controlId);
			return nullptr;
		}

		control->SetNotificationTarget(window);
		control->AddMessageFilter(&wheelFilter);
		return control;
	}

	void cModOptionsWinProc::ShowList(void)
	{
		isFilling = true;
		listSeparator->HideWindow();
		for (uint32_t row = 0; row < LIST_ROW_COUNT; ++row)
		{
			cIGZWin* const* const parts = listParts[row];
			for (uint32_t part = 0; part < static_cast<uint32_t>(ListPart::Count); ++part)
			{
				parts[part]->HideWindow();
			}

			// The separator's row shows only the line, moved to it; a row past the end shows
			// nothing
			size_t const listRow = firstListRow + row;
			if (listRows.IsSeparator(listRow))
			{
				listSeparator->GZWinMoveTo(listSeparator->GetL(), ListRowTop(row) + LIST_ROW_HEIGHT / 2);
				listSeparator->ShowWindow();
				continue;
			}

			size_t modIndex = 0;
			if (!listRows.FindEntry(listRow, modIndex))
			{
				continue;
			}

			// The name in the colour its state asks for, red for a problem winning over grey,
			// with its state in words after it, which a long name gives way to (7.3)
			ListedMod const& mod = mods[modIndex];
			ListMark const mark = ChooseListMark(MakeListMarkFacts(mod));
			ListPart namePart = ListPart::Name;
			if (mark.colour == ModMark::Red)
			{
				namePart = ListPart::RedName;
			}
			else if (mark.colour == ModMark::Grey)
			{
				namePart = ListPart::GreyName;
			}

			cIGZWin* const name = parts[static_cast<uint32_t>(namePart)];
			SetText(name, ruler.ShortenBefore(mod.entry.name, mark.suffix, LIST_NAME_WIDTH));
			name->ShowWindow();
			parts[static_cast<uint32_t>(ListPart::HitZone)]->ShowWindow();

			// A box the switch cannot be saved from is greyed, as the page's greyed rows are;
			// the pooled row may have been greyed for another mod, so it is always set
			if (mod.entry.hasSwitch)
			{
				cIGZWin* const checkbox = parts[static_cast<uint32_t>(ListPart::Checkbox)];
				SetTicked(checkbox, mod.entry.isOn);
				checkbox->SetFlag(cIGZWin::WinFlag_Enabled, mod.canSwitch);
				checkbox->ShowWindow();
			}
		}

		// The selection bar sits under the chosen mod's row while it is in view
		size_t const selectedRow = listRows.RowOfEntry(selectedMod);
		if (selectedRow >= firstListRow && selectedRow < firstListRow + LIST_ROW_COUNT)
		{
			// The row is within the pool of LIST_ROW_COUNT rows, so it fits a uint32_t
			listSelection->GZWinMoveTo(listSelection->GetL(), ListRowTop(static_cast<uint32_t>(selectedRow - firstListRow)));
			listSelection->ShowWindow();
		}
		else
		{
			listSelection->HideWindow();
		}

		ShowScrollbar(MOD_OPTIONS_LIST_SCROLLBAR_ID, listRows.CountRows(), LIST_ROW_COUNT, firstListRow);
		isFilling = false;
	}

	void cModOptionsWinProc::SelectMod(size_t modIndex)
	{
		if (modIndex >= mods.size())
		{
			return;
		}

		// A field being typed in counts before the page goes
		FocusWindow();

		selectedMod = modIndex;
		firstPageLine = 0;
		shownModPath = mods[modIndex].isDll ? mods[modIndex].dll.path : std::string();

		// The page notice holds the most serious of the page's notes, on one line
		// (docs/mod-options.md 7.5); every note stays below it in full
		ModPage const& page = mods[modIndex].entry.page;
		SetText(modName, ruler.Shorten(page.name, MOD_NAME_WIDTH));
		SetText(facts, ruler.Shorten(page.facts, FACTS_WIDTH));
		SetText(pageNotice, ruler.Shorten(mods[modIndex].notice, PAGE_NOTICE_WIDTH));

		// Default Settings has nothing to put back on a page without settings
		defaultSettingsButton->SetFlag(cIGZWin::WinFlag_Enabled, HasStoringSettings(page));

		lines = BuildDisplayLines(page, ruler);

		ShowList();
		ShowPage();
		ShowDescription(nullptr);
	}

	void cModOptionsWinProc::ShowPage(void)
	{
		isFilling = true;
		for (uint32_t row = 0; row < PAGE_ROW_COUNT; ++row)
		{
			ShowPageRow(row);
		}

		ShowScrollbar(MOD_OPTIONS_PAGE_SCROLLBAR_ID, lines.size(), PAGE_ROW_COUNT, firstPageLine);
		isFilling = false;
	}

	void cModOptionsWinProc::ShowPageRow(uint32_t row)
	{
		bool const wasFilling = isFilling;
		isFilling = true;

		cIGZWin* const* const parts = pageParts[row];
		for (uint32_t part = 0; part < static_cast<uint32_t>(PagePart::Count); ++part)
		{
			parts[part]->HideWindow();
		}

		DisplayLine const* const line = LineOfRow(row);
		if (line == nullptr || line->kind == LineKind::Blank)
		{
			isFilling = wasFilling;
			return;
		}

		PageSetting const& setting = mods[selectedMod].entry.page.settings[line->setting];
		int32_t const top = PageRowTop(row);
		cIGZWin* const label = parts[static_cast<uint32_t>(PagePart::Label)];
		cIGZWin* const sideText = parts[static_cast<uint32_t>(PagePart::SideText)];
		cIGZWin* const checkbox = parts[static_cast<uint32_t>(PagePart::Checkbox)];
		cIGZWin* const radio = parts[static_cast<uint32_t>(PagePart::Radio)];
		cIGZWin* const dropdown = parts[static_cast<uint32_t>(PagePart::Dropdown)];
		cIGZWin* const slider = parts[static_cast<uint32_t>(PagePart::Slider)];
		cIGZWin* const field = parts[static_cast<uint32_t>(PagePart::Field)];
		cIGZWin* const arrows = parts[static_cast<uint32_t>(PagePart::Arrows)];

		// Headings and note lines have no control and no description of their own
		if (line->kind == LineKind::Heading)
		{
			cIGZWin* const heading = parts[static_cast<uint32_t>(PagePart::Heading)];
			SetText(heading, ruler.Shorten(setting.label, PAGE_HEADING_WIDTH));
			heading->ShowWindow();
			isFilling = wasFilling;
			return;
		}

		if (line->kind == LineKind::NoteLine)
		{
			label->SetArea(PAGE_LABEL_LEFT, top + 3, PAGE_CONTROL_RIGHT, top + 21);
			SetText(label, line->text);
			label->ShowWindow();
			isFilling = wasFilling;
			return;
		}

		// A setting's label shows on its first line only, indented under its heading, with the
		// zone over it that fills the description. Radio buttons and flags take a line each.
		size_t const lineIndex = firstPageLine + row;
		bool const isFirstItem = lineIndex == 0 || lines[lineIndex - 1].setting != line->setting;
		label->SetArea(PAGE_LABEL_LEFT + PAGE_INDENT_STEP * static_cast<int32_t>(setting.indent), top + 3, PAGE_CONTROL_LEFT - 4, top + 21);
		if (isFirstItem)
		{
			int32_t const labelWidth = PAGE_LABEL_WIDTH - PAGE_INDENT_STEP * static_cast<int32_t>(setting.indent);
			SetText(label, ruler.Shorten(LabelText(setting), labelWidth));
			label->ShowWindow();
		}

		parts[static_cast<uint32_t>(PagePart::HoverZone)]->ShowWindow();
		ShowMarker(row, setting);

		switch (line->kind)
		{
		case LineKind::Checkbox:
			SetTicked(checkbox, IsCheckboxOn(setting));
			checkbox->ShowWindow();
			break;

		case LineKind::RadioOption:
		{
			ChoiceItem const& item = setting.items[line->item];
			SetTicked(radio, _stricmp(item.value.c_str(), setting.value.c_str()) == 0);
			radio->ShowWindow();
			SetText(sideText, ruler.Shorten(item.label, PAGE_SIDE_TEXT_WIDTH));
			sideText->ShowWindow();
			break;
		}

		case LineKind::FlagName:
		{
			ChoiceItem const& item = setting.items[line->item];
			SetTicked(checkbox, HasFlag(setting, item.value));
			checkbox->ShowWindow();
			SetText(sideText, ruler.Shorten(item.label, PAGE_SIDE_TEXT_WIDTH));
			sideText->ShowWindow();
			break;
		}

		case LineKind::Dropdown:
		case LineKind::NamedNumber:
		{
			// A named number's dropdown leaves room for its field and arrows, and offers
			// "Number" after the names
			int32_t const fieldWidth = NumberFieldWidth(setting);
			bool const isNamedNumber = line->kind == LineKind::NamedNumber;
			dropdown->SetArea(PAGE_CONTROL_LEFT, top + 2, isNamedNumber ? FIELD_RIGHT - fieldWidth - FIELD_GAP : PAGE_CONTROL_RIGHT, top + 22);

			cRZAutoRefCount<cIGZWinCombo> combo;
			if (dropdown->QueryInterface(GZIID_cIGZWinCombo, combo.AsPPVoid()))
			{
				combo->RemoveAllStrings();
				int32_t chosen = -1;
				for (size_t index = 0; index < setting.items.size(); ++index)
				{
					combo->InsertString(cRZBaseString(DropdownText(setting.items[index].label).c_str()), static_cast<int32_t>(index));
					if (_stricmp(setting.items[index].value.c_str(), setting.value.c_str()) == 0)
					{
						chosen = static_cast<int32_t>(index);
					}
				}

				if (isNamedNumber)
				{
					combo->InsertString(cRZBaseString(NUMBER_CHOICE_LABEL), static_cast<int32_t>(setting.items.size()));
					if (chosen < 0)
					{
						chosen = static_cast<int32_t>(setting.items.size());
					}
				}

				combo->SetSelection(chosen, false);
			}

			dropdown->ShowWindow();
			if (!isNamedNumber)
			{
				break;
			}

			// The field and arrows only count while "Number" is chosen
			bool const isNumber = !IsNamedValue(setting);
			field->SetArea(FIELD_RIGHT - fieldWidth, top + 2, FIELD_RIGHT, top + 21);
			arrows->SetArea(ARROWS_LEFT, top + 3, ARROWS_RIGHT, top + 21);
			field->SetFlag(cIGZWin::WinFlag_Enabled, isNumber);
			arrows->SetFlag(cIGZWin::WinFlag_Enabled, isNumber);
		}
			[[fallthrough]];

		case LineKind::Slider:
		case LineKind::Field:
		{
			int32_t const fieldWidth = NumberFieldWidth(setting);
			int64_t const stepIndex = StepIndexOf(setting);
			int64_t const steps = CountSteps(setting);

			if (line->kind == LineKind::Slider)
			{
				// The range first, then the value twice: a slider keeps its thumb's place when
				// its range changes, and ignores a value it already reads (controls.md 1.5)
				slider->SetArea(PAGE_CONTROL_LEFT, top + 3, FIELD_RIGHT - fieldWidth - FIELD_GAP, top + 21);
				cRZAutoRefCount<cIGZWinSlider> sliderControl;
				if (slider->QueryInterface(GZIID_cIGZWinSlider, sliderControl.AsPPVoid()))
				{
					sliderControl->SetMinimumValue(0);
					sliderControl->SetMaximumValue(ToControlSteps(steps));
					sliderControl->SetValue((stepIndex == 0) ? 1 : 0);
					sliderControl->SetValue(ToControlSteps(stepIndex));
				}

				slider->ShowWindow();
				field->SetArea(FIELD_RIGHT - fieldWidth, top + 2, FIELD_RIGHT, top + 21);
				arrows->SetArea(ARROWS_LEFT, top + 3, ARROWS_RIGHT, top + 21);
			}
			else if (line->kind == LineKind::Field)
			{
				field->SetArea(PAGE_CONTROL_LEFT, top + 2, PAGE_CONTROL_LEFT + fieldWidth, top + 21);
				arrows->SetArea(PAGE_CONTROL_LEFT + fieldWidth + 3, top + 3, PAGE_CONTROL_LEFT + fieldWidth + 18, top + 21);
			}

			if (line->kind != LineKind::NamedNumber)
			{
				field->SetFlag(cIGZWin::WinFlag_Enabled, true);
				arrows->SetFlag(cIGZWin::WinFlag_Enabled, true);
			}

			cRZAutoRefCount<cIGZWinTextEdit> fieldControl;
			if (field->QueryInterface(GZIID_cIGZWinTextEdit, fieldControl.AsPPVoid()))
			{
				fieldControl->SetMaximumTextToAllow(NUMBER_FIELD_MAXIMUM_LENGTH);
				fieldControl->SetText(cRZBaseString(IsNamedValue(setting) ? "" : setting.value.c_str()), false);
			}

			cRZAutoRefCount<cIGZWinSpinner> arrowsControl;
			if (arrows->QueryInterface(GZIID_cIGZWinSpinner, arrowsControl.AsPPVoid()))
			{
				arrowsControl->SetMinMax(0, ToControlSteps(steps));
				arrowsControl->SetStepSize(1);
				arrowsControl->SetValue(ToControlSteps(stepIndex));
			}

			field->ShowWindow();
			arrows->ShowWindow();
			break;
		}

		case LineKind::Text:
		{
			field->SetArea(PAGE_CONTROL_LEFT, top + 2, PAGE_CONTROL_RIGHT, top + 21);
			field->SetFlag(cIGZWin::WinFlag_Enabled, true);
			// The limit first: text over it would be cut as it is shown, then saved cut
			cRZAutoRefCount<cIGZWinTextEdit> fieldControl;
			if (field->QueryInterface(GZIID_cIGZWinTextEdit, fieldControl.AsPPVoid()))
			{
				fieldControl->SetMaximumTextToAllow(setting.maximumLength);
				fieldControl->SetText(cRZBaseString(setting.value.c_str()), false);
			}

			field->ShowWindow();
			break;
		}

		default:
			break;
		}

		isFilling = wasFilling;
	}

	void cModOptionsWinProc::ShowScrollbar(uint32_t scrollbarId, size_t lineCount, size_t visibleCount, size_t firstLine)
	{
		cIGZWin* const scrollbarWindow = window->GetChildWindowFromIDRecursive(scrollbarId);
		cRZAutoRefCount<cIGZWinScrollbar> scrollbar;
		if (scrollbarWindow == nullptr || !scrollbarWindow->QueryInterface(GZIID_cIGZWinScrollbar, scrollbar.AsPPVoid()))
		{
			return;
		}

		// Nothing to scroll hides it: a range of 0 divides by zero in the scrollbar
		if (lineCount <= visibleCount)
		{
			scrollbarWindow->HideWindow();
			return;
		}

		// The stock grid's recipe: an arrow moves one line, a page click about a page
		// (controls.md 1.7, with controls-check.md 9's page count)
		// Lines and pages are a few hundred at most (400 rows a page, docs/mod-options.md 4.6),
		// so each count fits the scrollbar's 32 bits exactly
		int32_t const hidden = static_cast<int32_t>(lineCount - visibleCount);
		bool const wasFilling = isFilling;
		isFilling = true;
		scrollbar->SetMinMax(0, hidden);
		scrollbar->SetLineAndPageCount(static_cast<uint32_t>(hidden), static_cast<uint32_t>(lineCount / visibleCount + 1));
		scrollbar->SetValue(static_cast<int32_t>(firstLine));
		isFilling = wasFilling;
		scrollbarWindow->ShowWindow();
	}

	void cModOptionsWinProc::ShowDescription(PageSetting const* setting)
	{
		cRZAutoRefCount<cIGZWinText> descriptionText;
		if (!description->QueryInterface(GZIID_cIGZWinText, descriptionText.AsPPVoid()))
		{
			return;
		}

		// When the change takes effect always shows; the description is cut at a word, with
		// an ellipsis, when the box would overflow (docs/mod-options.md 7.5)
		describedSetting = setting;
		std::string status;
		std::string body;
		if (setting == nullptr)
		{
			body = mods[selectedMod].entry.page.description;
		}
		else
		{
			// A change that applies at once needs no word (docs/mod-options.md 2.4). A label
			// shortened in its row leads in full.
			std::string const label = LabelText(*setting);
			int32_t const labelWidth = PAGE_LABEL_WIDTH - PAGE_INDENT_STEP * static_cast<int32_t>(setting->indent);
			if (ruler.Shorten(label, labelWidth) != label)
			{
				status = label;
			}

			if (setting->isNextStart)
			{
				status = status.empty() ? std::string("Takes effect at the next start.") : status + "\nTakes effect at the next start.";
			}

			body = setting->description;
		}

		int32_t const maximumHeight = DESCRIPTION_BOTTOM - DESCRIPTION_TOP;
		std::string shown = status.empty() ? body : (body.empty() ? status : status + "\n" + body);
		for (;;)
		{
			description->SetArea(DESCRIPTION_LEFT, DESCRIPTION_TOP, DESCRIPTION_RIGHT, DESCRIPTION_BOTTOM);
			SetText(description, shown);
			descriptionText->FitWindowToText(false, false);
			if (description->GetH() <= maximumHeight || body.empty())
			{
				break;
			}

			// One word less, and the ellipsis
			size_t const lastSpace = body.find_last_of(' ');
			body = (lastSpace == std::string::npos) ? std::string() : body.substr(0, lastSpace);
			shown = (status.empty() ? std::string() : status + "\n") + body + "...";
		}

		description->SetArea(DESCRIPTION_LEFT, DESCRIPTION_TOP, DESCRIPTION_RIGHT, DESCRIPTION_BOTTOM);
	}

	void cModOptionsWinProc::ShowMarker(uint32_t row, PageSetting const& setting)
	{
		cIGZWin* const marker = pageParts[row][static_cast<uint32_t>(PagePart::Marker)];
		if (setting.isNextStart && !IsSameValue(setting, setting.value, setting.openedValue))
		{
			SetText(marker, "*");
			marker->ShowWindow();
		}
		else
		{
			marker->HideWindow();
		}
	}

	size_t cModOptionsWinProc::CountChanges(void) const
	{
		size_t count = 0;
		for (ListedMod const& mod : mods)
		{
			count += (mod.entry.isOn != mod.entry.wasOnWhenOpened) ? 1 : 0;
			for (PageSetting const& setting : mod.entry.page.settings)
			{
				count += IsSameValue(setting, setting.value, setting.openedValue) ? 0 : 1;
			}
		}

		return count;
	}

	void cModOptionsWinProc::FollowPointer(cIGZWin* control, uint32_t messageType)
	{
		PoolPlace place = {};
		if (window == nullptr || control == nullptr || !FindPagePlace(control->GetID(), place))
		{
			return;
		}

		// Each type once per kind of control, as a bit of its own (types 7 to 13)
		uint32_t const typeBit = 1u << (messageType - cIGZWin::tWinProcMessageTypes::MouseDownL);
		if ((loggedPointerTypes[place.part] & typeBit) == 0)
		{
			loggedPointerTypes[place.part] |= typeBit;
			LogDebug("Mod Options: mouse message type %u reached the filter of page part %u.", messageType, place.part);
		}

		// Moving over a row's control shows its setting; over a heading or note, nothing changes
		if (messageType != cIGZWin::tWinProcMessageTypes::MouseMove)
		{
			return;
		}

		PageSetting const* const setting = SettingOfRow(place.row);
		if (setting != nullptr && setting != describedSetting)
		{
			ShowDescription(setting);
		}
	}

	void cModOptionsWinProc::OnClick(uint32_t controlId)
	{
		// While the notice box shows, only its own buttons count (docs/mod-options.md 7.2)
		if (IsNoticeShown())
		{
			if (controlId == MOD_OPTIONS_NOTICE_LEFT_BUTTON_ID || controlId == MOD_OPTIONS_NOTICE_RIGHT_BUTTON_ID)
			{
				AnswerNotice(controlId);
			}

			return;
		}

		switch (controlId)
		{
		case MOD_OPTIONS_ACCEPT_ID:
			Accept();
			return;

		case MOD_OPTIONS_CANCEL_ID:
			LogInfo("Mod Options cancelled.");
			Close();
			return;

		case MOD_OPTIONS_DEFAULT_SETTINGS_ID:
			ResetPage();
			return;

		default:
			break;
		}

		// The mod list: a switch flips the mod for the next start, a name chooses its page
		PoolPlace place = {};
		if (FindListPlace(controlId, place))
		{
			// The separator's row has no button showing, and a row past the end shows nothing
			size_t modIndex = 0;
			if (!listRows.FindEntry(firstListRow + place.row, modIndex))
			{
				return;
			}

			if (place.part == static_cast<uint32_t>(ListPart::Checkbox))
			{
				FocusWindow();
				OnSwitchClicked(modIndex);
			}
			else if (place.part == static_cast<uint32_t>(ListPart::HitZone) && modIndex != selectedMod)
			{
				SelectMod(modIndex);
			}

			return;
		}

		// A setting's checkbox, radio button or flag. They do not toggle themselves: the
		// setting changes and its row shows it.
		if (!FindPagePlace(controlId, place))
		{
			return;
		}

		DisplayLine const* const line = LineOfRow(place.row);
		PageSetting* const setting = SettingOfRow(place.row);
		if (line == nullptr || setting == nullptr)
		{
			return;
		}

		FocusWindow();
		if (line->kind == LineKind::Checkbox)
		{
			setting->value = IsCheckboxOn(*setting) ? setting->offWord : setting->onWord;
		}
		else if (line->kind == LineKind::RadioOption)
		{
			setting->value = setting->items[line->item].value;
		}
		else if (line->kind == LineKind::FlagName)
		{
			setting->value = ToggleFlag(*setting, setting->items[line->item].value);
		}
		else
		{
			return;
		}

		// A radio button's change shows on every option's row
		ShowPage();
	}

	void cModOptionsWinProc::OnHover(uint32_t controlId, bool isOver)
	{
		PoolPlace place = {};
		if (!FindPagePlace(controlId, place))
		{
			return;
		}

		PageSetting const* const setting = isOver ? SettingOfRow(place.row) : nullptr;
		if (setting != describedSetting)
		{
			ShowDescription(setting);
		}
	}

	void cModOptionsWinProc::OnSliderMoved(uint32_t controlId)
	{
		cIGZWin* const control = window->GetChildWindowFromIDRecursive(controlId);
		if (control == nullptr)
		{
			return;
		}

		// Nothing moves under the notice box: the thumb goes back where the window has it
		if (IsNoticeShown())
		{
			PutBack(controlId);
			return;
		}

		// A scrollbar shows the list or the page from its new first row
		if (controlId == MOD_OPTIONS_LIST_SCROLLBAR_ID || controlId == MOD_OPTIONS_PAGE_SCROLLBAR_ID)
		{
			cRZAutoRefCount<cIGZWinScrollbar> scrollbar;
			if (!control->QueryInterface(GZIID_cIGZWinScrollbar, scrollbar.AsPPVoid()))
			{
				return;
			}

			size_t const first = static_cast<size_t>(std::max(0, scrollbar->GetValue()));
			if (controlId == MOD_OPTIONS_LIST_SCROLLBAR_ID)
			{
				firstListRow = first;
				ShowList();
			}
			else if (first != firstPageLine)
			{
				FocusWindow();
				firstPageLine = first;
				ShowPage();
			}

			return;
		}

		// A setting's slider: the value follows the thumb, and the row shows it in the field
		PoolPlace place = {};
		PageSetting* const setting = FindPagePlace(controlId, place) ? SettingOfRow(place.row) : nullptr;
		cRZAutoRefCount<cIGZWinSlider> slider;
		if (setting == nullptr || !control->QueryInterface(GZIID_cIGZWinSlider, slider.AsPPVoid()))
		{
			return;
		}

		setting->value = FormatScaledNumber(setting->minimum + static_cast<int64_t>(slider->GetValue()) * setting->step, setting->decimals);

		isFilling = true;
		cIGZWin* const field = pageParts[place.row][static_cast<uint32_t>(PagePart::Field)];
		cRZAutoRefCount<cIGZWinTextEdit> fieldControl;
		if (field->QueryInterface(GZIID_cIGZWinTextEdit, fieldControl.AsPPVoid()))
		{
			fieldControl->SetText(cRZBaseString(setting->value.c_str()), false);
		}

		cIGZWin* const arrows = pageParts[place.row][static_cast<uint32_t>(PagePart::Arrows)];
		cRZAutoRefCount<cIGZWinSpinner> arrowsControl;
		if (arrows->QueryInterface(GZIID_cIGZWinSpinner, arrowsControl.AsPPVoid()))
		{
			arrowsControl->SetValue(slider->GetValue());
		}

		ShowMarker(place.row, *setting);
		isFilling = false;
	}

	void cModOptionsWinProc::OnDropdownChanged(uint32_t controlId)
	{
		// Nothing changes under the notice box: the row shows the setting's own value again
		if (IsNoticeShown())
		{
			PutBack(controlId);
			return;
		}

		PoolPlace place = {};
		PageSetting* const setting = FindPagePlace(controlId, place) ? SettingOfRow(place.row) : nullptr;
		cIGZWin* const control = (setting != nullptr) ? pageParts[place.row][static_cast<uint32_t>(PagePart::Dropdown)] : nullptr;
		cRZAutoRefCount<cIGZWinCombo> combo;
		if (control == nullptr || !control->QueryInterface(GZIID_cIGZWinCombo, combo.AsPPVoid()))
		{
			return;
		}

		// A choice's option, a named number's name, or "Number" after the names, which keeps
		// the number the setting had or starts from its minimum
		int32_t const chosen = combo->GetSelection();
		if (chosen >= 0 && static_cast<size_t>(chosen) < setting->items.size())
		{
			setting->value = setting->items[static_cast<size_t>(chosen)].value;
		}
		else if (setting->kind == SettingKind::Number && IsNamedValue(*setting))
		{
			setting->value = FormatScaledNumber(setting->minimum, setting->decimals);
		}

		ShowPageRow(place.row);
	}

	void cModOptionsWinProc::OnArrowsChanged(uint32_t controlId, int32_t stepIndex)
	{
		// Nothing changes under the notice box, and the arrows still give the focus back
		if (IsNoticeShown())
		{
			PutBack(controlId);
			FocusWindow();
			return;
		}

		PoolPlace place = {};
		PageSetting* const setting = FindPagePlace(controlId, place) ? SettingOfRow(place.row) : nullptr;
		if (setting == nullptr || setting->kind != SettingKind::Number)
		{
			return;
		}

		int64_t const index = std::min<int64_t>(std::max<int64_t>(stepIndex, 0), CountSteps(*setting));
		setting->value = FormatScaledNumber(setting->minimum + index * setting->step, setting->decimals);
		ShowPageRow(place.row);

		// The arrows give the focus back, so Enter and Space never reach them
		FocusWindow();
	}

	void cModOptionsWinProc::CommitField(cIGZWinTextEdit* field)
	{
		cIGZWin* const fieldWindow = (field != nullptr) ? field->AsIGZWin() : nullptr;
		PoolPlace place = {};
		PageSetting* const setting = (fieldWindow != nullptr && FindPagePlace(fieldWindow->GetID(), place)) ? SettingOfRow(place.row) : nullptr;
		if (setting == nullptr)
		{
			return;
		}

		// Text typed while the notice box shows does not count: the row shows the setting's
		// own value again
		if (IsNoticeShown())
		{
			ShowPageRow(place.row);
			return;
		}

		cRZBaseString typed;
		field->GetText(typed);
		std::string const text = typed.ToChar();

		// A refused value puts the setting's own back, with the reason where the description goes
		std::string refusal;
		if (setting->kind == SettingKind::Text)
		{
			refusal = RefuseText(text);
			if (refusal.empty())
			{
				setting->value = text;
			}
		}
		else if (setting->kind == SettingKind::Number && !IsNamedValue(*setting))
		{
			// A number out of range is clamped; one with more places than the setting has is
			// rounded (docs/mod-options.md 7.4)
			int64_t value = 0;
			if (ParseTypedNumber(text, setting->decimals, value))
			{
				value = std::min(std::max(value, setting->minimum), setting->maximum);
				setting->value = FormatScaledNumber(value, setting->decimals);
			}
			else
			{
				char const* const kindOfNumber = (setting->decimals == 0) ? "a whole number" : "a number";
				refusal = std::string("Enter ") + kindOfNumber + " from " + FormatScaledNumber(setting->minimum, setting->decimals) + " to " + FormatScaledNumber(setting->maximum, setting->decimals) + ".";
			}
		}

		ShowPageRow(place.row);
		if (!refusal.empty())
		{
			SetText(description, refusal);
			describedSetting = nullptr;
		}
	}

	bool cModOptionsWinProc::OnKey(uint32_t key)
	{
		// Enter and Space reach the window only when nothing else has the focus. Answered
		// here, they never end the dialog or press a button (docs/mod-options.md 7.5).
		if (key == KEY_ENTER || key == KEY_SPACE)
		{
			return true;
		}

		if (key != KEY_ESCAPE)
		{
			return false;
		}

		// While the notice box shows, Escape answers it as its right-hand button, "Keep On" or
		// "OK" (docs/mod-options.md 7.2), and never reaches the default keys, which would end
		// the dialog. A field clicked meanwhile gives up its focus and its text first.
		if (IsNoticeShown())
		{
			FocusWindow();
			AnswerNotice(MOD_OPTIONS_NOTICE_RIGHT_BUTTON_ID);
			return true;
		}

		// Escape in a field leaves the field, its text put back; anywhere else the window's
		// default keys take it, which ends the dialog as Cancel
		cIGZWinMgr* const manager = window->GetWindowManager();
		cIGZWin* const focus = (manager != nullptr) ? manager->GZGetFocus() : nullptr;
		PoolPlace place = {};
		if (focus == nullptr || focus == window || !FindPagePlace(focus->GetID(), place) || place.part != static_cast<uint32_t>(PagePart::Field))
		{
			LogInfo("Mod Options cancelled with Escape.");
			wasCloseRequested = true;
			return false;
		}

		// The refill puts the setting's own value back, and the field it hides loses the focus
		// while the window is filling, so the typed text is never read
		ShowPageRow(place.row);
		FocusWindow();
		return true;
	}

	void cModOptionsWinProc::FocusWindow(void)
	{
		// The field that had the focus sends its lost focus at once, inside this call, so
		// typed text counts before anything changes (controls-check.md, "Missed")
		cIGZWinMgr* const manager = window->GetWindowManager();
		if (manager != nullptr && manager->GZGetFocus() != window)
		{
			manager->GZSetFocus(window);
		}
	}

	DisplayLine const* cModOptionsWinProc::LineOfRow(uint32_t row) const
	{
		size_t const index = firstPageLine + row;
		return (index < lines.size()) ? &lines[index] : nullptr;
	}

	PageSetting* cModOptionsWinProc::SettingOfRow(uint32_t row)
	{
		DisplayLine const* const line = LineOfRow(row);
		if (line == nullptr || line->kind == LineKind::Blank || line->kind == LineKind::Heading || line->kind == LineKind::NoteLine)
		{
			return nullptr;
		}

		return &mods[selectedMod].entry.page.settings[line->setting];
	}

	void cModOptionsWinProc::LoadMods(void)
	{
		mods.clear();

		// The session's queue as this opening shows it: edits back to what their files hold
		// now are dropped, in memory only, so the next Accept that saves the queue saves them
		// gone (docs/mod-options.md 6.3)
		bool const isStarted = IsModOptionsSessionStarted();
		queue = PendingWrites();
		if (isStarted)
		{
			queue = GetQueueStore().GetQueue();
			DiskFileState diskState;
			queue.Prune(diskState);
		}

		// SC4 Options API's own entry first, without a switch
		ListedMod optionsApi;
		optionsApi.entry.name = OPTIONS_API_ENTRY_NAME;
		optionsApi.entry.hasSwitch = false;
		mods.push_back(optionsApi);

		// The session's folders, or, when it could not start, asked for again now, so the list
		// still shows every DLL with its checkbox greyed
		folders = PluginFolders();
		hasFolders = isStarted;
		if (isStarted)
		{
			folders = GetPluginFolders();
		}
		else
		{
			hasFolders = FindPluginFolders(folders);
		}

		// Every DLL as the game's COM lists it now, read afresh so the list sees one added
		// since the last opening (6.5)
		cIGZCOM* const com = RZGetFrameWork()->GetCOMObject();
		if (hasFolders && com != nullptr)
		{
			ComLibraryList const libraries(*com);
			for (PluginDll const& dll : ScanPluginDlls(folders, libraries))
			{
				mods.push_back(MakeDllEntry(dll));
			}
		}
		else
		{
			LogWarn("Mod Options could not list the DLLs: %s.", hasFolders ? "the game's COM is not there" : "the Plugins folders are not known");
		}

		BuildOptionsApiPage();

		// Mods SC4 Options API knows settings for come first, each group by name as the scan
		// ordered it, the separator between them (7.3); Options API, entry 0, stays at the top.
		// The partition's point lies within the vector, so its distance from the start is not
		// negative and fits a size_t.
		std::vector<ListedMod>::iterator const firstWithout = std::stable_partition(mods.begin() + 1, mods.end(), HasKnownSettings);
		listRows = ListRows(mods.size(), static_cast<size_t>(firstWithout - mods.begin()));
		LogInfo("Mod Options lists %zu DLLs; the queue holds %s.", mods.size() - 1, DescribeChangeCount(CountQueuedEdits(queue)).c_str());
	}

	ListedMod cModOptionsWinProc::MakeDllEntry(PluginDll const& dll)
	{
		ListedMod mod;
		mod.isDll = true;
		mod.dll = dll;

		// Named as the scan names it until a declaration gives a name, with its folder when
		// the same file is in both, so the two entries differ (6.5)
		mod.entry.name = dll.displayName;
		if (dll.isInBothFolders)
		{
			mod.entry.name.append((dll.folder == PluginFolder::Game) ? " (game folder)" : " (your folder)");
		}

		// Another copy of SC4 Options API is listed without a switch. Which copy runs Mod Options
		// at a start depends on the order the game loads them, and a copy switched off here
		// could not be switched back from the game, as every copy lists the others without a
		// switch. Its page asks the player to keep one copy instead.
		mod.entry.hasSwitch = !dll.isOptionsApiCopy;

		if (!FindNeededByReason(dll.fileName, mod.neededReason))
		{
			mod.neededReason.clear();
		}

		// A DLL the session did not start with was put in a folder since. Without a session
		// nothing is known of the start, so each counts as it is now.
		bool const isStarted = IsModOptionsSessionStarted();
		StartingPlugin const* const starting = isStarted ? FindStartingPlugin(dll.path) : nullptr;
		mod.wasAddedAfterStart = isStarted && starting == nullptr;

		// The box shows what the next start does: the queue's switch for the loader ini, else
		// the file, else sc4pac's copy a queued creation is made from (6.5). A loader ini that
		// cannot be read says nothing, but a queued switch needs no bytes, as the close writes
		// it whatever the file holds; without one the box shows what the game read at this
		// start, or on for a DLL added since, which only a file saying otherwise would stop.
		PendingItem const* const queuedItem = FindQueuedItem(dll.loaderIniPath);
		PendingEdit const* const queuedSwitch = FindSwitchEdit(queuedItem);
		if (ReadSwitchState(mod))
		{
			mod.entry.isOn = IsOnAtNextStart(mod.facts, queuedItem);
		}
		else if (queuedSwitch != nullptr)
		{
			mod.entry.isOn = IsSwitchValueOn(queuedSwitch->value);
		}
		else
		{
			mod.entry.isOn = (starting != nullptr) ? starting->wasEnabled : true;
		}

		mod.entry.wasOnWhenOpened = mod.entry.isOn;
		mod.wasOnAtStart = (starting != nullptr) ? starting->wasEnabled : mod.entry.isOn;

		CheckSwitch(mod);
		if (!mod.switchProblem.empty())
		{
			LogWarn("Mod Options cannot switch %s: %s", dll.path.c_str(), mod.switchProblem.c_str());
		}

		BuildDllPage(mod, queue);
		return mod;
	}

	PendingItem const* cModOptionsWinProc::FindQueuedItem(std::string const& targetPath) const
	{
		return FindItemFor(queue, targetPath);
	}

	size_t cModOptionsWinProc::FindShownMod(void) const
	{
		if (shownModPath.empty())
		{
			return 0;
		}

		for (size_t index = 0; index < mods.size(); ++index)
		{
			if (mods[index].isDll && IsSamePathText(mods[index].dll.path, shownModPath))
			{
				return index;
			}
		}

		// A DLL gone since: the same place in the list, as before the list was read from disk
		return std::min(selectedMod, mods.size() - 1);
	}

	void cModOptionsWinProc::BuildOptionsApiPage(void)
	{
		ListedMod& mod = mods.front();
		ModPage& page = mod.entry.page;
		page = ModPage();
		page.name = OPTIONS_API_PAGE_NAME;
		page.description = OPTIONS_API_DESCRIPTION;

		// Its folders, what waits for the close and what the start did, as BuildOptionsApiNotes
		// words them; the page is red when any of it is an error
		OptionsApiPageFacts pageFacts;
		pageFacts.isSessionStarted = IsModOptionsSessionStarted();
		pageFacts.hasFolders = hasFolders;
		pageFacts.gameFolder = folders.game;
		pageFacts.userFolder = folders.user;
		pageFacts.isSameFolder = folders.isSameFolder;
		pageFacts.waitingChanges = CountQueuedEdits(queue);
		mod.hasPageProblem = SetPageNotes(mod, BuildOptionsApiNotes(pageFacts, GetStartReport())) == NoteSeverity::Error;
	}

	void cModOptionsWinProc::OnSwitchClicked(size_t modIndex)
	{
		// A greyed box takes no click, so this is only a guard; the row is drawn again in
		// case the game drew it pressed
		ListedMod const& mod = mods[modIndex];
		if (!mod.entry.hasSwitch || !mod.canSwitch)
		{
			ShowList();
			return;
		}

		// Unticking a mod others need asks first; ticking never does (docs/mod-options.md 6.5).
		// The box may have drawn itself unticked on the click, so the list is drawn again
		// first: while the question is open the box shows the mod still on, as it is.
		if (mod.entry.isOn && !mod.neededReason.empty())
		{
			noticeMod = modIndex;
			ShowList();
			ShowNotice(NoticeKind::NeededMod, { DescribeNeededMod(mod.dll.displayName, mod.neededReason) });
			return;
		}

		FlipSwitch(modIndex);
	}

	void cModOptionsWinProc::FlipSwitch(size_t modIndex)
	{
		ListedMod& mod = mods[modIndex];
		mod.entry.isOn = !mod.entry.isOn;

		// Back as it opened, nothing waits and nothing failed. Its page then says what the
		// switch means now, and whether it may be switched back.
		if (mod.entry.isOn == mod.entry.wasOnWhenOpened)
		{
			mod.failure.clear();
		}

		CheckSwitch(mod);
		BuildDllPage(mod, queue);
		if (modIndex == selectedMod)
		{
			SelectMod(modIndex);
		}
		else
		{
			ShowList();
		}
	}

	SwitchSave cModOptionsWinProc::SaveSwitch(ListedMod& mod, PendingWrites& candidate, TargetFileState& state)
	{
		char const* const direction = mod.entry.isOn ? "on" : "off";

		// The files as they are now, not as the window opened them (6.2 rule 9)
		if (!ReadSwitchState(mod) || !mod.readProblem.empty())
		{
			mod.failure = mod.readProblem;
			return SwitchSave::Failed;
		}

		// Nothing is switched while Pending.ini could not be read at this start: a switch it
		// holds for the same ini would be written over this one at the next start
		if (IsQueueReadOnly())
		{
			mod.failure = QUEUE_NOT_READ_PROBLEM;
			return SwitchSave::Failed;
		}

		SwitchPlan const plan = PlanSwitch(mod.facts, mod.entry.isOn);
		switch (plan.write)
		{
		case SwitchWrite::WriteNow:
		{
			// A loaded DLL's loader ini, which the game's loader skips, is written in place now
			IniFileWriter& writer = GetIniFileWriter();
			IniWriteReport const report = writer.WriteInPlace(mod.facts.loaderIniPath, mod.facts.loaderIniBytes, plan.newBytes);
			if (report.outcome != IniWriteOutcome::Written)
			{
				mod.failure = DescribeWriteFailure(report, writer.GetBackupPath(mod.facts.loaderIniPath, BackupKind::Previous));
				return SwitchSave::Failed;
			}

			LogInfo("Mod Options switched %s %s in %s.", mod.dll.path.c_str(), direction, mod.facts.loaderIniPath.c_str());

			// Under Program Files the write lands in the VirtualStore, which the game and every
			// mod read, but Notepad and sc4pac do not (6.3)
			if (report.isInVirtualStore)
			{
				mod.savedNote = DescribeVirtualStoreWrite(report.finalPath);
				LogInfo("Mod Options: the change went to the VirtualStore, %s.", report.finalPath.c_str());
			}

			// A switch the queue still holds for this file, left by an earlier opening before
			// the game's watcher loaded the DLL, or by a start that could not write it, would
			// be written over this one at the close. Merged with the value just written, which
			// the file now holds, it is found held and dropped (6.3, merging); the item's other
			// edits and creation rules stay as queued.
			PendingItem const* const queuedItem = FindItemFor(candidate, mod.facts.loaderIniPath);
			if (FindSwitchEdit(queuedItem) == nullptr)
			{
				return SwitchSave::Written;
			}

			PendingItem written = *queuedItem;
			written.edits = { MakeSwitchEdit(mod.entry.isOn) };
			if (!candidate.Add(written, state))
			{
				mod.failure = DescribeQueueFailure(QUEUE_FULL_REASON);
				return SwitchSave::Failed;
			}

			LogInfo("Mod Options: the switch still waiting for %s was dropped, as the file now holds this one.", mod.facts.loaderIniPath.c_str());
			return SwitchSave::WrittenOverQueue;
		}

		case SwitchWrite::Queue:
			// The queue on disk is saved once every switch is through; merging may leave
			// nothing, as for a mod switched back before the close
			if (!candidate.Add(plan.item, state))
			{
				mod.failure = DescribeQueueFailure(QUEUE_FULL_REASON);
				return SwitchSave::Failed;
			}

			return SwitchSave::Queued;

		default:
			// Refused: the file changed since the opening into one the switch cannot be
			// written to, which the opening would have greyed
			mod.failure = DescribeSwitchRefusal(plan.refusal, FileNameOf(mod.facts.loaderIniPath));
			return SwitchSave::Failed;
		}
	}

	void cModOptionsWinProc::Accept(void)
	{
		FocusWindow();

		// Without a session SC4 Options API can save nothing, and every box was greyed
		if (!IsModOptionsSessionStarted())
		{
			LogInfo("Mod Options accepted; nothing could be saved without a Mod Options session.");
			Close();
			return;
		}

		// Each switch that differs from the opening is written now, queued or refused
		// (docs/mod-options.md 6.5), the queued ones merged into a copy of the queue that is
		// saved once, so a queue that cannot be saved refuses them all together
		PendingWrites candidate = queue;
		DiskFileState diskState;
		std::vector<size_t> changedMods;
		std::vector<size_t> queuedMods;
		std::vector<size_t> mergedMods;
		size_t writtenCount = 0;
		for (size_t index = 0; index < mods.size(); ++index)
		{
			ListedMod& mod = mods[index];
			if (!mod.isDll || mod.entry.isOn == mod.entry.wasOnWhenOpened)
			{
				continue;
			}

			changedMods.push_back(index);
			mod.failure.clear();
			mod.savedNote.clear();
			SwitchSave const save = SaveSwitch(mod, candidate, diskState);
			if (save == SwitchSave::Written || save == SwitchSave::WrittenOverQueue)
			{
				++writtenCount;
			}

			if (save == SwitchSave::WrittenOverQueue)
			{
				mergedMods.push_back(index);
			}
			else if (save == SwitchSave::Queued)
			{
				queuedMods.push_back(index);
			}
		}

		// The queue is saved when it changed, by these switches or by the opening's pruning,
		// and when Pending.ini lags the queue held, as after a start that wrote its items but
		// could not save the queue: left so, the next start would write them again over what
		// this session changed since. Once it holds the candidate, on disk or already, the
		// window shows that one.
		QueueStore& store = GetQueueStore();
		bool isQueueSaved = true;
		if (store.IsFileBehind() || candidate.Save() != store.GetQueue().Save())
		{
			std::string reason;
			isQueueSaved = store.Replace(candidate, reason);
			if (!isQueueSaved)
			{
				LogError("Mod Options could not save %s: %s", store.GetQueuePath().c_str(), reason.c_str());
				for (size_t const index : queuedMods)
				{
					mods[index].failure = DescribeQueueFailure(reason);
				}

				// A switch written now whose old value stays queued in Pending.ini would be
				// written back at the close, so it fails as well. Its box stays pending, and a
				// second Accept finds the file as wanted and drops the old value then.
				for (size_t const index : mergedMods)
				{
					mods[index].failure = DescribeQueueFailure(reason);
				}

				writtenCount -= mergedMods.size();
				queuedMods.clear();
			}
		}

		if (isQueueSaved)
		{
			queue = candidate;
		}

		// A queued switch says what happens at the close, unless merging left nothing to do
		size_t waitingCount = 0;
		for (size_t const index : queuedMods)
		{
			ListedMod& mod = mods[index];
			mod.savedNote = DescribeQueuedSwitch(mod, queue);
			char const* const direction = mod.entry.isOn ? "on" : "off";
			if (mod.savedNote.empty())
			{
				LogInfo("Mod Options: switching %s %s undid a change still waiting, so nothing is written.", mod.dll.path.c_str(), direction);
			}
			else
			{
				++waitingCount;
				LogInfo("Mod Options queued switching %s %s: %s", mod.dll.path.c_str(), direction, mod.savedNote.c_str());
			}
		}

		// Saved switches are how the mods opened from now on; failed ones keep their pending
		// boxes, " !" and their reason (7.5). Every page is drawn from the files as they are now.
		std::vector<std::string> failureLines;
		std::vector<std::string> savedLines;
		for (size_t const index : changedMods)
		{
			ListedMod& mod = mods[index];
			if (mod.failure.empty())
			{
				mod.entry.wasOnWhenOpened = mod.entry.isOn;
			}
			else
			{
				failureLines.push_back(mod.entry.name + ": " + mod.failure);
				LogWarn("Mod Options could not switch %s %s: %s", mod.dll.path.c_str(), mod.entry.isOn ? "on" : "off", mod.failure.c_str());
			}

			// Where a change went is said even beside a failure, as a VirtualStore write that
			// went through before the queue failed
			if (!mod.savedNote.empty())
			{
				savedLines.push_back(mod.entry.name + ": " + mod.savedNote);
			}

			ReadSwitchState(mod);
			CheckSwitch(mod);
			BuildDllPage(mod, queue);
		}

		BuildOptionsApiPage();
		SelectMod(selectedMod);
		LogInfo("Mod Options accepted: %zu switches saved now, %zu wait for the game to close, %zu failed.", writtenCount, waitingCount, failureLines.size());

		// Failures keep the window open and lead the notice, with what the other switches did
		// after them: a later Accept that changes nothing closes the window without a notice,
		// so it is said now or only on their pages. With no failure, what waits for the close
		// or went to the VirtualStore is said before the window closes; else it closes at once.
		if (!failureLines.empty())
		{
			std::vector<std::string> noticeLines = failureLines;
			noticeLines.insert(noticeLines.end(), savedLines.begin(), savedLines.end());
			ShowNotice(NoticeKind::Failures, noticeLines);
		}
		else if (!savedLines.empty())
		{
			ShowNotice(NoticeKind::Saved, savedLines);
		}
		else
		{
			Close();
		}
	}

	void cModOptionsWinProc::ShowNotice(NoticeKind kind, std::vector<std::string> const& noticeLines)
	{
		// A field being typed in counts before the notice takes the window, and Enter and
		// Space then reach the root, which ignores them
		FocusWindow();
		noticeKind = kind;

		// At most four lines, then fewer while the text runs past its area, measured as the
		// description is (controls.md 4); the rest are counted after them
		int32_t const maximumHeight = NOTICE_TEXT_BOTTOM - NOTICE_TEXT_TOP;
		cRZAutoRefCount<cIGZWinText> text;
		bool const canMeasure = noticeText->QueryInterface(GZIID_cIGZWinText, text.AsPPVoid());
		size_t shownCount = std::min(noticeLines.size(), MAXIMUM_NOTICE_LINES);
		for (;;)
		{
			noticeText->SetArea(NOTICE_TEXT_LEFT, NOTICE_TEXT_TOP, NOTICE_TEXT_RIGHT, NOTICE_TEXT_BOTTOM);
			SetText(noticeText, JoinNoticeLines(noticeLines, shownCount));
			if (!canMeasure || shownCount <= 1)
			{
				break;
			}

			text->FitWindowToText(false, false);
			if (noticeText->GetH() <= maximumHeight)
			{
				break;
			}

			--shownCount;
		}

		noticeText->SetArea(NOTICE_TEXT_LEFT, NOTICE_TEXT_TOP, NOTICE_TEXT_RIGHT, NOTICE_TEXT_BOTTOM);

		// A question has two answers; a report has one, "OK", on the right
		if (kind == NoticeKind::NeededMod)
		{
			SetText(noticeLeftButton, TURN_OFF_CAPTION);
			SetText(noticeRightButton, KEEP_ON_CAPTION);
			noticeLeftButton->ShowWindow();
		}
		else
		{
			SetText(noticeRightButton, OK_CAPTION);
			noticeLeftButton->HideWindow();
		}

		notice->ShowWindow();
	}

	void cModOptionsWinProc::AnswerNotice(uint32_t buttonId)
	{
		if (!IsNoticeShown())
		{
			return;
		}

		NoticeKind const kind = noticeKind;
		HideNotice();

		switch (kind)
		{
		case NoticeKind::NeededMod:
		{
			// Turn Off flips it; Keep On leaves it as it was. Either way the log keeps the choice.
			std::string const& name = mods[noticeMod].dll.displayName;
			if (buttonId == MOD_OPTIONS_NOTICE_LEFT_BUTTON_ID)
			{
				LogInfo("Mod Options: %s switched off, though other mods need it.", name.c_str());
				FlipSwitch(noticeMod);
			}
			else
			{
				// Drawn again, as the box may show the click's untick still: Escape answers
				// here with no click of its own to redraw the row (seen in game, 2026-12-19)
				LogInfo("Mod Options: %s kept on, as other mods need it.", name.c_str());
				ShowList();
			}

			break;
		}

		case NoticeKind::Saved:
			// Everything was saved, and the notice only said where it went
			Close();
			break;

		default:
			// The failures stay on their pages, and the window stays open for another try
			break;
		}
	}

	void cModOptionsWinProc::HideNotice(void)
	{
		notice->HideWindow();
		noticeKind = NoticeKind::None;
	}

	bool cModOptionsWinProc::IsNoticeShown(void) const
	{
		return noticeKind != NoticeKind::None;
	}

	void cModOptionsWinProc::PutBack(uint32_t controlId)
	{
		if (controlId == MOD_OPTIONS_LIST_SCROLLBAR_ID)
		{
			ShowScrollbar(controlId, listRows.CountRows(), LIST_ROW_COUNT, firstListRow);
			return;
		}

		if (controlId == MOD_OPTIONS_PAGE_SCROLLBAR_ID)
		{
			ShowScrollbar(controlId, lines.size(), PAGE_ROW_COUNT, firstPageLine);
			return;
		}

		PoolPlace place = {};
		if (FindPagePlace(controlId, place))
		{
			ShowPageRow(place.row);
		}
	}

	void cModOptionsWinProc::ResetPage(void)
	{
		// The button is greyed on a page without settings, so this is only a guard
		if (!HasStoringSettings(mods[selectedMod].entry.page))
		{
			return;
		}

		FocusWindow();
		for (PageSetting& setting : mods[selectedMod].entry.page.settings)
		{
			setting.value = setting.defaultValue;
		}

		ShowPage();
	}

	void cModOptionsWinProc::Close(void)
	{
		if (window == nullptr || wasCloseRequested)
		{
			return;
		}

		cIGZWinMgr* const manager = window->GetWindowManager();
		if (manager == nullptr)
		{
			return;
		}

		// The modal loop (0x9DA84F) only ends on a DialogEnd message carrying its window, as a
		// number, which a pointer is in this 32-bit process. It is posted once: a second one
		// would outlive this loop.
		if (window->GetFlag(cIGZWin::WinFlag_Modal))
		{
			manager->GZWinMsgPost(cIGZWin::tWinProcMessageTypes::DialogEnd, static_cast<uint32_t>(reinterpret_cast<uintptr_t>(window)), DIALOG_RESULT);
			wasCloseRequested = true;
		}
	}

	bool InstallModOptionsWindow(void)
	{
		if (isInstalled)
		{
			return true;
		}

		uint16_t const gameVersion = GetGameVersion();
		if (gameVersion != SUPPORTED_GAME_VERSION)
		{
			LogWarn("No Mod Options window: it is only known in version %u, not %u.", SUPPORTED_GAME_VERSION, gameVersion);
			return false;
		}

		// The script is written once, from IDs and coordinates only, and kept for the process
		static UIScript script = { MOD_OPTIONS_SCRIPT_INSTANCE, nullptr };
		script.text = GetModOptionsScript();
		if (!AddUIScript(script))
		{
			return false;
		}

		// The assignment takes the plugin's reference, and the window procedure starts with none
		winProc = new cModOptionsWinProc();
		isInstalled = true;
		return true;
	}

	void OpenModOptionsWindow(void)
	{
		if (!isInstalled)
		{
			return;
		}

		winProc->Run();
	}
}
