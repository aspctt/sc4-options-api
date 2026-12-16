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

#include <stddef.h>
#include <stdint.h>

#include <string>
#include <string_view>
#include <vector>

/**
 * An ini file as lines of bytes, read and edited the way docs/mod-options.md 6.2 describes:
 * every byte the editor does not mean to change stays as it was, so comments, blank lines,
 * each line's own ending, a byte order mark and a missing final newline all survive an edit.
 *
 * Nothing here touches a file. The caller reads the bytes, edits them here and writes the
 * result, which keeps every rule testable on bytes in memory (tests/). The helper header
 * include/OptionsAPIModSettings.h reads with the same rules, and tests/ checks that the two
 * agree on every case.
 */
namespace optionsapi
{
	//// Types

	/** Why bytes cannot be read as an ini (6.2 rule 1). */
	enum class IniRefusal : uint32_t
	{
		None,

		// Over MAXIMUM_INI_BYTES
		TooLarge,

		// A UTF-16 byte order mark (FF FE or FE FF), or any NUL byte, which no ini reader of a
		// mod studied can read
		Utf16,
	};

	/** What a line of an ini is (6.2 rule 5). */
	enum class IniLineKind : uint32_t
	{
		Blank,

		// ';' or '#' first after spaces and tabs
		Comment,

		// '[' first after spaces and tabs, with a ']' after it
		Section,

		// A name before the first '=', not empty once trimmed
		Key,

		// Anything else: text without '=', a '[' without ']', or nothing before '='
		Stray,
	};

	/** One line: its text without its ending, its ending, and what the text holds. */
	struct IniLine
	{
		// The bytes of the line without its ending. The first line's text never holds the byte
		// order mark, which the document keeps on its own.
		std::string text;

		// "\r\n", "\n", or nothing for a last line without one. A '\r' that is not right before
		// a '\n' is part of the text.
		std::string ending;

		IniLineKind kind = IniLineKind::Blank;

		// A section line's name: the bytes between '[' and the first ']', not trimmed, and
		// whether anything but spaces and tabs follows that ']'
		std::string sectionName;
		bool hasTextAfterBracket = false;

		// A key line's name, trimmed, and where its value lies in the text: from the first byte
		// after '=' that is no space or tab, up to the last such byte. Both are text's size when
		// the value is empty.
		std::string keyName;
		size_t valueStart = 0;
		size_t valueEnd = 0;

		// Where the line came from: its index in the bytes loaded, or NEW_LINE for a line an
		// edit added. Lets a check prove that an edit changed nothing it did not mean to.
		size_t loadedIndex = 0;

		// Whether an edit replaced this line's value
		bool isValueEdited = false;
	};

	/** How names compare. Comparisons ignore ASCII case unless the row says MatchCase=yes (2.3). */
	enum class NameMatch : uint32_t
	{
		IgnoringCase,
		WithCase,
	};

	/** What a mod's reader does with text after a value (6.2 rule 7, 4.4 CommentsAfterValues). */
	enum class CommentsAfterValues : uint32_t
	{
		// The reader keeps it as part of the value, so an edit replaces it with the value
		Drop,

		// The reader cuts the value at its first ';' or '#', so an edit keeps that comment
		Keep,
	};

	/** What looking for one key found (6.2 rules 5 and 6). */
	enum class IniKeyState : uint32_t
	{
		// The section once, the key once in it
		Found,

		// The section once, without the key
		MissingKey,

		// No section of that name
		MissingSection,

		// A header matches only once trimmed inside its brackets ("[ AutoSave ]"), or has text
		// after its ']' ("[AutoFinance] ; note"). The game ignores both quirks, while DoE's
		// reader does not find such a section at all, so its rows are read-only.
		UnusualHeader,

		// The section twice, or the key twice in it: readers disagree on which counts, so the
		// row is read-only
		DuplicateSection,
		DuplicateKey,
	};

	/** The result of looking for a key. */
	struct IniKeyLookup
	{
		IniKeyState state = IniKeyState::MissingSection;

		// Whether a value was found, and that value trimmed. A reader that ignores duplicates
		// and unusual headers reads the first exact section's first matching key, which is what
		// this holds even when the state says the row is read-only.
		bool hasValue = false;
		std::string value;

		// The line of the key found, or of the first exact section when the key is missing
		size_t line = 0;
	};

	/** What writing one value did, or why it did nothing (6.2 rules 6 to 8). */
	enum class IniWriteResult : uint32_t
	{
		// The value replaced the old one in place
		Changed,

		// The key was added to its section
		AddedKey,

		// The section was appended with the key in it
		AddedSection,

		// The key is missing and the row says AddKey=no
		RefusedMissingKey,

		// The lookup state says the row is read-only
		RefusedUnusualHeader,
		RefusedDuplicateSection,
		RefusedDuplicateKey,

		// The value or a name holds a line break, or has spaces or tabs at either end, which no
		// reader would read back as written
		RefusedText,
	};

	/** How one value is written. */
	struct IniWriteOptions
	{
		NameMatch match = NameMatch::IgnoringCase;
		CommentsAfterValues comments = CommentsAfterValues::Drop;
		bool canAddKey = true;
	};

	/** The result of writing one value. */
	struct IniWrite
	{
		IniWriteResult result = IniWriteResult::Changed;

		// The line written or added
		size_t line = 0;

		// The bytes the edit replaced after '=', for the log: under Drop they may hold a
		// comment the mod has been reading as part of its value
		std::string replacedText;
	};

	/**
	 * Whether what a page shows of a file differs from what the editor found: a byte order mark
	 * in front of a section on the first line, stray lines, or duplicates other than the row's
	 * own. None of them stops a write (6.2 rules 2 and 6); the page reports them.
	 */
	struct IniQuirks
	{
		bool hasMarkBeforeFirstSection = false;
		std::vector<size_t> strayLines;
		std::vector<size_t> duplicateSectionLines;
	};

	/**
	 * An ini as lines. Loading keeps every byte; Save gives back exactly the bytes loaded until
	 * an edit changes them.
	 */
	class IniDocument
	{
	public:
		/**
		 * Reads bytes as an ini. False, with the reason, for bytes the editor refuses
		 * (6.2 rule 1).
		 */
		bool Load(std::string_view bytes, IniRefusal& outRefusal);

		/** The bytes of the document as it is now. */
		std::string Save(void) const;

		/** Whether the bytes began with a UTF-8 byte order mark, which Save keeps (6.2 rule 2). */
		bool HasByteOrderMark(void) const;

		/**
		 * The ending new lines get: the first line's ending, or "\n" when no line has one
		 * (6.2 rule 3).
		 */
		std::string const& GetNewLine(void) const;

		/**
		 * Whether a non-ASCII value may be written: the bytes are valid UTF-8 and hold a byte
		 * order mark or at least one multi-byte sequence (6.2 rule 4).
		 */
		bool HoldsUtf8(void) const;

		/** Whether every byte is part of valid UTF-8. */
		bool IsValidUtf8(void) const;

		size_t CountLines(void) const;
		IniLine const& GetLine(size_t index) const;

		/** Looks for a key in a section (6.2 rules 5 and 6). */
		IniKeyLookup FindKey(std::string_view section, std::string_view key, NameMatch match) const;

		/** What the page reports about the file as a whole. */
		IniQuirks FindQuirks(NameMatch match) const;

		/**
		 * Writes a value: in place when the key is there (rule 7), else adds the key (rule 8),
		 * else refuses with the reason, changing nothing. Writing a value equal to the one there
		 * still rewrites the line, so the caller compares first (rule 8, "unchanged values are
		 * never written").
		 */
		IniWrite WriteValue(std::string_view section, std::string_view key, std::string_view value, IniWriteOptions const& options);

	private:
		std::vector<IniLine> lines;
		bool hasByteOrderMark = false;
		std::string newLine = "\n";
	};

	//// Constants

	// The largest file the editor reads (6.2 rule 1); no mod studied ships one over 8 KiB
	constexpr size_t MAXIMUM_INI_BYTES = 1024 * 1024;

	// IniLine::loadedIndex of a line an edit added. The cast turns -1 into the largest size_t
	// (unsigned conversion wraps), which no line index reaches, as no vector holds that many.
	constexpr size_t NEW_LINE = static_cast<size_t>(-1);

	//// Public API

	/**
	 * Whether bytes are valid UTF-8: no stray continuation bytes, overlong forms,
	 * surrogates or values past U+10FFFF.
	 */
	bool IsValidUtf8(std::string_view bytes);

	/** The bytes with each invalid UTF-8 sequence shown as '?', for the window (6.2 rule 4). */
	std::string ShowAsUtf8(std::string_view bytes);

	/** A value as a reader that cuts comments reads it: up to its first ';' or '#', trimmed. */
	std::string CutComment(std::string_view value);

	/** A value as a row's mod reads it, after the row's comment rule. */
	std::string ReadAsMod(std::string_view value, CommentsAfterValues comments);

	/** Whether two names are equal under a match. */
	bool IsSameName(std::string_view first, std::string_view second, NameMatch match);

	/** Text without spaces and tabs at either end. */
	std::string_view TrimSpaces(std::string_view text);

	/**
	 * Whether an edit changed nothing but what it meant to (6.2 rule 9, after AMF): the edited
	 * document's bytes load again into the same lines, every loaded line is still there in its
	 * order, and each differs only where an edit replaced its value or gave the old last line an
	 * ending, which it may gain only with a line appended after it (rule 3). The byte order
	 * mark is unchanged.
	 */
	bool IsFaithfulEdit(IniDocument const& loaded, IniDocument const& edited);

	/**
	 * Whether the game loads a DLL whose loader ini holds these bytes, read the way its own
	 * loader reads [Admin] Enabled (0x451260, docs/mod-options.md 6.5): the first [Admin]
	 * without case and untrimmed inside, text after its ']' ignored; the first Enabled in it,
	 * trimmed; only ';' lines are comments; a byte order mark hides a section on the first
	 * line; off only for false in any case or exactly 0. No file, no section or no key all load.
	 */
	bool IsEnabledForGame(std::string_view bytes);
}
