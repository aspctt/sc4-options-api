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
#include "ModSwitches.h"
#include "PendingWrites.h"
#include "TestHarness.h"

#include <stdint.h>

#include <initializer_list>
#include <string>
#include <string_view>
#include <vector>

/*
 * Switching DLLs on and off (docs/mod-options.md 6.5): every row of its table through
 * PlanSwitch, each refusal, the merging of switches in the queue with a TargetFileState
 * answering as the window's does, what the box shows for the next start, the split of a
 * queued item at the start after a crash, and the needed-by table. Bytes are written with
 * escapes so every ending shows; a hexadecimal escape runs on through any hexadecimal digit
 * after it, so a literal is split where one follows.
 */
namespace optionsapi
{
	using namespace std::string_view_literals;

	//// Types

	namespace
	{
		/** Whether the game runs a test's DLL this session. */
		enum class DllState : uint32_t
		{
			Loaded,
			NotLoaded,
		};

		/**
		 * A loader ini and its _sc4pacnew copy as a test sets them, answering the queue as the
		 * window's DiskFileState answers for a switch: through IsSwitchEditHeld on what the
		 * files hold. Any other target holds nothing, so an edit for it is never dropped.
		 */
		class SwitchFiles final : public TargetFileState
		{
		public:
			explicit SwitchFiles(SwitchFacts const& filesNow);

			bool IsHeldNow(std::string_view targetPath, PendingEdit const& edit) override;

		private:
			SwitchFacts facts;
		};

		/** A loader ini a switch writes now, and the bytes it must leave. */
		struct WriteCase
		{
			char const* name = "";
			std::string_view bytes;
			bool shouldBeOn = false;
			std::string_view expected;
		};

		/** A loader ini the editor or the game would misread, refused whichever way it goes. */
		struct RefusalCase
		{
			char const* name = "";
			std::string_view bytes;
			SwitchRefusal refusal = SwitchRefusal::None;
		};

		/** A loader ini whose edit would not read back, for one direction of the switch. */
		struct ReadBackCase
		{
			char const* name = "";
			std::string_view bytes;
			bool shouldBeOn = false;
		};

		/**
		 * A loader ini that gives what is wanted already, with a clean value: nothing to
		 * write.
		 */
		struct HeldCase
		{
			char const* name = "";
			std::string_view bytes;
			bool shouldBeOn = false;
		};

		/** A value of [Admin] Enabled, and whether the game loads the DLL with it. */
		struct ValueCase
		{
			char const* name = "";
			std::string_view value;
			bool isOn = true;
		};

		/**
		 * A loader ini from the step 4 tests of the game's reading, whose Enabled the
		 * editor finds.
		 */
		struct GameFileCase
		{
			char const* name = "";
			std::string_view bytes;
		};

		/** A path, and the one a function makes of it. */
		struct PathCase
		{
			std::string_view path;
			std::string_view expected;
		};

		/** A copy of sc4pac's file, and whether a missing loader ini can be made from it. */
		struct UsableCase
		{
			char const* name = "";
			std::string_view bytes;
			bool isUsable = false;
		};
	}

	//// Constants

	namespace
	{
		// A probe DLL in the game's Plugins folder, a path with a space and a dot in a folder's
		// name, as "SimCity 4 Deluxe" paths and "Documents\My.Games" ones may have
		constexpr char PROBE_DLL[] = "C:\\My.Games\\SimCity 4\\Plugins\\Probe.dll";
		constexpr char PROBE_INI[] = "C:\\My.Games\\SimCity 4\\Plugins\\Probe.ini";

		// sc4pac's copy of a loader ini that holds the mod's settings too, as SC4AutoSave's does
		constexpr std::string_view SETTINGS_PACNEW =
			"[AutoSave]\r\n"
			"IntervalInMinutes=15\r\n"
			"FastSave=true\r\n";

		// A copy that ships the DLL switched off
		constexpr std::string_view OFF_PACNEW = "[Admin]\nEnabled=false\n\n[Probe]\nLevel=1\n";

		// A copy whose [Admin], off, hides behind a byte order mark: the game reads the DLL as
		// on with it, and a file made from it would keep it on whatever the switch wrote
		constexpr std::string_view MARKED_OFF_PACNEW = "\xEF\xBB\xBF[Admin]\nEnabled=false\n\n[Probe]\nLevel=1\n";

		// Copies of sc4pac's file, and whether a missing loader ini can be made from each
		// (IsPacnewUsable): the editor must load it, and no mark may hide its [Admin]
		constexpr UsableCase USABLE_CASES[] = {
			{ .name = "settings, no [Admin]", .bytes = SETTINGS_PACNEW, .isUsable = true },
			{ .name = "[Admin] off", .bytes = OFF_PACNEW, .isUsable = true },
			{ .name = "empty", .bytes = "", .isUsable = true },
			{ .name = "a mark before a comment", .bytes = "\xEF\xBB\xBF; Probe\n[Admin]\nEnabled=false\n", .isUsable = true },
			{ .name = "a mark before another section", .bytes = "\xEF\xBB\xBF[Probe]\nLevel=1\n[Admin]\nEnabled=false\n", .isUsable = true },
			{ .name = "a mark before [ Admin ], no [Admin] to the game anyway", .bytes = "\xEF\xBB\xBF[ Admin ]\nEnabled=false\n", .isUsable = true },
			{ .name = "[Admin] twice, which the flush falls back from", .bytes = "[Admin]\nEnabled=true\n[Admin]\nOther=1\n", .isUsable = true },
			{ .name = "UTF-16", .bytes = "\xFF\xFE[\0A\0]\0"sv, .isUsable = false },
			{ .name = "a NUL", .bytes = "[Admin]\nEnabled=true\n\0"sv, .isUsable = false },
			{ .name = "a mark before [Admin]", .bytes = MARKED_OFF_PACNEW, .isUsable = false },
			{ .name = "a mark before [admin] in another case", .bytes = "\xEF\xBB\xBF[admin]\r\nEnabled=true\r\n", .isUsable = false },
			{ .name = "a mark before [Admin] with text after it", .bytes = "\xEF\xBB\xBF[Admin] ; note\n", .isUsable = false },
		};

		// Every way a switch is written now (6.5): in place, with every other byte kept
		constexpr WriteCase WRITE_CASES[] = {
			{ .name = "Off over true", .bytes = "[Admin]\nEnabled=true\n", .shouldBeOn = false, .expected = "[Admin]\nEnabled=false\n" },
			{ .name = "On over false", .bytes = "[Admin]\nEnabled=false\n", .shouldBeOn = true, .expected = "[Admin]\nEnabled=true\n" },
			{ .name = "On over 0, names in any case", .bytes = "[admin]\nENABLED=0\n", .shouldBeOn = true, .expected = "[admin]\nENABLED=true\n" },
			{ .name = "Off keeps indentation, spaces around '=' and the lines around", .bytes = "; Probe\n[Admin]\n  Enabled = true\n\n[Probe]\nLevel=1\n", .shouldBeOn = false, .expected = "; Probe\n[Admin]\n  Enabled = false\n\n[Probe]\nLevel=1\n" },

			// A comment after the value is part of it to the game, so "false ; note" reads as
			// on: switched off it becomes a clean line, and switched on as well, as on is only
			// what it reads as by accident
			{ .name = "Off over a dirty value", .bytes = "[Admin]\nEnabled=false ; note\n", .shouldBeOn = false, .expected = "[Admin]\nEnabled=false\n" },
			{ .name = "On over a dirty value that reads as on", .bytes = "[Admin]\nEnabled=false ; note\n", .shouldBeOn = true, .expected = "[Admin]\nEnabled=true\n" },
			{ .name = "On over TRUE, which is not the clean word", .bytes = "[Admin]\nEnabled=TRUE\n", .shouldBeOn = true, .expected = "[Admin]\nEnabled=true\n" },
			{ .name = "Off over a quoted false, which reads as on", .bytes = "[Admin]\nEnabled=\"false\"\n", .shouldBeOn = false, .expected = "[Admin]\nEnabled=false\n" },

			// A missing [Admin] is appended at the end, never the top, after a blank line
			{ .name = "Missing [Admin] appended at the end", .bytes = "; Probe\n[Probe]\nLevel=1\n", .shouldBeOn = false, .expected = "; Probe\n[Probe]\nLevel=1\n\n[Admin]\nEnabled=false\n" },
			{ .name = "Missing [Admin] after a last line without an ending", .bytes = "[Probe]\nLevel=1", .shouldBeOn = false, .expected = "[Probe]\nLevel=1\n\n[Admin]\nEnabled=false\n" },
			{ .name = "Missing [Admin] in an empty file", .bytes = "", .shouldBeOn = false, .expected = "[Admin]\nEnabled=false\n" },

			// A missing Enabled is added to [Admin], after its last line
			{ .name = "Missing Enabled added to [Admin]", .bytes = "[Admin]\nNote=1\n\n[Probe]\nLevel=1\n", .shouldBeOn = false, .expected = "[Admin]\nNote=1\nEnabled=false\n\n[Probe]\nLevel=1\n" },
			{ .name = "Missing Enabled added to an empty [Admin]", .bytes = "[Probe]\nLevel=1\n[Admin]\n", .shouldBeOn = false, .expected = "[Probe]\nLevel=1\n[Admin]\nEnabled=false\n" },

			// CRLF files keep CRLF, on the line edited and on every line added
			{ .name = "CRLF kept in place", .bytes = "[Admin]\r\nEnabled=true\r\n", .shouldBeOn = false, .expected = "[Admin]\r\nEnabled=false\r\n" },
			{ .name = "CRLF kept on an appended [Admin]", .bytes = "[Probe]\r\nLevel=1\r\n", .shouldBeOn = false, .expected = "[Probe]\r\nLevel=1\r\n\r\n[Admin]\r\nEnabled=false\r\n" },
			{ .name = "CRLF given to a last line without an ending", .bytes = "[Probe]\r\nLevel=1", .shouldBeOn = false, .expected = "[Probe]\r\nLevel=1\r\n\r\n[Admin]\r\nEnabled=false\r\n" },
			{ .name = "CRLF kept on an added Enabled", .bytes = "[Admin]\r\nNote=1\r\n", .shouldBeOn = false, .expected = "[Admin]\r\nNote=1\r\nEnabled=false\r\n" },

			// A byte order mark that is not right before [Admin] hides nothing from the game:
			// it is kept, and the write goes through
			{ .name = "A mark before a comment", .bytes = "\xEF\xBB\xBF; Probe\n[Admin]\nEnabled=true\n", .shouldBeOn = false, .expected = "\xEF\xBB\xBF; Probe\n[Admin]\nEnabled=false\n" },
			{ .name = "A mark before another section", .bytes = "\xEF\xBB\xBF[Probe]\nLevel=1\n", .shouldBeOn = false, .expected = "\xEF\xBB\xBF[Probe]\nLevel=1\n\n[Admin]\nEnabled=false\n" },
			{ .name = "A mark alone", .bytes = "\xEF\xBB\xBF", .shouldBeOn = false, .expected = "\xEF\xBB\xBF\n[Admin]\nEnabled=false\n" },
		};

		// Every refusal but NotReadBack, which depends on the direction. Each holds both ways,
		// for a DLL loaded or not.
		constexpr RefusalCase REFUSAL_CASES[] = {
			{ .name = "UTF-16", .bytes = "\xFF\xFE[\0A\0]\0"sv, .refusal = SwitchRefusal::Unreadable },
			{ .name = "A NUL", .bytes = "[Admin]\nEnabled=true\n\0"sv, .refusal = SwitchRefusal::Unreadable },
			{ .name = "A mark before [Admin]", .bytes = "\xEF\xBB\xBF[Admin]\nEnabled=true\n", .refusal = SwitchRefusal::MarkBeforeAdmin },
			{ .name = "A mark before [admin] in another case", .bytes = "\xEF\xBB\xBF[admin]\r\nEnabled=false\r\n", .refusal = SwitchRefusal::MarkBeforeAdmin },
			{ .name = "A mark before [Admin] with text after it", .bytes = "\xEF\xBB\xBF[Admin] ; note\nEnabled=true\n", .refusal = SwitchRefusal::MarkBeforeAdmin },
			{ .name = "A mark before [Admin] without Enabled", .bytes = "\xEF\xBB\xBF[Admin]\n", .refusal = SwitchRefusal::MarkBeforeAdmin },
			{ .name = "[ Admin ] trimmed inside", .bytes = "[ Admin ]\nEnabled=true\n", .refusal = SwitchRefusal::UnusualAdminHeader },
			{ .name = "[Admin] with text after it", .bytes = "[Admin] ; note\nEnabled=true\n", .refusal = SwitchRefusal::UnusualAdminHeader },
			{ .name = "[Admin] with a loose twin", .bytes = "[Admin]\nEnabled=true\n[ Admin ]\n", .refusal = SwitchRefusal::UnusualAdminHeader },
			{ .name = "A mark before [ Admin ]", .bytes = "\xEF\xBB\xBF[ Admin ]\nEnabled=true\n", .refusal = SwitchRefusal::UnusualAdminHeader },
			{ .name = "[Admin] twice", .bytes = "[Admin]\nEnabled=true\n[ADMIN]\nOther=1\n", .refusal = SwitchRefusal::DuplicateAdmin },
			{ .name = "Enabled twice", .bytes = "[Admin]\nEnabled=true\nenabled=false\n", .refusal = SwitchRefusal::DuplicateEnabled },
		};

		// Edits the faithful check stops: a last line ending in a lone CR merges with the LF
		// a line added after it needs, so the bytes would read back as other lines. Switched
		// on, the same files need no write, as no Enabled reads as on.
		constexpr ReadBackCase READ_BACK_CASES[] = {
			{ .name = "Enabled added after a lone CR", .bytes = "[Admin]\nOther=1\r", .shouldBeOn = false },
			{ .name = "[Admin] appended after a lone CR", .bytes = "[Probe]\nLevel=1\r", .shouldBeOn = false },
		};

		// Files that give what is wanted already with a clean value, or no Enabled for on
		constexpr HeldCase HELD_CASES[] = {
			{ .name = "On, Enabled=true", .bytes = "[Admin]\nEnabled=true\n", .shouldBeOn = true },
			{ .name = "Off, Enabled=false", .bytes = "[Admin]\r\nEnabled=false\r\n", .shouldBeOn = false },
			{ .name = "Off, trimmed", .bytes = "[Admin]\nEnabled = false \n", .shouldBeOn = false },
			{ .name = "On, no Enabled", .bytes = "[Admin]\nNote=1\n", .shouldBeOn = true },
			{ .name = "On, no [Admin]", .bytes = "[Probe]\nLevel=1\n", .shouldBeOn = true },
			{ .name = "On, an empty file", .bytes = "", .shouldBeOn = true },
			{ .name = "On, a lone CR last, which no write touches", .bytes = "[Admin]\nOther=1\r", .shouldBeOn = true },
		};

		// Values of [Admin] Enabled, the step 4 tests' among them, and how the game reads each
		constexpr ValueCase VALUE_CASES[] = {
			{ .name = "false", .value = "false", .isOn = false },
			{ .name = "FaLsE", .value = "FaLsE", .isOn = false },
			{ .name = "FALSE", .value = "FALSE", .isOn = false },
			{ .name = "0", .value = "0", .isOn = false },
			{ .name = "true", .value = "true", .isOn = true },
			{ .name = "1", .value = "1", .isOn = true },
			{ .name = "00", .value = "00", .isOn = true },
			{ .name = "-0", .value = "-0", .isOn = true },
			{ .name = "0.0", .value = "0.0", .isOn = true },
			{ .name = "no", .value = "no", .isOn = true },
			{ .name = "off", .value = "off", .isOn = true },
			{ .name = "An empty value", .value = "", .isOn = true },
			{ .name = "Spaces and tabs around false", .value = " \tfalse \t", .isOn = false },
			{ .name = "Spaces around 0", .value = "  0  ", .isOn = false },
			{ .name = "A comment after the value", .value = "false ; off for now", .isOn = true },
			{ .name = "A quoted value", .value = "\"false\"", .isOn = true },
			{ .name = "A space inside", .value = "fal se", .isOn = true },
			{ .name = "A letter more", .value = "falsee", .isOn = true },
			{ .name = "A CR after false", .value = "false\r", .isOn = true },
			{ .name = "A CR before false", .value = "\rfalse", .isOn = true },
			{ .name = "An LF after false", .value = "false\n", .isOn = true },
			{ .name = "An LF before 0", .value = "\n0", .isOn = true },
			{ .name = "A NUL after false", .value = "false\0"sv, .isOn = true },
		};

		// The step 4 tests' loader inis whose Enabled the editor finds as the game does: the
		// value the editor reads must give the game's answer through IsSwitchValueOn. Left
		// out are files where the two read different lines, such as "CRLF cut after the CR",
		// whose lone CR at the end the editor keeps in the value and the game takes for an
		// ending; PlanSwitch rewrites such a line whichever way it goes.
		constexpr GameFileCase GAME_FILE_CASES[] = {
			{ .name = "false", .bytes = "[Admin]\nEnabled=false\n" },
			{ .name = "true", .bytes = "[Admin]\nEnabled=true\n" },
			{ .name = "FaLsE", .bytes = "[Admin]\nEnabled=FaLsE\n" },
			{ .name = "0", .bytes = "[Admin]\nEnabled=0\n" },
			{ .name = "1", .bytes = "[Admin]\nEnabled=1\n" },
			{ .name = "00", .bytes = "[Admin]\nEnabled=00\n" },
			{ .name = "-0", .bytes = "[Admin]\nEnabled=-0\n" },
			{ .name = "no", .bytes = "[Admin]\nEnabled=no\n" },
			{ .name = "off", .bytes = "[Admin]\nEnabled=off\n" },
			{ .name = "An empty value", .bytes = "[Admin]\nEnabled=\n" },
			{ .name = "Names in upper case", .bytes = "[ADMIN]\nENABLED=FALSE\n" },
			{ .name = "Names in mixed case", .bytes = "[aDmIn]\neNaBlEd=False\n" },
			{ .name = "Spaces and tabs around key, '=' and value", .bytes = "[Admin]\n \tEnabled \t= \tfalse \t\n" },
			{ .name = "A '#' line without '='", .bytes = "[Admin]\n# note\nEnabled=false\n" },
			{ .name = "A comment after the value", .bytes = "[Admin]\nEnabled=false ; off for now\n" },
			{ .name = "A quoted value", .bytes = "[Admin]\nEnabled=\"false\"\n" },
			{ .name = "CRLF", .bytes = "[Admin]\r\nEnabled=false\r\n" },
			{ .name = "No final newline", .bytes = "[Admin]\nEnabled=false" },
			{ .name = "Two CRs before the LF", .bytes = "[Admin]\nEnabled=false\r\r\n" },
			{ .name = "A mark before a comment", .bytes = "\xEF\xBB\xBF; c\n[Admin]\nEnabled=false\n" },
		};

		// Loader inis: the last extension of the file name swapped for ".ini"
		constexpr PathCase LOADER_INI_CASES[] = {
			{ .path = "C:\\Games\\SimCity 4\\Plugins\\SC4AutoSave.dll", .expected = "C:\\Games\\SimCity 4\\Plugins\\SC4AutoSave.ini" },
			{ .path = "C:\\Plugins\\memo.submenus.dll", .expected = "C:\\Plugins\\memo.submenus.ini" },
			{ .path = "C:\\Plugins\\Probe.DLL", .expected = "C:\\Plugins\\Probe.ini" },
			{ .path = "C:\\My.Games\\Plugins\\Probe.dll", .expected = "C:\\My.Games\\Plugins\\Probe.ini" },
			{ .path = "C:\\My.Games\\Plugins\\NoExtension", .expected = "C:\\My.Games\\Plugins\\NoExtension.ini" },
			{ .path = "C:/My.Games/Plugins/NoExtension", .expected = "C:/My.Games/Plugins/NoExtension.ini" },
			{ .path = "C:/Plugins/Probe.dll", .expected = "C:/Plugins/Probe.ini" },
			{ .path = "C:\\My.Games/Plugins\\Probe", .expected = "C:\\My.Games/Plugins\\Probe.ini" },
			{ .path = "C:\\Plugins\\Probe.", .expected = "C:\\Plugins\\Probe.ini" },
			{ .path = "Probe.dll", .expected = "Probe.ini" },
			{ .path = "Probe", .expected = "Probe.ini" },
			{ .path = "C:\\Users\\J\xC3\xBC" "rgen\\Plugins\\Pr\xC3\xB6" "be.dll", .expected = "C:\\Users\\J\xC3\xBC" "rgen\\Plugins\\Pr\xC3\xB6" "be.ini" },
		};

		// sc4pac's copies: the last extension of the file name swapped for "_sc4pacnew.ini"
		constexpr PathCase PACNEW_CASES[] = {
			{ .path = "C:\\Games\\SimCity 4\\Plugins\\SC4AutoSave.ini", .expected = "C:\\Games\\SimCity 4\\Plugins\\SC4AutoSave_sc4pacnew.ini" },
			{ .path = "C:\\Plugins\\memo.submenus.ini", .expected = "C:\\Plugins\\memo.submenus_sc4pacnew.ini" },
			{ .path = "C:\\My.Games\\Plugins\\NoExtension", .expected = "C:\\My.Games\\Plugins\\NoExtension_sc4pacnew.ini" },
			{ .path = "C:/Plugins/Probe.INI", .expected = "C:/Plugins/Probe_sc4pacnew.ini" },
		};

		// Every DLL of 6.5's needed-by list, as the sc4pac channels name them
		constexpr std::string_view NEEDED_DLLS[] = {
			"NAM.dll",
			"memo.submenus.dll",
			"SC4ResourceLoadingHooks.dll",
			"memo.transparent-texture-fix.dll",
			"SC4CustomOrdinanceHost.dll",
			"SC4MoreBuildingStyles.dll",
			"SC4QueryUIHooks.dll",
			"SC4RenderServices.dll",
			"SC4LuaExtensions.dll",
			"CustomBudgetDepartments.dll",
			"SC4SIM.dll",
			"memo.lua-sandbox.dll",
			"SC4LegalizeGamblingUpgrade.dll",
			"scvk.dll",
			"SCD3D11.dll",
		};

		// The em dash in UTF-8, which no text of the plugin holds
		constexpr std::string_view EM_DASH = "\xE2\x80\x94";
	}

	//// Private Functions

	namespace
	{
		SwitchFiles::SwitchFiles(SwitchFacts const& filesNow) : facts(filesNow)
		{
		}

		bool SwitchFiles::IsHeldNow(std::string_view targetPath, PendingEdit const& edit)
		{
			if (!IsSameName(targetPath, facts.loaderIniPath, NameMatch::IgnoringCase))
			{
				return false;
			}

			return IsSwitchEditHeld(edit, facts);
		}

		/** The probe DLL's facts with nothing on disk beside it. */
		SwitchFacts MakeFacts(DllState state)
		{
			SwitchFacts facts;
			facts.dllPath = PROBE_DLL;
			facts.loaderIniPath = PROBE_INI;
			facts.isLoaded = state == DllState::Loaded;
			return facts;
		}

		/** The probe DLL's facts with its loader ini holding bytes. */
		SwitchFacts MakeFactsWithIni(DllState state, std::string_view iniBytes)
		{
			SwitchFacts facts = MakeFacts(state);
			facts.hasLoaderIni = true;
			facts.loaderIniBytes = iniBytes;
			return facts;
		}

		/** The probe DLL's facts without a loader ini, with sc4pac's copy holding bytes. */
		SwitchFacts MakeFactsWithPacnew(DllState state, std::string_view pacnewBytes)
		{
			SwitchFacts facts = MakeFacts(state);
			facts.hasPacnew = true;
			facts.pacnewBytes = pacnewBytes;
			return facts;
		}

		/** An edit with the rules most rows have: names ignoring case, comments dropped. */
		PendingEdit MakeEdit(std::string_view section, std::string_view key, std::string_view value)
		{
			PendingEdit edit;
			edit.section = section;
			edit.key = key;
			edit.value = value;
			return edit;
		}

		/**
		 * An item for the probe's loader ini with edits, nothing created and no creation
		 * asked for.
		 */
		PendingItem MakeItem(CreationSource source, std::vector<PendingEdit> const& edits)
		{
			PendingItem item;
			item.targetPath = PROBE_INI;
			item.dllPath = PROBE_DLL;
			item.source = source;
			item.edits = edits;
			return item;
		}

		/** A source's name, for descriptions. */
		std::string_view NameSource(CreationSource source)
		{
			switch (source)
			{
			case CreationSource::None:
				return "None";

			case CreationSource::Pacnew:
				return "Pacnew";

			case CreationSource::Declaration:
				return "Declaration";

			case CreationSource::Edits:
				return "Edits";
			}

			return "?";
		}

		/**
		 * Edits as "Section/Key=Value|", with their rules where they are not the switch's own,
		 * so lists compare as text.
		 */
		std::string DescribeEdits(std::vector<PendingEdit> const& edits)
		{
			std::string description;
			for (PendingEdit const& edit : edits)
			{
				description.append(edit.section);
				description.push_back('/');
				description.append(edit.key);
				description.push_back('=');
				description.append(edit.value);
				if (edit.match == NameMatch::WithCase)
				{
					description.append(" [WithCase]");
				}

				if (edit.comments == CommentsAfterValues::Keep)
				{
					description.append(" [Keep]");
				}

				description.push_back('|');
			}

			return description;
		}

		/** Every field of an item on one line, so two items compare as text. */
		std::string DescribeItem(PendingItem const& item)
		{
			std::string description = item.targetPath;
			description.append(" < ");
			description.append(item.dllPath);
			description.append(": ");
			description.append(NameSource(item.source));
			if (item.isCreationRequested)
			{
				description.append(", requested");
			}

			description.append("; create {");
			description.append(DescribeEdits(item.createdKeys));
			description.append("} required {");
			description.append(DescribeEdits(item.requiredKeys));
			description.append("} edit {");
			description.append(DescribeEdits(item.edits));
			description.push_back('}');
			return description;
		}

		/**
		 * The description of the probe's item with one switch edit, as PlanSwitch queues
		 * it.
		 */
		std::string DescribeQueuedSwitch(CreationSource source, std::string_view value)
		{
			return DescribeItem(MakeItem(source, { MakeEdit("Admin", "Enabled", value) }));
		}

		/** The description of a queue's items, one a line, "(empty)" for none. */
		std::string DescribeQueue(PendingWrites const& queue)
		{
			if (queue.IsEmpty())
			{
				return "(empty)";
			}

			std::string description;
			for (PendingItem const& item : queue.GetItems())
			{
				description.append(DescribeItem(item));
				description.push_back('\n');
			}

			return description;
		}

		/** Checks a plan writes these bytes now and queues nothing. */
		void CheckWriteNow(TestRun& run, SwitchPlan const& plan, std::string_view expected)
		{
			CHECK_EQUAL(run, plan.write, SwitchWrite::WriteNow);
			CHECK_EQUAL(run, plan.refusal, SwitchRefusal::None);
			CHECK_EQUAL(run, plan.newBytes, expected);
			CHECK_EQUAL(run, DescribeItem(plan.item), DescribeItem(PendingItem()));
		}

		/** Checks a plan queues the probe's switch from a source and writes nothing now. */
		void CheckQueued(TestRun& run, SwitchPlan const& plan, CreationSource source, bool shouldBeOn)
		{
			CHECK_EQUAL(run, plan.write, SwitchWrite::Queue);
			CHECK_EQUAL(run, plan.refusal, SwitchRefusal::None);
			CHECK_EQUAL(run, plan.newBytes, "");
			CHECK_EQUAL(run, DescribeItem(plan.item), DescribeQueuedSwitch(source, shouldBeOn ? "true" : "false"));
		}

		/** Checks a plan refuses for a reason and writes and queues nothing. */
		void CheckRefused(TestRun& run, SwitchPlan const& plan, SwitchRefusal refusal)
		{
			CHECK_EQUAL(run, plan.write, SwitchWrite::Refused);
			CHECK_EQUAL(run, plan.refusal, refusal);
			CHECK_EQUAL(run, plan.newBytes, "");
			CHECK_EQUAL(run, DescribeItem(plan.item), DescribeItem(PendingItem()));
		}

		/** Starts a case named after a group and a case of it. */
		void BeginNamedCase(TestRun& run, std::string_view group, std::string_view name)
		{
			std::string caseName(group);
			caseName.append(": ");
			caseName.append(name);
			run.BeginCase(caseName);
		}

		/** The loader ini path and sc4pac's copy's path (6.3, 6.5). */
		void TestPaths(TestRun& run)
		{
			for (PathCase const& pathCase : LOADER_INI_CASES)
			{
				BeginNamedCase(run, "LoaderIniPathOf", pathCase.path);
				CHECK_EQUAL(run, LoaderIniPathOf(pathCase.path), pathCase.expected);
			}

			for (PathCase const& pathCase : PACNEW_CASES)
			{
				BeginNamedCase(run, "PacnewPathOf", pathCase.path);
				CHECK_EQUAL(run, PacnewPathOf(pathCase.path), pathCase.expected);
			}

			run.BeginCase("PacnewPathOf: of a DLL's loader ini");
			CHECK_EQUAL(run, PacnewPathOf(LoaderIniPathOf(PROBE_DLL)), "C:\\My.Games\\SimCity 4\\Plugins\\Probe_sc4pacnew.ini");
		}

		/** Values of [Admin] Enabled read by the game's rule, which IsSwitchValueOn reuses. */
		void TestSwitchValues(TestRun& run)
		{
			for (ValueCase const& valueCase : VALUE_CASES)
			{
				BeginNamedCase(run, "IsSwitchValueOn", valueCase.name);
				CHECK_EQUAL(run, IsSwitchValueOn(valueCase.value), valueCase.isOn);

				// A loader ini built another way than IsSwitchValueOn builds its own, LF endings and
				// a comment line first, must agree wherever it can hold the value whole: a CR or LF
				// in the value would be read as an ending there
				if (valueCase.value.find_first_of("\r\n") == std::string_view::npos)
				{
					std::string file = "; Probe\n[Admin]\nEnabled=";
					file.append(valueCase.value);
					file.push_back('\n');
					CHECK_EQUAL(run, IsEnabledForGame(file), valueCase.isOn);
				}
			}

			// The value the editor reads from each file must give the game's own answer
			for (GameFileCase const& fileCase : GAME_FILE_CASES)
			{
				BeginNamedCase(run, "IsSwitchValueOn agrees with IsEnabledForGame", fileCase.name);
				IniDocument document;
				IniRefusal refusal = IniRefusal::None;
				if (!CHECK(run, document.Load(fileCase.bytes, refusal)))
				{
					continue;
				}

				IniKeyLookup const lookup = document.FindKey(SWITCH_SECTION, SWITCH_KEY, NameMatch::IgnoringCase);
				CHECK_EQUAL(run, lookup.state, IniKeyState::Found);
				CHECK_EQUAL(run, IsSwitchValueOn(lookup.value), IsEnabledForGame(fileCase.bytes));
			}
		}

		/** The switch edit itself, and which edits count as one. */
		void TestSwitchEdits(TestRun& run)
		{
			run.BeginCase("MakeSwitchEdit: off");
			PendingEdit const off = MakeSwitchEdit(false);
			CHECK_EQUAL(run, off.section, "Admin");
			CHECK_EQUAL(run, off.key, "Enabled");
			CHECK_EQUAL(run, off.value, "false");
			CHECK_EQUAL(run, off.match, NameMatch::IgnoringCase);
			CHECK_EQUAL(run, off.comments, CommentsAfterValues::Drop);
			CHECK(run, !IsSwitchValueOn(off.value));

			run.BeginCase("MakeSwitchEdit: on");
			PendingEdit const on = MakeSwitchEdit(true);
			CHECK_EQUAL(run, DescribeEdits({ on }), "Admin/Enabled=true|");
			CHECK_EQUAL(run, on.match, NameMatch::IgnoringCase);
			CHECK_EQUAL(run, on.comments, CommentsAfterValues::Drop);
			CHECK(run, IsSwitchValueOn(on.value));

			run.BeginCase("IsSwitchEdit: names in any case");
			CHECK(run, IsSwitchEdit(on));
			CHECK(run, IsSwitchEdit(MakeEdit("admin", "ENABLED", "0")));
			CHECK(run, IsSwitchEdit(MakeEdit("ADMIN", "enabled", "")));

			run.BeginCase("IsSwitchEdit: other sections and keys");
			CHECK(run, !IsSwitchEdit(MakeEdit("Admin", "Enable", "false")));
			CHECK(run, !IsSwitchEdit(MakeEdit("Admins", "Enabled", "false")));
			CHECK(run, !IsSwitchEdit(MakeEdit("Probe", "Enabled", "false")));
			CHECK(run, !IsSwitchEdit(MakeEdit("Admin", "LogLevel", "debug")));
		}

		/** Which copies of sc4pac's file a missing loader ini can be made from (6.5). */
		void TestUsableCopies(TestRun& run)
		{
			for (UsableCase const& usableCase : USABLE_CASES)
			{
				BeginNamedCase(run, "IsPacnewUsable", usableCase.name);
				CHECK_EQUAL(run, IsPacnewUsable(usableCase.bytes), usableCase.isUsable);
			}

			// The editor reads no file over 1 MiB
			run.BeginCase("IsPacnewUsable: over 1 MiB");
			std::string large = "[Admin]\nEnabled=true\n";
			large.resize(MAXIMUM_INI_BYTES + 1, ';');
			CHECK(run, !IsPacnewUsable(large));
			large.resize(MAXIMUM_INI_BYTES);
			CHECK(run, IsPacnewUsable(large));
		}

		/** 6.5's table: what each switch writes, and when. */
		void TestPlanTable(TestRun& run)
		{
			// Off or on, DLL loaded, ini exists: at Accept, in place. The same file of a DLL
			// that is not loaded is queued instead, as an edit in place at the close.
			for (WriteCase const& writeCase : WRITE_CASES)
			{
				BeginNamedCase(run, "PlanSwitch, loaded", writeCase.name);
				SwitchPlan const loaded = PlanSwitch(MakeFactsWithIni(DllState::Loaded, writeCase.bytes), writeCase.shouldBeOn);
				CheckWriteNow(run, loaded, writeCase.expected);
				CHECK_EQUAL(run, IsEnabledForGame(loaded.newBytes), writeCase.shouldBeOn);

				BeginNamedCase(run, "PlanSwitch, not loaded", writeCase.name);
				CheckQueued(run, PlanSwitch(MakeFactsWithIni(DllState::NotLoaded, writeCase.bytes), writeCase.shouldBeOn), CreationSource::None, writeCase.shouldBeOn);
			}

			// Off or on, no ini: a queued creation, from _sc4pacnew when there is one (a bare
			// [Admin] file breaks SC4AutoSave once on again), else from the edit alone, whether
			// the DLL is loaded or not, as creating a file would wake the watcher
			for (DllState const state : { DllState::Loaded, DllState::NotLoaded })
			{
				for (bool const shouldBeOn : { false, true })
				{
					std::string_view const name = shouldBeOn ? "on" : "off";
					BeginNamedCase(run, state == DllState::Loaded ? "PlanSwitch, loaded, no ini" : "PlanSwitch, not loaded, no ini", name);
					CheckQueued(run, PlanSwitch(MakeFacts(state), shouldBeOn), CreationSource::Edits, shouldBeOn);

					BeginNamedCase(run, state == DllState::Loaded ? "PlanSwitch, loaded, only _sc4pacnew" : "PlanSwitch, not loaded, only _sc4pacnew", name);
					CheckQueued(run, PlanSwitch(MakeFactsWithPacnew(state, SETTINGS_PACNEW), shouldBeOn), CreationSource::Pacnew, shouldBeOn);
				}
			}

			// A copy no file can be made from is no refusal: the switch is queued from the edit
			// alone, as a creation from the copy would fail at every close (decision 3 of plan
			// step 5's fixes). A usable one, however odd, is the creation's source.
			for (UsableCase const& usableCase : USABLE_CASES)
			{
				for (bool const shouldBeOn : { false, true })
				{
					BeginNamedCase(run, shouldBeOn ? "PlanSwitch, no ini, a copy, on" : "PlanSwitch, no ini, a copy, off", usableCase.name);
					CheckQueued(run, PlanSwitch(MakeFactsWithPacnew(DllState::Loaded, usableCase.bytes), shouldBeOn), usableCase.isUsable ? CreationSource::Pacnew : CreationSource::Edits, shouldBeOn);
				}
			}

			run.BeginCase("PlanSwitch: a copy over 1 MiB gives way to the edit alone");
			std::string largeCopy = "[Admin]\nEnabled=true\n";
			largeCopy.resize(MAXIMUM_INI_BYTES + 1, ';');
			CheckQueued(run, PlanSwitch(MakeFactsWithPacnew(DllState::Loaded, largeCopy), false), CreationSource::Edits, false);

			// A file that gives what is wanted already, cleanly, needs no write: the item goes to
			// the queue, whose merge drops it, which is how a switch waiting there is undone
			for (HeldCase const& heldCase : HELD_CASES)
			{
				for (DllState const state : { DllState::Loaded, DllState::NotLoaded })
				{
					BeginNamedCase(run, state == DllState::Loaded ? "PlanSwitch, loaded, nothing to write" : "PlanSwitch, not loaded, nothing to write", heldCase.name);
					SwitchFacts const facts = MakeFactsWithIni(state, heldCase.bytes);
					SwitchPlan const plan = PlanSwitch(facts, heldCase.shouldBeOn);
					CheckQueued(run, plan, CreationSource::None, heldCase.shouldBeOn);

					SwitchFiles files(facts);
					PendingWrites queue;
					CHECK(run, queue.Add(plan.item, files));
					CHECK_EQUAL(run, DescribeQueue(queue), "(empty)");
				}
			}

			// Switched off and on again in one session, a loaded DLL's file is written both
			// times and ends as it began
			run.BeginCase("PlanSwitch: off and on again in one session, loaded");
			std::string const original = "[Admin]\r\nEnabled=true\r\n";
			SwitchPlan const offPlan = PlanSwitch(MakeFactsWithIni(DllState::Loaded, original), false);
			CheckWriteNow(run, offPlan, "[Admin]\r\nEnabled=false\r\n");
			SwitchPlan const onPlan = PlanSwitch(MakeFactsWithIni(DllState::Loaded, offPlan.newBytes), true);
			CheckWriteNow(run, onPlan, original);
		}

		/** Every refusal, in each direction, for a DLL loaded or not. */
		void TestRefusals(TestRun& run)
		{
			for (RefusalCase const& refusalCase : REFUSAL_CASES)
			{
				for (DllState const state : { DllState::Loaded, DllState::NotLoaded })
				{
					BeginNamedCase(run, state == DllState::Loaded ? "PlanSwitch refuses, loaded" : "PlanSwitch refuses, not loaded", refusalCase.name);
					CheckRefused(run, PlanSwitch(MakeFactsWithIni(state, refusalCase.bytes), false), refusalCase.refusal);
					CheckRefused(run, PlanSwitch(MakeFactsWithIni(state, refusalCase.bytes), true), refusalCase.refusal);
				}
			}

			for (ReadBackCase const& readBackCase : READ_BACK_CASES)
			{
				for (DllState const state : { DllState::Loaded, DllState::NotLoaded })
				{
					BeginNamedCase(run, state == DllState::Loaded ? "PlanSwitch refuses what would not read back, loaded" : "PlanSwitch refuses what would not read back, not loaded", readBackCase.name);
					CheckRefused(run, PlanSwitch(MakeFactsWithIni(state, readBackCase.bytes), readBackCase.shouldBeOn), SwitchRefusal::NotReadBack);
				}
			}

			// A file over the editor's limit cannot be read at all
			run.BeginCase("PlanSwitch refuses: over 1 MiB");
			std::string tooLarge = "[Admin]\nEnabled=true\n";
			tooLarge.resize(MAXIMUM_INI_BYTES + 1, ';');
			CheckRefused(run, PlanSwitch(MakeFactsWithIni(DllState::Loaded, tooLarge), false), SwitchRefusal::Unreadable);

			// A file at the limit loads, but [Admin] appended would take it over, so the edit
			// would not load back
			run.BeginCase("PlanSwitch refuses: a file at 1 MiB that the switch would grow");
			std::string full = "[Probe]\nLevel=";
			full.resize(MAXIMUM_INI_BYTES - 1, '1');
			full.push_back('\n');
			CHECK_EQUAL(run, full.size(), MAXIMUM_INI_BYTES);
			CheckRefused(run, PlanSwitch(MakeFactsWithIni(DllState::Loaded, full), false), SwitchRefusal::NotReadBack);

			// The same file switched on needs no write, so it is not refused
			run.BeginCase("PlanSwitch: that file switched on needs no write");
			CheckQueued(run, PlanSwitch(MakeFactsWithIni(DllState::Loaded, full), true), CreationSource::None, true);
		}

		/**
		 * Switches merged in the queue as each Accept adds them (6.3, G10), with the files
		 * answering through IsSwitchEditHeld: every sequence ends where the player left it.
		 */
		void TestMerging(TestRun& run)
		{
			// A DLL added after the start, so not loaded, and on by its ini
			run.BeginCase("Merging: off then on leaves no item");
			SwitchFacts const notLoadedOn = MakeFactsWithIni(DllState::NotLoaded, "[Admin]\nEnabled=true\n");
			SwitchFiles notLoadedOnFiles(notLoadedOn);
			PendingWrites offOn;
			CHECK(run, offOn.Add(PlanSwitch(notLoadedOn, false).item, notLoadedOnFiles));
			CHECK_EQUAL(run, DescribeQueue(offOn), DescribeQueuedSwitch(CreationSource::None, "false") + "\n");
			CHECK(run, !IsOnAtNextStart(notLoadedOn, &offOn.GetItems().front()));
			CHECK(run, offOn.Add(PlanSwitch(notLoadedOn, true).item, notLoadedOnFiles));
			CHECK_EQUAL(run, DescribeQueue(offOn), "(empty)");
			CHECK(run, IsOnAtNextStart(notLoadedOn, nullptr));

			// A DLL its ini keeps off, so not loaded
			run.BeginCase("Merging: on then off leaves no item");
			SwitchFacts const notLoadedOff = MakeFactsWithIni(DllState::NotLoaded, "[Admin]\nEnabled=false\n");
			SwitchFiles notLoadedOffFiles(notLoadedOff);
			PendingWrites onOff;
			CHECK(run, onOff.Add(PlanSwitch(notLoadedOff, true).item, notLoadedOffFiles));
			CHECK_EQUAL(run, DescribeQueue(onOff), DescribeQueuedSwitch(CreationSource::None, "true") + "\n");
			CHECK(run, IsOnAtNextStart(notLoadedOff, &onOff.GetItems().front()));
			CHECK(run, onOff.Add(PlanSwitch(notLoadedOff, false).item, notLoadedOffFiles));
			CHECK_EQUAL(run, DescribeQueue(onOff), "(empty)");
			CHECK(run, !IsOnAtNextStart(notLoadedOff, nullptr));

			// Off at a not-loaded DLL, then at a later Accept on again, then off once more: the
			// queue follows each time and ends off
			run.BeginCase("Merging: off at a not-loaded DLL, then on again, then off");
			PendingWrites offOnOff;
			CHECK(run, offOnOff.Add(PlanSwitch(notLoadedOn, false).item, notLoadedOnFiles));
			CHECK(run, offOnOff.Add(PlanSwitch(notLoadedOn, true).item, notLoadedOnFiles));
			CHECK_EQUAL(run, DescribeQueue(offOnOff), "(empty)");
			CHECK(run, offOnOff.Add(PlanSwitch(notLoadedOn, false).item, notLoadedOnFiles));
			CHECK_EQUAL(run, DescribeQueue(offOnOff), DescribeQueuedSwitch(CreationSource::None, "false") + "\n");

			// A DLL without an ini: switched off, a creation from the edit alone waits; switched
			// on again, it is simply not made (G9: no file is ever deleted)
			for (DllState const state : { DllState::Loaded, DllState::NotLoaded })
			{
				run.BeginCase(state == DllState::Loaded ? "Merging: a creation then on removes it, loaded" : "Merging: a creation then on removes it, not loaded");
				SwitchFacts const missing = MakeFacts(state);
				SwitchFiles missingFiles(missing);
				PendingWrites creation;
				CHECK(run, creation.Add(PlanSwitch(missing, false).item, missingFiles));
				CHECK_EQUAL(run, DescribeQueue(creation), DescribeQueuedSwitch(CreationSource::Edits, "false") + "\n");
				CHECK(run, !IsOnAtNextStart(missing, &creation.GetItems().front()));
				CHECK(run, creation.Add(PlanSwitch(missing, true).item, missingFiles));
				CHECK_EQUAL(run, DescribeQueue(creation), "(empty)");
				CHECK(run, IsOnAtNextStart(missing, nullptr));
			}

			// The same from sc4pac's copy, which holds the mod's settings and no [Admin]
			run.BeginCase("Merging: a creation from _sc4pacnew then on removes it");
			SwitchFacts const pacnew = MakeFactsWithPacnew(DllState::Loaded, SETTINGS_PACNEW);
			SwitchFiles pacnewFiles(pacnew);
			PendingWrites pacnewCreation;
			CHECK(run, pacnewCreation.Add(PlanSwitch(pacnew, false).item, pacnewFiles));
			CHECK_EQUAL(run, DescribeQueue(pacnewCreation), DescribeQueuedSwitch(CreationSource::Pacnew, "false") + "\n");
			CHECK(run, !IsOnAtNextStart(pacnew, &pacnewCreation.GetItems().front()));
			CHECK(run, pacnewCreation.Add(PlanSwitch(pacnew, true).item, pacnewFiles));
			CHECK_EQUAL(run, DescribeQueue(pacnewCreation), "(empty)");
			CHECK(run, IsOnAtNextStart(pacnew, nullptr));

			// A copy whose [Admin] hides behind a mark gives no file the switch works in, so off
			// is a creation from the edit alone, and on again removes it: without an ini the DLL
			// loads, as the copy's hidden off would not stop it either
			run.BeginCase("Merging: a creation past a marked copy then on removes it");
			SwitchFacts const marked = MakeFactsWithPacnew(DllState::Loaded, MARKED_OFF_PACNEW);
			SwitchFiles markedFiles(marked);
			PendingWrites markedCreation;
			CHECK(run, markedCreation.Add(PlanSwitch(marked, false).item, markedFiles));
			CHECK_EQUAL(run, DescribeQueue(markedCreation), DescribeQueuedSwitch(CreationSource::Edits, "false") + "\n");
			CHECK(run, !IsOnAtNextStart(marked, &markedCreation.GetItems().front()));
			CHECK(run, markedCreation.Add(PlanSwitch(marked, true).item, markedFiles));
			CHECK_EQUAL(run, DescribeQueue(markedCreation), "(empty)");
			CHECK(run, IsOnAtNextStart(marked, nullptr));

			// A copy that ships the DLL off: off must still make the file, as without an ini the
			// DLL loads; on again leaves the creation with on, which the copy alone would not give
			run.BeginCase("Merging: a creation from a copy that is off, then on");
			SwitchFacts const offCopy = MakeFactsWithPacnew(DllState::Loaded, OFF_PACNEW);
			SwitchFiles offCopyFiles(offCopy);
			PendingWrites offCopyCreation;
			CHECK(run, offCopyCreation.Add(PlanSwitch(offCopy, false).item, offCopyFiles));
			CHECK_EQUAL(run, DescribeQueue(offCopyCreation), DescribeQueuedSwitch(CreationSource::Pacnew, "false") + "\n");
			CHECK(run, offCopyCreation.Add(PlanSwitch(offCopy, true).item, offCopyFiles));
			CHECK_EQUAL(run, DescribeQueue(offCopyCreation), DescribeQueuedSwitch(CreationSource::Pacnew, "true") + "\n");
			CHECK(run, IsOnAtNextStart(offCopy, &offCopyCreation.GetItems().front()));

			// A loaded DLL whose switch off could not be written at the start stays queued; the
			// box shows it off, and ticking it on needs no write, which undoes the queued one
			run.BeginCase("Merging: a loaded DLL's queued switch undone without a write");
			SwitchFacts const loadedOn = MakeFactsWithIni(DllState::Loaded, "[Admin]\nEnabled=true\n");
			SwitchFiles loadedOnFiles(loadedOn);
			PendingWrites failed;
			CHECK(run, failed.Add(MakeItem(CreationSource::None, { MakeSwitchEdit(false) }), loadedOnFiles));
			CHECK(run, !IsOnAtNextStart(loadedOn, &failed.GetItems().front()));
			SwitchPlan const undo = PlanSwitch(loadedOn, true);
			CHECK_EQUAL(run, undo.write, SwitchWrite::Queue);
			CHECK(run, failed.Add(undo.item, loadedOnFiles));
			CHECK_EQUAL(run, DescribeQueue(failed), "(empty)");

			// A switch never drops an edit of another key queued for the same file
			run.BeginCase("Merging: a settings edit in the loader ini stays when the switch goes");
			PendingWrites settings;
			CHECK(run, settings.Add(MakeItem(CreationSource::None, { MakeEdit("Probe", "Level", "2"), MakeSwitchEdit(false) }), notLoadedOnFiles));
			CHECK(run, settings.Add(PlanSwitch(notLoadedOn, true).item, notLoadedOnFiles));
			CHECK_EQUAL(run, DescribeQueue(settings), DescribeItem(MakeItem(CreationSource::None, { MakeEdit("Probe", "Level", "2") })) + "\n");
		}

		/** What the box shows: the game's choice at the next start. */
		void TestNextStart(TestRun& run)
		{
			run.BeginCase("IsOnAtNextStart: the loader ini by the game's rule");
			CHECK(run, IsOnAtNextStart(MakeFactsWithIni(DllState::Loaded, "[Admin]\nEnabled=true\n"), nullptr));
			CHECK(run, !IsOnAtNextStart(MakeFactsWithIni(DllState::NotLoaded, "[Admin]\nEnabled=FALSE\n"), nullptr));
			CHECK(run, !IsOnAtNextStart(MakeFactsWithIni(DllState::NotLoaded, "[Admin]\r\nEnabled=0\r\n"), nullptr));
			CHECK(run, IsOnAtNextStart(MakeFactsWithIni(DllState::Loaded, "[Admin]\nEnabled=false ; note\n"), nullptr));
			CHECK(run, IsOnAtNextStart(MakeFactsWithIni(DllState::Loaded, "\xEF\xBB\xBF[Admin]\nEnabled=false\n"), nullptr));
			CHECK(run, IsOnAtNextStart(MakeFactsWithIni(DllState::Loaded, "[Probe]\nLevel=1\n"), nullptr));

			run.BeginCase("IsOnAtNextStart: no ini and none coming loads the DLL");
			CHECK(run, IsOnAtNextStart(MakeFacts(DllState::Loaded), nullptr));
			CHECK(run, IsOnAtNextStart(MakeFactsWithPacnew(DllState::Loaded, OFF_PACNEW), nullptr));

			run.BeginCase("IsOnAtNextStart: a queued switch decides over the ini");
			PendingItem const queuedOff = MakeItem(CreationSource::None, { MakeSwitchEdit(false) });
			PendingItem const queuedOn = MakeItem(CreationSource::None, { MakeSwitchEdit(true) });
			CHECK(run, !IsOnAtNextStart(MakeFactsWithIni(DllState::Loaded, "[Admin]\nEnabled=true\n"), &queuedOff));
			CHECK(run, IsOnAtNextStart(MakeFactsWithIni(DllState::NotLoaded, "[Admin]\nEnabled=false\n"), &queuedOn));

			run.BeginCase("IsOnAtNextStart: a queued switch decides over a missing ini and its copy");
			CHECK(run, !IsOnAtNextStart(MakeFacts(DllState::Loaded), &queuedOff));
			CHECK(run, IsOnAtNextStart(MakeFactsWithPacnew(DllState::NotLoaded, OFF_PACNEW), &queuedOn));

			// A queued value is read by the game's rule like any other, and the last switch
			// edit is the one written
			run.BeginCase("IsOnAtNextStart: the last queued switch edit, by the game's rule");
			PendingItem const twoSwitches = MakeItem(CreationSource::None, { MakeEdit("Admin", "Enabled", "true"), MakeEdit("Probe", "Level", "2"), MakeEdit("ADMIN", "enabled", "0") });
			CHECK(run, !IsOnAtNextStart(MakeFactsWithIni(DllState::Loaded, "[Admin]\nEnabled=true\n"), &twoSwitches));
			PendingItem const dirtyOff = MakeItem(CreationSource::None, { MakeEdit("Admin", "Enabled", "false ; note") });
			CHECK(run, IsOnAtNextStart(MakeFactsWithIni(DllState::Loaded, "[Admin]\nEnabled=false\n"), &dirtyOff));

			// A queued item without a switch, for a settings edit: the ini decides when there
			// is one, else a creation from sc4pac's copy brings that copy's [Admin] Enabled
			run.BeginCase("IsOnAtNextStart: a queued settings edit leaves the ini to decide");
			PendingItem const settingsEdit = MakeItem(CreationSource::None, { MakeEdit("Probe", "Level", "2") });
			CHECK(run, !IsOnAtNextStart(MakeFactsWithIni(DllState::NotLoaded, "[Admin]\nEnabled=false\n"), &settingsEdit));
			CHECK(run, IsOnAtNextStart(MakeFactsWithIni(DllState::Loaded, "[Admin]\nEnabled=true\n"), &settingsEdit));

			run.BeginCase("IsOnAtNextStart: a queued creation from _sc4pacnew takes its Enabled");
			PendingItem const pacnewCreation = MakeItem(CreationSource::Pacnew, { MakeEdit("Probe", "Level", "2") });
			CHECK(run, !IsOnAtNextStart(MakeFactsWithPacnew(DllState::Loaded, OFF_PACNEW), &pacnewCreation));
			CHECK(run, IsOnAtNextStart(MakeFactsWithPacnew(DllState::Loaded, SETTINGS_PACNEW), &pacnewCreation));
			CHECK(run, IsOnAtNextStart(MakeFacts(DllState::Loaded), &pacnewCreation));

			// A copy no file is made from leaves the DLL without an ini, so on
			run.BeginCase("IsOnAtNextStart: a queued creation from a copy that is not usable");
			CHECK(run, IsOnAtNextStart(MakeFactsWithPacnew(DllState::Loaded, MARKED_OFF_PACNEW), &pacnewCreation));
			CHECK(run, IsOnAtNextStart(MakeFactsWithPacnew(DllState::Loaded, "\xFF\xFE[\0A\0]\0"sv), &pacnewCreation));

			// One the game itself reads as off, which the editor refuses for its NUL: no file is
			// made from it, so the DLL still loads
			std::string_view const offWithNul = "[Admin]\nEnabled=false\n\0"sv;
			CHECK(run, !IsEnabledForGame(offWithNul));
			CHECK(run, IsOnAtNextStart(MakeFactsWithPacnew(DllState::Loaded, offWithNul), &pacnewCreation));
			CHECK(run, IsSwitchEditHeld(MakeSwitchEdit(true), MakeFactsWithPacnew(DllState::Loaded, offWithNul)));

			run.BeginCase("IsOnAtNextStart: a queued creation from anything else loads the DLL");
			PendingItem const editsCreation = MakeItem(CreationSource::Edits, { MakeEdit("Probe", "Level", "2") });
			PendingItem const declarationCreation = MakeItem(CreationSource::Declaration, { MakeEdit("Probe", "Level", "2") });
			CHECK(run, IsOnAtNextStart(MakeFactsWithPacnew(DllState::Loaded, OFF_PACNEW), &editsCreation));
			CHECK(run, IsOnAtNextStart(MakeFactsWithPacnew(DllState::Loaded, OFF_PACNEW), &declarationCreation));
		}

		/** Whether a switch edit changes nothing, as the queue's TargetFileState asks. */
		void TestHeldSwitches(TestRun& run)
		{
			run.BeginCase("IsSwitchEditHeld: an ini that reads as on");
			SwitchFacts const on = MakeFactsWithIni(DllState::Loaded, "[Admin]\nEnabled=true\n");
			CHECK(run, IsSwitchEditHeld(MakeSwitchEdit(true), on));
			CHECK(run, !IsSwitchEditHeld(MakeSwitchEdit(false), on));
			CHECK(run, IsSwitchEditHeld(MakeEdit("Admin", "Enabled", "1"), on));

			run.BeginCase("IsSwitchEditHeld: an ini that reads as off");
			SwitchFacts const off = MakeFactsWithIni(DllState::NotLoaded, "[ADMIN]\r\nenabled = 0\r\n");
			CHECK(run, IsSwitchEditHeld(MakeSwitchEdit(false), off));
			CHECK(run, !IsSwitchEditHeld(MakeSwitchEdit(true), off));
			CHECK(run, IsSwitchEditHeld(MakeEdit("admin", "ENABLED", "FALSE"), off));

			// "false ; note" reads as on to the game, so on changes nothing the game sees
			run.BeginCase("IsSwitchEditHeld: a dirty value read by the game's rule");
			SwitchFacts const dirty = MakeFactsWithIni(DllState::NotLoaded, "[Admin]\nEnabled=false ; note\n");
			CHECK(run, IsSwitchEditHeld(MakeSwitchEdit(true), dirty));
			CHECK(run, !IsSwitchEditHeld(MakeSwitchEdit(false), dirty));

			run.BeginCase("IsSwitchEditHeld: a missing ini reads as on");
			SwitchFacts const missing = MakeFacts(DllState::Loaded);
			CHECK(run, IsSwitchEditHeld(MakeSwitchEdit(true), missing));
			CHECK(run, !IsSwitchEditHeld(MakeSwitchEdit(false), missing));

			// Without an ini the DLL loads, so off is never held, whatever the copy says. An
			// earlier version held off for a copy that is off, dropping the switch while the DLL
			// went on loading.
			run.BeginCase("IsSwitchEditHeld: a missing ini with a copy, switched off");
			for (UsableCase const& usableCase : USABLE_CASES)
			{
				CHECK(run, !IsSwitchEditHeld(MakeSwitchEdit(false), MakeFactsWithPacnew(DllState::Loaded, usableCase.bytes)));
			}

			// On is held, unless a usable copy that is off would be what a waiting creation
			// makes the file from
			run.BeginCase("IsSwitchEditHeld: a missing ini with a copy, switched on");
			CHECK(run, IsSwitchEditHeld(MakeSwitchEdit(true), MakeFactsWithPacnew(DllState::Loaded, SETTINGS_PACNEW)));
			CHECK(run, !IsSwitchEditHeld(MakeSwitchEdit(true), MakeFactsWithPacnew(DllState::Loaded, OFF_PACNEW)));
			CHECK(run, IsSwitchEditHeld(MakeSwitchEdit(true), MakeFactsWithPacnew(DllState::Loaded, MARKED_OFF_PACNEW)));
			CHECK(run, IsSwitchEditHeld(MakeSwitchEdit(true), MakeFactsWithPacnew(DllState::Loaded, "\xFF\xFE[\0A\0]\0"sv)));
			CHECK(run, IsSwitchEditHeld(MakeEdit("Admin", "Enabled", "1"), MakeFactsWithPacnew(DllState::Loaded, "\xEF\xBB\xBF[Probe]\nLevel=1\n")));

			run.BeginCase("IsSwitchEditHeld: the ini wins over its copy");
			SwitchFacts both = MakeFactsWithIni(DllState::Loaded, "[Admin]\nEnabled=true\n");
			both.hasPacnew = true;
			both.pacnewBytes = OFF_PACNEW;
			CHECK(run, IsSwitchEditHeld(MakeSwitchEdit(true), both));
			CHECK(run, !IsSwitchEditHeld(MakeSwitchEdit(false), both));

			// Only switches are answered; any other edit stays queued
			run.BeginCase("IsSwitchEditHeld: not a switch edit");
			CHECK(run, !IsSwitchEditHeld(MakeEdit("Probe", "Enabled", "true"), on));
			CHECK(run, !IsSwitchEditHeld(MakeEdit("Admin", "Level", "true"), on));
		}

		/** The split of a queued item at the start, after a crash (6.3). */
		void TestSplitForStart(TestRun& run)
		{
			PendingItem outNow;
			PendingItem outHeld;

			// Only the switch, on, for a DLL the COM does not list: all of it waits, and what is
			// left now is empty, which the caller writes nothing for
			run.BeginCase("SplitForStart: Enabled=true for an unlisted DLL waits");
			PendingItem const switchOn = MakeItem(CreationSource::None, { MakeSwitchEdit(true) });
			CHECK(run, SplitForStart(switchOn, false, outNow, outHeld));
			CHECK_EQUAL(run, DescribeItem(outHeld), DescribeItem(switchOn));
			CHECK_EQUAL(run, DescribeItem(outNow), DescribeItem(MakeItem(CreationSource::None, {})));

			run.BeginCase("SplitForStart: Enabled=true for a listed DLL is written now");
			CHECK(run, !SplitForStart(switchOn, true, outNow, outHeld));
			CHECK_EQUAL(run, DescribeItem(outNow), DescribeItem(switchOn));
			CHECK_EQUAL(run, DescribeEdits(outHeld.edits), "");

			run.BeginCase("SplitForStart: Enabled=false is written now");
			PendingItem const switchOff = MakeItem(CreationSource::None, { MakeSwitchEdit(false) });
			CHECK(run, !SplitForStart(switchOff, false, outNow, outHeld));
			CHECK_EQUAL(run, DescribeItem(outNow), DescribeItem(switchOff));
			CHECK_EQUAL(run, DescribeEdits(outHeld.edits), "");

			// Any value the game reads as on waits, not only the clean word
			run.BeginCase("SplitForStart: a value that reads as on waits");
			PendingItem const switchOne = MakeItem(CreationSource::None, { MakeEdit("admin", "ENABLED", "1") });
			CHECK(run, SplitForStart(switchOne, false, outNow, outHeld));
			CHECK_EQUAL(run, DescribeEdits(outHeld.edits), "admin/ENABLED=1|");
			CHECK_EQUAL(run, DescribeEdits(outNow.edits), "");
			PendingItem const switchZero = MakeItem(CreationSource::None, { MakeEdit("Admin", "Enabled", "0") });
			CHECK(run, !SplitForStart(switchZero, false, outNow, outHeld));
			CHECK_EQUAL(run, DescribeItem(outNow), DescribeItem(switchZero));

			// A creation with a settings edit and the switch on: the creation, its keys and the
			// settings edit are written now, which makes the file; the switch waits, to be
			// written into that file in place at the close
			run.BeginCase("SplitForStart: a creation goes now, its switch on waits");
			PendingItem creation = MakeItem(CreationSource::Pacnew, { MakeEdit("Probe", "Level", "2"), MakeSwitchEdit(true) });
			creation.createdKeys = { MakeEdit("Probe", "Level", "1") };
			creation.requiredKeys = { MakeEdit("Probe", "Mode", "fast") };
			creation.isCreationRequested = true;
			CHECK(run, SplitForStart(creation, false, outNow, outHeld));
			CHECK_EQUAL(run, DescribeItem(outHeld), DescribeItem(MakeItem(CreationSource::None, { MakeSwitchEdit(true) })));
			PendingItem expectedNow = creation;
			expectedNow.edits = { MakeEdit("Probe", "Level", "2") };
			CHECK_EQUAL(run, DescribeItem(outNow), DescribeItem(expectedNow));

			// The edits keep their order on each side
			run.BeginCase("SplitForStart: edits keep their order");
			PendingItem const mixed = MakeItem(CreationSource::None, { MakeEdit("A", "x", "1"), MakeSwitchEdit(true), MakeEdit("B", "y", "2") });
			CHECK(run, SplitForStart(mixed, false, outNow, outHeld));
			CHECK_EQUAL(run, DescribeEdits(outNow.edits), "A/x=1|B/y=2|");
			CHECK_EQUAL(run, DescribeEdits(outHeld.edits), "Admin/Enabled=true|");

			// The item itself may be passed as the part written now, as a caller replacing its
			// queued item with what is left would
			run.BeginCase("SplitForStart: the item passed as its own output");
			PendingItem inPlace = mixed;
			PendingItem inPlaceHeld;
			CHECK(run, SplitForStart(inPlace, false, inPlace, inPlaceHeld));
			CHECK_EQUAL(run, DescribeEdits(inPlace.edits), "A/x=1|B/y=2|");
			CHECK_EQUAL(run, DescribeItem(inPlaceHeld), DescribeItem(MakeItem(CreationSource::None, { MakeSwitchEdit(true) })));

			// The loader reads only the DLL's own loader ini, so another file holds nothing back
			run.BeginCase("SplitForStart: a file that is not the DLL's loader ini");
			PendingItem other = switchOn;
			other.targetPath = "C:\\My.Games\\SimCity 4\\Plugins\\Probe.Settings.ini";
			CHECK(run, !SplitForStart(other, false, outNow, outHeld));
			CHECK_EQUAL(run, DescribeItem(outNow), DescribeItem(other));

			run.BeginCase("SplitForStart: the loader ini's path in another case");
			PendingItem upperCase = switchOn;
			upperCase.targetPath = "C:\\MY.GAMES\\SIMCITY 4\\PLUGINS\\PROBE.INI";
			CHECK(run, SplitForStart(upperCase, false, outNow, outHeld));
			CHECK_EQUAL(run, outHeld.targetPath, upperCase.targetPath);
			CHECK_EQUAL(run, DescribeEdits(outHeld.edits), "Admin/Enabled=true|");

			// Nothing held still gives a held part naming the file and DLL, with nothing in it
			run.BeginCase("SplitForStart: nothing held leaves the held part empty");
			PendingItem const settingsOnly = MakeItem(CreationSource::Edits, { MakeEdit("Probe", "Level", "2") });
			CHECK(run, !SplitForStart(settingsOnly, false, outNow, outHeld));
			CHECK_EQUAL(run, DescribeItem(outNow), DescribeItem(settingsOnly));
			CHECK_EQUAL(run, DescribeItem(outHeld), DescribeItem(MakeItem(CreationSource::None, {})));
		}

		/** The DLLs other mods need (6.5), by file name ignoring case. */
		void TestNeededBy(TestRun& run)
		{
			for (std::string_view const name : NEEDED_DLLS)
			{
				BeginNamedCase(run, "FindNeededByReason", name);
				std::string reason;
				if (!CHECK(run, FindNeededByReason(name, reason)))
				{
					continue;
				}

				// A whole sentence: a capital or a count first, a full stop last, no em dash
				CHECK(run, !reason.empty());
				CHECK(run, (reason.front() >= 'A' && reason.front() <= 'Z') || (reason.front() >= '0' && reason.front() <= '9'));
				CHECK_EQUAL(run, reason.back(), '.');
				CHECK(run, reason.find(EM_DASH) == std::string::npos);
			}

			run.BeginCase("FindNeededByReason: the reasons, word for word");
			std::string reason;
			CHECK(run, FindNeededByReason("NAM.dll", reason));
			CHECK_EQUAL(run, reason, "The Network Addon Mod's networks are built on it.");
			CHECK(run, FindNeededByReason("memo.submenus.dll", reason));
			CHECK_EQUAL(run, reason, "20 sc4pac packages depend on it.");
			CHECK(run, FindNeededByReason("SC4RenderServices.dll", reason));
			CHECK_EQUAL(run, reason, "Plop and Paint and Terrain Extensions use its services.");
			CHECK(run, FindNeededByReason("SC4QueryUIHooks.dll", reason));
			CHECK_EQUAL(run, reason, "3 sc4pac packages depend on it.");
			CHECK(run, FindNeededByReason("SC4SIM.dll", reason));
			CHECK_EQUAL(run, reason, "The Colossus Addon Mod (CAM) depends on it.");
			CHECK(run, FindNeededByReason("SCD3D11.dll", reason));
			CHECK_EQUAL(run, reason, "Graphic Options counts this renderer as missing while it is off.");

			run.BeginCase("FindNeededByReason: names in any ASCII case");
			CHECK(run, FindNeededByReason("nam.DLL", reason));
			CHECK_EQUAL(run, reason, "The Network Addon Mod's networks are built on it.");
			CHECK(run, FindNeededByReason("MEMO.SUBMENUS.DLL", reason));
			CHECK(run, FindNeededByReason("scd3d11.dll", reason));
			CHECK(run, FindNeededByReason("SCVK.DLL", reason));
			CHECK(run, FindNeededByReason("sc4resourceloadinghooks.dll", reason));

			// Other names find nothing and leave the reason as it was
			run.BeginCase("FindNeededByReason: other names");
			reason = "unchanged";
			CHECK(run, !FindNeededByReason("SC4AutoSave.dll", reason));
			CHECK(run, !FindNeededByReason("NAM.ini", reason));
			CHECK(run, !FindNeededByReason("NAM", reason));
			CHECK(run, !FindNeededByReason("NAM.dll ", reason));
			CHECK(run, !FindNeededByReason("C:\\Plugins\\NAM.dll", reason));
			CHECK(run, !FindNeededByReason("memo.submenus", reason));
			CHECK(run, !FindNeededByReason("", reason));
			CHECK_EQUAL(run, reason, "unchanged");
		}
	}

	//// Public API

	void RunModSwitchesTests(TestRun& run)
	{
		TestPaths(run);
		TestSwitchValues(run);
		TestSwitchEdits(run);
		TestUsableCopies(run);
		TestPlanTable(run);
		TestRefusals(run);
		TestMerging(run);
		TestNextStart(run);
		TestHeldSwitches(run);
		TestSplitForStart(run);
		TestNeededBy(run);
	}
}
