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

#include "IniDocument.h"
#include "ModSwitches.h"
#include "PendingWrites.h"
#include "SettingValues.h"

#include <stddef.h>

#include <string>
#include <string_view>
#include <utility>
#include <vector>

/*
 * A file's save is planned in one pass. The page's changed rows of the file are found first,
 * then the file as read just now is checked against what the page showed of it, and then
 * every write the save would make is made on a copy of the document the file starts from: the
 * file itself, sc4pac's copy, or the file a declaration creates. That happens whether the bytes
 * are written now or the edits wait in the queue for the close, so a row the editor refuses, a
 * key someone else changed and a value that would not read back are all found at Accept, where
 * the player can still read why, rather than at the close, where nobody is told until the next
 * start.
 *
 * Nothing here reads or writes a file: the window reads the file just before planning (6.2
 * rule 9), writes what the plan says and merges the queue (ModOptionsWindow.cpp).
 */
namespace optionsapi
{
	//// Types

	namespace
	{
		/** A changed row of the file on its way through a save. */
		struct RowWork
		{
			// Its entry in FileSavePlan::rows, and its row on the page. The page outlives the
			// plan's making, which is all the pointer is kept for.
			size_t entry = 0;
			PageSetting const* setting = nullptr;

			// The value as the row writes it (SpellSettingValue)
			std::string value;

			// Whether the save wrote it into the document, rather than finding it there already
			bool isWritten = false;
		};
	}

	//// Constants

	namespace
	{
		// The refusal of a change that needs the queue while Pending.ini could not be read at
		// this start (6.3): the queue is kept read-only then, so a change waiting in it from
		// the last session is never undone by one made blind to it
		constexpr char const* QUEUE_READ_ONLY_REFUSAL = "Pending.ini could not be read at this start, so this change cannot be kept until the next start. The Options API page says why.";

		// The refusal of a value the line editor will not write: a line break, spaces at either
		// end, or a comment character under CommentsAfterValues=Keep (6.2 rule 7)
		constexpr char const* TEXT_REFUSAL = "This value cannot be written to an ini as it is.";

		// The end of the sentence for a file that appeared or went while the window was open,
		// since the page showed the file as it was
		constexpr char const* REOPEN_ENDING = " Open Mod Options again to see it as it is now.";

		// What ends a folder in a path. Windows takes either, and a path built from the game's
		// folder text and a file name may hold both.
		constexpr std::string_view FOLDER_SEPARATORS = "\\/";

		// The last byte of plain ASCII, which a file without UTF-8 can take (6.2 rule 4)
		constexpr unsigned char LAST_ASCII = 0x7F;
	}

	//// Private Functions

	namespace
	{
		/**
		 * Whether a declaration's row stores a value this plugin reads and writes: neither a
		 * heading nor a note, and not a row that needs a newer plugin, which keeps its kind
		 * without the fields that read it (4.6).
		 */
		bool IsStoringRow(DeclaredSetting const& row)
		{
			return row.kind != SettingKind::Heading && row.kind != SettingKind::Note && !row.needsNewerPlugin;
		}

		/**
		 * Whether a row keeps its value in a file, as the rows name it. File names compare
		 * ignoring ASCII case, as Windows finds the file either way.
		 */
		bool IsRowOfFile(DeclaredSetting const& row, std::string_view fileName)
		{
			return IsStoringRow(row) && IsSameName(row.file, fileName, NameMatch::IgnoringCase);
		}

		/**
		 * The storing row of a file whose section and key an edit names, ignoring ASCII case,
		 * or null when no row does.
		 */
		DeclaredSetting const* FindRowOfKey(Declaration const& declaration, std::string_view fileName, std::string_view section, std::string_view key)
		{
			for (DeclaredSetting const& row : declaration.settings)
			{
				bool const isRowKey = IsSameName(row.section, section, NameMatch::IgnoringCase) && IsSameName(row.key, key, NameMatch::IgnoringCase);
				if (isRowKey && IsRowOfFile(row, fileName))
				{
					return &row;
				}
			}

			return nullptr;
		}

		/** Whether two edits are the same in every part the flush writes or compares by. */
		bool IsSameEdit(PendingEdit const& first, PendingEdit const& second)
		{
			return first.section == second.section && first.key == second.key && first.value == second.value && first.match == second.match && first.comments == second.comments;
		}

		/**
		 * AlignQueuedEdits' work on one of a queued item's lists (its edits, created keys or
		 * required keys): each entry a storing row of the file names takes that row's
		 * section, key, MatchCase and comment rule, its value spelled by the row when the row
		 * may store it. True when any entry changed.
		 */
		bool AlignEdits(std::vector<PendingEdit>& edits, Declaration const& declaration, std::string_view fileName)
		{
			bool isChanged = false;
			for (PendingEdit& edit : edits)
			{
				// The switch is the game's, read by the game's rule whatever a row says
				if (IsSwitchEdit(edit))
				{
					continue;
				}

				// The row is found ignoring case, as the queue's merging finds an edit's key
				// (PendingWrites.cpp, IsSameKey): a declaration has no two rows of one file whose
				// section and key differ only in case, so this is the row the edit was made for
				DeclaredSetting const* const row = FindRowOfKey(declaration, fileName, edit.section, edit.key);
				if (row == nullptr)
				{
					continue;
				}

				// Made again as the row makes it now, which also spells the value the row's way
				// when the row may store it and leaves any other value as it was
				PendingEdit aligned = MakeRowEdit(*row, edit.value);
				if (IsSameEdit(aligned, edit))
				{
					continue;
				}

				edit = std::move(aligned);
				isChanged = true;
			}

			return isChanged;
		}

		/** Whether text is plain ASCII, which a file without UTF-8 can take (6.2 rule 4). */
		bool IsAscii(std::string_view text)
		{
			for (char const character : text)
			{
				// Read as a number from 0 to 255, since char is signed with both compilers
				if (static_cast<unsigned char>(character) > LAST_ASCII)
				{
					return false;
				}
			}

			return true;
		}

		/** Whether a row's value is text with a byte outside plain ASCII. */
		bool IsNonAsciiText(DeclaredSetting const& row, std::string_view value)
		{
			return row.kind == SettingKind::Text && !IsAscii(value);
		}

		/** Whether a write result changed the document. */
		bool IsWritten(IniWriteResult result)
		{
			return result == IniWriteResult::Changed || result == IniWriteResult::AddedKey || result == IniWriteResult::AddedSection;
		}

		/** The file name at the end of a path, after its last folder separator. */
		std::string_view FindFileName(std::string_view path)
		{
			size_t const separator = path.find_last_of(FOLDER_SEPARATORS);
			return (separator == std::string_view::npos) ? path : path.substr(separator + 1);
		}

		/**
		 * The mod's name as the sentences say it: the declaration's Name, which the parser fills
		 * with the DLL's name when the declaration gives none, else the DLL's file name without
		 * its extension.
		 */
		std::string FindModName(Declaration const& declaration, std::string_view dllPath)
		{
			if (!declaration.name.empty())
			{
				return declaration.name;
			}

			std::string_view name = FindFileName(dllPath);
			size_t const dot = name.rfind('.');
			if (dot != std::string_view::npos)
			{
				name = name.substr(0, dot);
			}

			return std::string(name);
		}

		/** The sentence for a change to a file there that did not read back as meant (6.2 rule 9). */
		std::string DescribeReadBackRefusal(std::string const& fileName)
		{
			return "The change did not read back as intended, so " + fileName + " was left as it was.";
		}

		/**
		 * The same for a file the close would create, which cannot be "left as it was": it is
		 * not there, and a creation an earlier Accept queued for it still stands.
		 */
		std::string DescribeCreationReadBackRefusal(std::string const& fileName)
		{
			return "The change did not read back as intended, so " + fileName + " is not created with it.";
		}

		/** The sentence for a non-ASCII text a file there cannot take (6.2 rule 4). */
		std::string DescribeAsciiRefusal(std::string const& fileName)
		{
			return fileName + " does not hold UTF-8 text, so only plain ASCII can be saved here.";
		}

		/**
		 * The same for a file the close creates, in terms of the creation: saying the file
		 * "does not hold" anything would sit oddly beside the page's note that it does not
		 * exist yet. A file made from sc4pac's copy takes UTF-8 only when the copy holds it,
		 * so the copy is named; one made from the declaration is always plain ASCII.
		 */
		std::string DescribeCreatedAsciiRefusal(std::string const& fileName, CreationSource source)
		{
			if (source == CreationSource::Pacnew)
			{
				return fileName + " is created from " + PacnewPathOf(fileName) + ", which holds no UTF-8, so only plain ASCII can be saved here.";
			}

			return fileName + " is created as plain ASCII, so only plain ASCII can be saved here.";
		}

		/**
		 * A refusal of the line editor as a row's "Not saved" sentence, in the words of the
		 * page's read-only reasons for the same states (SettingsPage.cpp, FindReadOnlyReason),
		 * so a row refused at Accept reads as one the page would have shown read-only. The
		 * document is named, as a creation from sc4pac's copy finds these in the copy. A
		 * document a declaration makes does not exist yet, so a key it lacks is one it is
		 * created without.
		 */
		std::string DescribeWriteRefusal(IniWriteResult result, DeclaredSetting const& row, std::string const& documentName, CreationSource documentSource, std::string const& modName)
		{
			switch (result)
			{
			case IniWriteResult::RefusedMissingKey:
				if (documentSource == CreationSource::Declaration)
				{
					return documentName + " is created without " + row.key + ", and " + modName + " does not want it added, so Mod Options leaves it alone.";
				}

				return documentName + " has no " + row.key + ", and " + modName + " does not want it added, so Mod Options leaves it alone.";

			case IniWriteResult::RefusedUnusualHeader:
				return "The [" + row.section + "] line in " + documentName + " has spaces inside its brackets or text after them, so " + modName + " may not see that section. Mod Options leaves it alone.";

			case IniWriteResult::RefusedDuplicateSection:
				return documentName + " has [" + row.section + "] more than once, and mods disagree on which counts, so Mod Options leaves it alone.";

			case IniWriteResult::RefusedDuplicateKey:
				return documentName + " has " + row.key + " more than once in [" + row.section + "], and mods disagree on which counts, so Mod Options leaves it alone.";

			case IniWriteResult::RefusedText:
			case IniWriteResult::Changed:
			case IniWriteResult::AddedKey:
			case IniWriteResult::AddedSection:
				// Only refusals come here; the written results are listed so a new enumerator
				// is a warning rather than a silent default
				break;
			}

			return TEXT_REFUSAL;
		}

		/**
		 * Why a file there now cannot be saved into, as read just before planning, or empty
		 * (6.2 rule 1). Loads the file into the document given when it can be read. The checks
		 * run in the order the page's read-only reasons do, so the sentence is the one the page
		 * would show now.
		 */
		std::string FindPresentFileRefusal(SettingsFileFacts const& file, IniDocument& outLoaded)
		{
			// Access denied on the read says more than "cannot be read" and tells the player the
			// same thing the page does
			if (!file.isRead)
			{
				if (file.isAccessDenied)
				{
					return file.name + " cannot be written: access denied.";
				}

				// The registry words the reason after "cannot be read:"; a check Windows could not
				// answer may leave none
				if (file.readProblem.empty())
				{
					return file.name + " cannot be read.";
				}

				return file.name + " cannot be read: " + file.readProblem + ".";
			}

			IniRefusal refusal = IniRefusal::None;
			if (!outLoaded.Load(file.bytes, refusal))
			{
				if (refusal == IniRefusal::TooLarge)
				{
					return file.name + " is over 1 MiB.";
				}

				return file.name + " is saved as UTF-16, which SC4 Options API does not edit.";
			}

			// Writing would fail on either; said here, the player reads why rather than a
			// Windows error from the write
			if (file.isReadOnlyAttribute)
			{
				return file.name + " is read-only.";
			}

			if (file.isAccessDenied)
			{
				return file.name + " cannot be written: access denied.";
			}

			return std::string();
		}

		/**
		 * Refuses a whole file: nothing is written or queued, and every row still counted as
		 * saved fails with the same sentence. A row someone else changed meanwhile, or one
		 * refused on its own, keeps what it says, which is still true of it; with nothing
		 * written, no default was put back for it either.
		 */
		void RefuseFile(FileSavePlan& plan, std::string const& refusal)
		{
			plan.kind = FileSaveKind::Refused;
			plan.refusal = refusal;
			plan.readBytes.clear();
			plan.newBytes.clear();
			plan.item = PendingItem();
			plan.isCreation = false;
			for (RowSave& row : plan.rows)
			{
				row.isDefaultPutBack = false;
				if (row.result == RowSaveResult::Saved)
				{
					row.result = RowSaveResult::Refused;
					row.reason = refusal;
				}
			}
		}

		/** Refuses one row with its own sentence, leaving the rest of the file to be saved. */
		void RefuseRow(FileSavePlan& plan, RowWork const& row, std::string reason)
		{
			RowSave& entry = plan.rows[row.entry];
			entry.result = RowSaveResult::Refused;
			entry.reason = std::move(reason);
		}

		/**
		 * The page's changed rows of a file, in page order, each entered in the plan as saved
		 * until something says otherwise. A row read-only for any reason takes no change, so
		 * one that holds a different value anyway (set before it turned read-only) is left out.
		 * Greyed rows count: they keep and save their value (2.5), and Default Settings changes
		 * them. The host CreateFile row counts when it changed either way, as unticking it takes
		 * back a creation an earlier Accept asked for; it is entered in the plan, but it writes
		 * no key, so it gets no work of its own.
		 */
		std::vector<RowWork> FindChangedRows(std::vector<PageSetting> const& settings, std::string const& filePath, FileSavePlan& plan)
		{
			std::vector<RowWork> work;
			for (size_t index = 0; index < settings.size(); ++index)
			{
				PageSetting const& setting = settings[index];
				bool const isOwnRow = setting.role == SettingRole::Declared || setting.role == SettingRole::CreateFileRow;
				if (!isOwnRow || !setting.readOnlyReason.empty() || !IsSameName(setting.filePath, filePath, NameMatch::IgnoringCase) || !IsSettingChanged(setting))
				{
					continue;
				}

				RowSave entry;
				entry.setting = index;
				plan.rows.push_back(std::move(entry));
				if (setting.role == SettingRole::Declared && IsStoringRow(setting.row))
				{
					RowWork row;
					row.entry = plan.rows.size() - 1;
					row.setting = &setting;
					row.value = SpellSettingValue(setting.row, setting.value);
					work.push_back(std::move(row));
				}
			}

			return work;
		}

		/** Whether the plan saves the host CreateFile row: it changed, and nothing refused it. */
		bool IsCreateFileRowSaved(std::vector<PageSetting> const& settings, FileSavePlan const& plan)
		{
			for (RowSave const& row : plan.rows)
			{
				if (settings[row.setting].role == SettingRole::CreateFileRow && row.result == RowSaveResult::Saved)
				{
					return true;
				}
			}

			return false;
		}

		/**
		 * Whether the player asks for a missing file to be made even without edits (6.3): the
		 * page's host CreateFile row for it, ticked, or, on a page without one, what an earlier
		 * Accept asked for, so this save does not take back a request it never showed.
		 */
		bool IsCreationRequested(std::vector<PageSetting> const& settings, std::string const& filePath, PendingItem const* queuedItem)
		{
			for (PageSetting const& setting : settings)
			{
				if (setting.role == SettingRole::CreateFileRow && IsSameName(setting.filePath, filePath, NameMatch::IgnoringCase))
				{
					return IsCheckboxOn(setting);
				}
			}

			return queuedItem != nullptr && queuedItem->isCreationRequested;
		}

		/**
		 * Whether a document holds a row's value already, so writing it would change nothing:
		 * its key there with the same text after the row's comment rule, or with a value the
		 * row reads as the same (a file's 1 for true, 1.0 for 1.00). Unchanged values are never
		 * written (6.2 rule 8), so a mod watching its file time sleeps on. A row changes from a
		 * value the queue laid over the file back to the file's own this way. A missing key is
		 * never held here: a changed row writes its key.
		 */
		bool IsHeldInDocument(DeclaredSetting const& row, IniDocument const& document, std::string const& value)
		{
			IniKeyLookup const lookup = document.FindKey(row.section, row.key, row.match);
			if (lookup.state != IniKeyState::Found)
			{
				return false;
			}

			if (ReadAsMod(lookup.value, row.comments) == value)
			{
				return true;
			}

			ValueReading const reading = ReadSettingFromDocument(row, document).reading;
			return reading.state == ValueState::Readable && IsSameSettingValue(row, reading.shownValue, value);
		}

		/**
		 * Writes the changed rows still counted as saved into a document, in page order, each
		 * with its row's match, comment rule and AddKey (6.2 rules 7 and 8); a refusal fails
		 * that row alone. The document is named, and said to be the file there (None), sc4pac's
		 * copy or the file a declaration makes, for the refusals' words. True when any row was
		 * written.
		 */
		bool WriteRows(IniDocument& document, std::string const& documentName, CreationSource documentSource, std::string const& modName, std::vector<RowWork>& work, FileSavePlan& plan)
		{
			bool isChanged = false;
			for (RowWork& row : work)
			{
				if (plan.rows[row.entry].result != RowSaveResult::Saved)
				{
					continue;
				}

				DeclaredSetting const& declared = row.setting->row;
				if (IsHeldInDocument(declared, document, row.value))
				{
					continue;
				}

				IniWriteOptions const options = { .match = declared.match, .comments = declared.comments, .canAddKey = declared.canAddKey };
				IniWriteResult const result = document.WriteValue(declared.section, declared.key, row.value, options).result;
				if (IsWritten(result))
				{
					row.isWritten = true;
					isChanged = true;
					continue;
				}

				RefuseRow(plan, row, DescribeWriteRefusal(result, declared, documentName, documentSource, modName));
			}

			return isChanged;
		}

		/**
		 * Folds the DLL's switch into a document a save writes, after its rows (6.5). It is
		 * checked first on the bytes the document was loaded from, as for a loaded DLL, for
		 * PlanSwitch's refusals only: whether the write happens now or at the close, a file the
		 * game or the editor would misread is refused at Accept, where the player can still read
		 * why, rather than at the close, where the flush would drop it for good. Bytes that give
		 * what is wanted already, cleanly, need no write; the edit still goes to the queue,
		 * whose merging drops a queued switch it replaces. None when the switch is in the save,
		 * with outIsWritten saying whether the document changed for it.
		 */
		SwitchRefusal FoldSwitch(IniDocument& edited, std::string const& loadedBytes, bool shouldBeOn, bool& outIsWritten)
		{
			outIsWritten = false;
			SwitchFacts facts;
			facts.isLoaded = true;
			facts.hasLoaderIni = true;
			facts.loaderIniBytes = loadedBytes;
			SwitchPlan const switchPlan = PlanSwitch(facts, shouldBeOn);
			if (switchPlan.write == SwitchWrite::Refused)
			{
				return switchPlan.refusal;
			}

			if (switchPlan.write != SwitchWrite::WriteNow)
			{
				return SwitchRefusal::None;
			}

			PendingEdit const edit = MakeSwitchEdit(shouldBeOn);
			IniWriteOptions const options = { .match = edit.match, .comments = edit.comments, .canAddKey = true };
			if (!IsWritten(edited.WriteValue(edit.section, edit.key, edit.value, options).result))
			{
				// PlanSwitch wrote the same line into the same bytes, so only a row writing into
				// [Admin] first could make the editor refuse it here
				return SwitchRefusal::NotReadBack;
			}

			outIsWritten = true;
			return SwitchRefusal::None;
		}

		/**
		 * Whether a creation from sc4pac's copy carries more than the DLL's switch: a row of
		 * this save, a creation the player asked for, or an edit the queue holds for the file
		 * already, which the merge keeps beside the switch. The flush never loses a switch the
		 * copy refuses: it makes the file from the item's created keys instead, or from the
		 * switch alone, dropping the rows' changes beside it (QueueStore.cpp, 6.5). So the copy
		 * is checked here for such an item, while the player can still read why: the rows are
		 * saved from the copy, and the switch fails at Accept with its sentence. An item holding
		 * the switch alone loses nothing to that fallback, so it goes unchecked.
		 */
		bool IsCarryingMoreThanSwitch(std::vector<RowWork> const& work, FileSavePlan const& plan, PendingItem const& item, PendingItem const* queuedItem)
		{
			if (item.isCreationRequested)
			{
				return true;
			}

			for (RowWork const& row : work)
			{
				if (plan.rows[row.entry].result == RowSaveResult::Saved)
				{
					return true;
				}
			}

			if (queuedItem != nullptr)
			{
				for (PendingEdit const& edit : queuedItem->edits)
				{
					if (!IsSwitchEdit(edit))
					{
						return true;
					}
				}
			}

			return false;
		}

		/** Takes the switch out of a save whose file refuses it, naming the file for its sentence. */
		void LeaveOutSwitch(FileSavePlan& plan, SwitchRefusal refusal, std::string const& fileName)
		{
			plan.hasSwitch = false;
			plan.switchRefusal = refusal;
			plan.switchRefusalFileName = fileName;
		}

		/**
		 * Marks the rows someone else's program removed meanwhile whose keys the save puts back
		 * anyway: a Required or Hidden key a written file lacks is added at its Default (6.2
		 * rule 8), as the flush at the close adds it, so such a row is not left as that program
		 * left it, and the notice must not say it was. Rows whose keys stay gone, or were there
		 * all along, are not marked.
		 */
		void MarkDefaultsPutBack(FileSavePlan& plan, std::vector<RowWork> const& work, IniDocument const& loaded, IniDocument const& edited)
		{
			for (RowWork const& row : work)
			{
				RowSave& entry = plan.rows[row.entry];
				if (entry.result != RowSaveResult::ChangedMeanwhile)
				{
					continue;
				}

				DeclaredSetting const& declared = row.setting->row;
				entry.isDefaultPutBack = !ReadSettingFromDocument(declared, loaded).key.isPresent && ReadSettingFromDocument(declared, edited).key.isPresent;
			}
		}

		/**
		 * The keys of a file's Required and Hidden rows (6.2 rule 8), each at its row's Default
		 * as the row spells it, in declaration order. A row with AddKey=no is left out: its key
		 * is never added to a file, which is what these keys are for.
		 */
		std::vector<PendingEdit> MakeRequiredKeys(Declaration const& declaration, std::string_view fileName)
		{
			std::vector<PendingEdit> requiredKeys;
			for (DeclaredSetting const& row : declaration.settings)
			{
				if (IsRowOfFile(row, fileName) && (row.isRequired || row.isHidden) && row.canAddKey)
				{
					requiredKeys.push_back(MakeRowEdit(row, row.defaultValue));
				}
			}

			return requiredKeys;
		}

		/**
		 * Adds the Required and Hidden keys a document lacks, after the rows, as the queue's
		 * flush adds them to a file it writes (ApplyPendingEdits), so a file saved now and one
		 * saved at the close come out the same. A key the file holds keeps its value, whatever it
		 * is, and a section the editor will not write into is left alone; neither is a refusal,
		 * as these keys are repairs, not changes the player made.
		 */
		void AddRequiredKeys(IniDocument& document, std::vector<PendingEdit> const& requiredKeys)
		{
			PendingItem required;
			required.requiredKeys = requiredKeys;
			RefusedWrites ignoredRefusals;
			ApplyPendingEdits(document, required, ignoredRefusals);
		}

		/**
		 * The keys a creation writes for the declaration (6.3): every storing row of the file
		 * that is not Hidden and may add its key, in declaration order, each at the value the
		 * page shows while the file is missing. That is sc4pac's copy's whenever it loads, as
		 * the page reads its values from it even when the file is made from the declaration,
		 * else WhenMissing. Never the queue's value, which is an edit: a created key holding it
		 * would be written even after the player moved the row back (PendingWrites.h).
		 */
		std::vector<PendingEdit> MakeCreatedKeys(Declaration const& declaration, std::string_view fileName, IniDocument const* copy)
		{
			std::vector<PendingEdit> createdKeys;
			for (DeclaredSetting const& row : declaration.settings)
			{
				if (!IsRowOfFile(row, fileName) || row.isHidden || !row.canAddKey)
				{
					continue;
				}

				ValueReading const reading = (copy != nullptr) ? ReadSettingFromDocument(row, *copy).reading : ReadSettingValue(row, StoredKey(), StoredKey());
				createdKeys.push_back(MakeRowEdit(row, reading.shownValue));
			}

			return createdKeys;
		}

		/**
		 * Whether a save's writes did what they meant (6.2 rule 9, after AMF): no line changed
		 * but the edited ones, every row written reads back by its own rules as the value meant,
		 * and the switch, when it is in, reads by the game's rule as wanted. A row found held
		 * was not written and its line is unchanged, which the first check covers; it may hold
		 * a value the row cannot store, such as a choice it does not list picked again from its
		 * "Other:" entry, which would never read back as Readable.
		 */
		bool IsReadBack(IniDocument const& loaded, IniDocument const& edited, std::vector<RowWork> const& work, bool isSwitchIncluded, bool shouldBeOn)
		{
			if (!IsFaithfulEdit(loaded, edited))
			{
				return false;
			}

			for (RowWork const& row : work)
			{
				if (!row.isWritten)
				{
					continue;
				}

				DeclaredSetting const& declared = row.setting->row;
				ValueReading const back = ReadSettingFromDocument(declared, edited).reading;
				if (back.state != ValueState::Readable || !IsSameSettingValue(declared, back.shownValue, row.value))
				{
					return false;
				}
			}

			return !isSwitchIncluded || IsEnabledForGame(edited.Save()) == shouldBeOn;
		}

		/**
		 * The edits a save gives the queue: each row still counted as saved, written or found
		 * held, then the switch when it is in. Held ones go too, so the queue's merging drops a
		 * queued value of the same key as held rather than write it at the close (6.3).
		 */
		std::vector<PendingEdit> MakeEdits(std::vector<RowWork> const& work, FileSavePlan const& plan, bool isSwitchIncluded, bool shouldBeOn)
		{
			std::vector<PendingEdit> edits;
			for (RowWork const& row : work)
			{
				if (plan.rows[row.entry].result == RowSaveResult::Saved)
				{
					edits.push_back(MakeRowEdit(row.setting->row, row.value));
				}
			}

			if (isSwitchIncluded)
			{
				edits.push_back(MakeSwitchEdit(shouldBeOn));
			}

			return edits;
		}

		/**
		 * Plans a file that is there now (6.2, 6.3): written in place now, or for the loader
		 * ini of a DLL that does not run, queued for the close, which the game's loader cannot
		 * read half-written. Either way every write is made on a copy of the file as read just
		 * now and checked, so a queued change is one that would be written as it is.
		 */
		void PlanPresentFile(FileSavePlan& plan, std::vector<RowWork>& work, Declaration const& declaration, SettingsFileFacts const& file, FileSaveContext const& context, std::string const& modName)
		{
			IniDocument loaded;
			std::string const fileRefusal = FindPresentFileRefusal(file, loaded);
			if (!fileRefusal.empty())
			{
				RefuseFile(plan, fileRefusal);
				return;
			}

			bool const isWrittenAtClose = file.isLoaderIni && !context.isDllRunning;
			if (isWrittenAtClose && context.isQueueReadOnly)
			{
				RefuseFile(plan, QUEUE_READ_ONLY_REFUSAL);
				return;
			}

			// A key that differs from what the window opened with was written by someone else
			// meanwhile, and is left as they wrote it (6.2 rule 9). The key itself is compared,
			// whether it is there and its text after the row's comment rule, rather than the
			// value the row shows: a spelling the row reads the same way is still not the one
			// the player saw.
			for (RowWork const& row : work)
			{
				DeclaredSetting const& declared = row.setting->row;
				StoredKey const now = ReadSettingFromDocument(declared, loaded).key;
				StoredKey const& opened = row.setting->openedFileKey;
				if (now.isPresent != opened.isPresent || now.value != opened.value)
				{
					RowSave& entry = plan.rows[row.entry];
					entry.result = RowSaveResult::ChangedMeanwhile;
					entry.reason = now.value;
					continue;
				}

				if (IsNonAsciiText(declared, row.value) && !loaded.HoldsUtf8())
				{
					RefuseRow(plan, row, DescribeAsciiRefusal(file.name));
				}
			}

			// Every write on a copy, in the order of 6.2: the rows, the switch, then the Required
			// and Hidden keys the file lacks. Those only when something else was written: a file
			// nobody changed keeps its bytes and its time. A refused switch is no part of this
			// save: the window reports it from switchRefusal, as for a DLL without settings, and
			// counts only a switch saved.
			IniDocument edited = loaded;
			bool isChanged = WriteRows(edited, file.name, CreationSource::None, modName, work, plan);
			if (plan.hasSwitch)
			{
				bool isSwitchWritten = false;
				SwitchRefusal const switchRefusal = FoldSwitch(edited, file.bytes, context.shouldBeOn, isSwitchWritten);
				if (switchRefusal != SwitchRefusal::None)
				{
					LeaveOutSwitch(plan, switchRefusal, file.name);
				}

				isChanged = isChanged || isSwitchWritten;
			}

			bool const isSwitchIncluded = plan.hasSwitch;
			if (isChanged)
			{
				AddRequiredKeys(edited, MakeRequiredKeys(declaration, file.name));
			}

			if (!IsReadBack(loaded, edited, work, isSwitchIncluded, context.shouldBeOn))
			{
				RefuseFile(plan, DescribeReadBackRefusal(file.name));
				return;
			}

			// A key removed meanwhile is left alone, unless the keys added above put it back
			// (6.2 rule 8), which the row must then say
			MarkDefaultsPutBack(plan, work, loaded, edited);

			std::vector<PendingEdit> edits = MakeEdits(work, plan, isSwitchIncluded, context.shouldBeOn);

			// The loader ini of a DLL that does not run: edited in place at the close, with the
			// file's Required and Hidden keys. Nothing is queued when every row was someone
			// else's or refused and there is no switch.
			if (isWrittenAtClose)
			{
				if (edits.empty())
				{
					return;
				}

				plan.kind = FileSaveKind::Queue;
				plan.item.targetPath = file.path;
				plan.item.dllPath = context.dllPath;
				plan.item.source = CreationSource::None;
				plan.item.requiredKeys = MakeRequiredKeys(declaration, file.name);
				plan.item.isCreationRequested = false;
				plan.item.edits = std::move(edits);
				return;
			}

			// Written now. The queue's item for the file, when there is one, gets this save's
			// edits in place of its own, so merging it after the write drops a queued value of
			// the same key as held rather than let the close write it back. It is given even
			// when the bytes do not change: a row moved from the queue's value back to the
			// file's writes nothing, but the queued value must still go.
			if (context.queuedItem != nullptr)
			{
				plan.item = *context.queuedItem;
				plan.item.edits = std::move(edits);
			}

			std::string newBytes = edited.Save();
			if (newBytes == file.bytes)
			{
				return;
			}

			plan.kind = FileSaveKind::WriteNow;
			plan.readBytes = file.bytes;
			plan.newBytes = std::move(newBytes);
		}

		/**
		 * Checks a folded switch against sc4pac's copy a creation is made from, and writes it
		 * into the edited copy, when the item carries more than the switch
		 * (IsCarryingMoreThanSwitch). A switch the copy refuses would make the flush give the
		 * copy up for the item's created keys or the switch alone, dropping the rows' changes
		 * beside it (QueueStore.cpp, 6.5), so it is refused here instead: left out of the save,
		 * the copy named, while the rows still make the file from the copy. A switch alone is
		 * not checked: the flush makes its file from the switch alone when the copy will not
		 * take it, and nothing else is lost. True when the switch was checked and goes, so the
		 * read-back covers it.
		 */
		bool FoldSwitchIntoCopy(FileSavePlan& plan, IniDocument& edited, std::vector<RowWork> const& work, PendingItem const& item, SettingsFileFacts const& file, FileSaveContext const& context)
		{
			if (!plan.hasSwitch || item.source != CreationSource::Pacnew || !IsCarryingMoreThanSwitch(work, plan, item, context.queuedItem))
			{
				return false;
			}

			bool isSwitchWritten = false;
			SwitchRefusal const switchRefusal = FoldSwitch(edited, file.pacnewBytes, context.shouldBeOn, isSwitchWritten);
			if (switchRefusal != SwitchRefusal::None)
			{
				LeaveOutSwitch(plan, switchRefusal, PacnewPathOf(file.name));
				return false;
			}

			return true;
		}

		/**
		 * Plans a file that is missing now (6.3): a creation at the close, from sc4pac's copy
		 * when it is usable and the declaration allows it, else from the declaration when it
		 * says CreateFile=Declaration. Without either, a switch still goes alone, as for a DLL
		 * without settings (6.5), so PacnewOnly and Never are kept and the switch is never
		 * lost; the rows fail. Without a switch the file is refused.
		 */
		void PlanMissingFile(FileSavePlan& plan, std::vector<RowWork>& work, std::vector<PageSetting> const& settings, Declaration const& declaration, SettingsFileFacts const& file, FileSaveContext const& context, std::string const& modName)
		{
			// sc4pac's copy loads whenever the editor takes it, as the page reads its values from
			// it then (SettingsPage.cpp). The file is made from it only when it is also usable:
			// for a loader ini no byte order mark may hide its [Admin], which would hide the
			// switch in the file made from it (6.5).
			IniDocument copy;
			bool isCopyLoaded = false;
			if (file.hasPacnew && file.isPacnewRead)
			{
				IniRefusal ignoredRefusal = IniRefusal::None;
				isCopyLoaded = copy.Load(file.pacnewBytes, ignoredRefusal);
			}

			bool const isCopyUsable = isCopyLoaded && (!file.isLoaderIni || IsPacnewUsable(file.pacnewBytes));
			std::string const missingRefusal = file.name + " is missing, and " + modName + " needs the one it ships with.";

			// The same rule the page shows its notes and read-only reasons by (SettingsPage.cpp,
			// ViewFile), so a row the page let the player change is one this can make. Where no
			// settings file may be made, a switch still goes alone, made as step 5's PlanSwitch
			// makes it for a DLL without settings, so a switch comes out the same folded or not
			// (6.5): from a usable copy whatever CreateFile says, as a bare [Admin] file breaks
			// a mod like SC4AutoSave once it is switched on again, else from its edit alone.
			CreationSource source = CreationSource::Edits;
			bool isSwitchAlone = false;
			if (isCopyUsable && declaration.createFile != CreateFileRule::Never)
			{
				source = CreationSource::Pacnew;
			}
			else if (declaration.createFile == CreateFileRule::Declaration)
			{
				source = CreationSource::Declaration;
			}
			else if (plan.hasSwitch)
			{
				source = isCopyUsable ? CreationSource::Pacnew : CreationSource::Edits;
				isSwitchAlone = true;
			}
			else
			{
				RefuseFile(plan, missingRefusal);
				return;
			}

			// Only the queue makes files, as nothing may be created in a Plugins folder while
			// the game runs (6.3)
			if (context.isQueueReadOnly)
			{
				RefuseFile(plan, QUEUE_READ_ONLY_REFUSAL);
				return;
			}

			PendingItem item;
			item.targetPath = file.path;
			item.dllPath = context.dllPath;
			item.source = source;
			if (isSwitchAlone)
			{
				// No settings file may be made now, so every row of the file fails, the host
				// CreateFile row included, and the switch is queued alone. The item keeps no
				// created or required keys of its own: a file made from the switch alone holds
				// nothing else (6.5).
				for (RowSave& row : plan.rows)
				{
					row.result = RowSaveResult::Refused;
					row.reason = missingRefusal;
				}

				// A creation the queue holds for the file already keeps its source, keys and
				// request. A copy that cannot be read for a moment, or is gone now, is no reason
				// to turn it into a creation from its edits: the close makes such a file from the
				// switch alone and drops the queued rows' changes (QueueStore.cpp), while the
				// copy may be back by the close and make the file whole with them.
				PendingItem const* const queued = context.queuedItem;
				if (queued != nullptr && (queued->source == CreationSource::Pacnew || queued->source == CreationSource::Declaration))
				{
					item.source = queued->source;
					item.createdKeys = queued->createdKeys;
					item.requiredKeys = queued->requiredKeys;
					item.isCreationRequested = queued->isCreationRequested;
				}

				// Such a creation carries more than the switch, so the copy is checked for it when
				// it can be now; the edited copy itself is not kept, as no row is written
				if (isCopyUsable)
				{
					IniDocument checkedCopy = copy;
					FoldSwitchIntoCopy(plan, checkedCopy, work, item, file, context);
				}
			}
			else
			{
				// Created keys for a creation from the declaration, and for one from the copy
				// when the declaration may make the file, as the flush's fallback when the copy is
				// gone by the close or cannot give the file (CreateFile, PendingWrites.h). With the
				// required keys they also name every key the mod lets the flush add, so a row with
				// AddKey=no, saved here from a copy that holds its key, never has it added to a
				// file made without it (QueueStore.cpp, CanAddEditKey).
				item.requiredKeys = MakeRequiredKeys(declaration, file.name);
				if (declaration.createFile == CreateFileRule::Declaration)
				{
					item.createdKeys = MakeCreatedKeys(declaration, file.name, isCopyLoaded ? &copy : nullptr);
				}

				item.isCreationRequested = IsCreationRequested(settings, file.path, context.queuedItem);

				// The document the creation starts from, to make the rows' writes on: the copy, or
				// the file the declaration's keys make, named as the page names it
				IniDocument start;
				std::string startName = file.name;
				if (source == CreationSource::Pacnew)
				{
					start = copy;
					startName = PacnewPathOf(file.name);
				}
				else
				{
					// Bytes BuildCreatedFile makes always load: LF endings, no NUL, far under 1 MiB
					IniRefusal ignoredRefusal = IniRefusal::None;
					start.Load(BuildCreatedFile(item, FlushAction::CreateFromDeclaration), ignoredRefusal);
				}

				// A made file holds UTF-8 only when it is copied from a copy holding it; one made
				// from the declaration is plain ASCII (6.2 rule 4)
				bool const canTakeUtf8 = source == CreationSource::Pacnew && copy.HoldsUtf8();
				for (RowWork const& row : work)
				{
					if (IsNonAsciiText(row.setting->row, row.value) && !canTakeUtf8)
					{
						RefuseRow(plan, row, DescribeCreatedAsciiRefusal(file.name, source));
					}
				}

				// The rows, the switch when the copy must take it with them, and the Required and
				// Hidden keys, as the flush will write them. A creation from the declaration takes
				// any switch: its file is clean, and the switch goes into its own [Admin].
				IniDocument edited = start;
				WriteRows(edited, startName, source, modName, work, plan);
				bool const isSwitchChecked = FoldSwitchIntoCopy(plan, edited, work, item, file, context);
				AddRequiredKeys(edited, item.requiredKeys);
				if (!IsReadBack(start, edited, work, isSwitchChecked, context.shouldBeOn))
				{
					RefuseFile(plan, DescribeCreationReadBackRefusal(file.name));
					return;
				}
			}

			// Nothing to create when every row failed, nothing was asked of the host row and
			// there is no switch
			item.edits = MakeEdits(work, plan, plan.hasSwitch, context.shouldBeOn);
			if (item.edits.empty() && !IsCreateFileRowSaved(settings, plan))
			{
				return;
			}

			plan.kind = FileSaveKind::Queue;
			plan.item = std::move(item);
			plan.isCreation = true;
		}
	}

	//// Public API

	FileSavePlan PlanFileSave(std::vector<PageSetting> const& settings, Declaration const& declaration, SettingsFileFacts const& file, FileSaveContext const& context)
	{
		FileSavePlan plan;
		plan.targetPath = file.path;

		// The switch is the loader ini's alone: [Admin] Enabled in any other file is read by
		// nobody, so a switch passed for one is not folded into it
		plan.hasSwitch = context.isSwitchChanged && file.isLoaderIni;

		std::vector<RowWork> work = FindChangedRows(settings, file.path, plan);
		if (plan.rows.empty() && !plan.hasSwitch)
		{
			return plan;
		}

		std::string const modName = FindModName(declaration, context.dllPath);

		// A file that appeared or went while the window was open is not the one the page
		// showed: its rows read other values, and the player chose without seeing them
		if (file.isPresent != context.wasPresentWhenOpened)
		{
			std::string const change = file.isPresent ? " appeared while Mod Options was open." : " was removed while Mod Options was open.";
			RefuseFile(plan, file.name + change + REOPEN_ENDING);
			return plan;
		}

		if (file.isPresent)
		{
			PlanPresentFile(plan, work, declaration, file, context, modName);
		}
		else
		{
			PlanMissingFile(plan, work, settings, declaration, file, context, modName);
		}

		return plan;
	}

	bool IsEditHeldByRow(DeclaredSetting const& row, SettingsFileFacts const& file, std::string_view value)
	{
		// A file that is there is read from itself alone. One that cannot be read, or that the
		// editor refuses, cannot say what it holds, so the edit is kept: at worst it writes
		// what the file holds already.
		ValueReading reading;
		if (file.isPresent)
		{
			IniDocument document;
			IniRefusal refusal = IniRefusal::None;
			if (!file.isRead || !document.Load(file.bytes, refusal))
			{
				return false;
			}

			reading = ReadSettingFromDocument(row, document).reading;
		}
		else
		{
			// A missing file holds what the page shows for it: sc4pac's copy's value whenever the
			// copy loads, else WhenMissing, which is what a creation writes for a row the player
			// left alone (MakeCreatedKeys), so an edit dropped as held still ends where the
			// player left it (G10)
			IniDocument copy;
			IniRefusal refusal = IniRefusal::None;
			bool const isCopyLoaded = file.hasPacnew && file.isPacnewRead && copy.Load(file.pacnewBytes, refusal);
			reading = isCopyLoaded ? ReadSettingFromDocument(row, copy).reading : ReadSettingValue(row, StoredKey(), StoredKey());
		}

		return IsSameSettingValue(row, reading.shownValue, value);
	}

	PendingEdit MakeRowEdit(DeclaredSetting const& row, std::string_view value)
	{
		// The row's own rules go with the edit, so the flush writes it and the merging compares
		// it as the row would, without the declaration
		PendingEdit edit;
		edit.section = row.section;
		edit.key = row.key;
		edit.value = SpellSettingValue(row, value);
		edit.match = row.match;
		edit.comments = row.comments;
		return edit;
	}

	bool AlignQueuedEdits(PendingItem& item, Declaration const& declaration)
	{
		// The created and required keys by the same rule as the edits, as the close writes
		// them into the same file. A created key keeps its own spelling when an edit of the
		// same key gives its value (BuildCreatedFile), so under an older spelling the file
		// would hold the player's value where a MatchCase mod does not look; a required key
		// under an older spelling or match could miss the key the file holds and add a second.
		std::string_view const fileName = FindFileName(item.targetPath);
		bool const isEditChanged = AlignEdits(item.edits, declaration, fileName);
		bool const isCreatedKeyChanged = AlignEdits(item.createdKeys, declaration, fileName);
		bool const isRequiredKeyChanged = AlignEdits(item.requiredKeys, declaration, fileName);
		return isEditChanged || isCreatedKeyChanged || isRequiredKeyChanged;
	}
}
