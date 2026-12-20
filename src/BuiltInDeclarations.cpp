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
#include "IniDocument.h"

#include <string>
#include <string_view>
#include <vector>

/*
 * The compatibility set of docs/mod-options.md 6.4 as declaration text, read by the same
 * parser as a mod's own <DLL name>.OptionsAPI.ini, so an entry can do nothing a file beside
 * the DLL could not. Each entry was written from the key names, sections, ranges, spellings
 * and file names read in its mod's source, never from its code: Department of Efficiency is
 * GPL-3.0-only and Query UI Hooks has its own licence. The leading ';' lines of each text name
 * where its keys were read, so a later check of a new release knows where to look.
 *
 * Kept as text rather than as structures filled in by hand: the parser then checks every
 * entry exactly as it checks a mod's file (tests/BuiltInDeclarationsTests.cpp), and an entry
 * can be copied out as <DLL name>.OptionsAPI.ini by the mod's author unchanged, which
 * outranks the built-in one (2.1).
 */
namespace optionsapi
{
	//// Types

	namespace
	{
		/** A DLL other mods need, by file name, and the sentence saying why. */
		struct NeededDll
		{
			std::string_view fileName;
			std::string_view reason;
		};

		/**
		 * A built-in entry and the DLL it is for, as its Dll field names it, so finding one
		 * for a DLL needs no parse. tests/BuiltInDeclarationsTests.cpp checks the two names
		 * agree.
		 */
		struct BuiltInEntry
		{
			std::string_view dllFileName;
			std::string_view text;
		};
	}

	//// Constants

	namespace
	{
		// The sentence for the DLLs the Colossus Addon Mod's core package
		// (cam:sc4-system-integration-module) lists among its dependencies in the sc4pac
		// channel. For SC4SIM, the Lua sandbox and the gambling upgrade the channel sweep counts
		// CAM packages alone (channel-sweep.md 2a); for Lua Extensions and Custom Budget
		// Departments it gives no count, and CAM's package file is what names them
		// (cam/36978-sc4-system-integration-module-sim.yaml).
		constexpr std::string_view NEEDED_BY_CAM = "The Colossus Addon Mod (CAM) depends on it.";

		// The sentence for both renderers: Graphic Options looks for each renderer's DLL among
		// the modules loaded (RendererChoice.cpp, RendererLabel), so from the next start one
		// switched off shows there as not installed
		constexpr std::string_view NEEDED_BY_GRAPHIC_OPTIONS = "Graphic Options counts this renderer as missing while it is off.";

		/*
		 * The DLLs other mods need (docs/mod-options.md 6.5), file names as the sc4pac channels
		 * install them. Each reason is a whole sentence ending in a full stop, as the notice
		 * puts it between "<Name> is needed by other mods:" and "They may stop working while it
		 * is off." The counts are the sc4pac packages that list the DLL as a dependency, from
		 * the channel sweep of December 2026; a DLL without a count there names who needs it
		 * instead. What a city saved without one loses is unverified, so no sentence says.
		 */
		constexpr NeededDll NEEDED_DLLS[] = {
			{ "NAM.dll", "The Network Addon Mod's networks are built on it." },
			{ "memo.submenus.dll", "20 sc4pac packages depend on it." },
			{ "SC4ResourceLoadingHooks.dll", "20 sc4pac packages depend on it." },
			{ "memo.transparent-texture-fix.dll", "11 sc4pac packages depend on it." },
			{ "SC4CustomOrdinanceHost.dll", "7 sc4pac packages depend on it." },
			{ "SC4MoreBuildingStyles.dll", "7 sc4pac packages depend on it." },
			{ "SC4QueryUIHooks.dll", "3 sc4pac packages depend on it." },
			{ "SC4RenderServices.dll", "Plop and Paint and Terrain Extensions use its services." },
			{ "SC4LuaExtensions.dll", NEEDED_BY_CAM },
			{ "CustomBudgetDepartments.dll", NEEDED_BY_CAM },
			{ "SC4SIM.dll", NEEDED_BY_CAM },
			{ "memo.lua-sandbox.dll", NEEDED_BY_CAM },
			{ "SC4LegalizeGamblingUpgrade.dll", NEEDED_BY_CAM },
			{ "scvk.dll", NEEDED_BY_GRAPHIC_OPTIONS },
			{ "SCD3D11.dll", NEEDED_BY_GRAPHIC_OPTIONS },
		};

		/*
		 * SC4AutoSave 1.2 (4.7), with the two rows the example leaves as a comment written out.
		 * The mod reads its file in PostAppInit through boost's property tree, which compares
		 * names with case and takes only true, false, 1 and 0, hence MatchCase=yes and the read
		 * words; every key is required, as boost throws for a missing one and the mod then shows
		 * an error box and saves nothing, hence Required=yes and FileRequired=yes. The file's
		 * name is hard-coded in the mod, so File is given: a renamed DLL still reads
		 * SC4AutoSave.ini. LogSaveEvents only feeds the mod's own log, so it is kept hidden and
		 * written with its default where a file lacks it.
		 */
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

		/*
		 * SC4QueryUIHooks 2.7 (6.4), read in the 2.7.1 source. Its director's OnStart loads
		 * the settings (QueryUIHooksDllDirector.cpp), Settings.cpp reads both keys of
		 * [QueryUIHooks] through null45's IniReader, and FileSystem.cpp hard-codes the file's
		 * name, so File is given and a renamed DLL still reads SC4QueryUIHooks.ini. IniReader
		 * (sc4-dll-utilities at the commit the release pins) ignores case in section and key
		 * names, keeps a comment after a value as part of it, and takes 1, 0 and true, on,
		 * enabled, false, off, disabled in any case for a bool: MatchCase and
		 * CommentsAfterValues keep their defaults, and the read words list the rest.
		 *
		 * Both reads throw for a missing key, which the mod logs as an error, keeping its
		 * built-in values for what was not read yet. So both keys are written with their
		 * defaults where a file lacks them whenever Mod Options saves it, which repairs a
		 * partial file the first time: the sound key is Required, and LogBuildingPluginPath,
		 * a diagnostic, is hidden. The sound key is read first, so the sound setting applies
		 * even without the other. The version resource's FILEVERSION is 2.7.1.0, so the range
		 * covers every 2.7.x. The sound row's description follows the mod's README, which says
		 * the option covers clicking an item to open its query window or copy its lot.
		 *
		 * IniReader is stricter about lines than Mod Options: any line without '=' that does
		 * not start with ';' or '[' in its first column (a line of spaces, an indented comment,
		 * a '#' comment, a byte order mark before line 1) makes the whole read fail, and the
		 * mod then runs on its built-in values while the page shows the file's. Mod Options
		 * never writes such a line, so only a hand-edited file can get there (6.4).
		 */
		constexpr std::string_view QUERY_UI_HOOKS_DECLARATION =
			"; SC4 Options API's built-in entry for SC4QueryUIHooks 2.7 (keys read in Settings.cpp,\n"
			"; Load, through IniReader, which ignores case in names and keeps a comment after a value)\n"
			"[OptionsAPI]\n"
			"Format=1\n"
			"Name=SC4QueryUIHooks\n"
			"Dll=SC4QueryUIHooks.dll\n"
			"MinimumVersion=2.7\n"
			"MaximumVersion=2.7\n"
			"File=SC4QueryUIHooks.ini\n"
			"Section=QueryUIHooks\n"
			"Description=Extends the query tool, its windows and its tool tips. It reads these settings at start.\n"
			"\n"
			"[EnableOccupantQuerySounds]\n"
			"Kind=Checkbox\n"
			"Label=Play query sounds\n"
			"ReadOn=on,enabled,1\n"
			"ReadOff=off,disabled,0\n"
			"Default=true\n"
			"Required=yes\n"
			"Description=Plays an item's sound when you click it to open its query window or copy its lot.\n"
			"\n"
			"[LogBuildingPluginPath]\n"
			"Kind=Checkbox\n"
			"Label=Log building plugin paths\n"
			"ReadOn=on,enabled,1\n"
			"ReadOff=off,disabled,0\n"
			"Default=false\n"
			"Hidden=yes\n";

		/*
		 * SCD3D11 0.5 (6.4). The mod reads the ini named after its DLL
		 * (FileSystem::GetDllIniFilePath), so no File is given: the parser then names every
		 * row's file after the DLL as found, renamed or not. IniReader ignores case in section
		 * and key names, and Settings.cpp (FromIni) lower-cases a value and cuts it at ';' and
		 * '#', so words ignore case and a comment after a value is kept when a value is
		 * written. A launch switch of each key's name, with a value SCD3D11 reads, wins over
		 * the file.
		 *
		 * VSync and MaxFPS only matter to SCD3D11's own driver, but LiveShadows, once on, acts
		 * at every start the DLL loads: OnStart installs its shadow hooks without asking which
		 * renderer draws, and they take the game's own shadows away for a shadow map only
		 * SCD3D11's driver draws (seen in game with scvk drawing, 2026-12-20). With it off
		 * nothing is hooked. So the note names the two that wait for DirectX 11, and the shadow
		 * row says what it does under another renderer.
		 *
		 * SCD3D11 reads less than these rows offer in two ways, both only for hand-edited
		 * files (6.4): MaxFPS takes up to nine plain digits, so "60.0", "60." and the like show
		 * here as a number while SCD3D11 falls back to screen; and IniReader fails the whole
		 * file on a line without '=' that is not a ';' comment or a section.
		 */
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
			"Label=VSync and the frame rate limit apply when DirectX 11 (SCD3D11) draws. Graphic Options chooses the renderer.\n"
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
			"Description=With this on, SCD3D11 takes over the game's shadows at every start, even when another renderer draws, and the game's own shadows then go missing. Turn it on only with DirectX 11 chosen in Graphic Options.\n"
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

		/*
		 * SC4RenderServices 0.9.1 and later 0.9 releases (6.4): Settings::Load (Settings.cpp)
		 * reads the keys through mINI, which ignores case in names and keeps a comment after a
		 * value, called once from the director's OnStart, which hard-codes the file's name
		 * (RenderServicesDirector.cpp). UIScale's range is the one the shipped ini documents,
		 * inside the 0.25 to 4.0 the code clamps to, and it scales the text too. The fourteen
		 * themes are the ones 0.9.1 and 0.9.2 accept (ImGuiThemes.cpp), compared without case;
		 * 0.9.0 took only the first three, so it gets the page read-only rather than be handed
		 * a theme it rejects. A theme the row does not list shows as "Other", so a theme added
		 * later is kept.
		 */
		constexpr std::string_view RENDER_SERVICES_DECLARATION =
			"; SC4 Options API's built-in entry for SC4RenderServices 0.9.1 and later 0.9 releases\n"
			"; (keys read in Settings.cpp, Settings::Load, through mINI)\n"
			"[OptionsAPI]\n"
			"Format=1\n"
			"Name=SC4RenderServices\n"
			"Dll=SC4RenderServices.dll\n"
			"MinimumVersion=0.9.1\n"
			"MaximumVersion=0.9\n"
			"File=SC4RenderServices.ini\n"
			"Section=SC4RenderServices\n"
			"NeededBy=Plop and Paint and Terrain Extensions use its services.\n"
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
			"Description=Scales the panels and their text. The font size below is multiplied by it.\n"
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
			"Choice=forestgreen|Forest green\n"
			"Choice=amethyst|Amethyst\n"
			"Choice=sapphire|Sapphire\n"
			"Choice=amberyellow|Amber yellow\n"
			"Choice=dracula|Dracula\n"
			"Choice=catppuccinmocha|Catppuccin Mocha\n"
			"Choice=gruvboxhard|Gruvbox hard\n"
			"Choice=crimsonvesuvius|Crimson Vesuvius\n"
			"Choice=rosequartz|Rose quartz\n"
			"Choice=cyberpunk|Cyberpunk\n"
			"Choice=paperandink|Paper and ink\n"
			"Default=dark\n";

		/*
		 * Department of Efficiency 1.0.3 (6.4): every setting its own window offered, 35 rows
		 * in three sections, since that window no longer opens from Play Options. DoE has no
		 * version resource, so the builds of the source it was read against are listed by
		 * hash, and any other build gets the page read-only rather than have a key whose
		 * meaning changed written. The first is the author's release DLL, the one sc4pac pins;
		 * the second is the attested rebuild that replaced it as GitHub's 1.0.3 download on
		 * 2026-11-29, built by the repository's workflow from commit fad1435 once it had
		 * checked that the sources, .dat and ini there equal tag v1.0.3's (gh attestation
		 * verify passes for both the DLL and its zip).
		 *
		 * [AutoFinance] and [UtilityResearch] compare keys and words with case and do not cut
		 * comments, so MatchCase=yes from the header and comments dropped: a comment there
		 * already turned the section off, and dropping it repairs the line. [LotDemolition]
		 * lower-cases and cuts at ';' and '#', and DoE's own writer keeps those comments, so
		 * its rows say MatchCase=no and CommentsAfterValues=Keep. DoE reads its file again
		 * whenever its write time changes, each section on its own schedule, so Effect=Now
		 * needs no code and each section's EffectNote says when. CreateFile=PacnewOnly: a file
		 * made from the declaration would hold only these 35 keys, while DoE's shipped one
		 * holds its tuning keys too.
		 *
		 * The labels are those of DoE 1.0.3's own window, read from the English texts in its
		 * release DepartmentEfficiency.dat, so a player who knows them, or its README, finds
		 * each setting under the same words, spelling included. Rows that window had no label
		 * for keep this entry's: the three modes (its Department active switch stood for
		 * them), Zones, and the rows 6.4's last paragraphs name. Its two reserves were both
		 * "Safety margin", each under its family; here the family leads ("Education safety
		 * margin"), so the line of changes waiting for the next start and a greyed row's reason
		 * tell them apart, and the unit's brackets stay the only ones on the row. The two
		 * "Wait" rows count days where its window counted months, so their unit says days. The
		 * zone and reason items keep 6.4's words: its window gave each a row of its own
		 * ("Residential zone", "Reason: no demand"), which under one row's label would repeat
		 * it.
		 *
		 * The hexadecimal escape in Budget's unit is the section sign in UTF-8, the game's
		 * money symbol, escaped so this file stays ASCII.
		 */
		constexpr std::string_view DEPARTMENT_DECLARATION =
			"; SC4 Options API's built-in entry for Department of Efficiency 1.0.3 (keys, ranges and\n"
			"; spellings read in CivicPolicy.h, UtilityConfig.h and LotWatch.h). It has no version\n"
			"; resource, so the builds it was read against are listed by hash.\n"
			"[OptionsAPI]\n"
			"Format=1\n"
			"Name=Department of Efficiency\n"
			"Dll=DepartmentEfficiency.dll\n"
			"DllSha256=aa77ed355c54f92ebf6b84170ea93bc2249a72f4be48e3f635806fb8e54bf693\n"
			"DllSha256=1b7a1b86c648f5b85e4ab7074af44435c8605e46f58743a9ac25aa6af06ce25d\n"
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
			"Label=Education safety margin\n"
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
			"Label=Health safety margin\n"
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
			"Label=Consider power plant aging\n"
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
			"Label=Warn me when checking landfill size can help me save\n"
			"Section=UtilityResearch\n"
			"Key=WarnLandfillSizeSavings\n"
			"EffectNote=Department of Efficiency reads this on the next game day (the next month while Watch power, water and sanitation is off), and when a city loads.\n"
			"Default=false\n"
			"EnabledBy=AutoGarbage\n"
			"Indent=1\n"
			"\n"
			"[LandfillThreshold]\n"
			"Kind=Number\n"
			"Label=Landfill savings alert threshold\n"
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
			"Label=Manage neighbor deals\n"
			"Section=UtilityResearch\n"
			"EffectNote=Department of Efficiency reads this on the next game day (the next month while Watch power, water and sanitation is off), and when a city loads.\n"
			"Default=true\n"
			"WhenMissing=false\n"
			"EnabledBy=UtilityMode:Shadow,Auto\n"
			"\n"
			"[Arbitrage]\n"
			"Kind=Checkbox\n"
			"Label=Buy from one city to sell to another\n"
			"Section=UtilityResearch\n"
			"Key=AllowUtilityArbitrage\n"
			"EffectNote=Department of Efficiency reads this on the next game day (the next month while Watch power, water and sanitation is off), and when a city loads.\n"
			"Default=false\n"
			"EnabledBy=AutoDeals\n"
			"Indent=1\n"
			"\n"
			"[TradePower]\n"
			"Kind=Checkbox\n"
			"Label=Manage Electricity Deals\n"
			"Section=UtilityResearch\n"
			"Key=AutoTradePower\n"
			"EffectNote=Department of Efficiency reads this on the next game day (the next month while Watch power, water and sanitation is off), and when a city loads.\n"
			"Default=true\n"
			"EnabledBy=AutoDeals\n"
			"Indent=1\n"
			"\n"
			"[TradeWater]\n"
			"Kind=Checkbox\n"
			"Label=Manage Water Deals\n"
			"Section=UtilityResearch\n"
			"Key=AutoTradeWater\n"
			"EffectNote=Department of Efficiency reads this on the next game day (the next month while Watch power, water and sanitation is off), and when a city loads.\n"
			"Default=true\n"
			"EnabledBy=AutoDeals\n"
			"Indent=1\n"
			"\n"
			"[TradeGarbage]\n"
			"Kind=Checkbox\n"
			"Label=Manage Garbage Deals\n"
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
			"Label=Wait\n"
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
			"Label=Demolish destroyed municipal and historic buildings\n"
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
			"Label=Wait\n"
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
			"Label=Monthly budget\n"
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

		/*
		 * SC4 Options API's own entry (6.4), first in the list. Settings.cpp reads LogLevel
		 * from [Logging] with GetPrivateProfileString, which keeps a comment after a value,
		 * and ParseLogLevel takes the names in any case: MatchCase and CommentsAfterValues
		 * keep their defaults, so a comment that already made the value unreadable is
		 * dropped when it is written. The items are Logger.h's level names in its order. The
		 * row is Now, which LogSetLevel applies after the window closes; the registry turns
		 * it to NextStart when the log was not opened at this start, as opening it then would
		 * empty it or create it in a Plugins folder (ModRegistry.h,
		 * FindOptionsApiDeclaration). No header Description: the window describes the Options
		 * API page itself.
		 */
		constexpr std::string_view OPTIONS_API_DECLARATION =
			"; SC4 Options API's own entry (Settings.cpp reads [Logging] LogLevel with\n"
			"; GetPrivateProfileString, which keeps a comment after a value, in any case)\n"
			"[OptionsAPI]\n"
			"Format=1\n"
			"Name=SC4 Options API\n"
			"Dll=SC4OptionsAPI.dll\n"
			"File=SC4OptionsAPI.ini\n"
			"Section=Logging\n"
			"Effect=Now\n"
			"\n"
			"[LogLevel]\n"
			"Kind=Choice\n"
			"Label=Log\n"
			"Style=Dropdown\n"
			"Choice=debug|Everything (for bug reports)\n"
			"Choice=info|Normal\n"
			"Choice=warn|Warnings and errors\n"
			"Choice=error|Errors only\n"
			"Choice=off|Off\n"
			"Default=info\n"
			"Description=How much SC4 Options API writes to SC4OptionsAPI.log next to its DLL. Everything helps with a bug report.\n";

		/*
		 * The compatibility set, in 6.4's order, each with the DLL its Dll field names. Ours
		 * is not among them: the registry asks for it by itself (GetOptionsApiDeclaration),
		 * and a second copy of SC4 Options API found in a Plugins folder must not get a page
		 * that edits this copy's log level.
		 */
		constexpr BuiltInEntry BUILT_IN_ENTRIES[] = {
			{ "SC4AutoSave.dll", AUTO_SAVE_DECLARATION },
			{ "SC4QueryUIHooks.dll", QUERY_UI_HOOKS_DECLARATION },
			{ "SCD3D11.dll", SCD3D11_DECLARATION },
			{ "SC4RenderServices.dll", RENDER_SERVICES_DECLARATION },
			{ "DepartmentEfficiency.dll", DEPARTMENT_DECLARATION },
		};
	}

	//// Public API

	bool FindNeededByReason(std::string_view dllFileName, std::string& outReason)
	{
		// Ignoring ASCII case: Windows ignores case in file names, and every name in the table
		// is ASCII, so no other letter needs folding. A name spelt any other way does not
		// match, and that DLL is switched off without asking, like every DLL outside the table.
		for (NeededDll const& needed : NEEDED_DLLS)
		{
			if (IsSameName(needed.fileName, dllFileName, NameMatch::IgnoringCase))
			{
				outReason = needed.reason;
				return true;
			}
		}

		return false;
	}

	bool FindBuiltInDeclaration(std::string_view dllFileName, std::string_view originalFilename, std::string_view& outText)
	{
		// The OriginalFilename survives a renamed DLL, so it wins when the DLL has one, as
		// IsDeclarationForDll matches a declaration's Dll (4.3). A DLL renamed to an entry's
		// name whose version resource names another file is another mod, and gets nothing.
		std::string_view const name = originalFilename.empty() ? dllFileName : originalFilename;

		// Ignoring ASCII case, as Windows and IsDeclarationForDll do. An empty name matches
		// no entry, as every entry names its DLL.
		for (BuiltInEntry const& entry : BUILT_IN_ENTRIES)
		{
			if (IsSameName(entry.dllFileName, name, NameMatch::IgnoringCase))
			{
				outText = entry.text;
				return true;
			}
		}

		return false;
	}

	std::string_view GetOptionsApiDeclaration(void)
	{
		return OPTIONS_API_DECLARATION;
	}

	std::vector<std::string_view> ListBuiltInDeclarations(void)
	{
		std::vector<std::string_view> texts;
		texts.reserve(sizeof(BUILT_IN_ENTRIES) / sizeof(BUILT_IN_ENTRIES[0]));
		for (BuiltInEntry const& entry : BUILT_IN_ENTRIES)
		{
			texts.push_back(entry.text);
		}

		return texts;
	}
}
