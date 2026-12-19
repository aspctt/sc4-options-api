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

#include "ModSwitches.h"
#include "IniDocument.h"

#include <utility>

/*
 * Every answer about whether a DLL loads goes through IsEnabledForGame (IniDocument.cpp),
 * which owns the game's reading of [Admin] Enabled; nothing here reads the value another
 * way. The ini line editor (IniDocument) only plans the write, and each plan is checked
 * against the game's rule before it is offered, so a switch never writes a line the game
 * would read otherwise than the box shows.
 */
namespace optionsapi
{
	//// Constants

	namespace
	{
		// The whole values a switch writes (6.5): the game reads exactly these, and so does
		// every other reader of the file, whatever its comment rule
		constexpr std::string_view ON_WORD = "true";
		constexpr std::string_view OFF_WORD = "false";

		// What replaces the last extension: of a DLL for its loader ini, of an ini for
		// sc4pac's copy of it (6.3, channel-sweep.md 3)
		constexpr std::string_view INI_ENDING = ".ini";
		constexpr std::string_view PACNEW_ENDING = "_sc4pacnew.ini";

		// What ends a folder in a path. Windows takes either, and a path built from the game's
		// folder text and a file name may hold both.
		constexpr std::string_view FOLDER_SEPARATORS = "\\/";

		// The loader ini IsSwitchValueOn reads one value through, around the value. The line
		// ends in CRLF on purpose: the game's rule takes a single CR before the LF as the
		// ending, so a value that itself ends in a CR keeps it, as it would in a file. With a
		// bare LF that CR would be taken for the ending and "false\r" would read as off.
		constexpr std::string_view VALUE_PROBE_START = "[Admin]\nEnabled=";
		constexpr std::string_view VALUE_PROBE_END = "\r\n";
	}

	//// Private Functions

	namespace
	{
		/**
		 * A path without its last extension: cut at the last '.' of its file name, the part
		 * after the last folder separator. A file name without a dot is kept whole, so a dot in
		 * a folder's name is never taken for an extension.
		 */
		std::string_view CutLastExtension(std::string_view path)
		{
			size_t const dot = path.rfind('.');
			if (dot == std::string_view::npos)
			{
				return path;
			}

			// A dot before the last separator is in a folder's name. Without a separator the
			// whole path is the file name, so its dot counts.
			size_t const lastSeparator = path.find_last_of(FOLDER_SEPARATORS);
			if (lastSeparator != std::string_view::npos && lastSeparator > dot)
			{
				return path;
			}

			return path.substr(0, dot);
		}

		/** A path with its last extension replaced by an ending. */
		std::string ReplaceLastExtension(std::string_view path, std::string_view ending)
		{
			std::string replaced(CutLastExtension(path));
			replaced.append(ending);
			return replaced;
		}

		/** Whether a write result changed the document. */
		bool IsWritten(IniWriteResult result)
		{
			return result == IniWriteResult::Changed || result == IniWriteResult::AddedKey || result == IniWriteResult::AddedSection;
		}

		/** A plan that writes nothing, for a reason the window tells the player at Accept. */
		SwitchPlan MakeRefusal(SwitchRefusal refusal)
		{
			SwitchPlan plan;
			plan.write = SwitchWrite::Refused;
			plan.refusal = refusal;
			return plan;
		}

		/**
		 * A plan that queues the switch for the game's close: one item for the loader ini with
		 * the switch edit alone. Created and required keys stay empty and no creation is
		 * requested, as only the switch is asked for; a creation's source says what the file
		 * is made from when it is still missing at the flush.
		 */
		SwitchPlan MakeQueuedSwitch(SwitchFacts const& facts, CreationSource source, PendingEdit const& edit)
		{
			SwitchPlan plan;
			plan.write = SwitchWrite::Queue;
			plan.item.targetPath = facts.loaderIniPath;
			plan.item.dllPath = facts.dllPath;
			plan.item.source = source;
			plan.item.edits.push_back(edit);
			return plan;
		}

		/**
		 * Whether a UTF-8 byte order mark sits right before [Admin] on the first line, which
		 * hides the section from the game while the editor reads past the mark and finds it
		 * (6.5). The name is compared untrimmed, as the game compares it; "[ Admin ]" is no
		 * [Admin] to the game anyway. Text after the ']' does not hide the section from the
		 * game, so "[Admin] ; note" behind a mark counts too. The quirk holds only when the
		 * first line is a section, so line 0 exists.
		 */
		bool IsAdminBehindMark(IniDocument const& document)
		{
			return document.FindQuirks(NameMatch::IgnoringCase).hasMarkBeforeFirstSection && IsSameName(document.GetLine(0).sectionName, SWITCH_SECTION, NameMatch::IgnoringCase);
		}

		/**
		 * Why the editor or the game would misread a loader ini's [Admin] Enabled, or None
		 * when a switch may be written into it (6.2 rules 5 and 6, 6.5).
		 */
		SwitchRefusal FindSwitchRefusal(IniDocument const& document)
		{
			// The mark first: a switch written into the [Admin] the game cannot see would leave
			// the DLL as it is. A "[ Admin ]" behind a mark goes on to the lookup below, which
			// calls it an unusual header.
			if (IsAdminBehindMark(document))
			{
				return SwitchRefusal::MarkBeforeAdmin;
			}

			// A missing section or key is no refusal: the write appends [Admin] at the end, or
			// adds Enabled to it
			switch (document.FindKey(SWITCH_SECTION, SWITCH_KEY, NameMatch::IgnoringCase).state)
			{
			case IniKeyState::UnusualHeader:
				return SwitchRefusal::UnusualAdminHeader;

			case IniKeyState::DuplicateSection:
				return SwitchRefusal::DuplicateAdmin;

			case IniKeyState::DuplicateKey:
				return SwitchRefusal::DuplicateEnabled;

			case IniKeyState::Found:
			case IniKeyState::MissingKey:
			case IniKeyState::MissingSection:
				return SwitchRefusal::None;
			}

			// A state no enumerator names cannot be trusted to hold a single line to edit
			return SwitchRefusal::UnusualAdminHeader;
		}

		/**
		 * The switch edit that decides an item: the last one, as a later edit of a key is the
		 * one written. Null when the item has none.
		 */
		PendingEdit const* FindLastSwitchEdit(PendingItem const& item)
		{
			PendingEdit const* found = nullptr;
			for (PendingEdit const& edit : item.edits)
			{
				if (IsSwitchEdit(edit))
				{
					found = &edit;
				}
			}

			return found;
		}
	}

	//// Public API

	std::string LoaderIniPathOf(std::string_view dllPath)
	{
		return ReplaceLastExtension(dllPath, INI_ENDING);
	}

	std::string PacnewPathOf(std::string_view iniPath)
	{
		return ReplaceLastExtension(iniPath, PACNEW_ENDING);
	}

	bool IsSwitchValueOn(std::string_view value)
	{
		// A line break ends a line, so the game never reads one inside a value, and text
		// holding one is neither false nor 0 once trimmed of spaces and tabs: on. Checked
		// here because the probe below would split such a value into two lines.
		if (value.find('\n') != std::string_view::npos)
		{
			return true;
		}

		// The game's own rule on a loader ini holding just this value, rather than a copy of
		// that rule, so the box and the game can never disagree on a value
		std::string probe(VALUE_PROBE_START);
		probe.append(value);
		probe.append(VALUE_PROBE_END);
		return IsEnabledForGame(probe);
	}

	bool IsPacnewUsable(std::string_view pacnewBytes)
	{
		// A copy the editor refuses (UTF-16, a NUL, over 1 MiB) gives no file to apply a switch
		// to; one whose [Admin] hides behind a mark gives a file whose switch the game never
		// reads. Either way a creation from it would fail at every close, so the switch is
		// made from the edit alone instead (decision 3 of plan step 5's fixes).
		IniDocument document;
		IniRefusal refusal = IniRefusal::None;
		return document.Load(pacnewBytes, refusal) && !IsAdminBehindMark(document);
	}

	bool IsSwitchEdit(PendingEdit const& edit)
	{
		return IsSameName(edit.section, SWITCH_SECTION, NameMatch::IgnoringCase) && IsSameName(edit.key, SWITCH_KEY, NameMatch::IgnoringCase);
	}

	PendingEdit MakeSwitchEdit(bool isOn)
	{
		// Names ignoring case, as the game reads them. Comments are dropped: the game reads a
		// comment after the value as part of it, which is how "Enabled=false ; note" leaves the
		// DLL on, so a switch replaces everything after '=' with its clean word (6.5).
		PendingEdit edit;
		edit.section = SWITCH_SECTION;
		edit.key = SWITCH_KEY;
		edit.value = isOn ? ON_WORD : OFF_WORD;
		edit.match = NameMatch::IgnoringCase;
		edit.comments = CommentsAfterValues::Drop;
		return edit;
	}

	SwitchPlan PlanSwitch(SwitchFacts const& facts, bool shouldBeOn)
	{
		PendingEdit const edit = MakeSwitchEdit(shouldBeOn);

		// No loader ini: creating one in a Plugins folder while the game runs would wake its
		// watcher, so the file is made at the close, from sc4pac's copy when there is a usable
		// one (a bare [Admin] file breaks mods that need their settings in the same file, such
		// as SC4AutoSave), else from the edit alone. A copy that is not usable would fail the
		// creation at every close, so it is passed over now. Switched on, the merge finds the
		// missing file on already and drops the item, or the waiting creation it would have
		// replaced. A copy that becomes unusable or goes before the close is the flush's
		// question: it creates a switch alone from the edit (QueueStore.cpp).
		if (!facts.hasLoaderIni)
		{
			bool const isFromPacnew = facts.hasPacnew && IsPacnewUsable(facts.pacnewBytes);
			return MakeQueuedSwitch(facts, isFromPacnew ? CreationSource::Pacnew : CreationSource::Edits, edit);
		}

		// Everything below is checked on the bytes now, whether the write happens now or at
		// the close, so a file the switch cannot be written into is refused at Accept, where
		// the player can still read why, rather than failing at the close
		IniDocument loaded;
		IniRefusal loadRefusal = IniRefusal::None;
		if (!loaded.Load(facts.loaderIniBytes, loadRefusal))
		{
			return MakeRefusal(SwitchRefusal::Unreadable);
		}

		SwitchRefusal const refusal = FindSwitchRefusal(loaded);
		if (refusal != SwitchRefusal::None)
		{
			return MakeRefusal(refusal);
		}

		// The ini gives what is wanted already, with no dirt to clean: nothing needs writing.
		// The item still goes to the queue, whose merge finds the file holding it and drops it
		// along with any queued switch it replaces, which is how the box comes back from a
		// switch waiting for the close. A missing Enabled is clean, as it reads as on. A value
		// the game reads as wanted only by accident ("Enabled=false ; x" read as on) is not
		// clean, and is rewritten below to the clean word.
		IniKeyLookup const lookup = loaded.FindKey(SWITCH_SECTION, SWITCH_KEY, NameMatch::IgnoringCase);
		bool const isWanted = IsEnabledForGame(facts.loaderIniBytes) == shouldBeOn;
		bool const isClean = !lookup.hasValue || lookup.value == edit.value;
		if (isWanted && isClean)
		{
			return MakeQueuedSwitch(facts, CreationSource::None, edit);
		}

		// The edit on a copy: a missing [Admin] is appended at the end and a missing Enabled
		// added to it (canAddKey). It is offered only when it changed nothing but that line and
		// the game reads the new bytes as wanted (6.2 rule 9). A file too large to grow fails
		// the faithful check, which reloads the bytes.
		IniDocument edited = loaded;
		IniWriteOptions const options = { .match = edit.match, .comments = edit.comments, .canAddKey = true };
		bool const isWritten = IsWritten(edited.WriteValue(edit.section, edit.key, edit.value, options).result);
		std::string newBytes = edited.Save();
		if (!isWritten || !IsFaithfulEdit(loaded, edited) || IsEnabledForGame(newBytes) != shouldBeOn)
		{
			return MakeRefusal(SwitchRefusal::NotReadBack);
		}

		// A DLL the game has not loaded keeps its loader ini untouched while the game runs: the
		// watcher's loader may read it at any moment and would load the DLL from a half-written
		// file (6.3). Its switch waits for the close as an edit in place.
		if (!facts.isLoaded)
		{
			return MakeQueuedSwitch(facts, CreationSource::None, edit);
		}

		// A loaded DLL's ini is skipped by the loader, so it is written now, in place
		SwitchPlan plan;
		plan.write = SwitchWrite::WriteNow;
		plan.newBytes = std::move(newBytes);
		return plan;
	}

	bool IsOnAtNextStart(SwitchFacts const& facts, PendingItem const* queuedItem)
	{
		// A switch waiting in the queue is what the close writes, so it decides
		PendingEdit const* const queuedSwitch = queuedItem != nullptr ? FindLastSwitchEdit(*queuedItem) : nullptr;
		if (queuedSwitch != nullptr)
		{
			return IsSwitchValueOn(queuedSwitch->value);
		}

		if (facts.hasLoaderIni)
		{
			return IsEnabledForGame(facts.loaderIniBytes);
		}

		// A missing ini that the close creates from sc4pac's copy (for a settings edit) takes
		// that copy's [Admin] Enabled with it. A copy that is not usable makes no file, so the
		// DLL keeps loading without one.
		bool const isCreatedFromPacnew = queuedItem != nullptr && queuedItem->source == CreationSource::Pacnew && facts.hasPacnew && IsPacnewUsable(facts.pacnewBytes);
		if (isCreatedFromPacnew)
		{
			return IsEnabledForGame(facts.pacnewBytes);
		}

		// No ini, and none coming: the game loads every DLL without one
		return true;
	}

	bool IsSwitchEditHeld(PendingEdit const& edit, SwitchFacts const& facts)
	{
		// Only a switch is answered by the game's rule. Any other edit is said not to be held,
		// which keeps it queued: the safe answer for a caller that asked the wrong question.
		if (!IsSwitchEdit(edit))
		{
			return false;
		}

		// An existing loader ini as the game reads it
		bool const isEditOn = IsSwitchValueOn(edit.value);
		if (facts.hasLoaderIni)
		{
			return IsEnabledForGame(facts.loaderIniBytes) == isEditOn;
		}

		// No loader ini: the game loads the DLL, so a switch off always needs its file made.
		// An earlier version took the _sc4pacnew copy's Enabled=false for the file's, which
		// dropped a switch off as held while the DLL went on loading without an ini.
		if (!isEditOn)
		{
			return false;
		}

		// A switch on changes nothing, unless a usable copy reads as off: a creation waiting
		// in the queue (a settings edit, or a switch off ticked on again) would bring that off
		// with it, so on must be written into the file it makes
		bool const isCopyOff = facts.hasPacnew && IsPacnewUsable(facts.pacnewBytes) && !IsEnabledForGame(facts.pacnewBytes);
		return !isCopyOff;
	}

	bool SplitForStart(PendingItem const& item, bool isDllListed, PendingItem& outNow, PendingItem& outHeld)
	{
		// Worked from a copy, so a caller may pass the item itself as either output
		PendingItem const whole = item;

		// The held part is the same file and DLL with the held edits alone. It creates nothing
		// and requires nothing: those belong to the write now, which makes the file the held
		// edits are later written into in place.
		outNow = whole;
		outHeld = PendingItem();
		outHeld.targetPath = whole.targetPath;
		outHeld.dllPath = whole.dllPath;
		outHeld.source = CreationSource::None;

		// A listed DLL is past the loader for good: it checks the list before loading a path
		// again. Only the DLL's own loader ini is read by the loader, so an item for any other
		// file holds nothing back. Paths compare ignoring ASCII case, as the queue's do.
		if (isDllListed || !IsSameName(whole.targetPath, LoaderIniPathOf(whole.dllPath), NameMatch::IgnoringCase))
		{
			return false;
		}

		// An Enabled that reads as on waits for this session's close: the loader may have
		// passed this DLL already, and would then load it at the first file name change
		// mid-session. Everything else, a switch off included, is written now: the start's
		// writes happen inside the loader's own run, before the watchers start, so the loader
		// reads the file whole whenever it reaches it, and off keeps the DLL out either way.
		outNow.edits.clear();
		for (PendingEdit const& edit : whole.edits)
		{
			if (IsSwitchEdit(edit) && IsSwitchValueOn(edit.value))
			{
				outHeld.edits.push_back(edit);
			}
			else
			{
				outNow.edits.push_back(edit);
			}
		}

		// Nothing held leaves outNow with every edit in its order, the whole item again
		return !outHeld.edits.empty();
	}
}
