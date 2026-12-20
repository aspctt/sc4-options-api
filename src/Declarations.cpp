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

#include "Declarations.h"
#include "ModOptionsPage.h"
#include "SettingValues.h"

#include <span>
#include <utility>

/*
 * How a declaration is read: the bytes are checked as a whole, split into sections with
 * IniDocument, then the header and each row are read on their own. A problem in the header
 * stops the whole declaration (NotUsed); a problem in a row stops only that row (RowLeftOut),
 * so every row reader below returns false with a FieldError naming the line and field, and
 * the loop in ParseDeclaration turns it into the one problem the row gets.
 */
namespace optionsapi
{
	//// Types

	namespace
	{
		/**
		 * One Field=Value line: the name and value as IniDocument trims them, and the
		 * line counted from 1.
		 */
		struct DeclarationField
		{
			std::string name;
			std::string value;
			size_t line = 0;
		};

		/** One section of a declaration: its header line and the lines under it. */
		struct DeclarationSection
		{
			// The name between the brackets, untrimmed, and whether text follows the ']'
			std::string name;
			bool hasTextAfterBracket = false;

			// The header's line, counted from 1
			size_t line = 0;

			std::vector<DeclarationField> fields;
			std::vector<size_t> strayLines;

			// The first line of the section, its header included, over
			// MAXIMUM_DECLARATION_LINE_BYTES, or 0 when there is none
			size_t longLine = 0;
		};

		/**
		 * A field a section may hold: the kinds of row it applies to, and whether it may
		 * repeat (R in 4.3 and 4.4).
		 */
		struct FieldRule
		{
			std::string_view name;
			uint32_t kinds = 0;
			bool isRepeatable = false;
		};

		/** One word a field may hold, ignoring case, and what it means. */
		template <typename Value>
		struct WordMeaning
		{
			std::string_view word;
			Value value;
		};

		/** Why a field stops its row, or in the header the whole declaration. */
		struct FieldError
		{
			size_t line = 0;
			std::string field;
			std::string message;
		};

		/** What reading one declaration shares between its header and its rows. */
		struct DeclarationReading
		{
			DeclarationSource const& source;
			Declaration& declaration;
			std::vector<DeclarationProblem>& problems;

			// What every storing row starts from: the header's File, Section, Effect,
			// EffectNote, MatchCase, AddKey, Required and CommentsAfterValues, with File
			// defaulting to the DLL's name
			DeclaredSetting rowDefaults;

			// Every ID a valid row header has used. An ID counts as used even when its row is
			// left out later, so a second row with it goes too rather than taking its place.
			std::vector<std::string> usedIds;
		};
	}

	//// Constants

	namespace
	{
		// The header section's name (4.2)
		constexpr std::string_view HEADER_NAME = "OptionsAPI";

		// What an ID and a launch switch are made of, 1 to 64 of them (4.2, 4.4)
		constexpr std::string_view ID_CHARACTERS = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789._-";
		constexpr size_t MAXIMUM_ID_BYTES = 64;

		// The most bytes each text field keeps; longer text is cut, not refused (4.3, 4.4)
		constexpr size_t MAXIMUM_NAME_BYTES = 64;
		constexpr size_t MAXIMUM_DESCRIPTION_BYTES = 600;
		constexpr size_t MAXIMUM_LABEL_BYTES = 200;
		constexpr size_t MAXIMUM_NOTE_BYTES = 600;
		constexpr size_t MAXIMUM_EFFECT_NOTE_BYTES = 200;
		constexpr size_t MAXIMUM_UNIT_BYTES = 24;
		constexpr size_t MAXIMUM_NEEDED_BY_BYTES = 600;
		constexpr size_t MAXIMUM_ITEM_LABEL_BYTES = 200;

		// The most bytes a checkbox word, a choice value or a flag name may have
		constexpr size_t MAXIMUM_WORD_BYTES = 64;

		// How many Choice lines a Choice row needs, how many named values a Number may have,
		// and how many Flag lines a Flags row needs
		constexpr size_t MINIMUM_CHOICES = 2;
		constexpr size_t MAXIMUM_CHOICES = 64;
		constexpr size_t MAXIMUM_NAMED_VALUES = 16;
		constexpr size_t MINIMUM_FLAGS = 1;
		constexpr size_t MAXIMUM_FLAGS = 32;

		// A number row's limits (4.4): its range, its decimal places, and its step count,
		// which the arrows hold as an int (G15)
		constexpr int64_t NUMBER_LIMIT = 2000000000;
		constexpr uint32_t MAXIMUM_DECIMALS = 4;
		constexpr int64_t MAXIMUM_STEPS = 2147483647;

		// Indent steps and a text's MaximumLength
		constexpr uint32_t MAXIMUM_INDENT = 2;
		constexpr uint32_t MINIMUM_TEXT_LENGTH = 1;
		constexpr uint32_t MAXIMUM_TEXT_LENGTH = 1024;

		// The largest whole number a field may hold, so it always fits a uint32_t. Revision
		// takes any of them, so a date and a serial such as 2026121701 read as written (4.1).
		constexpr uint64_t MAXIMUM_WHOLE_NUMBER = 4294967295;

		// A DllSha256 is a SHA-256 in hexadecimal digits
		constexpr size_t SHA256_DIGITS = 64;
		constexpr std::string_view HEXADECIMAL_DIGITS = "0123456789abcdefABCDEF";

		// A version: 1 to 4 parts of 1 to 5 digits, each at most 65535, and what a
		// missing part of each end of a range is (4.3)
		constexpr size_t VERSION_PARTS = 4;
		constexpr size_t MAXIMUM_VERSION_PART_DIGITS = 5;
		constexpr uint32_t MAXIMUM_VERSION_PART = 65535;
		constexpr uint16_t MISSING_MINIMUM_PART = 0;
		constexpr uint16_t MISSING_MAXIMUM_PART = 65535;

		// Printable ASCII without the space, the bytes words and names are made of
		constexpr char FIRST_VISIBLE = 0x21;
		constexpr char LAST_VISIBLE = 0x7E;

		// Where a comment after a value starts, for a reader that cuts comments
		constexpr std::string_view COMMENT_STARTS = ";#";

		// What a Flags separator may not be: a comment start, the '=' of a key line, or
		// the '|' between a flag's name and label
		constexpr std::string_view REFUSED_SEPARATORS = ";#=|";

		// What makes a file name more than a plain name beside the DLL (4.4)
		constexpr std::string_view PATH_CHARACTERS = "\\/:";
		constexpr std::string_view PARENT_FOLDER = "..";

		// What a file name defaults to beside the DLL's name (4.3)
		constexpr std::string_view INI_EXTENSION = ".ini";

		// The fields that give a row's place, in the order a clash with an earlier row is
		// named by: the key first, the part most particular to one row, then the section
		// and the file it shares with others
		constexpr std::string_view PLACE_FIELDS[] = { "Key", "Section", "File" };

		// One bit per kind, for the kinds a field applies to. A SettingKind is a uint32_t
		// from 0 to 6 (ModOptionsPage.h), so the cast to its own underlying type is exact
		// and the shift stays inside 32 bits.
		constexpr uint32_t HEADING_BIT = 1u << static_cast<uint32_t>(SettingKind::Heading);
		constexpr uint32_t NOTE_BIT = 1u << static_cast<uint32_t>(SettingKind::Note);
		constexpr uint32_t CHECKBOX_BIT = 1u << static_cast<uint32_t>(SettingKind::Checkbox);
		constexpr uint32_t CHOICE_BIT = 1u << static_cast<uint32_t>(SettingKind::Choice);
		constexpr uint32_t NUMBER_BIT = 1u << static_cast<uint32_t>(SettingKind::Number);
		constexpr uint32_t TEXT_BIT = 1u << static_cast<uint32_t>(SettingKind::Text);
		constexpr uint32_t FLAGS_BIT = 1u << static_cast<uint32_t>(SettingKind::Flags);
		constexpr uint32_t STORING_KINDS = CHECKBOX_BIT | CHOICE_BIT | NUMBER_BIT | TEXT_BIT | FLAGS_BIT;
		constexpr uint32_t ALL_KINDS = HEADING_BIT | NOTE_BIT | STORING_KINDS;

		// The header's fields (4.3). Kinds do not apply to the header, so each names them all.
		constexpr FieldRule HEADER_FIELDS[] = {
			{ "Format", ALL_KINDS, false },
			{ "Name", ALL_KINDS, false },
			{ "Description", ALL_KINDS, true },
			{ "Dll", ALL_KINDS, false },
			{ "MinimumVersion", ALL_KINDS, false },
			{ "MaximumVersion", ALL_KINDS, false },
			{ "DllSha256", ALL_KINDS, true },
			{ "Revision", ALL_KINDS, false },
			{ "MinimumLevel", ALL_KINDS, false },
			{ "File", ALL_KINDS, false },
			{ "Section", ALL_KINDS, false },
			{ "Effect", ALL_KINDS, false },
			{ "EffectNote", ALL_KINDS, false },
			{ "MatchCase", ALL_KINDS, false },
			{ "AddKey", ALL_KINDS, false },
			{ "Required", ALL_KINDS, false },
			{ "CommentsAfterValues", ALL_KINDS, false },
			{ "FileRequired", ALL_KINDS, false },
			{ "CreateFile", ALL_KINDS, false },
			{ "NeededBy", ALL_KINDS, false },
		};

		// A row's fields and the kinds they apply to (4.4). Label repeats only for a Note,
		// which CheckFieldRules handles on its own.
		constexpr FieldRule ROW_FIELDS[] = {
			{ "Kind", ALL_KINDS, false },
			{ "Label", ALL_KINDS, false },
			{ "Description", ALL_KINDS & ~NOTE_BIT, true },
			{ "File", STORING_KINDS, false },
			{ "Section", STORING_KINDS, false },
			{ "Key", STORING_KINDS, false },
			{ "Default", STORING_KINDS, false },
			{ "WhenMissing", STORING_KINDS, false },
			{ "WhenMissingKey", STORING_KINDS, false },
			{ "Effect", STORING_KINDS, false },
			{ "EffectNote", STORING_KINDS, false },
			{ "EnabledBy", ALL_KINDS, false },
			{ "BlockedByKey", STORING_KINDS, true },
			{ "Indent", ALL_KINDS, false },

			// A Flags row takes none, but one given there leaves the row out rather than being
			// ignored: the mod would run on the switch while the row showed the file's value
			{ "LaunchSwitch", STORING_KINDS, true },
			{ "Hidden", STORING_KINDS, false },
			{ "Required", STORING_KINDS, false },
			{ "AddKey", STORING_KINDS, false },
			{ "MatchCase", STORING_KINDS, false },
			{ "CommentsAfterValues", STORING_KINDS, false },
			{ "MinimumLevel", ALL_KINDS, false },
			{ "On", CHECKBOX_BIT, false },
			{ "Off", CHECKBOX_BIT, false },
			{ "ReadOn", CHECKBOX_BIT, false },
			{ "ReadOff", CHECKBOX_BIT, false },
			{ "Choice", CHOICE_BIT | NUMBER_BIT, true },
			{ "Flag", FLAGS_BIT, true },
			{ "Separator", FLAGS_BIT, false },
			{ "Style", CHOICE_BIT | NUMBER_BIT, false },
			{ "Minimum", NUMBER_BIT, false },
			{ "Maximum", NUMBER_BIT, false },
			{ "Step", NUMBER_BIT, false },
			{ "Decimals", NUMBER_BIT, false },
			{ "Unit", NUMBER_BIT, false },
			{ "MaximumLength", TEXT_BIT, false },
		};

		// The words of each field that takes one, compared ignoring case (4.6)
		constexpr WordMeaning<SettingKind> KIND_WORDS[] = {
			{ "Heading", SettingKind::Heading },
			{ "Note", SettingKind::Note },
			{ "Checkbox", SettingKind::Checkbox },
			{ "Choice", SettingKind::Choice },
			{ "Number", SettingKind::Number },
			{ "Text", SettingKind::Text },
			{ "Flags", SettingKind::Flags },
		};

		constexpr WordMeaning<bool> YES_NO_WORDS[] = {
			{ "yes", true },
			{ "no", false },
		};

		constexpr WordMeaning<CommentsAfterValues> COMMENT_WORDS[] = {
			{ "Drop", CommentsAfterValues::Drop },
			{ "Keep", CommentsAfterValues::Keep },
		};

		constexpr WordMeaning<CreateFileRule> CREATE_FILE_WORDS[] = {
			{ "Declaration", CreateFileRule::Declaration },
			{ "PacnewOnly", CreateFileRule::PacnewOnly },
			{ "Never", CreateFileRule::Never },
		};

		// NextCity is reserved for a later level, which this level reads as NextStart (2.4)
		constexpr WordMeaning<SettingEffect> EFFECT_WORDS[] = {
			{ "NextStart", SettingEffect::NextStart },
			{ "Now", SettingEffect::Now },
			{ "NextCity", SettingEffect::NextStart },
		};

		constexpr WordMeaning<ChoiceStyle> CHOICE_STYLE_WORDS[] = {
			{ "Automatic", ChoiceStyle::Automatic },
			{ "RadioButtons", ChoiceStyle::RadioButtons },
			{ "Dropdown", ChoiceStyle::Dropdown },
		};

		constexpr WordMeaning<NumberStyle> NUMBER_STYLE_WORDS[] = {
			{ "Automatic", NumberStyle::Automatic },
			{ "Slider", NumberStyle::Slider },
			{ "Field", NumberStyle::Field },
		};
	}

	//// Private Functions

	namespace
	{
		/** Adds a problem to the list. */
		void AddProblem(std::vector<DeclarationProblem>& problems, ProblemWeight weight, size_t line, std::string_view field, std::string message)
		{
			problems.push_back({ weight, line, std::string(field), std::move(message) });
		}

		/** Fills a FieldError and gives back false, so a reader can stop with one line. */
		bool Fail(FieldError& error, size_t line, std::string_view field, std::string message)
		{
			error.line = line;
			error.field = std::string(field);
			error.message = std::move(message);
			return false;
		}

		/** Text in single quotes, for a message. */
		std::string Quote(std::string_view text)
		{
			std::string quoted = "'";
			quoted.append(text);
			quoted.push_back('\'');
			return quoted;
		}

		/** Whether a byte is printable ASCII other than the space. */
		bool IsVisible(char character)
		{
			return character >= FIRST_VISIBLE && character <= LAST_VISIBLE;
		}

		/** Whether text holds a ';' or a '#', which a reader that cuts comments would cut at. */
		bool HoldsCommentStart(std::string_view text)
		{
			return text.find_first_of(COMMENT_STARTS) != std::string_view::npos;
		}

		/** The word a value of a field means, ignoring case. False for a word not listed. */
		template <typename Value, size_t Count>
		bool FindWord(WordMeaning<Value> const (&meanings)[Count], std::string_view word, Value& outValue)
		{
			for (WordMeaning<Value> const& meaning : meanings)
			{
				if (IsSameName(meaning.word, word, NameMatch::IgnoringCase))
				{
					outValue = meaning.value;
					return true;
				}
			}

			return false;
		}

		/** A kind's name as a declaration spells it, for messages. */
		std::string_view NameKind(SettingKind kind)
		{
			for (WordMeaning<SettingKind> const& meaning : KIND_WORDS)
			{
				if (meaning.value == kind)
				{
					return meaning.word;
				}
			}

			return std::string_view();
		}

		/** The bit of a kind among a field's kinds, as the constants above build them. */
		uint32_t GetKindBit(SettingKind kind)
		{
			// A SettingKind is a uint32_t from 0 to 6, so the cast to its own underlying type
			// is exact and the shift stays inside 32 bits
			return 1u << static_cast<uint32_t>(kind);
		}

		/** Whether a row of a kind stores a value. */
		bool IsStoring(SettingKind kind)
		{
			return (GetKindBit(kind) & STORING_KINDS) != 0;
		}

		/** Whether text is an ID, or a launch switch's name: 1 to 64 of A-Z a-z 0-9 . _ - (4.2). */
		bool IsValidId(std::string_view text)
		{
			return !text.empty() && text.size() <= MAXIMUM_ID_BYTES && text.find_first_not_of(ID_CHARACTERS) == std::string_view::npos;
		}

		/**
		 * Reads a whole number of digits and nothing else, from 0 to 4294967295. Leading zeros
		 * are fine, however many.
		 */
		bool ParseWholeNumber(std::string_view text, uint32_t& outValue)
		{
			if (text.empty())
			{
				return false;
			}

			// Counted in 64 bits and checked after each digit: a value of at most
			// 4294967295, times 10 plus 9, is far below 2^64, so nothing wraps before the
			// check sees it
			uint64_t value = 0;
			for (char const character : text)
			{
				if (character < '0' || character > '9')
				{
					return false;
				}

				// A digit's distance from '0' is 0 to 9, so the cast is exact
				value = value * 10 + static_cast<uint64_t>(character - '0');
				if (value > MAXIMUM_WHOLE_NUMBER)
				{
					return false;
				}
			}

			// At most 4294967295, checked above, so the cast is exact
			outValue = static_cast<uint32_t>(value);
			return true;
		}

		/**
		 * Reads a MinimumLevel: whether this plugin meets it, and the level when it is a
		 * whole number of at least 1. A level that cannot be read is one the plugin
		 * cannot be sure it meets, so it is not met.
		 */
		bool ReadLevel(DeclarationField const* field, uint32_t pluginLevel, uint32_t& inOutLevel)
		{
			if (field == nullptr)
			{
				return true;
			}

			uint32_t level = 0;
			if (!ParseWholeNumber(field->value, level) || level < 1)
			{
				return false;
			}

			inOutLevel = level;
			return level <= pluginLevel;
		}

		/**
		 * Text cut to at most a number of bytes, on a UTF-8 boundary: the cut moves back
		 * over continuation bytes, so it never splits a character. The declaration was
		 * checked to be valid UTF-8 before anything is cut.
		 */
		std::string CutText(std::string_view text, size_t limit)
		{
			if (text.size() <= limit)
			{
				return std::string(text);
			}

			// Each byte is read as a number from 0 to 255, since char is signed with both
			// compilers: a continuation byte is 10xxxxxx
			size_t cut = limit;
			while (cut > 0 && (static_cast<unsigned char>(text[cut]) & 0xC0) == 0x80)
			{
				--cut;
			}

			return std::string(text.substr(0, cut));
		}

		/**
		 * Whether a file name is a plain name in the DLL's folder: no folder, drive or
		 * parent in it (4.4).
		 */
		bool IsPlainFileName(std::string_view name)
		{
			return !name.empty() && name.find_first_of(PATH_CHARACTERS) == std::string_view::npos && name.find(PARENT_FOLDER) == std::string_view::npos;
		}

		/**
		 * Whether a section name can be written and read back: IniDocument::WriteValue's own
		 * rule, so a row never names a section its edits would be refused for.
		 */
		bool IsWritableSectionName(std::string_view name)
		{
			return !name.empty() && name.find_first_of("]\r\n") == std::string_view::npos && TrimSpaces(name) == name;
		}

		/**
		 * Whether a key name can be written and read back, as IniDocument::WriteValue
		 * checks it.
		 */
		bool IsWritableKeyName(std::string_view name)
		{
			if (name.empty() || name.find_first_of("=\r\n") != std::string_view::npos || TrimSpaces(name) != name)
			{
				return false;
			}

			// A line starting with these is a comment or a section, never a key
			return name[0] != ';' && name[0] != '#' && name[0] != '[';
		}

		/**
		 * Whether text is a checkbox word: 1 to 64 visible ASCII bytes and inner spaces,
		 * without ',', ';' or '#'.
		 */
		bool IsCheckboxWord(std::string_view word)
		{
			if (word.empty() || word.size() > MAXIMUM_WORD_BYTES || word.front() == ' ' || word.back() == ' ')
			{
				return false;
			}

			for (char const character : word)
			{
				bool const isAllowed = (IsVisible(character) || character == ' ') && character != ',' && character != ';' && character != '#';
				if (!isAllowed)
				{
					return false;
				}
			}

			return true;
		}

		/**
		 * Whether text is a choice value: 1 to 64 printable ASCII bytes without '|' or
		 * ',', and no space at either end.
		 */
		bool IsChoiceValue(std::string_view value)
		{
			if (value.empty() || value.size() > MAXIMUM_WORD_BYTES || value.front() == ' ' || value.back() == ' ')
			{
				return false;
			}

			for (char const character : value)
			{
				bool const isAllowed = (IsVisible(character) || character == ' ') && character != '|' && character != ',';
				if (!isAllowed)
				{
					return false;
				}
			}

			return true;
		}

		/** Whether text is a flag name: 1 to 64 visible ASCII bytes, no '|' or separator. */
		bool IsFlagName(std::string_view name, char separator)
		{
			if (name.empty() || name.size() > MAXIMUM_WORD_BYTES)
			{
				return false;
			}

			for (char const character : name)
			{
				if (!IsVisible(character) || character == '|' || character == separator)
				{
					return false;
				}
			}

			return true;
		}

		/** A file name without its extension: everything before its last '.'. */
		std::string_view RemoveExtension(std::string_view fileName)
		{
			size_t const point = fileName.rfind('.');
			return point == std::string_view::npos ? fileName : fileName.substr(0, point);
		}

		/**
		 * A list split at a separator, each item trimmed. Empty items are kept, so a
		 * caller can refuse them.
		 */
		std::vector<std::string_view> SplitList(std::string_view text, char separator)
		{
			std::vector<std::string_view> items;
			size_t start = 0;
			while (true)
			{
				size_t const end = text.find(separator, start);
				if (end == std::string_view::npos)
				{
					items.push_back(TrimSpaces(text.substr(start)));
					return items;
				}

				items.push_back(TrimSpaces(text.substr(start, end - start)));
				start = end + 1;
			}
		}

		/**
		 * The item of a choice, named value or flag a text names under the row's match,
		 * or null.
		 */
		ChoiceItem const* FindItem(DeclaredSetting const& setting, std::string_view value)
		{
			for (ChoiceItem const& item : setting.items)
			{
				if (IsSameName(item.value, value, setting.match))
				{
					return &item;
				}
			}

			return nullptr;
		}

		/** Whether a word is among a list under a match. */
		bool IsListed(std::vector<std::string> const& words, std::string_view word, NameMatch match)
		{
			for (std::string const& listed : words)
			{
				if (IsSameName(listed, word, match))
				{
					return true;
				}
			}

			return false;
		}

		/** The first field of a section with a name, ignoring case, or null. */
		DeclarationField const* FindField(DeclarationSection const& section, std::string_view name)
		{
			for (DeclarationField const& field : section.fields)
			{
				if (IsSameName(field.name, name, NameMatch::IgnoringCase))
				{
					return &field;
				}
			}

			return nullptr;
		}

		/** Every field of a section with a name, ignoring case, in order. */
		std::vector<DeclarationField const*> FindFields(DeclarationSection const& section, std::string_view name)
		{
			std::vector<DeclarationField const*> found;
			for (DeclarationField const& field : section.fields)
			{
				if (IsSameName(field.name, name, NameMatch::IgnoringCase))
				{
					found.push_back(&field);
				}
			}

			return found;
		}

		/**
		 * The rule for a field's name, ignoring case, or null for a field the section
		 * does not know.
		 */
		FieldRule const* FindRule(std::span<FieldRule const> rules, std::string_view name)
		{
			for (FieldRule const& rule : rules)
			{
				if (IsSameName(rule.name, name, NameMatch::IgnoringCase))
				{
					return &rule;
				}
			}

			return nullptr;
		}

		/**
		 * Checks a section's fields against its rules. An unknown field, or one that does not
		 * apply to the row's kind, is Ignored with a problem of its own. Gives back the first
		 * field that may not repeat but does, at its second line, or null when none does.
		 */
		DeclarationField const* CheckFieldRules(DeclarationSection const& section, std::span<FieldRule const> rules, uint32_t kindBit, bool isNote, std::vector<DeclarationProblem>& problems)
		{
			DeclarationField const* repeated = nullptr;
			for (size_t index = 0; index < section.fields.size(); ++index)
			{
				DeclarationField const& field = section.fields[index];
				FieldRule const* const rule = FindRule(rules, field.name);
				if (rule == nullptr)
				{
					AddProblem(problems, ProblemWeight::Ignored, field.line, field.name, "Unknown field " + field.name + " is ignored.");
					continue;
				}

				if ((rule->kinds & kindBit) == 0)
				{
					std::string message(rule->name);
					message.append(" does not apply to this kind of row and is ignored.");
					AddProblem(problems, ProblemWeight::Ignored, field.line, rule->name, std::move(message));
					continue;
				}

				// A Note's text is a paragraph per Label line (4.4)
				bool const isRepeatable = rule->isRepeatable || (isNote && rule->name == "Label");
				if (isRepeatable || repeated != nullptr)
				{
					continue;
				}

				for (size_t earlier = 0; earlier < index; ++earlier)
				{
					if (IsSameName(section.fields[earlier].name, field.name, NameMatch::IgnoringCase))
					{
						repeated = &field;
						break;
					}
				}
			}

			return repeated;
		}

		/** Reports each stray line of a section, which is ignored (4.6). */
		void ReportStrayLines(DeclarationSection const& section, std::vector<DeclarationProblem>& problems)
		{
			for (size_t const line : section.strayLines)
			{
				AddProblem(problems, ProblemWeight::Ignored, line, std::string_view(), "The line is neither a field, a comment nor a section, and is ignored.");
			}
		}

		/** A text field's value cut to its limit, with a Corrected problem when it was over. */
		std::string ReadText(DeclarationField const& field, std::string_view fieldName, size_t limit, std::vector<DeclarationProblem>& problems)
		{
			std::string text = CutText(field.value, limit);
			if (text.size() < field.value.size())
			{
				std::string message(fieldName);
				message.append(" is " + std::to_string(field.value.size()) + " bytes, over its " + std::to_string(limit) + ", and is cut.");
				AddProblem(problems, ProblemWeight::Corrected, field.line, fieldName, std::move(message));
			}

			return text;
		}

		/**
		 * A repeated text field's lines as paragraphs joined with '\n', cut to its limit
		 * in all.
		 */
		std::string ReadParagraphs(std::vector<DeclarationField const*> const& fields, std::string_view fieldName, size_t limit, std::vector<DeclarationProblem>& problems)
		{
			if (fields.empty())
			{
				return std::string();
			}

			// Joined into one field on the first line, so a cut is reported where the
			// text starts
			DeclarationField joined = *fields[0];
			for (size_t index = 1; index < fields.size(); ++index)
			{
				joined.value.push_back('\n');
				joined.value.append(fields[index]->value);
			}

			return ReadText(joined, fieldName, limit, problems);
		}

		/**
		 * Reads a field of words, leaving the value as it is when the field is not given.
		 * False for a word not listed.
		 */
		template <typename Value, size_t Count>
		bool ReadWord(DeclarationSection const& section, std::string_view fieldName, WordMeaning<Value> const (&meanings)[Count], Value& inOutValue, FieldError& error)
		{
			DeclarationField const* const field = FindField(section, fieldName);
			if (field == nullptr || FindWord(meanings, field->value, inOutValue))
			{
				return true;
			}

			std::string message = Quote(field->value) + " is not a word " + std::string(fieldName) + " takes:";
			for (WordMeaning<Value> const& meaning : meanings)
			{
				message.append(" ");
				message.append(meaning.word);
			}

			message.append(".");
			return Fail(error, field->line, fieldName, std::move(message));
		}

		/**
		 * Reads a field of words that only changes the look or the timing, which an older
		 * plugin may ignore: an unknown word is Ignored and gives the fallback (4.6).
		 */
		template <typename Value, size_t Count>
		void ReadLookWord(DeclarationSection const& section, std::string_view fieldName, WordMeaning<Value> const (&meanings)[Count], Value fallback, Value& outValue, std::vector<DeclarationProblem>& problems)
		{
			DeclarationField const* const field = FindField(section, fieldName);
			if (field == nullptr || FindWord(meanings, field->value, outValue))
			{
				return;
			}

			outValue = fallback;
			AddProblem(problems, ProblemWeight::Ignored, field->line, fieldName, Quote(field->value) + " is not a word this plugin knows for " + std::string(fieldName) + "; the default is used.");
		}

		/**
		 * Reads the fields the header gives every storing row and a row may set for
		 * itself: File, Section, Effect, EffectNote, MatchCase, AddKey, Required and
		 * CommentsAfterValues (4.3). A field the section does not give leaves the value
		 * it had.
		 */
		bool ReadStoringFields(DeclarationSection const& section, DeclaredSetting& setting, std::vector<DeclarationProblem>& problems, FieldError& error)
		{
			DeclarationField const* const file = FindField(section, "File");
			if (file != nullptr)
			{
				if (!IsPlainFileName(file->value))
				{
					return Fail(error, file->line, "File", Quote(file->value) + " is not a plain file name beside the DLL: no '\\', '/', ':' or '..'.");
				}

				setting.file = file->value;
			}

			DeclarationField const* const iniSection = FindField(section, "Section");
			if (iniSection != nullptr)
			{
				if (!IsWritableSectionName(iniSection->value))
				{
					return Fail(error, iniSection->line, "Section", Quote(iniSection->value) + " is not a section name an ini can hold.");
				}

				setting.section = iniSection->value;
			}

			ReadLookWord(section, "Effect", EFFECT_WORDS, SettingEffect::NextStart, setting.effect, problems);

			DeclarationField const* const effectNote = FindField(section, "EffectNote");
			if (effectNote != nullptr)
			{
				setting.effectNote = ReadText(*effectNote, "EffectNote", MAXIMUM_EFFECT_NOTE_BYTES, problems);
			}

			// MatchCase=yes compares with case; AddKey=no never adds a key
			bool isMatchCase = setting.match == NameMatch::WithCase;
			if (!ReadWord(section, "MatchCase", YES_NO_WORDS, isMatchCase, error))
			{
				return false;
			}

			setting.match = isMatchCase ? NameMatch::WithCase : NameMatch::IgnoringCase;
			return ReadWord(section, "AddKey", YES_NO_WORDS, setting.canAddKey, error)
				&& ReadWord(section, "Required", YES_NO_WORDS, setting.isRequired, error)
				&& ReadWord(section, "CommentsAfterValues", COMMENT_WORDS, setting.comments, error);
		}

		/**
		 * Splits a file's lines into sections. False, with the error, for a line before
		 * the header that is not allowed there.
		 */
		bool SplitSections(IniDocument const& document, std::vector<DeclarationSection>& outSections, FieldError& error)
		{
			for (size_t index = 0; index < document.CountLines(); ++index)
			{
				IniLine const& line = document.GetLine(index);
				size_t const lineNumber = index + 1;
				bool const isLong = line.text.size() > MAXIMUM_DECLARATION_LINE_BYTES;
				if (line.kind == IniLineKind::Section)
				{
					outSections.push_back({ line.sectionName, line.hasTextAfterBracket, lineNumber, {}, {}, isLong ? lineNumber : 0 });
					continue;
				}

				// Before the first header only comments and blank lines, which counts as
				// part of the header for the line limit
				if (outSections.empty())
				{
					if (isLong)
					{
						return Fail(error, lineNumber, std::string_view(), "The line is over 4 KiB.");
					}

					if (line.kind == IniLineKind::Key || line.kind == IniLineKind::Stray)
					{
						return Fail(error, lineNumber, std::string_view(), "Only comments and blank lines may come before [OptionsAPI].");
					}

					continue;
				}

				DeclarationSection& section = outSections.back();
				if (isLong && section.longLine == 0)
				{
					section.longLine = lineNumber;
				}

				// The value runs to the line's end, so ';', '#' and quotes are text (4.2)
				if (line.kind == IniLineKind::Key)
				{
					section.fields.push_back({ line.keyName, line.text.substr(line.valueStart, line.valueEnd - line.valueStart), lineNumber });
				}
				else if (line.kind == IniLineKind::Stray)
				{
					section.strayLines.push_back(lineNumber);
				}
			}

			return true;
		}

		/** Reads the header's version range and build hashes (4.3). */
		bool ReadBuilds(DeclarationSection const& header, Declaration& declaration, FieldError& error)
		{
			DeclarationField const* const minimum = FindField(header, "MinimumVersion");
			if (minimum != nullptr)
			{
				if (!ParseFileVersion(minimum->value, MISSING_MINIMUM_PART, declaration.minimumVersion))
				{
					return Fail(error, minimum->line, "MinimumVersion", Quote(minimum->value) + " is not a version a.b.c.d of numbers up to 65535.");
				}

				declaration.hasMinimumVersion = true;
			}

			DeclarationField const* const maximum = FindField(header, "MaximumVersion");
			if (maximum != nullptr)
			{
				if (!ParseFileVersion(maximum->value, MISSING_MAXIMUM_PART, declaration.maximumVersion))
				{
					return Fail(error, maximum->line, "MaximumVersion", Quote(maximum->value) + " is not a version a.b.c.d of numbers up to 65535.");
				}

				declaration.hasMaximumVersion = true;
			}

			// Stored in lower case, so a DLL's hash compares the same in either case
			for (DeclarationField const* const hash : FindFields(header, "DllSha256"))
			{
				if (hash->value.size() != SHA256_DIGITS || hash->value.find_first_not_of(HEXADECIMAL_DIGITS) != std::string::npos)
				{
					return Fail(error, hash->line, "DllSha256", Quote(hash->value) + " is not 64 hexadecimal digits.");
				}

				std::string lowered = hash->value;
				for (char& character : lowered)
				{
					if (character >= 'A' && character <= 'F')
					{
						// An upper-case hexadecimal letter plus the distance to lower
						// case is again a letter, so the cast back to char is exact
						character = static_cast<char>(character + ('a' - 'A'));
					}
				}

				declaration.dllSha256.push_back(lowered);
			}

			return true;
		}

		/**
		 * Reads the [OptionsAPI] section (4.3). False, with the error, when the
		 * declaration is not used.
		 */
		bool ReadHeader(DeclarationSection const& header, DeclarationReading& reading, FieldError& error)
		{
			Declaration& declaration = reading.declaration;
			DeclarationSource const& source = reading.source;
			std::vector<DeclarationProblem>& problems = reading.problems;

			// Sanity check
			if (!IsSameName(header.name, HEADER_NAME, NameMatch::IgnoringCase) || header.hasTextAfterBracket)
			{
				return Fail(error, header.line, std::string_view(), "The first section must be [OptionsAPI].");
			}

			if (header.longLine != 0)
			{
				return Fail(error, header.longLine, std::string_view(), "The line is over 4 KiB.");
			}

			ReportStrayLines(header, problems);
			DeclarationField const* const repeated = CheckFieldRules(header, HEADER_FIELDS, ALL_KINDS, false, problems);
			if (repeated != nullptr)
			{
				return Fail(error, repeated->line, FindRule(HEADER_FIELDS, repeated->name)->name, "The field is given twice in [OptionsAPI].");
			}

			// Format: the breaking generation, which a reader that does not know it skips
			DeclarationField const* const format = FindField(header, "Format");
			if (format == nullptr)
			{
				return Fail(error, header.line, "Format", "[OptionsAPI] has no Format=1.");
			}

			if (!ParseWholeNumber(format->value, declaration.format) || declaration.format != DECLARATION_FORMAT)
			{
				return Fail(error, format->line, "Format", Quote(format->value) + " is not a format this plugin reads, which is 1.");
			}

			// A level above this plugin's lists the mod without settings
			DeclarationField const* const level = FindField(header, "MinimumLevel");
			if (!ReadLevel(level, source.pluginLevel, declaration.minimumLevel))
			{
				declaration.needsNewerPlugin = true;
				AddProblem(problems, ProblemWeight::Ignored, level->line, "MinimumLevel", Quote(level->value) + " is not a level this plugin meets, so the mod is listed without settings.");
			}

			// Dll: required in a built-in entry; in a file beside a DLL it must name that DLL
			DeclarationField const* const dll = FindField(header, "Dll");
			if (dll != nullptr)
			{
				declaration.dll = dll->value;
			}

			if (source.isBuiltIn && declaration.dll.empty())
			{
				return Fail(error, header.line, "Dll", "A built-in entry must name its Dll.");
			}

			if (!source.isBuiltIn && !source.dllFileName.empty() && !IsDeclarationForDll(declaration, source.dllFileName, source.originalFilename))
			{
				return Fail(error, dll != nullptr ? dll->line : header.line, "Dll", Quote(declaration.dll) + " is not the DLL this file is beside, " + Quote(source.dllFileName) + ".");
			}

			// Name: the DLL's own name unless given
			DeclarationField const* const name = FindField(header, "Name");
			if (name != nullptr && !name->value.empty())
			{
				declaration.name = ReadText(*name, "Name", MAXIMUM_NAME_BYTES, problems);
			}
			else
			{
				declaration.name = CutText(RemoveExtension(source.dllFileName.empty() ? std::string_view(declaration.dll) : std::string_view(source.dllFileName)), MAXIMUM_NAME_BYTES);
			}

			declaration.description = ReadParagraphs(FindFields(header, "Description"), "Description", MAXIMUM_DESCRIPTION_BYTES, problems);

			DeclarationField const* const revision = FindField(header, "Revision");
			if (revision != nullptr && !ParseWholeNumber(revision->value, declaration.revision))
			{
				declaration.revision = 1;
				AddProblem(problems, ProblemWeight::Corrected, revision->line, "Revision", Quote(revision->value) + " is not a whole number from 0 to 4294967295; 1 is used.");
			}

			DeclarationField const* const neededBy = FindField(header, "NeededBy");
			if (neededBy != nullptr)
			{
				declaration.neededBy = ReadText(*neededBy, "NeededBy", MAXIMUM_NEEDED_BY_BYTES, problems);
			}

			// Without settings nothing below is used. A newer level may also give these fields
			// words this plugin does not know, which must not stop the mod being listed.
			if (declaration.needsNewerPlugin)
			{
				return true;
			}

			if (!ReadBuilds(header, declaration, error))
			{
				return false;
			}

			if (!ReadWord(header, "FileRequired", YES_NO_WORDS, declaration.isFileRequired, error) || !ReadWord(header, "CreateFile", CREATE_FILE_WORDS, declaration.createFile, error))
			{
				return false;
			}

			// File defaults to the name of the DLL found, with .ini (4.3). A mod that
			// does not hard-code its ini's name reads <its own name>.ini, so a renamed
			// DLL reads the file of its new name, built-in entry or not: SCD3D11 renamed
			// zz_SCD3D11.dll still matches its entry by OriginalFilename, and reads
			// zz_SCD3D11.ini. Only a built-in entry read with no DLL to hand falls back
			// to its Dll. A mod that hard-codes its ini's name gives File in the header,
			// as the built-in entries do.
			std::string_view dllName = source.dllFileName;
			if (dllName.empty() && source.isBuiltIn)
			{
				dllName = declaration.dll;
			}

			if (!dllName.empty())
			{
				reading.rowDefaults.file = std::string(RemoveExtension(dllName));
				reading.rowDefaults.file.append(INI_EXTENSION);
			}

			return ReadStoringFields(header, reading.rowDefaults, problems, error);
		}

		/**
		 * Reads a row's header: its ID, unique ignoring case (4.2). Registers the ID once
		 * it is valid.
		 */
		bool ReadRowId(DeclarationSection const& section, DeclarationReading& reading, FieldError& error)
		{
			if (IsSameName(section.name, HEADER_NAME, NameMatch::IgnoringCase))
			{
				return Fail(error, section.line, std::string_view(), "A second [OptionsAPI] is not a row.");
			}

			if (section.hasTextAfterBracket)
			{
				return Fail(error, section.line, std::string_view(), "The header has text after its ']'.");
			}

			if (!IsValidId(section.name))
			{
				return Fail(error, section.line, std::string_view(), Quote(section.name) + " is not an ID: 1 to 64 of A-Z, a-z, 0-9, '.', '_' and '-'.");
			}

			if (IsListed(reading.usedIds, section.name, NameMatch::IgnoringCase))
			{
				return Fail(error, section.line, std::string_view(), "The ID " + Quote(section.name) + " is used by an earlier row.");
			}

			reading.usedIds.push_back(section.name);
			return true;
		}

		/** Reads a row's Label: required, a Note's text a paragraph per line (4.4). */
		bool ReadLabel(DeclarationSection const& section, DeclaredSetting& setting, std::vector<DeclarationProblem>& problems, FieldError& error)
		{
			std::vector<DeclarationField const*> const labels = FindFields(section, "Label");
			bool hasText = false;
			for (DeclarationField const* const label : labels)
			{
				hasText = hasText || !label->value.empty();
			}

			if (!hasText)
			{
				return Fail(error, labels.empty() ? section.line : labels[0]->line, "Label", "The row has no Label.");
			}

			if (setting.kind == SettingKind::Note)
			{
				setting.label = ReadParagraphs(labels, "Label", MAXIMUM_NOTE_BYTES, problems);
				return true;
			}

			setting.label = ReadText(*labels[0], "Label", MAXIMUM_LABEL_BYTES, problems);
			return true;
		}

		/**
		 * Reads a row this plugin cannot read in full, an unknown Kind or a MinimumLevel above
		 * its own (4.6): its label, description and, where given, file, section and key, to
		 * show it read-only. Nothing else of it is checked, as a later level may mean anything
		 * by it.
		 */
		bool ReadNewerRow(DeclarationSection const& section, DeclaredSetting& setting, std::vector<DeclarationProblem>& problems, FieldError& error)
		{
			// The label is read as for any row, a Note's as paragraphs, so an empty Label
			// is as missing here as it is in a row this plugin reads in full
			if (!ReadLabel(section, setting, problems, error))
			{
				return false;
			}

			setting.needsNewerPlugin = true;
			setting.description = ReadParagraphs(FindFields(section, "Description"), "Description", MAXIMUM_DESCRIPTION_BYTES, problems);

			DeclarationField const* const file = FindField(section, "File");
			DeclarationField const* const iniSection = FindField(section, "Section");
			DeclarationField const* const key = FindField(section, "Key");
			setting.file = file != nullptr ? file->value : std::string();
			setting.section = iniSection != nullptr ? iniSection->value : std::string();
			setting.key = key != nullptr ? key->value : std::string();

			AddProblem(problems, ProblemWeight::Ignored, section.line, std::string_view(), "The row needs a newer SC4 Options API and is shown read-only.");
			return true;
		}

		/**
		 * Reads Indent, 0 to 2. Indent only changes the look (4.4), and a field that only
		 * changes the look may come without MinimumLevel (4.6), so a later level allowing
		 * Indent=3 must not cost an older plugin the row. Anything else is Corrected on its
		 * line and the row kept: a whole number above 2 becomes 2, the deepest step there is,
		 * and anything that is no whole number (negative, a fraction, a word, empty) 0.
		 */
		void ReadIndent(DeclarationSection const& section, DeclaredSetting& setting, std::vector<DeclarationProblem>& problems)
		{
			DeclarationField const* const indent = FindField(section, "Indent");
			if (indent == nullptr)
			{
				return;
			}

			uint32_t steps = 0;
			if (ParseWholeNumber(indent->value, steps) && steps <= MAXIMUM_INDENT)
			{
				setting.indent = steps;
				return;
			}

			// Digits alone are a whole number, however many: one too large for
			// ParseWholeNumber is above 2 all the same
			bool const isWholeNumber = !indent->value.empty() && indent->value.find_first_not_of("0123456789") == std::string::npos;
			setting.indent = isWholeNumber ? MAXIMUM_INDENT : 0;
			std::string message = Quote(indent->value);
			message.append(isWholeNumber ? " is deeper than 2; 2 is used." : " is not a whole number from 0 to 2; 0 is used.");
			AddProblem(problems, ProblemWeight::Corrected, indent->line, "Indent", std::move(message));
		}

		/** Reads a comma list of checkbox words, when the field is given. */
		bool ReadCheckboxList(DeclarationField const* field, std::string_view fieldName, std::vector<std::string>& outWords, FieldError& error)
		{
			if (field == nullptr)
			{
				return true;
			}

			for (std::string_view const word : SplitList(field->value, ','))
			{
				if (!IsCheckboxWord(word))
				{
					return Fail(error, field->line, fieldName, Quote(word) + " is not a word: 1 to 64 printable ASCII bytes without ',', ';' or '#'.");
				}

				outWords.push_back(std::string(word));
			}

			return true;
		}

		/** Reads a checkbox's words: On, Off, ReadOn and ReadOff, none read both ways (4.4). */
		bool ReadCheckboxWords(DeclarationSection const& section, DeclaredSetting& setting, FieldError& error)
		{
			DeclarationField const* const on = FindField(section, "On");
			DeclarationField const* const off = FindField(section, "Off");
			DeclarationField const* const readOn = FindField(section, "ReadOn");
			DeclarationField const* const readOff = FindField(section, "ReadOff");
			for (DeclarationField const* const word : { on, off })
			{
				if (word != nullptr && !IsCheckboxWord(word->value))
				{
					return Fail(error, word->line, word == on ? "On" : "Off", Quote(word->value) + " is not a word: 1 to 64 printable ASCII bytes without ',', ';' or '#'.");
				}
			}

			if (on != nullptr)
			{
				setting.onWord = on->value;
			}

			if (off != nullptr)
			{
				setting.offWord = off->value;
			}

			if (!ReadCheckboxList(readOn, "ReadOn", setting.readOnWords, error) || !ReadCheckboxList(readOff, "ReadOff", setting.readOffWords, error))
			{
				return false;
			}

			// A word read both ways would make the row's value depend on which list is
			// looked at first, so the row is invalid (4.4, 4.6). Each conflict is
			// reported on the line of the field that brought the second word in.
			if (IsSameName(setting.onWord, setting.offWord, setting.match))
			{
				// Named after the field given, the Off one when both are; with neither
				// given the words are true and false, which never clash
				return Fail(error, off != nullptr ? off->line : on->line, off != nullptr ? "Off" : "On", "On and Off are the same word, " + Quote(setting.offWord) + ".");
			}

			if (IsListed(setting.readOffWords, setting.onWord, setting.match))
			{
				return Fail(error, readOff->line, "ReadOff", "ReadOff holds the On word " + Quote(setting.onWord) + ".");
			}

			if (IsListed(setting.readOnWords, setting.offWord, setting.match))
			{
				return Fail(error, readOn->line, "ReadOn", "ReadOn holds the Off word " + Quote(setting.offWord) + ".");
			}

			for (std::string const& word : setting.readOnWords)
			{
				if (IsListed(setting.readOffWords, word, setting.match))
				{
					return Fail(error, readOff->line, "ReadOff", Quote(word) + " is in both ReadOn and ReadOff.");
				}
			}

			return true;
		}

		/** Reads a Choice row's options, or a Number row's named values (4.4). */
		bool ReadChoiceItems(DeclarationSection const& section, DeclaredSetting& setting, std::vector<DeclarationProblem>& problems, FieldError& error)
		{
			bool const isNumber = setting.kind == SettingKind::Number;
			size_t const minimum = isNumber ? 0 : MINIMUM_CHOICES;
			size_t const maximum = isNumber ? MAXIMUM_NAMED_VALUES : MAXIMUM_CHOICES;
			std::vector<DeclarationField const*> const choices = FindFields(section, "Choice");
			if (choices.size() < minimum || choices.size() > maximum)
			{
				std::string message = "The row has " + std::to_string(choices.size()) + " Choice lines; a ";
				message.append(isNumber ? "Number may name 0 to 16 values." : "Choice needs 2 to 64.");
				return Fail(error, choices.size() > maximum ? choices[maximum]->line : section.line, "Choice", std::move(message));
			}

			for (DeclarationField const* const choice : choices)
			{
				// Split at the first '|', both parts trimmed, so an author may line up
				// "Choice=Auto | On" as Field = Value lines are written. A missing or
				// empty label is the value itself; spaces inside the value are kept.
				size_t const bar = choice->value.find('|');
				std::string_view const text = choice->value;
				std::string_view const value = TrimSpaces(text.substr(0, bar));
				std::string_view const label = bar == std::string_view::npos ? std::string_view() : TrimSpaces(text.substr(bar + 1));
				if (!IsChoiceValue(value))
				{
					return Fail(error, choice->line, "Choice", Quote(value) + " is not a value: 1 to 64 printable ASCII bytes, spaces included, without '|' or ','.");
				}

				if (setting.comments == CommentsAfterValues::Keep && HoldsCommentStart(value))
				{
					return Fail(error, choice->line, "Choice", Quote(value) + " holds ';' or '#', which the mod's reader cuts at (CommentsAfterValues=Keep).");
				}

				// A named value that read as a number would be both at once
				int64_t number = 0;
				uint32_t places = 0;
				if (isNumber && ParseDecimal(value, number, places))
				{
					return Fail(error, choice->line, "Choice", "The named value " + Quote(value) + " is a number.");
				}

				if (FindItem(setting, value) != nullptr)
				{
					return Fail(error, choice->line, "Choice", Quote(value) + " is listed twice.");
				}

				DeclarationField const labelField = { "Choice", std::string(label.empty() ? value : label), choice->line };
				setting.items.push_back({ std::string(value), ReadText(labelField, "Choice", MAXIMUM_ITEM_LABEL_BYTES, problems) });
			}

			return true;
		}

		/** Reads a Flags row's separator and flags (4.4). */
		bool ReadFlags(DeclarationSection const& section, DeclaredSetting& setting, std::vector<DeclarationProblem>& problems, FieldError& error)
		{
			DeclarationField const* const separator = FindField(section, "Separator");
			if (separator != nullptr)
			{
				bool const isAllowed = separator->value.size() == 1 && IsVisible(separator->value[0]) && REFUSED_SEPARATORS.find(separator->value[0]) == std::string_view::npos;
				if (!isAllowed)
				{
					return Fail(error, separator->line, "Separator", Quote(separator->value) + " is not one printable ASCII character other than a space, ';', '#', '=' or '|'.");
				}

				setting.separator = separator->value[0];
			}

			std::vector<DeclarationField const*> const flags = FindFields(section, "Flag");
			if (flags.size() < MINIMUM_FLAGS || flags.size() > MAXIMUM_FLAGS)
			{
				return Fail(error, flags.size() > MAXIMUM_FLAGS ? flags[MAXIMUM_FLAGS]->line : section.line, "Flag", "The row has " + std::to_string(flags.size()) + " Flag lines; a Flags row needs 1 to 32.");
			}

			for (DeclarationField const* const flag : flags)
			{
				// "name|" keeps an empty label: a flag kept when the file holds it, with
				// no checkbox. Without a '|' the label is the name. Both parts are
				// trimmed, as for a choice ("Flag=Agriculture | Farm fields"); a space
				// inside the name is still refused below.
				size_t const bar = flag->value.find('|');
				std::string_view const text = flag->value;
				std::string_view const name = TrimSpaces(text.substr(0, bar));
				std::string_view const label = bar == std::string_view::npos ? name : TrimSpaces(text.substr(bar + 1));
				if (!IsFlagName(name, setting.separator))
				{
					return Fail(error, flag->line, "Flag", Quote(name) + " is not a flag name: 1 to 64 printable ASCII bytes without spaces, '|' or the separator.");
				}

				// As for a choice: a reader that cuts comments would never see the rest
				if (setting.comments == CommentsAfterValues::Keep && HoldsCommentStart(name))
				{
					return Fail(error, flag->line, "Flag", Quote(name) + " holds ';' or '#', which the mod's reader cuts at (CommentsAfterValues=Keep).");
				}

				if (FindItem(setting, name) != nullptr)
				{
					return Fail(error, flag->line, "Flag", Quote(name) + " is listed twice.");
				}

				DeclarationField const labelField = { "Flag", std::string(label), flag->line };
				setting.items.push_back({ std::string(name), ReadText(labelField, "Flag", MAXIMUM_ITEM_LABEL_BYTES, problems) });
			}

			return true;
		}

		/** 10 to the power of a number of decimal places, at most four. */
		int64_t PowerOfTen(uint32_t places)
		{
			int64_t power = 1;
			for (uint32_t place = 0; place < places; ++place)
			{
				power *= 10;
			}

			return power;
		}

		/**
		 * Reads one end of a number's range, scaled by the row's places and within the
		 * limits of 4.4.
		 */
		bool ReadRangeEnd(DeclarationField const& field, std::string_view fieldName, uint32_t decimals, int64_t& outValue, FieldError& error)
		{
			int64_t const limit = NUMBER_LIMIT * PowerOfTen(decimals);
			if (!ParseScaledNumber(field.value, decimals, outValue) || outValue < -limit || outValue > limit)
			{
				return Fail(error, field.line, fieldName, Quote(field.value) + " is outside -2000000000 to 2000000000.");
			}

			return true;
		}

		/**
		 * Reads a Number row's range, decimal places, step and unit (4.4). Its named
		 * values are read first.
		 */
		bool ReadNumberRange(DeclarationSection const& section, DeclaredSetting& setting, std::vector<DeclarationProblem>& problems, FieldError& error)
		{
			DeclarationField const* const minimum = FindField(section, "Minimum");
			DeclarationField const* const maximum = FindField(section, "Maximum");
			DeclarationField const* const step = FindField(section, "Step");
			DeclarationField const* const decimals = FindField(section, "Decimals");
			DeclarationField const* const defaultValue = FindField(section, "Default");
			if (minimum == nullptr || maximum == nullptr)
			{
				return Fail(error, section.line, minimum == nullptr ? "Minimum" : "Maximum", "A Number row needs Minimum and Maximum.");
			}

			// Each number as written, for its places: Minimum, Maximum, Step and a
			// Default that is a number rather than a named value
			struct WrittenNumber
			{
				DeclarationField const* field;
				std::string_view name;
			};

			WrittenNumber const written[] = {
				{ minimum, "Minimum" },
				{ maximum, "Maximum" },
				{ step, "Step" },
				{ defaultValue != nullptr && FindItem(setting, defaultValue->value) == nullptr ? defaultValue : nullptr, "Default" },
			};

			uint32_t mostPlaces = 0;
			WrittenNumber const* mostPrecise = &written[0];
			for (WrittenNumber const& number : written)
			{
				int64_t value = 0;
				uint32_t places = 0;
				if (number.field == nullptr)
				{
					continue;
				}

				// A Default that is no number is refused later, with the reason
				// CheckSettingValue gives
				if (!ParseDecimal(number.field->value, value, places))
				{
					if (number.name == "Default")
					{
						continue;
					}

					return Fail(error, number.field->line, number.name, Quote(number.field->value) + " is not a number.");
				}

				if (places > mostPlaces)
				{
					mostPlaces = places;
					mostPrecise = &number;
				}
			}

			// Given, Decimals must hold every number; missing, it is the most places
			// among them
			if (decimals != nullptr)
			{
				if (!ParseWholeNumber(decimals->value, setting.decimals) || setting.decimals > MAXIMUM_DECIMALS)
				{
					return Fail(error, decimals->line, "Decimals", Quote(decimals->value) + " is not 0 to 4.");
				}

				if (mostPlaces > setting.decimals)
				{
					return Fail(error, mostPrecise->field->line, mostPrecise->name, Quote(mostPrecise->field->value) + " has more decimal places than Decimals=" + decimals->value + ".");
				}
			}
			else
			{
				if (mostPlaces > MAXIMUM_DECIMALS)
				{
					return Fail(error, mostPrecise->field->line, mostPrecise->name, Quote(mostPrecise->field->value) + " has more than 4 decimal places.");
				}

				setting.decimals = mostPlaces;
			}

			if (!ReadRangeEnd(*minimum, "Minimum", setting.decimals, setting.minimum, error) || !ReadRangeEnd(*maximum, "Maximum", setting.decimals, setting.maximum, error))
			{
				return false;
			}

			if (setting.minimum > setting.maximum)
			{
				return Fail(error, minimum->line, "Minimum", "Minimum " + Quote(minimum->value) + " is above Maximum " + Quote(maximum->value) + ".");
			}

			// One unit of the last place unless given, so 0.50 to 3.00 steps by 0.01
			setting.step = 1;
			if (step != nullptr)
			{
				if (!ParseScaledNumber(step->value, setting.decimals, setting.step) || setting.step <= 0)
				{
					return Fail(error, step->line, "Step", Quote(step->value) + " is not a number above 0 this row can hold.");
				}
			}

			// The arrows hold the step index as an int (4.4, G15). The range is at most 4
			// * 10^13 once scaled, so the subtraction cannot overflow.
			if ((setting.maximum - setting.minimum) / setting.step > MAXIMUM_STEPS)
			{
				return Fail(error, step != nullptr ? step->line : section.line, "Step", "Minimum to Maximum is more than 2147483647 steps.");
			}

			DeclarationField const* const unit = FindField(section, "Unit");
			if (unit != nullptr)
			{
				setting.unit = ReadText(*unit, "Unit", MAXIMUM_UNIT_BYTES, problems);
			}

			return true;
		}

		/** Reads a Text row's MaximumLength, 1 to 1024 (4.4). */
		bool ReadTextLength(DeclarationSection const& section, DeclaredSetting& setting, FieldError& error)
		{
			DeclarationField const* const length = FindField(section, "MaximumLength");
			if (length == nullptr)
			{
				return true;
			}

			if (!ParseWholeNumber(length->value, setting.maximumLength) || setting.maximumLength < MINIMUM_TEXT_LENGTH || setting.maximumLength > MAXIMUM_TEXT_LENGTH)
			{
				return Fail(error, length->line, "MaximumLength", Quote(length->value) + " is not 1 to 1024.");
			}

			return true;
		}

		/** The sentence for a value a row may not store, naming why. */
		std::string DescribeRefusal(DeclaredSetting const& setting, std::string_view value, ValueRefusal refusal)
		{
			switch (refusal)
			{
			case ValueRefusal::NotOfKind:
				switch (setting.kind)
				{
				case SettingKind::Checkbox:
					return Quote(value) + " is neither " + Quote(setting.onWord) + " nor " + Quote(setting.offWord) + " nor a word in ReadOn or ReadOff.";

				case SettingKind::Choice:
					return Quote(value) + " is not one of the row's choices.";

				case SettingKind::Number:
					return Quote(value) + " is neither a number nor one of the row's named values.";

				case SettingKind::Flags:
					return Quote(value) + " names a flag the row does not declare.";

				default:
					return Quote(value) + " is not a value of this kind of row.";
				}

			case ValueRefusal::OutOfRange:
				return Quote(value) + " is outside " + FormatScaledNumber(setting.minimum, setting.decimals) + " to " + FormatScaledNumber(setting.maximum, setting.decimals) + " or has more than " + std::to_string(setting.decimals) + " decimal places.";

			case ValueRefusal::TooLong:
				return Quote(value) + " is longer than MaximumLength, " + std::to_string(setting.maximumLength) + " bytes.";

			case ValueRefusal::BadText:
				return Quote(value) + " holds control characters, spaces or quotes at either end, or ';' or '#' under CommentsAfterValues=Keep.";

			case ValueRefusal::None:
				break;
			}

			return std::string();
		}

		/**
		 * Reads Default, required, and WhenMissing, which defaults to it; both are stored
		 * as the row spells them (2.3).
		 */
		bool ReadValues(DeclarationSection const& section, DeclaredSetting& setting, FieldError& error)
		{
			DeclarationField const* const defaultValue = FindField(section, "Default");
			if (defaultValue == nullptr)
			{
				return Fail(error, section.line, "Default", "The row has no Default.");
			}

			ValueRefusal refusal = CheckSettingValue(setting, defaultValue->value);
			if (refusal != ValueRefusal::None)
			{
				return Fail(error, defaultValue->line, "Default", DescribeRefusal(setting, defaultValue->value, refusal));
			}

			setting.defaultValue = SpellSettingValue(setting, defaultValue->value);
			setting.whenMissing = setting.defaultValue;

			DeclarationField const* const whenMissing = FindField(section, "WhenMissing");
			if (whenMissing == nullptr)
			{
				return true;
			}

			refusal = CheckSettingValue(setting, whenMissing->value);
			if (refusal != ValueRefusal::None)
			{
				return Fail(error, whenMissing->line, "WhenMissing", DescribeRefusal(setting, whenMissing->value, refusal));
			}

			setting.whenMissing = SpellSettingValue(setting, whenMissing->value);
			return true;
		}

		/**
		 * Reads where a row's value lives and the keys it relates to: File, Section, Key,
		 * WhenMissingKey, BlockedByKey and LaunchSwitch (4.4).
		 */
		bool ReadPlace(DeclarationSection const& section, DeclaredSetting& setting, FieldError& error)
		{
			// File and Section were read with the header's defaults; both must now be there
			if (!IsPlainFileName(setting.file))
			{
				return Fail(error, section.line, "File", setting.file.empty() ? std::string("The row has no File.") : Quote(setting.file) + " is not a plain file name beside the DLL.");
			}

			if (setting.section.empty())
			{
				return Fail(error, section.line, "Section", "The row has no Section, in itself or in [OptionsAPI].");
			}

			DeclarationField const* const key = FindField(section, "Key");
			setting.key = key != nullptr ? key->value : setting.id;
			if (!IsWritableKeyName(setting.key))
			{
				return Fail(error, key != nullptr ? key->line : section.line, "Key", Quote(setting.key) + " is not a key name an ini can hold.");
			}

			// The fallback is another key; the row's own would fall back to itself
			DeclarationField const* const whenMissingKey = FindField(section, "WhenMissingKey");
			if (whenMissingKey != nullptr)
			{
				if (!IsWritableKeyName(whenMissingKey->value) || IsSameName(whenMissingKey->value, setting.key, setting.match))
				{
					return Fail(error, whenMissingKey->line, "WhenMissingKey", Quote(whenMissingKey->value) + " is not another key name of the section.");
				}

				setting.whenMissingKey = whenMissingKey->value;
			}

			for (DeclarationField const* const blockedBy : FindFields(section, "BlockedByKey"))
			{
				if (!IsWritableKeyName(blockedBy->value))
				{
					return Fail(error, blockedBy->line, "BlockedByKey", Quote(blockedBy->value) + " is not a key name.");
				}

				setting.blockedByKeys.push_back(blockedBy->value);
			}

			// A switch's name without its dash: a leading '-' would be a second dash. A set of
			// flags has no value a switch could give in one word (4.4).
			for (DeclarationField const* const launchSwitch : FindFields(section, "LaunchSwitch"))
			{
				if (setting.kind == SettingKind::Flags)
				{
					return Fail(error, launchSwitch->line, "LaunchSwitch", "A Flags row takes no LaunchSwitch.");
				}

				if (!IsValidId(launchSwitch->value) || launchSwitch->value[0] == '-')
				{
					return Fail(error, launchSwitch->line, "LaunchSwitch", Quote(launchSwitch->value) + " is not a switch name: 1 to 64 of A-Z, a-z, 0-9, '.', '_' and '-', not starting with '-'.");
				}

				setting.launchSwitches.push_back(launchSwitch->value);
			}

			return true;
		}

		/**
		 * Reads everything of a storing row after its label: its defaults, its kind's own
		 * fields, its values and its place.
		 */
		bool ReadStoringRow(DeclarationSection const& section, DeclaredSetting& setting, std::vector<DeclarationProblem>& problems, FieldError& error)
		{
			if (!ReadStoringFields(section, setting, problems, error) || !ReadWord(section, "Hidden", YES_NO_WORDS, setting.isHidden, error))
			{
				return false;
			}

			bool isRead = true;
			switch (setting.kind)
			{
			case SettingKind::Checkbox:
				isRead = ReadCheckboxWords(section, setting, error);
				break;

			case SettingKind::Choice:
				isRead = ReadChoiceItems(section, setting, problems, error);
				ReadLookWord(section, "Style", CHOICE_STYLE_WORDS, ChoiceStyle::Automatic, setting.choiceStyle, problems);
				break;

			case SettingKind::Number:
				isRead = ReadChoiceItems(section, setting, problems, error) && ReadNumberRange(section, setting, problems, error);
				ReadLookWord(section, "Style", NUMBER_STYLE_WORDS, NumberStyle::Automatic, setting.numberStyle, problems);
				break;

			case SettingKind::Text:
				isRead = ReadTextLength(section, setting, error);
				break;

			case SettingKind::Flags:
				isRead = ReadFlags(section, setting, problems, error);
				break;

			case SettingKind::Heading:
			case SettingKind::Note:
				break;
			}

			return isRead && ReadValues(section, setting, error) && ReadPlace(section, setting, error);
		}

		/**
		 * Reads EnabledBy (2.5): "ID" or "!ID" naming an earlier Checkbox, or "ID:v1,v2"
		 * naming an earlier Choice and values it lists. The ID and values are stored as
		 * the row they name declares them, so later code compares them without the
		 * declaration's case.
		 */
		bool ReadCondition(DeclarationSection const& section, std::vector<DeclaredSetting> const& keptSettings, DeclaredSetting& setting, std::vector<DeclarationProblem>& problems, FieldError& error)
		{
			DeclarationField const* const field = FindField(section, "EnabledBy");
			if (field == nullptr)
			{
				return true;
			}

			std::string_view text = field->value;
			bool const isNegated = !text.empty() && text[0] == '!';
			if (isNegated)
			{
				text.remove_prefix(1);
			}

			// The ID is trimmed as the values are, so "FinanceMode : Auto" names FinanceMode
			size_t const colon = text.find(':');
			std::string_view const id = TrimSpaces(text.substr(0, colon));
			DeclaredSetting const* parent = nullptr;
			for (DeclaredSetting const& kept : keptSettings)
			{
				if (IsSameName(kept.id, id, NameMatch::IgnoringCase))
				{
					parent = &kept;
					break;
				}
			}

			if (parent == nullptr)
			{
				return Fail(error, field->line, "EnabledBy", Quote(id) + " is not an earlier row.");
			}

			setting.enabledBy.settingId = parent->id;
			setting.enabledBy.isNegated = isNegated;

			// A row this plugin cannot read in full has no kind or values to check
			// against, as a Choice that needs a newer plugin was never given its items,
			// and cannot say whether this one is enabled. So this one is shown read-only
			// too, its condition kept as written, as an older plugin shows what it cannot
			// handle rather than drop it (4.6). Checking the kind first would leave the
			// row out instead.
			if (parent->needsNewerPlugin)
			{
				if (colon != std::string_view::npos)
				{
					for (std::string_view const value : SplitList(text.substr(colon + 1), ','))
					{
						setting.enabledBy.values.push_back(std::string(value));
					}
				}

				if (!setting.needsNewerPlugin)
				{
					setting.needsNewerPlugin = true;
					AddProblem(problems, ProblemWeight::Ignored, field->line, "EnabledBy", Quote(parent->id) + " needs a newer SC4 Options API, so this row is shown read-only too.");
				}

				return true;
			}

			if (colon == std::string_view::npos)
			{
				if (parent->kind != SettingKind::Checkbox)
				{
					return Fail(error, field->line, "EnabledBy", Quote(parent->id) + " is a " + std::string(NameKind(parent->kind)) + "; ID and !ID need a Checkbox.");
				}

				return true;
			}

			if (isNegated)
			{
				return Fail(error, field->line, "EnabledBy", "'!' does not go with values; list the values that enable the row.");
			}

			if (parent->kind != SettingKind::Choice)
			{
				return Fail(error, field->line, "EnabledBy", Quote(parent->id) + " is a " + std::string(NameKind(parent->kind)) + "; ID:values needs a Choice.");
			}

			for (std::string_view const value : SplitList(text.substr(colon + 1), ','))
			{
				ChoiceItem const* const item = FindItem(*parent, value);
				if (item == nullptr)
				{
					return Fail(error, field->line, "EnabledBy", Quote(value) + " is not one of " + Quote(parent->id) + "'s choices.");
				}

				setting.enabledBy.values.push_back(item->value);
			}

			return true;
		}

		/**
		 * Whether no kept row stores in the same file, section and key, ignoring case (4.6).
		 * A clash is named on the row's own Key line, else its Section line, else its File
		 * line, so the log points at a line the author wrote. A row giving none of the three
		 * clashes through its ID and the header's defaults, so its header line is named.
		 */
		bool CheckStorageIsFree(DeclarationSection const& section, std::vector<DeclaredSetting> const& keptSettings, DeclaredSetting const& setting, FieldError& error)
		{
			for (DeclaredSetting const& kept : keptSettings)
			{
				// A row that needs a newer plugin keeps only the place it gave, which
				// counts when it gave all three parts
				bool const hasPlace = IsStoring(kept.kind) && !kept.file.empty() && !kept.section.empty() && !kept.key.empty();
				bool const isSamePlace = hasPlace
					&& IsSameName(kept.file, setting.file, NameMatch::IgnoringCase)
					&& IsSameName(kept.section, setting.section, NameMatch::IgnoringCase)
					&& IsSameName(kept.key, setting.key, NameMatch::IgnoringCase);
				if (!isSamePlace)
				{
					continue;
				}

				size_t line = section.line;
				std::string_view fieldName = PLACE_FIELDS[0];
				for (std::string_view const placeField : PLACE_FIELDS)
				{
					DeclarationField const* const given = FindField(section, placeField);
					if (given != nullptr)
					{
						line = given->line;
						fieldName = placeField;
						break;
					}
				}

				return Fail(error, line, fieldName, Quote(setting.file) + " [" + setting.section + "] " + setting.key + " is already the value of " + Quote(kept.id) + ".");
			}

			return true;
		}

		/** Reads one row (4.4). False, with the error, when the row is left out. */
		bool ReadRow(DeclarationSection const& section, DeclarationReading& reading, DeclaredSetting& outSetting, FieldError& error)
		{
			std::vector<DeclarationProblem>& problems = reading.problems;
			std::vector<DeclaredSetting> const& keptSettings = reading.declaration.settings;
			if (!ReadRowId(section, reading, error))
			{
				return false;
			}

			if (section.longLine != 0)
			{
				return Fail(error, section.longLine, std::string_view(), "The line is over 4 KiB.");
			}

			// Kind first, as every other field depends on it
			std::vector<DeclarationField const*> const kinds = FindFields(section, "Kind");
			if (kinds.empty())
			{
				return Fail(error, section.line, "Kind", "The row has no Kind.");
			}

			if (kinds.size() > 1)
			{
				return Fail(error, kinds[1]->line, "Kind", "The field is given twice.");
			}

			// Kind is required (4.4), and an empty one is as missing as an empty Label.
			// Read as an unknown kind, the row would be shown read-only as needing a
			// newer plugin, which would never read it either.
			if (kinds[0]->value.empty())
			{
				return Fail(error, kinds[0]->line, "Kind", "The row has no Kind.");
			}

			// An unknown kind, or a level this plugin does not meet or cannot read, keeps
			// the row read-only (4.6). An unknown kind is kept as a Heading, which stores
			// nothing, so code that forgets to check needsNewerPlugin cannot write for it.
			SettingKind kind = SettingKind::Heading;
			bool const isKnownKind = FindWord(KIND_WORDS, kinds[0]->value, kind);
			uint32_t minimumLevel = 1;
			bool const isLevelMet = ReadLevel(FindField(section, "MinimumLevel"), reading.source.pluginLevel, minimumLevel);

			// A storing row starts from the header's defaults; anything else from
			// nothing, so a heading holds no file or section
			bool const isFullyRead = isKnownKind && isLevelMet;
			DeclaredSetting setting = isFullyRead && IsStoring(kind) ? reading.rowDefaults : DeclaredSetting();
			setting.id = section.name;
			setting.kind = kind;
			setting.line = section.line;
			setting.minimumLevel = minimumLevel;
			if (!isFullyRead)
			{
				if (!ReadNewerRow(section, setting, problems, error))
				{
					return false;
				}

				outSetting = std::move(setting);
				return true;
			}

			ReportStrayLines(section, problems);
			DeclarationField const* const repeated = CheckFieldRules(section, ROW_FIELDS, GetKindBit(kind), kind == SettingKind::Note, problems);
			if (repeated != nullptr)
			{
				return Fail(error, repeated->line, FindRule(ROW_FIELDS, repeated->name)->name, "The field is given twice.");
			}

			if (!ReadLabel(section, setting, problems, error))
			{
				return false;
			}

			if (kind != SettingKind::Note)
			{
				setting.description = ReadParagraphs(FindFields(section, "Description"), "Description", MAXIMUM_DESCRIPTION_BYTES, problems);
			}

			ReadIndent(section, setting, problems);
			if (IsStoring(kind) && !ReadStoringRow(section, setting, problems, error))
			{
				return false;
			}

			if (!ReadCondition(section, keptSettings, setting, problems, error))
			{
				return false;
			}

			if (IsStoring(kind) && !CheckStorageIsFree(section, keptSettings, setting, error))
			{
				return false;
			}

			outSetting = std::move(setting);
			return true;
		}

		/**
		 * The line, counted from 1, of the first line that is not valid UTF-8, or 0 when every
		 * line is. A '\n' is never part of a multi-byte sequence, so the bytes are valid UTF-8
		 * exactly when each line is, and the first bad line holds the first bad byte.
		 */
		size_t FindLineNotUtf8(std::string_view bytes)
		{
			size_t lineNumber = 1;
			size_t start = 0;
			while (true)
			{
				size_t const end = bytes.find('\n', start);
				std::string_view const line = end == std::string_view::npos ? bytes.substr(start) : bytes.substr(start, end - start);
				if (!IsValidUtf8(line))
				{
					return lineNumber;
				}

				if (end == std::string_view::npos)
				{
					return 0;
				}

				start = end + 1;
				++lineNumber;
			}
		}

		/** The line, counted from 1, that a byte of the text is on. */
		size_t FindLineOfByte(std::string_view bytes, size_t position)
		{
			size_t lineNumber = 1;
			for (size_t index = 0; index < position && index < bytes.size(); ++index)
			{
				if (bytes[index] == '\n')
				{
					++lineNumber;
				}
			}

			return lineNumber;
		}

		/** Gives -1, 0 or 1 as a version is below, equal to or above another, part by part. */
		int CompareVersions(FileVersion const& first, FileVersion const& second)
		{
			for (size_t part = 0; part < VERSION_PARTS; ++part)
			{
				if (first.parts[part] != second.parts[part])
				{
					return first.parts[part] < second.parts[part] ? -1 : 1;
				}
			}

			return 0;
		}
	}

	//// Public API

	bool ParseDeclaration(std::string_view bytes, DeclarationSource const& source, Declaration& outDeclaration, std::vector<DeclarationProblem>& outProblems)
	{
		outDeclaration = Declaration();
		outProblems.clear();

		// The checks on the bytes as a whole (4.2, 4.6). Each names the line of the first bad
		// byte, as a Note names file and line (4.6): a file saved as ANSI with one accented
		// letter is the likeliest mistake, and the line saves the author a search. Only the
		// size has no line to name.
		IniDocument document;
		IniRefusal refusal = IniRefusal::None;
		if (bytes.size() > MAXIMUM_DECLARATION_BYTES)
		{
			AddProblem(outProblems, ProblemWeight::NotUsed, 0, std::string_view(), "The file is over 256 KiB.");
			return false;
		}

		if (!IsValidUtf8(bytes))
		{
			AddProblem(outProblems, ProblemWeight::NotUsed, FindLineNotUtf8(bytes), std::string_view(), "The file is not UTF-8.");
			return false;
		}

		// Valid UTF-8 within 256 KiB starts with no UTF-16 mark, as FF and FE are never UTF-8,
		// so Load can only refuse it for a NUL byte
		if (!document.Load(bytes, refusal))
		{
			AddProblem(outProblems, ProblemWeight::NotUsed, FindLineOfByte(bytes, bytes.find('\0')), std::string_view(), "The file holds a NUL byte, so it reads as UTF-16.");
			return false;
		}

		FieldError error;
		std::vector<DeclarationSection> sections;
		if (!SplitSections(document, sections, error))
		{
			AddProblem(outProblems, ProblemWeight::NotUsed, error.line, error.field, error.message);
			return false;
		}

		if (sections.empty())
		{
			AddProblem(outProblems, ProblemWeight::NotUsed, 0, std::string_view(), "The file has no [OptionsAPI] section.");
			return false;
		}

		if (sections.size() - 1 > MAXIMUM_DECLARATION_ROWS)
		{
			AddProblem(outProblems, ProblemWeight::NotUsed, sections[MAXIMUM_DECLARATION_ROWS + 1].line, std::string_view(), "The file has more than 400 rows.");
			return false;
		}

		// The header, then the rows unless it needs a newer plugin. The declaration is only
		// handed out when it is used, so a refused one leaves outDeclaration empty.
		Declaration declaration;
		DeclarationReading reading = { source, declaration, outProblems, DeclaredSetting(), {} };
		if (!ReadHeader(sections[0], reading, error))
		{
			AddProblem(outProblems, ProblemWeight::NotUsed, error.line, error.field, error.message);
			return false;
		}

		if (!declaration.needsNewerPlugin)
		{
			for (size_t index = 1; index < sections.size(); ++index)
			{
				DeclaredSetting setting;
				if (ReadRow(sections[index], reading, setting, error))
				{
					declaration.settings.push_back(std::move(setting));
					continue;
				}

				AddProblem(outProblems, ProblemWeight::RowLeftOut, error.line, error.field, "[" + sections[index].name + "] is left out: " + error.message);
			}
		}

		outDeclaration = std::move(declaration);
		return true;
	}

	bool IsDeclarationForDll(Declaration const& declaration, std::string_view dllFileName, std::string_view originalFilename)
	{
		if (declaration.dll.empty())
		{
			return true;
		}

		// OriginalFilename survives a renamed DLL, so it wins when the DLL has one (4.3)
		return IsSameName(declaration.dll, originalFilename.empty() ? dllFileName : originalFilename, NameMatch::IgnoringCase);
	}

	bool IsKnownBuild(Declaration const& declaration, FileVersion const* dllVersion, std::string_view dllSha256)
	{
		if (declaration.hasMinimumVersion || declaration.hasMaximumVersion)
		{
			// A DLL without a version resource cannot be placed in a range, so it is unknown
			if (dllVersion == nullptr)
			{
				return false;
			}

			if (declaration.hasMinimumVersion && CompareVersions(*dllVersion, declaration.minimumVersion) < 0)
			{
				return false;
			}

			if (declaration.hasMaximumVersion && CompareVersions(*dllVersion, declaration.maximumVersion) > 0)
			{
				return false;
			}
		}

		if (declaration.dllSha256.empty())
		{
			return true;
		}

		for (std::string const& hash : declaration.dllSha256)
		{
			if (IsSameName(hash, dllSha256, NameMatch::IgnoringCase))
			{
				return true;
			}
		}

		return false;
	}

	bool ParseFileVersion(std::string_view text, uint16_t missingPart, FileVersion& outVersion)
	{
		FileVersion version;
		for (uint16_t& part : version.parts)
		{
			part = missingPart;
		}

		// Each part up to the next '.', 1 to 5 digits of at most 65535
		size_t part = 0;
		size_t start = 0;
		while (true)
		{
			size_t end = text.find('.', start);
			if (end == std::string_view::npos)
			{
				end = text.size();
			}

			uint32_t value = 0;
			std::string_view const digits = text.substr(start, end - start);
			if (part == VERSION_PARTS || digits.size() > MAXIMUM_VERSION_PART_DIGITS || !ParseWholeNumber(digits, value) || value > MAXIMUM_VERSION_PART)
			{
				return false;
			}

			// At most 65535, checked above, so the cast is exact
			version.parts[part] = static_cast<uint16_t>(value);
			++part;
			if (end == text.size())
			{
				break;
			}

			start = end + 1;
		}

		outVersion = version;
		return true;
	}

	std::string DescribeProblem(DeclarationProblem const& problem)
	{
		// "line 12, Default: ...", "line 12: ...", "Default: ..." or the message alone
		std::string described;
		if (problem.line != 0)
		{
			described = "line " + std::to_string(problem.line);
			if (!problem.field.empty())
			{
				described.append(", ");
			}
		}

		described.append(problem.field);
		if (!described.empty())
		{
			described.append(": ");
		}

		described.append(problem.message);
		return described;
	}
}
