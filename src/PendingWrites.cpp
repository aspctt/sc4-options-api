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

#include "PendingWrites.h"

#include <algorithm>
#include <utility>

namespace optionsapi
{
	//// Types

	namespace
	{
		/** A word Pending.ini spells an enum value with. */
		template <typename Value>
		struct SpelledValue
		{
			std::string_view word;
			Value value;
		};

		/** One key line of Pending.ini: its name and its value, both trimmed. */
		struct QueueField
		{
			std::string key;
			std::string value;
		};

		/** One section of Pending.ini: its header's line and name, and its key lines in order. */
		struct QueueBlock
		{
			size_t line = 0;
			std::string name;
			std::vector<QueueField> fields;
		};

		/**
		 * One key of a created file, spelled as it first came, with the value it is
		 * written with.
		 */
		struct CreatedKey
		{
			std::string key;
			std::string value;
		};

		/**
		 * One section of a created file, spelled as its first key gave it, with its keys
		 * in order.
		 */
		struct CreatedSection
		{
			std::string name;
			std::vector<CreatedKey> keys;
		};
	}

	//// Constants

	namespace
	{
		// What a path, section, key or value in Pending.ini may not hold: a line break would
		// split its line, and a NUL would make IniDocument refuse the whole file as UTF-16,
		// losing every item queued. Sized by hand, as a literal holding a NUL ends there.
		constexpr std::string_view LINE_BREAKS_AND_NUL("\r\n\0", 3);

		// Pending.ini's first line, for a player who finds the file
		constexpr std::string_view QUEUE_COMMENT = "; SC4 Options API: changes saved when the game closes. Written by the plugin; do not edit.";

		// Pending.ini's sections: the queue's header once, then each item's [File] with its
		// [Create], [Required] and [Edit] sections after it
		constexpr std::string_view QUEUE_SECTION = "Queue";
		constexpr std::string_view FILE_SECTION = "File";
		constexpr std::string_view CREATE_SECTION = "Create";
		constexpr std::string_view REQUIRED_SECTION = "Required";
		constexpr std::string_view EDIT_SECTION = "Edit";

		// The queue header's one key, and the only format this plugin reads
		constexpr std::string_view FORMAT_FIELD = "Format";
		constexpr std::string_view FORMAT_VERSION = "1";

		// A [File] section's keys
		constexpr std::string_view TARGET_FIELD = "Target";
		constexpr std::string_view DLL_FIELD = "Dll";
		constexpr std::string_view SOURCE_FIELD = "Source";
		constexpr std::string_view CREATION_REQUESTED_FIELD = "CreationRequested";

		// A [Create], [Required] or [Edit] section's keys
		constexpr std::string_view SECTION_FIELD = "Section";
		constexpr std::string_view KEY_FIELD = "Key";
		constexpr std::string_view VALUE_FIELD = "Value";
		constexpr std::string_view MATCH_FIELD = "Match";
		constexpr std::string_view COMMENTS_FIELD = "Comments";

		// The words of each enum and flag Pending.ini holds. Read back ignoring case, as
		// declarations read their words, although the plugin only ever writes these spellings.
		constexpr SpelledValue<bool> YES_NO_WORDS[] = {
			{ "yes", true },
			{ "no", false },
		};

		constexpr SpelledValue<CreationSource> SOURCE_WORDS[] = {
			{ "None", CreationSource::None },
			{ "Pacnew", CreationSource::Pacnew },
			{ "Declaration", CreationSource::Declaration },
			{ "Edits", CreationSource::Edits },
		};

		constexpr SpelledValue<NameMatch> MATCH_WORDS[] = {
			{ "IgnoringCase", NameMatch::IgnoringCase },
			{ "WithCase", NameMatch::WithCase },
		};

		constexpr SpelledValue<CommentsAfterValues> COMMENTS_WORDS[] = {
			{ "Drop", CommentsAfterValues::Drop },
			{ "Keep", CommentsAfterValues::Keep },
		};

		// The first line of a file created from a declaration or from edits alone (6.3), so a
		// player who opens it knows where it came from
		constexpr std::string_view CREATED_FILE_COMMENT = "; Created by SC4 Options API";
	}

	//// Private Functions

	namespace
	{
		/** The word for an enum value, or nothing for a value the table does not hold. */
		template <typename Value, size_t Count>
		std::string_view SpellWord(SpelledValue<Value> const (&words)[Count], Value value)
		{
			for (SpelledValue<Value> const& word : words)
			{
				if (word.value == value)
				{
					return word.word;
				}
			}

			return std::string_view();
		}

		/**
		 * Reads a word ignoring case. False, leaving the value as it was, for one the
		 * table does not hold.
		 */
		template <typename Value, size_t Count>
		bool ReadWord(SpelledValue<Value> const (&words)[Count], std::string_view text, Value& outValue)
		{
			for (SpelledValue<Value> const& word : words)
			{
				if (IsSameName(word.word, text, NameMatch::IgnoringCase))
				{
					outValue = word.value;
					return true;
				}
			}

			return false;
		}

		/**
		 * Whether Pending.ini gives text back as it was written: no line break or NUL, and no
		 * spaces or tabs at either end, which IniDocument trims from every value it reads.
		 */
		bool CanSaveText(std::string_view text)
		{
			return text.find_first_of(LINE_BREAKS_AND_NUL) == std::string_view::npos && TrimSpaces(text).size() == text.size();
		}

		/**
		 * Whether a path, section or key can be saved. Unlike a value it may not be empty:
		 * Load skips an item without a target or DLL and an edit without a section or key, so
		 * an empty one would be lost at the next start rather than given back.
		 */
		bool CanSaveName(std::string_view name)
		{
			return !name.empty() && CanSaveText(name);
		}

		/** Whether an edit can be saved and read back as it is, its two rules included. */
		bool CanSaveEdit(PendingEdit const& edit)
		{
			return CanSaveName(edit.section)
				&& CanSaveName(edit.key)
				&& CanSaveText(edit.value)
				&& !SpellWord(MATCH_WORDS, edit.match).empty()
				&& !SpellWord(COMMENTS_WORDS, edit.comments).empty();
		}

		/**
		 * Whether an item can be saved and read back as it is. A source no word spells would be
		 * saved as an empty Source, which Load skips, so it is refused here with the rest.
		 */
		bool CanSaveItem(PendingItem const& item)
		{
			if (!CanSaveName(item.targetPath) || !CanSaveName(item.dllPath) || SpellWord(SOURCE_WORDS, item.source).empty())
			{
				return false;
			}

			return std::all_of(item.createdKeys.begin(), item.createdKeys.end(), CanSaveEdit)
				&& std::all_of(item.requiredKeys.begin(), item.requiredKeys.end(), CanSaveEdit)
				&& std::all_of(item.edits.begin(), item.edits.end(), CanSaveEdit);
		}

		/**
		 * The index of a target's item, or the queue's size when none is queued. Paths compare
		 * ignoring the case of ASCII letters, since Windows ignores case in paths and one file
		 * reached through two spellings must not get two items. Other letters compare exactly,
		 * as names do; the page builds every path from the game's own folder listing (6.5), so
		 * a file keeps one spelling.
		 */
		size_t FindItem(std::vector<PendingItem> const& items, std::string_view targetPath)
		{
			for (size_t index = 0; index < items.size(); ++index)
			{
				if (IsSameName(items[index].targetPath, targetPath, NameMatch::IgnoringCase))
				{
					return index;
				}
			}

			return items.size();
		}

		/**
		 * Whether an edit is for a key. Sections and keys compare ignoring case whatever the
		 * edit's own match: a declaration never has two rows whose file, section and key differ
		 * only in case, so one key is never queued twice under two spellings.
		 */
		bool IsSameKey(PendingEdit const& edit, std::string_view section, std::string_view key)
		{
			return IsSameName(edit.section, section, NameMatch::IgnoringCase) && IsSameName(edit.key, key, NameMatch::IgnoringCase);
		}

		/**
		 * Puts an edit into a list: in place of the edit of its key, so the list keeps the order
		 * keys were first edited in, or at the end when its key has none (6.3, merging). The
		 * newer edit replaces the older whole, its rules included, as it is what the page wants
		 * now.
		 */
		void PlaceEdit(std::vector<PendingEdit>& edits, PendingEdit const& edit)
		{
			for (PendingEdit& queued : edits)
			{
				if (IsSameKey(queued, edit.section, edit.key))
				{
					queued = edit;
					return;
				}
			}

			edits.push_back(edit);
		}

		/**
		 * Drops an item's edits whose files already hold their values, so writing them
		 * would change nothing.
		 */
		void DropHeldEdits(PendingItem& item, TargetFileState& state)
		{
			std::vector<PendingEdit> kept;
			for (PendingEdit& edit : item.edits)
			{
				if (!state.IsHeldNow(item.targetPath, edit))
				{
					kept.push_back(std::move(edit));
				}
			}

			item.edits = std::move(kept);
		}

		/**
		 * Whether an item has nothing left to do: no edits, and no creation the player asked
		 * for. Created keys alone keep nothing, as a file is created only when the player
		 * changed a row or ticked the creation box (6.3).
		 */
		bool IsLeftEmpty(PendingItem const& item)
		{
			return item.edits.empty() && !item.isCreationRequested;
		}

		/**
		 * Merges an item into a queue's items (6.3, merging), as Add describes. Add runs it on a
		 * copy, so it can refuse the result without having changed the queue.
		 */
		void MergeItem(std::vector<PendingItem>& items, PendingItem const& item, TargetFileState& state)
		{
			// A new target: its edits merged among themselves, so a later edit of a key replaces an
			// earlier one in its place, then kept only when something is left to do. Merging comes
			// first: a key moved away and back within one Accept ends at what the file holds and
			// is dropped, where dropping first would drop the edit back and queue the value the
			// player left.
			size_t const index = FindItem(items, item.targetPath);
			if (index == items.size())
			{
				PendingItem added = item;
				added.edits.clear();
				for (PendingEdit const& edit : item.edits)
				{
					PlaceEdit(added.edits, edit);
				}

				DropHeldEdits(added, state);
				if (!IsLeftEmpty(added))
				{
					items.push_back(std::move(added));
				}

				return;
			}

			// A queued target takes what the page wants now. Its path keeps its first spelling, the
			// same file either way.
			PendingItem& queued = items[index];
			queued.dllPath = item.dllPath;
			queued.source = item.source;
			queued.createdKeys = item.createdKeys;
			queued.requiredKeys = item.requiredKeys;
			queued.isCreationRequested = item.isCreationRequested;
			for (PendingEdit const& edit : item.edits)
			{
				PlaceEdit(queued.edits, edit);
			}

			// Every edit is checked again, not only the new ones: switching a mod back on puts
			// Enabled=true where Enabled=false was, which a missing file already holds, so a
			// creation whose only edit that was goes here (6.3, 6.5)
			DropHeldEdits(queued, state);
			if (IsLeftEmpty(queued))
			{
				// An index is below the vector's size, which a ptrdiff_t holds, so the cast to the
				// iterator's difference type is exact
				items.erase(items.begin() + static_cast<ptrdiff_t>(index));
			}
		}

		/** A section header as Pending.ini and created files write it. */
		std::string MakeHeader(std::string_view section)
		{
			std::string header = "[";
			header.append(section);
			header.push_back(']');
			return header;
		}

		/** Appends one line with an LF ending, which Pending.ini and created files always use. */
		void AppendLine(std::string& text, std::string_view line)
		{
			text.append(line);
			text.push_back('\n');
		}

		/** Appends a key line with no spaces around '=', as every reader reads it. */
		void AppendField(std::string& text, std::string_view key, std::string_view value)
		{
			text.append(key);
			text.push_back('=');
			AppendLine(text, value);
		}

		/**
		 * Appends a section of Pending.ini after a blank line, which sets each one off
		 * from the last.
		 */
		void AppendSection(std::string& text, std::string_view section)
		{
			text.push_back('\n');
			AppendLine(text, MakeHeader(section));
		}

		/** Appends a [Create] or [Edit] section holding one edit. */
		void AppendEdit(std::string& text, std::string_view section, PendingEdit const& edit)
		{
			AppendSection(text, section);
			AppendField(text, SECTION_FIELD, edit.section);
			AppendField(text, KEY_FIELD, edit.key);
			AppendField(text, VALUE_FIELD, edit.value);
			AppendField(text, MATCH_FIELD, SpellWord(MATCH_WORDS, edit.match));
			AppendField(text, COMMENTS_FIELD, SpellWord(COMMENTS_WORDS, edit.comments));
		}

		/** The text of Pending.ini for a queue's items, for Save and for Add's size check. */
		std::string SaveQueue(std::vector<PendingItem> const& items)
		{
			// The queue's header comes first without a blank line; every section after it gets one
			std::string text;
			AppendLine(text, QUEUE_COMMENT);
			AppendLine(text, MakeHeader(QUEUE_SECTION));
			AppendField(text, FORMAT_FIELD, FORMAT_VERSION);

			// Each item's own sections in a fixed order: what the declaration gives it, then what
			// the player chose
			for (PendingItem const& item : items)
			{
				AppendSection(text, FILE_SECTION);
				AppendField(text, TARGET_FIELD, item.targetPath);
				AppendField(text, DLL_FIELD, item.dllPath);
				AppendField(text, SOURCE_FIELD, SpellWord(SOURCE_WORDS, item.source));
				AppendField(text, CREATION_REQUESTED_FIELD, SpellWord(YES_NO_WORDS, item.isCreationRequested));

				for (PendingEdit const& created : item.createdKeys)
				{
					AppendEdit(text, CREATE_SECTION, created);
				}

				for (PendingEdit const& required : item.requiredKeys)
				{
					AppendEdit(text, REQUIRED_SECTION, required);
				}

				for (PendingEdit const& edit : item.edits)
				{
					AppendEdit(text, EDIT_SECTION, edit);
				}
			}

			return text;
		}

		/**
		 * Pending.ini's sections in order, each with its key lines. Lines are walked rather than
		 * looked up with FindKey, since [File], [Create] and [Edit] repeat, which FindKey would
		 * call duplicate sections. Lines before the first header, comments, blank and stray
		 * lines are passed over.
		 */
		std::vector<QueueBlock> ReadBlocks(IniDocument const& document)
		{
			std::vector<QueueBlock> blocks;
			for (size_t index = 0; index < document.CountLines(); ++index)
			{
				IniLine const& line = document.GetLine(index);
				if (line.kind == IniLineKind::Section)
				{
					QueueBlock block;
					block.line = index;
					block.name = line.sectionName;
					blocks.push_back(std::move(block));
					continue;
				}

				if (line.kind != IniLineKind::Key || blocks.empty())
				{
					continue;
				}

				QueueField field;
				field.key = line.keyName;
				field.value = line.text.substr(line.valueStart, line.valueEnd - line.valueStart);
				blocks.back().fields.push_back(std::move(field));
			}

			return blocks;
		}

		/**
		 * A section's value for a key. When the key is there twice the later line wins, as when
		 * lines are read in order. False, leaving the value as it was, when it is not there.
		 */
		bool FindField(QueueBlock const& block, std::string_view key, std::string& outValue)
		{
			bool isFound = false;
			for (QueueField const& field : block.fields)
			{
				if (IsSameName(field.key, key, NameMatch::IgnoringCase))
				{
					outValue = field.value;
					isFound = true;
				}
			}

			return isFound;
		}

		/**
		 * A problem naming a section of Pending.ini that was skipped, its target where it
		 * has one, and why.
		 */
		std::string DescribeSkip(QueueBlock const& block, std::string_view reason)
		{
			// Lines count from 1 for the log, as a text editor counts them
			std::string description = "line ";
			description.append(std::to_string(block.line + 1));
			description.append(": ");
			description.append(MakeHeader(block.name));

			std::string targetPath;
			if (FindField(block, TARGET_FIELD, targetPath) && !targetPath.empty())
			{
				description.append(" for ");
				description.append(targetPath);
			}

			description.append(" skipped: ");
			description.append(reason);
			return description;
		}

		/**
		 * Reads a [File] section into an item without edits. Every key the plugin writes must be
		 * there and readable: an item read in part could create or edit a file the player never
		 * asked for. False, with the reason, when one is not.
		 */
		bool ReadFileBlock(QueueBlock const& block, PendingItem& outItem, std::string_view& outReason)
		{
			if (!FindField(block, TARGET_FIELD, outItem.targetPath) || outItem.targetPath.empty())
			{
				outReason = "it has no Target";
				return false;
			}

			if (!FindField(block, DLL_FIELD, outItem.dllPath) || outItem.dllPath.empty())
			{
				outReason = "it has no Dll";
				return false;
			}

			std::string word;
			if (!FindField(block, SOURCE_FIELD, word) || !ReadWord(SOURCE_WORDS, word, outItem.source))
			{
				outReason = "its Source is not None, Pacnew, Declaration or Edits";
				return false;
			}

			if (!FindField(block, CREATION_REQUESTED_FIELD, word) || !ReadWord(YES_NO_WORDS, word, outItem.isCreationRequested))
			{
				outReason = "its CreationRequested is not yes or no";
				return false;
			}

			return true;
		}

		/**
		 * Reads a [Create], [Required] or [Edit] section. A value may be empty, but its line must
		 * be there: a missing one is a damaged file, and an empty value the player never chose
		 * must not be written for it. False, with the reason, when a key is missing or
		 * unreadable.
		 */
		bool ReadEditBlock(QueueBlock const& block, PendingEdit& outEdit, std::string_view& outReason)
		{
			if (!FindField(block, SECTION_FIELD, outEdit.section) || outEdit.section.empty())
			{
				outReason = "it has no Section";
				return false;
			}

			if (!FindField(block, KEY_FIELD, outEdit.key) || outEdit.key.empty())
			{
				outReason = "it has no Key";
				return false;
			}

			if (!FindField(block, VALUE_FIELD, outEdit.value))
			{
				outReason = "it has no Value";
				return false;
			}

			std::string word;
			if (!FindField(block, MATCH_FIELD, word) || !ReadWord(MATCH_WORDS, word, outEdit.match))
			{
				outReason = "its Match is not IgnoringCase or WithCase";
				return false;
			}

			if (!FindField(block, COMMENTS_FIELD, word) || !ReadWord(COMMENTS_WORDS, word, outEdit.comments))
			{
				outReason = "its Comments is not Drop or Keep";
				return false;
			}

			return true;
		}

		/**
		 * Puts a key into a created file's sections: its section is found ignoring case, else
		 * appended; its key likewise, else appended to that section. A key already there only
		 * takes the new value, keeping the spelling it came with. Sections compare ignoring case
		 * because two headers differing only in case would be a duplicate section to every
		 * reader that ignores case, which makes those rows read-only (6.2 rule 6).
		 */
		void PlaceCreatedKey(std::vector<CreatedSection>& sections, PendingEdit const& edit)
		{
			size_t sectionIndex = 0;
			while (sectionIndex < sections.size() && !IsSameName(sections[sectionIndex].name, edit.section, NameMatch::IgnoringCase))
			{
				++sectionIndex;
			}

			if (sectionIndex == sections.size())
			{
				CreatedSection section;
				section.name = edit.section;
				sections.push_back(std::move(section));
			}

			std::vector<CreatedKey>& keys = sections[sectionIndex].keys;
			for (CreatedKey& created : keys)
			{
				if (IsSameName(created.key, edit.key, NameMatch::IgnoringCase))
				{
					created.value = edit.value;
					return;
				}
			}

			keys.push_back({ edit.key, edit.value });
		}

		/**
		 * Whether a created file's sections hold a key already, compared ignoring case as
		 * PlaceCreatedKey places them, so a required key never adds a second spelling of one.
		 */
		bool HasCreatedKey(std::vector<CreatedSection> const& sections, PendingEdit const& edit)
		{
			for (CreatedSection const& section : sections)
			{
				if (!IsSameName(section.name, edit.section, NameMatch::IgnoringCase))
				{
					continue;
				}

				// PlaceCreatedKey keeps one section a name, so this is the only one to look in
				for (CreatedKey const& created : section.keys)
				{
					if (IsSameName(created.key, edit.key, NameMatch::IgnoringCase))
					{
						return true;
					}
				}

				return false;
			}

			return false;
		}

		/** Whether a write result changed the document. */
		bool IsWritten(IniWriteResult result)
		{
			return result == IniWriteResult::Changed || result == IniWriteResult::AddedKey || result == IniWriteResult::AddedSection;
		}
	}

	//// Public API

	bool PendingWrites::Add(PendingItem const& item, TargetFileState& state)
	{
		if (!CanSaveItem(item))
		{
			return false;
		}

		// Merged into a copy first, so a queue too large for Pending.ini is refused here, the
		// queue left as it was: Load refuses such a file whole, which would lose every queued
		// item at the next start (after a crash, the case Pending.ini is kept for) rather than
		// this one Accept. Only the 400-row, 1024-byte limits of several declarations together
		// come near it. The copy costs little next to the Accept that asks for it.
		std::vector<PendingItem> merged = items;
		MergeItem(merged, item, state);
		if (SaveQueue(merged).size() > MAXIMUM_INI_BYTES)
		{
			return false;
		}

		items = std::move(merged);
		return true;
	}

	void PendingWrites::Prune(TargetFileState& state)
	{
		for (PendingItem& item : items)
		{
			DropHeldEdits(item, state);
		}

		std::erase_if(items, IsLeftEmpty);
	}

	bool PendingWrites::Remove(std::string_view targetPath)
	{
		size_t const index = FindItem(items, targetPath);
		if (index == items.size())
		{
			return false;
		}

		// An index is below the vector's size, which a ptrdiff_t holds, so the cast is exact
		items.erase(items.begin() + static_cast<ptrdiff_t>(index));
		return true;
	}

	std::vector<PendingItem> const& PendingWrites::GetItems(void) const
	{
		return items;
	}

	bool PendingWrites::IsEmpty(void) const
	{
		return items.empty();
	}

	bool PendingWrites::FindQueuedValue(std::string_view targetPath, std::string_view section, std::string_view key, std::string& outValue) const
	{
		size_t const index = FindItem(items, targetPath);
		if (index == items.size())
		{
			return false;
		}

		// The edits only: a created key holds what the page shows already for the missing file
		// (TargetFileState), and a required key never changes a value the file holds, so only
		// a change the player made is shown over the file
		for (PendingEdit const& edit : items[index].edits)
		{
			if (IsSameKey(edit, section, key))
			{
				outValue = edit.value;
				return true;
			}
		}

		return false;
	}

	std::string PendingWrites::Save(void) const
	{
		return SaveQueue(items);
	}

	bool PendingWrites::Load(std::string_view bytes, std::vector<std::string>& outProblems)
	{
		// A refused load leaves an empty queue rather than the one before, so nothing flushes
		// items that were not read from these bytes
		items.clear();
		outProblems.clear();

		IniDocument document;
		IniRefusal refusal = IniRefusal::None;
		if (!document.Load(bytes, refusal))
		{
			outProblems.push_back(refusal == IniRefusal::TooLarge ? "Pending.ini is over 1 MiB, so it was not read" : "Pending.ini holds UTF-16 or NUL bytes, so it was not read");
			return false;
		}

		// Only a file that says it is this plugin's queue, in the one format it knows, is read:
		// any other is not one this plugin wrote, or one a later version wrote differently
		std::vector<QueueBlock> const blocks = ReadBlocks(document);
		std::string format;
		bool const isQueue = !blocks.empty()
			&& IsSameName(blocks.front().name, QUEUE_SECTION, NameMatch::IgnoringCase)
			&& FindField(blocks.front(), FORMAT_FIELD, format)
			&& format == FORMAT_VERSION;
		if (!isQueue)
		{
			outProblems.push_back("Pending.ini does not start with [Queue] and Format=1, so it was not read");
			return false;
		}

		// Whether the last [File] was skipped, so its [Create], [Required] and [Edit] sections
		// go with it without a problem of their own
		bool isInSkippedItem = false;

		// The block of each item's [File], by the item's index, to name an item dropped below
		std::vector<size_t> itemBlocks;
		for (size_t index = 1; index < blocks.size(); ++index)
		{
			QueueBlock const& block = blocks[index];
			std::string_view reason;
			if (IsSameName(block.name, FILE_SECTION, NameMatch::IgnoringCase))
			{
				PendingItem item;
				bool const isRead = ReadFileBlock(block, item, reason);

				// The plugin writes one item a target, so a second is a damaged file; the first
				// is kept, as the one written first
				bool const isDuplicate = isRead && FindItem(items, item.targetPath) != items.size();
				if (isDuplicate)
				{
					reason = "its Target has an item above already";
				}

				isInSkippedItem = !isRead || isDuplicate;
				if (isInSkippedItem)
				{
					outProblems.push_back(DescribeSkip(block, reason));
					continue;
				}

				items.push_back(std::move(item));
				itemBlocks.push_back(index);
				continue;
			}

			// Any other section, a second [Queue] included, is skipped on its own: the [Create],
			// [Required] and [Edit] sections after it still belong to the [File] above it
			bool const isCreate = IsSameName(block.name, CREATE_SECTION, NameMatch::IgnoringCase);
			bool const isRequired = IsSameName(block.name, REQUIRED_SECTION, NameMatch::IgnoringCase);
			bool const isEdit = IsSameName(block.name, EDIT_SECTION, NameMatch::IgnoringCase);
			if (!isCreate && !isRequired && !isEdit)
			{
				outProblems.push_back(DescribeSkip(block, "Pending.ini has no such section here"));
				continue;
			}

			if (isInSkippedItem)
			{
				continue;
			}

			if (items.empty())
			{
				outProblems.push_back(DescribeSkip(block, "it is not under a [File]"));
				continue;
			}

			PendingEdit edit;
			if (!ReadEditBlock(block, edit, reason))
			{
				outProblems.push_back(DescribeSkip(block, reason));
				continue;
			}

			// Edits are merged as Add merges them, so a damaged file holding one key twice still
			// gives one edit a key; created and required keys are the declaration's, kept as
			// written
			if (isCreate)
			{
				items.back().createdKeys.push_back(std::move(edit));
			}
			else if (isRequired)
			{
				items.back().requiredKeys.push_back(std::move(edit));
			}
			else
			{
				PlaceEdit(items.back().edits, edit);
			}
		}

		// An item left with no edits once its damaged parts were skipped, and with no creation
		// request, has nothing left that the player asked for, and Add would not have kept it.
		// Flushed, it would create a file from created keys alone, or a loader ini holding only
		// its comment line, which the player never asked for (6.3). So it goes too, named by
		// its [File] line after the problems above.
		for (size_t itemIndex = 0; itemIndex < items.size(); ++itemIndex)
		{
			if (IsLeftEmpty(items[itemIndex]))
			{
				outProblems.push_back(DescribeSkip(blocks[itemBlocks[itemIndex]], "it has no edits and no creation request"));
			}
		}

		std::erase_if(items, IsLeftEmpty);
		return true;
	}

	size_t CountItemChanges(PendingItem const& item)
	{
		// A creation asked for alone is one change; beside edits it is part of them, as the
		// file they go into is made anyway
		if (item.edits.empty() && item.isCreationRequested)
		{
			return 1;
		}

		return item.edits.size();
	}

	FlushAction PlanFlush(PendingItem const& item, FlushFacts const& facts)
	{
		// The order of 6.3 (G11): a DLL gone drops the item whatever else holds, and a target
		// that exists now (the player renamed X_sc4pacnew.ini, as sc4pac's notes ask) is edited
		// in place whatever the item meant to create it from
		if (!facts.isDllPresent)
		{
			return FlushAction::DropDllGone;
		}

		if (facts.isTargetPresent)
		{
			return FlushAction::EditInPlace;
		}

		switch (item.source)
		{
		case CreationSource::None:
			return FlushAction::DropSourceGone;

		case CreationSource::Pacnew:
			if (facts.isPacnewPresent)
			{
				return FlushAction::CreateFromPacnew;
			}

			// The copy is gone (an sc4pac update or uninstall): the declaration's keys are the
			// fallback, which the page kept only when the declaration may create the file
			return item.createdKeys.empty() ? FlushAction::DropSourceGone : FlushAction::CreateFromDeclaration;

		case CreationSource::Declaration:
			return FlushAction::CreateFromDeclaration;

		case CreationSource::Edits:
			return FlushAction::CreateFromEdits;
		}

		// A source no enumerator names has nothing to create from
		return FlushAction::DropSourceGone;
	}

	std::string BuildCreatedFile(PendingItem const& item, FlushAction action)
	{
		if (action != FlushAction::CreateFromDeclaration && action != FlushAction::CreateFromEdits)
		{
			return std::string();
		}

		// A creation from edits writes the edits alone, even if the item holds created or
		// required keys: that source is for mods whose declaration may not create the file
		// (PacnewOnly and Never), which get [Admin] and Enabled=false and nothing more, as the
		// file is their loader ini (6.5)
		std::vector<CreatedSection> sections;
		if (action == FlushAction::CreateFromDeclaration)
		{
			for (PendingEdit const& created : item.createdKeys)
			{
				PlaceCreatedKey(sections, created);
			}
		}

		for (PendingEdit const& edit : item.edits)
		{
			PlaceCreatedKey(sections, edit);
		}

		// Required keys last, and only where neither a created key nor an edit gave the key, so
		// they never change a value the file is made with, as they never change one a file
		// holds (6.2 rule 8). Created keys normally list every row, so this adds a key only
		// when they do not.
		if (action == FlushAction::CreateFromDeclaration)
		{
			for (PendingEdit const& required : item.requiredKeys)
			{
				if (!HasCreatedKey(sections, required))
				{
					PlaceCreatedKey(sections, required);
				}
			}
		}

		// A blank line sets each section off from the one before, but not the first from the
		// comment, which belongs to the whole file
		std::string text;
		AppendLine(text, CREATED_FILE_COMMENT);
		for (size_t index = 0; index < sections.size(); ++index)
		{
			if (index > 0)
			{
				text.push_back('\n');
			}

			AppendLine(text, MakeHeader(sections[index].name));
			for (CreatedKey const& created : sections[index].keys)
			{
				AppendField(text, created.key, created.value);
			}
		}

		return text;
	}

	bool ApplyPendingEdits(IniDocument& document, PendingItem const& item, RefusedWrites& outRefused)
	{
		outRefused.edits.clear();
		outRefused.requiredKeys.clear();
		for (size_t index = 0; index < item.edits.size(); ++index)
		{
			PendingEdit const& edit = item.edits[index];

			// Unchanged values are never written (6.2 rule 8), so a file the mod watches keeps
			// its time, and a comment after a value the mod reads past stays. The value is
			// compared as the row's reader reads it: under Drop "30 ; note" is not "30", and
			// writing it repairs the line.
			IniKeyLookup const lookup = document.FindKey(edit.section, edit.key, edit.match);
			if (lookup.state == IniKeyState::Found && ReadAsMod(lookup.value, edit.comments) == edit.value)
			{
				continue;
			}

			// Missing keys are always added: an edit carries no AddKey rule, so a row with
			// AddKey=no must not queue an edit for a key its file lacks, and the queue's flush
			// drops one whose key went missing since before it gets here (QueueStore.cpp,
			// CanAddEditKey)
			IniWriteOptions const options = { .match = edit.match, .comments = edit.comments, .canAddKey = true };
			if (!IsWritten(document.WriteValue(edit.section, edit.key, edit.value, options).result))
			{
				outRefused.edits.push_back(index);
			}
		}

		// Required and Hidden keys the file lacks, after the edits, so an edit of the same key
		// has added it with the player's value already (6.2 rule 8). The item is a write of its
		// file, so they are added even when every edit found its value there: a creation request
		// has no edits at all, and repairing a partial file is what it asks for. A key the file
		// holds keeps its value, whatever it is. A read-only state (an unusual header, a
		// duplicate) is left alone rather than refused: the page shows that row read-only with
		// its reason already, and the key is not missing to every reader.
		for (size_t index = 0; index < item.requiredKeys.size(); ++index)
		{
			PendingEdit const& required = item.requiredKeys[index];
			IniKeyState const state = document.FindKey(required.section, required.key, required.match).state;
			if (state != IniKeyState::MissingKey && state != IniKeyState::MissingSection)
			{
				continue;
			}

			IniWriteOptions const options = { .match = required.match, .comments = required.comments, .canAddKey = true };
			if (!IsWritten(document.WriteValue(required.section, required.key, required.value, options).result))
			{
				outRefused.requiredKeys.push_back(index);
			}
		}

		return outRefused.edits.empty() && outRefused.requiredKeys.empty();
	}
}
