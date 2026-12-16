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
#include "SettingValues.h"
#include "TestHarness.h"

#include <span>
#include <string>
#include <string_view>
#include <vector>

/*
 * The declaration format (docs/mod-options.md 4.2 to 4.6): every rule that stops a whole
 * declaration, leaves one row out, cuts a text or is ignored, each checked by the line and
 * field its problem names, not only by its weight. Then the entries of 4.7 and 6.4 as real
 * declarations, each read row by row against the tables there.
 *
 * Problems are compared as one text per weight, "line 7, Default; line 9" in the order they
 * were found, so a failed check shows every problem of that weight at once.
 *
 * A hexadecimal escape runs on through any hexadecimal digit after it, so a literal is
 * split where a letter a to f or a digit follows one ("a\x01" "b").
 */
namespace optionsapi
{
	using namespace std::string_view_literals;

	//// Types

	namespace
	{
		/** What ParseDeclaration gave for one text. */
		struct Parsed
		{
			bool isUsed = false;
			Declaration declaration;
			std::vector<DeclarationProblem> problems;
		};

		/** A declaration not used as a whole, and its one NotUsed problem as "line 2, Format". */
		struct NotUsedCase
		{
			char const* name = "";
			std::string_view text;
			std::string_view notUsed;
			bool isBuiltIn = false;
		};

		/**
		 * Rows after a header, of which the problems listed are left out. Every case gets a
		 * heading [After] at its end, which must be read, so a row left out never stops the
		 * rows after it. The header is STANDARD_HEADER unless the case gives its own.
		 */
		struct LeftOutCase
		{
			char const* name = "";
			std::string_view rows;
			std::string_view leftOut;

			// The rows kept, [After] included
			size_t keptCount = 1;
			std::string_view header;
		};

		/**
		 * Rows after STANDARD_HEADER that are all kept, with no problem at all, and their
		 * IDs joined by ','.
		 */
		struct KeptCase
		{
			char const* name = "";
			std::string_view rows;
			std::string_view ids;
		};

		/** A row kept with problems of weight Ignored, listed as for LeftOutCase. */
		struct IgnoredCase
		{
			char const* name = "";
			std::string_view rows;
			std::string_view ignored;
			std::string_view header;
		};

		/** A row of a real entry as 4.7 or 6.4 gives it, once resolved. */
		struct ExpectedRow
		{
			std::string_view id;
			SettingKind kind = SettingKind::Checkbox;
			std::string_view section;
			std::string_view key;
			std::string_view defaultValue;
			std::string_view whenMissing;

			// "ID", "!ID" or "ID:v1,v2" as the row resolves it, empty without a condition
			std::string_view enabledBy;
			std::string_view whenMissingKey;

			// The BlockedByKey names, joined by ','
			std::string_view blockedByKeys;
		};

		/**
		 * A Number row of a real entry: its range, step and places scaled as the row
		 * holds them.
		 */
		struct ExpectedNumber
		{
			std::string_view id;
			int64_t minimum = 0;
			int64_t maximum = 0;
			int64_t step = 1;
			uint32_t decimals = 0;
			std::string_view unit;
			NumberStyle style = NumberStyle::Automatic;
		};

		/** A version text and what ParseFileVersion makes of it. */
		struct VersionCase
		{
			std::string_view text;
			uint16_t missingPart = 0;
			bool isVersion = false;
			uint16_t parts[4] = {};
		};

		/** A Revision line and what it reads as. */
		struct RevisionCase
		{
			std::string_view text;
			uint32_t revision = 1;
			std::string_view corrected;
		};

		/** An Indent value, the steps a row then has, and its Corrected problem if any. */
		struct IndentCase
		{
			std::string_view value;
			uint32_t indent = 0;
			std::string_view corrected;
		};

		/** A MinimumLevel value, and whether a level 1 plugin then needs a newer one. */
		struct LevelCase
		{
			std::string_view level;
			bool isNewer = false;
			uint32_t minimumLevel = 1;
		};

		/** A DLL and header, and the File and Name they give a declaration. */
		struct FileDefaultCase
		{
			char const* name = "";
			DeclarationSource source;
			std::string_view header;
			std::string_view file;
			std::string_view modName;
		};

		/** A Number row's fields, and the places, range, step and Default they resolve to. */
		struct NumberDefaultCase
		{
			char const* name = "";
			std::string_view fields;
			uint32_t decimals = 0;
			int64_t minimum = 0;
			int64_t maximum = 0;
			int64_t step = 1;
			std::string_view defaultValue;
		};

		/** A row's fields, and Default and WhenMissing as it stores them. */
		struct SpellCase
		{
			char const* name = "";
			std::string_view row;
			std::string_view defaultValue;
			std::string_view whenMissing;
		};

		/** One of SCD3D11's checkboxes, each with a launch switch of its name. */
		struct SwitchedCheckbox
		{
			std::string_view id;
			std::string_view defaultValue;
		};
	}

	//// Constants

	namespace
	{
		// The header most cases start from: three lines, so their rows start on line 4. The
		// DLL is Test.dll, so a row's File defaults to Test.ini.
		constexpr std::string_view STANDARD_HEADER = "[OptionsAPI]\nFormat=1\nSection=Test\n";

		// The heading every LeftOutCase ends with
		constexpr std::string_view AFTER_ROW = "[After]\nKind=Heading\nLabel=After\n";

		// A SHA-256 written in upper and in lower case, and another
		constexpr std::string_view UPPER_HASH = "AA77ED355C54F92EBF6B84170EA93BC2249A72F4BE48E3F635806FB8E54BF693";
		constexpr std::string_view LOWER_HASH = "aa77ed355c54f92ebf6b84170ea93bc2249a72f4be48e3f635806fb8e54bf693";
		constexpr std::string_view OTHER_HASH = "0000000000000000000000000000000000000000000000000000000000000001";

		/*
		 * The built-in entries of docs/mod-options.md 4.7 and 6.4, as plan step 6 will carry
		 * them in src/BuiltInDeclarations.cpp. Each uses only key names, ranges and spellings
		 * read in its mod's source, no code.
		 */

		// SC4AutoSave 1.2 (4.7), with the two rows the example leaves as a comment written out
		constexpr std::string_view AUTO_SAVE_DECLARATION =
			"; SC4 Options API's built-in entry for SC4AutoSave 1.2 (keys read in Settings.cpp, Load)\n"
			"[OptionsAPI]\n"
			"Format=1\n"
			"Name=SC4AutoSave\n"
			"Dll=SC4AutoSave.dll\n"
			"MinimumVersion=1.2\n"
			"MaximumVersion=1.2\n"
			"File=SC4AutoSave.ini\n"
			"Section=AutoSave\n"
			"MatchCase=yes\n"
			"Required=yes\n"
			"FileRequired=yes\n"
			"Description=Saves the city you are playing every few minutes. It reads these settings at start.\n"
			"\n"
			"[IntervalInMinutes]\n"
			"Kind=Number\n"
			"Label=Save every\n"
			"Unit=minutes\n"
			"Minimum=1\n"
			"Maximum=120\n"
			"Default=15\n"
			"Style=Slider\n"
			"\n"
			"[FastSave]\n"
			"Kind=Checkbox\n"
			"Label=Fast save\n"
			"ReadOn=1\n"
			"ReadOff=0\n"
			"Default=true\n"
			"Description=Saves without updating the region view's picture of the city, which is quicker.\n"
			"\n"
			"[IgnoreTimePaused]\n"
			"Kind=Checkbox\n"
			"Label=Leave out paused time\n"
			"ReadOn=1\n"
			"ReadOff=0\n"
			"Default=true\n"
			"\n"
			"[LogSaveEvents]\n"
			"Kind=Checkbox\n"
			"Label=Log save events\n"
			"ReadOn=1\n"
			"ReadOff=0\n"
			"Default=true\n"
			"Hidden=yes\n";

		// Department of Efficiency 1.0.3 (6.4): every setting its own window offered, 35
		// rows in three sections. [AutoFinance] and [UtilityResearch] compare with case
		// and keep comments in the value; [LotDemolition] lower-cases and cuts at ';'
		// and '#'.
		constexpr std::string_view DEPARTMENT_DECLARATION =
			"; SC4 Options API's built-in entry for Department of Efficiency 1.0.3 (keys, ranges and\n"
			"; spellings read in CivicPolicy.h, UtilityConfig.h and LotWatch.h). It has no version\n"
			"; resource, so the builds it was read against are listed by hash.\n"
			"[OptionsAPI]\n"
			"Format=1\n"
			"Name=Department of Efficiency\n"
			"Dll=DepartmentEfficiency.dll\n"
			"DllSha256=aa77ed355c54f92ebf6b84170ea93bc2249a72f4be48e3f635806fb8e54bf693\n"
			"File=DepartmentEfficiency.ini\n"
			"FileRequired=yes\n"
			"CreateFile=PacnewOnly\n"
			"Effect=Now\n"
			"MatchCase=yes\n"
			"Description=Runs education and health funding, power, water and sanitation, and lot demolition for you.\n"
			"\n"
			"[About]\n"
			"Kind=Note\n"
			"Label=Department of Efficiency's own options window no longer opens from Play Options, which SC4 Options API replaced in 0.2.0, so its settings are here. Repealing its ordinance still switches the whole Department off.\n"
			"\n"
			"[AutomaticNeeds]\n"
			"Kind=Note\n"
			"Label=Automatic power, water and sanitation need Watch power, water and sanitation, Mode On and Allow automatic management, which its own Department active switch set together.\n"
			"\n"
			"[EducationHeading]\n"
			"Kind=Heading\n"
			"Label=Education and health\n"
			"\n"
			"[FinanceMode]\n"
			"Kind=Choice\n"
			"Label=Mode\n"
			"Section=AutoFinance\n"
			"Key=Mode\n"
			"EffectNote=Department of Efficiency reads this at the start of the next game month, and when a city loads.\n"
			"Style=RadioButtons\n"
			"Choice=Off\n"
			"Choice=Shadow|Log only\n"
			"Choice=Auto|On\n"
			"Default=Auto\n"
			"WhenMissing=Off\n"
			"\n"
			"[Education]\n"
			"Kind=Checkbox\n"
			"Label=Manage education\n"
			"Section=AutoFinance\n"
			"EffectNote=Department of Efficiency reads this at the start of the next game month, and when a city loads.\n"
			"Default=true\n"
			"EnabledBy=FinanceMode:Shadow,Auto\n"
			"\n"
			"[Health]\n"
			"Kind=Checkbox\n"
			"Label=Manage health\n"
			"Section=AutoFinance\n"
			"EffectNote=Department of Efficiency reads this at the start of the next game month, and when a city loads.\n"
			"Default=true\n"
			"EnabledBy=FinanceMode:Shadow,Auto\n"
			"\n"
			"[EducationReserve]\n"
			"Kind=Number\n"
			"Label=Education reserve\n"
			"Section=AutoFinance\n"
			"Key=EducationReservePercent\n"
			"EffectNote=Department of Efficiency reads this at the start of the next game month, and when a city loads.\n"
			"Unit=%\n"
			"Minimum=0\n"
			"Maximum=50\n"
			"Default=5\n"
			"WhenMissingKey=ReservePercent\n"
			"EnabledBy=Education\n"
			"Indent=1\n"
			"\n"
			"[HealthReserve]\n"
			"Kind=Number\n"
			"Label=Health reserve\n"
			"Section=AutoFinance\n"
			"Key=HealthReservePercent\n"
			"EffectNote=Department of Efficiency reads this at the start of the next game month, and when a city loads.\n"
			"Unit=%\n"
			"Minimum=0\n"
			"Maximum=50\n"
			"Default=5\n"
			"WhenMissingKey=ReservePercent\n"
			"EnabledBy=Health\n"
			"Indent=1\n"
			"\n"
			"[UtilityHeading]\n"
			"Kind=Heading\n"
			"Label=Power, water and sanitation\n"
			"\n"
			"[UtilityWatch]\n"
			"Kind=Checkbox\n"
			"Label=Watch power, water and sanitation\n"
			"Section=UtilityResearch\n"
			"Key=Enabled\n"
			"EffectNote=Department of Efficiency reads this on the next game day (the next month while Watch power, water and sanitation is off), and when a city loads.\n"
			"Default=true\n"
			"\n"
			"[UtilityMode]\n"
			"Kind=Choice\n"
			"Label=Mode\n"
			"Section=UtilityResearch\n"
			"Key=Mode\n"
			"EffectNote=Department of Efficiency reads this on the next game day (the next month while Watch power, water and sanitation is off), and when a city loads.\n"
			"Style=RadioButtons\n"
			"Choice=Off\n"
			"Choice=Shadow|Log only\n"
			"Choice=Auto|On\n"
			"Default=Auto\n"
			"WhenMissing=Off\n"
			"EnabledBy=UtilityWatch\n"
			"\n"
			"[UnifiedAuto]\n"
			"Kind=Checkbox\n"
			"Label=Allow automatic management\n"
			"Section=UtilityResearch\n"
			"Key=EnableUnifiedAuto\n"
			"EffectNote=Department of Efficiency reads this on the next game day (the next month while Watch power, water and sanitation is off), and when a city loads.\n"
			"Default=true\n"
			"WhenMissing=false\n"
			"EnabledBy=UtilityMode:Auto\n"
			"\n"
			"[PlanPower]\n"
			"Kind=Checkbox\n"
			"Label=Plan power\n"
			"Section=UtilityResearch\n"
			"Key=Power\n"
			"EffectNote=Department of Efficiency reads this on the next game day (the next month while Watch power, water and sanitation is off), and when a city loads.\n"
			"Default=true\n"
			"EnabledBy=UtilityMode:Shadow,Auto\n"
			"\n"
			"[PlanWater]\n"
			"Kind=Checkbox\n"
			"Label=Plan water\n"
			"Section=UtilityResearch\n"
			"Key=Water\n"
			"EffectNote=Department of Efficiency reads this on the next game day (the next month while Watch power, water and sanitation is off), and when a city loads.\n"
			"Default=true\n"
			"EnabledBy=UtilityMode:Shadow,Auto\n"
			"\n"
			"[AutoPower]\n"
			"Kind=Checkbox\n"
			"Label=Manage power\n"
			"Section=UtilityResearch\n"
			"EffectNote=Department of Efficiency reads this on the next game day (the next month while Watch power, water and sanitation is off), and when a city loads.\n"
			"Default=true\n"
			"WhenMissing=false\n"
			"EnabledBy=UtilityMode:Shadow,Auto\n"
			"\n"
			"[PowerReserve]\n"
			"Kind=Number\n"
			"Label=Power reserve\n"
			"Section=UtilityResearch\n"
			"Key=PowerReservePercent\n"
			"EffectNote=Department of Efficiency reads this on the next game day (the next month while Watch power, water and sanitation is off), and when a city loads.\n"
			"Unit=%\n"
			"Minimum=10\n"
			"Maximum=50\n"
			"Default=20\n"
			"EnabledBy=AutoPower\n"
			"BlockedByKey=PowerReserve\n"
			"Indent=1\n"
			"\n"
			"[PowerAging]\n"
			"Kind=Checkbox\n"
			"Label=Allow for ageing plants\n"
			"Section=UtilityResearch\n"
			"Key=ConsiderPowerAging\n"
			"EffectNote=Department of Efficiency reads this on the next game day (the next month while Watch power, water and sanitation is off), and when a city loads.\n"
			"Default=false\n"
			"EnabledBy=AutoPower\n"
			"Indent=1\n"
			"\n"
			"[AutoWater]\n"
			"Kind=Checkbox\n"
			"Label=Manage water\n"
			"Section=UtilityResearch\n"
			"EffectNote=Department of Efficiency reads this on the next game day (the next month while Watch power, water and sanitation is off), and when a city loads.\n"
			"Default=true\n"
			"WhenMissing=false\n"
			"EnabledBy=UtilityMode:Shadow,Auto\n"
			"\n"
			"[WaterReserve]\n"
			"Kind=Number\n"
			"Label=Water reserve\n"
			"Section=UtilityResearch\n"
			"Key=WaterReservePercent\n"
			"EffectNote=Department of Efficiency reads this on the next game day (the next month while Watch power, water and sanitation is off), and when a city loads.\n"
			"Unit=%\n"
			"Minimum=10\n"
			"Maximum=50\n"
			"Default=10\n"
			"EnabledBy=AutoWater\n"
			"BlockedByKey=WaterReserve\n"
			"Indent=1\n"
			"\n"
			"[WaterPipes]\n"
			"Kind=Checkbox\n"
			"Label=Protect water pipes\n"
			"Section=UtilityResearch\n"
			"Key=ProtectWaterPipes\n"
			"EffectNote=Department of Efficiency reads this on the next game day (the next month while Watch power, water and sanitation is off), and when a city loads.\n"
			"Default=true\n"
			"EnabledBy=AutoWater\n"
			"Indent=1\n"
			"\n"
			"[AutoGarbage]\n"
			"Kind=Checkbox\n"
			"Label=Manage sanitation\n"
			"Section=UtilityResearch\n"
			"EffectNote=Department of Efficiency reads this on the next game day (the next month while Watch power, water and sanitation is off), and when a city loads.\n"
			"Default=true\n"
			"WhenMissing=false\n"
			"EnabledBy=UtilityMode:Shadow,Auto\n"
			"\n"
			"[GarbageReserve]\n"
			"Kind=Number\n"
			"Label=Sanitation reserve\n"
			"Section=UtilityResearch\n"
			"Key=GarbageReservePercent\n"
			"EffectNote=Department of Efficiency reads this on the next game day (the next month while Watch power, water and sanitation is off), and when a city loads.\n"
			"Unit=%\n"
			"Minimum=2\n"
			"Maximum=20\n"
			"Default=2\n"
			"EnabledBy=AutoGarbage\n"
			"BlockedByKey=GarbageReserve\n"
			"Indent=1\n"
			"\n"
			"[LandfillAdvice]\n"
			"Kind=Checkbox\n"
			"Label=Tell me when a landfill change saves money\n"
			"Section=UtilityResearch\n"
			"Key=WarnLandfillSizeSavings\n"
			"EffectNote=Department of Efficiency reads this on the next game day (the next month while Watch power, water and sanitation is off), and when a city loads.\n"
			"Default=false\n"
			"EnabledBy=AutoGarbage\n"
			"Indent=1\n"
			"\n"
			"[LandfillThreshold]\n"
			"Kind=Number\n"
			"Label=Smallest saving to tell\n"
			"Section=UtilityResearch\n"
			"Key=LandfillSavingsAlertThreshold\n"
			"EffectNote=Department of Efficiency reads this on the next game day (the next month while Watch power, water and sanitation is off), and when a city loads.\n"
			"Unit=%\n"
			"Minimum=20\n"
			"Maximum=50\n"
			"Default=25\n"
			"EnabledBy=LandfillAdvice\n"
			"Indent=2\n"
			"\n"
			"[AutoDeals]\n"
			"Kind=Checkbox\n"
			"Label=Manage neighbour deals\n"
			"Section=UtilityResearch\n"
			"EffectNote=Department of Efficiency reads this on the next game day (the next month while Watch power, water and sanitation is off), and when a city loads.\n"
			"Default=true\n"
			"WhenMissing=false\n"
			"EnabledBy=UtilityMode:Shadow,Auto\n"
			"\n"
			"[Arbitrage]\n"
			"Kind=Checkbox\n"
			"Label=Allow buying to sell on\n"
			"Section=UtilityResearch\n"
			"Key=AllowUtilityArbitrage\n"
			"EffectNote=Department of Efficiency reads this on the next game day (the next month while Watch power, water and sanitation is off), and when a city loads.\n"
			"Default=false\n"
			"EnabledBy=AutoDeals\n"
			"Indent=1\n"
			"\n"
			"[TradePower]\n"
			"Kind=Checkbox\n"
			"Label=Trade power\n"
			"Section=UtilityResearch\n"
			"Key=AutoTradePower\n"
			"EffectNote=Department of Efficiency reads this on the next game day (the next month while Watch power, water and sanitation is off), and when a city loads.\n"
			"Default=true\n"
			"EnabledBy=AutoDeals\n"
			"Indent=1\n"
			"\n"
			"[TradeWater]\n"
			"Kind=Checkbox\n"
			"Label=Trade water\n"
			"Section=UtilityResearch\n"
			"Key=AutoTradeWater\n"
			"EffectNote=Department of Efficiency reads this on the next game day (the next month while Watch power, water and sanitation is off), and when a city loads.\n"
			"Default=true\n"
			"EnabledBy=AutoDeals\n"
			"Indent=1\n"
			"\n"
			"[TradeGarbage]\n"
			"Kind=Checkbox\n"
			"Label=Trade garbage\n"
			"Section=UtilityResearch\n"
			"Key=AutoTradeGarbage\n"
			"EffectNote=Department of Efficiency reads this on the next game day (the next month while Watch power, water and sanitation is off), and when a city loads.\n"
			"Default=true\n"
			"EnabledBy=AutoDeals\n"
			"Indent=1\n"
			"\n"
			"[DemolitionHeading]\n"
			"Kind=Heading\n"
			"Label=Lot demolition\n"
			"\n"
			"[DemolitionMode]\n"
			"Kind=Choice\n"
			"Label=Mode\n"
			"Section=LotDemolition\n"
			"Key=Mode\n"
			"MatchCase=no\n"
			"CommentsAfterValues=Keep\n"
			"EffectNote=Department of Efficiency reads this within ten game days, and when a city loads.\n"
			"Style=RadioButtons\n"
			"Choice=Off\n"
			"Choice=Shadow|Log only\n"
			"Choice=Auto|On\n"
			"Default=Off\n"
			"\n"
			"[DemolishDestroyed]\n"
			"Kind=Checkbox\n"
			"Label=Demolish destroyed buildings\n"
			"Section=LotDemolition\n"
			"MatchCase=no\n"
			"CommentsAfterValues=Keep\n"
			"EffectNote=Department of Efficiency reads this within ten game days, and when a city loads.\n"
			"Default=false\n"
			"WhenMissing=true\n"
			"EnabledBy=DemolitionMode:Shadow,Auto\n"
			"\n"
			"[DestroyedDays]\n"
			"Kind=Number\n"
			"Label=After\n"
			"Section=LotDemolition\n"
			"Key=DestroyedAfterDays\n"
			"MatchCase=no\n"
			"CommentsAfterValues=Keep\n"
			"EffectNote=Department of Efficiency reads this within ten game days, and when a city loads.\n"
			"Style=Field\n"
			"Unit=days\n"
			"Minimum=1\n"
			"Maximum=3650\n"
			"Default=30\n"
			"EnabledBy=DemolishDestroyed\n"
			"Indent=1\n"
			"\n"
			"[Ruins]\n"
			"Kind=Checkbox\n"
			"Label=Include municipal and historic ruins\n"
			"Section=LotDemolition\n"
			"Key=DemolishMunicipalAndHistoricRuins\n"
			"MatchCase=no\n"
			"CommentsAfterValues=Keep\n"
			"EffectNote=Department of Efficiency reads this within ten game days, and when a city loads.\n"
			"Default=false\n"
			"EnabledBy=DemolishDestroyed\n"
			"Indent=1\n"
			"\n"
			"[DemolishAbandoned]\n"
			"Kind=Checkbox\n"
			"Label=Demolish abandoned buildings\n"
			"Section=LotDemolition\n"
			"MatchCase=no\n"
			"CommentsAfterValues=Keep\n"
			"EffectNote=Department of Efficiency reads this within ten game days, and when a city loads.\n"
			"Default=false\n"
			"WhenMissing=true\n"
			"EnabledBy=DemolitionMode:Shadow,Auto\n"
			"\n"
			"[AbandonedDays]\n"
			"Kind=Number\n"
			"Label=After\n"
			"Section=LotDemolition\n"
			"Key=AbandonedAfterDays\n"
			"MatchCase=no\n"
			"CommentsAfterValues=Keep\n"
			"EffectNote=Department of Efficiency reads this within ten game days, and when a city loads.\n"
			"Style=Field\n"
			"Unit=days\n"
			"Minimum=1\n"
			"Maximum=7300\n"
			"Default=365\n"
			"EnabledBy=DemolishAbandoned\n"
			"Indent=1\n"
			"\n"
			"[AbandonedZones]\n"
			"Kind=Flags\n"
			"Label=Zones\n"
			"Section=LotDemolition\n"
			"MatchCase=no\n"
			"CommentsAfterValues=Keep\n"
			"EffectNote=Department of Efficiency reads this within ten game days, and when a city loads.\n"
			"Flag=Residential\n"
			"Flag=Commercial\n"
			"Flag=Industrial\n"
			"Flag=Agriculture|Farm fields\n"
			"Default=Residential,Commercial,Industrial\n"
			"EnabledBy=DemolishAbandoned\n"
			"Indent=1\n"
			"\n"
			"[AbandonedReasons]\n"
			"Kind=Flags\n"
			"Label=Abandoned because of\n"
			"Section=LotDemolition\n"
			"MatchCase=no\n"
			"CommentsAfterValues=Keep\n"
			"EffectNote=Department of Efficiency reads this within ten game days, and when a city loads.\n"
			"Flag=LowDesirability|Low desirability\n"
			"Flag=CommuteTime|Long commutes\n"
			"Flag=LowDemand|Low demand\n"
			"Flag=NoPower|No power\n"
			"Flag=NoWater|No water\n"
			"Flag=Unknown|\n"
			"Flag=KickOut|\n"
			"Default=LowDesirability,CommuteTime,LowDemand\n"
			"EnabledBy=DemolishAbandoned\n"
			"Indent=1\n"
			"\n"
			"[BudgetLimit]\n"
			"Kind=Checkbox\n"
			"Label=Limit the monthly demolition budget\n"
			"Section=LotDemolition\n"
			"Key=LimitMonthlyBudget\n"
			"MatchCase=no\n"
			"CommentsAfterValues=Keep\n"
			"EffectNote=Department of Efficiency reads this within ten game days, and when a city loads.\n"
			"Default=false\n"
			"\n"
			"[Budget]\n"
			"Kind=Number\n"
			"Label=Budget\n"
			"Section=LotDemolition\n"
			"Key=MonthlyBudget\n"
			"MatchCase=no\n"
			"CommentsAfterValues=Keep\n"
			"EffectNote=Department of Efficiency reads this within ten game days, and when a city loads.\n"
			"Style=Field\n"
			"Unit=\xC2\xA7 a month\n"
			"Minimum=0\n"
			"Maximum=2000000000\n"
			"Step=1000\n"
			"Default=1000\n"
			"EnabledBy=BudgetLimit\n"
			"Indent=1\n";

		// SCD3D11 0.5 (6.4): the file named after the DLL, its own lower-casing reader
		// that cuts at ';' and '#', and a launch switch of each key's name, which wins
		// over the file
		constexpr std::string_view SCD3D11_DECLARATION =
			"; SC4 Options API's built-in entry for SCD3D11 0.5 (keys read in Settings.cpp, through\n"
			"; IniReader and its own lower-casing, which cuts at ';' and '#')\n"
			"[OptionsAPI]\n"
			"Format=1\n"
			"Name=SCD3D11\n"
			"Dll=SCD3D11.dll\n"
			"MinimumVersion=0.5\n"
			"MaximumVersion=0.5\n"
			"Section=SCD3D11\n"
			"CommentsAfterValues=Keep\n"
			"Description=Draws the game with DirectX 11. It reads these settings at start, and a launch switch of the same name wins over each.\n"
			"\n"
			"[Renderer]\n"
			"Kind=Note\n"
			"Label=These apply when DirectX 11 (SCD3D11) draws. Graphic Options chooses the renderer.\n"
			"\n"
			"[LiveShadows]\n"
			"Kind=Checkbox\n"
			"Label=Live shadows\n"
			"On=on\n"
			"Off=off\n"
			"ReadOn=true,enabled,1\n"
			"ReadOff=false,disabled,0\n"
			"Default=off\n"
			"LaunchSwitch=LiveShadows\n"
			"\n"
			"[VSync]\n"
			"Kind=Checkbox\n"
			"Label=Wait for the screen's refresh (VSync)\n"
			"On=on\n"
			"Off=off\n"
			"ReadOn=true,enabled,1\n"
			"ReadOff=false,disabled,0\n"
			"Default=on\n"
			"LaunchSwitch=VSync\n"
			"\n"
			"[MaxFPS]\n"
			"Kind=Number\n"
			"Label=Frame rate limit\n"
			"Style=Field\n"
			"Minimum=10\n"
			"Maximum=1000\n"
			"Choice=screen|Twice the display's refresh rate (VSync off only)\n"
			"Choice=off|No limit\n"
			"Default=screen\n"
			"LaunchSwitch=MaxFPS\n";

		// SC4RenderServices 0.9 (6.4): read through mINI, the file's name hard-coded
		constexpr std::string_view RENDER_SERVICES_DECLARATION =
			"; SC4 Options API's built-in entry for SC4RenderServices 0.9 (keys read in\n"
			"; RenderServicesDirector.cpp, OnStart, through mINI)\n"
			"[OptionsAPI]\n"
			"Format=1\n"
			"Name=SC4RenderServices\n"
			"Dll=SC4RenderServices.dll\n"
			"MinimumVersion=0.9\n"
			"MaximumVersion=0.9\n"
			"File=SC4RenderServices.ini\n"
			"Section=SC4RenderServices\n"
			"NeededBy=Plop and Paint, Terrain Extensions and Zoning Extensions use its services.\n"
			"Description=Draws panels for other mods. It reads these settings at start.\n"
			"\n"
			"[UIScale]\n"
			"Kind=Number\n"
			"Label=Panel scale\n"
			"Style=Slider\n"
			"Minimum=0.50\n"
			"Maximum=3.00\n"
			"Step=0.05\n"
			"Default=1.00\n"
			"\n"
			"[FontSize]\n"
			"Kind=Number\n"
			"Label=Font size\n"
			"Unit=px\n"
			"Style=Slider\n"
			"Minimum=8.0\n"
			"Maximum=32.0\n"
			"Step=0.5\n"
			"Default=13.0\n"
			"\n"
			"[Theme]\n"
			"Kind=Choice\n"
			"Label=Theme\n"
			"Style=Dropdown\n"
			"Choice=dark|Dark\n"
			"Choice=light|Light\n"
			"Choice=classic|Classic\n"
			"Default=dark\n";

		// SC4 Options API's own entry (6.4), first in the list. Settings.cpp reads
		// LogLevel with GetPrivateProfileString, in any case and with a comment kept in
		// the value. The page turns Effect=Now into NextStart when the log was off at
		// start, as opening it then needs a new start.
		constexpr std::string_view OPTIONS_API_DECLARATION =
			"; SC4 Options API's own entry (Settings.cpp reads [Logging] LogLevel)\n"
			"[OptionsAPI]\n"
			"Format=1\n"
			"Name=SC4 Options API\n"
			"Dll=SC4OptionsAPI.dll\n"
			"File=SC4OptionsAPI.ini\n"
			"Section=Logging\n"
			"Effect=Now\n"
			"\n"
			"[LoggingHeading]\n"
			"Kind=Heading\n"
			"Label=Logging\n"
			"\n"
			"[LogLevel]\n"
			"Kind=Choice\n"
			"Label=Log detail\n"
			"Style=Dropdown\n"
			"Choice=debug|Everything (for bug reports)\n"
			"Choice=info|Normal\n"
			"Choice=warn|Warnings\n"
			"Choice=error|Errors\n"
			"Choice=off|Off\n"
			"Default=info\n";

		// Every way a declaration as a whole is not used (4.6). The DLL is Test.dll.
		constexpr NotUsedCase NOT_USED_CASES[] = {
			{ "No text", "", "line 0" },
			{ "Only comments", "; nothing here\n\n# nor here\n", "line 0" },
			{ "Another section first", "[Other]\nFormat=1\n", "line 1" },
			{ "The header with spaces inside its brackets", "[ OptionsAPI ]\nFormat=1\n", "line 1" },
			{ "Text after the header's ']'", "[OptionsAPI] ; the header\nFormat=1\n", "line 1" },
			{ "A key line before the header", "Format=1\n[OptionsAPI]\nFormat=1\n", "line 1" },
			{ "A stray line before the header", "; fine\nnot fine\n[OptionsAPI]\nFormat=1\n", "line 2" },
			{ "An unclosed header", "[OptionsAPI\nFormat=1\n", "line 1" },
			{ "Format missing", "[OptionsAPI]\nName=Test\n", "line 1, Format" },
			{ "Format 2", "[OptionsAPI]\nFormat=2\n", "line 2, Format" },
			{ "Format 0", "[OptionsAPI]\nFormat=0\n", "line 2, Format" },
			{ "Format with a point", "[OptionsAPI]\nFormat=1.0\n", "line 2, Format" },
			{ "Format in words", "[OptionsAPI]\nFormat=one\n", "line 2, Format" },
			{ "Format empty", "[OptionsAPI]\nFormat=\n", "line 2, Format" },
			{ "Format with a sign", "[OptionsAPI]\nFormat=+1\n", "line 2, Format" },
			{ "Format twice", "[OptionsAPI]\nFormat=1\nFormat=1\n", "line 3, Format" },
			{ "Name twice, in another case", "[OptionsAPI]\nFormat=1\nName=A\nNAME=B\n", "line 4, Name" },
			{ "Dll twice", "[OptionsAPI]\nFormat=1\nDll=Test.dll\nDll=Test.dll\n", "line 4, Dll" },
			{ "A header default twice", "[OptionsAPI]\nFormat=1\nSection=A\nSection=B\n", "line 4, Section" },
			// Not UTF-8 or holding a NUL: named by the line of the first bad byte
			{ "Not UTF-8", "[OptionsAPI]\nFormat=1\nName=Caf\xE9\n", "line 3" },
			{ "Not UTF-8 in a row, CRLF", "[OptionsAPI]\r\nFormat=1\r\nSection=Test\r\n[Row]\r\nKind=Heading\r\nLabel=Caf\xE9\r\n[Next]\r\nLabel=\xE9\r\n", "line 6" },
			{ "Not UTF-8 on the last line without its ending", "[OptionsAPI]\nFormat=1\nName=\xC3", "line 3" },
			{ "A sequence cut by a line's end", "[OptionsAPI]\nFormat=1\nName=\xC3\nDescription=x\n", "line 3" },
			{ "An overlong UTF-8 form", "[OptionsAPI]\nFormat=1\nName=\xC0\xAF\n", "line 3" },
			{ "A UTF-8 surrogate", "[OptionsAPI]\nFormat=1\nName=\xED\xA0\x80\n", "line 3" },
			{ "A UTF-16 byte order mark", "\xFF\xFE[\0O\0"sv, "line 1" },
			{ "A NUL byte", "[OptionsAPI]\nFormat=1\nName=a\0b\n"sv, "line 3" },
			{ "A NUL byte in a row", "[OptionsAPI]\nFormat=1\nSection=Test\n[Row]\nKind=Heading\nLabel=\0\n[Next]\nLabel=\0\n"sv, "line 6" },
			{ "Dll missing in a built-in entry", "[OptionsAPI]\nFormat=1\n", "line 1, Dll", true },
			{ "Dll empty in a built-in entry", "[OptionsAPI]\nFormat=1\nDll=\n", "line 1, Dll", true },
			{ "Dll naming another DLL beside one", "[OptionsAPI]\nFormat=1\nDll=Other.dll\n", "line 3, Dll" },
			{ "MinimumVersion of five parts", "[OptionsAPI]\nFormat=1\nMinimumVersion=1.2.3.4.5\n", "line 3, MinimumVersion" },
			{ "MinimumVersion with an empty part", "[OptionsAPI]\nFormat=1\nMinimumVersion=1..2\n", "line 3, MinimumVersion" },
			{ "MinimumVersion empty", "[OptionsAPI]\nFormat=1\nMinimumVersion=\n", "line 3, MinimumVersion" },
			{ "MinimumVersion with a letter", "[OptionsAPI]\nFormat=1\nMinimumVersion=1.2a\n", "line 3, MinimumVersion" },
			{ "MaximumVersion above 65535", "[OptionsAPI]\nFormat=1\nMaximumVersion=1.65536\n", "line 3, MaximumVersion" },
			{ "MaximumVersion of six digits", "[OptionsAPI]\nFormat=1\nMaximumVersion=000001\n", "line 3, MaximumVersion" },
			{ "MaximumVersion ending in a point", "[OptionsAPI]\nFormat=1\nMaximumVersion=1.\n", "line 3, MaximumVersion" },
			{ "DllSha256 of 63 digits", "[OptionsAPI]\nFormat=1\nDllSha256=aa77ed355c54f92ebf6b84170ea93bc2249a72f4be48e3f635806fb8e54bf69\n", "line 3, DllSha256" },
			{ "DllSha256 of 65 digits", "[OptionsAPI]\nFormat=1\nDllSha256=aa77ed355c54f92ebf6b84170ea93bc2249a72f4be48e3f635806fb8e54bf6930\n", "line 3, DllSha256" },
			{ "DllSha256 with a letter past f", "[OptionsAPI]\nFormat=1\nDllSha256=ga77ed355c54f92ebf6b84170ea93bc2249a72f4be48e3f635806fb8e54bf693\n", "line 3, DllSha256" },
			{ "A second DllSha256 malformed", "[OptionsAPI]\nFormat=1\nDllSha256=aa77ed355c54f92ebf6b84170ea93bc2249a72f4be48e3f635806fb8e54bf693\nDllSha256=sha256\n", "line 4, DllSha256" },
			{ "File with a backslash", "[OptionsAPI]\nFormat=1\nFile=sub\\Test.ini\n", "line 3, File" },
			{ "File with a slash", "[OptionsAPI]\nFormat=1\nFile=sub/Test.ini\n", "line 3, File" },
			{ "File with a drive", "[OptionsAPI]\nFormat=1\nFile=C:Test.ini\n", "line 3, File" },
			{ "File with '..'", "[OptionsAPI]\nFormat=1\nFile=..Test.ini\n", "line 3, File" },
			{ "File empty", "[OptionsAPI]\nFormat=1\nFile=\n", "line 3, File" },
			{ "Section empty", "[OptionsAPI]\nFormat=1\nSection=\n", "line 3, Section" },
			{ "Section with ']'", "[OptionsAPI]\nFormat=1\nSection=A]B\n", "line 3, Section" },
			{ "MatchCase maybe", "[OptionsAPI]\nFormat=1\nMatchCase=maybe\n", "line 3, MatchCase" },
			{ "AddKey true", "[OptionsAPI]\nFormat=1\nAddKey=true\n", "line 3, AddKey" },
			{ "Required 1", "[OptionsAPI]\nFormat=1\nRequired=1\n", "line 3, Required" },
			{ "CommentsAfterValues Cut", "[OptionsAPI]\nFormat=1\nCommentsAfterValues=Cut\n", "line 3, CommentsAfterValues" },
			{ "FileRequired true", "[OptionsAPI]\nFormat=1\nFileRequired=true\n", "line 3, FileRequired" },
			{ "CreateFile Always", "[OptionsAPI]\nFormat=1\nCreateFile=Always\n", "line 3, CreateFile" },
			{ "MinimumLevel above the plugin's does not save a mismatched Dll", "[OptionsAPI]\nFormat=1\nMinimumLevel=2\nDll=Other.dll\n", "line 4, Dll" },
		};

		// Every way one row is left out (4.6), each after STANDARD_HEADER, so its rows
		// start on line 4
		constexpr LeftOutCase LEFT_OUT_CASES[] = {
			// Kind and Label
			{ .name = "Kind missing", .rows = "[Bad]\nLabel=Bad\n", .leftOut = "line 4, Kind" },
			{ .name = "Kind empty", .rows = "[Bad]\nKind=\nLabel=Bad\n", .leftOut = "line 5, Kind" },
			{ .name = "Kind of spaces alone", .rows = "[Bad]\nKind= \t \nLabel=Bad\n", .leftOut = "line 5, Kind" },
			{ .name = "Kind twice", .rows = "[Bad]\nKind=Heading\nKind=Note\nLabel=Bad\n", .leftOut = "line 6, Kind" },
			{ .name = "Label missing", .rows = "[Bad]\nKind=Heading\n", .leftOut = "line 4, Label" },
			{ .name = "Label empty", .rows = "[Bad]\nKind=Heading\nLabel=\n", .leftOut = "line 6, Label" },
			{ .name = "Label twice on a heading", .rows = "[Bad]\nKind=Heading\nLabel=A\nLabel=B\n", .leftOut = "line 7, Label" },
			{ .name = "Label missing on a kind this plugin does not know", .rows = "[Bad]\nKind=Button\n", .leftOut = "line 4, Label" },
			{ .name = "Label empty on a row of a later level", .rows = "[Bad]\nKind=Checkbox\nMinimumLevel=2\nLabel=\n", .leftOut = "line 7, Label" },

			// A field twice
			{ .name = "Default twice", .rows = "[Bad]\nKind=Checkbox\nLabel=Bad\nDefault=true\nDefault=false\n", .leftOut = "line 8, Default" },
			{ .name = "Default twice in another case", .rows = "[Bad]\nKind=Checkbox\nLabel=Bad\nDefault=true\nDEFAULT=false\n", .leftOut = "line 8, Default" },
			{ .name = "EnabledBy twice", .rows = "[Box]\nKind=Checkbox\nLabel=Box\nDefault=true\n[Bad]\nKind=Heading\nLabel=Bad\nEnabledBy=Box\nEnabledBy=!Box\n", .leftOut = "line 12, EnabledBy", .keptCount = 2 },
			{ .name = "Separator twice", .rows = "[Bad]\nKind=Flags\nLabel=Bad\nSeparator=+\nSeparator=+\nFlag=A\nDefault=A\n", .leftOut = "line 8, Separator" },

			// IDs
			{ .name = "An ID with a space", .rows = "[Bad Row]\nKind=Heading\nLabel=Bad\n", .leftOut = "line 4" },
			{ .name = "An ID with a slash", .rows = "[Bad/Row]\nKind=Heading\nLabel=Bad\n", .leftOut = "line 4" },
			{ .name = "An empty ID", .rows = "[]\nKind=Heading\nLabel=Bad\n", .leftOut = "line 4" },
			{ .name = "An ID of 65 characters", .rows = "[A123456789B123456789C123456789D123456789E123456789F123456789G1234]\nKind=Heading\nLabel=Bad\n", .leftOut = "line 4" },
			{ .name = "An ID beyond ASCII", .rows = "[Caf\xC3\xA9]\nKind=Heading\nLabel=Bad\n", .leftOut = "line 4" },
			{ .name = "Text after a row's ']'", .rows = "[Bad] ; a row\nKind=Heading\nLabel=Bad\n", .leftOut = "line 4" },
			{ .name = "An ID used twice, ignoring case", .rows = "[Row]\nKind=Heading\nLabel=First\n[ROW]\nKind=Heading\nLabel=Second\n", .leftOut = "line 7", .keptCount = 2 },
			{ .name = "A second [OptionsAPI]", .rows = "[OptionsAPI]\nFormat=1\n", .leftOut = "line 4" },
			{ .name = "A second header in another case", .rows = "[optionsapi]\nKind=Heading\nLabel=Bad\n", .leftOut = "line 4" },

			// Where the value lives
			{ .name = "Section missing", .rows = "[Bad]\nKind=Checkbox\nLabel=Bad\nDefault=true\n", .leftOut = "line 3, Section", .header = "[OptionsAPI]\nFormat=1\n" },
			{ .name = "Section empty", .rows = "[Bad]\nKind=Checkbox\nLabel=Bad\nDefault=true\nSection=\n", .leftOut = "line 8, Section" },
			{ .name = "Section with ']'", .rows = "[Bad]\nKind=Checkbox\nLabel=Bad\nDefault=true\nSection=A]B\n", .leftOut = "line 8, Section" },
			{ .name = "File with a backslash", .rows = "[Bad]\nKind=Checkbox\nLabel=Bad\nDefault=true\nFile=sub\\Bad.ini\n", .leftOut = "line 8, File" },
			{ .name = "File with a slash", .rows = "[Bad]\nKind=Checkbox\nLabel=Bad\nDefault=true\nFile=sub/Bad.ini\n", .leftOut = "line 8, File" },
			{ .name = "File with a drive", .rows = "[Bad]\nKind=Checkbox\nLabel=Bad\nDefault=true\nFile=C:Bad.ini\n", .leftOut = "line 8, File" },
			{ .name = "File with '..'", .rows = "[Bad]\nKind=Checkbox\nLabel=Bad\nDefault=true\nFile=Bad..ini\n", .leftOut = "line 8, File" },
			{ .name = "File empty", .rows = "[Bad]\nKind=Checkbox\nLabel=Bad\nDefault=true\nFile=\n", .leftOut = "line 8, File" },
			{ .name = "A Key starting with ';'", .rows = "[Bad]\nKind=Checkbox\nLabel=Bad\nDefault=true\nKey=;Bad\n", .leftOut = "line 8, Key" },
			{ .name = "A Key starting with '['", .rows = "[Bad]\nKind=Checkbox\nLabel=Bad\nDefault=true\nKey=[Bad\n", .leftOut = "line 8, Key" },
			{ .name = "A Key holding '='", .rows = "[Bad]\nKind=Checkbox\nLabel=Bad\nDefault=true\nKey=a=b\n", .leftOut = "line 8, Key" },
			{ .name = "A Key empty", .rows = "[Bad]\nKind=Checkbox\nLabel=Bad\nDefault=true\nKey=\n", .leftOut = "line 8, Key" },

			// Default and WhenMissing, for each kind
			{ .name = "Checkbox: Default missing", .rows = "[Bad]\nKind=Checkbox\nLabel=Bad\n", .leftOut = "line 4, Default" },
			{ .name = "Checkbox: Default no word", .rows = "[Bad]\nKind=Checkbox\nLabel=Bad\nDefault=maybe\n", .leftOut = "line 7, Default" },
			{ .name = "Checkbox: Default empty", .rows = "[Bad]\nKind=Checkbox\nLabel=Bad\nDefault=\n", .leftOut = "line 7, Default" },
			{ .name = "Checkbox: WhenMissing no word", .rows = "[Bad]\nKind=Checkbox\nLabel=Bad\nDefault=true\nWhenMissing=maybe\n", .leftOut = "line 8, WhenMissing" },
			{ .name = "Checkbox, MatchCase: Default in another case", .rows = "[Bad]\nKind=Checkbox\nLabel=Bad\nMatchCase=yes\nDefault=True\n", .leftOut = "line 8, Default" },
			{ .name = "Choice: Default not listed", .rows = "[Bad]\nKind=Choice\nLabel=Bad\nChoice=A\nChoice=B\nDefault=C\n", .leftOut = "line 9, Default" },
			{ .name = "Choice: WhenMissing not listed", .rows = "[Bad]\nKind=Choice\nLabel=Bad\nChoice=A\nChoice=B\nDefault=A\nWhenMissing=C\n", .leftOut = "line 10, WhenMissing" },
			{ .name = "Choice, MatchCase: Default in another case", .rows = "[Bad]\nKind=Choice\nLabel=Bad\nMatchCase=yes\nChoice=A\nChoice=B\nDefault=a\n", .leftOut = "line 10, Default" },
			{ .name = "Number: Default no number", .rows = "[Bad]\nKind=Number\nLabel=Bad\nMinimum=1\nMaximum=10\nDefault=many\n", .leftOut = "line 9, Default" },
			{ .name = "Number: Default beyond the range", .rows = "[Bad]\nKind=Number\nLabel=Bad\nMinimum=1\nMaximum=10\nDefault=11\n", .leftOut = "line 9, Default" },
			{ .name = "Number: Default more precise than Decimals", .rows = "[Bad]\nKind=Number\nLabel=Bad\nMinimum=1\nMaximum=10\nDecimals=0\nDefault=1.5\n", .leftOut = "line 10, Default" },
			{ .name = "Number: WhenMissing beyond the range", .rows = "[Bad]\nKind=Number\nLabel=Bad\nMinimum=1\nMaximum=10\nDefault=5\nWhenMissing=0\n", .leftOut = "line 10, WhenMissing" },
			{ .name = "Number: WhenMissing more precise", .rows = "[Bad]\nKind=Number\nLabel=Bad\nMinimum=1\nMaximum=10\nDefault=5\nWhenMissing=5.5\n", .leftOut = "line 10, WhenMissing" },
			{ .name = "Text: Default longer than MaximumLength", .rows = "[Bad]\nKind=Text\nLabel=Bad\nMaximumLength=3\nDefault=abcd\n", .leftOut = "line 8, Default" },
			{ .name = "Text: Default in quotes", .rows = "[Bad]\nKind=Text\nLabel=Bad\nDefault=\"quoted\"\n", .leftOut = "line 7, Default" },
			{ .name = "Text: Default with a control character", .rows = "[Bad]\nKind=Text\nLabel=Bad\nDefault=a\x01" "b\n", .leftOut = "line 7, Default" },
			{ .name = "Text, Keep: Default with ';'", .rows = "[Bad]\nKind=Text\nLabel=Bad\nCommentsAfterValues=Keep\nDefault=a;b\n", .leftOut = "line 8, Default" },
			{ .name = "Text: WhenMissing too long", .rows = "[Bad]\nKind=Text\nLabel=Bad\nMaximumLength=3\nDefault=abc\nWhenMissing=abcd\n", .leftOut = "line 9, WhenMissing" },
			{ .name = "Flags: Default naming a flag not declared", .rows = "[Bad]\nKind=Flags\nLabel=Bad\nFlag=A\nDefault=B\n", .leftOut = "line 8, Default" },
			{ .name = "Flags: WhenMissing naming a flag not declared", .rows = "[Bad]\nKind=Flags\nLabel=Bad\nFlag=A\nDefault=A\nWhenMissing=A,C\n", .leftOut = "line 9, WhenMissing" },

			// WhenMissingKey
			{ .name = "WhenMissingKey the row's own key", .rows = "[Bad]\nKind=Checkbox\nLabel=Bad\nDefault=true\nKey=Speed\nWhenMissingKey=SPEED\n", .leftOut = "line 9, WhenMissingKey" },
			{ .name = "WhenMissingKey the key the ID gives", .rows = "[Bad]\nKind=Checkbox\nLabel=Bad\nDefault=true\nWhenMissingKey=bad\n", .leftOut = "line 8, WhenMissingKey" },
			{ .name = "WhenMissingKey no ini can hold", .rows = "[Bad]\nKind=Checkbox\nLabel=Bad\nDefault=true\nWhenMissingKey=;Other\n", .leftOut = "line 8, WhenMissingKey" },

			// LaunchSwitch and BlockedByKey
			{ .name = "LaunchSwitch with its dash", .rows = "[Bad]\nKind=Checkbox\nLabel=Bad\nDefault=true\nLaunchSwitch=-VSync\n", .leftOut = "line 8, LaunchSwitch" },
			{ .name = "LaunchSwitch with a space", .rows = "[Bad]\nKind=Checkbox\nLabel=Bad\nDefault=true\nLaunchSwitch=V Sync\n", .leftOut = "line 8, LaunchSwitch" },
			{ .name = "LaunchSwitch with a value", .rows = "[Bad]\nKind=Checkbox\nLabel=Bad\nDefault=true\nLaunchSwitch=VSync:on\n", .leftOut = "line 8, LaunchSwitch" },
			{ .name = "LaunchSwitch empty", .rows = "[Bad]\nKind=Checkbox\nLabel=Bad\nDefault=true\nLaunchSwitch=\n", .leftOut = "line 8, LaunchSwitch" },
			{ .name = "LaunchSwitch of 65 characters", .rows = "[Bad]\nKind=Checkbox\nLabel=Bad\nDefault=true\nLaunchSwitch=A123456789B123456789C123456789D123456789E123456789F123456789G1234\n", .leftOut = "line 8, LaunchSwitch" },
			{ .name = "A second LaunchSwitch malformed", .rows = "[Bad]\nKind=Checkbox\nLabel=Bad\nDefault=true\nLaunchSwitch=VSync\nLaunchSwitch=-v\n", .leftOut = "line 9, LaunchSwitch" },
			{ .name = "LaunchSwitch on Flags", .rows = "[Bad]\nKind=Flags\nLabel=Bad\nFlag=A\nDefault=A\nLaunchSwitch=Zones\n", .leftOut = "line 9, LaunchSwitch" },
			{ .name = "BlockedByKey empty", .rows = "[Bad]\nKind=Checkbox\nLabel=Bad\nDefault=true\nBlockedByKey=\n", .leftOut = "line 8, BlockedByKey" },
			{ .name = "BlockedByKey starting with '#'", .rows = "[Bad]\nKind=Checkbox\nLabel=Bad\nDefault=true\nBlockedByKey=Other\nBlockedByKey=#Old\n", .leftOut = "line 9, BlockedByKey" },

			// EnabledBy
			{ .name = "EnabledBy naming no row", .rows = "[Bad]\nKind=Heading\nLabel=Bad\nEnabledBy=Nothing\n", .leftOut = "line 7, EnabledBy" },
			{ .name = "EnabledBy naming itself", .rows = "[Bad]\nKind=Checkbox\nLabel=Bad\nDefault=true\nEnabledBy=Bad\n", .leftOut = "line 8, EnabledBy" },
			{ .name = "EnabledBy empty", .rows = "[Bad]\nKind=Heading\nLabel=Bad\nEnabledBy=\n", .leftOut = "line 7, EnabledBy" },
			{ .name = "EnabledBy a '!' alone", .rows = "[Bad]\nKind=Heading\nLabel=Bad\nEnabledBy=!\n", .leftOut = "line 7, EnabledBy" },
			{ .name = "EnabledBy naming a later row", .rows = "[Bad]\nKind=Heading\nLabel=Bad\nEnabledBy=Later\n[Later]\nKind=Checkbox\nLabel=Later\nDefault=true\n", .leftOut = "line 7, EnabledBy", .keptCount = 2 },
			{ .name = "EnabledBy naming a row left out", .rows = "[Gone]\nKind=Checkbox\nLabel=Gone\n[Bad]\nKind=Heading\nLabel=Bad\nEnabledBy=Gone\n", .leftOut = "line 4, Default; line 10, EnabledBy" },
			{ .name = "EnabledBy ID naming a Choice", .rows = "[Mode]\nKind=Choice\nLabel=Mode\nChoice=A\nChoice=B\nDefault=A\n[Bad]\nKind=Heading\nLabel=Bad\nEnabledBy=Mode\n", .leftOut = "line 13, EnabledBy", .keptCount = 2 },
			{ .name = "EnabledBy !ID naming a Number", .rows = "[Count]\nKind=Number\nLabel=Count\nMinimum=1\nMaximum=9\nDefault=1\n[Bad]\nKind=Heading\nLabel=Bad\nEnabledBy=!Count\n", .leftOut = "line 13, EnabledBy", .keptCount = 2 },
			{ .name = "EnabledBy ID naming a Heading", .rows = "[Head]\nKind=Heading\nLabel=Head\n[Bad]\nKind=Heading\nLabel=Bad\nEnabledBy=Head\n", .leftOut = "line 10, EnabledBy", .keptCount = 2 },
			{ .name = "EnabledBy values naming a Checkbox", .rows = "[Box]\nKind=Checkbox\nLabel=Box\nDefault=true\n[Bad]\nKind=Heading\nLabel=Bad\nEnabledBy=Box:true\n", .leftOut = "line 11, EnabledBy", .keptCount = 2 },
			{ .name = "EnabledBy values naming Flags", .rows = "[Set]\nKind=Flags\nLabel=Set\nFlag=A\nDefault=A\n[Bad]\nKind=Heading\nLabel=Bad\nEnabledBy=Set:A\n", .leftOut = "line 12, EnabledBy", .keptCount = 2 },
			{ .name = "EnabledBy a value the Choice does not list", .rows = "[Mode]\nKind=Choice\nLabel=Mode\nChoice=A\nChoice=B\nDefault=A\n[Bad]\nKind=Heading\nLabel=Bad\nEnabledBy=Mode:A,C\n", .leftOut = "line 13, EnabledBy", .keptCount = 2 },
			{ .name = "EnabledBy no values after ':'", .rows = "[Mode]\nKind=Choice\nLabel=Mode\nChoice=A\nChoice=B\nDefault=A\n[Bad]\nKind=Heading\nLabel=Bad\nEnabledBy=Mode:\n", .leftOut = "line 13, EnabledBy", .keptCount = 2 },
			{ .name = "EnabledBy an empty value", .rows = "[Mode]\nKind=Choice\nLabel=Mode\nChoice=A\nChoice=B\nDefault=A\n[Bad]\nKind=Heading\nLabel=Bad\nEnabledBy=Mode:A,,B\n", .leftOut = "line 13, EnabledBy", .keptCount = 2 },
			{ .name = "EnabledBy '!' with values", .rows = "[Mode]\nKind=Choice\nLabel=Mode\nChoice=A\nChoice=B\nDefault=A\n[Bad]\nKind=Heading\nLabel=Bad\nEnabledBy=!Mode:A\n", .leftOut = "line 13, EnabledBy", .keptCount = 2 },
			{ .name = "EnabledBy, MatchCase Choice: a value in another case", .rows = "[Mode]\nKind=Choice\nLabel=Mode\nMatchCase=yes\nChoice=A\nChoice=B\nDefault=A\n[Bad]\nKind=Heading\nLabel=Bad\nEnabledBy=Mode:a\n", .leftOut = "line 14, EnabledBy", .keptCount = 2 },

			// The same file, section and key as an earlier row, named on the row's own
			// Key line, else its Section line, else its File line, else its header
			{ .name = "The same key, ignoring case", .rows = "[First]\nKind=Checkbox\nLabel=First\nDefault=true\nKey=Same\n[Bad]\nKind=Checkbox\nLabel=Bad\nDefault=true\nKey=SAME\n", .leftOut = "line 13, Key", .keptCount = 2 },
			{ .name = "A key the ID of an earlier row gives", .rows = "[Speed]\nKind=Checkbox\nLabel=Speed\nDefault=true\n[Bad]\nKind=Number\nLabel=Bad\nMinimum=1\nMaximum=9\nDefault=1\nKey=speed\n", .leftOut = "line 14, Key", .keptCount = 2 },
			{ .name = "The same place in another file and section case", .rows = "[First]\nKind=Checkbox\nLabel=First\nDefault=true\n[Bad]\nKind=Checkbox\nLabel=Bad\nDefault=true\nKey=FIRST\nFile=TEST.INI\nSection=test\n", .leftOut = "line 12, Key", .keptCount = 2 },
			{ .name = "The same place under MatchCase", .rows = "[First]\nKind=Checkbox\nLabel=First\nDefault=true\nMatchCase=yes\n[Bad]\nKind=Checkbox\nLabel=Bad\nDefault=true\nMatchCase=yes\nKey=first\n", .leftOut = "line 14, Key", .keptCount = 2 },
			{ .name = "The same place through the ID, the Section given", .rows = "[First]\nKind=Checkbox\nLabel=First\nDefault=true\nKey=Bad\nSection=Other\n[Bad]\nKind=Checkbox\nLabel=Bad\nDefault=true\nSection=other\n", .leftOut = "line 14, Section", .keptCount = 2 },
			{ .name = "The same place through the ID, the File given", .rows = "[First]\nKind=Checkbox\nLabel=First\nDefault=true\nKey=Bad\nFile=Other.ini\n[Bad]\nKind=Checkbox\nLabel=Bad\nDefault=true\nFile=OTHER.INI\n", .leftOut = "line 14, File", .keptCount = 2 },
			{ .name = "The same place through the ID, File and Section given", .rows = "[First]\nKind=Checkbox\nLabel=First\nDefault=true\nKey=Bad\n[Bad]\nKind=Checkbox\nLabel=Bad\nDefault=true\nFile=Test.ini\nSection=Test\n", .leftOut = "line 14, Section", .keptCount = 2 },
			{ .name = "The same place through the ID and the header's defaults", .rows = "[First]\nKind=Checkbox\nLabel=First\nDefault=true\nKey=Bad\n[Bad]\nKind=Checkbox\nLabel=Bad\nDefault=true\n", .leftOut = "line 9, Key", .keptCount = 2 },

			// Checkbox words
			{ .name = "On and Off the same word", .rows = "[Bad]\nKind=Checkbox\nLabel=Bad\nOn=yes\nOff=YES\nDefault=yes\n", .leftOut = "line 8, Off" },
			{ .name = "On the default Off word", .rows = "[Bad]\nKind=Checkbox\nLabel=Bad\nOn=false\nDefault=false\n", .leftOut = "line 7, On" },
			{ .name = "Off the default On word", .rows = "[Bad]\nKind=Checkbox\nLabel=Bad\nOff=TRUE\nDefault=true\n", .leftOut = "line 7, Off" },
			{ .name = "ReadOff holding the On word", .rows = "[Bad]\nKind=Checkbox\nLabel=Bad\nReadOff=0,true\nDefault=true\n", .leftOut = "line 7, ReadOff" },
			{ .name = "ReadOff holding the On word in another case", .rows = "[Bad]\nKind=Checkbox\nLabel=Bad\nOn=yes\nOff=no\nReadOff=YES\nDefault=yes\n", .leftOut = "line 9, ReadOff" },
			{ .name = "ReadOn holding the Off word in another case", .rows = "[Bad]\nKind=Checkbox\nLabel=Bad\nOn=yes\nOff=no\nReadOn=NO\nDefault=yes\n", .leftOut = "line 9, ReadOn" },
			{ .name = "A word in ReadOn and ReadOff in another case", .rows = "[Bad]\nKind=Checkbox\nLabel=Bad\nReadOn=y\nReadOff=Y\nDefault=true\n", .leftOut = "line 8, ReadOff" },
			{ .name = "ReadOn holding the Off word", .rows = "[Bad]\nKind=Checkbox\nLabel=Bad\nReadOn=False\nDefault=true\n", .leftOut = "line 7, ReadOn" },
			{ .name = "A word in ReadOn and ReadOff", .rows = "[Bad]\nKind=Checkbox\nLabel=Bad\nReadOn=1,yes\nReadOff=0,YES\nDefault=true\n", .leftOut = "line 8, ReadOff" },
			{ .name = "On with ','", .rows = "[Bad]\nKind=Checkbox\nLabel=Bad\nOn=a,b\nDefault=false\n", .leftOut = "line 7, On" },
			{ .name = "On with ';'", .rows = "[Bad]\nKind=Checkbox\nLabel=Bad\nOn=a;b\nDefault=false\n", .leftOut = "line 7, On" },
			{ .name = "Off with '#'", .rows = "[Bad]\nKind=Checkbox\nLabel=Bad\nOff=#off\nDefault=true\n", .leftOut = "line 7, Off" },
			{ .name = "On with a tab", .rows = "[Bad]\nKind=Checkbox\nLabel=Bad\nOn=a\tb\nDefault=false\n", .leftOut = "line 7, On" },
			{ .name = "On beyond ASCII", .rows = "[Bad]\nKind=Checkbox\nLabel=Bad\nOn=s\xC3\xAD\nDefault=false\n", .leftOut = "line 7, On" },
			{ .name = "On empty", .rows = "[Bad]\nKind=Checkbox\nLabel=Bad\nOn=\nDefault=false\n", .leftOut = "line 7, On" },
			{ .name = "An empty item in ReadOn", .rows = "[Bad]\nKind=Checkbox\nLabel=Bad\nReadOn=1,,2\nDefault=true\n", .leftOut = "line 7, ReadOn" },
			{ .name = "ReadOff empty", .rows = "[Bad]\nKind=Checkbox\nLabel=Bad\nReadOff=\nDefault=true\n", .leftOut = "line 7, ReadOff" },

			// Choice
			{ .name = "Choice: one value", .rows = "[Bad]\nKind=Choice\nLabel=Bad\nChoice=A\nDefault=A\n", .leftOut = "line 4, Choice" },
			{ .name = "Choice: no value", .rows = "[Bad]\nKind=Choice\nLabel=Bad\nDefault=A\n", .leftOut = "line 4, Choice" },
			{ .name = "Choice: a value with ','", .rows = "[Bad]\nKind=Choice\nLabel=Bad\nChoice=A\nChoice=B,C\nDefault=A\n", .leftOut = "line 8, Choice" },
			{ .name = "Choice: an empty value", .rows = "[Bad]\nKind=Choice\nLabel=Bad\nChoice=A\nChoice=|Empty\nDefault=A\n", .leftOut = "line 8, Choice" },
			{ .name = "Choice: a tab inside the value before the '|'", .rows = "[Bad]\nKind=Choice\nLabel=Bad\nChoice=A\nChoice=B\tC | Bee\nDefault=A\n", .leftOut = "line 8, Choice" },
			{ .name = "Choice: a value with a tab", .rows = "[Bad]\nKind=Choice\nLabel=Bad\nChoice=A\nChoice=B\tC\nDefault=A\n", .leftOut = "line 8, Choice" },
			{ .name = "Choice: a value beyond ASCII", .rows = "[Bad]\nKind=Choice\nLabel=Bad\nChoice=A\nChoice=caf\xC3\xA9\nDefault=A\n", .leftOut = "line 8, Choice" },
			{ .name = "Choice: a value of 65 bytes", .rows = "[Bad]\nKind=Choice\nLabel=Bad\nChoice=A\nChoice=A123456789B123456789C123456789D123456789E123456789F123456789G1234\nDefault=A\n", .leftOut = "line 8, Choice" },
			{ .name = "Choice: a value twice, ignoring case", .rows = "[Bad]\nKind=Choice\nLabel=Bad\nChoice=Auto\nChoice=AUTO|Again\nDefault=Auto\n", .leftOut = "line 8, Choice" },
			{ .name = "Choice, Keep: a value with ';'", .rows = "[Bad]\nKind=Choice\nLabel=Bad\nCommentsAfterValues=Keep\nChoice=A\nChoice=B;C\nDefault=A\n", .leftOut = "line 9, Choice" },
			{ .name = "Choice, Keep: a value with '#'", .rows = "[Bad]\nKind=Choice\nLabel=Bad\nCommentsAfterValues=Keep\nChoice=#A\nChoice=B\nDefault=B\n", .leftOut = "line 8, Choice" },
			{ .name = "Number: a named value that is a number", .rows = "[Bad]\nKind=Number\nLabel=Bad\nMinimum=1\nMaximum=9\nChoice=5\nDefault=1\n", .leftOut = "line 9, Choice" },
			{ .name = "Number: a named value that is a fraction", .rows = "[Bad]\nKind=Number\nLabel=Bad\nMinimum=1\nMaximum=9\nChoice=off\nChoice=-.5|Half\nDefault=1\n", .leftOut = "line 10, Choice" },

			// Flags
			{ .name = "Flags: no Flag", .rows = "[Bad]\nKind=Flags\nLabel=Bad\nDefault=\n", .leftOut = "line 4, Flag" },
			{ .name = "Flags: a name with a space", .rows = "[Bad]\nKind=Flags\nLabel=Bad\nFlag=A B\nDefault=\n", .leftOut = "line 7, Flag" },
			{ .name = "Flags: a name with a space before the '|'", .rows = "[Bad]\nKind=Flags\nLabel=Bad\nFlag=Farm fields | Farms\nDefault=\n", .leftOut = "line 7, Flag" },
			{ .name = "Flags: a name with the default separator", .rows = "[Bad]\nKind=Flags\nLabel=Bad\nFlag=A,B\nDefault=\n", .leftOut = "line 7, Flag" },
			{ .name = "Flags: a name with the row's separator", .rows = "[Bad]\nKind=Flags\nLabel=Bad\nSeparator=+\nFlag=A+B\nDefault=\n", .leftOut = "line 8, Flag" },
			{ .name = "Flags: an empty name", .rows = "[Bad]\nKind=Flags\nLabel=Bad\nFlag=A\nFlag=|Label\nDefault=\n", .leftOut = "line 8, Flag" },
			{ .name = "Flags: a name beyond ASCII", .rows = "[Bad]\nKind=Flags\nLabel=Bad\nFlag=Caf\xC3\xA9\nDefault=\n", .leftOut = "line 7, Flag" },
			{ .name = "Flags: a name of 65 bytes", .rows = "[Bad]\nKind=Flags\nLabel=Bad\nFlag=A123456789B123456789C123456789D123456789E123456789F123456789G1234\nDefault=\n", .leftOut = "line 7, Flag" },
			{ .name = "Flags: a name twice, ignoring case", .rows = "[Bad]\nKind=Flags\nLabel=Bad\nFlag=Zone\nFlag=ZONE\nDefault=\n", .leftOut = "line 8, Flag" },
			{ .name = "Flags, Keep: a name with ';'", .rows = "[Bad]\nKind=Flags\nLabel=Bad\nCommentsAfterValues=Keep\nFlag=A;B\nDefault=\n", .leftOut = "line 8, Flag" },
			{ .name = "Separator ';'", .rows = "[Bad]\nKind=Flags\nLabel=Bad\nSeparator=;\nFlag=A\nDefault=A\n", .leftOut = "line 7, Separator" },
			{ .name = "Separator '#'", .rows = "[Bad]\nKind=Flags\nLabel=Bad\nSeparator=#\nFlag=A\nDefault=A\n", .leftOut = "line 7, Separator" },
			{ .name = "Separator '='", .rows = "[Bad]\nKind=Flags\nLabel=Bad\nSeparator==\nFlag=A\nDefault=A\n", .leftOut = "line 7, Separator" },
			{ .name = "Separator '|'", .rows = "[Bad]\nKind=Flags\nLabel=Bad\nSeparator=|\nFlag=A\nDefault=A\n", .leftOut = "line 7, Separator" },
			{ .name = "Separator empty", .rows = "[Bad]\nKind=Flags\nLabel=Bad\nSeparator=\nFlag=A\nDefault=A\n", .leftOut = "line 7, Separator" },
			{ .name = "Separator of two characters", .rows = "[Bad]\nKind=Flags\nLabel=Bad\nSeparator=++\nFlag=A\nDefault=A\n", .leftOut = "line 7, Separator" },
			{ .name = "Separator beyond ASCII", .rows = "[Bad]\nKind=Flags\nLabel=Bad\nSeparator=\xC2\xA7\nFlag=A\nDefault=A\n", .leftOut = "line 7, Separator" },

			// Number
			{ .name = "Number: Minimum missing", .rows = "[Bad]\nKind=Number\nLabel=Bad\nMaximum=9\nDefault=1\n", .leftOut = "line 4, Minimum" },
			{ .name = "Number: Maximum missing", .rows = "[Bad]\nKind=Number\nLabel=Bad\nMinimum=1\nDefault=1\n", .leftOut = "line 4, Maximum" },
			{ .name = "Number: Minimum no number", .rows = "[Bad]\nKind=Number\nLabel=Bad\nMinimum=low\nMaximum=9\nDefault=1\n", .leftOut = "line 7, Minimum" },
			{ .name = "Number: Minimum empty", .rows = "[Bad]\nKind=Number\nLabel=Bad\nMinimum=\nMaximum=9\nDefault=1\n", .leftOut = "line 7, Minimum" },
			{ .name = "Number: Maximum with an exponent", .rows = "[Bad]\nKind=Number\nLabel=Bad\nMinimum=1\nMaximum=1e3\nDefault=1\n", .leftOut = "line 8, Maximum" },
			{ .name = "Number: Minimum below -2000000000", .rows = "[Bad]\nKind=Number\nLabel=Bad\nMinimum=-2000000001\nMaximum=0\nDefault=0\n", .leftOut = "line 7, Minimum" },
			{ .name = "Number: Maximum above 2000000000", .rows = "[Bad]\nKind=Number\nLabel=Bad\nMinimum=0\nMaximum=2000000001\nDefault=0\n", .leftOut = "line 8, Maximum" },
			{ .name = "Number: Maximum above 2000000000 by a fraction", .rows = "[Bad]\nKind=Number\nLabel=Bad\nMinimum=0\nMaximum=2000000000.5\nDefault=0\n", .leftOut = "line 8, Maximum" },
			{ .name = "Number: Minimum above Maximum", .rows = "[Bad]\nKind=Number\nLabel=Bad\nMinimum=10\nMaximum=1\nDefault=5\n", .leftOut = "line 7, Minimum" },
			{ .name = "Number: Decimals 5", .rows = "[Bad]\nKind=Number\nLabel=Bad\nMinimum=0\nMaximum=1\nDecimals=5\nDefault=0\n", .leftOut = "line 9, Decimals" },
			{ .name = "Number: Decimals in words", .rows = "[Bad]\nKind=Number\nLabel=Bad\nMinimum=0\nMaximum=1\nDecimals=two\nDefault=0\n", .leftOut = "line 9, Decimals" },
			{ .name = "Number: Decimals -1", .rows = "[Bad]\nKind=Number\nLabel=Bad\nMinimum=0\nMaximum=1\nDecimals=-1\nDefault=0\n", .leftOut = "line 9, Decimals" },
			{ .name = "Number: fewer Decimals than Minimum has", .rows = "[Bad]\nKind=Number\nLabel=Bad\nMinimum=0.5\nMaximum=1\nDecimals=0\nDefault=1\n", .leftOut = "line 7, Minimum" },
			{ .name = "Number: fewer Decimals than Step has", .rows = "[Bad]\nKind=Number\nLabel=Bad\nMinimum=0\nMaximum=1\nStep=0.05\nDecimals=1\nDefault=1\n", .leftOut = "line 9, Step" },
			{ .name = "Number: five places without Decimals", .rows = "[Bad]\nKind=Number\nLabel=Bad\nMinimum=0\nMaximum=1.12345\nDefault=1\n", .leftOut = "line 8, Maximum" },
			{ .name = "Number: Step 0", .rows = "[Bad]\nKind=Number\nLabel=Bad\nMinimum=0\nMaximum=9\nStep=0\nDefault=1\n", .leftOut = "line 9, Step" },
			{ .name = "Number: Step negative", .rows = "[Bad]\nKind=Number\nLabel=Bad\nMinimum=0\nMaximum=9\nStep=-1\nDefault=1\n", .leftOut = "line 9, Step" },
			{ .name = "Number: Step no number", .rows = "[Bad]\nKind=Number\nLabel=Bad\nMinimum=0\nMaximum=9\nStep=x\nDefault=1\n", .leftOut = "line 9, Step" },
			{ .name = "Number: too many steps", .rows = "[Bad]\nKind=Number\nLabel=Bad\nMinimum=-2000000000\nMaximum=2000000000\nDefault=0\n", .leftOut = "line 4, Step" },
			{ .name = "Number: too many steps of the Step given", .rows = "[Bad]\nKind=Number\nLabel=Bad\nMinimum=0\nMaximum=2000000000\nStep=0.5\nDefault=0\n", .leftOut = "line 9, Step" },
			{ .name = "Number: 2147483648 steps", .rows = "[Bad]\nKind=Number\nLabel=Bad\nMinimum=-147483648\nMaximum=2000000000\nDefault=0\n", .leftOut = "line 4, Step" },
			{ .name = "Number: 2147483648 steps of four places", .rows = "[Bad]\nKind=Number\nLabel=Bad\nMinimum=0\nMaximum=214748.3648\nDefault=0\n", .leftOut = "line 4, Step" },

			// Text
			{ .name = "Text: MaximumLength 0", .rows = "[Bad]\nKind=Text\nLabel=Bad\nMaximumLength=0\nDefault=\n", .leftOut = "line 7, MaximumLength" },
			{ .name = "Text: MaximumLength 1025", .rows = "[Bad]\nKind=Text\nLabel=Bad\nMaximumLength=1025\nDefault=\n", .leftOut = "line 7, MaximumLength" },
			{ .name = "Text: MaximumLength in words", .rows = "[Bad]\nKind=Text\nLabel=Bad\nMaximumLength=long\nDefault=\n", .leftOut = "line 7, MaximumLength" },

			// Words that change what is written or how it is read
			{ .name = "Hidden maybe", .rows = "[Bad]\nKind=Checkbox\nLabel=Bad\nDefault=true\nHidden=maybe\n", .leftOut = "line 8, Hidden" },
			{ .name = "Required 1", .rows = "[Bad]\nKind=Checkbox\nLabel=Bad\nDefault=true\nRequired=1\n", .leftOut = "line 8, Required" },
			{ .name = "AddKey true", .rows = "[Bad]\nKind=Checkbox\nLabel=Bad\nDefault=true\nAddKey=true\n", .leftOut = "line 8, AddKey" },
			{ .name = "MatchCase sure", .rows = "[Bad]\nKind=Checkbox\nLabel=Bad\nDefault=true\nMatchCase=sure\n", .leftOut = "line 8, MatchCase" },
			{ .name = "CommentsAfterValues Cut", .rows = "[Bad]\nKind=Checkbox\nLabel=Bad\nDefault=true\nCommentsAfterValues=Cut\n", .leftOut = "line 8, CommentsAfterValues" },
		};

		// Rows near the limits that are kept, each after STANDARD_HEADER
		constexpr KeptCase KEPT_CASES[] = {
			{ "An ID of 64 characters", "[A123456789B123456789C123456789D123456789E123456789F123456789G123]\nKind=Heading\nLabel=Row\n", "A123456789B123456789C123456789D123456789E123456789F123456789G123" },
			{ "An ID of every character allowed", "[Az09._-]\nKind=Heading\nLabel=Row\n", "Az09._-" },
			{ "IDs that share a beginning", "[Row]\nKind=Heading\nLabel=Row\n[Row2]\nKind=Heading\nLabel=Row\n", "Row,Row2" },
			{ "Words with inner spaces", "[Row]\nKind=Checkbox\nLabel=Row\nOn=turned on\nOff=turned off\nDefault=turned on\n", "Row" },
			{ "Words of 64 bytes", "[Row]\nKind=Checkbox\nLabel=Row\nOn=A123456789B123456789C123456789D123456789E123456789F123456789G123\nDefault=false\n", "Row" },
			{ "MatchCase: On and Off differing in case", "[Row]\nKind=Checkbox\nLabel=Row\nMatchCase=yes\nOn=yes\nOff=YES\nDefault=yes\n", "Row" },
			{ "MatchCase: read words differing in case from On and Off", "[Row]\nKind=Checkbox\nLabel=Row\nMatchCase=yes\nOn=yes\nOff=no\nReadOff=YES\nReadOn=NO\nDefault=yes\n", "Row" },
			{ "MatchCase: one word in both lists in different case", "[Row]\nKind=Checkbox\nLabel=Row\nMatchCase=yes\nReadOn=y\nReadOff=Y\nDefault=true\n", "Row" },
			{ "MatchCase: choices differing in case", "[Row]\nKind=Choice\nLabel=Row\nMatchCase=yes\nChoice=Auto\nChoice=AUTO\nDefault=AUTO\n", "Row" },
			{ "MatchCase: WhenMissingKey differing in case", "[Row]\nKind=Checkbox\nLabel=Row\nMatchCase=yes\nDefault=true\nWhenMissingKey=row\n", "Row" },
			{ "Drop: a choice with ';' and '#'", "[Row]\nKind=Choice\nLabel=Row\nChoice=a;b\nChoice=#c\nDefault=a;b\n", "Row" },
			{ "A choice of 64 bytes and a label with '|'", "[Row]\nKind=Choice\nLabel=Row\nChoice=A123456789B123456789C123456789D123456789E123456789F123456789G123\nChoice=B|One | two\nDefault=B\n", "Row" },
			{ "A named value that is no number", "[Row]\nKind=Number\nLabel=Row\nMinimum=1\nMaximum=9\nChoice=1e3\nChoice=+1\nDefault=+1\n", "Row" },
			{ "Flags: ',' in a name under another separator", "[Row]\nKind=Flags\nLabel=Row\nSeparator=+\nFlag=A,B\nFlag=C\nDefault=A,B+C\n", "Row" },
			{ "Flags: an explicit ','", "[Row]\nKind=Flags\nLabel=Row\nSeparator=,\nFlag=A\nDefault=A\n", "Row" },
			{ "Flags, Drop: ';' in a name", "[Row]\nKind=Flags\nLabel=Row\nFlag=A;B\nDefault=A;B\n", "Row" },
			{ "Flags: an empty Default", "[Row]\nKind=Flags\nLabel=Row\nFlag=A\nDefault=\n", "Row" },
			{ "MatchCase: flags differing in case", "[Row]\nKind=Flags\nLabel=Row\nMatchCase=yes\nFlag=Zone\nFlag=ZONE\nDefault=ZONE\n", "Row" },
			{ "A flag name of 64 bytes", "[Row]\nKind=Flags\nLabel=Row\nFlag=A123456789B123456789C123456789D123456789E123456789F123456789G123\nDefault=\n", "Row" },
			{ "Spaces around the '|' of a choice and a flag", "[Row]\nKind=Choice\nLabel=Row\nChoice=Auto | On\nChoice=Off  |  Off\nChoice=Log only\t|\tShadow\nDefault=Auto\n[Row2]\nKind=Flags\nLabel=Row\nFlag=Agriculture | Farm fields\nFlag=KickOut |\nDefault=Agriculture\n", "Row,Row2" },
			{ "Number: 2000000000 steps", "[Row]\nKind=Number\nLabel=Row\nMinimum=0\nMaximum=2000000000\nDefault=0\n", "Row" },
			{ "Number: the widest range in steps of 2", "[Row]\nKind=Number\nLabel=Row\nMinimum=-2000000000\nMaximum=2000000000\nStep=2\nDefault=0\n", "Row" },
			{ "Number: exactly 2147483647 steps", "[Row]\nKind=Number\nLabel=Row\nMinimum=-147483647\nMaximum=2000000000\nDefault=0\n", "Row" },
			{ "Number: exactly 2147483647 steps of four places", "[Row]\nKind=Number\nLabel=Row\nMinimum=0\nMaximum=214748.3647\nDefault=0\n", "Row" },
			{ "Number: the widest range in four places", "[Row]\nKind=Number\nLabel=Row\nMinimum=-2000000000.0000\nMaximum=2000000000.0000\nStep=10000\nDefault=0\n", "Row" },
			{ "Number: the most places", "[Row]\nKind=Number\nLabel=Row\nMinimum=-0.0001\nMaximum=0.0001\nDefault=0\n", "Row" },
			{ "Number: Minimum equal to Maximum", "[Row]\nKind=Number\nLabel=Row\nMinimum=5\nMaximum=5\nDefault=5\n", "Row" },
			{ "Text: MaximumLength 1 and 1024", "[Row]\nKind=Text\nLabel=Row\nMaximumLength=1\nDefault=a\n[Row2]\nKind=Text\nLabel=Row\nMaximumLength=1024\nDefault=\n", "Row,Row2" },
			{ "Indent 0, 1 and 2", "[Row]\nKind=Heading\nLabel=Row\nIndent=0\n[Row1]\nKind=Note\nLabel=Row\nIndent=1\n[Row2]\nKind=Checkbox\nLabel=Row\nIndent=2\nDefault=true\n", "Row,Row1,Row2" },
			{ "EnabledBy with spaces around its parts", "[Mode]\nKind=Choice\nLabel=Mode\nChoice=A\nChoice=B\nDefault=A\n[Row]\nKind=Heading\nLabel=Row\nEnabledBy=mode : b , A\n", "Mode,Row" },
			{ "EnabledBy on every kind", "[Box]\nKind=Checkbox\nLabel=Box\nDefault=true\n[Row]\nKind=Note\nLabel=Row\nEnabledBy=!Box\n[Row2]\nKind=Text\nLabel=Row\nDefault=\nEnabledBy=Box\n", "Box,Row,Row2" },
			{ "Two rows of one key in different files", "[Row]\nKind=Checkbox\nLabel=Row\nDefault=true\n[Row2]\nKind=Checkbox\nLabel=Row\nDefault=true\nKey=Row\nFile=Other.ini\n", "Row,Row2" },
			{ "Two rows of one key in different sections", "[Row]\nKind=Checkbox\nLabel=Row\nDefault=true\n[Row2]\nKind=Checkbox\nLabel=Row\nDefault=true\nKey=Row\nSection=Other\n", "Row,Row2" },
			{ "Words in any case", "[Row]\nKind=CHECKBOX\nLabel=Row\nDefault=true\nHidden=YES\nRequired=No\nAddKey=yEs\nMatchCase=NO\nCommentsAfterValues=keep\nEffect=NOW\n", "Row" },
			{ "Field names in any case", "[Row]\nKIND=Checkbox\nlabel=Row\ndefault=true\n", "Row" },
		};

		// Rows kept with something ignored (4.6), each after STANDARD_HEADER unless it gives a
		// header of its own
		constexpr IgnoredCase IGNORED_CASES[] = {
			{ .name = "An unknown row field", .rows = "[Row]\nKind=Heading\nLabel=Row\nColour=red\n", .ignored = "line 7, Colour" },
			{ .name = "A stray line in a row", .rows = "[Row]\nKind=Heading\nLabel=Row\njust words\n", .ignored = "line 7" },
			{ .name = "A line with nothing before its '='", .rows = "[Row]\nKind=Heading\nLabel=Row\n= value\n", .ignored = "line 7" },
			{ .name = "An unclosed bracket in a row", .rows = "[Row]\nKind=Heading\nLabel=Row\n[Unclosed\n", .ignored = "line 7" },
			{ .name = "An unknown Style on a Choice", .rows = "[Row]\nKind=Choice\nLabel=Row\nChoice=A\nChoice=B\nDefault=A\nStyle=Carousel\n", .ignored = "line 10, Style" },
			{ .name = "An unknown Style on a Number", .rows = "[Row]\nKind=Number\nLabel=Row\nMinimum=1\nMaximum=9\nDefault=1\nStyle=Knob\n", .ignored = "line 10, Style" },
			{ .name = "A Number's Style on a Choice", .rows = "[Row]\nKind=Choice\nLabel=Row\nChoice=A\nChoice=B\nDefault=A\nStyle=Slider\n", .ignored = "line 10, Style" },
			{ .name = "An unknown Effect", .rows = "[Row]\nKind=Checkbox\nLabel=Row\nDefault=true\nEffect=NextWeek\n", .ignored = "line 8, Effect" },
			{ .name = "On on a Choice", .rows = "[Row]\nKind=Choice\nLabel=Row\nChoice=A\nChoice=B\nDefault=A\nOn=yes\n", .ignored = "line 10, On" },
			{ .name = "ReadOn on a Text", .rows = "[Row]\nKind=Text\nLabel=Row\nDefault=\nReadOn=1\n", .ignored = "line 8, ReadOn" },
			{ .name = "Minimum on a Checkbox", .rows = "[Row]\nKind=Checkbox\nLabel=Row\nDefault=true\nMinimum=1\n", .ignored = "line 8, Minimum" },
			{ .name = "Decimals on a Choice", .rows = "[Row]\nKind=Choice\nLabel=Row\nChoice=A\nChoice=B\nDefault=A\nDecimals=2\n", .ignored = "line 10, Decimals" },
			{ .name = "Unit on a Choice", .rows = "[Row]\nKind=Choice\nLabel=Row\nChoice=A\nChoice=B\nDefault=A\nUnit=px\n", .ignored = "line 10, Unit" },
			{ .name = "MaximumLength on a Number", .rows = "[Row]\nKind=Number\nLabel=Row\nMinimum=1\nMaximum=9\nDefault=1\nMaximumLength=5\n", .ignored = "line 10, MaximumLength" },
			{ .name = "Choice on Flags", .rows = "[Row]\nKind=Flags\nLabel=Row\nFlag=A\nDefault=A\nChoice=B\n", .ignored = "line 9, Choice" },
			{ .name = "Flag on a Choice", .rows = "[Row]\nKind=Choice\nLabel=Row\nChoice=A\nChoice=B\nDefault=A\nFlag=C\n", .ignored = "line 10, Flag" },
			{ .name = "Separator on a Choice", .rows = "[Row]\nKind=Choice\nLabel=Row\nChoice=A\nChoice=B\nDefault=A\nSeparator=;\n", .ignored = "line 10, Separator" },
			{ .name = "Style on a Checkbox", .rows = "[Row]\nKind=Checkbox\nLabel=Row\nDefault=true\nStyle=Slider\n", .ignored = "line 8, Style" },
			{ .name = "Default on a Heading", .rows = "[Row]\nKind=Heading\nLabel=Row\nDefault=maybe\n", .ignored = "line 7, Default" },
			{ .name = "Section and Key on a Heading", .rows = "[Row]\nKind=Heading\nLabel=Row\nSection=;\nKey=\n", .ignored = "line 7, Section; line 8, Key" },
			{ .name = "Hidden on a Heading", .rows = "[Row]\nKind=Heading\nLabel=Row\nHidden=maybe\n", .ignored = "line 7, Hidden" },
			{ .name = "Effect on a Heading", .rows = "[Row]\nKind=Heading\nLabel=Row\nEffect=Now\n", .ignored = "line 7, Effect" },
			{ .name = "Description on a Note", .rows = "[Row]\nKind=Note\nLabel=Row\nDescription=More\n", .ignored = "line 7, Description" },
			{ .name = "LaunchSwitch on a Note", .rows = "[Row]\nKind=Note\nLabel=Row\nLaunchSwitch=-bad\n", .ignored = "line 7, LaunchSwitch" },
			{ .name = "BlockedByKey on a Note", .rows = "[Row]\nKind=Note\nLabel=Row\nBlockedByKey=\n", .ignored = "line 7, BlockedByKey" },
			{ .name = "A stray line before an unknown field", .rows = "[Row]\nKind=Heading\nLabel=Row\nColour=red\nstray\n", .ignored = "line 8; line 7, Colour" },
			{ .name = "An unknown header field", .rows = "[Row]\nKind=Heading\nLabel=Row\n", .ignored = "line 3, Colour", .header = "[OptionsAPI]\nFormat=1\nColour=red\n" },
			{ .name = "A row field in the header", .rows = "[Row]\nKind=Heading\nLabel=Row\n", .ignored = "line 3, Kind", .header = "[OptionsAPI]\nFormat=1\nKind=Checkbox\n" },
			{ .name = "A stray header line", .rows = "[Row]\nKind=Heading\nLabel=Row\n", .ignored = "line 3", .header = "[OptionsAPI]\nFormat=1\nstray\n" },
			{ .name = "An unknown Effect in the header", .rows = "[Row]\nKind=Checkbox\nLabel=Row\nDefault=true\n", .ignored = "line 4, Effect", .header = "[OptionsAPI]\nFormat=1\nSection=Test\nEffect=Soon\n" },
		};

		// ParseFileVersion: 1 to 4 parts of 1 to 5 digits, each at most 65535
		constexpr VersionCase VERSION_CASES[] = {
			{ "1", 0, true, { 1, 0, 0, 0 } },
			{ "1", 65535, true, { 1, 65535, 65535, 65535 } },
			{ "1.2", 0, true, { 1, 2, 0, 0 } },
			{ "1.2", 65535, true, { 1, 2, 65535, 65535 } },
			{ "1.2.3", 7, true, { 1, 2, 3, 7 } },
			{ "1.2.3.4", 65535, true, { 1, 2, 3, 4 } },
			{ "65535.0.65535.0", 9, true, { 65535, 0, 65535, 0 } },
			{ "00001.00002", 0, true, { 1, 2, 0, 0 } },
			{ "0", 0, true, { 0, 0, 0, 0 } },
			{ "65536", 0, false },
			{ "000001", 0, false },
			{ "1.2.3.4.5", 0, false },
			{ "", 0, false },
			{ ".", 0, false },
			{ "1.", 0, false },
			{ ".1", 0, false },
			{ "1..2", 0, false },
			{ " 1", 0, false },
			{ "1 ", 0, false },
			{ "1.2a", 0, false },
			{ "-1", 0, false },
			{ "+1", 0, false },
			{ "1,2", 0, false },
			{ "v1.2", 0, false },
		};

		// The rows of Department of Efficiency's entry, in their order, as 6.4's table
		// gives them
		constexpr ExpectedRow DEPARTMENT_ROWS[] = {
			{ .id = "FinanceMode", .kind = SettingKind::Choice, .section = "AutoFinance", .key = "Mode", .defaultValue = "Auto", .whenMissing = "Off" },
			{ .id = "Education", .section = "AutoFinance", .key = "Education", .defaultValue = "true", .whenMissing = "true", .enabledBy = "FinanceMode:Shadow,Auto" },
			{ .id = "Health", .section = "AutoFinance", .key = "Health", .defaultValue = "true", .whenMissing = "true", .enabledBy = "FinanceMode:Shadow,Auto" },
			{ .id = "EducationReserve", .kind = SettingKind::Number, .section = "AutoFinance", .key = "EducationReservePercent", .defaultValue = "5", .whenMissing = "5", .enabledBy = "Education", .whenMissingKey = "ReservePercent" },
			{ .id = "HealthReserve", .kind = SettingKind::Number, .section = "AutoFinance", .key = "HealthReservePercent", .defaultValue = "5", .whenMissing = "5", .enabledBy = "Health", .whenMissingKey = "ReservePercent" },
			{ .id = "UtilityWatch", .section = "UtilityResearch", .key = "Enabled", .defaultValue = "true", .whenMissing = "true" },
			{ .id = "UtilityMode", .kind = SettingKind::Choice, .section = "UtilityResearch", .key = "Mode", .defaultValue = "Auto", .whenMissing = "Off", .enabledBy = "UtilityWatch" },
			{ .id = "UnifiedAuto", .section = "UtilityResearch", .key = "EnableUnifiedAuto", .defaultValue = "true", .whenMissing = "false", .enabledBy = "UtilityMode:Auto" },
			{ .id = "PlanPower", .section = "UtilityResearch", .key = "Power", .defaultValue = "true", .whenMissing = "true", .enabledBy = "UtilityMode:Shadow,Auto" },
			{ .id = "PlanWater", .section = "UtilityResearch", .key = "Water", .defaultValue = "true", .whenMissing = "true", .enabledBy = "UtilityMode:Shadow,Auto" },
			{ .id = "AutoPower", .section = "UtilityResearch", .key = "AutoPower", .defaultValue = "true", .whenMissing = "false", .enabledBy = "UtilityMode:Shadow,Auto" },
			{ .id = "PowerReserve", .kind = SettingKind::Number, .section = "UtilityResearch", .key = "PowerReservePercent", .defaultValue = "20", .whenMissing = "20", .enabledBy = "AutoPower", .blockedByKeys = "PowerReserve" },
			{ .id = "PowerAging", .section = "UtilityResearch", .key = "ConsiderPowerAging", .defaultValue = "false", .whenMissing = "false", .enabledBy = "AutoPower" },
			{ .id = "AutoWater", .section = "UtilityResearch", .key = "AutoWater", .defaultValue = "true", .whenMissing = "false", .enabledBy = "UtilityMode:Shadow,Auto" },
			{ .id = "WaterReserve", .kind = SettingKind::Number, .section = "UtilityResearch", .key = "WaterReservePercent", .defaultValue = "10", .whenMissing = "10", .enabledBy = "AutoWater", .blockedByKeys = "WaterReserve" },
			{ .id = "WaterPipes", .section = "UtilityResearch", .key = "ProtectWaterPipes", .defaultValue = "true", .whenMissing = "true", .enabledBy = "AutoWater" },
			{ .id = "AutoGarbage", .section = "UtilityResearch", .key = "AutoGarbage", .defaultValue = "true", .whenMissing = "false", .enabledBy = "UtilityMode:Shadow,Auto" },
			{ .id = "GarbageReserve", .kind = SettingKind::Number, .section = "UtilityResearch", .key = "GarbageReservePercent", .defaultValue = "2", .whenMissing = "2", .enabledBy = "AutoGarbage", .blockedByKeys = "GarbageReserve" },
			{ .id = "LandfillAdvice", .section = "UtilityResearch", .key = "WarnLandfillSizeSavings", .defaultValue = "false", .whenMissing = "false", .enabledBy = "AutoGarbage" },
			{ .id = "LandfillThreshold", .kind = SettingKind::Number, .section = "UtilityResearch", .key = "LandfillSavingsAlertThreshold", .defaultValue = "25", .whenMissing = "25", .enabledBy = "LandfillAdvice" },
			{ .id = "AutoDeals", .section = "UtilityResearch", .key = "AutoDeals", .defaultValue = "true", .whenMissing = "false", .enabledBy = "UtilityMode:Shadow,Auto" },
			{ .id = "Arbitrage", .section = "UtilityResearch", .key = "AllowUtilityArbitrage", .defaultValue = "false", .whenMissing = "false", .enabledBy = "AutoDeals" },
			{ .id = "TradePower", .section = "UtilityResearch", .key = "AutoTradePower", .defaultValue = "true", .whenMissing = "true", .enabledBy = "AutoDeals" },
			{ .id = "TradeWater", .section = "UtilityResearch", .key = "AutoTradeWater", .defaultValue = "true", .whenMissing = "true", .enabledBy = "AutoDeals" },
			{ .id = "TradeGarbage", .section = "UtilityResearch", .key = "AutoTradeGarbage", .defaultValue = "true", .whenMissing = "true", .enabledBy = "AutoDeals" },
			{ .id = "DemolitionMode", .kind = SettingKind::Choice, .section = "LotDemolition", .key = "Mode", .defaultValue = "Off", .whenMissing = "Off" },
			{ .id = "DemolishDestroyed", .section = "LotDemolition", .key = "DemolishDestroyed", .defaultValue = "false", .whenMissing = "true", .enabledBy = "DemolitionMode:Shadow,Auto" },
			{ .id = "DestroyedDays", .kind = SettingKind::Number, .section = "LotDemolition", .key = "DestroyedAfterDays", .defaultValue = "30", .whenMissing = "30", .enabledBy = "DemolishDestroyed" },
			{ .id = "Ruins", .section = "LotDemolition", .key = "DemolishMunicipalAndHistoricRuins", .defaultValue = "false", .whenMissing = "false", .enabledBy = "DemolishDestroyed" },
			{ .id = "DemolishAbandoned", .section = "LotDemolition", .key = "DemolishAbandoned", .defaultValue = "false", .whenMissing = "true", .enabledBy = "DemolitionMode:Shadow,Auto" },
			{ .id = "AbandonedDays", .kind = SettingKind::Number, .section = "LotDemolition", .key = "AbandonedAfterDays", .defaultValue = "365", .whenMissing = "365", .enabledBy = "DemolishAbandoned" },
			{ .id = "AbandonedZones", .kind = SettingKind::Flags, .section = "LotDemolition", .key = "AbandonedZones", .defaultValue = "Residential,Commercial,Industrial", .whenMissing = "Residential,Commercial,Industrial", .enabledBy = "DemolishAbandoned" },
			{ .id = "AbandonedReasons", .kind = SettingKind::Flags, .section = "LotDemolition", .key = "AbandonedReasons", .defaultValue = "LowDesirability,CommuteTime,LowDemand", .whenMissing = "LowDesirability,CommuteTime,LowDemand", .enabledBy = "DemolishAbandoned" },
			{ .id = "BudgetLimit", .section = "LotDemolition", .key = "LimitMonthlyBudget", .defaultValue = "false", .whenMissing = "false" },
			{ .id = "Budget", .kind = SettingKind::Number, .section = "LotDemolition", .key = "MonthlyBudget", .defaultValue = "1000", .whenMissing = "1000", .enabledBy = "BudgetLimit" },
		};

		// Department of Efficiency's numbers, in the parsers' own ranges
		constexpr ExpectedNumber DEPARTMENT_NUMBERS[] = {
			{ .id = "EducationReserve", .minimum = 0, .maximum = 50, .unit = "%" },
			{ .id = "HealthReserve", .minimum = 0, .maximum = 50, .unit = "%" },
			{ .id = "PowerReserve", .minimum = 10, .maximum = 50, .unit = "%" },
			{ .id = "WaterReserve", .minimum = 10, .maximum = 50, .unit = "%" },
			{ .id = "GarbageReserve", .minimum = 2, .maximum = 20, .unit = "%" },
			{ .id = "LandfillThreshold", .minimum = 20, .maximum = 50, .unit = "%" },
			{ .id = "DestroyedDays", .minimum = 1, .maximum = 3650, .unit = "days", .style = NumberStyle::Field },
			{ .id = "AbandonedDays", .minimum = 1, .maximum = 7300, .unit = "days", .style = NumberStyle::Field },
			{ .id = "Budget", .minimum = 0, .maximum = 2000000000, .step = 1000, .unit = "\xC2\xA7 a month", .style = NumberStyle::Field },
		};

		// What each of Department of Efficiency's sections says about when it is read again
		constexpr std::string_view FINANCE_EFFECT_NOTE = "Department of Efficiency reads this at the start of the next game month, and when a city loads.";
		constexpr std::string_view UTILITY_EFFECT_NOTE = "Department of Efficiency reads this on the next game day (the next month while Watch power, water and sanitation is off), and when a city loads.";
		constexpr std::string_view DEMOLITION_EFFECT_NOTE = "Department of Efficiency reads this within ten game days, and when a city loads.";

		// Revision: a whole number up to 4294967295, default 1, anything else put right to 1.
		// Ten digits are fine, so a date and a serial read as written (4.1).
		constexpr RevisionCase REVISION_CASES[] = {
			{ "", 1, "" },
			{ "Revision=7\n", 7, "" },
			{ "Revision=0\n", 0, "" },
			{ "Revision=1234567890\n", 1234567890u, "" },
			{ "Revision=2026121701\n", 2026121701u, "" },
			{ "Revision=4294967295\n", 4294967295u, "" },
			{ "Revision=000000000000000000007\n", 7, "" },
			{ "Revision=4294967296\n", 1, "line 3, Revision" },
			{ "Revision=99999999999999999999\n", 1, "line 3, Revision" },
			{ "Revision=abc\n", 1, "line 3, Revision" },
			{ "Revision=-1\n", 1, "line 3, Revision" },
			{ "Revision=+1\n", 1, "line 3, Revision" },
			{ "Revision=2.5\n", 1, "line 3, Revision" },
			{ "Revision=\n", 1, "line 3, Revision" },
		};

		// Indent only changes the look, so a bad one is put right on its line and the row kept
		// (4.4, 4.6): a whole number above 2 is 2, anything that is no whole number 0
		constexpr IndentCase INDENT_CASES[] = {
			{ "0", 0, "" },
			{ "2", 2, "" },
			{ "002", 2, "" },
			{ "3", 2, "line 8, Indent" },
			{ "4294967295", 2, "line 8, Indent" },
			{ "99999999999999999999", 2, "line 8, Indent" },
			{ "-1", 0, "line 8, Indent" },
			{ "1.5", 0, "line 8, Indent" },
			{ "+1", 0, "line 8, Indent" },
			{ "one", 0, "line 8, Indent" },
			{ "", 0, "line 8, Indent" },
		};

		// MinimumLevel for a level 1 plugin: a level it cannot read is one it cannot be sure
		// it meets
		constexpr LevelCase LEVEL_CASES[] = {
			{ "1", false, 1 },
			{ "01", false, 1 },
			{ "0", true, 1 },
			{ "x", true, 1 },
			{ "", true, 1 },
			{ "-1", true, 1 },
			{ "1.0", true, 1 },
			{ "3", true, 3 },
		};

		// Decimals from the most places among Minimum, Maximum, Step and Default, Step
		// one unit of the last place
		constexpr NumberDefaultCase NUMBER_DEFAULT_CASES[] = {
			{ "From Step", "Minimum=0.5\nMaximum=3\nStep=0.25\nDefault=1\n", 2, 50, 300, 25, "1.00" },
			{ "From Default", "Minimum=0\nMaximum=10\nDefault=1.125\n", 3, 0, 10000, 1, "1.125" },
			{ "From Minimum, negative", "Minimum=-1.5\nMaximum=1.5\nDefault=-0\n", 1, -15, 15, 1, "0.0" },
			{ "Four places", "Minimum=0\nMaximum=1.2345\nDefault=1\n", 4, 0, 12345, 1, "1.0000" },
			{ "A named Default does not count", "Minimum=10\nMaximum=1000\nChoice=screen\nDefault=SCREEN\n", 0, 10, 1000, 1, "screen" },
			{ "Decimals given above the places written", "Minimum=0\nMaximum=1\nDecimals=2\nDefault=0.5\n", 2, 0, 100, 1, "0.50" },
			{ "Step one unit of the last place", "Minimum=0.0\nMaximum=1.0\nDefault=0.5\n", 1, 0, 10, 1, "0.5" },
			{ "Leading zeros and a bare point", "Minimum=007\nMaximum=20.\nDefault=10\n", 0, 7, 20, 1, "10" },
		};

		// Default and WhenMissing as each kind spells them (2.3)
		constexpr SpellCase SPELL_CASES[] = {
			{ "Checkbox: read words become the On and Off words", "Kind=Checkbox\nReadOn=1\nDefault=1\nWhenMissing=FALSE\n", "true", "false" },
			{ "Checkbox: words of its own", "Kind=Checkbox\nOn=on\nOff=off\nReadOn=true\nDefault=TRUE\n", "on", "on" },
			{ "Choice: as declared", "Kind=Choice\nChoice=Off\nChoice=Auto|On\nDefault=auto\nWhenMissing=OFF\n", "Auto", "Off" },
			{ "Number: leading zeros dropped", "Kind=Number\nMinimum=1\nMaximum=120\nDefault=007\n", "7", "7" },
			{ "Number: the row's places", "Kind=Number\nMinimum=0.50\nMaximum=3\nDefault=1\nWhenMissing=.5\n", "1.00", "0.50" },
			{ "Number: a named value as declared", "Kind=Number\nMinimum=10\nMaximum=1000\nChoice=screen\nDefault=60\nWhenMissing=Screen\n", "60", "screen" },
			{ "Flags: declaration order, no spaces", "Kind=Flags\nFlag=Residential\nFlag=Commercial\nFlag=Industrial\nDefault=industrial, residential\nWhenMissing=\n", "Residential,Industrial", "" },
			{ "Flags: a separator of its own", "Kind=Flags\nSeparator=+\nFlag=A\nFlag=B\nDefault=b + a\n", "A+B", "A+B" },
			{ "Text: as written", "Kind=Text\nDefault=Hello world\n", "Hello world", "Hello world" },
		};

		// SCD3D11's two checkboxes and what each defaults to
		constexpr SwitchedCheckbox SCD3D11_CHECKBOXES[] = {
			{ "LiveShadows", "off" },
			{ "VSync", "on" },
		};
	}

	//// Private Functions

	namespace
	{
		/** A declaration's source: a file beside a DLL of this name, read by a level 1 plugin. */
		DeclarationSource MakeSource(std::string_view dllFileName)
		{
			DeclarationSource source;
			source.dllFileName = std::string(dllFileName);
			return source;
		}

		/** A built-in entry's source, for a DLL of this name. */
		DeclarationSource MakeBuiltInSource(std::string_view dllFileName)
		{
			DeclarationSource source = MakeSource(dllFileName);
			source.isBuiltIn = true;
			return source;
		}

		/** Reads a declaration. */
		Parsed Parse(std::string_view text, DeclarationSource const& source)
		{
			Parsed parsed;
			parsed.isUsed = ParseDeclaration(text, source, parsed.declaration, parsed.problems);
			return parsed;
		}

		/**
		 * The problems of one weight as "line 7, Default; line 9", in the order found,
		 * empty for none.
		 */
		std::string ListProblems(std::vector<DeclarationProblem> const& problems, ProblemWeight weight)
		{
			std::string listed;
			for (DeclarationProblem const& problem : problems)
			{
				if (problem.weight != weight)
				{
					continue;
				}

				if (!listed.empty())
				{
					listed.append("; ");
				}

				listed.append("line " + std::to_string(problem.line));
				if (!problem.field.empty())
				{
					listed.append(", " + problem.field);
				}
			}

			return listed;
		}

		/**
		 * Every problem as the log describes it, one a line, so a check that expects none
		 * shows them all.
		 */
		std::string DescribeProblems(std::vector<DeclarationProblem> const& problems)
		{
			std::string described;
			for (DeclarationProblem const& problem : problems)
			{
				described.append(DescribeProblem(problem));
				described.push_back('\n');
			}

			return described;
		}

		/** Whether any problem is heavier than Ignored. */
		bool HasProblemAboveIgnored(std::vector<DeclarationProblem> const& problems)
		{
			for (DeclarationProblem const& problem : problems)
			{
				if (problem.weight != ProblemWeight::Ignored)
				{
					return true;
				}
			}

			return false;
		}

		/** The row of an ID, or null. */
		DeclaredSetting const* FindSetting(Declaration const& declaration, std::string_view id)
		{
			for (DeclaredSetting const& setting : declaration.settings)
			{
				if (setting.id == id)
				{
					return &setting;
				}
			}

			return nullptr;
		}

		/** Texts joined by a separator. */
		std::string JoinTexts(std::vector<std::string> const& texts, std::string_view separator)
		{
			std::string joined;
			for (std::string const& text : texts)
			{
				if (!joined.empty())
				{
					joined.append(separator);
				}

				joined.append(text);
			}

			return joined;
		}

		/** A row's items as "value|label" lines joined by '\n'. */
		std::string JoinItems(std::vector<ChoiceItem> const& items)
		{
			std::vector<std::string> lines;
			for (ChoiceItem const& item : items)
			{
				lines.push_back(item.value + "|" + item.label);
			}

			return JoinTexts(lines, "\n");
		}

		/** Every row's ID in display order, joined by ','. */
		std::string JoinIds(Declaration const& declaration)
		{
			std::vector<std::string> ids;
			for (DeclaredSetting const& setting : declaration.settings)
			{
				ids.push_back(setting.id);
			}

			return JoinTexts(ids, ",");
		}

		/** A condition as EnabledBy spells it: "ID", "!ID" or "ID:v1,v2", empty without one. */
		std::string DescribeCondition(SettingCondition const& condition)
		{
			std::string described = condition.isNegated ? "!" : "";
			described.append(condition.settingId);
			if (!condition.values.empty())
			{
				described.append(":" + JoinTexts(condition.values, ","));
			}

			return described;
		}

		/** A version from its four parts. */
		FileVersion MakeVersion(uint16_t first, uint16_t second, uint16_t third, uint16_t fourth)
		{
			FileVersion version;
			version.parts[0] = first;
			version.parts[1] = second;
			version.parts[2] = third;
			version.parts[3] = fourth;
			return version;
		}

		/** A version as "a.b.c.d", for a check to show. */
		std::string ShowVersion(FileVersion const& version)
		{
			return std::to_string(version.parts[0]) + "." + std::to_string(version.parts[1]) + "." + std::to_string(version.parts[2]) + "." + std::to_string(version.parts[3]);
		}

		/** Pads a text with comment lines of at most 1000 bytes until it is exactly a size. */
		void PadWithComments(std::string& text, size_t size)
		{
			while (text.size() < size)
			{
				// A blank line takes the last byte when only one is left
				size_t const remaining = size - text.size();
				if (remaining == 1)
				{
					text.push_back('\n');
					continue;
				}

				size_t const lineBytes = remaining < 1000 ? remaining : 1000;
				text.push_back(';');
				text.append(lineBytes - 2, 'x');
				text.push_back('\n');
			}
		}

		/** Headings of IDs R1, R2, ... after a header, three lines each. */
		std::string MakeHeadings(size_t count)
		{
			std::string text = "[OptionsAPI]\nFormat=1\n";
			for (size_t number = 1; number <= count; ++number)
			{
				text.append("[R" + std::to_string(number) + "]\nKind=Heading\nLabel=Heading\n");
			}

			return text;
		}

		/** Field lines, one per value, each as "<name>=<prefix><number>[<suffix>]". */
		std::string MakeLines(std::string_view name, std::string_view prefix, size_t count)
		{
			std::string lines;
			for (size_t number = 1; number <= count; ++number)
			{
				lines.append(std::string(name) + "=" + std::string(prefix) + std::to_string(number) + "\n");
			}

			return lines;
		}

		/**
		 * Checks a declaration that is not used as a whole: its one NotUsed problem, and
		 * that nothing of it is handed out.
		 */
		void CheckNotUsed(TestRun& run, Parsed const& parsed, std::string_view notUsed)
		{
			CHECK(run, !parsed.isUsed);
			CHECK_EQUAL(run, ListProblems(parsed.problems, ProblemWeight::NotUsed), notUsed);
			CHECK_EQUAL(run, parsed.declaration.name, "");
			CHECK(run, parsed.declaration.settings.empty());

			// The problem that stops it is the last one: nothing is read after it
			CHECK(run, !parsed.problems.empty() && parsed.problems.back().weight == ProblemWeight::NotUsed);
		}

		/**
		 * Checks rows read after a header: the rows left out, the count kept, and that
		 * the last kept is [After].
		 */
		void CheckLeftOut(TestRun& run, std::string_view header, std::string_view rows, std::string_view leftOut, size_t keptCount)
		{
			std::string text(header.empty() ? STANDARD_HEADER : header);
			text.append(rows);
			text.append(AFTER_ROW);
			Parsed const parsed = Parse(text, MakeSource("Test.dll"));
			CHECK(run, parsed.isUsed);
			CHECK_EQUAL(run, ListProblems(parsed.problems, ProblemWeight::RowLeftOut), leftOut);
			CHECK_EQUAL(run, ListProblems(parsed.problems, ProblemWeight::NotUsed), "");
			CHECK_EQUAL(run, parsed.declaration.settings.size(), keptCount);
			CHECK(run, !parsed.declaration.settings.empty() && parsed.declaration.settings.back().id == "After");
		}

		/** Checks one real entry: used, with no problem at all, built in or beside its DLL. */
		Parsed ParseEntry(TestRun& run, std::string_view text, std::string_view dllFileName)
		{
			Parsed const parsed = Parse(text, MakeBuiltInSource(dllFileName));
			CHECK(run, parsed.isUsed);
			CHECK_EQUAL(run, DescribeProblems(parsed.problems), "");

			// Its author could ship it beside the DLL as it is, which reads the same
			Parsed const beside = Parse(text, MakeSource(dllFileName));
			CHECK(run, beside.isUsed);
			CHECK_EQUAL(run, DescribeProblems(beside.problems), "");
			CHECK_EQUAL(run, JoinIds(beside.declaration), JoinIds(parsed.declaration));
			return parsed;
		}

		/**
		 * Checks the rows of an entry against a table: kinds, places, values, conditions
		 * and fallbacks.
		 */
		void CheckRows(TestRun& run, Declaration const& declaration, std::string_view file, std::span<ExpectedRow const> rows)
		{
			for (ExpectedRow const& expected : rows)
			{
				run.BeginCase(std::string("Entry row ") + std::string(expected.id));
				DeclaredSetting const* const row = FindSetting(declaration, expected.id);
				if (!CHECK(run, row != nullptr))
				{
					continue;
				}

				CHECK_EQUAL(run, row->kind, expected.kind);
				CHECK(run, !row->needsNewerPlugin);
				CHECK_EQUAL(run, row->file, file);
				CHECK_EQUAL(run, row->section, expected.section);
				CHECK_EQUAL(run, row->key, expected.key);
				CHECK_EQUAL(run, row->defaultValue, expected.defaultValue);
				CHECK_EQUAL(run, row->whenMissing, expected.whenMissing);
				CHECK_EQUAL(run, DescribeCondition(row->enabledBy), expected.enabledBy);
				CHECK_EQUAL(run, row->whenMissingKey, expected.whenMissingKey);
				CHECK_EQUAL(run, JoinTexts(row->blockedByKeys, ","), expected.blockedByKeys);

				// Every value it starts from is one it may store, as the window would write it
				CHECK_EQUAL(run, CheckSettingValue(*row, row->defaultValue), ValueRefusal::None);
				CHECK_EQUAL(run, CheckSettingValue(*row, row->whenMissing), ValueRefusal::None);
				CHECK_EQUAL(run, SpellSettingValue(*row, row->defaultValue), row->defaultValue);
			}
		}

		/** Checks the Number rows of an entry against a table of ranges. */
		void CheckNumbers(TestRun& run, Declaration const& declaration, std::span<ExpectedNumber const> numbers)
		{
			for (ExpectedNumber const& expected : numbers)
			{
				run.BeginCase(std::string("Entry number ") + std::string(expected.id));
				DeclaredSetting const* const row = FindSetting(declaration, expected.id);
				if (!CHECK(run, row != nullptr))
				{
					continue;
				}

				CHECK_EQUAL(run, row->kind, SettingKind::Number);
				CHECK_EQUAL(run, row->minimum, expected.minimum);
				CHECK_EQUAL(run, row->maximum, expected.maximum);
				CHECK_EQUAL(run, row->step, expected.step);
				CHECK_EQUAL(run, row->decimals, expected.decimals);
				CHECK_EQUAL(run, row->unit, expected.unit);
				CHECK_EQUAL(run, row->numberStyle, expected.style);
			}
		}

		/** Declarations not used as a whole (4.6), each by the line and field it names. */
		void TestNotUsed(TestRun& run)
		{
			for (NotUsedCase const& notUsedCase : NOT_USED_CASES)
			{
				run.BeginCase(std::string("Not used: ") + notUsedCase.name);
				DeclarationSource const source = notUsedCase.isBuiltIn ? MakeBuiltInSource("Test.dll") : MakeSource("Test.dll");
				CheckNotUsed(run, Parse(notUsedCase.text, source), notUsedCase.notUsed);
			}

			// A line is at most 4 KiB, without its ending: the header's, before it, and a
			// comment in it all count
			run.BeginCase("Not used: a header line over 4 KiB");
			std::string text = "[OptionsAPI]\nFormat=1\nDescription=" + std::string(MAXIMUM_DECLARATION_LINE_BYTES - 11, 'x') + "\n";
			CheckNotUsed(run, Parse(text, MakeSource("Test.dll")), "line 3");

			run.BeginCase("Not used: a header comment over 4 KiB");
			text = "[OptionsAPI]\nFormat=1\n;" + std::string(MAXIMUM_DECLARATION_LINE_BYTES, 'x') + "\r\n";
			CheckNotUsed(run, Parse(text, MakeSource("Test.dll")), "line 3");

			run.BeginCase("Not used: a comment over 4 KiB before the header");
			text = ";" + std::string(MAXIMUM_DECLARATION_LINE_BYTES, 'x') + "\n[OptionsAPI]\nFormat=1\n";
			CheckNotUsed(run, Parse(text, MakeSource("Test.dll")), "line 1");

			run.BeginCase("Not used: a header line over 4 KiB after a row");
			text = "[OptionsAPI]\nFormat=1\nName=" + std::string(MAXIMUM_DECLARATION_LINE_BYTES, 'x') + "\n[Row]\nKind=Heading\nLabel=Row\n";
			CheckNotUsed(run, Parse(text, MakeSource("Test.dll")), "line 3");

			// Over 256 KiB as a whole, comments included
			run.BeginCase("Not used: over 256 KiB");
			text = "[OptionsAPI]\nFormat=1\n";
			PadWithComments(text, MAXIMUM_DECLARATION_BYTES + 1);
			CHECK_EQUAL(run, text.size(), MAXIMUM_DECLARATION_BYTES + 1);
			CheckNotUsed(run, Parse(text, MakeSource("Test.dll")), "line 0");

			// Over 400 rows, named by the 401st row's header: two header lines, then
			// three a row
			run.BeginCase("Not used: 401 rows");
			CheckNotUsed(run, Parse(MakeHeadings(MAXIMUM_DECLARATION_ROWS + 1), MakeSource("Test.dll")), "line 1203");

			// A NotUsed problem follows the ones found before it, which stay
			run.BeginCase("Not used: problems found before stay");
			Parsed const parsed = Parse("[OptionsAPI]\nColour=red\nFormat=1\nFormat=2\n", MakeSource("Test.dll"));
			CHECK_EQUAL(run, ListProblems(parsed.problems, ProblemWeight::Ignored), "line 2, Colour");
			CheckNotUsed(run, parsed, "line 4, Format");

			// Outputs of an earlier call are replaced, never added to
			run.BeginCase("Not used: earlier outputs are cleared");
			Declaration declaration;
			declaration.name = "Earlier";
			declaration.settings.resize(2);
			std::vector<DeclarationProblem> problems(3);
			CHECK(run, !ParseDeclaration("[Other]\n", MakeSource("Test.dll"), declaration, problems));
			CHECK_EQUAL(run, declaration.name, "");
			CHECK(run, declaration.settings.empty());
			CHECK_EQUAL(run, problems.size(), 1);
			CHECK(run, ParseDeclaration(STANDARD_HEADER, MakeSource("Test.dll"), declaration, problems));
			CHECK(run, problems.empty());
		}

		/**
		 * Texts at the edges of what is used: ends, marks, the limits exactly, and how a
		 * header may be spelled.
		 */
		void TestUsedEdges(TestRun& run)
		{
			run.BeginCase("Used: comments and blank lines before the header");
			Parsed parsed = Parse("; A declaration\n\n  # with comments\n\t\n[OptionsAPI]\nFormat=1\n", MakeSource("Test.dll"));
			CHECK(run, parsed.isUsed);
			CHECK_EQUAL(run, DescribeProblems(parsed.problems), "");

			run.BeginCase("Used: the header in another case");
			parsed = Parse("[optionsapi]\nformat=1\n", MakeSource("Test.dll"));
			CHECK(run, parsed.isUsed);
			CHECK_EQUAL(run, parsed.declaration.format, 1);

			run.BeginCase("Used: Format with leading zeros");
			CHECK(run, Parse("[OptionsAPI]\nFormat=001\n", MakeSource("Test.dll")).isUsed);

			run.BeginCase("Used: spaces around the field and value");
			parsed = Parse("[OptionsAPI]\n  Format \t= 1 \nName = A name \n", MakeSource("Test.dll"));
			CHECK(run, parsed.isUsed);
			CHECK_EQUAL(run, parsed.declaration.name, "A name");

			// A byte order mark, CRLF endings and no ending on the last line all read the same
			run.BeginCase("Used: a byte order mark, CRLF and no last ending");
			parsed = Parse("\xEF\xBB\xBF[OptionsAPI]\r\nFormat=1\r\nName=Marked\r\n[Row]\r\nKind=Heading\r\nLabel=Row", MakeSource("Test.dll"));
			CHECK(run, parsed.isUsed);
			CHECK_EQUAL(run, DescribeProblems(parsed.problems), "");
			CHECK_EQUAL(run, parsed.declaration.name, "Marked");
			CHECK_EQUAL(run, JoinIds(parsed.declaration), "Row");
			CHECK_EQUAL(run, parsed.declaration.settings.empty() ? std::string() : parsed.declaration.settings[0].label, "Row");

			// A value runs to the line's end: ';', '#' and quotes in it are text (4.2)
			run.BeginCase("Used: comment starts and quotes in a value are text");
			parsed = Parse("[OptionsAPI]\nFormat=1\nName=\"A\" ; B # C\n", MakeSource("Test.dll"));
			CHECK_EQUAL(run, parsed.declaration.name, "\"A\" ; B # C");

			// Exactly 4 KiB is a line that may be read, and its text is then cut
			run.BeginCase("Used: a header line of exactly 4 KiB");
			std::string text = "[OptionsAPI]\nFormat=1\nDescription=" + std::string(MAXIMUM_DECLARATION_LINE_BYTES - 12, 'x') + "\n";
			parsed = Parse(text, MakeSource("Test.dll"));
			CHECK(run, parsed.isUsed);
			CHECK_EQUAL(run, ListProblems(parsed.problems, ProblemWeight::Corrected), "line 3, Description");
			CHECK_EQUAL(run, parsed.declaration.description.size(), 600);

			run.BeginCase("Used: exactly 256 KiB");
			text = "[OptionsAPI]\nFormat=1\n";
			PadWithComments(text, MAXIMUM_DECLARATION_BYTES);
			CHECK_EQUAL(run, text.size(), MAXIMUM_DECLARATION_BYTES);
			parsed = Parse(text, MakeSource("Test.dll"));
			CHECK(run, parsed.isUsed);
			CHECK_EQUAL(run, DescribeProblems(parsed.problems), "");

			run.BeginCase("Used: exactly 400 rows");
			parsed = Parse(MakeHeadings(MAXIMUM_DECLARATION_ROWS), MakeSource("Test.dll"));
			CHECK(run, parsed.isUsed);
			CHECK_EQUAL(run, parsed.declaration.settings.size(), MAXIMUM_DECLARATION_ROWS);

			// Rows left out still count towards the 400, as the limit is on the text
			run.BeginCase("Not used: 401 rows, some of them left out");
			text = MakeHeadings(MAXIMUM_DECLARATION_ROWS);
			text.append("[OptionsAPI]\n");
			CheckNotUsed(run, Parse(text, MakeSource("Test.dll")), "line 1203");

			// Dll matches the DLL's OriginalFilename when it has one, else its file name,
			// any case
			run.BeginCase("Used: Dll matching the file name in another case");
			CHECK(run, Parse("[OptionsAPI]\nFormat=1\nDll=TEST.DLL\n", MakeSource("Test.dll")).isUsed);

			run.BeginCase("Used: Dll matching a renamed DLL's OriginalFilename");
			DeclarationSource source = MakeSource("Renamed.dll");
			source.originalFilename = "Test.dll";
			CHECK(run, Parse("[OptionsAPI]\nFormat=1\nDll=Test.dll\n", source).isUsed);

			run.BeginCase("Not used: Dll naming a renamed DLL's new name");
			CheckNotUsed(run, Parse("[OptionsAPI]\nFormat=1\nDll=Renamed.dll\n", source), "line 3, Dll");

			// Without a DLL to compare with, as for a code registration, any Dll is taken
			run.BeginCase("Used: Dll with no DLL to compare");
			parsed = Parse("[OptionsAPI]\nFormat=1\nDll=Anything.dll\n", DeclarationSource());
			CHECK(run, parsed.isUsed);
			CHECK_EQUAL(run, parsed.declaration.dll, "Anything.dll");

			run.BeginCase("Used: a built-in entry naming its Dll");
			parsed = Parse("[OptionsAPI]\nFormat=1\nDll=Test.dll\n", MakeBuiltInSource("Other.dll"));
			CHECK(run, parsed.isUsed);
			CHECK_EQUAL(run, parsed.declaration.dll, "Test.dll");

			// The header's fields with the values they hold when given
			run.BeginCase("Used: every header field");
			parsed = Parse(
				"[OptionsAPI]\nFormat=1\nName=Named\nDescription=Says what it does.\nDll=Test.dll\n"
				"MinimumVersion=1.2\nMaximumVersion=1.4.7\nDllSha256=" "AA77ED355C54F92EBF6B84170EA93BC2249A72F4BE48E3F635806FB8E54BF693\n"
				"Revision=12\nMinimumLevel=1\nFileRequired=yes\nCreateFile=never\nNeededBy=Another mod.\n",
				MakeSource("Test.dll")
			);
			CHECK(run, parsed.isUsed);
			CHECK_EQUAL(run, DescribeProblems(parsed.problems), "");
			Declaration const& declaration = parsed.declaration;
			CHECK_EQUAL(run, declaration.name, "Named");
			CHECK_EQUAL(run, declaration.description, "Says what it does.");
			CHECK_EQUAL(run, declaration.dll, "Test.dll");
			CHECK(run, declaration.hasMinimumVersion);
			CHECK_EQUAL(run, ShowVersion(declaration.minimumVersion), "1.2.0.0");
			CHECK(run, declaration.hasMaximumVersion);
			CHECK_EQUAL(run, ShowVersion(declaration.maximumVersion), "1.4.7.65535");
			CHECK_EQUAL(run, JoinTexts(declaration.dllSha256, ","), LOWER_HASH);
			CHECK_EQUAL(run, declaration.revision, 12);
			CHECK_EQUAL(run, declaration.minimumLevel, 1);
			CHECK(run, !declaration.needsNewerPlugin);
			CHECK(run, declaration.isFileRequired);
			CHECK_EQUAL(run, declaration.createFile, CreateFileRule::Never);
			CHECK_EQUAL(run, declaration.neededBy, "Another mod.");

			// And the values they hold when not
			run.BeginCase("Used: the header's defaults");
			parsed = Parse("[OptionsAPI]\nFormat=1\n", MakeSource("Test.dll"));
			CHECK_EQUAL(run, parsed.declaration.name, "Test");
			CHECK_EQUAL(run, parsed.declaration.description, "");
			CHECK_EQUAL(run, parsed.declaration.dll, "");
			CHECK(run, !parsed.declaration.hasMinimumVersion);
			CHECK(run, !parsed.declaration.hasMaximumVersion);
			CHECK(run, parsed.declaration.dllSha256.empty());
			CHECK_EQUAL(run, parsed.declaration.revision, 1);
			CHECK_EQUAL(run, parsed.declaration.minimumLevel, 1);
			CHECK(run, !parsed.declaration.isFileRequired);
			CHECK_EQUAL(run, parsed.declaration.createFile, CreateFileRule::Declaration);
			CHECK_EQUAL(run, parsed.declaration.neededBy, "");
			CHECK(run, parsed.declaration.settings.empty());

			run.BeginCase("Used: CreateFile PacnewOnly and FileRequired no");
			parsed = Parse("[OptionsAPI]\nFormat=1\nCreateFile=PacnewOnly\nFileRequired=No\n", MakeSource("Test.dll"));
			CHECK_EQUAL(run, parsed.declaration.createFile, CreateFileRule::PacnewOnly);
			CHECK(run, !parsed.declaration.isFileRequired);

			run.BeginCase("Used: an empty Name takes the DLL's");
			parsed = Parse("[OptionsAPI]\nFormat=1\nName=\n", MakeSource("Test.dll"));
			CHECK_EQUAL(run, parsed.declaration.name, "Test");
			CHECK_EQUAL(run, DescribeProblems(parsed.problems), "");
		}

		/**
		 * Rows left out (4.6), each by the line and field it names, the rows after it
		 * still read.
		 */
		void TestLeftOut(TestRun& run)
		{
			for (LeftOutCase const& leftOutCase : LEFT_OUT_CASES)
			{
				run.BeginCase(std::string("Left out: ") + leftOutCase.name);
				CheckLeftOut(run, leftOutCase.header, leftOutCase.rows, leftOutCase.leftOut, leftOutCase.keptCount);
			}

			// The problem names the row and why
			run.BeginCase("Left out: the message");
			Parsed parsed = Parse(std::string(STANDARD_HEADER) + "[Bad]\nKind=Checkbox\nLabel=Bad\nDefault=maybe\n", MakeSource("Test.dll"));
			CHECK_EQUAL(run, parsed.problems.size(), 1);
			CHECK_EQUAL(run, parsed.problems.empty() ? std::string() : parsed.problems[0].message, "[Bad] is left out: 'maybe' is neither 'true' nor 'false' nor a word in ReadOn or ReadOff.");

			// An ID stays used when its row is left out, so a later row of it goes too rather
			// than take its place
			run.BeginCase("Left out: an ID used by a row left out");
			CheckLeftOut(run, std::string_view(), "[Row]\nLabel=First\n[row]\nKind=Heading\nLabel=Second\n", "line 4, Kind; line 6", 1);

			// A line over 4 KiB leaves its row out, whatever the line holds
			run.BeginCase("Left out: a row line over 4 KiB");
			std::string rows = "[Bad]\nKind=Heading\nLabel=Bad\nDescription=" + std::string(MAXIMUM_DECLARATION_LINE_BYTES - 11, 'x') + "\n";
			CheckLeftOut(run, std::string_view(), rows, "line 7", 1);

			run.BeginCase("Left out: a comment over 4 KiB in a row");
			rows = "[Bad]\nKind=Heading\nLabel=Bad\n;" + std::string(MAXIMUM_DECLARATION_LINE_BYTES, 'x') + "\n";
			CheckLeftOut(run, std::string_view(), rows, "line 7", 1);

			run.BeginCase("Left out: a row's header over 4 KiB");
			rows = "[" + std::string(MAXIMUM_DECLARATION_LINE_BYTES, 'x') + "]\nKind=Heading\nLabel=Bad\n";
			CheckLeftOut(run, std::string_view(), rows, "line 4", 1);

			// Counts past the limits: 65 choices, 17 named values, 33 flags, each named at
			// the first line past the limit
			run.BeginCase("Left out: 65 choices");
			rows = "[Bad]\nKind=Choice\nLabel=Bad\n" + MakeLines("Choice", "C", 65) + "Default=C1\n";
			CheckLeftOut(run, std::string_view(), rows, "line 71, Choice", 1);

			run.BeginCase("Left out: 17 named values");
			rows = "[Bad]\nKind=Number\nLabel=Bad\nMinimum=1\nMaximum=9\n" + MakeLines("Choice", "N", 17) + "Default=1\n";
			CheckLeftOut(run, std::string_view(), rows, "line 25, Choice", 1);

			run.BeginCase("Left out: 33 flags");
			rows = "[Bad]\nKind=Flags\nLabel=Bad\n" + MakeLines("Flag", "F", 33) + "Default=\n";
			CheckLeftOut(run, std::string_view(), rows, "line 39, Flag", 1);

			// Words of 65 bytes
			run.BeginCase("Left out: a ReadOn word of 65 bytes");
			rows = "[Bad]\nKind=Checkbox\nLabel=Bad\nReadOn=1," + std::string(65, 'w') + "\nDefault=true\n";
			CheckLeftOut(run, std::string_view(), rows, "line 7, ReadOn", 1);

			// Without a DLL name and a File in the header, a storing row has no file to name
			run.BeginCase("Left out: no File anywhere");
			parsed = Parse(std::string(STANDARD_HEADER) + "[Bad]\nKind=Checkbox\nLabel=Bad\nDefault=true\n[Title]\nKind=Heading\nLabel=Title\n", DeclarationSource());
			CHECK_EQUAL(run, ListProblems(parsed.problems, ProblemWeight::RowLeftOut), "line 4, File");
			CHECK_EQUAL(run, JoinIds(parsed.declaration), "Title");

			// A row of a later level is kept as it stands, and a later row of the same
			// key goes
			run.BeginCase("Left out: the place of a row of a later level");
			rows = "[New]\nKind=Checkbox\nLabel=New\nMinimumLevel=2\nFile=Test.ini\nSection=Test\nKey=Same\n[Bad]\nKind=Checkbox\nLabel=Bad\nDefault=true\nKey=same\n";
			CheckLeftOut(run, std::string_view(), rows, "line 15, Key", 2);

			// A row of an unknown kind stores nothing, so its place is free
			run.BeginCase("Kept: the place a row of an unknown kind names");
			rows = "[New]\nKind=Button\nLabel=New\nFile=Test.ini\nSection=Test\nKey=Same\n[Row]\nKind=Checkbox\nLabel=Row\nDefault=true\nKey=Same\n";
			CheckLeftOut(run, std::string_view(), rows, "", 3);
		}

		/** Rows at the edges of the rules that are kept. */
		void TestKept(TestRun& run)
		{
			for (KeptCase const& keptCase : KEPT_CASES)
			{
				run.BeginCase(std::string("Kept: ") + keptCase.name);
				Parsed const parsed = Parse(std::string(STANDARD_HEADER) + std::string(keptCase.rows), MakeSource("Test.dll"));
				CHECK(run, parsed.isUsed);
				CHECK_EQUAL(run, DescribeProblems(parsed.problems), "");
				CHECK_EQUAL(run, JoinIds(parsed.declaration), keptCase.ids);
			}

			// Counts at the limits: 64 choices, 16 named values, 32 flags, a Number with none
			run.BeginCase("Kept: 64 choices");
			Parsed parsed = Parse(std::string(STANDARD_HEADER) + "[Row]\nKind=Choice\nLabel=Row\n" + MakeLines("Choice", "C", 64) + "Default=C64\n", MakeSource("Test.dll"));
			CHECK_EQUAL(run, DescribeProblems(parsed.problems), "");
			CHECK_EQUAL(run, parsed.declaration.settings.empty() ? 0 : parsed.declaration.settings[0].items.size(), 64);

			run.BeginCase("Kept: 16 named values");
			parsed = Parse(std::string(STANDARD_HEADER) + "[Row]\nKind=Number\nLabel=Row\nMinimum=1\nMaximum=9\n" + MakeLines("Choice", "N", 16) + "Default=N16\n", MakeSource("Test.dll"));
			CHECK_EQUAL(run, DescribeProblems(parsed.problems), "");
			CHECK_EQUAL(run, parsed.declaration.settings.empty() ? 0 : parsed.declaration.settings[0].items.size(), 16);

			run.BeginCase("Kept: 32 flags");
			parsed = Parse(std::string(STANDARD_HEADER) + "[Row]\nKind=Flags\nLabel=Row\n" + MakeLines("Flag", "F", 32) + "Default=F32,F1\n", MakeSource("Test.dll"));
			CHECK_EQUAL(run, DescribeProblems(parsed.problems), "");
			CHECK_EQUAL(run, parsed.declaration.settings.empty() ? 0 : parsed.declaration.settings[0].items.size(), 32);
			CHECK_EQUAL(run, parsed.declaration.settings.empty() ? std::string() : parsed.declaration.settings[0].defaultValue, "F1,F32");

			run.BeginCase("Kept: a row line of exactly 4 KiB");
			parsed = Parse(std::string(STANDARD_HEADER) + "[Row]\nKind=Heading\nLabel=Row\nDescription=" + std::string(MAXIMUM_DECLARATION_LINE_BYTES - 12, 'x') + "\n", MakeSource("Test.dll"));
			CHECK_EQUAL(run, ListProblems(parsed.problems, ProblemWeight::RowLeftOut), "");
			CHECK_EQUAL(run, ListProblems(parsed.problems, ProblemWeight::Corrected), "line 7, Description");
		}

		/** Text over its limit, cut on a UTF-8 boundary, and Revision put right (4.3, 4.4). */
		void TestCorrected(TestRun& run)
		{
			// Name, 64: a two-byte character across the limit goes whole
			run.BeginCase("Corrected: Name cut before a character across 64 bytes");
			Parsed parsed = Parse("[OptionsAPI]\nFormat=1\nName=" + std::string(63, 'n') + "\xC3\xA9\n", MakeSource("Test.dll"));
			CHECK(run, parsed.isUsed);
			CHECK_EQUAL(run, ListProblems(parsed.problems, ProblemWeight::Corrected), "line 3, Name");
			CHECK_EQUAL(run, parsed.declaration.name, std::string(63, 'n'));
			CHECK_EQUAL(run, parsed.problems.empty() ? std::string() : parsed.problems[0].message, "Name is 65 bytes, over its 64, and is cut.");

			run.BeginCase("Corrected: Name of exactly 64 bytes is not cut");
			parsed = Parse("[OptionsAPI]\nFormat=1\nName=" + std::string(62, 'n') + "\xC3\xA9\n", MakeSource("Test.dll"));
			CHECK_EQUAL(run, DescribeProblems(parsed.problems), "");
			CHECK_EQUAL(run, parsed.declaration.name, std::string(62, 'n') + "\xC3\xA9");

			// The header's Description, 600 in all with a '\n' between paragraphs
			run.BeginCase("Corrected: the header's Description, 600 in all");
			parsed = Parse("[OptionsAPI]\nFormat=1\nDescription=" + std::string(300, 'a') + "\nDescription=" + std::string(298, 'b') + "\xC3\xA9" "c\n", MakeSource("Test.dll"));
			CHECK_EQUAL(run, ListProblems(parsed.problems, ProblemWeight::Corrected), "line 3, Description");
			CHECK_EQUAL(run, parsed.declaration.description, std::string(300, 'a') + "\n" + std::string(298, 'b'));

			run.BeginCase("Corrected: NeededBy, 600");
			parsed = Parse("[OptionsAPI]\nFormat=1\nNeededBy=" + std::string(601, 'n') + "\n", MakeSource("Test.dll"));
			CHECK_EQUAL(run, ListProblems(parsed.problems, ProblemWeight::Corrected), "line 3, NeededBy");
			CHECK_EQUAL(run, parsed.declaration.neededBy, std::string(600, 'n'));

			// The header's EffectNote is cut once, and every row takes the cut text. A
			// three-byte character across the limit goes whole.
			run.BeginCase("Corrected: the header's EffectNote, 200");
			parsed = Parse("[OptionsAPI]\nFormat=1\nSection=Test\nEffectNote=" + std::string(198, 'e') + "\xE2\x82\xAC\n[Row]\nKind=Checkbox\nLabel=Row\nDefault=true\n", MakeSource("Test.dll"));
			CHECK_EQUAL(run, ListProblems(parsed.problems, ProblemWeight::Corrected), "line 4, EffectNote");
			CHECK_EQUAL(run, parsed.declaration.settings.empty() ? std::string() : parsed.declaration.settings[0].effectNote, std::string(198, 'e'));

			// A row's own texts; a four-byte character across the limit goes whole
			run.BeginCase("Corrected: Label, 200");
			parsed = Parse(std::string(STANDARD_HEADER) + "[Row]\nKind=Heading\nLabel=" + std::string(197, 'l') + "\xF0\x9F\x98\x80\n", MakeSource("Test.dll"));
			CHECK_EQUAL(run, ListProblems(parsed.problems, ProblemWeight::Corrected), "line 6, Label");
			CHECK_EQUAL(run, parsed.declaration.settings.empty() ? std::string() : parsed.declaration.settings[0].label, std::string(197, 'l'));

			run.BeginCase("Corrected: a row's Description, 600 in all");
			parsed = Parse(std::string(STANDARD_HEADER) + "[Row]\nKind=Heading\nLabel=Row\nDescription=" + std::string(599, 'd') + "\nDescription=More\n", MakeSource("Test.dll"));
			CHECK_EQUAL(run, ListProblems(parsed.problems, ProblemWeight::Corrected), "line 7, Description");
			CHECK_EQUAL(run, parsed.declaration.settings.empty() ? std::string() : parsed.declaration.settings[0].description, std::string(599, 'd') + "\n");

			run.BeginCase("Corrected: a Note's text, 600 in all");
			parsed = Parse(std::string(STANDARD_HEADER) + "[Row]\nKind=Note\nLabel=" + std::string(300, 'x') + "\nLabel=" + std::string(300, 'y') + "\n", MakeSource("Test.dll"));
			CHECK_EQUAL(run, ListProblems(parsed.problems, ProblemWeight::Corrected), "line 6, Label");
			CHECK_EQUAL(run, parsed.declaration.settings.empty() ? std::string() : parsed.declaration.settings[0].label, std::string(300, 'x') + "\n" + std::string(299, 'y'));

			run.BeginCase("Corrected: a row's EffectNote, 200");
			parsed = Parse(std::string(STANDARD_HEADER) + "[Row]\nKind=Checkbox\nLabel=Row\nDefault=true\nEffectNote=" + std::string(201, 'e') + "\n", MakeSource("Test.dll"));
			CHECK_EQUAL(run, ListProblems(parsed.problems, ProblemWeight::Corrected), "line 8, EffectNote");
			CHECK_EQUAL(run, parsed.declaration.settings.empty() ? std::string() : parsed.declaration.settings[0].effectNote, std::string(200, 'e'));

			run.BeginCase("Corrected: Unit, 24");
			parsed = Parse(std::string(STANDARD_HEADER) + "[Row]\nKind=Number\nLabel=Row\nMinimum=0\nMaximum=9\nDefault=0\nUnit=" + std::string(23, 'u') + "\xC2\xB0\n", MakeSource("Test.dll"));
			CHECK_EQUAL(run, ListProblems(parsed.problems, ProblemWeight::Corrected), "line 10, Unit");
			CHECK_EQUAL(run, parsed.declaration.settings.empty() ? std::string() : parsed.declaration.settings[0].unit, std::string(23, 'u'));

			// An item's label is cut on its own; the value is never touched
			run.BeginCase("Corrected: a choice's label, 200");
			parsed = Parse(std::string(STANDARD_HEADER) + "[Row]\nKind=Choice\nLabel=Row\nChoice=A|" + std::string(201, 'c') + "\nChoice=B\nDefault=A\n", MakeSource("Test.dll"));
			CHECK_EQUAL(run, ListProblems(parsed.problems, ProblemWeight::Corrected), "line 7, Choice");
			CHECK_EQUAL(run, parsed.declaration.settings.empty() ? std::string() : JoinItems(parsed.declaration.settings[0].items), "A|" + std::string(200, 'c') + "\nB|B");

			run.BeginCase("Corrected: a flag's label, 200");
			parsed = Parse(std::string(STANDARD_HEADER) + "[Row]\nKind=Flags\nLabel=Row\nFlag=A\nFlag=B|" + std::string(201, 'f') + "\nDefault=\n", MakeSource("Test.dll"));
			CHECK_EQUAL(run, ListProblems(parsed.problems, ProblemWeight::Corrected), "line 8, Flag");
			CHECK_EQUAL(run, parsed.declaration.settings.empty() ? std::string() : JoinItems(parsed.declaration.settings[0].items), "A|A\nB|" + std::string(200, 'f'));

			// Revision: a whole number, anything else 1
			for (RevisionCase const& revisionCase : REVISION_CASES)
			{
				run.BeginCase("Corrected: " + ShowBytes(revisionCase.text));
				parsed = Parse("[OptionsAPI]\nFormat=1\n" + std::string(revisionCase.text), MakeSource("Test.dll"));
				CHECK(run, parsed.isUsed);
				CHECK_EQUAL(run, parsed.declaration.revision, revisionCase.revision);
				CHECK_EQUAL(run, ListProblems(parsed.problems, ProblemWeight::Corrected), revisionCase.corrected);
			}

			// Indent: the row is kept whatever it says, with the steps put right
			for (IndentCase const& indentCase : INDENT_CASES)
			{
				run.BeginCase("Corrected: Indent=" + ShowBytes(indentCase.value));
				parsed = Parse(std::string(STANDARD_HEADER) + "[Row]\nKind=Checkbox\nLabel=Row\nDefault=true\nIndent=" + std::string(indentCase.value) + "\n" + std::string(AFTER_ROW), MakeSource("Test.dll"));
				CHECK(run, parsed.isUsed);
				CHECK_EQUAL(run, ListProblems(parsed.problems, ProblemWeight::Corrected), indentCase.corrected);
				CHECK_EQUAL(run, ListProblems(parsed.problems, ProblemWeight::RowLeftOut), "");
				CHECK_EQUAL(run, JoinIds(parsed.declaration), "Row,After");
				CHECK_EQUAL(run, parsed.declaration.settings.empty() ? 99u : parsed.declaration.settings[0].indent, indentCase.indent);
			}

			// The same on a heading, and the message says what is used
			run.BeginCase("Corrected: Indent on a heading, and the message");
			parsed = Parse(std::string(STANDARD_HEADER) + "[Row]\nKind=Heading\nLabel=Row\nIndent=3\n[Row2]\nKind=Heading\nLabel=Row\nIndent=one\n", MakeSource("Test.dll"));
			CHECK_EQUAL(run, ListProblems(parsed.problems, ProblemWeight::Corrected), "line 7, Indent; line 11, Indent");
			CHECK_EQUAL(run, JoinIds(parsed.declaration), "Row,Row2");
			CHECK_EQUAL(run, parsed.problems.size() < 2 ? std::string() : DescribeProblem(parsed.problems[0]), "line 7, Indent: '3' is deeper than 2; 2 is used.");
			CHECK_EQUAL(run, parsed.problems.size() < 2 ? std::string() : DescribeProblem(parsed.problems[1]), "line 11, Indent: 'one' is not a whole number from 0 to 2; 0 is used.");

			// A Revision's message names the range it takes
			run.BeginCase("Corrected: the Revision message");
			parsed = Parse("[OptionsAPI]\nFormat=1\nRevision=4294967296\n", MakeSource("Test.dll"));
			CHECK_EQUAL(run, parsed.problems.empty() ? std::string() : DescribeProblem(parsed.problems[0]), "line 3, Revision: '4294967296' is not a whole number from 0 to 4294967295; 1 is used.");
		}

		/**
		 * What is ignored (4.6): unknown fields, stray lines, unknown Style and Effect
		 * words, fields on the wrong kind.
		 */
		void TestIgnored(TestRun& run)
		{
			for (IgnoredCase const& ignoredCase : IGNORED_CASES)
			{
				run.BeginCase(std::string("Ignored: ") + ignoredCase.name);
				std::string text(ignoredCase.header.empty() ? STANDARD_HEADER : ignoredCase.header);
				text.append(ignoredCase.rows);
				Parsed const parsed = Parse(text, MakeSource("Test.dll"));
				CHECK(run, parsed.isUsed);
				CHECK_EQUAL(run, ListProblems(parsed.problems, ProblemWeight::Ignored), ignoredCase.ignored);
				CHECK(run, !HasProblemAboveIgnored(parsed.problems));
				CHECK(run, FindSetting(parsed.declaration, "Row") != nullptr);
			}

			// What an ignored word or field leaves: the defaults
			run.BeginCase("Ignored: an unknown Style is Automatic");
			Parsed parsed = Parse(std::string(STANDARD_HEADER) + "[Row]\nKind=Choice\nLabel=Row\nChoice=A\nChoice=B\nDefault=A\nStyle=Carousel\n", MakeSource("Test.dll"));
			CHECK_EQUAL(run, parsed.declaration.settings.empty() ? ChoiceStyle::Dropdown : parsed.declaration.settings[0].choiceStyle, ChoiceStyle::Automatic);

			run.BeginCase("Ignored: an unknown Effect is NextStart, the header's included");
			parsed = Parse("[OptionsAPI]\nFormat=1\nSection=Test\nEffect=Now\n[Row]\nKind=Checkbox\nLabel=Row\nDefault=true\nEffect=NextWeek\n[Other]\nKind=Checkbox\nLabel=Other\nDefault=true\n", MakeSource("Test.dll"));
			CHECK_EQUAL(run, FindSetting(parsed.declaration, "Row") == nullptr ? SettingEffect::Now : FindSetting(parsed.declaration, "Row")->effect, SettingEffect::NextStart);
			CHECK_EQUAL(run, FindSetting(parsed.declaration, "Other") == nullptr ? SettingEffect::NextStart : FindSetting(parsed.declaration, "Other")->effect, SettingEffect::Now);
			parsed = Parse("[OptionsAPI]\nFormat=1\nSection=Test\nEffect=Later\n[Row]\nKind=Checkbox\nLabel=Row\nDefault=true\n", MakeSource("Test.dll"));
			CHECK_EQUAL(run, parsed.declaration.settings.empty() ? SettingEffect::Now : parsed.declaration.settings[0].effect, SettingEffect::NextStart);

			// NextCity is reserved for a later level and reads as NextStart, quietly (2.4)
			run.BeginCase("Ignored: NextCity reads as NextStart");
			parsed = Parse(std::string(STANDARD_HEADER) + "[Row]\nKind=Checkbox\nLabel=Row\nDefault=true\nEffect=NextCity\n", MakeSource("Test.dll"));
			CHECK_EQUAL(run, DescribeProblems(parsed.problems), "");
			CHECK_EQUAL(run, parsed.declaration.settings.empty() ? SettingEffect::Now : parsed.declaration.settings[0].effect, SettingEffect::NextStart);

			run.BeginCase("Ignored: a field on the wrong kind changes nothing");
			parsed = Parse(std::string(STANDARD_HEADER) + "[Row]\nKind=Choice\nLabel=Row\nChoice=A\nChoice=B\nDefault=A\nOn=yes\nSeparator=+\nUnit=px\nMaximumLength=5\nLaunchSwitch=Row\n", MakeSource("Test.dll"));
			DeclaredSetting const* row = FindSetting(parsed.declaration, "Row");
			if (CHECK(run, row != nullptr))
			{
				CHECK_EQUAL(run, row->onWord, "true");
				CHECK_EQUAL(run, row->separator, ',');
				CHECK_EQUAL(run, row->unit, "");
				CHECK_EQUAL(run, row->maximumLength, 260);
				CHECK_EQUAL(run, JoinTexts(row->launchSwitches, ","), "Row");
			}

			run.BeginCase("Ignored: a heading holds no place");
			parsed = Parse(std::string(STANDARD_HEADER) + "[Row]\nKind=Heading\nLabel=Row\nFile=Other.ini\nSection=Other\nKey=Other\nDefault=x\nMatchCase=yes\n", MakeSource("Test.dll"));
			row = FindSetting(parsed.declaration, "Row");
			if (CHECK(run, row != nullptr))
			{
				CHECK_EQUAL(run, row->file, "");
				CHECK_EQUAL(run, row->section, "");
				CHECK_EQUAL(run, row->key, "");
				CHECK_EQUAL(run, row->defaultValue, "");
				CHECK_EQUAL(run, row->match, NameMatch::IgnoringCase);
			}

			run.BeginCase("Ignored: the message names the field");
			parsed = Parse(std::string(STANDARD_HEADER) + "[Row]\nKind=Heading\nLabel=Row\nColour=red\n", MakeSource("Test.dll"));
			CHECK_EQUAL(run, parsed.problems.empty() ? std::string() : DescribeProblem(parsed.problems[0]), "line 7, Colour: Unknown field Colour is ignored.");
		}

		/**
		 * Rows and declarations of a later level (4.6): kept read-only, nothing else of
		 * them checked.
		 */
		void TestNewerPlugin(TestRun& run)
		{
			// An unknown kind keeps its label, description and the place it gives, and is held
			// as a Heading, which stores nothing
			run.BeginCase("Newer: an unknown Kind");
			Parsed parsed = Parse(
				std::string(STANDARD_HEADER) + "[New]\nKind=Button\nLabel=Press\nDescription=Runs it.\nFile=Other.ini\nSection=Run\nKey=Go\nMessage=0x1234\nDefault=anything\njust a stray\n",
				MakeSource("Test.dll")
			);
			CHECK(run, parsed.isUsed);
			CHECK_EQUAL(run, ListProblems(parsed.problems, ProblemWeight::Ignored), "line 4");
			CHECK(run, !HasProblemAboveIgnored(parsed.problems));
			DeclaredSetting const* row = FindSetting(parsed.declaration, "New");
			if (CHECK(run, row != nullptr))
			{
				CHECK(run, row->needsNewerPlugin);
				CHECK_EQUAL(run, row->kind, SettingKind::Heading);
				CHECK_EQUAL(run, row->label, "Press");
				CHECK_EQUAL(run, row->description, "Runs it.");
				CHECK_EQUAL(run, row->file, "Other.ini");
				CHECK_EQUAL(run, row->section, "Run");
				CHECK_EQUAL(run, row->key, "Go");
				CHECK_EQUAL(run, row->defaultValue, "");
				CHECK_EQUAL(run, row->line, 4);
			}

			// Only the place it gives: no header or DLL defaults
			run.BeginCase("Newer: an unknown Kind without a place");
			parsed = Parse(std::string(STANDARD_HEADER) + "[New]\nKind=Key\nLabel=Press\n", MakeSource("Test.dll"));
			row = FindSetting(parsed.declaration, "New");
			if (CHECK(run, row != nullptr))
			{
				CHECK(run, row->needsNewerPlugin);
				CHECK_EQUAL(run, row->file, "");
				CHECK_EQUAL(run, row->section, "");
				CHECK_EQUAL(run, row->key, "");
			}

			// A row's MinimumLevel above the plugin's keeps it read-only with its kind; a
			// plugin of that level reads it in full, and then finds its bad Default
			std::string const levelRows = std::string(STANDARD_HEADER) + "[Box]\nKind=Checkbox\nLabel=Box\nMinimumLevel=2\nDefault=maybe\n";
			run.BeginCase("Newer: a row's MinimumLevel above the plugin's");
			parsed = Parse(levelRows, MakeSource("Test.dll"));
			CHECK_EQUAL(run, ListProblems(parsed.problems, ProblemWeight::Ignored), "line 4");
			CHECK(run, !HasProblemAboveIgnored(parsed.problems));
			row = FindSetting(parsed.declaration, "Box");
			if (CHECK(run, row != nullptr))
			{
				CHECK(run, row->needsNewerPlugin);
				CHECK_EQUAL(run, row->kind, SettingKind::Checkbox);
				CHECK_EQUAL(run, row->minimumLevel, 2);
				CHECK_EQUAL(run, row->label, "Box");
			}

			run.BeginCase("Newer: the same row read by a plugin of its level");
			DeclarationSource source = MakeSource("Test.dll");
			source.pluginLevel = 2;
			parsed = Parse(levelRows, source);
			CHECK_EQUAL(run, ListProblems(parsed.problems, ProblemWeight::RowLeftOut), "line 8, Default");

			run.BeginCase("Newer: a row of a met MinimumLevel");
			parsed = Parse(std::string(STANDARD_HEADER) + "[Box]\nKind=Checkbox\nLabel=Box\nMinimumLevel=2\nDefault=true\n", source);
			row = FindSetting(parsed.declaration, "Box");
			if (CHECK(run, row != nullptr))
			{
				CHECK(run, !row->needsNewerPlugin);
				CHECK_EQUAL(run, row->minimumLevel, 2);
				CHECK_EQUAL(run, DescribeProblems(parsed.problems), "");
			}

			// A level that cannot be read is one the plugin cannot be sure it meets
			for (LevelCase const& levelCase : LEVEL_CASES)
			{
				run.BeginCase("Newer: a row's MinimumLevel " + ShowBytes(levelCase.level));
				parsed = Parse(std::string(STANDARD_HEADER) + "[Box]\nKind=Checkbox\nLabel=Box\nDefault=true\nMinimumLevel=" + std::string(levelCase.level) + "\n", MakeSource("Test.dll"));
				row = FindSetting(parsed.declaration, "Box");
				if (CHECK(run, row != nullptr))
				{
					CHECK_EQUAL(run, row->needsNewerPlugin, levelCase.isNewer);
					CHECK_EQUAL(run, row->minimumLevel, levelCase.minimumLevel);
				}

				run.BeginCase("Newer: the header's MinimumLevel " + ShowBytes(levelCase.level));
				parsed = Parse("[OptionsAPI]\nFormat=1\nMinimumLevel=" + std::string(levelCase.level) + "\n", MakeSource("Test.dll"));
				CHECK(run, parsed.isUsed);
				CHECK_EQUAL(run, parsed.declaration.needsNewerPlugin, levelCase.isNewer);
				CHECK_EQUAL(run, parsed.declaration.minimumLevel, levelCase.minimumLevel);
				CHECK_EQUAL(run, ListProblems(parsed.problems, ProblemWeight::Ignored), levelCase.isNewer ? "line 3, MinimumLevel" : "");
			}

			// A Note of a later level keeps its paragraphs
			run.BeginCase("Newer: a Note of a later level");
			parsed = Parse(std::string(STANDARD_HEADER) + "[Text]\nKind=Note\nMinimumLevel=3\nLabel=First\nLabel=Second\n", MakeSource("Test.dll"));
			row = FindSetting(parsed.declaration, "Text");
			if (CHECK(run, row != nullptr))
			{
				CHECK(run, row->needsNewerPlugin);
				CHECK_EQUAL(run, row->kind, SettingKind::Note);
				CHECK_EQUAL(run, row->label, "First\nSecond");
			}

			// A row naming one of a later level cannot say whether it is enabled, so it
			// is shown read-only too, its condition kept as written: a Choice of a later
			// level was never given values to check against, and an unknown kind has none
			run.BeginCase("Newer: EnabledBy naming a Checkbox of a later level");
			parsed = Parse(std::string(STANDARD_HEADER) + "[Box]\nKind=Checkbox\nLabel=Box\nMinimumLevel=2\nDefault=true\n[Child]\nKind=Checkbox\nLabel=Child\nDefault=true\nEnabledBy=box\n", MakeSource("Test.dll"));
			CHECK_EQUAL(run, ListProblems(parsed.problems, ProblemWeight::Ignored), "line 4; line 13, EnabledBy");
			row = FindSetting(parsed.declaration, "Child");
			if (CHECK(run, row != nullptr))
			{
				CHECK(run, row->needsNewerPlugin);
				CHECK_EQUAL(run, DescribeCondition(row->enabledBy), "Box");
				CHECK_EQUAL(run, row->defaultValue, "true");
			}

			run.BeginCase("Newer: EnabledBy naming a Choice of a later level");
			parsed = Parse(std::string(STANDARD_HEADER) + "[Mode]\nKind=Choice\nLabel=Mode\nMinimumLevel=2\nChoice=A\nChoice=B\nDefault=A\n[Child]\nKind=Heading\nLabel=Child\nEnabledBy=Mode:A, b\n", MakeSource("Test.dll"));
			CHECK(run, !HasProblemAboveIgnored(parsed.problems));
			row = FindSetting(parsed.declaration, "Child");
			if (CHECK(run, row != nullptr))
			{
				CHECK(run, row->needsNewerPlugin);
				CHECK_EQUAL(run, DescribeCondition(row->enabledBy), "Mode:A,b");
			}

			run.BeginCase("Newer: EnabledBy naming an unknown kind, and a chain below it");
			parsed = Parse(std::string(STANDARD_HEADER) + "[Toggle]\nKind=Toggle\nLabel=Toggle\n[Child]\nKind=Checkbox\nLabel=Child\nDefault=true\nEnabledBy=!Toggle\n[Grandchild]\nKind=Heading\nLabel=Grandchild\nEnabledBy=Child\n", MakeSource("Test.dll"));
			CHECK(run, !HasProblemAboveIgnored(parsed.problems));
			CHECK_EQUAL(run, JoinIds(parsed.declaration), "Toggle,Child,Grandchild");
			row = FindSetting(parsed.declaration, "Child");
			if (CHECK(run, row != nullptr))
			{
				CHECK(run, row->needsNewerPlugin);
				CHECK_EQUAL(run, DescribeCondition(row->enabledBy), "!Toggle");
			}

			row = FindSetting(parsed.declaration, "Grandchild");
			CHECK(run, row != nullptr && row->needsNewerPlugin);

			// The header's MinimumLevel above the plugin's lists the mod without settings: its
			// name, description and NeededBy are read, its rows and other fields are not
			run.BeginCase("Newer: the header's MinimumLevel above the plugin's");
			std::string const newerHeader =
				"[OptionsAPI]\nFormat=1\nName=Later\nMinimumLevel=2\nMinimumVersion=x\nCreateFile=Sometimes\nNeededBy=Others.\nDescription=Does more.\n"
				"[Bad]\nKind=Checkbox\nLabel=Bad\nDefault=maybe\n";
			parsed = Parse(newerHeader, MakeSource("Test.dll"));
			CHECK(run, parsed.isUsed);
			CHECK_EQUAL(run, ListProblems(parsed.problems, ProblemWeight::Ignored), "line 4, MinimumLevel");
			CHECK(run, !HasProblemAboveIgnored(parsed.problems));
			CHECK(run, parsed.declaration.needsNewerPlugin);
			CHECK_EQUAL(run, parsed.declaration.minimumLevel, 2);
			CHECK_EQUAL(run, parsed.declaration.name, "Later");
			CHECK_EQUAL(run, parsed.declaration.description, "Does more.");
			CHECK_EQUAL(run, parsed.declaration.neededBy, "Others.");
			CHECK(run, parsed.declaration.settings.empty());

			run.BeginCase("Newer: the same declaration read by a plugin of its level");
			parsed = Parse(newerHeader, source);
			CheckNotUsed(run, parsed, "line 5, MinimumVersion");
		}

		/** Fields marked R repeat and keep their order (4.3, 4.4). */
		void TestRepeatedFields(TestRun& run)
		{
			run.BeginCase("Repeated: every R field in order");
			Parsed const parsed = Parse(
				"[OptionsAPI]\nFormat=1\nSection=Test\nDescription=First\nDescription=Second\n"
				"DllSha256=" "AA77ED355C54F92EBF6B84170EA93BC2249A72F4BE48E3F635806FB8E54BF693\n"
				"DllSha256=0000000000000000000000000000000000000000000000000000000000000001\n"
				"[Row]\nKind=Checkbox\nLabel=Row\nDescription=One\nDescription=\nDescription=Three\nDefault=true\n"
				"BlockedByKey=Zeta\nBlockedByKey=Alpha\nLaunchSwitch=Second\nLaunchSwitch=First\n"
				"[Choose]\nKind=Choice\nLabel=Choose\nChoice=Z|Last\nChoice=A|First\nDefault=A\n"
				"[Set]\nKind=Flags\nLabel=Set\nFlag=Z\nFlag=A\nDefault=A,Z\n"
				"[Text]\nKind=Note\nLabel=Paragraph one\nLabel=Paragraph two\n",
				MakeSource("Test.dll")
			);
			CHECK(run, parsed.isUsed);
			CHECK_EQUAL(run, DescribeProblems(parsed.problems), "");
			CHECK_EQUAL(run, parsed.declaration.description, "First\nSecond");
			CHECK_EQUAL(run, JoinTexts(parsed.declaration.dllSha256, ","), std::string(LOWER_HASH) + "," + std::string(OTHER_HASH));

			DeclaredSetting const* row = FindSetting(parsed.declaration, "Row");
			if (CHECK(run, row != nullptr))
			{
				CHECK_EQUAL(run, row->description, "One\n\nThree");
				CHECK_EQUAL(run, JoinTexts(row->blockedByKeys, ","), "Zeta,Alpha");
				CHECK_EQUAL(run, JoinTexts(row->launchSwitches, ","), "Second,First");
			}

			row = FindSetting(parsed.declaration, "Choose");
			if (CHECK(run, row != nullptr))
			{
				CHECK_EQUAL(run, JoinItems(row->items), "Z|Last\nA|First");
			}

			// A set is spelled in declaration order, not the order Default gave
			row = FindSetting(parsed.declaration, "Set");
			if (CHECK(run, row != nullptr))
			{
				CHECK_EQUAL(run, JoinItems(row->items), "Z|Z\nA|A");
				CHECK_EQUAL(run, row->defaultValue, "Z,A");
			}

			row = FindSetting(parsed.declaration, "Text");
			if (CHECK(run, row != nullptr))
			{
				CHECK_EQUAL(run, row->label, "Paragraph one\nParagraph two");
			}
		}

		/** The header's defaults reach every storing row, and a row's own fields win (4.3). */
		void TestHeaderDefaults(TestRun& run)
		{
			run.BeginCase("Defaults: the header's reach rows and rows override them");
			Parsed parsed = Parse(
				"[OptionsAPI]\nFormat=1\nFile=Shared.ini\nSection=Main\nEffect=Now\nEffectNote=Soon.\nMatchCase=yes\nAddKey=no\nRequired=yes\nCommentsAfterValues=Keep\n"
				"[Inherits]\nKind=Checkbox\nLabel=Inherits\nDefault=true\n"
				"[Overrides]\nKind=Checkbox\nLabel=Overrides\nDefault=true\nFile=Own.ini\nSection=Own\nEffect=NextStart\nEffectNote=Later.\nMatchCase=no\nAddKey=yes\nRequired=no\nCommentsAfterValues=Drop\nHidden=yes\n"
				"[Title]\nKind=Heading\nLabel=Title\n",
				MakeSource("Test.dll")
			);
			CHECK(run, parsed.isUsed);
			CHECK_EQUAL(run, DescribeProblems(parsed.problems), "");

			DeclaredSetting const* row = FindSetting(parsed.declaration, "Inherits");
			if (CHECK(run, row != nullptr))
			{
				CHECK_EQUAL(run, row->file, "Shared.ini");
				CHECK_EQUAL(run, row->section, "Main");
				CHECK_EQUAL(run, row->key, "Inherits");
				CHECK_EQUAL(run, row->effect, SettingEffect::Now);
				CHECK_EQUAL(run, row->effectNote, "Soon.");
				CHECK_EQUAL(run, row->match, NameMatch::WithCase);
				CHECK(run, !row->canAddKey);
				CHECK(run, row->isRequired);
				CHECK_EQUAL(run, row->comments, CommentsAfterValues::Keep);
				CHECK(run, !row->isHidden);
				CHECK_EQUAL(run, row->line, 11);
			}

			row = FindSetting(parsed.declaration, "Overrides");
			if (CHECK(run, row != nullptr))
			{
				CHECK_EQUAL(run, row->file, "Own.ini");
				CHECK_EQUAL(run, row->section, "Own");
				CHECK_EQUAL(run, row->effect, SettingEffect::NextStart);
				CHECK_EQUAL(run, row->effectNote, "Later.");
				CHECK_EQUAL(run, row->match, NameMatch::IgnoringCase);
				CHECK(run, row->canAddKey);
				CHECK(run, !row->isRequired);
				CHECK_EQUAL(run, row->comments, CommentsAfterValues::Drop);
				CHECK(run, row->isHidden);
			}

			// A heading stores nothing, so it takes none of them
			row = FindSetting(parsed.declaration, "Title");
			if (CHECK(run, row != nullptr))
			{
				CHECK_EQUAL(run, row->file, "");
				CHECK_EQUAL(run, row->section, "");
				CHECK_EQUAL(run, row->effect, SettingEffect::NextStart);
				CHECK_EQUAL(run, row->effectNote, "");
				CHECK_EQUAL(run, row->match, NameMatch::IgnoringCase);
				CHECK(run, !row->isRequired);
			}

			// Without any of them, a row holds the format's own defaults
			run.BeginCase("Defaults: the format's own");
			parsed = Parse(std::string(STANDARD_HEADER) + "[Row]\nKind=Checkbox\nLabel=Row\nDefault=true\n", MakeSource("Test.dll"));
			row = FindSetting(parsed.declaration, "Row");
			if (CHECK(run, row != nullptr))
			{
				CHECK_EQUAL(run, row->file, "Test.ini");
				CHECK_EQUAL(run, row->key, "Row");
				CHECK_EQUAL(run, row->effect, SettingEffect::NextStart);
				CHECK_EQUAL(run, row->match, NameMatch::IgnoringCase);
				CHECK(run, row->canAddKey);
				CHECK(run, !row->isRequired);
				CHECK(run, !row->isHidden);
				CHECK_EQUAL(run, row->comments, CommentsAfterValues::Drop);
				CHECK_EQUAL(run, row->indent, 0);
				CHECK_EQUAL(run, row->onWord, "true");
				CHECK_EQUAL(run, row->offWord, "false");
				CHECK_EQUAL(run, row->minimumLevel, 1);
				CHECK_EQUAL(run, DescribeCondition(row->enabledBy), "");
			}

			// A header word that changes how a row reads is checked as in a row
			run.BeginCase("Defaults: the header's MatchCase reaches a row's checks");
			CheckLeftOut(run, "[OptionsAPI]\nFormat=1\nSection=Test\nMatchCase=yes\n", "[Bad]\nKind=Checkbox\nLabel=Bad\nDefault=TRUE\n", "line 8, Default", 1);
		}

		/**
		 * File and Name defaulting from the name of the DLL found, built-in entry or not, and
		 * from a built-in entry's Dll only when no DLL is to hand (4.3).
		 */
		void TestFileDefaults(TestRun& run)
		{
			// Not constant like the other tables, as a source holds strings
			FileDefaultCase const fileCases[] = {
				{ "From the DLL's name", MakeSource("SC4AutoSave.dll"), "", "SC4AutoSave.ini", "SC4AutoSave" },
				{ "Only the last extension is replaced", MakeSource("My.Mod.dll"), "", "My.Mod.ini", "My.Mod" },
				{ "A DLL name without an extension", MakeSource("NoExtension"), "", "NoExtension.ini", "NoExtension" },
				{ "From the header's File", MakeSource("Test.dll"), "File=Fixed.ini\n", "Fixed.ini", "Test" },
				{ "From the header's File in a built-in entry", MakeBuiltInSource("Renamed.dll"), "Dll=Original.dll\nFile=Fixed.ini\n", "Fixed.ini", "Renamed" },
				{ "A built-in entry from the DLL found, not its Dll", MakeBuiltInSource("Renamed.dll"), "Dll=Original.dll\n", "Renamed.ini", "Renamed" },
				{ "From a built-in entry's Dll alone", MakeBuiltInSource(""), "Dll=Original.dll\n", "Original.ini", "Original" },
			};

			for (FileDefaultCase const& fileCase : fileCases)
			{
				run.BeginCase(std::string("File: ") + fileCase.name);
				Parsed const parsed = Parse("[OptionsAPI]\nFormat=1\nSection=Test\n" + std::string(fileCase.header) + "[Row]\nKind=Checkbox\nLabel=Row\nDefault=true\n", fileCase.source);
				CHECK(run, parsed.isUsed);
				CHECK_EQUAL(run, DescribeProblems(parsed.problems), "");
				CHECK_EQUAL(run, parsed.declaration.name, fileCase.modName);
				CHECK_EQUAL(run, parsed.declaration.settings.empty() ? std::string() : parsed.declaration.settings[0].file, fileCase.file);
			}
		}

		/**
		 * Decimals from the most places among Minimum, Maximum, Step and Default, and
		 * Step one unit of the last (4.4).
		 */
		void TestNumberDefaults(TestRun& run)
		{
			for (NumberDefaultCase const& numberCase : NUMBER_DEFAULT_CASES)
			{
				run.BeginCase(std::string("Number: ") + numberCase.name);
				Parsed const parsed = Parse(std::string(STANDARD_HEADER) + "[Row]\nKind=Number\nLabel=Row\n" + std::string(numberCase.fields), MakeSource("Test.dll"));
				CHECK_EQUAL(run, DescribeProblems(parsed.problems), "");
				DeclaredSetting const* const row = FindSetting(parsed.declaration, "Row");
				if (!CHECK(run, row != nullptr))
				{
					continue;
				}

				CHECK_EQUAL(run, row->decimals, numberCase.decimals);
				CHECK_EQUAL(run, row->minimum, numberCase.minimum);
				CHECK_EQUAL(run, row->maximum, numberCase.maximum);
				CHECK_EQUAL(run, row->step, numberCase.step);
				CHECK_EQUAL(run, row->defaultValue, numberCase.defaultValue);
				CHECK_EQUAL(run, row->whenMissing, numberCase.defaultValue);
			}

			run.BeginCase("Number: Style and Unit");
			Parsed const parsed = Parse(std::string(STANDARD_HEADER) + "[Row]\nKind=Number\nLabel=Row\nMinimum=1\nMaximum=9\nDefault=1\nStyle=slider\nUnit=px\n[Row2]\nKind=Number\nLabel=Row\nMinimum=1\nMaximum=9\nDefault=1\nStyle=Field\n", MakeSource("Test.dll"));
			DeclaredSetting const* row = FindSetting(parsed.declaration, "Row");
			CHECK(run, row != nullptr && row->numberStyle == NumberStyle::Slider && row->unit == "px");
			row = FindSetting(parsed.declaration, "Row2");
			CHECK(run, row != nullptr && row->numberStyle == NumberStyle::Field && row->unit.empty());
		}

		/** Default and WhenMissing are stored as the row spells them (2.3). */
		void TestSpelledValues(TestRun& run)
		{
			for (SpellCase const& spellCase : SPELL_CASES)
			{
				run.BeginCase(std::string("Spelled: ") + spellCase.name);
				Parsed const parsed = Parse(std::string(STANDARD_HEADER) + "[Row]\nLabel=Row\n" + std::string(spellCase.row), MakeSource("Test.dll"));
				CHECK_EQUAL(run, DescribeProblems(parsed.problems), "");
				DeclaredSetting const* const row = FindSetting(parsed.declaration, "Row");
				if (!CHECK(run, row != nullptr))
				{
					continue;
				}

				CHECK_EQUAL(run, row->defaultValue, spellCase.defaultValue);
				CHECK_EQUAL(run, row->whenMissing, spellCase.whenMissing);
			}
		}

		/** A row's other fields as they are read: words, items, conditions and keys. */
		void TestRowFields(TestRun& run)
		{
			run.BeginCase("Row: a checkbox's words");
			Parsed parsed = Parse(std::string(STANDARD_HEADER) + "[Row]\nKind=Checkbox\nLabel=Row\nOn=on\nOff=off\nReadOn= true , enabled ,1\nReadOff=false,disabled,0\nDefault=off\n", MakeSource("Test.dll"));
			DeclaredSetting const* row = FindSetting(parsed.declaration, "Row");
			if (CHECK(run, row != nullptr))
			{
				CHECK_EQUAL(run, row->onWord, "on");
				CHECK_EQUAL(run, row->offWord, "off");
				CHECK_EQUAL(run, JoinTexts(row->readOnWords, ","), "true,enabled,1");
				CHECK_EQUAL(run, JoinTexts(row->readOffWords, ","), "false,disabled,0");
			}

			// A label after the first '|', trimmed; none, or an empty one, is the value
			run.BeginCase("Row: a choice's items");
			parsed = Parse(std::string(STANDARD_HEADER) + "[Row]\nKind=Choice\nLabel=Row\nStyle=Dropdown\nChoice=A\nChoice=B|\nChoice=C| Sea | more\nDefault=A\n", MakeSource("Test.dll"));
			row = FindSetting(parsed.declaration, "Row");
			if (CHECK(run, row != nullptr))
			{
				CHECK_EQUAL(run, JoinItems(row->items), "A|A\nB|B\nC|Sea | more");
				CHECK_EQUAL(run, row->choiceStyle, ChoiceStyle::Dropdown);
			}

			// A flag with an empty label is kept, hidden; one without a '|' shows its name
			run.BeginCase("Row: a set's flags");
			parsed = Parse(std::string(STANDARD_HEADER) + "[Row]\nKind=Flags\nLabel=Row\nSeparator=+\nFlag=A\nFlag=B|Bee\nFlag=Hidden|\nDefault=Hidden\n", MakeSource("Test.dll"));
			row = FindSetting(parsed.declaration, "Row");
			if (CHECK(run, row != nullptr))
			{
				CHECK_EQUAL(run, JoinItems(row->items), "A|A\nB|Bee\nHidden|");
				CHECK_EQUAL(run, row->separator, '+');
				CHECK_EQUAL(run, row->defaultValue, "Hidden");
			}

			// Both parts around the '|' are trimmed, the value as the label is, so authors may
			// line them up; a choice keeps the spaces inside its value
			run.BeginCase("Row: spaces around the '|' of items");
			parsed = Parse(
				std::string(STANDARD_HEADER) + "[Row]\nKind=Choice\nLabel=Row\nChoice=Auto | On\nChoice=Off  |  Off\nChoice=Log only\t|\tShadow\nChoice=Plain \nDefault=log ONLY\n"
				"[Set]\nKind=Flags\nLabel=Set\nFlag=Agriculture | Farm fields\nFlag=KickOut |\nFlag=Zone \t\nDefault=agriculture,kickout\n",
				MakeSource("Test.dll")
			);
			CHECK_EQUAL(run, DescribeProblems(parsed.problems), "");
			row = FindSetting(parsed.declaration, "Row");
			if (CHECK(run, row != nullptr))
			{
				CHECK_EQUAL(run, JoinItems(row->items), "Auto|On\nOff|Off\nLog only|Shadow\nPlain|Plain");
				CHECK_EQUAL(run, row->defaultValue, "Log only");
			}

			row = FindSetting(parsed.declaration, "Set");
			if (CHECK(run, row != nullptr))
			{
				CHECK_EQUAL(run, JoinItems(row->items), "Agriculture|Farm fields\nKickOut|\nZone|Zone");
				CHECK_EQUAL(run, row->defaultValue, "Agriculture,KickOut");
			}

			// Conditions name the row as it declares itself, its values as it lists them
			run.BeginCase("Row: conditions");
			parsed = Parse(
				std::string(STANDARD_HEADER) + "[Mode]\nKind=Choice\nLabel=Mode\nChoice=Off\nChoice=Auto\nDefault=Off\n[Box]\nKind=Checkbox\nLabel=Box\nDefault=true\n"
				"[ByValues]\nKind=Heading\nLabel=Row\nEnabledBy=mode:auto,OFF\n[ByOn]\nKind=Heading\nLabel=Row\nEnabledBy=BOX\n[ByOff]\nKind=Heading\nLabel=Row\nEnabledBy=!box\n",
				MakeSource("Test.dll")
			);
			CHECK_EQUAL(run, DescribeProblems(parsed.problems), "");
			row = FindSetting(parsed.declaration, "ByValues");
			CHECK_EQUAL(run, row == nullptr ? std::string() : DescribeCondition(row->enabledBy), "Mode:Auto,Off");
			row = FindSetting(parsed.declaration, "ByOn");
			CHECK_EQUAL(run, row == nullptr ? std::string() : DescribeCondition(row->enabledBy), "Box");
			row = FindSetting(parsed.declaration, "ByOff");
			CHECK_EQUAL(run, row == nullptr ? std::string() : DescribeCondition(row->enabledBy), "!Box");

			run.BeginCase("Row: keys, indent and the rest");
			parsed = Parse(std::string(STANDARD_HEADER) + "[Row]\nKind=Text\nLabel=Row\nDescription=About it.\nKey=Other Key\nWhenMissingKey=Fallback\nMaximumLength=1024\nIndent=2\nRequired=yes\nAddKey=no\nDefault=x\n", MakeSource("Test.dll"));
			CHECK_EQUAL(run, DescribeProblems(parsed.problems), "");
			row = FindSetting(parsed.declaration, "Row");
			if (CHECK(run, row != nullptr))
			{
				CHECK_EQUAL(run, row->description, "About it.");
				CHECK_EQUAL(run, row->key, "Other Key");
				CHECK_EQUAL(run, row->whenMissingKey, "Fallback");
				CHECK_EQUAL(run, row->maximumLength, 1024);
				CHECK_EQUAL(run, row->indent, 2);
				CHECK(run, row->isRequired);
				CHECK(run, !row->canAddKey);
				CHECK_EQUAL(run, row->line, 4);
			}
		}

		/** IsDeclarationForDll: Dll against the OriginalFilename, else the file name (4.3). */
		void TestDllMatch(TestRun& run)
		{
			run.BeginCase("IsDeclarationForDll");
			Declaration declaration;
			CHECK(run, IsDeclarationForDll(declaration, "Any.dll", ""));
			CHECK(run, IsDeclarationForDll(declaration, "Any.dll", "Other.dll"));

			declaration.dll = "SC4AutoSave.dll";
			CHECK(run, IsDeclarationForDll(declaration, "SC4AutoSave.dll", ""));
			CHECK(run, IsDeclarationForDll(declaration, "sc4autosave.DLL", ""));
			CHECK(run, !IsDeclarationForDll(declaration, "Other.dll", ""));
			CHECK(run, !IsDeclarationForDll(declaration, "SC4AutoSave", ""));
			CHECK(run, IsDeclarationForDll(declaration, "Renamed.dll", "SC4AutoSave.dll"));
			CHECK(run, IsDeclarationForDll(declaration, "Renamed.dll", "SC4AUTOSAVE.dll"));

			// The OriginalFilename wins, so a DLL renamed to the Dll's name is another mod
			CHECK(run, !IsDeclarationForDll(declaration, "SC4AutoSave.dll", "Other.dll"));
		}

		/** IsKnownBuild: a version range, build hashes, both or neither (4.3, 6.4). */
		void TestKnownBuild(TestRun& run)
		{
			FileVersion const lower = MakeVersion(1, 2, 0, 0);
			FileVersion const middle = MakeVersion(1, 2, 3, 4);
			FileVersion const upper = MakeVersion(1, 2, 65535, 65535);
			FileVersion const below = MakeVersion(1, 1, 65535, 65535);
			FileVersion const above = MakeVersion(1, 3, 0, 0);

			run.BeginCase("IsKnownBuild: neither range nor hashes");
			Declaration declaration;
			CHECK(run, IsKnownBuild(declaration, nullptr, ""));
			CHECK(run, IsKnownBuild(declaration, &above, OTHER_HASH));

			// MinimumVersion=1.2 and MaximumVersion=1.2: every 1.2.x
			run.BeginCase("IsKnownBuild: a range only");
			declaration.hasMinimumVersion = true;
			CHECK(run, ParseFileVersion("1.2", 0, declaration.minimumVersion));
			declaration.hasMaximumVersion = true;
			CHECK(run, ParseFileVersion("1.2", 65535, declaration.maximumVersion));
			CHECK(run, IsKnownBuild(declaration, &lower, ""));
			CHECK(run, IsKnownBuild(declaration, &middle, ""));
			CHECK(run, IsKnownBuild(declaration, &upper, OTHER_HASH));
			CHECK(run, !IsKnownBuild(declaration, &below, ""));
			CHECK(run, !IsKnownBuild(declaration, &above, ""));
			CHECK(run, !IsKnownBuild(declaration, nullptr, ""));
			CHECK(run, !IsKnownBuild(declaration, nullptr, LOWER_HASH));

			run.BeginCase("IsKnownBuild: a minimum only");
			declaration.hasMaximumVersion = false;
			CHECK(run, IsKnownBuild(declaration, &above, ""));
			CHECK(run, IsKnownBuild(declaration, &lower, ""));
			CHECK(run, !IsKnownBuild(declaration, &below, ""));
			CHECK(run, !IsKnownBuild(declaration, nullptr, ""));

			run.BeginCase("IsKnownBuild: a maximum only");
			declaration.hasMinimumVersion = false;
			declaration.hasMaximumVersion = true;
			CHECK(run, IsKnownBuild(declaration, &below, ""));
			CHECK(run, IsKnownBuild(declaration, &upper, ""));
			CHECK(run, !IsKnownBuild(declaration, &above, ""));
			CHECK(run, !IsKnownBuild(declaration, nullptr, ""));

			// Hashes in any case, and any version or none
			run.BeginCase("IsKnownBuild: hashes only");
			declaration.hasMaximumVersion = false;
			declaration.dllSha256 = { std::string(LOWER_HASH), std::string(OTHER_HASH) };
			CHECK(run, IsKnownBuild(declaration, nullptr, LOWER_HASH));
			CHECK(run, IsKnownBuild(declaration, nullptr, UPPER_HASH));
			CHECK(run, IsKnownBuild(declaration, &above, OTHER_HASH));
			CHECK(run, !IsKnownBuild(declaration, nullptr, "0000000000000000000000000000000000000000000000000000000000000002"));
			CHECK(run, !IsKnownBuild(declaration, &middle, ""));

			run.BeginCase("IsKnownBuild: a range and hashes, both must hold");
			declaration.hasMinimumVersion = true;
			declaration.hasMaximumVersion = true;
			CHECK(run, IsKnownBuild(declaration, &middle, LOWER_HASH));
			CHECK(run, !IsKnownBuild(declaration, &middle, "0000000000000000000000000000000000000000000000000000000000000002"));
			CHECK(run, !IsKnownBuild(declaration, &above, LOWER_HASH));
			CHECK(run, !IsKnownBuild(declaration, nullptr, LOWER_HASH));
		}

		/** ParseFileVersion: parts, limits and what fills the missing ones. */
		void TestFileVersion(TestRun& run)
		{
			for (VersionCase const& versionCase : VERSION_CASES)
			{
				run.BeginCase("ParseFileVersion " + ShowBytes(versionCase.text) + " missing " + std::to_string(versionCase.missingPart));
				FileVersion version = MakeVersion(9, 9, 9, 9);
				CHECK_EQUAL(run, ParseFileVersion(versionCase.text, versionCase.missingPart, version), versionCase.isVersion);

				// A text that is no version leaves the output alone
				FileVersion const expected = versionCase.isVersion ? MakeVersion(versionCase.parts[0], versionCase.parts[1], versionCase.parts[2], versionCase.parts[3]) : MakeVersion(9, 9, 9, 9);
				CHECK_EQUAL(run, ShowVersion(version), ShowVersion(expected));
			}
		}

		/** DescribeProblem: the line and field when there are, then the message. */
		void TestDescribeProblem(TestRun& run)
		{
			run.BeginCase("DescribeProblem");
			CHECK_EQUAL(run, DescribeProblem({ ProblemWeight::RowLeftOut, 12, "Default", "A message." }), "line 12, Default: A message.");
			CHECK_EQUAL(run, DescribeProblem({ ProblemWeight::RowLeftOut, 12, "", "A message." }), "line 12: A message.");
			CHECK_EQUAL(run, DescribeProblem({ ProblemWeight::Ignored, 0, "Default", "A message." }), "Default: A message.");
			CHECK_EQUAL(run, DescribeProblem({ ProblemWeight::NotUsed, 0, "", "A message." }), "A message.");

			run.BeginCase("DescribeProblem: as the parser fills it");
			Parsed const parsed = Parse("[OptionsAPI]\nFormat=1\nDll=Other.dll\n", MakeSource("Test.dll"));
			CHECK_EQUAL(run, parsed.problems.empty() ? std::string() : DescribeProblem(parsed.problems[0]), "line 3, Dll: 'Other.dll' is not the DLL this file is beside, 'Test.dll'.");
			Parsed const large = Parse(std::string(MAXIMUM_DECLARATION_BYTES + 1, ';'), MakeSource("Test.dll"));
			CHECK_EQUAL(run, large.problems.empty() ? std::string() : DescribeProblem(large.problems[0]), "The file is over 256 KiB.");

			// A file saved as ANSI names the line of its first bad byte, as does a NUL
			Parsed const ansi = Parse(std::string(STANDARD_HEADER) + "[Row]\nKind=Heading\nLabel=Caf\xE9\n", MakeSource("Test.dll"));
			CHECK_EQUAL(run, ansi.problems.empty() ? std::string() : DescribeProblem(ansi.problems[0]), "line 6: The file is not UTF-8.");
			Parsed const nul = Parse("[OptionsAPI]\nFormat=1\nName=a\0b\n"sv, MakeSource("Test.dll"));
			CHECK_EQUAL(run, nul.problems.empty() ? std::string() : DescribeProblem(nul.problems[0]), "line 3: The file holds a NUL byte, so it reads as UTF-16.");
		}

		/** SC4AutoSave's entry (4.7), the two rows its example leaves as a comment written out. */
		void TestAutoSaveEntry(TestRun& run)
		{
			run.BeginCase("Entry: SC4AutoSave");
			Parsed const parsed = ParseEntry(run, AUTO_SAVE_DECLARATION, "SC4AutoSave.dll");
			Declaration const& declaration = parsed.declaration;
			CHECK_EQUAL(run, declaration.name, "SC4AutoSave");
			CHECK_EQUAL(run, declaration.dll, "SC4AutoSave.dll");
			CHECK_EQUAL(run, declaration.description, "Saves the city you are playing every few minutes. It reads these settings at start.");
			CHECK(run, declaration.isFileRequired);
			CHECK_EQUAL(run, declaration.createFile, CreateFileRule::Declaration);
			CHECK_EQUAL(run, JoinIds(declaration), "IntervalInMinutes,FastSave,IgnoreTimePaused,LogSaveEvents");

			// Every 1.2.x and nothing else
			FileVersion const known = MakeVersion(1, 2, 0, 0);
			FileVersion const newer = MakeVersion(1, 3, 0, 0);
			CHECK_EQUAL(run, ShowVersion(declaration.minimumVersion), "1.2.0.0");
			CHECK_EQUAL(run, ShowVersion(declaration.maximumVersion), "1.2.65535.65535");
			CHECK(run, IsKnownBuild(declaration, &known, ""));
			CHECK(run, !IsKnownBuild(declaration, &newer, ""));
			CHECK(run, !IsKnownBuild(declaration, nullptr, ""));

			// Every row in the header's file and section, with case, required, read at
			// the next start
			for (DeclaredSetting const& row : declaration.settings)
			{
				run.BeginCase("Entry: SC4AutoSave " + row.id);
				CHECK_EQUAL(run, row.file, "SC4AutoSave.ini");
				CHECK_EQUAL(run, row.section, "AutoSave");
				CHECK_EQUAL(run, row.key, row.id);
				CHECK_EQUAL(run, row.match, NameMatch::WithCase);
				CHECK(run, row.isRequired);
				CHECK(run, row.canAddKey);
				CHECK_EQUAL(run, row.effect, SettingEffect::NextStart);
				CHECK_EQUAL(run, row.comments, CommentsAfterValues::Drop);
				CHECK(run, !row.needsNewerPlugin);
				CHECK_EQUAL(run, row.isHidden, row.id == "LogSaveEvents");
				if (row.kind == SettingKind::Checkbox)
				{
					CHECK_EQUAL(run, row.onWord, "true");
					CHECK_EQUAL(run, row.offWord, "false");
					CHECK_EQUAL(run, JoinTexts(row.readOnWords, ","), "1");
					CHECK_EQUAL(run, JoinTexts(row.readOffWords, ","), "0");
					CHECK_EQUAL(run, row.defaultValue, "true");
					CHECK_EQUAL(run, row.whenMissing, "true");
				}
			}

			run.BeginCase("Entry: SC4AutoSave rows");
			DeclaredSetting const* row = FindSetting(declaration, "IntervalInMinutes");
			if (CHECK(run, row != nullptr))
			{
				CHECK_EQUAL(run, row->kind, SettingKind::Number);
				CHECK_EQUAL(run, row->label, "Save every");
				CHECK_EQUAL(run, row->unit, "minutes");
				CHECK_EQUAL(run, row->minimum, 1);
				CHECK_EQUAL(run, row->maximum, 120);
				CHECK_EQUAL(run, row->step, 1);
				CHECK_EQUAL(run, row->decimals, 0);
				CHECK_EQUAL(run, row->defaultValue, "15");
				CHECK_EQUAL(run, row->whenMissing, "15");
				CHECK_EQUAL(run, row->numberStyle, NumberStyle::Slider);
				CHECK_EQUAL(run, row->line, 15);
			}

			row = FindSetting(declaration, "FastSave");
			if (CHECK(run, row != nullptr))
			{
				CHECK_EQUAL(run, row->label, "Fast save");
				CHECK_EQUAL(run, row->description, "Saves without updating the region view's picture of the city, which is quicker.");
			}

			row = FindSetting(declaration, "IgnoreTimePaused");
			CHECK_EQUAL(run, row == nullptr ? std::string() : row->label, "Leave out paused time");
		}

		/** Department of Efficiency's entry (6.4): 35 settings in three sections. */
		void TestDepartmentEntry(TestRun& run)
		{
			run.BeginCase("Entry: Department of Efficiency");
			Parsed const parsed = ParseEntry(run, DEPARTMENT_DECLARATION, "DepartmentEfficiency.dll");
			Declaration const& declaration = parsed.declaration;
			CHECK_EQUAL(run, declaration.name, "Department of Efficiency");
			CHECK_EQUAL(run, declaration.dll, "DepartmentEfficiency.dll");
			CHECK(run, declaration.isFileRequired);
			CHECK_EQUAL(run, declaration.createFile, CreateFileRule::PacnewOnly);
			CHECK(run, !declaration.hasMinimumVersion);
			CHECK(run, !declaration.hasMaximumVersion);
			CHECK_EQUAL(run, JoinTexts(declaration.dllSha256, ","), LOWER_HASH);

			// No version resource: only the build it was read against is known
			FileVersion const anyVersion = MakeVersion(1, 0, 3, 0);
			CHECK(run, IsKnownBuild(declaration, nullptr, UPPER_HASH));
			CHECK(run, !IsKnownBuild(declaration, nullptr, OTHER_HASH));
			CHECK(run, !IsKnownBuild(declaration, &anyVersion, OTHER_HASH));

			// Two notes open the page, then a heading over each section's rows
			CHECK_EQUAL(
				run,
				JoinIds(declaration),
				"About,AutomaticNeeds,EducationHeading,FinanceMode,Education,Health,EducationReserve,HealthReserve,"
				"UtilityHeading,UtilityWatch,UtilityMode,UnifiedAuto,PlanPower,PlanWater,AutoPower,PowerReserve,PowerAging,AutoWater,WaterReserve,WaterPipes,"
				"AutoGarbage,GarbageReserve,LandfillAdvice,LandfillThreshold,AutoDeals,Arbitrage,TradePower,TradeWater,TradeGarbage,"
				"DemolitionHeading,DemolitionMode,DemolishDestroyed,DestroyedDays,Ruins,DemolishAbandoned,AbandonedDays,AbandonedZones,AbandonedReasons,BudgetLimit,Budget"
			);

			size_t storingCount = 0;
			for (DeclaredSetting const& row : declaration.settings)
			{
				if (row.kind != SettingKind::Heading && row.kind != SettingKind::Note)
				{
					++storingCount;
				}
			}

			CHECK_EQUAL(run, storingCount, 35);
			CheckRows(run, declaration, "DepartmentEfficiency.ini", DEPARTMENT_ROWS);
			CheckNumbers(run, declaration, DEPARTMENT_NUMBERS);

			// Each section's case and comment rules and its note on when DoE reads it again
			for (ExpectedRow const& expected : DEPARTMENT_ROWS)
			{
				run.BeginCase(std::string("Entry: Department of Efficiency section rules of ") + std::string(expected.id));
				DeclaredSetting const* const row = FindSetting(declaration, expected.id);
				if (!CHECK(run, row != nullptr))
				{
					continue;
				}

				bool const isDemolition = expected.section == "LotDemolition";
				CHECK_EQUAL(run, row->match, isDemolition ? NameMatch::IgnoringCase : NameMatch::WithCase);
				CHECK_EQUAL(run, row->comments, isDemolition ? CommentsAfterValues::Keep : CommentsAfterValues::Drop);
				CHECK_EQUAL(run, row->effect, SettingEffect::Now);
				CHECK_EQUAL(run, row->effectNote, isDemolition ? DEMOLITION_EFFECT_NOTE : expected.section == "AutoFinance" ? FINANCE_EFFECT_NOTE : UTILITY_EFFECT_NOTE);
				CHECK(run, row->canAddKey);
				CHECK(run, !row->isRequired);
				CHECK(run, !row->isHidden);
				CHECK(run, row->launchSwitches.empty());
				CHECK(run, !row->label.empty());
			}

			run.BeginCase("Entry: Department of Efficiency items and labels");
			DeclaredSetting const* row = FindSetting(declaration, "FinanceMode");
			if (CHECK(run, row != nullptr))
			{
				CHECK_EQUAL(run, JoinItems(row->items), "Off|Off\nShadow|Log only\nAuto|On");
				CHECK_EQUAL(run, row->choiceStyle, ChoiceStyle::RadioButtons);
			}

			row = FindSetting(declaration, "AbandonedZones");
			CHECK_EQUAL(run, row == nullptr ? std::string() : JoinItems(row->items), "Residential|Residential\nCommercial|Commercial\nIndustrial|Industrial\nAgriculture|Farm fields");

			// Unknown and KickOut are kept when the file holds them, with no checkbox
			row = FindSetting(declaration, "AbandonedReasons");
			CHECK_EQUAL(
				run,
				row == nullptr ? std::string() : JoinItems(row->items),
				"LowDesirability|Low desirability\nCommuteTime|Long commutes\nLowDemand|Low demand\nNoPower|No power\nNoWater|No water\nUnknown|\nKickOut|"
			);

			row = FindSetting(declaration, "UtilityWatch");
			CHECK_EQUAL(run, row == nullptr ? std::string() : row->label, "Watch power, water and sanitation");
			row = FindSetting(declaration, "UnifiedAuto");
			CHECK_EQUAL(run, row == nullptr ? std::string() : row->label, "Allow automatic management");
			row = FindSetting(declaration, "AbandonedReasons");
			CHECK_EQUAL(run, row == nullptr ? std::string() : row->label, "Abandoned because of");
			row = FindSetting(declaration, "LandfillThreshold");
			CHECK_EQUAL(run, row == nullptr ? 0u : row->indent, 2u);
			row = FindSetting(declaration, "About");
			CHECK(run, row != nullptr && row->kind == SettingKind::Note && row->label.starts_with("Department of Efficiency's own options window"));
			row = FindSetting(declaration, "DemolitionHeading");
			CHECK(run, row != nullptr && row->kind == SettingKind::Heading && row->label == "Lot demolition");

			// DoE's own values read as the rows' rules say: Off and Auto with case in
			// [AutoFinance], any case and comments cut in [LotDemolition]
			run.BeginCase("Entry: Department of Efficiency reading its file");
			row = FindSetting(declaration, "FinanceMode");
			if (CHECK(run, row != nullptr))
			{
				CHECK_EQUAL(run, ReadSettingValue(*row, { true, "Auto" }, {}).state, ValueState::Readable);
				CHECK_EQUAL(run, ReadSettingValue(*row, { true, "auto" }, {}).state, ValueState::NotListed);
				CHECK_EQUAL(run, ReadSettingValue(*row, {}, {}).shownValue, "Off");
			}

			row = FindSetting(declaration, "EducationReserve");
			if (CHECK(run, row != nullptr))
			{
				CHECK_EQUAL(run, ReadSettingValue(*row, {}, { true, "12" }).shownValue, "12");
			}

			row = FindSetting(declaration, "AbandonedReasons");
			if (CHECK(run, row != nullptr))
			{
				ValueReading const reading = ReadSettingValue(*row, { true, ReadAsMod("kickout, lowdemand ; note", row->comments) }, {});
				CHECK_EQUAL(run, reading.state, ValueState::Readable);
				CHECK_EQUAL(run, reading.shownValue, "LowDemand,KickOut");
			}
		}

		/** SCD3D11's entry (6.4): words of its own, comments cut, a launch switch per key. */
		void TestScd3d11Entry(TestRun& run)
		{
			run.BeginCase("Entry: SCD3D11");
			Parsed const parsed = ParseEntry(run, SCD3D11_DECLARATION, "SCD3D11.dll");
			Declaration const& declaration = parsed.declaration;
			CHECK_EQUAL(run, declaration.name, "SCD3D11");
			CHECK_EQUAL(run, JoinIds(declaration), "Renderer,LiveShadows,VSync,MaxFPS");

			// Renamed, for load order say, SCD3D11 still matches its entry by
			// OriginalFilename and reads the ini of its new name
			// (FileSystem::GetDllIniFilePath), so the entry's rows must name that file
			// too, as the same text beside the DLL does
			run.BeginCase("Entry: SCD3D11 renamed");
			DeclarationSource renamed = MakeBuiltInSource("zz_SCD3D11.dll");
			renamed.originalFilename = "SCD3D11.dll";
			for (bool const isBuiltIn : { true, false })
			{
				renamed.isBuiltIn = isBuiltIn;
				Parsed const renamedParsed = Parse(SCD3D11_DECLARATION, renamed);
				CHECK(run, renamedParsed.isUsed);
				CHECK_EQUAL(run, DescribeProblems(renamedParsed.problems), "");
				CHECK_EQUAL(run, renamedParsed.declaration.name, "SCD3D11");
				CHECK_EQUAL(run, JoinIds(renamedParsed.declaration), "Renderer,LiveShadows,VSync,MaxFPS");
				for (DeclaredSetting const& row : renamedParsed.declaration.settings)
				{
					CHECK_EQUAL(run, row.file, row.kind == SettingKind::Note ? "" : "zz_SCD3D11.ini");
				}
			}

			run.BeginCase("Entry: SCD3D11 versions");
			FileVersion const known = MakeVersion(0, 5, 2, 0);
			FileVersion const newer = MakeVersion(0, 6, 0, 0);
			CHECK(run, IsKnownBuild(declaration, &known, ""));
			CHECK(run, !IsKnownBuild(declaration, &newer, ""));

			DeclaredSetting const* row = FindSetting(declaration, "Renderer");
			if (CHECK(run, row != nullptr))
			{
				CHECK_EQUAL(run, row->kind, SettingKind::Note);
				CHECK_EQUAL(run, row->label, "These apply when DirectX 11 (SCD3D11) draws. Graphic Options chooses the renderer.");
			}

			// The file named after the DLL, comments cut, and each key's switch
			for (SwitchedCheckbox const& checkbox : SCD3D11_CHECKBOXES)
			{
				run.BeginCase(std::string("Entry: SCD3D11 ") + std::string(checkbox.id));
				row = FindSetting(declaration, checkbox.id);
				if (!CHECK(run, row != nullptr))
				{
					continue;
				}

				CHECK_EQUAL(run, row->kind, SettingKind::Checkbox);
				CHECK_EQUAL(run, row->file, "SCD3D11.ini");
				CHECK_EQUAL(run, row->section, "SCD3D11");
				CHECK_EQUAL(run, row->key, checkbox.id);
				CHECK_EQUAL(run, row->onWord, "on");
				CHECK_EQUAL(run, row->offWord, "off");
				CHECK_EQUAL(run, JoinTexts(row->readOnWords, ","), "true,enabled,1");
				CHECK_EQUAL(run, JoinTexts(row->readOffWords, ","), "false,disabled,0");
				CHECK_EQUAL(run, row->defaultValue, checkbox.defaultValue);
				CHECK_EQUAL(run, row->whenMissing, checkbox.defaultValue);
				CHECK_EQUAL(run, row->comments, CommentsAfterValues::Keep);
				CHECK_EQUAL(run, row->match, NameMatch::IgnoringCase);
				CHECK_EQUAL(run, row->effect, SettingEffect::NextStart);
				CHECK_EQUAL(run, JoinTexts(row->launchSwitches, ","), checkbox.id);
			}

			run.BeginCase("Entry: SCD3D11 MaxFPS");
			row = FindSetting(declaration, "MaxFPS");
			if (CHECK(run, row != nullptr))
			{
				CHECK_EQUAL(run, row->kind, SettingKind::Number);
				CHECK_EQUAL(run, row->label, "Frame rate limit");
				CHECK_EQUAL(run, row->file, "SCD3D11.ini");
				CHECK_EQUAL(run, row->minimum, 10);
				CHECK_EQUAL(run, row->maximum, 1000);
				CHECK_EQUAL(run, row->step, 1);
				CHECK_EQUAL(run, row->decimals, 0);
				CHECK_EQUAL(run, JoinItems(row->items), "screen|Twice the display's refresh rate (VSync off only)\noff|No limit");
				CHECK_EQUAL(run, row->defaultValue, "screen");
				CHECK_EQUAL(run, row->numberStyle, NumberStyle::Field);
				CHECK_EQUAL(run, row->comments, CommentsAfterValues::Keep);
				CHECK_EQUAL(run, JoinTexts(row->launchSwitches, ","), "MaxFPS");
			}
		}

		/** SC4RenderServices' entry (6.4): decimal sliders and a dropdown. */
		void TestRenderServicesEntry(TestRun& run)
		{
			run.BeginCase("Entry: SC4RenderServices");
			Parsed const parsed = ParseEntry(run, RENDER_SERVICES_DECLARATION, "SC4RenderServices.dll");
			Declaration const& declaration = parsed.declaration;
			CHECK_EQUAL(run, declaration.name, "SC4RenderServices");
			CHECK_EQUAL(run, declaration.neededBy, "Plop and Paint, Terrain Extensions and Zoning Extensions use its services.");
			CHECK_EQUAL(run, JoinIds(declaration), "UIScale,FontSize,Theme");

			FileVersion const known = MakeVersion(0, 9, 2, 0);
			CHECK(run, IsKnownBuild(declaration, &known, ""));

			ExpectedNumber const numbers[] = {
				{ .id = "UIScale", .minimum = 50, .maximum = 300, .step = 5, .decimals = 2, .style = NumberStyle::Slider },
				{ .id = "FontSize", .minimum = 80, .maximum = 320, .step = 5, .decimals = 1, .unit = "px", .style = NumberStyle::Slider },
			};

			ExpectedRow const rows[] = {
				{ .id = "UIScale", .kind = SettingKind::Number, .section = "SC4RenderServices", .key = "UIScale", .defaultValue = "1.00", .whenMissing = "1.00" },
				{ .id = "FontSize", .kind = SettingKind::Number, .section = "SC4RenderServices", .key = "FontSize", .defaultValue = "13.0", .whenMissing = "13.0" },
				{ .id = "Theme", .kind = SettingKind::Choice, .section = "SC4RenderServices", .key = "Theme", .defaultValue = "dark", .whenMissing = "dark" },
			};

			CheckNumbers(run, declaration, numbers);
			CheckRows(run, declaration, "SC4RenderServices.ini", rows);

			run.BeginCase("Entry: SC4RenderServices Theme");
			DeclaredSetting const* const row = FindSetting(declaration, "Theme");
			if (CHECK(run, row != nullptr))
			{
				CHECK_EQUAL(run, JoinItems(row->items), "dark|Dark\nlight|Light\nclassic|Classic");
				CHECK_EQUAL(run, row->choiceStyle, ChoiceStyle::Dropdown);
				CHECK_EQUAL(run, row->effect, SettingEffect::NextStart);

				// A theme the row does not list is offered as Other
				CHECK_EQUAL(run, ReadSettingValue(*row, { true, "dracula" }, {}).state, ValueState::NotListed);
			}
		}

		/** SC4 Options API's own entry (6.4). */
		void TestOptionsApiEntry(TestRun& run)
		{
			run.BeginCase("Entry: SC4 Options API");
			Parsed const parsed = ParseEntry(run, OPTIONS_API_DECLARATION, "SC4OptionsAPI.dll");
			Declaration const& declaration = parsed.declaration;
			CHECK_EQUAL(run, declaration.name, "SC4 Options API");
			CHECK_EQUAL(run, JoinIds(declaration), "LoggingHeading,LogLevel");

			ExpectedRow const rows[] = {
				{ .id = "LogLevel", .kind = SettingKind::Choice, .section = "Logging", .key = "LogLevel", .defaultValue = "info", .whenMissing = "info" },
			};

			CheckRows(run, declaration, "SC4OptionsAPI.ini", rows);

			run.BeginCase("Entry: SC4 Options API LogLevel");
			DeclaredSetting const* const row = FindSetting(declaration, "LogLevel");
			if (CHECK(run, row != nullptr))
			{
				CHECK_EQUAL(run, JoinItems(row->items), "debug|Everything (for bug reports)\ninfo|Normal\nwarn|Warnings\nerror|Errors\noff|Off");
				CHECK_EQUAL(run, row->choiceStyle, ChoiceStyle::Dropdown);
				CHECK_EQUAL(run, row->effect, SettingEffect::Now);
				CHECK_EQUAL(run, row->match, NameMatch::IgnoringCase);
				CHECK_EQUAL(run, row->comments, CommentsAfterValues::Drop);
			}
		}
	}

	//// Public API

	void RunDeclarationsTests(TestRun& run)
	{
		TestNotUsed(run);
		TestUsedEdges(run);
		TestLeftOut(run);
		TestKept(run);
		TestCorrected(run);
		TestIgnored(run);
		TestNewerPlugin(run);
		TestRepeatedFields(run);
		TestHeaderDefaults(run);
		TestFileDefaults(run);
		TestNumberDefaults(run);
		TestSpelledValues(run);
		TestRowFields(run);
		TestDllMatch(run);
		TestKnownBuild(run);
		TestFileVersion(run);
		TestDescribeProblem(run);
		TestAutoSaveEntry(run);
		TestDepartmentEntry(run);
		TestScd3d11Entry(run);
		TestRenderServicesEntry(run);
		TestOptionsApiEntry(run);
	}
}
