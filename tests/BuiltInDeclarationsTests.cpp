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

#include "BuiltInDeclarations.h"
#include "Declarations.h"
#include "IniDocument.h"
#include "Logger.h"
#include "SettingValues.h"
#include "TestHarness.h"

#include <stddef.h>
#include <stdint.h>

#include <string>
#include <string_view>
#include <vector>

/*
 * The entries SC4 Options API carries (src/BuiltInDeclarations.h, docs/mod-options.md 4.7 and
 * 6.4): every entry and our own parse as a mod's own file would, with no problem above
 * Ignored; the registry finds each by its DLL's file name or OriginalFilename, ignoring case,
 * and nothing else; and each says what 4.7 and 6.4 give it: its header, every checkbox's
 * words, every number's range, every choice's and flag set's items, Department of
 * Efficiency's 35 settings under its own window's labels with its headings and notes word for
 * word, and how each row reads its mod's own spellings out of a file.
 * tests/DeclarationsTests.cpp reads the same entries row by row against 6.4's tables.
 *
 * A hexadecimal escape runs on through any hexadecimal digit after it, so a literal is split
 * where a letter a to f or a digit follows one ("\xC2\xA7" " a month").
 */
namespace optionsapi
{
	//// Types

	namespace
	{
		/** What ParseDeclaration gave for one entry. */
		struct ParsedEntry
		{
			bool isUsed = false;
			Declaration declaration;
			std::vector<DeclarationProblem> problems;
		};

		/** An entry of the compatibility set as 4.7 and 6.4 give its header. */
		struct ExpectedEntry
		{
			std::string_view dll;
			std::string_view name;

			// Every row's ID in display order, joined by ','
			std::string_view ids;

			// The file of every storing row for the DLL under its own name, and whether a
			// renamed DLL's rows follow its new name (the mod reads the ini named after its
			// DLL) rather than keep this one (the mod hard-codes it)
			std::string_view file;
			bool isFileNamedAfterDll = false;
			size_t storingCount = 0;

			// The range as "a.b.c.d", both empty without one; a version inside it, and one
			// below and one above it
			std::string_view minimumVersion;
			std::string_view maximumVersion;
			std::string_view knownVersion;
			std::string_view olderVersion;
			std::string_view newerVersion;

			// The build hashes joined by ',', empty without any
			std::string_view dllSha256;

			bool isFileRequired = false;
			CreateFileRule createFile = CreateFileRule::Declaration;
			std::string_view neededBy;
		};

		/** A checkbox of an entry: where it lives, its words and its values (2.3). */
		struct ExpectedCheckbox
		{
			std::string_view dll;
			std::string_view id;
			std::string_view section;
			std::string_view label;
			std::string_view onWord;
			std::string_view offWord;

			// The further words read, joined by ','
			std::string_view readOnWords;
			std::string_view readOffWords;
			std::string_view defaultValue;
			std::string_view whenMissing;
			NameMatch match = NameMatch::IgnoringCase;
			CommentsAfterValues comments = CommentsAfterValues::Drop;
			bool isHidden = false;
			bool isRequired = false;

			// The launch switches, joined by ','
			std::string_view launchSwitches;
		};

		/** A number of an entry: its range, step and places scaled as the row holds them. */
		struct ExpectedNumber
		{
			std::string_view dll;
			std::string_view id;
			std::string_view label;
			std::string_view unit;
			int64_t minimum = 0;
			int64_t maximum = 0;
			int64_t step = 1;
			uint32_t decimals = 0;
			std::string_view defaultValue;
			NumberStyle style = NumberStyle::Automatic;

			// The named values as "value|label" lines joined by '\n'
			std::string_view items;
		};

		/** A choice or a set of flags of an entry, with its items as "value|label" lines. */
		struct ExpectedItems
		{
			std::string_view dll;
			std::string_view id;
			SettingKind kind = SettingKind::Choice;
			std::string_view label;
			std::string_view items;
			std::string_view defaultValue;
			std::string_view whenMissing;
			ChoiceStyle style = ChoiceStyle::Automatic;
		};

		/** A heading or note of an entry, its text word for word. */
		struct ExpectedText
		{
			std::string_view dll;
			std::string_view id;
			SettingKind kind = SettingKind::Note;
			std::string_view label;
		};

		/** A setting of Department of Efficiency and its label, word for word. */
		struct ExpectedLabel
		{
			std::string_view id;
			std::string_view label;
		};

		/** A row's description, word for word, where it tells the player something the rest does not. */
		struct ExpectedDescription
		{
			std::string_view dll;
			std::string_view id;
			std::string_view description;
		};

		/**
		 * A whole file as a mod ships or a player edits it, and what one row of an entry reads
		 * there: the section, the key's case and the comment rule all apply, as the page reads
		 * the file.
		 */
		struct ReadCase
		{
			char const* name = "";
			std::string_view dll;
			std::string_view id;
			std::string_view file;
			ValueState state = ValueState::Readable;
			std::string_view shownValue;
		};

		/** A DLL's file name and OriginalFilename, and the entry they find by its Dll. */
		struct FindCase
		{
			char const* name = "";
			std::string_view dllFileName;
			std::string_view originalFilename;

			// The found entry's Dll, empty when none is found
			std::string_view foundDll;
		};
	}

	//// Constants

	namespace
	{
		// The compatibility set as 6.4 lists it, SC4AutoSave as 4.7 writes it out
		constexpr ExpectedEntry EXPECTED_ENTRIES[] = {
			{
				.dll = "SC4AutoSave.dll",
				.name = "SC4AutoSave",
				.ids = "IntervalInMinutes,FastSave,IgnoreTimePaused,LogSaveEvents",
				.file = "SC4AutoSave.ini",
				.storingCount = 4,
				.minimumVersion = "1.2.0.0",
				.maximumVersion = "1.2.65535.65535",
				.knownVersion = "1.2.0.0",
				.olderVersion = "1.1.65535.65535",
				.newerVersion = "1.3.0.0",
				.isFileRequired = true,
			},
			{
				.dll = "SC4QueryUIHooks.dll",
				.name = "SC4QueryUIHooks",
				.ids = "EnableOccupantQuerySounds,LogBuildingPluginPath",
				.file = "SC4QueryUIHooks.ini",
				.storingCount = 2,
				.minimumVersion = "2.7.0.0",
				.maximumVersion = "2.7.65535.65535",
				.knownVersion = "2.7.1.0",
				.olderVersion = "2.6.9.0",
				.newerVersion = "2.8.0.0",
			},
			{
				.dll = "SCD3D11.dll",
				.name = "SCD3D11",
				.ids = "Renderer,LiveShadows,VSync,MaxFPS",
				.file = "SCD3D11.ini",
				.isFileNamedAfterDll = true,
				.storingCount = 3,
				.minimumVersion = "0.5.0.0",
				.maximumVersion = "0.5.65535.65535",
				.knownVersion = "0.5.2.0",
				.olderVersion = "0.4.0.0",
				.newerVersion = "0.6.0.0",
			},
			{
				.dll = "SC4RenderServices.dll",
				.name = "SC4RenderServices",
				.ids = "UIScale,FontSize,Theme",
				.file = "SC4RenderServices.ini",
				.storingCount = 3,
				.minimumVersion = "0.9.1.0",
				.maximumVersion = "0.9.65535.65535",
				.knownVersion = "0.9.2.0",
				.olderVersion = "0.9.0.0",
				.newerVersion = "1.0.0.0",
				.neededBy = "Plop and Paint and Terrain Extensions use its services.",
			},
			{
				.dll = "DepartmentEfficiency.dll",
				.name = "Department of Efficiency",
				.ids =
					"About,AutomaticNeeds,EducationHeading,FinanceMode,Education,Health,EducationReserve,HealthReserve,"
					"UtilityHeading,UtilityWatch,UtilityMode,UnifiedAuto,PlanPower,PlanWater,AutoPower,PowerReserve,PowerAging,AutoWater,WaterReserve,WaterPipes,"
					"AutoGarbage,GarbageReserve,LandfillAdvice,LandfillThreshold,AutoDeals,Arbitrage,TradePower,TradeWater,TradeGarbage,"
					"DemolitionHeading,DemolitionMode,DemolishDestroyed,DestroyedDays,Ruins,DemolishAbandoned,AbandonedDays,AbandonedZones,AbandonedReasons,BudgetLimit,Budget",
				.file = "DepartmentEfficiency.ini",
				.storingCount = 35,
				.dllSha256 = "aa77ed355c54f92ebf6b84170ea93bc2249a72f4be48e3f635806fb8e54bf693,1b7a1b86c648f5b85e4ab7074af44435c8605e46f58743a9ac25aa6af06ce25d",
				.isFileRequired = true,
				.createFile = CreateFileRule::PacnewOnly,
			},
		};

		// The release DLL Department of Efficiency's entry knows, in upper case, and another
		// build. Hashes compare without case, as the registry hashes into lower case.
		constexpr std::string_view DEPARTMENT_HASH_UPPER = "AA77ED355C54F92EBF6B84170EA93BC2249A72F4BE48E3F635806FB8E54BF693";
		constexpr std::string_view OTHER_HASH = "0000000000000000000000000000000000000000000000000000000000000001";

		/*
		 * Every checkbox outside Department of Efficiency, whose 21 are in DeclarationsTests'
		 * table and checked for their words below. SC4AutoSave's boost reader takes only
		 * true, false, 1 and 0 with case; IniReader, behind Query UI Hooks, takes 1, 0 and
		 * true, on, enabled and their opposites in any case; SCD3D11 writes on and off and
		 * reads the rest after lower-casing, cutting comments.
		 */
		constexpr ExpectedCheckbox EXPECTED_CHECKBOXES[] = {
			{ .dll = "SC4AutoSave.dll", .id = "FastSave", .section = "AutoSave", .label = "Fast save", .onWord = "true", .offWord = "false", .readOnWords = "1", .readOffWords = "0", .defaultValue = "true", .whenMissing = "true", .match = NameMatch::WithCase, .isRequired = true },
			{ .dll = "SC4AutoSave.dll", .id = "IgnoreTimePaused", .section = "AutoSave", .label = "Leave out paused time", .onWord = "true", .offWord = "false", .readOnWords = "1", .readOffWords = "0", .defaultValue = "true", .whenMissing = "true", .match = NameMatch::WithCase, .isRequired = true },
			{ .dll = "SC4AutoSave.dll", .id = "LogSaveEvents", .section = "AutoSave", .label = "Log save events", .onWord = "true", .offWord = "false", .readOnWords = "1", .readOffWords = "0", .defaultValue = "true", .whenMissing = "true", .match = NameMatch::WithCase, .isHidden = true, .isRequired = true },
			{ .dll = "SC4QueryUIHooks.dll", .id = "EnableOccupantQuerySounds", .section = "QueryUIHooks", .label = "Play query sounds", .onWord = "true", .offWord = "false", .readOnWords = "on,enabled,1", .readOffWords = "off,disabled,0", .defaultValue = "true", .whenMissing = "true", .isRequired = true },
			{ .dll = "SC4QueryUIHooks.dll", .id = "LogBuildingPluginPath", .section = "QueryUIHooks", .label = "Log building plugin paths", .onWord = "true", .offWord = "false", .readOnWords = "on,enabled,1", .readOffWords = "off,disabled,0", .defaultValue = "false", .whenMissing = "false", .isHidden = true },
			{ .dll = "SCD3D11.dll", .id = "LiveShadows", .section = "SCD3D11", .label = "Live shadows", .onWord = "on", .offWord = "off", .readOnWords = "true,enabled,1", .readOffWords = "false,disabled,0", .defaultValue = "off", .whenMissing = "off", .comments = CommentsAfterValues::Keep, .launchSwitches = "LiveShadows" },
			{ .dll = "SCD3D11.dll", .id = "VSync", .section = "SCD3D11", .label = "Wait for the screen's refresh (VSync)", .onWord = "on", .offWord = "off", .readOnWords = "true,enabled,1", .readOffWords = "false,disabled,0", .defaultValue = "on", .whenMissing = "on", .comments = CommentsAfterValues::Keep, .launchSwitches = "VSync" },
		};

		// Every number of every entry, in the parsers' own ranges (4.7, 6.4)
		constexpr ExpectedNumber EXPECTED_NUMBERS[] = {
			{ .dll = "SC4AutoSave.dll", .id = "IntervalInMinutes", .label = "Save every", .unit = "minutes", .minimum = 1, .maximum = 120, .defaultValue = "15", .style = NumberStyle::Slider },
			{ .dll = "SCD3D11.dll", .id = "MaxFPS", .label = "Frame rate limit", .minimum = 10, .maximum = 1000, .defaultValue = "screen", .style = NumberStyle::Field, .items = "screen|Twice the display's refresh rate (VSync off only)\noff|No limit" },
			{ .dll = "SC4RenderServices.dll", .id = "UIScale", .label = "Panel scale", .minimum = 50, .maximum = 300, .step = 5, .decimals = 2, .defaultValue = "1.00", .style = NumberStyle::Slider },
			{ .dll = "SC4RenderServices.dll", .id = "FontSize", .label = "Font size", .unit = "px", .minimum = 80, .maximum = 320, .step = 5, .decimals = 1, .defaultValue = "13.0", .style = NumberStyle::Slider },
			{ .dll = "DepartmentEfficiency.dll", .id = "EducationReserve", .label = "Education safety margin", .unit = "%", .minimum = 0, .maximum = 50, .defaultValue = "5" },
			{ .dll = "DepartmentEfficiency.dll", .id = "HealthReserve", .label = "Health safety margin", .unit = "%", .minimum = 0, .maximum = 50, .defaultValue = "5" },
			{ .dll = "DepartmentEfficiency.dll", .id = "PowerReserve", .label = "Power reserve", .unit = "%", .minimum = 10, .maximum = 50, .defaultValue = "20" },
			{ .dll = "DepartmentEfficiency.dll", .id = "WaterReserve", .label = "Water reserve", .unit = "%", .minimum = 10, .maximum = 50, .defaultValue = "10" },
			{ .dll = "DepartmentEfficiency.dll", .id = "GarbageReserve", .label = "Sanitation reserve", .unit = "%", .minimum = 2, .maximum = 20, .defaultValue = "2" },
			{ .dll = "DepartmentEfficiency.dll", .id = "LandfillThreshold", .label = "Landfill savings alert threshold", .unit = "%", .minimum = 20, .maximum = 50, .defaultValue = "25" },
			{ .dll = "DepartmentEfficiency.dll", .id = "DestroyedDays", .label = "Wait", .unit = "days", .minimum = 1, .maximum = 3650, .defaultValue = "30", .style = NumberStyle::Field },
			{ .dll = "DepartmentEfficiency.dll", .id = "AbandonedDays", .label = "Wait", .unit = "days", .minimum = 1, .maximum = 7300, .defaultValue = "365", .style = NumberStyle::Field },
			{ .dll = "DepartmentEfficiency.dll", .id = "Budget", .label = "Monthly budget", .unit = "\xC2\xA7" " a month", .minimum = 0, .maximum = 2000000000, .step = 1000, .defaultValue = "1000", .style = NumberStyle::Field },
		};

		// Every choice and set of flags of the compatibility set. DoE's three modes share
		// their items: Off, then Shadow and Auto under the names its own window gave them.
		constexpr ExpectedItems EXPECTED_ITEMS[] = {
			{ .dll = "SC4RenderServices.dll", .id = "Theme", .label = "Theme", .items = "dark|Dark\nlight|Light\nclassic|Classic\nforestgreen|Forest green\namethyst|Amethyst\nsapphire|Sapphire\namberyellow|Amber yellow\ndracula|Dracula\ncatppuccinmocha|Catppuccin Mocha\ngruvboxhard|Gruvbox hard\ncrimsonvesuvius|Crimson Vesuvius\nrosequartz|Rose quartz\ncyberpunk|Cyberpunk\npaperandink|Paper and ink", .defaultValue = "dark", .whenMissing = "dark", .style = ChoiceStyle::Dropdown },
			{ .dll = "DepartmentEfficiency.dll", .id = "FinanceMode", .label = "Mode", .items = "Off|Off\nShadow|Log only\nAuto|On", .defaultValue = "Auto", .whenMissing = "Off", .style = ChoiceStyle::RadioButtons },
			{ .dll = "DepartmentEfficiency.dll", .id = "UtilityMode", .label = "Mode", .items = "Off|Off\nShadow|Log only\nAuto|On", .defaultValue = "Auto", .whenMissing = "Off", .style = ChoiceStyle::RadioButtons },
			{ .dll = "DepartmentEfficiency.dll", .id = "DemolitionMode", .label = "Mode", .items = "Off|Off\nShadow|Log only\nAuto|On", .defaultValue = "Off", .whenMissing = "Off", .style = ChoiceStyle::RadioButtons },
			{ .dll = "DepartmentEfficiency.dll", .id = "AbandonedZones", .kind = SettingKind::Flags, .label = "Zones", .items = "Residential|Residential\nCommercial|Commercial\nIndustrial|Industrial\nAgriculture|Farm fields", .defaultValue = "Residential,Commercial,Industrial", .whenMissing = "Residential,Commercial,Industrial" },
			{ .dll = "DepartmentEfficiency.dll", .id = "AbandonedReasons", .kind = SettingKind::Flags, .label = "Abandoned because of", .items = "LowDesirability|Low desirability\nCommuteTime|Long commutes\nLowDemand|Low demand\nNoPower|No power\nNoWater|No water\nUnknown|\nKickOut|", .defaultValue = "LowDesirability,CommuteTime,LowDemand", .whenMissing = "LowDesirability,CommuteTime,LowDemand" },
		};

		// The headings and notes, word for word as 6.4 gives them
		constexpr ExpectedText EXPECTED_TEXTS[] = {
			{ .dll = "SCD3D11.dll", .id = "Renderer", .label = "VSync and the frame rate limit apply when DirectX 11 (SCD3D11) draws. Graphic Options chooses the renderer." },
			{ .dll = "DepartmentEfficiency.dll", .id = "About", .label = "Department of Efficiency's own options window no longer opens from Play Options, which SC4 Options API replaced in 0.2.0, so its settings are here. Repealing its ordinance still switches the whole Department off." },
			{ .dll = "DepartmentEfficiency.dll", .id = "AutomaticNeeds", .label = "Automatic power, water and sanitation need Watch power, water and sanitation, Mode On and Allow automatic management, which its own Department active switch set together." },
			{ .dll = "DepartmentEfficiency.dll", .id = "EducationHeading", .kind = SettingKind::Heading, .label = "Education and health" },
			{ .dll = "DepartmentEfficiency.dll", .id = "UtilityHeading", .kind = SettingKind::Heading, .label = "Power, water and sanitation" },
			{ .dll = "DepartmentEfficiency.dll", .id = "DemolitionHeading", .kind = SettingKind::Heading, .label = "Lot demolition" },
		};

		/*
		 * Department of Efficiency's 35 settings in the page's order, each under the words of
		 * DoE 1.0.3's own window, read from the English texts of its release
		 * DepartmentEfficiency.dat, so a player finds each setting under the name DoE gave it.
		 * Rows that window had no label for keep the entry's own: the three modes, Zones, and
		 * the five 6.4 names. Its two "Safety margin" rows lead with the family they belong to.
		 */
		/*
		 * The descriptions step 7 wrote from the released mods (docs/mod-options.md 6.4): the
		 * shadow warning, seen to hold in game with scvk drawing, the scale that covers the text
		 * too, and the query sound's reach as Query UI Hooks' README gives it.
		 */
		constexpr ExpectedDescription EXPECTED_DESCRIPTIONS[] = {
			{ "SCD3D11.dll", "LiveShadows", "With this on, SCD3D11 takes over the game's shadows at every start, even when another renderer draws, and the game's own shadows then go missing. Turn it on only with DirectX 11 chosen in Graphic Options." },
			{ "SC4RenderServices.dll", "UIScale", "Scales the panels and their text. The font size below is multiplied by it." },
			{ "SC4QueryUIHooks.dll", "EnableOccupantQuerySounds", "Plays an item's sound when you click it to open its query window or copy its lot." },
		};

		constexpr ExpectedLabel DEPARTMENT_LABELS[] = {
			{ "FinanceMode", "Mode" },
			{ "Education", "Manage education" },
			{ "Health", "Manage health" },
			{ "EducationReserve", "Education safety margin" },
			{ "HealthReserve", "Health safety margin" },
			{ "UtilityWatch", "Watch power, water and sanitation" },
			{ "UtilityMode", "Mode" },
			{ "UnifiedAuto", "Allow automatic management" },
			{ "PlanPower", "Plan power" },
			{ "PlanWater", "Plan water" },
			{ "AutoPower", "Manage power" },
			{ "PowerReserve", "Power reserve" },
			{ "PowerAging", "Consider power plant aging" },
			{ "AutoWater", "Manage water" },
			{ "WaterReserve", "Water reserve" },
			{ "WaterPipes", "Protect water pipes" },
			{ "AutoGarbage", "Manage sanitation" },
			{ "GarbageReserve", "Sanitation reserve" },
			{ "LandfillAdvice", "Warn me when checking landfill size can help me save" },
			{ "LandfillThreshold", "Landfill savings alert threshold" },
			{ "AutoDeals", "Manage neighbor deals" },
			{ "Arbitrage", "Buy from one city to sell to another" },
			{ "TradePower", "Manage Electricity Deals" },
			{ "TradeWater", "Manage Water Deals" },
			{ "TradeGarbage", "Manage Garbage Deals" },
			{ "DemolitionMode", "Mode" },
			{ "DemolishDestroyed", "Demolish destroyed buildings" },
			{ "DestroyedDays", "Wait" },
			{ "Ruins", "Demolish destroyed municipal and historic buildings" },
			{ "DemolishAbandoned", "Demolish abandoned buildings" },
			{ "AbandonedDays", "Wait" },
			{ "AbandonedZones", "Zones" },
			{ "AbandonedReasons", "Abandoned because of" },
			{ "BudgetLimit", "Limit the monthly demolition budget" },
			{ "Budget", "Monthly budget" },
		};

		// What each of Department of Efficiency's sections says about when it is read again
		constexpr std::string_view FINANCE_EFFECT_NOTE = "Department of Efficiency reads this at the start of the next game month, and when a city loads.";
		constexpr std::string_view UTILITY_EFFECT_NOTE = "Department of Efficiency reads this on the next game day (the next month while Watch power, water and sanitation is off), and when a city loads.";
		constexpr std::string_view DEMOLITION_EFFECT_NOTE = "Department of Efficiency reads this within ten game days, and when a city loads.";

		/*
		 * Each mod's own spellings as its reader takes them, read out of a whole file by the
		 * row's rules. A value the mod's reader rejects reads as Unreadable and shows the
		 * row's WhenMissing, which is what the mod then runs on.
		 */
		constexpr ReadCase READ_CASES[] = {
			// boost: true, false, 1 and 0, names and words with case
			{ "SC4AutoSave: 1", "SC4AutoSave.dll", "FastSave", "[AutoSave]\nIntervalInMinutes=15\nFastSave=1\n", ValueState::Readable, "true" },
			{ "SC4AutoSave: 0", "SC4AutoSave.dll", "FastSave", "[AutoSave]\nFastSave=0\n", ValueState::Readable, "false" },
			{ "SC4AutoSave: True is not boost's", "SC4AutoSave.dll", "FastSave", "[AutoSave]\nFastSave=True\n", ValueState::Unreadable, "true" },
			{ "SC4AutoSave: a key in another case is missing", "SC4AutoSave.dll", "FastSave", "[AutoSave]\nfastsave=false\n", ValueState::Missing, "true" },
			{ "SC4AutoSave: a section in another case is missing", "SC4AutoSave.dll", "FastSave", "[autosave]\nFastSave=false\n", ValueState::Missing, "true" },
			{ "SC4AutoSave: a comment is part of the value", "SC4AutoSave.dll", "FastSave", "[AutoSave]\nFastSave=false ; quicker\n", ValueState::Unreadable, "true" },
			{ "SC4AutoSave: the interval", "SC4AutoSave.dll", "IntervalInMinutes", "[AutoSave]\nIntervalInMinutes=30\n", ValueState::Readable, "30" },
			{ "SC4AutoSave: an interval past the range", "SC4AutoSave.dll", "IntervalInMinutes", "[AutoSave]\nIntervalInMinutes=240\n", ValueState::BeyondRange, "240" },

			// IniReader: 1, 0, true, on, enabled and their opposites in any case, names in
			// any case, a comment part of the value
			{ "SC4QueryUIHooks: ON", "SC4QueryUIHooks.dll", "EnableOccupantQuerySounds", "[QueryUIHooks]\nEnableOccupantQuerySounds=ON\n", ValueState::Readable, "true" },
			{ "SC4QueryUIHooks: Enabled", "SC4QueryUIHooks.dll", "EnableOccupantQuerySounds", "[QueryUIHooks]\nEnableOccupantQuerySounds=Enabled\n", ValueState::Readable, "true" },
			{ "SC4QueryUIHooks: Disabled", "SC4QueryUIHooks.dll", "EnableOccupantQuerySounds", "[QueryUIHooks]\nEnableOccupantQuerySounds=Disabled\n", ValueState::Readable, "false" },
			{ "SC4QueryUIHooks: 0", "SC4QueryUIHooks.dll", "EnableOccupantQuerySounds", "[QueryUIHooks]\nEnableOccupantQuerySounds=0\n", ValueState::Readable, "false" },
			{ "SC4QueryUIHooks: FALSE", "SC4QueryUIHooks.dll", "EnableOccupantQuerySounds", "[QueryUIHooks]\nEnableOccupantQuerySounds=FALSE\n", ValueState::Readable, "false" },
			{ "SC4QueryUIHooks: names in any case", "SC4QueryUIHooks.dll", "EnableOccupantQuerySounds", "[queryuihooks]\nenableoccupantquerysounds=off\n", ValueState::Readable, "false" },
			{ "SC4QueryUIHooks: yes is not IniReader's", "SC4QueryUIHooks.dll", "EnableOccupantQuerySounds", "[QueryUIHooks]\nEnableOccupantQuerySounds=yes\n", ValueState::Unreadable, "true" },
			{ "SC4QueryUIHooks: a comment is part of the value", "SC4QueryUIHooks.dll", "EnableOccupantQuerySounds", "[QueryUIHooks]\nEnableOccupantQuerySounds=false ; quiet\n", ValueState::Unreadable, "true" },
			{ "SC4QueryUIHooks: the shipped file", "SC4QueryUIHooks.dll", "EnableOccupantQuerySounds", "; Lines starting with semicolons are comments.\n[Admin]\nEnabled=true\n[QueryUIHooks]\nEnableOccupantQuerySounds=true\nLogBuildingPluginPath=false", ValueState::Readable, "true" },
			{ "SC4QueryUIHooks: missing", "SC4QueryUIHooks.dll", "EnableOccupantQuerySounds", "[QueryUIHooks]\nLogBuildingPluginPath=false\n", ValueState::Missing, "true" },
			{ "SC4QueryUIHooks: the hidden key", "SC4QueryUIHooks.dll", "LogBuildingPluginPath", "[QueryUIHooks]\nLogBuildingPluginPath=1\n", ValueState::Readable, "true" },

			// SCD3D11: lower-cased, cut at ';' and '#'
			{ "SCD3D11: TRUE", "SCD3D11.dll", "VSync", "[SCD3D11]\nVSync=TRUE\n", ValueState::Readable, "on" },
			{ "SCD3D11: a comment cut", "SCD3D11.dll", "VSync", "[SCD3D11]\nVSync=off ; tearing\n", ValueState::Readable, "off" },
			{ "SCD3D11: names in any case", "SCD3D11.dll", "LiveShadows", "[scd3d11]\nliveshadows=Enabled\n", ValueState::Readable, "on" },
			{ "SCD3D11: a named frame rate", "SCD3D11.dll", "MaxFPS", "[SCD3D11]\nMaxFPS=SCREEN\n", ValueState::Readable, "screen" },
			{ "SCD3D11: a frame rate", "SCD3D11.dll", "MaxFPS", "[SCD3D11]\nMaxFPS=144 # monitor\n", ValueState::Readable, "144" },
			{ "SCD3D11: a frame rate below the range", "SCD3D11.dll", "MaxFPS", "[SCD3D11]\nMaxFPS=5\n", ValueState::BeyondRange, "5" },

			// mINI: names in any case, a comment part of the value
			{ "SC4RenderServices: a scale", "SC4RenderServices.dll", "UIScale", "[SC4RenderServices]\nUIScale=1.5\n", ValueState::Readable, "1.50" },
			{ "SC4RenderServices: a scale finer than the row", "SC4RenderServices.dll", "UIScale", "[SC4RenderServices]\nUIScale=1.125\n", ValueState::MorePrecise, "1.125" },
			{ "SC4RenderServices: a whole font size", "SC4RenderServices.dll", "FontSize", "[sc4renderservices]\nfontsize=14\n", ValueState::Readable, "14.0" },
			{ "SC4RenderServices: a theme of 0.9.1's eleven", "SC4RenderServices.dll", "Theme", "[SC4RenderServices]\nTheme=dracula\n", ValueState::Readable, "dracula" },
			{ "SC4RenderServices: a theme the row does not list", "SC4RenderServices.dll", "Theme", "[SC4RenderServices]\nTheme=solarized\n", ValueState::NotListed, "solarized" },
			{ "SC4RenderServices: a theme in another case", "SC4RenderServices.dll", "Theme", "[SC4RenderServices]\nTheme=Light\n", ValueState::Readable, "light" },

			// Department of Efficiency: case and comments kept in two sections, ignored and
			// cut in [LotDemolition]; the reserves fall back to ReservePercent
			{ "Department of Efficiency: Auto", "DepartmentEfficiency.dll", "FinanceMode", "[AutoFinance]\nMode=Auto\n", ValueState::Readable, "Auto" },
			{ "Department of Efficiency: auto is not listed with case", "DepartmentEfficiency.dll", "FinanceMode", "[AutoFinance]\nMode=auto\n", ValueState::NotListed, "auto" },
			{ "Department of Efficiency: True is not its word", "DepartmentEfficiency.dll", "Education", "[AutoFinance]\nEducation=True\n", ValueState::Unreadable, "true" },
			{ "Department of Efficiency: a missing mode is off", "DepartmentEfficiency.dll", "UtilityMode", "[UtilityResearch]\nEnabled=true\n", ValueState::Missing, "Off" },
			{ "Department of Efficiency: the shared reserve", "DepartmentEfficiency.dll", "EducationReserve", "[AutoFinance]\nReservePercent=12\n", ValueState::Missing, "12" },
			{ "Department of Efficiency: its own reserve first", "DepartmentEfficiency.dll", "HealthReserve", "[AutoFinance]\nReservePercent=12\nHealthReservePercent=8\n", ValueState::Readable, "8" },
			{ "Department of Efficiency: demolition in any case, a comment cut", "DepartmentEfficiency.dll", "DemolitionMode", "[lotdemolition]\nmode=AUTO ; on\n", ValueState::Readable, "Auto" },
			{ "Department of Efficiency: reasons as a set", "DepartmentEfficiency.dll", "AbandonedReasons", "[LotDemolition]\nAbandonedReasons=kickout, lowdemand\n", ValueState::Readable, "LowDemand,KickOut" },
			{ "Department of Efficiency: a zone it does not know", "DepartmentEfficiency.dll", "AbandonedZones", "[LotDemolition]\nAbandonedZones=Residential,Parks\n", ValueState::UnknownFlag, "Residential,Parks" },
			{ "Department of Efficiency: a budget", "DepartmentEfficiency.dll", "Budget", "[LotDemolition]\nMonthlyBudget=1500\n", ValueState::Readable, "1500" },
		};

		// How the registry finds an entry for a DLL (2.1): OriginalFilename, else the file name
		constexpr FindCase FIND_CASES[] = {
			{ "By file name", "SC4AutoSave.dll", "", "SC4AutoSave.dll" },
			{ "By file name in another case", "sc4autosave.DLL", "", "SC4AutoSave.dll" },
			{ "By file name in upper case", "DEPARTMENTEFFICIENCY.DLL", "", "DepartmentEfficiency.dll" },
			{ "Renamed, by OriginalFilename", "zz_SCD3D11.dll", "SCD3D11.dll", "SCD3D11.dll" },
			{ "Renamed, by OriginalFilename in another case", "Renamed.dll", "sc4queryuihooks.dll", "SC4QueryUIHooks.dll" },
			{ "By OriginalFilename alone", "", "SC4RenderServices.dll", "SC4RenderServices.dll" },
			{ "OriginalFilename and file name the same", "SC4QueryUIHooks.dll", "SC4QueryUIHooks.dll", "SC4QueryUIHooks.dll" },
			{ "An entry's file name, but another OriginalFilename", "SC4AutoSave.dll", "Other.dll", "" },
			{ "Another DLL", "Other.dll", "", "" },
			{ "A DLL other mods need, with no entry", "NAM.dll", "", "" },
			{ "A renderer with no entry", "scvk.dll", "", "" },
			{ "SC4 Options API itself", "SC4OptionsAPI.dll", "", "" },
			{ "SC4 Options API renamed", "zz_SC4OptionsAPI.dll", "SC4OptionsAPI.dll", "" },
			{ "Without .dll", "SC4AutoSave", "", "" },
			{ "A path", "C:\\Plugins\\SC4AutoSave.dll", "", "" },
			{ "A space after the name", "SC4AutoSave.dll ", "", "" },
			{ "No names", "", "", "" },
		};
	}

	//// Private Functions

	namespace
	{
		/** A built-in entry's source, for a DLL of these names, read by a level 1 plugin. */
		DeclarationSource MakeBuiltInSource(std::string_view dllFileName, std::string_view originalFilename)
		{
			DeclarationSource source;
			source.dllFileName = std::string(dllFileName);
			source.originalFilename = std::string(originalFilename);
			source.isBuiltIn = true;
			return source;
		}

		/** Reads an entry as the registry reads it. */
		ParsedEntry ParseEntry(std::string_view text, DeclarationSource const& source)
		{
			ParsedEntry parsed;
			parsed.isUsed = ParseDeclaration(text, source, parsed.declaration, parsed.problems);
			return parsed;
		}

		/**
		 * The problems heavier than Ignored as the log describes them, one a line, so a check
		 * that expects none shows them all.
		 */
		std::string DescribeProblemsAboveIgnored(std::vector<DeclarationProblem> const& problems)
		{
			std::string described;
			for (DeclarationProblem const& problem : problems)
			{
				if (problem.weight == ProblemWeight::Ignored)
				{
					continue;
				}

				described.append(DescribeProblem(problem));
				described.push_back('\n');
			}

			return described;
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

		/** Whether a row stores a value, unlike a heading or a note. */
		bool IsStoringRow(DeclaredSetting const& setting)
		{
			return setting.kind != SettingKind::Heading && setting.kind != SettingKind::Note;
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

		/** A version as "a.b.c.d", for a check to show. */
		std::string ShowVersion(FileVersion const& version)
		{
			return std::to_string(version.parts[0]) + "." + std::to_string(version.parts[1]) + "." + std::to_string(version.parts[2]) + "." + std::to_string(version.parts[3]);
		}

		/**
		 * The entry for a DLL under its own name, parsed as the registry parses a built-in
		 * entry, with a check that it is found and used. An entry not found parses as an empty
		 * text, which is not used, so every check of it fails rather than none.
		 */
		ParsedEntry FindAndParseEntry(TestRun& run, std::string_view dllFileName)
		{
			std::string_view text;
			CHECK(run, FindBuiltInDeclaration(dllFileName, "", text));
			ParsedEntry parsed = ParseEntry(text, MakeBuiltInSource(dllFileName, ""));
			CHECK(run, parsed.isUsed);
			return parsed;
		}

		/** A row's value read out of a whole file by its own rules, as a page reads it. */
		ValueReading ReadFromFile(TestRun& run, DeclaredSetting const& setting, std::string_view bytes)
		{
			IniDocument document;
			IniRefusal refusal = IniRefusal::None;
			CHECK(run, document.Load(bytes, refusal));
			return ReadSettingFromDocument(setting, document).reading;
		}

		/**
		 * Every entry and our own: used, no problem above Ignored, whether read for its DLL
		 * found under its own name, renamed with its OriginalFilename, or as a file beside
		 * the DLL its author could ship. Every row is one this plugin reads, and every value
		 * it starts from is one it may store, spelled as the window would write it.
		 */
		void TestEveryEntryParses(TestRun& run)
		{
			std::vector<std::string_view> texts = ListBuiltInDeclarations();
			texts.push_back(GetOptionsApiDeclaration());
			for (std::string_view const text : texts)
			{
				// The Dll the entry names, from a first read with no DLL found, as a
				// built-in entry may be read
				ParsedEntry const named = ParseEntry(text, MakeBuiltInSource("", ""));
				std::string const dll = named.declaration.dll;
				run.BeginCase("Every entry parses: " + dll);
				CHECK(run, named.isUsed);
				CHECK(run, !dll.empty());
				CHECK_EQUAL(run, DescribeProblemsAboveIgnored(named.problems), "");

				// For the DLL found under its own name, renamed with its OriginalFilename, and
				// as a file beside it its author could ship as it is
				DeclarationSource beside;
				beside.dllFileName = dll;
				DeclarationSource const sources[] = {
					MakeBuiltInSource(dll, ""),
					MakeBuiltInSource("zz_" + dll, dll),
					beside,
				};

				for (DeclarationSource const& source : sources)
				{
					ParsedEntry const parsed = ParseEntry(text, source);
					CHECK(run, parsed.isUsed);
					CHECK_EQUAL(run, DescribeProblemsAboveIgnored(parsed.problems), "");
					CHECK_EQUAL(run, JoinIds(parsed.declaration), JoinIds(named.declaration));
					CHECK(run, !parsed.declaration.needsNewerPlugin);
					CHECK(run, IsDeclarationForDll(parsed.declaration, source.dllFileName, source.originalFilename));
				}

				// Every row known to this plugin, and every storing row's starting values
				// ones it may store, already in the spelling it writes
				CHECK(run, !named.declaration.settings.empty());
				for (DeclaredSetting const& row : named.declaration.settings)
				{
					run.BeginCase("Every entry parses: " + dll + " " + row.id);
					CHECK(run, !row.needsNewerPlugin);
					CHECK(run, !row.label.empty());
					if (!IsStoringRow(row))
					{
						continue;
					}

					CHECK(run, !row.file.empty());
					CHECK(run, !row.section.empty());
					CHECK(run, !row.key.empty());
					CHECK_EQUAL(run, CheckSettingValue(row, row.defaultValue), ValueRefusal::None);
					CHECK_EQUAL(run, CheckSettingValue(row, row.whenMissing), ValueRefusal::None);
					CHECK_EQUAL(run, SpellSettingValue(row, row.defaultValue), row.defaultValue);
					CHECK_EQUAL(run, SpellSettingValue(row, row.whenMissing), row.whenMissing);
				}
			}
		}

		/**
		 * The list: the compatibility set alone, each entry for a DLL of its own, each found
		 * by its Dll as the very text listed, so the table's names and the texts' Dll lines
		 * agree.
		 */
		void TestList(TestRun& run)
		{
			run.BeginCase("ListBuiltInDeclarations");
			std::vector<std::string_view> const texts = ListBuiltInDeclarations();
			CHECK_EQUAL(run, texts.size(), sizeof(EXPECTED_ENTRIES) / sizeof(EXPECTED_ENTRIES[0]));

			std::vector<std::string> dlls;
			for (std::string_view const text : texts)
			{
				CHECK(run, text != GetOptionsApiDeclaration());

				ParsedEntry const parsed = ParseEntry(text, MakeBuiltInSource("", ""));
				std::string const& dll = parsed.declaration.dll;
				run.BeginCase("ListBuiltInDeclarations: " + dll);
				for (std::string const& earlier : dlls)
				{
					CHECK(run, !IsSameName(earlier, dll, NameMatch::IgnoringCase));
				}

				dlls.push_back(dll);

				// The same text, not a copy: the table points at the constant
				std::string_view found;
				CHECK(run, FindBuiltInDeclaration(dll, "", found));
				CHECK(run, found.data() == text.data());
				CHECK_EQUAL(run, found.size(), text.size());
			}

			// In 6.4's order
			std::vector<std::string> expectedDlls;
			for (ExpectedEntry const& expected : EXPECTED_ENTRIES)
			{
				expectedDlls.push_back(std::string(expected.dll));
			}

			run.BeginCase("ListBuiltInDeclarations: the order");
			CHECK_EQUAL(run, JoinTexts(dlls, ","), JoinTexts(expectedDlls, ","));
		}

		/** FindBuiltInDeclaration: OriginalFilename, else the file name, ignoring ASCII case. */
		void TestFind(TestRun& run)
		{
			for (FindCase const& findCase : FIND_CASES)
			{
				run.BeginCase(std::string("FindBuiltInDeclaration: ") + findCase.name);
				std::string_view text = "unchanged";
				bool const isFound = FindBuiltInDeclaration(findCase.dllFileName, findCase.originalFilename, text);
				CHECK_EQUAL(run, isFound, !findCase.foundDll.empty());
				if (!isFound)
				{
					// Nothing found leaves the output alone
					CHECK_EQUAL(run, text, "unchanged");
					continue;
				}

				ParsedEntry const parsed = ParseEntry(text, MakeBuiltInSource(findCase.dllFileName, findCase.originalFilename));
				CHECK(run, parsed.isUsed);
				CHECK_EQUAL(run, parsed.declaration.dll, findCase.foundDll);
			}
		}

		/** Each entry's header and rows, as 4.7 and 6.4 give them. */
		void TestEntryHeaders(TestRun& run)
		{
			for (ExpectedEntry const& expected : EXPECTED_ENTRIES)
			{
				run.BeginCase(std::string("Entry header: ") + std::string(expected.dll));
				ParsedEntry const parsed = FindAndParseEntry(run, expected.dll);
				Declaration const& declaration = parsed.declaration;
				CHECK_EQUAL(run, declaration.dll, expected.dll);
				CHECK_EQUAL(run, declaration.name, expected.name);
				CHECK(run, !declaration.description.empty());
				CHECK_EQUAL(run, JoinIds(declaration), expected.ids);
				CHECK_EQUAL(run, declaration.isFileRequired, expected.isFileRequired);
				CHECK_EQUAL(run, declaration.createFile, expected.createFile);
				CHECK_EQUAL(run, declaration.neededBy, expected.neededBy);
				CHECK_EQUAL(run, JoinTexts(declaration.dllSha256, ","), expected.dllSha256);
				CHECK_EQUAL(run, declaration.revision, 1u);
				CHECK_EQUAL(run, declaration.minimumLevel, 1u);

				// A NeededBy says what FindNeededByReason says for the DLL, so the notice before
				// switching it off reads the same whichever answers
				if (!expected.neededBy.empty())
				{
					std::string reason;
					CHECK(run, FindNeededByReason(expected.dll, reason));
					CHECK_EQUAL(run, reason, expected.neededBy);
				}

				// Every storing row in the one file
				size_t storingCount = 0;
				for (DeclaredSetting const& row : declaration.settings)
				{
					if (IsStoringRow(row))
					{
						++storingCount;
						CHECK_EQUAL(run, row.file, expected.file);
					}
				}

				CHECK_EQUAL(run, storingCount, expected.storingCount);

				// A renamed DLL keeps a hard-coded file, or follows its new name when the mod
				// reads the ini named after its DLL
				std::string_view text;
				CHECK(run, FindBuiltInDeclaration("zz_Renamed.dll", expected.dll, text));
				ParsedEntry const renamedParsed = ParseEntry(text, MakeBuiltInSource("zz_Renamed.dll", expected.dll));
				for (DeclaredSetting const& row : renamedParsed.declaration.settings)
				{
					if (IsStoringRow(row))
					{
						CHECK_EQUAL(run, row.file, expected.isFileNamedAfterDll ? std::string_view("zz_Renamed.ini") : expected.file);
					}
				}

				// The range, and the builds inside and outside it
				run.BeginCase(std::string("Entry builds: ") + std::string(expected.dll));
				CHECK_EQUAL(run, declaration.hasMinimumVersion, !expected.minimumVersion.empty());
				CHECK_EQUAL(run, declaration.hasMaximumVersion, !expected.maximumVersion.empty());
				if (!expected.minimumVersion.empty())
				{
					CHECK_EQUAL(run, ShowVersion(declaration.minimumVersion), expected.minimumVersion);
					CHECK_EQUAL(run, ShowVersion(declaration.maximumVersion), expected.maximumVersion);

					FileVersion known;
					FileVersion older;
					FileVersion newer;
					CHECK(run, ParseFileVersion(expected.knownVersion, 0, known));
					CHECK(run, ParseFileVersion(expected.olderVersion, 0, older));
					CHECK(run, ParseFileVersion(expected.newerVersion, 0, newer));
					CHECK(run, IsKnownBuild(declaration, &known, ""));
					CHECK(run, IsKnownBuild(declaration, &declaration.minimumVersion, ""));
					CHECK(run, IsKnownBuild(declaration, &declaration.maximumVersion, ""));
					CHECK(run, !IsKnownBuild(declaration, &older, ""));
					CHECK(run, !IsKnownBuild(declaration, &newer, ""));

					// A DLL without a version resource cannot be placed in the range
					CHECK(run, !IsKnownBuild(declaration, nullptr, ""));
				}

				if (!expected.dllSha256.empty())
				{
					// No version resource: each build of the source read against, by hash in
					// any case, and no other, whatever version it might claim. The expected
					// list is split at its commas, so each hash is checked on its own.
					FileVersion const anyVersion;
					size_t hashStart = 0;
					while (hashStart <= expected.dllSha256.size())
					{
						size_t const comma = expected.dllSha256.find(',', hashStart);
						size_t const hashEnd = comma == std::string_view::npos ? expected.dllSha256.size() : comma;
						CHECK(run, IsKnownBuild(declaration, nullptr, expected.dllSha256.substr(hashStart, hashEnd - hashStart)));
						hashStart = hashEnd + 1;
					}

					CHECK(run, IsKnownBuild(declaration, nullptr, DEPARTMENT_HASH_UPPER));
					CHECK(run, !IsKnownBuild(declaration, nullptr, OTHER_HASH));
					CHECK(run, !IsKnownBuild(declaration, &anyVersion, OTHER_HASH));
					CHECK(run, !IsKnownBuild(declaration, nullptr, ""));
				}
			}
		}

		/** Every checkbox outside DoE's, and DoE's words, as 2.3 and 6.4 give them. */
		void TestCheckboxes(TestRun& run)
		{
			for (ExpectedCheckbox const& expected : EXPECTED_CHECKBOXES)
			{
				run.BeginCase(std::string("Entry checkbox: ") + std::string(expected.dll) + " " + std::string(expected.id));
				ParsedEntry const parsed = FindAndParseEntry(run, expected.dll);
				DeclaredSetting const* const row = FindSetting(parsed.declaration, expected.id);
				if (!CHECK(run, row != nullptr))
				{
					continue;
				}

				CHECK_EQUAL(run, row->kind, SettingKind::Checkbox);
				CHECK_EQUAL(run, row->section, expected.section);
				CHECK_EQUAL(run, row->key, expected.id);
				CHECK_EQUAL(run, row->label, expected.label);
				CHECK_EQUAL(run, row->onWord, expected.onWord);
				CHECK_EQUAL(run, row->offWord, expected.offWord);
				CHECK_EQUAL(run, JoinTexts(row->readOnWords, ","), expected.readOnWords);
				CHECK_EQUAL(run, JoinTexts(row->readOffWords, ","), expected.readOffWords);
				CHECK_EQUAL(run, row->defaultValue, expected.defaultValue);
				CHECK_EQUAL(run, row->whenMissing, expected.whenMissing);
				CHECK_EQUAL(run, row->match, expected.match);
				CHECK_EQUAL(run, row->comments, expected.comments);
				CHECK_EQUAL(run, row->isHidden, expected.isHidden);
				CHECK_EQUAL(run, row->isRequired, expected.isRequired);
				CHECK(run, row->canAddKey);
				CHECK_EQUAL(run, row->effect, SettingEffect::NextStart);
				CHECK_EQUAL(run, JoinTexts(row->launchSwitches, ","), expected.launchSwitches);
				CHECK(run, row->enabledBy.settingId.empty());
			}

			// DoE's parsers take only true and false, so its checkboxes read no other word
			run.BeginCase("Entry checkboxes: Department of Efficiency's words");
			ParsedEntry const parsed = FindAndParseEntry(run, "DepartmentEfficiency.dll");
			size_t checkboxCount = 0;
			for (DeclaredSetting const& row : parsed.declaration.settings)
			{
				if (row.kind != SettingKind::Checkbox)
				{
					continue;
				}

				++checkboxCount;
				CHECK_EQUAL(run, row.onWord, "true");
				CHECK_EQUAL(run, row.offWord, "false");
				CHECK(run, row.readOnWords.empty());
				CHECK(run, row.readOffWords.empty());
				CHECK(run, row.launchSwitches.empty());
			}

			CHECK_EQUAL(run, checkboxCount, 21);
		}

		/** Every number of every entry: label, unit, range, step, places, style, names. */
		void TestNumbers(TestRun& run)
		{
			for (ExpectedNumber const& expected : EXPECTED_NUMBERS)
			{
				run.BeginCase(std::string("Entry number: ") + std::string(expected.dll) + " " + std::string(expected.id));
				ParsedEntry const parsed = FindAndParseEntry(run, expected.dll);
				DeclaredSetting const* const row = FindSetting(parsed.declaration, expected.id);
				if (!CHECK(run, row != nullptr))
				{
					continue;
				}

				CHECK_EQUAL(run, row->kind, SettingKind::Number);
				CHECK_EQUAL(run, row->label, expected.label);
				CHECK_EQUAL(run, row->unit, expected.unit);
				CHECK_EQUAL(run, row->minimum, expected.minimum);
				CHECK_EQUAL(run, row->maximum, expected.maximum);
				CHECK_EQUAL(run, row->step, expected.step);
				CHECK_EQUAL(run, row->decimals, expected.decimals);
				CHECK_EQUAL(run, row->defaultValue, expected.defaultValue);
				CHECK_EQUAL(run, row->numberStyle, expected.style);
				CHECK_EQUAL(run, JoinItems(row->items), expected.items);
			}
		}

		/** Every choice and set of flags: label, items in order, values and style. */
		void TestItems(TestRun& run)
		{
			for (ExpectedItems const& expected : EXPECTED_ITEMS)
			{
				run.BeginCase(std::string("Entry items: ") + std::string(expected.dll) + " " + std::string(expected.id));
				ParsedEntry const parsed = FindAndParseEntry(run, expected.dll);
				DeclaredSetting const* const row = FindSetting(parsed.declaration, expected.id);
				if (!CHECK(run, row != nullptr))
				{
					continue;
				}

				CHECK_EQUAL(run, row->kind, expected.kind);
				CHECK_EQUAL(run, row->label, expected.label);
				CHECK_EQUAL(run, JoinItems(row->items), expected.items);
				CHECK_EQUAL(run, row->defaultValue, expected.defaultValue);
				CHECK_EQUAL(run, row->whenMissing, expected.whenMissing);
				if (expected.kind == SettingKind::Choice)
				{
					CHECK_EQUAL(run, row->choiceStyle, expected.style);
				}
				else
				{
					CHECK_EQUAL(run, row->separator, ',');
				}
			}
		}

		/** The headings and notes, word for word, and that they store nothing. */
		void TestTexts(TestRun& run)
		{
			for (ExpectedText const& expected : EXPECTED_TEXTS)
			{
				run.BeginCase(std::string("Entry text: ") + std::string(expected.dll) + " " + std::string(expected.id));
				ParsedEntry const parsed = FindAndParseEntry(run, expected.dll);
				DeclaredSetting const* const row = FindSetting(parsed.declaration, expected.id);
				if (!CHECK(run, row != nullptr))
				{
					continue;
				}

				CHECK_EQUAL(run, row->kind, expected.kind);
				CHECK_EQUAL(run, row->label, expected.label);
				CHECK_EQUAL(run, row->file, "");
				CHECK_EQUAL(run, row->key, "");
			}
		}

		/**
		 * Department of Efficiency (6.4): every setting its window offered in three sections,
		 * each section with its own case and comment rules and its note on when DoE reads it
		 * again, Now throughout, nothing required or hidden, and the conditions that grey
		 * sub-options as its window did.
		 */
		void TestDepartmentSections(TestRun& run)
		{
			run.BeginCase("Entry: Department of Efficiency sections");
			ParsedEntry const parsed = FindAndParseEntry(run, "DepartmentEfficiency.dll");
			size_t financeCount = 0;
			size_t utilityCount = 0;
			size_t demolitionCount = 0;
			for (DeclaredSetting const& row : parsed.declaration.settings)
			{
				if (!IsStoringRow(row))
				{
					continue;
				}

				run.BeginCase("Entry: Department of Efficiency section rules of " + row.id);
				bool const isFinance = row.section == "AutoFinance";
				bool const isUtility = row.section == "UtilityResearch";
				bool const isDemolition = row.section == "LotDemolition";
				CHECK(run, isFinance || isUtility || isDemolition);
				financeCount += isFinance ? 1 : 0;
				utilityCount += isUtility ? 1 : 0;
				demolitionCount += isDemolition ? 1 : 0;

				CHECK_EQUAL(run, row.match, isDemolition ? NameMatch::IgnoringCase : NameMatch::WithCase);
				CHECK_EQUAL(run, row.comments, isDemolition ? CommentsAfterValues::Keep : CommentsAfterValues::Drop);
				CHECK_EQUAL(run, row.effect, SettingEffect::Now);
				CHECK_EQUAL(run, row.effectNote, isDemolition ? DEMOLITION_EFFECT_NOTE : isFinance ? FINANCE_EFFECT_NOTE : UTILITY_EFFECT_NOTE);
				CHECK(run, row.canAddKey);
				CHECK(run, !row.isRequired);
				CHECK(run, !row.isHidden);

				// Every row is greyed by the one above it in DoE's window but the three modes,
				// the watch switch and the budget limit, which stand on their own
				bool const isTopRow = row.id == "FinanceMode" || row.id == "UtilityWatch" || row.id == "DemolitionMode" || row.id == "BudgetLimit";
				CHECK_EQUAL(run, row.enabledBy.settingId.empty(), isTopRow);
			}

			run.BeginCase("Entry: Department of Efficiency section counts");
			CHECK_EQUAL(run, financeCount, 5);
			CHECK_EQUAL(run, utilityCount, 20);
			CHECK_EQUAL(run, demolitionCount, 10);
		}

		/**
		 * Department of Efficiency's labels (6.4): each of its 35 settings, in the page's
		 * order, under the words of DoE's own window where it had any, so the table covers
		 * every setting and a label put back to an earlier draft's words fails here.
		 */
		void TestDescriptions(TestRun& run)
		{
			for (ExpectedDescription const& expected : EXPECTED_DESCRIPTIONS)
			{
				run.BeginCase("Entry: description of " + std::string(expected.id));
				ParsedEntry const parsed = FindAndParseEntry(run, expected.dll);
				DeclaredSetting const* const row = FindSetting(parsed.declaration, expected.id);
				if (!CHECK(run, row != nullptr))
				{
					continue;
				}

				CHECK_EQUAL(run, row->description, expected.description);
			}
		}

		void TestDepartmentLabels(TestRun& run)
		{
			ParsedEntry const parsed = FindAndParseEntry(run, "DepartmentEfficiency.dll");
			std::vector<std::string> expectedIds;
			for (ExpectedLabel const& expected : DEPARTMENT_LABELS)
			{
				expectedIds.push_back(std::string(expected.id));
				run.BeginCase("Entry: Department of Efficiency label of " + std::string(expected.id));
				DeclaredSetting const* const row = FindSetting(parsed.declaration, expected.id);
				if (!CHECK(run, row != nullptr))
				{
					continue;
				}

				CHECK_EQUAL(run, row->label, expected.label);
			}

			// The table lists every setting the entry has, in its order
			run.BeginCase("Entry: Department of Efficiency labels of every setting");
			std::vector<std::string> ids;
			for (DeclaredSetting const& row : parsed.declaration.settings)
			{
				if (IsStoringRow(row))
				{
					ids.push_back(row.id);
				}
			}

			CHECK_EQUAL(run, JoinTexts(ids, ","), JoinTexts(expectedIds, ","));
		}

		/**
		 * SC4 Options API's own entry (6.4): [Logging] LogLevel in SC4OptionsAPI.ini as a
		 * dropdown of Logger.h's levels, which the log takes in any case, Now; and no other
		 * row.
		 */
		void TestOptionsApiEntry(TestRun& run)
		{
			run.BeginCase("Entry: SC4 Options API");
			ParsedEntry const parsed = ParseEntry(GetOptionsApiDeclaration(), MakeBuiltInSource("SC4OptionsAPI.dll", ""));
			CHECK(run, parsed.isUsed);
			CHECK_EQUAL(run, DescribeProblemsAboveIgnored(parsed.problems), "");
			Declaration const& declaration = parsed.declaration;
			CHECK_EQUAL(run, declaration.name, "SC4 Options API");
			CHECK_EQUAL(run, declaration.dll, "SC4OptionsAPI.dll");
			CHECK_EQUAL(run, JoinIds(declaration), "LogLevel");
			CHECK(run, !declaration.isFileRequired);
			CHECK_EQUAL(run, declaration.createFile, CreateFileRule::Declaration);
			CHECK(run, !declaration.hasMinimumVersion);
			CHECK(run, !declaration.hasMaximumVersion);
			CHECK(run, declaration.dllSha256.empty());
			CHECK(run, IsKnownBuild(declaration, nullptr, ""));

			run.BeginCase("Entry: SC4 Options API LogLevel");
			DeclaredSetting const* const row = FindSetting(declaration, "LogLevel");
			if (!CHECK(run, row != nullptr))
			{
				return;
			}

			CHECK_EQUAL(run, row->kind, SettingKind::Choice);
			CHECK_EQUAL(run, row->label, "Log");
			CHECK_EQUAL(run, row->description, "How much SC4 Options API writes to SC4OptionsAPI.log next to its DLL. Everything helps with a bug report.");
			CHECK_EQUAL(run, row->file, "SC4OptionsAPI.ini");
			CHECK_EQUAL(run, row->section, "Logging");
			CHECK_EQUAL(run, row->key, "LogLevel");
			CHECK_EQUAL(run, JoinItems(row->items), "debug|Everything (for bug reports)\ninfo|Normal\nwarn|Warnings and errors\nerror|Errors only\noff|Off");
			CHECK_EQUAL(run, row->choiceStyle, ChoiceStyle::Dropdown);
			CHECK_EQUAL(run, row->defaultValue, "info");
			CHECK_EQUAL(run, row->whenMissing, "info");
			CHECK_EQUAL(run, row->effect, SettingEffect::Now);
			CHECK_EQUAL(run, row->effectNote, "");
			CHECK_EQUAL(run, row->match, NameMatch::IgnoringCase);
			CHECK_EQUAL(run, row->comments, CommentsAfterValues::Drop);
			CHECK(run, row->canAddKey);
			CHECK(run, !row->isRequired);
			CHECK(run, !row->isHidden);

			// Each value is the name of the level at its own index, so the dropdown lists
			// the levels in Logger.h's order and every one the log reads. LogLevel is an
			// unscoped enum numbered from 0 with no gaps, so a level's number is its index,
			// and LOG_LEVEL_OFF, the last, is one less than their count.
			run.BeginCase("Entry: SC4 Options API levels");
			for (size_t index = 0; index < row->items.size(); ++index)
			{
				LogLevel level = LOG_LEVEL_OFF;
				CHECK(run, ParseLogLevel(row->items[index].value.c_str(), &level));
				CHECK_EQUAL(run, static_cast<size_t>(level), index);
			}

			CHECK_EQUAL(run, row->items.size(), static_cast<size_t>(LOG_LEVEL_OFF) + 1);

			// What a player or an older version left in the file: names in any case read; a
			// comment, which GetPrivateProfileString keeps, makes a value the log does not
			// read either, so the row offers it as "Other" and writing any level drops it;
			// no key shows the level the log then runs on
			run.BeginCase("Entry: SC4 Options API reading its file");
			ValueReading reading = ReadFromFile(run, *row, "[Logging]\nLogLevel=DEBUG\n");
			CHECK_EQUAL(run, reading.state, ValueState::Readable);
			CHECK_EQUAL(run, reading.shownValue, "debug");
			reading = ReadFromFile(run, *row, "[logging]\nloglevel=Warn\n");
			CHECK_EQUAL(run, reading.state, ValueState::Readable);
			CHECK_EQUAL(run, reading.shownValue, "warn");
			reading = ReadFromFile(run, *row, "[Logging]\nLogLevel=error ; quieter\n");
			CHECK_EQUAL(run, reading.state, ValueState::NotListed);
			CHECK_EQUAL(run, reading.shownValue, "error ; quieter");
			reading = ReadFromFile(run, *row, "[Logging]\n");
			CHECK_EQUAL(run, reading.state, ValueState::Missing);
			CHECK_EQUAL(run, reading.shownValue, "info");

			// Ours is not in the compatibility set, so a second copy of the plugin found in a
			// Plugins folder gets no page that edits this copy's log
			std::string_view text;
			CHECK(run, !FindBuiltInDeclaration("SC4OptionsAPI.dll", "", text));
		}

		/** Each mod's own spellings, read out of a whole file by the row's rules. */
		void TestReading(TestRun& run)
		{
			for (ReadCase const& readCase : READ_CASES)
			{
				run.BeginCase(std::string("Entry reading: ") + readCase.name);
				ParsedEntry const parsed = FindAndParseEntry(run, readCase.dll);
				DeclaredSetting const* const row = FindSetting(parsed.declaration, readCase.id);
				if (!CHECK(run, row != nullptr))
				{
					continue;
				}

				ValueReading const reading = ReadFromFile(run, *row, readCase.file);
				CHECK_EQUAL(run, reading.state, readCase.state);
				CHECK_EQUAL(run, reading.shownValue, readCase.shownValue);
			}
		}
	}

	//// Public API

	void RunBuiltInDeclarationsTests(TestRun& run)
	{
		TestEveryEntryParses(run);
		TestList(run);
		TestFind(run);
		TestEntryHeaders(run);
		TestCheckboxes(run);
		TestNumbers(run);
		TestItems(run);
		TestTexts(run);
		TestDepartmentSections(run);
		TestDescriptions(run);
		TestDepartmentLabels(run);
		TestOptionsApiEntry(run);
		TestReading(run);
	}
}
