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

#include "IniDocument.h"
#include "ModOptionsPage.h"

#include <stddef.h>
#include <stdint.h>

#include <string>
#include <string_view>
#include <vector>

/**
 * Declarations: the text a mod gives to offer its settings, whether it ships it as
 * <DLL name>.OptionsAPI.ini, registers it from code, or SC4 Options API carries it as a
 * built-in entry (docs/mod-options.md section 4). This reads and checks one, row by row, so a
 * mistake in one row leaves only that row out.
 *
 * Nothing here touches a file or the game, so every rule of 4.2 to 4.6 is a case in tests/.
 */
namespace optionsapi
{
	//// Types

	/** When a changed value takes effect (2.4). */
	enum class SettingEffect : uint32_t
	{
		NextStart = 0,
		Now = 1,

		// Reserved for a later level, which a level 1 plugin reads as NextStart
		NextCity = 2,
	};

	/** How a missing file may be made at shutdown (4.3, CreateFile). */
	enum class CreateFileRule : uint32_t
	{
		// From the _sc4pacnew file when there is one, else from the declaration
		Declaration,

		// Only from the _sc4pacnew file
		PacnewOnly,

		// Never: the rows are read-only while the file is missing
		Never,
	};

	/** A row's EnabledBy condition (2.5): greyed unless it holds. */
	struct SettingCondition
	{
		// The ID of the earlier row it depends on, empty when the row has no condition
		std::string settingId;

		// "!ID": that checkbox off rather than on
		bool isNegated = false;

		// "ID:v1,v2": that choice holds one of these values; empty for a checkbox condition
		std::vector<std::string> values;
	};

	/** A version as four numbers, as a version resource's FILEVERSION holds it. */
	struct FileVersion
	{
		uint16_t parts[4] = {};
	};

	/** One row of a declaration, with every field resolved to the value it means. */
	struct DeclaredSetting
	{
		std::string id;
		SettingKind kind = SettingKind::Checkbox;

		// The line of the row's section header, for messages
		size_t line = 0;

		// A Kind this plugin does not know, or a MinimumLevel above its own: the row shows its
		// label read-only with "Needs a newer SC4 Options API" (4.6)
		bool needsNewerPlugin = false;

		// Its label, or a Note's text with a '\n' between paragraphs
		std::string label;
		std::string description;
		uint32_t indent = 0;

		// Where the value lives: a plain file name beside the DLL, a section and a key
		std::string file;
		std::string section;
		std::string key;

		// As the ini spells them (2.3): what Default Settings writes, what the mod uses
		// when the key is missing, and another key of the section it falls back to first
		std::string defaultValue;
		std::string whenMissing;
		std::string whenMissingKey;

		SettingEffect effect = SettingEffect::NextStart;
		std::string effectNote;

		SettingCondition enabledBy;
		std::vector<std::string> blockedByKeys;
		std::vector<std::string> launchSwitches;

		bool isHidden = false;
		bool isRequired = false;
		bool canAddKey = true;
		NameMatch match = NameMatch::IgnoringCase;
		CommentsAfterValues comments = CommentsAfterValues::Drop;
		uint32_t minimumLevel = 1;

		// A checkbox's words: the two written, and further ones read
		std::string onWord = "true";
		std::string offWord = "false";
		std::vector<std::string> readOnWords;
		std::vector<std::string> readOffWords;

		// A choice's options, a number's named values, or a set's flag names, in declaration
		// order. A flag declared with an empty label ("KickOut|") is kept when the file holds
		// it but gets no checkbox; any other item without a label shows its value.
		std::vector<ChoiceItem> items;
		char separator = ',';

		ChoiceStyle choiceStyle = ChoiceStyle::Automatic;
		NumberStyle numberStyle = NumberStyle::Automatic;

		// A number's range and step, scaled by 10 to the power of its decimal places
		int64_t minimum = 0;
		int64_t maximum = 0;
		int64_t step = 1;
		uint32_t decimals = 0;
		std::string unit;

		// The most bytes a text may hold
		uint32_t maximumLength = 260;
	};

	/** A whole declaration (4.3), with its rows in display order. */
	struct Declaration
	{
		uint32_t format = 1;
		std::string name;
		std::string description;
		std::string dll;

		bool hasMinimumVersion = false;
		FileVersion minimumVersion;
		bool hasMaximumVersion = false;
		FileVersion maximumVersion;

		// Lower-case hexadecimal, 64 digits each
		std::vector<std::string> dllSha256;

		uint32_t revision = 1;
		uint32_t minimumLevel = 1;
		bool isFileRequired = false;
		CreateFileRule createFile = CreateFileRule::Declaration;
		std::string neededBy;

		// The header's MinimumLevel is above this plugin's: the mod is listed without settings
		// and "These settings need a newer SC4 Options API." (4.6)
		bool needsNewerPlugin = false;

		std::vector<DeclaredSetting> settings;
	};

	/** How much a problem cost (4.6). */
	enum class ProblemWeight : uint32_t
	{
		// Logged at debug level, nothing lost: an unknown field, an unknown Style or
		// Effect word
		Ignored,

		// Something was cut or put right, the row stays: a text over its limit, a Revision or
		// an Indent out of range
		Corrected,

		// The row was left out
		RowLeftOut,

		// The whole declaration is not used, and the next source down is tried
		NotUsed,
	};

	/** One thing wrong with a declaration, for the log and a code mod's problems text. */
	struct DeclarationProblem
	{
		ProblemWeight weight = ProblemWeight::Ignored;

		// The line it is on, counted from 1, and the field, when there is one
		size_t line = 0;
		std::string field;

		// A sentence for the log, such as "Default 'maybe' is neither On nor Off."
		std::string message;
	};

	/** What the parser needs to know about the DLL a declaration belongs to. */
	struct DeclarationSource
	{
		// The DLL's file name, such as "SC4AutoSave.dll", and the OriginalFilename of its
		// version resource, empty when it has none. A row's File defaults to the file
		// name with .ini, renamed or not, as a mod that does not hard-code its ini's name
		// reads that (4.3).
		std::string dllFileName;
		std::string originalFilename;

		// A built-in entry, which must name its Dll (4.3). Read with no DLL file name, its
		// File defaults to its Dll's name with .ini instead.
		bool isBuiltIn = false;

		// This plugin's level, which MinimumLevel fields are compared with
		uint32_t pluginLevel = 1;
	};

	//// Constants

	// The declaration format this plugin reads (4.3 Format)
	constexpr uint32_t DECLARATION_FORMAT = 1;

	// The limits of 4.2 and 4.6
	constexpr size_t MAXIMUM_DECLARATION_BYTES = 256 * 1024;
	constexpr size_t MAXIMUM_DECLARATION_LINE_BYTES = 4 * 1024;
	constexpr size_t MAXIMUM_DECLARATION_ROWS = 400;

	//// Public API

	/**
	 * Reads a declaration. False when it is not used as a whole (a problem of weight
	 * NotUsed is among the problems); true otherwise, with the rows that passed and a
	 * problem for each row left out or field corrected or ignored.
	 */
	bool ParseDeclaration(std::string_view bytes, DeclarationSource const& source, Declaration& outDeclaration, std::vector<DeclarationProblem>& outProblems);

	/**
	 * Whether a declaration belongs to a DLL: its Dll, when given, matches the DLL's
	 * OriginalFilename, or its file name when it has none, ignoring case (4.3).
	 */
	bool IsDeclarationForDll(Declaration const& declaration, std::string_view dllFileName, std::string_view originalFilename);

	/**
	 * Whether a DLL's build is one the declaration was checked against: inside its
	 * version range (missing parts 0 in the minimum, 65535 in the maximum), and among
	 * its DllSha256 when it lists any. A DLL without a version resource is outside any
	 * range. Without either field every build is known. An unknown build gets its page
	 * read-only (6.4).
	 */
	bool IsKnownBuild(Declaration const& declaration, FileVersion const* dllVersion, std::string_view dllSha256);

	/** Reads "a.b.c.d" with missing parts filled in. False for anything else. */
	bool ParseFileVersion(std::string_view text, uint16_t missingPart, FileVersion& outVersion);

	/** The sentence for the log naming a problem's line and field: "line 12, Default: ...". */
	std::string DescribeProblem(DeclarationProblem const& problem);
}
