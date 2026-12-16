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

#include "IniDocument.h"

#include <algorithm>
#include <set>
#include <utility>

namespace optionsapi
{
	//// Constants

	namespace
	{
		// The UTF-8 byte order mark, kept on its own (6.2 rule 2), and the two UTF-16 ones,
		// which the editor refuses (6.2 rule 1)
		constexpr std::string_view UTF8_MARK = "\xEF\xBB\xBF";
		constexpr std::string_view UTF16_LITTLE_ENDIAN_MARK = "\xFF\xFE";
		constexpr std::string_view UTF16_BIG_ENDIAN_MARK = "\xFE\xFF";

		// What trimming removes: spaces and tabs only, so a lone '\r' stays part of the text
		constexpr std::string_view SPACES_AND_TABS = " \t";

		// What a name or value written may not hold: a line break would split its line, and a
		// NUL would make the file one Load refuses as UTF-16. Sized by hand, as a literal
		// holding a NUL would otherwise end there.
		constexpr std::string_view LINE_BREAKS_AND_NUL("\r\n\0", 3);

		// Where a comment after a value starts, for a reader that cuts comments
		constexpr std::string_view COMMENT_STARTS = ";#";

		// The bounds of UTF-8's bytes: a continuation byte's range, which the second byte of
		// some sequences narrows, and the first byte that is not ASCII
		constexpr unsigned char CONTINUATION_LOWEST = 0x80;
		constexpr unsigned char CONTINUATION_HIGHEST = 0xBF;
		constexpr unsigned char FIRST_NON_ASCII = 0x80;

		// What the game's loader looks for in a DLL's ini (6.5), compared ignoring case
		constexpr std::string_view ADMIN_SECTION = "admin";
		constexpr std::string_view ENABLED_KEY = "enabled";
		constexpr std::string_view OFF_WORD = "false";
		constexpr std::string_view OFF_NUMBER = "0";
	}

	//// Private Functions

	namespace
	{
		/** An ASCII letter in lower case, any other byte as it is. */
		char FoldCase(char character)
		{
			if (character < 'A' || character > 'Z')
			{
				return character;
			}

			// An upper-case ASCII letter plus the distance to lower case is again a letter, so
			// the cast back to char is exact
			return static_cast<char>(character + ('a' - 'A'));
		}

		/**
		 * A name with its ASCII letters in lower case, the form names are kept in to find
		 * duplicates ignoring case.
		 */
		std::string FoldName(std::string_view name)
		{
			std::string folded(name);
			for (char& character : folded)
			{
				character = FoldCase(character);
			}

			return folded;
		}

		/**
		 * The length of the valid UTF-8 sequence that starts at a position, or 0 when none does.
		 * The first byte gives the length; after E0, ED, F0 and F4 the second byte's range is
		 * narrower than a continuation byte's, which is what rules out overlong forms,
		 * surrogates (ED A0 to ED BF) and values past U+10FFFF (F4 90 and up).
		 */
		size_t MeasureUtf8Sequence(std::string_view bytes, size_t position)
		{
			// Read as a number from 0 to 255, since char is signed with both compilers
			unsigned char const first = static_cast<unsigned char>(bytes[position]);
			if (first < FIRST_NON_ASCII)
			{
				return 1;
			}

			size_t length = 0;
			unsigned char secondLowest = CONTINUATION_LOWEST;
			unsigned char secondHighest = CONTINUATION_HIGHEST;
			if (first >= 0xC2 && first <= 0xDF)
			{
				length = 2;
			}
			else if (first == 0xE0)
			{
				length = 3;
				secondLowest = 0xA0;
			}
			else if (first == 0xED)
			{
				length = 3;
				secondHighest = 0x9F;
			}
			else if (first >= 0xE1 && first <= 0xEF)
			{
				length = 3;
			}
			else if (first == 0xF0)
			{
				length = 4;
				secondLowest = 0x90;
			}
			else if (first == 0xF4)
			{
				length = 4;
				secondHighest = 0x8F;
			}
			else if (first >= 0xF1 && first <= 0xF3)
			{
				length = 4;
			}
			else
			{
				// A continuation byte with nothing before it, C0 and C1 (always overlong), or F5
				// and up (past U+10FFFF)
				return 0;
			}

			if (bytes.size() - position < length)
			{
				return 0;
			}

			for (size_t offset = 1; offset < length; ++offset)
			{
				// Read as a number from 0 to 255, as the first byte is, since char is signed
				unsigned char const byte = static_cast<unsigned char>(bytes[position + offset]);
				unsigned char const lowest = offset == 1 ? secondLowest : CONTINUATION_LOWEST;
				unsigned char const highest = offset == 1 ? secondHighest : CONTINUATION_HIGHEST;
				if (byte < lowest || byte > highest)
				{
					return 0;
				}
			}

			return length;
		}

		/** Fills in what a line's text holds (6.2 rule 5), from its text alone. */
		void ClassifyLine(IniLine& line)
		{
			// A line classified again after an edit must not keep what its old text held
			line.sectionName.clear();
			line.hasTextAfterBracket = false;
			line.keyName.clear();
			line.valueStart = 0;
			line.valueEnd = 0;

			std::string_view const text = line.text;
			size_t const first = text.find_first_not_of(SPACES_AND_TABS);
			if (first == std::string_view::npos)
			{
				line.kind = IniLineKind::Blank;
				return;
			}

			// A comment wins over everything after it, '=' included: "# Key=z" is no key
			if (text[first] == ';' || text[first] == '#')
			{
				line.kind = IniLineKind::Comment;
				return;
			}

			// A header's name is not trimmed inside its brackets, so "[ Sec ]" can be told from
			// "[Sec]" (6.2 rule 5). A '[' with no ']' after it is neither a header nor a key,
			// even with an '=' in it.
			if (text[first] == '[')
			{
				size_t const close = text.find(']', first + 1);
				if (close == std::string_view::npos)
				{
					line.kind = IniLineKind::Stray;
					return;
				}

				line.kind = IniLineKind::Section;
				line.sectionName = text.substr(first + 1, close - first - 1);
				line.hasTextAfterBracket = !TrimSpaces(text.substr(close + 1)).empty();
				return;
			}

			size_t const equals = text.find('=');
			if (equals == std::string_view::npos || TrimSpaces(text.substr(0, equals)).empty())
			{
				line.kind = IniLineKind::Stray;
				return;
			}

			line.kind = IniLineKind::Key;
			line.keyName = TrimSpaces(text.substr(0, equals));

			// An empty value lies at the end of the text, where writing one appends it
			size_t const valueStart = text.find_first_not_of(SPACES_AND_TABS, equals + 1);
			if (valueStart == std::string_view::npos)
			{
				line.valueStart = text.size();
				line.valueEnd = text.size();
				return;
			}

			line.valueStart = valueStart;
			line.valueEnd = text.find_last_not_of(SPACES_AND_TABS) + 1;
		}

		/** A line an edit adds, with the document's new-line ending. */
		IniLine MakeAddedLine(std::string text, std::string const& ending)
		{
			IniLine line;
			line.text = std::move(text);
			line.ending = ending;
			line.loadedIndex = NEW_LINE;
			ClassifyLine(line);
			return line;
		}

		/** The text of a key line an edit adds: no spaces around '=', as every reader reads it. */
		std::string MakeKeyText(std::string_view key, std::string_view value)
		{
			std::string text(key);
			text.push_back('=');
			text.append(value);
			return text;
		}

		/**
		 * Gives the document's last line the new-line ending when it has none, so a line
		 * can follow it (6.2 rule 3).
		 */
		void EndLastLine(std::vector<IniLine>& lines, std::string const& newLine)
		{
			if (lines.empty() || !lines.back().ending.empty())
			{
				return;
			}

			lines.back().ending = newLine;
		}

		/**
		 * Whether a header is the section's exact one: the same name untrimmed, nothing
		 * after its ']'.
		 */
		bool IsExactHeader(IniLine const& line, std::string_view section, NameMatch match)
		{
			return line.kind == IniLineKind::Section && !line.hasTextAfterBracket && IsSameName(line.sectionName, section, match);
		}

		/**
		 * Whether a comment line comments the key out, such as ";MaxFPS=0", "; MaxFPS = 0" or
		 * "#MaxFPS=0": after its comment characters and spaces, the key and then '=', with
		 * only spaces or tabs between them (6.2 rule 8).
		 */
		bool IsCommentedOutKey(IniLine const& line, std::string_view key, NameMatch match)
		{
			if (line.kind != IniLineKind::Comment)
			{
				return false;
			}

			std::string_view text = line.text;
			text = text.substr(std::min(text.find_first_not_of(SPACES_AND_TABS), text.size()));
			text = text.substr(std::min(text.find_first_not_of(COMMENT_STARTS), text.size()));
			text = text.substr(std::min(text.find_first_not_of(SPACES_AND_TABS), text.size()));
			if (text.size() < key.size() || !IsSameName(text.substr(0, key.size()), key, match))
			{
				return false;
			}

			// The key must end there: ";MaxFPSLimit=0" does not comment out MaxFPS
			text = text.substr(key.size());
			text = text.substr(std::min(text.find_first_not_of(SPACES_AND_TABS), text.size()));
			return !text.empty() && text[0] == '=';
		}

		/**
		 * The line a missing key goes after (6.2 rule 8): the first line in its section that
		 * comments it out; else the section's last line that is not blank, leaving out a block
		 * of comments that stands right above the next header with a blank line above it, as
		 * that block describes the next section; else the header itself.
		 */
		size_t FindKeyPlace(std::vector<IniLine> const& lines, size_t headerIndex, std::string_view key, NameMatch match)
		{
			// The section runs to the next header of any kind, as keys belong to the nearest
			// header above them
			size_t sectionEnd = headerIndex + 1;
			while (sectionEnd < lines.size() && lines[sectionEnd].kind != IniLineKind::Section)
			{
				++sectionEnd;
			}

			for (size_t index = headerIndex + 1; index < sectionEnd; ++index)
			{
				if (IsCommentedOutKey(lines[index], key, match))
				{
					return index;
				}
			}

			// "[A] x=1 (blank) ; about B [B]" puts the key after x=1, not under the note about
			// B. At the end of the file there is no next header, so only blank lines are
			// passed over and a closing comment stays above the key.
			size_t contentEnd = sectionEnd;
			if (sectionEnd < lines.size())
			{
				size_t blockStart = sectionEnd;
				while (blockStart > headerIndex + 1 && lines[blockStart - 1].kind == IniLineKind::Comment)
				{
					--blockStart;
				}

				bool const hasBlock = blockStart < sectionEnd;
				if (hasBlock && blockStart > headerIndex + 1 && lines[blockStart - 1].kind == IniLineKind::Blank)
				{
					contentEnd = blockStart;
				}
			}

			size_t place = headerIndex;
			for (size_t index = headerIndex + 1; index < contentEnd; ++index)
			{
				if (lines[index].kind != IniLineKind::Blank)
				{
					place = index;
				}
			}

			return place;
		}

		/**
		 * Whether a name or value can be written so that every reader reads it back as written
		 * (6.2 rule 7): no line break or NUL, no spaces or tabs at either end, which readers trim,
		 * and names that cannot be read as another kind of line. Under Keep a value may not hold
		 * ';' or '#', since that row's reader would cut it there.
		 */
		bool CanWriteText(std::string_view section, std::string_view key, std::string_view value, CommentsAfterValues comments)
		{
			for (std::string_view const text : { section, key, value })
			{
				if (text.find_first_of(LINE_BREAKS_AND_NUL) != std::string_view::npos || TrimSpaces(text).size() != text.size())
				{
					return false;
				}
			}

			if (section.empty() || key.empty())
			{
				return false;
			}

			// A ']' would end the header early; an '=' would end the key early; a key starting
			// with ';', '#' or '[' would read back as a comment or a header
			if (section.find(']') != std::string_view::npos || key.find('=') != std::string_view::npos)
			{
				return false;
			}

			if (key[0] == ';' || key[0] == '#' || key[0] == '[')
			{
				return false;
			}

			return comments == CommentsAfterValues::Drop || value.find_first_of(COMMENT_STARTS) == std::string_view::npos;
		}

		/**
		 * Replaces a key line's value in place (6.2 rule 7): every byte before the value stays,
		 * so indentation, the key's spelling and the spaces around '=' do too. Under Keep a
		 * comment after the value follows it again, one space before it when there is a value.
		 */
		IniWrite ReplaceValue(IniLine& line, size_t index, std::string_view value, CommentsAfterValues comments)
		{
			// Built before the text is replaced, since the view points into it
			std::string_view const text = line.text;
			std::string edited(text.substr(0, line.valueStart));
			edited.append(value);
			if (comments == CommentsAfterValues::Keep)
			{
				// Looked for from the value on, so a ';' or '#' in the key's name is no comment
				size_t const commentStart = text.find_first_of(COMMENT_STARTS, line.valueStart);
				if (commentStart != std::string_view::npos)
				{
					// An empty value gets no space: the comment then starts the value region, so
					// the space would join the bytes before the value, and every write of an empty
					// value after a filled one would add one more ("Key= ; c", "Key=  ; c", ...).
					// "Key=; c" reads as empty under Keep all the same.
					if (!value.empty())
					{
						edited.push_back(' ');
					}

					edited.append(text.substr(commentStart));
				}
			}

			IniWrite write;
			write.result = IniWriteResult::Changed;
			write.line = index;
			write.replacedText = text.substr(line.valueStart);

			line.text = std::move(edited);
			line.isValueEdited = true;
			ClassifyLine(line);
			return write;
		}

		/** Adds a missing key to the section whose header is at an index (6.2 rule 8). */
		IniWrite AddKey(std::vector<IniLine>& lines, size_t headerIndex, std::string_view key, std::string_view value, NameMatch match, std::string const& newLine)
		{
			size_t const place = FindKeyPlace(lines, headerIndex, key, match);
			if (place + 1 == lines.size())
			{
				EndLastLine(lines, newLine);
			}

			// A line index is below the vector's size, which a ptrdiff_t holds, so the cast to
			// the iterator's difference type is exact
			lines.insert(lines.begin() + static_cast<ptrdiff_t>(place + 1), MakeAddedLine(MakeKeyText(key, value), newLine));

			IniWrite write;
			write.result = IniWriteResult::AddedKey;
			write.line = place + 1;
			return write;
		}

		/**
		 * Appends a missing section with its key, after a blank line unless one is there
		 * (6.2 rule 8).
		 */
		IniWrite AddSection(std::vector<IniLine>& lines, std::string_view section, std::string_view key, std::string_view value, std::string const& newLine)
		{
			EndLastLine(lines, newLine);
			if (!lines.empty() && lines.back().kind != IniLineKind::Blank)
			{
				lines.push_back(MakeAddedLine(std::string(), newLine));
			}

			std::string header = "[";
			header.append(section);
			header.push_back(']');
			lines.push_back(MakeAddedLine(std::move(header), newLine));
			lines.push_back(MakeAddedLine(MakeKeyText(key, value), newLine));

			IniWrite write;
			write.result = IniWriteResult::AddedSection;
			write.line = lines.size() - 1;
			return write;
		}

		/**
		 * Whether an edited line's text is still the loaded one's: the same, unless an edit
		 * replaced its value, when every byte before the loaded value is. The caller checks the
		 * ending, which depends on the lines around it.
		 */
		bool IsFaithfulText(IniLine const& loadedLine, IniLine const& editedLine)
		{
			if (!editedLine.isValueEdited)
			{
				return editedLine.text == loadedLine.text;
			}

			// Only a key line has a value to replace
			size_t const valueStart = loadedLine.valueStart;
			return loadedLine.kind == IniLineKind::Key
				&& editedLine.text.size() >= valueStart
				&& editedLine.text.compare(0, valueStart, loadedLine.text, 0, valueStart) == 0;
		}
	}

	//// Public API

	bool IniDocument::Load(std::string_view bytes, IniRefusal& outRefusal)
	{
		// A refused load leaves an empty document rather than the one before, so nothing can
		// edit and save lines that were not read from these bytes
		lines.clear();
		hasByteOrderMark = false;
		newLine = "\n";

		if (bytes.size() > MAXIMUM_INI_BYTES)
		{
			outRefusal = IniRefusal::TooLarge;
			return false;
		}

		// UTF-16 holds a NUL in every other byte of ASCII text, and no ini reader of a mod
		// studied reads a file holding one, so any NUL counts as UTF-16
		bool const hasUtf16Mark = bytes.starts_with(UTF16_LITTLE_ENDIAN_MARK) || bytes.starts_with(UTF16_BIG_ENDIAN_MARK);
		if (hasUtf16Mark || bytes.find('\0') != std::string_view::npos)
		{
			outRefusal = IniRefusal::Utf16;
			return false;
		}

		std::string_view rest = bytes;
		if (rest.starts_with(UTF8_MARK))
		{
			hasByteOrderMark = true;
			rest.remove_prefix(UTF8_MARK.size());
		}

		// Split at each '\n'. A '\r' right before it belongs to the ending; any other '\r'
		// stays in the text, so Save gives back every byte. Bytes ending in '\n' have no empty
		// line after it, and a last line without one keeps an empty ending.
		size_t start = 0;
		while (start < rest.size())
		{
			IniLine line;
			size_t const end = rest.find('\n', start);
			if (end == std::string_view::npos)
			{
				line.text = rest.substr(start);
				start = rest.size();
			}
			else
			{
				bool const isCarriageReturnBefore = end > start && rest[end - 1] == '\r';
				size_t const textEnd = isCarriageReturnBefore ? end - 1 : end;
				line.text = rest.substr(start, textEnd - start);
				line.ending = isCarriageReturnBefore ? "\r\n" : "\n";
				start = end + 1;
			}

			line.loadedIndex = lines.size();
			ClassifyLine(line);
			lines.push_back(std::move(line));
		}

		// Lines an edit adds take the file's own ending (6.2 rule 3). Only a last line can lack
		// one, so the first line's is the first found.
		if (!lines.empty() && !lines.front().ending.empty())
		{
			newLine = lines.front().ending;
		}

		outRefusal = IniRefusal::None;
		return true;
	}

	std::string IniDocument::Save(void) const
	{
		std::string bytes;
		if (hasByteOrderMark)
		{
			bytes.append(UTF8_MARK);
		}

		for (IniLine const& line : lines)
		{
			bytes.append(line.text);
			bytes.append(line.ending);
		}

		return bytes;
	}

	bool IniDocument::HasByteOrderMark(void) const
	{
		return hasByteOrderMark;
	}

	std::string const& IniDocument::GetNewLine(void) const
	{
		return newLine;
	}

	bool IniDocument::HoldsUtf8(void) const
	{
		if (!IsValidUtf8())
		{
			return false;
		}

		if (hasByteOrderMark)
		{
			return true;
		}

		// In valid UTF-8 a byte past ASCII is always part of a multi-byte sequence
		for (IniLine const& line : lines)
		{
			for (char const character : line.text)
			{
				// char is signed with both compilers, so the byte is compared as a number from 0
				// to 255; as a char, every byte past ASCII would be negative
				if (static_cast<unsigned char>(character) >= FIRST_NON_ASCII)
				{
					return true;
				}
			}
		}

		return false;
	}

	bool IniDocument::IsValidUtf8(void) const
	{
		// Line by line gives the same answer as the whole: endings are ASCII, so a sequence
		// cut by one is invalid either way. The mark is valid UTF-8 and left out.
		for (IniLine const& line : lines)
		{
			// Qualified, since the member of the same name hides the namespace's function
			if (!optionsapi::IsValidUtf8(line.text))
			{
				return false;
			}
		}

		return true;
	}

	size_t IniDocument::CountLines(void) const
	{
		return lines.size();
	}

	IniLine const& IniDocument::GetLine(size_t index) const
	{
		return lines[index];
	}

	IniKeyLookup IniDocument::FindKey(std::string_view section, std::string_view key, NameMatch match) const
	{
		IniKeyLookup lookup;
		bool hasLooseHeader = false;
		size_t exactHeaderCount = 0;
		size_t firstExactHeader = 0;
		size_t keyCount = 0;
		size_t firstKey = 0;

		// Keys belong to the nearest header above them of any kind, so a loose or another
		// section's header ends the first exact section
		bool isInFirstExactSection = false;
		for (size_t index = 0; index < lines.size(); ++index)
		{
			IniLine const& line = lines[index];
			if (line.kind == IniLineKind::Section)
			{
				isInFirstExactSection = false;
				if (IsExactHeader(line, section, match))
				{
					++exactHeaderCount;
					if (exactHeaderCount == 1)
					{
						firstExactHeader = index;
						isInFirstExactSection = true;
					}
				}
				else if (IsSameName(TrimSpaces(line.sectionName), section, match))
				{
					hasLooseHeader = true;
				}

				continue;
			}

			if (!isInFirstExactSection || line.kind != IniLineKind::Key || !IsSameName(line.keyName, key, match))
			{
				continue;
			}

			// The first one is what a reader ignoring duplicates reads, even when the state
			// below makes the row read-only
			++keyCount;
			if (keyCount == 1)
			{
				firstKey = index;
				lookup.hasValue = true;
				lookup.value = line.text.substr(line.valueStart, line.valueEnd - line.valueStart);
			}
		}

		// The read-only states first: an unusual header hides the section from DoE's reader
		// whatever else holds, and duplicates make readers disagree
		if (hasLooseHeader)
		{
			lookup.state = IniKeyState::UnusualHeader;
		}
		else if (exactHeaderCount == 0)
		{
			lookup.state = IniKeyState::MissingSection;
		}
		else if (exactHeaderCount >= 2)
		{
			lookup.state = IniKeyState::DuplicateSection;
		}
		else if (keyCount == 0)
		{
			lookup.state = IniKeyState::MissingKey;
		}
		else if (keyCount >= 2)
		{
			lookup.state = IniKeyState::DuplicateKey;
		}
		else
		{
			lookup.state = IniKeyState::Found;
		}

		if (keyCount > 0)
		{
			lookup.line = firstKey;
		}
		else if (exactHeaderCount > 0)
		{
			lookup.line = firstExactHeader;
		}

		return lookup;
	}

	IniQuirks IniDocument::FindQuirks(NameMatch match) const
	{
		IniQuirks quirks;
		quirks.hasMarkBeforeFirstSection = hasByteOrderMark && !lines.empty() && lines.front().kind == IniLineKind::Section;

		// Names seen so far, folded under the match, so a file of many sections costs a sorted
		// set rather than a comparison of every pair
		std::set<std::string> seenNames;
		for (size_t index = 0; index < lines.size(); ++index)
		{
			IniLine const& line = lines[index];
			if (line.kind == IniLineKind::Stray)
			{
				quirks.strayLines.push_back(index);
				continue;
			}

			if (line.kind != IniLineKind::Section)
			{
				continue;
			}

			std::string name = match == NameMatch::IgnoringCase ? FoldName(line.sectionName) : line.sectionName;
			bool const isNew = seenNames.insert(std::move(name)).second;
			if (!isNew)
			{
				quirks.duplicateSectionLines.push_back(index);
			}
		}

		return quirks;
	}

	IniWrite IniDocument::WriteValue(std::string_view section, std::string_view key, std::string_view value, IniWriteOptions const& options)
	{
		IniWrite write;
		if (!CanWriteText(section, key, value, options.comments))
		{
			write.result = IniWriteResult::RefusedText;
			return write;
		}

		IniKeyLookup const lookup = FindKey(section, key, options.match);
		if (lookup.state == IniKeyState::UnusualHeader)
		{
			write.result = IniWriteResult::RefusedUnusualHeader;
			return write;
		}

		if (lookup.state == IniKeyState::DuplicateSection)
		{
			write.result = IniWriteResult::RefusedDuplicateSection;
			return write;
		}

		if (lookup.state == IniKeyState::DuplicateKey)
		{
			write.result = IniWriteResult::RefusedDuplicateKey;
			return write;
		}

		if (lookup.state == IniKeyState::Found)
		{
			return ReplaceValue(lines[lookup.line], lookup.line, value, options.comments);
		}

		// What is left is a missing key or section, which only a row that may add keys adds
		if (!options.canAddKey)
		{
			write.result = IniWriteResult::RefusedMissingKey;
			return write;
		}

		if (lookup.state == IniKeyState::MissingKey)
		{
			// A missing key's lookup line is its section's header
			return AddKey(lines, lookup.line, key, value, options.match, newLine);
		}

		// In a file holding only a byte order mark (an empty file saved as UTF-8 with one), the
		// header would land on line 1 right behind the mark, where the game's loader and
		// GetPrivateProfile do not see it (existing-mods.md 4 and 5): an [Admin] written there
		// would leave the DLL on. A blank line first moves the header to line 2 and keeps the
		// mark (6.2 rule 2); AddSection then adds no second one.
		if (lines.empty() && hasByteOrderMark)
		{
			lines.push_back(MakeAddedLine(std::string(), newLine));
		}

		return AddSection(lines, section, key, value, newLine);
	}

	bool IsValidUtf8(std::string_view bytes)
	{
		size_t position = 0;
		while (position < bytes.size())
		{
			size_t const length = MeasureUtf8Sequence(bytes, position);
			if (length == 0)
			{
				return false;
			}

			position += length;
		}

		return true;
	}

	std::string ShowAsUtf8(std::string_view bytes)
	{
		// A byte that starts no valid sequence becomes '?', and the next byte is read afresh,
		// so one bad byte never swallows the valid text after it
		std::string shown;
		shown.reserve(bytes.size());
		size_t position = 0;
		while (position < bytes.size())
		{
			size_t const length = MeasureUtf8Sequence(bytes, position);
			if (length == 0)
			{
				shown.push_back('?');
				++position;
				continue;
			}

			shown.append(bytes.substr(position, length));
			position += length;
		}

		return shown;
	}

	std::string CutComment(std::string_view value)
	{
		return std::string(TrimSpaces(value.substr(0, std::min(value.find_first_of(COMMENT_STARTS), value.size()))));
	}

	std::string ReadAsMod(std::string_view value, CommentsAfterValues comments)
	{
		if (comments == CommentsAfterValues::Keep)
		{
			return CutComment(value);
		}

		// Trimmed under Drop as well, so both rules give a value as FindKey does
		return std::string(TrimSpaces(value));
	}

	bool IsSameName(std::string_view first, std::string_view second, NameMatch match)
	{
		if (match == NameMatch::WithCase)
		{
			return first == second;
		}

		if (first.size() != second.size())
		{
			return false;
		}

		// ASCII letters only: other bytes, UTF-8 included, compare exactly, as every reader
		// that ignores case does
		for (size_t index = 0; index < first.size(); ++index)
		{
			if (FoldCase(first[index]) != FoldCase(second[index]))
			{
				return false;
			}
		}

		return true;
	}

	std::string_view TrimSpaces(std::string_view text)
	{
		size_t const first = text.find_first_not_of(SPACES_AND_TABS);
		if (first == std::string_view::npos)
		{
			return std::string_view();
		}

		size_t const last = text.find_last_not_of(SPACES_AND_TABS);
		return text.substr(first, last - first + 1);
	}

	bool IsFaithfulEdit(IniDocument const& loaded, IniDocument const& edited)
	{
		// The bytes written must read back as the very lines checked here, with the mark the
		// file had; otherwise what is checked is not what the file would hold
		IniDocument reloaded;
		IniRefusal refusal = IniRefusal::None;
		if (!reloaded.Load(edited.Save(), refusal) || reloaded.HasByteOrderMark() != loaded.HasByteOrderMark() || reloaded.CountLines() != edited.CountLines())
		{
			return false;
		}

		for (size_t index = 0; index < edited.CountLines(); ++index)
		{
			IniLine const& line = edited.GetLine(index);
			IniLine const& readBack = reloaded.GetLine(index);
			if (readBack.text != line.text || readBack.ending != line.ending)
			{
				return false;
			}
		}

		// Every loaded line still there, once each and in its order, between the lines added
		size_t nextLoaded = 0;
		for (size_t index = 0; index < edited.CountLines(); ++index)
		{
			IniLine const& line = edited.GetLine(index);
			if (line.loadedIndex == NEW_LINE)
			{
				continue;
			}

			if (line.loadedIndex != nextLoaded || nextLoaded >= loaded.CountLines())
			{
				return false;
			}

			// Each line keeps its ending (6.2 rule 3). Only the last line loads without one, so
			// an empty ending marks it, and it may have gained the file's new-line ending only
			// when a line now follows it: a missing final newline stays missing unless a line is
			// appended. Allowing it alone would pass an in-place edit that wrongly ended the last
			// line.
			IniLine const& loadedLine = loaded.GetLine(nextLoaded);
			bool const hasLineAfter = index + 1 < edited.CountLines();
			bool const isEndingKept = line.ending == loadedLine.ending || (hasLineAfter && loadedLine.ending.empty() && line.ending == loaded.GetNewLine());
			if (!isEndingKept || !IsFaithfulText(loadedLine, line))
			{
				return false;
			}

			++nextLoaded;
		}

		return nextLoaded == loaded.CountLines();
	}

	bool IsEnabledForGame(std::string_view bytes)
	{
		// Whether the lines walked belong to the first [Admin]. Any header after it ends it,
		// and a later [Admin] is never read, as the game's section index keeps the first.
		bool isInAdmin = false;
		size_t start = 0;
		while (start < bytes.size())
		{
			size_t end = bytes.find('\n', start);
			if (end == std::string_view::npos)
			{
				end = bytes.size();
			}

			std::string_view line = bytes.substr(start, end - start);
			start = end + 1;

			// One '\r' before the '\n' is a CRLF ending. A byte order mark is not skipped: it
			// stays in front of the first line, where it hides a header (existing-mods.md 4).
			if (!line.empty() && line.back() == '\r')
			{
				line.remove_suffix(1);
			}

			// An assumption: leading spaces and tabs are passed over before the line is read.
			// The game's line reader (0x91CA15) trims around keys and values, but how it treats
			// an indented header or comment was not read.
			line = line.substr(std::min(line.find_first_not_of(SPACES_AND_TABS), line.size()));

			// Only ';' starts a comment for the game; a '#' line is read like any other
			if (line.empty() || line[0] == ';')
			{
				continue;
			}

			// A header's name is the text between its brackets untrimmed, so "[ Admin ]" is
			// another section, and text after the ']' is ignored
			size_t const close = line[0] == '[' ? line.find(']') : std::string_view::npos;
			if (close != std::string_view::npos)
			{
				if (isInAdmin)
				{
					return true;
				}

				isInAdmin = IsSameName(line.substr(1, close - 1), ADMIN_SECTION, NameMatch::IgnoringCase);
				continue;
			}

			size_t const equals = line.find('=');
			if (!isInAdmin || equals == std::string_view::npos || !IsSameName(TrimSpaces(line.substr(0, equals)), ENABLED_KEY, NameMatch::IgnoringCase))
			{
				continue;
			}

			// The first Enabled decides. Its value is trimmed but not cut at a comment and not
			// unquoted, so "false ; note" and "\"false\"" both leave the DLL on.
			std::string_view const value = TrimSpaces(line.substr(equals + 1));
			bool const isOff = IsSameName(value, OFF_WORD, NameMatch::IgnoringCase) || value == OFF_NUMBER;
			return !isOff;
		}

		// No file, no [Admin] or no Enabled: the game loads the DLL
		return true;
	}
}
