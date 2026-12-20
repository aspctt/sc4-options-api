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
#include "PendingWrites.h"
#include "TestHarness.h"

#include <stdint.h>

#include <string>
#include <string_view>
#include <vector>

/*
 * The queue's pure part (docs/mod-options.md 6.3 and 6.5): how each Accept merges into the
 * queue, the sequences of G10 that must end where the player left them, Pending.ini's text,
 * what the flush does with an item, and the bytes it creates or edits. FileValues stands in
 * for the files on disk, holding the values each test sets. A hexadecimal escape runs on
 * through any hexadecimal digit after it, so a literal is split where one follows.
 */
namespace optionsapi
{
	using namespace std::string_view_literals;

	//// Types

	namespace
	{
		/** One value a target file holds now, as a test set it. */
		struct HeldValue
		{
			std::string targetPath;
			std::string section;
			std::string key;
			std::string value;
		};

		/**
		 * The files as a test sets them. A key holds the value set for it, compared byte for
		 * byte; a key never set holds nothing an edit could match. What a missing file or key
		 * reads as (Enabled=true for a loader ini, a WhenMissing value) is set like any other
		 * value, as the plugin's own state answers with it.
		 */
		class FileValues final : public TargetFileState
		{
		public:
			/** Says a target's key holds a value now, replacing what was said before. */
			void Set(std::string_view targetPath, std::string_view section, std::string_view key, std::string_view value);

			bool IsHeldNow(std::string_view targetPath, PendingEdit const& edit) override;

		private:
			std::vector<HeldValue> values;
		};

		/**
		 * One target that does not exist yet, answering as TargetFileState's contract says: an
		 * item that creates it from _sc4pacnew finds that file's value where it has the key, read
		 * as the edit's row reads it, and every other key holds its row's WhenMissing. Unlike
		 * FileValues it reads real _sc4pacnew bytes, the ones the flush then copies, so a test
		 * sees the value dropped as held and the value the creation writes come from one place.
		 */
		class MissingTarget final : public TargetFileState
		{
		public:
			/** Says the item creates the target from these _sc4pacnew bytes, which must load. */
			bool SetPacnew(std::string_view bytes);

			/** Says what a row's key reads as while the file lacks it. */
			void SetWhenMissing(std::string_view section, std::string_view key, std::string_view value);

			bool IsHeldNow(std::string_view targetPath, PendingEdit const& edit) override;

		private:
			IniDocument pacnew;
			bool hasPacnew = false;

			// The rows' WhenMissing values, kept in a FileValues under an empty path, as this
			// stands for one target whatever path the queue asks about
			FileValues whenMissing;
		};

		/** An item Add must refuse, and why. */
		struct RefusedItem
		{
			char const* name = "";
			PendingItem item;
		};

		/** What PlanFlush must decide for an item's source and what the flush finds on disk. */
		struct PlanCase
		{
			char const* name = "";
			CreationSource source = CreationSource::None;
			bool hasCreatedKeys = false;
			FlushFacts facts;
			FlushAction action = FlushAction::DropSourceGone;
		};

		/** Text Load must refuse, leaving the queue empty. */
		struct RefusedBytes
		{
			char const* name = "";
			std::string_view bytes;
		};
	}

	//// Constants

	namespace
	{
		// SC4AutoSave in the game's Plugins folder: a path with a space, as most are
		constexpr char AUTOSAVE_INI[] = "C:\\Games\\SimCity 4\\Plugins\\SC4AutoSave.ini";
		constexpr char AUTOSAVE_DLL[] = "C:\\Games\\SimCity 4\\Plugins\\SC4AutoSave.dll";

		// A DLL without an ini in the player's own Plugins folder, under a name with UTF-8 in it
		constexpr char PROBE_INI[] = "C:\\Users\\J\xC3\xBC" "rgen\\Documents\\SimCity 4\\Plugins\\Pr\xC3\xB6" "be.ini";
		constexpr char PROBE_DLL[] = "C:\\Users\\J\xC3\xBC" "rgen\\Documents\\SimCity 4\\Plugins\\Pr\xC3\xB6" "be.dll";

		// A third target, for tests that need several items
		constexpr char QUERY_INI[] = "C:\\Games\\SimCity 4\\Plugins\\QueryUIHooks.ini";
		constexpr char QUERY_DLL[] = "C:\\Games\\SimCity 4\\Plugins\\QueryUIHooks.dll";

		// Pending.ini of an empty queue
		constexpr std::string_view EMPTY_QUEUE =
			"; SC4 Options API: changes saved when the game closes. Written by the plugin; do not edit.\n"
			"[Queue]\n"
			"Format=1\n";

		// Pending.ini as the shared brief shows it: one item to create from _sc4pacnew, with the
		// declaration's key as the fallback, a key the file gets when it lacks it, and the
		// player's edit
		constexpr std::string_view EXAMPLE_QUEUE =
			"; SC4 Options API: changes saved when the game closes. Written by the plugin; do not edit.\n"
			"[Queue]\n"
			"Format=1\n"
			"\n"
			"[File]\n"
			"Target=C:\\Games\\SimCity 4\\Plugins\\SC4AutoSave.ini\n"
			"Dll=C:\\Games\\SimCity 4\\Plugins\\SC4AutoSave.dll\n"
			"Source=Pacnew\n"
			"CreationRequested=no\n"
			"\n"
			"[Create]\n"
			"Section=AutoSave\n"
			"Key=IntervalInMinutes\n"
			"Value=15\n"
			"Match=WithCase\n"
			"Comments=Drop\n"
			"\n"
			"[Required]\n"
			"Section=AutoSave\n"
			"Key=IgnoreTimePaused\n"
			"Value=true\n"
			"Match=WithCase\n"
			"Comments=Drop\n"
			"\n"
			"[Edit]\n"
			"Section=AutoSave\n"
			"Key=IntervalInMinutes\n"
			"Value=30\n"
			"Match=WithCase\n"
			"Comments=Drop\n";

		// A Pending.ini damaged in every way Load skips a part for, between three items it
		// reads. Each skipped part is named in the problems below, by its header's line.
		constexpr std::string_view DAMAGED_QUEUE =
			"; SC4 Options API: changes saved when the game closes. Written by the plugin; do not edit.\n"
			"[Queue]\n"
			"Format=1\n"
			"\n"
			"[Edit]\n"
			"Section=A\n"
			"Key=B\n"
			"Value=1\n"
			"Match=IgnoringCase\n"
			"Comments=Drop\n"
			"\n"
			"[File]\n"
			"Dll=C:\\Plugins\\Lost.dll\n"
			"Source=Edits\n"
			"CreationRequested=no\n"
			"\n"
			"[Edit]\n"
			"Section=Admin\n"
			"Key=Enabled\n"
			"Value=false\n"
			"Match=IgnoringCase\n"
			"Comments=Drop\n"
			"\n"
			"[File]\n"
			"Target=C:\\Plugins\\Good.ini\n"
			"Dll=C:\\Plugins\\Good.dll\n"
			"Source=None\n"
			"CreationRequested=no\n"
			"\n"
			"[Edit]\n"
			"Key=K\n"
			"Value=1\n"
			"Match=IgnoringCase\n"
			"Comments=Drop\n"
			"\n"
			"[Edit]\n"
			"Section=S\n"
			"Key=\n"
			"Value=1\n"
			"Match=IgnoringCase\n"
			"Comments=Drop\n"
			"\n"
			"[Edit]\n"
			"Section=S\n"
			"Key=K\n"
			"Match=IgnoringCase\n"
			"Comments=Drop\n"
			"\n"
			"[Edit]\n"
			"Section=S\n"
			"Key=K\n"
			"Value=1\n"
			"Match=Sometimes\n"
			"Comments=Drop\n"
			"\n"
			"[Create]\n"
			"Section=S\n"
			"Key=K\n"
			"Value=1\n"
			"Match=WithCase\n"
			"Comments=Maybe\n"
			"\n"
			"[Edit]\n"
			"Section=S\n"
			"Key=Empty\n"
			"Value=\n"
			"Match=IgnoringCase\n"
			"Comments=Drop\n"
			"\n"
			"[Other]\n"
			"Key=1\n"
			"\n"
			"[Edit]\n"
			"Section=S\n"
			"Key=Second\n"
			"Value=2\n"
			"Match=WithCase\n"
			"Comments=Keep\n"
			"\n"
			"[File]\n"
			"Target=C:\\Plugins\\NoDll.ini\n"
			"Source=None\n"
			"CreationRequested=no\n"
			"\n"
			"[File]\n"
			"Target=C:\\Plugins\\Elsewhere.ini\n"
			"Dll=C:\\Plugins\\Elsewhere.dll\n"
			"Source=Somewhere\n"
			"CreationRequested=no\n"
			"\n"
			"[File]\n"
			"Target=C:\\Plugins\\Unsure.ini\n"
			"Dll=C:\\Plugins\\Unsure.dll\n"
			"Source=Edits\n"
			"CreationRequested=maybe\n"
			"\n"
			"[File]\n"
			"Target=C:\\Plugins\\Unasked.ini\n"
			"Dll=C:\\Plugins\\Unasked.dll\n"
			"Source=Edits\n"
			"\n"
			"[File]\n"
			"Target=c:\\plugins\\good.ini\n"
			"Dll=C:\\Plugins\\Good.dll\n"
			"Source=Edits\n"
			"CreationRequested=yes\n"
			"\n"
			"[Edit]\n"
			"Section=S\n"
			"Key=Third\n"
			"Value=3\n"
			"Match=IgnoringCase\n"
			"Comments=Drop\n"
			"\n"
			"[Queue]\n"
			"Format=1\n"
			"\n"
			"[File]\n"
			"Target=C:\\Plugins\\Last.ini\n"
			"Dll=C:\\Plugins\\Last.dll\n"
			"Source=pacnew\n"
			"CreationRequested=YES\n"
			"\n"
			"[Create]\n"
			"Section=Admin\n"
			"Key=Enabled\n"
			"Value=true\n"
			"Match=withcase\n"
			"Comments=keep\n";

		// What Load names in DAMAGED_QUEUE, one problem a line. The [Edit] sections under the
		// [File] sections it skipped go with them unnamed.
		constexpr std::string_view DAMAGED_QUEUE_PROBLEMS =
			"line 5: [Edit] skipped: it is not under a [File]\n"
			"line 12: [File] skipped: it has no Target\n"
			"line 30: [Edit] skipped: it has no Section\n"
			"line 36: [Edit] skipped: it has no Key\n"
			"line 43: [Edit] skipped: it has no Value\n"
			"line 49: [Edit] skipped: its Match is not IgnoringCase or WithCase\n"
			"line 56: [Create] skipped: its Comments is not Drop or Keep\n"
			"line 70: [Other] skipped: Pending.ini has no such section here\n"
			"line 80: [File] for C:\\Plugins\\NoDll.ini skipped: it has no Dll\n"
			"line 85: [File] for C:\\Plugins\\Elsewhere.ini skipped: its Source is not None, Pacnew, Declaration or Edits\n"
			"line 91: [File] for C:\\Plugins\\Unsure.ini skipped: its CreationRequested is not yes or no\n"
			"line 97: [File] for C:\\Plugins\\Unasked.ini skipped: its CreationRequested is not yes or no\n"
			"line 102: [File] for c:\\plugins\\good.ini skipped: its Target has an item above already\n"
			"line 115: [Queue] skipped: Pending.ini has no such section here\n";

		// The queue Load reads from DAMAGED_QUEUE, as DescribeQueue shows it
		constexpr std::string_view DAMAGED_QUEUE_ITEMS =
			"C:\\Plugins\\Good.ini < C:\\Plugins\\Good.dll: None; create {} required {} edit {S/Empty=|S/Second=2 [WithCase] [Keep]|}\n"
			"C:\\Plugins\\Last.ini < C:\\Plugins\\Last.dll: Pacnew, requested; create {Admin/Enabled=true [WithCase] [Keep]|} required {} edit {}\n";

		// A Pending.ini whose items lose every edit to damage, with no creation request: a
		// creation from the declaration holding a created and a required key, a loader ini to
		// create from its one edit, and an item with no edits at all. Kept, each would create or
		// edit a file the player never asked for. The last item, requested, stays, without its
		// damaged [Required].
		constexpr std::string_view LEFT_EMPTY_QUEUE =
			"; SC4 Options API: changes saved when the game closes. Written by the plugin; do not edit.\n"
			"[Queue]\n"
			"Format=1\n"
			"\n"
			"[File]\n"
			"Target=C:\\Plugins\\Created.ini\n"
			"Dll=C:\\Plugins\\Created.dll\n"
			"Source=Declaration\n"
			"CreationRequested=no\n"
			"\n"
			"[Create]\n"
			"Section=S\n"
			"Key=A\n"
			"Value=1\n"
			"Match=IgnoringCase\n"
			"Comments=Drop\n"
			"\n"
			"[Required]\n"
			"Section=S\n"
			"Key=B\n"
			"Value=2\n"
			"Match=IgnoringCase\n"
			"Comments=Drop\n"
			"\n"
			"[Edit]\n"
			"Section=S\n"
			"Key=A\n"
			"Value=2\n"
			"Match=Sometimes\n"
			"Comments=Drop\n"
			"\n"
			"[File]\n"
			"Target=C:\\Plugins\\Probe.ini\n"
			"Dll=C:\\Plugins\\Probe.dll\n"
			"Source=Edits\n"
			"CreationRequested=no\n"
			"\n"
			"[Edit]\n"
			"Section=Admin\n"
			"Key=Enabled\n"
			"Value=false\n"
			"Match=IgnoringCase\n"
			"\n"
			"[File]\n"
			"Target=C:\\Plugins\\Bare.ini\n"
			"Dll=C:\\Plugins\\Bare.dll\n"
			"Source=None\n"
			"CreationRequested=no\n"
			"\n"
			"[File]\n"
			"Target=C:\\Plugins\\Kept.ini\n"
			"Dll=C:\\Plugins\\Kept.dll\n"
			"Source=Declaration\n"
			"CreationRequested=yes\n"
			"\n"
			"[Required]\n"
			"Section=S\n"
			"Key=R\n"
			"Value=1\n"
			"Comments=Drop\n";

		// What Load names in LEFT_EMPTY_QUEUE: the damaged parts in order, then each item left
		// with nothing to do, by its [File] line
		constexpr std::string_view LEFT_EMPTY_QUEUE_PROBLEMS =
			"line 25: [Edit] skipped: its Match is not IgnoringCase or WithCase\n"
			"line 38: [Edit] skipped: its Comments is not Drop or Keep\n"
			"line 56: [Required] skipped: its Match is not IgnoringCase or WithCase\n"
			"line 5: [File] for C:\\Plugins\\Created.ini skipped: it has no edits and no creation request\n"
			"line 32: [File] for C:\\Plugins\\Probe.ini skipped: it has no edits and no creation request\n"
			"line 44: [File] for C:\\Plugins\\Bare.ini skipped: it has no edits and no creation request\n";

		// Text that is not a queue this plugin wrote, which Load refuses whole
		constexpr RefusedBytes REFUSED_BYTES[] = {
			{ .name = "no bytes", .bytes = "" },
			{ .name = "a comment alone", .bytes = "; SC4 Options API\n" },
			{ .name = "a [File] before [Queue]", .bytes = "[File]\nTarget=C:\\X.ini\n[Queue]\nFormat=1\n" },
			{ .name = "[Queue] without Format", .bytes = "[Queue]\n\n[File]\nTarget=C:\\X.ini\n" },
			{ .name = "a later format", .bytes = "[Queue]\nFormat=2\n" },
			{ .name = "a format written otherwise", .bytes = "[Queue]\nFormat=1.0\n" },
			{ .name = "Format under another section", .bytes = "[Queue]\n[File]\nFormat=1\n" },
			{ .name = "spaces inside the brackets", .bytes = "[ Queue ]\nFormat=1\n" },
			{ .name = "UTF-16", .bytes = "\xFF\xFE[\0Q\0u\0e\0u\0e\0]\0"sv },
			{ .name = "a NUL byte", .bytes = "[Queue]\nFormat=1\n\0"sv },
		};

		// PlanFlush in every branch, in the order of 6.3 (G11)
		constexpr PlanCase PLAN_CASES[] = {
			// A DLL gone drops the item whatever else is there
			{ .name = "DLL gone, its target there", .source = CreationSource::Pacnew, .hasCreatedKeys = true, .facts = { .isDllPresent = false, .isTargetPresent = true, .isPacnewPresent = true }, .action = FlushAction::DropDllGone },
			{ .name = "DLL gone, nothing there", .source = CreationSource::None, .facts = { .isDllPresent = false, .isTargetPresent = false, .isPacnewPresent = false }, .action = FlushAction::DropDllGone },
			{ .name = "DLL gone, an Edits creation", .source = CreationSource::Edits, .facts = { .isDllPresent = false, .isTargetPresent = false, .isPacnewPresent = false }, .action = FlushAction::DropDllGone },

			// A target there now is edited in place, whatever it was to be created from
			{ .name = "Target there, no source", .source = CreationSource::None, .facts = { .isDllPresent = true, .isTargetPresent = true, .isPacnewPresent = false }, .action = FlushAction::EditInPlace },
			{ .name = "Target there, a Pacnew creation", .source = CreationSource::Pacnew, .hasCreatedKeys = true, .facts = { .isDllPresent = true, .isTargetPresent = true, .isPacnewPresent = true }, .action = FlushAction::EditInPlace },
			{ .name = "Target there, a Declaration creation", .source = CreationSource::Declaration, .hasCreatedKeys = true, .facts = { .isDllPresent = true, .isTargetPresent = true, .isPacnewPresent = false }, .action = FlushAction::EditInPlace },
			{ .name = "Target there, an Edits creation", .source = CreationSource::Edits, .facts = { .isDllPresent = true, .isTargetPresent = true, .isPacnewPresent = false }, .action = FlushAction::EditInPlace },

			// A missing target is created from its source as it is now, or dropped
			{ .name = "Target gone, no source", .source = CreationSource::None, .facts = { .isDllPresent = true, .isTargetPresent = false, .isPacnewPresent = true }, .action = FlushAction::DropSourceGone },
			{ .name = "Pacnew there", .source = CreationSource::Pacnew, .hasCreatedKeys = true, .facts = { .isDllPresent = true, .isTargetPresent = false, .isPacnewPresent = true }, .action = FlushAction::CreateFromPacnew },
			{ .name = "Pacnew there, no declaration keys", .source = CreationSource::Pacnew, .facts = { .isDllPresent = true, .isTargetPresent = false, .isPacnewPresent = true }, .action = FlushAction::CreateFromPacnew },
			{ .name = "Pacnew gone, declaration keys kept", .source = CreationSource::Pacnew, .hasCreatedKeys = true, .facts = { .isDllPresent = true, .isTargetPresent = false, .isPacnewPresent = false }, .action = FlushAction::CreateFromDeclaration },
			{ .name = "Pacnew gone, no declaration keys", .source = CreationSource::Pacnew, .facts = { .isDllPresent = true, .isTargetPresent = false, .isPacnewPresent = false }, .action = FlushAction::DropSourceGone },
			{ .name = "Declaration", .source = CreationSource::Declaration, .hasCreatedKeys = true, .facts = { .isDllPresent = true, .isTargetPresent = false, .isPacnewPresent = false }, .action = FlushAction::CreateFromDeclaration },
			{ .name = "Declaration, a pacnew beside it", .source = CreationSource::Declaration, .hasCreatedKeys = true, .facts = { .isDllPresent = true, .isTargetPresent = false, .isPacnewPresent = true }, .action = FlushAction::CreateFromDeclaration },
			{ .name = "Edits", .source = CreationSource::Edits, .facts = { .isDllPresent = true, .isTargetPresent = false, .isPacnewPresent = false }, .action = FlushAction::CreateFromEdits },
			{ .name = "Edits, a pacnew beside it", .source = CreationSource::Edits, .facts = { .isDllPresent = true, .isTargetPresent = false, .isPacnewPresent = true }, .action = FlushAction::CreateFromEdits },

			// A value no enumerator names, which an enum with a fixed underlying type can hold
			{ .name = "An unknown source", .source = static_cast<CreationSource>(7), .hasCreatedKeys = true, .facts = { .isDllPresent = true, .isTargetPresent = false, .isPacnewPresent = true }, .action = FlushAction::DropSourceGone },
		};

		// An _sc4pacnew file as sc4pac installs it, CRLF, with a commented-out key and a
		// comment after a value, and a section holding one key twice
		constexpr std::string_view PACNEW_FILE =
			"; SC4AutoSave settings\r\n"
			"[AutoSave]\r\n"
			"IntervalInMinutes=15\r\n"
			"; SaveOnPause=true\r\n"
			"Mode = Fast ; note\r\n"
			"\r\n"
			"[Dup]\r\n"
			"Key=1\r\n"
			"Key=2\r\n";

		// The same once the queue's edits are applied: one value in place, one key after its
		// commented-out line, [Admin] appended after a blank line, the unchanged Mode line and
		// the refused duplicate left as they were
		constexpr std::string_view PACNEW_FILE_EDITED =
			"; SC4AutoSave settings\r\n"
			"[AutoSave]\r\n"
			"IntervalInMinutes=30\r\n"
			"; SaveOnPause=true\r\n"
			"SaveOnPause=false\r\n"
			"Mode = Fast ; note\r\n"
			"\r\n"
			"[Dup]\r\n"
			"Key=1\r\n"
			"Key=2\r\n"
			"\r\n"
			"[Admin]\r\n"
			"Enabled=false\r\n";

		// An _sc4pacnew file for rows A, B and C, CRLF as sc4pac installs it, holding B at a
		// value that is neither B's Default nor its WhenMissing, and lacking C
		constexpr std::string_view ROWS_PACNEW_FILE =
			"[S]\r\n"
			"A=1\r\n"
			"B=10\r\n";

		// SC4AutoSave's files lacking two of the four keys the mod needs: its _sc4pacnew file,
		// and its own ini as a player may have it, with FastSave spelled as the mod also reads it
		constexpr std::string_view AUTOSAVE_PARTIAL_PACNEW =
			"[AutoSave]\n"
			"IntervalInMinutes=15\n"
			"FastSave=true\n";

		constexpr std::string_view AUTOSAVE_PARTIAL_INI =
			"[AutoSave]\r\n"
			"IntervalInMinutes=15\r\n"
			"FastSave=1\r\n";
	}

	//// Private Functions

	namespace
	{
		/**
		 * Whether a value set is for a target's key. Paths and names compare ignoring
		 * case, as the queue's do.
		 */
		bool IsHeldKey(HeldValue const& held, std::string_view targetPath, std::string_view section, std::string_view key)
		{
			return IsSameName(held.targetPath, targetPath, NameMatch::IgnoringCase)
				&& IsSameName(held.section, section, NameMatch::IgnoringCase)
				&& IsSameName(held.key, key, NameMatch::IgnoringCase);
		}

		void FileValues::Set(std::string_view targetPath, std::string_view section, std::string_view key, std::string_view value)
		{
			for (HeldValue& held : values)
			{
				if (IsHeldKey(held, targetPath, section, key))
				{
					held.value = value;
					return;
				}
			}

			values.push_back({ std::string(targetPath), std::string(section), std::string(key), std::string(value) });
		}

		bool FileValues::IsHeldNow(std::string_view targetPath, PendingEdit const& edit)
		{
			for (HeldValue const& held : values)
			{
				if (IsHeldKey(held, targetPath, edit.section, edit.key))
				{
					return held.value == edit.value;
				}
			}

			return false;
		}

		bool MissingTarget::SetPacnew(std::string_view bytes)
		{
			IniRefusal refusal = IniRefusal::None;
			hasPacnew = pacnew.Load(bytes, refusal);
			return hasPacnew;
		}

		void MissingTarget::SetWhenMissing(std::string_view section, std::string_view key, std::string_view value)
		{
			whenMissing.Set("", section, key, value);
		}

		bool MissingTarget::IsHeldNow(std::string_view, PendingEdit const& edit)
		{
			// The _sc4pacnew file's value, read under the row's match and comment rule as the
			// page reads it; any other key holds its WhenMissing, as the page shows it then
			if (hasPacnew)
			{
				IniKeyLookup const lookup = pacnew.FindKey(edit.section, edit.key, edit.match);
				if (lookup.state == IniKeyState::Found)
				{
					return ReadAsMod(lookup.value, edit.comments) == edit.value;
				}
			}

			return whenMissing.IsHeldNow("", edit);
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

		/** An edit with its own rules. */
		PendingEdit MakeRuledEdit(std::string_view section, std::string_view key, std::string_view value, NameMatch match, CommentsAfterValues comments)
		{
			PendingEdit edit = MakeEdit(section, key, value);
			edit.match = match;
			edit.comments = comments;
			return edit;
		}

		/**
		 * An item for a target and its DLL with edits, nothing created and no creation
		 * asked for.
		 */
		PendingItem MakeItem(std::string_view targetPath, std::string_view dllPath, CreationSource source, std::vector<PendingEdit> const& edits)
		{
			PendingItem item;
			item.targetPath = targetPath;
			item.dllPath = dllPath;
			item.source = source;
			item.edits = edits;
			return item;
		}

		/** The keys a declaration like SC4AutoSave's creates its file with. */
		std::vector<PendingEdit> MakeAutoSaveKeys(void)
		{
			return {
				MakeEdit("AutoSave", "IntervalInMinutes", "15"),
				MakeEdit("AutoSave", "SaveOnPause", "false"),
			};
		}

		/**
		 * SC4AutoSave's keys as its declaration in 4.7 makes them required: every row, names
		 * with case, each at its Default.
		 */
		std::vector<PendingEdit> MakeAutoSaveRequiredKeys(void)
		{
			return {
				MakeRuledEdit("AutoSave", "IntervalInMinutes", "15", NameMatch::WithCase, CommentsAfterValues::Drop),
				MakeRuledEdit("AutoSave", "FastSave", "true", NameMatch::WithCase, CommentsAfterValues::Drop),
				MakeRuledEdit("AutoSave", "IgnoreTimePaused", "true", NameMatch::WithCase, CommentsAfterValues::Drop),
				MakeRuledEdit("AutoSave", "LogSaveEvents", "true", NameMatch::WithCase, CommentsAfterValues::Drop),
			};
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
		 * Edits as "Section/Key=Value|", with their rules where they are not the usual
		 * ones, so lists compare as text.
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

		/** Every field of every item, one item a line, so two queues compare as text. */
		std::string DescribeQueue(PendingWrites const& queue)
		{
			std::string description;
			for (PendingItem const& item : queue.GetItems())
			{
				description.append(item.targetPath);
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
				description.append("}\n");
			}

			return description;
		}

		/** The queue's item for a target, or null when none is queued. */
		PendingItem const* FindQueued(PendingWrites const& queue, std::string_view targetPath)
		{
			for (PendingItem const& item : queue.GetItems())
			{
				if (IsSameName(item.targetPath, targetPath, NameMatch::IgnoringCase))
				{
					return &item;
				}
			}

			return nullptr;
		}

		/** The edits queued for a target, described, or "(none queued)" when it has no item. */
		std::string DescribeQueuedEdits(PendingWrites const& queue, std::string_view targetPath)
		{
			PendingItem const* const item = FindQueued(queue, targetPath);
			return item == nullptr ? std::string("(none queued)") : DescribeEdits(item->edits);
		}

		/** Problems one a line, so a list compares as text. */
		std::string JoinLines(std::vector<std::string> const& lines)
		{
			std::string joined;
			for (std::string const& line : lines)
			{
				joined.append(line);
				joined.push_back('\n');
			}

			return joined;
		}

		/** Indices joined with ',', so a list compares as text. */
		std::string JoinIndices(std::vector<size_t> const& indices)
		{
			std::string joined;
			for (size_t const index : indices)
			{
				if (!joined.empty())
				{
					joined.push_back(',');
				}

				joined.append(std::to_string(index));
			}

			return joined;
		}

		/** Loads bytes that must load, counting that as a check. */
		IniDocument LoadDocument(TestRun& run, std::string_view bytes)
		{
			IniDocument document;
			IniRefusal refusal = IniRefusal::None;
			CHECK(run, document.Load(bytes, refusal));
			return document;
		}

		/**
		 * What the flush makes of an item whose target is missing, its DLL there: the
		 * _sc4pacnew copy with the item applied when the item creates from it and bytes are
		 * given for that file, else the file built from the item. Every write must go through.
		 */
		std::string FlushMissingTarget(TestRun& run, PendingItem const& item, std::string_view pacnewBytes)
		{
			FlushAction const action = PlanFlush(item, { .isDllPresent = true, .isTargetPresent = false, .isPacnewPresent = !pacnewBytes.empty() });
			if (action != FlushAction::CreateFromPacnew)
			{
				return BuildCreatedFile(item, action);
			}

			IniDocument copy = LoadDocument(run, pacnewBytes);
			RefusedWrites refused;
			CHECK(run, ApplyPendingEdits(copy, item, refused));
			return copy.Save();
		}

		/**
		 * A key's value in flushed bytes, or "(not found)" when the editor does not find
		 * it there once.
		 */
		std::string ReadFlushedValue(TestRun& run, std::string_view bytes, std::string_view section, std::string_view key)
		{
			IniKeyLookup const lookup = LoadDocument(run, bytes).FindKey(section, key, NameMatch::IgnoringCase);
			return lookup.state == IniKeyState::Found ? lookup.value : std::string("(not found)");
		}

		/** Every item Add must refuse, each a good one with one thing wrong. */
		std::vector<RefusedItem> MakeRefusedItems(void)
		{
			PendingItem good = MakeItem(AUTOSAVE_INI, AUTOSAVE_DLL, CreationSource::Declaration, { MakeEdit("AutoSave", "IntervalInMinutes", "30") });
			good.createdKeys = MakeAutoSaveKeys();

			std::vector<RefusedItem> refused;
			PendingItem item = good;
			item.targetPath = "C:\\Plugins\nX.ini";
			refused.push_back({ "a line feed in the target path", item });

			item = good;
			item.dllPath = "C:\\Plugins\\X.dll\r";
			refused.push_back({ "a carriage return in the DLL path", item });

			item = good;
			item.targetPath = std::string(" ") + AUTOSAVE_INI;
			refused.push_back({ "a space before the target path", item });

			item = good;
			item.dllPath = std::string(AUTOSAVE_DLL) + "\t";
			refused.push_back({ "a tab after the DLL path", item });

			item = good;
			item.targetPath.clear();
			refused.push_back({ "an empty target path", item });

			item = good;
			item.dllPath.clear();
			refused.push_back({ "an empty DLL path", item });

			item = good;
			item.targetPath = std::string("C:\\Plugins\\X\0.ini"sv);
			refused.push_back({ "a NUL in the target path", item });

			// A value no enumerator names, which an enum with a fixed underlying type can hold:
			// Pending.ini would spell it as nothing, and Load would skip the item
			item = good;
			item.source = static_cast<CreationSource>(7);
			refused.push_back({ "a source no enumerator names", item });

			item = good;
			item.edits[0].section = "Auto\nSave";
			refused.push_back({ "a line feed in a section", item });

			item = good;
			item.edits[0].section = "AutoSave ";
			refused.push_back({ "a space after a section", item });

			item = good;
			item.edits[0].section.clear();
			refused.push_back({ "an empty section", item });

			item = good;
			item.edits[0].key = "\tIntervalInMinutes";
			refused.push_back({ "a tab before a key", item });

			item = good;
			item.edits[0].key = "Interval\rInMinutes";
			refused.push_back({ "a carriage return in a key", item });

			item = good;
			item.edits[0].key.clear();
			refused.push_back({ "an empty key", item });

			item = good;
			item.edits[0].value = "3\n0";
			refused.push_back({ "a line feed in a value", item });

			item = good;
			item.edits[0].value = "30\r";
			refused.push_back({ "a carriage return after a value", item });

			item = good;
			item.edits[0].value = " 30";
			refused.push_back({ "a space before a value", item });

			item = good;
			item.edits[0].value = "30\t";
			refused.push_back({ "a tab after a value", item });

			item = good;
			item.edits[0].value = " ";
			refused.push_back({ "a value of spaces only", item });

			item = good;
			item.edits[0].value = std::string("3\0" "0"sv);
			refused.push_back({ "a NUL in a value", item });

			// The next two casts make values no enumerator names, as the source's above, so the
			// edit's Match or Comments would be spelled as nothing and Load would skip it
			item = good;
			item.edits[0].match = static_cast<NameMatch>(2);
			refused.push_back({ "a match no enumerator names", item });

			item = good;
			item.edits[0].comments = static_cast<CommentsAfterValues>(2);
			refused.push_back({ "a comment rule no enumerator names", item });

			item = good;
			item.createdKeys[1].value = "fal\nse";
			refused.push_back({ "a line feed in a created key's value", item });

			item = good;
			item.createdKeys[0].key.clear();
			refused.push_back({ "a created key without a name", item });

			// Required keys are saved as created keys are, so the same guard holds for them
			item = good;
			item.requiredKeys = { MakeEdit("AutoSave", "LogSaveEvents", "true\r\n") };
			refused.push_back({ "a line break in a required key's value", item });

			item = good;
			item.requiredKeys = { MakeEdit("", "LogSaveEvents", "true") };
			refused.push_back({ "a required key without a section", item });

			// Cast to a value no enumerator names, as the edit's comment rule above
			item = good;
			item.requiredKeys = { MakeRuledEdit("AutoSave", "LogSaveEvents", "true", NameMatch::WithCase, static_cast<CommentsAfterValues>(5)) };
			refused.push_back({ "a required key's comment rule no enumerator names", item });

			// The bad edit after a good one, so a refusal cannot have merged the first already
			item = good;
			item.edits.push_back(MakeEdit("AutoSave", "SaveOnPause", "true\n"));
			refused.push_back({ "a bad edit after a good one", item });

			return refused;
		}

		/**
		 * Add's guard: nothing Pending.ini could not give back is queued, and a refusal
		 * changes nothing.
		 */
		void TestAddGuards(TestRun& run)
		{
			// A queued item for the same target, which a refused Add must not touch
			FileValues files;
			PendingWrites queue;
			queue.Add(MakeItem(AUTOSAVE_INI, AUTOSAVE_DLL, CreationSource::None, { MakeEdit("AutoSave", "IntervalInMinutes", "20") }), files);
			queue.Add(MakeItem(PROBE_INI, PROBE_DLL, CreationSource::Edits, { MakeEdit("Admin", "Enabled", "false") }), files);
			std::string const before = queue.Save();

			for (RefusedItem const& refused : MakeRefusedItems())
			{
				std::string name = "Add refuses ";
				name.append(refused.name);
				run.BeginCase(name);
				CHECK(run, !queue.Add(refused.item, files));
				CHECK_EQUAL(run, queue.Save(), before);
			}

			// Values Pending.ini gives back as they are, which IniDocument reads as text
			run.BeginCase("Add takes empty values and values with '=', ';', '#' and inner spaces");
			PendingWrites accepting;
			PendingItem const item = MakeItem(QUERY_INI, QUERY_DLL, CreationSource::None, {
				MakeEdit("S", "Empty", ""),
				MakeEdit("S", "Equals", "a=b"),
				MakeEdit("S", "Semicolon", "x ; y"),
				MakeEdit("S", "Hash", "#1"),
				MakeEdit("My Section", "My Key", "a  b"),
			});
			CHECK(run, accepting.Add(item, files));
			CHECK_EQUAL(run, DescribeQueuedEdits(accepting, QUERY_INI), "S/Empty=|S/Equals=a=b|S/Semicolon=x ; y|S/Hash=#1|My Section/My Key=a  b|");

			run.BeginCase("Add takes an item with nothing to do and queues nothing");
			PendingWrites unchanged;
			CHECK(run, unchanged.Add(MakeItem(QUERY_INI, QUERY_DLL, CreationSource::None, {}), files));
			CHECK(run, unchanged.IsEmpty());
		}

		/** Merging within one Add and across Adds (6.3, merging). */
		void TestMerging(TestRun& run)
		{
			FileValues files;

			run.BeginCase("Add: a later edit of a key in the same item replaces the earlier one in its place");
			PendingWrites own;
			own.Add(MakeItem(AUTOSAVE_INI, AUTOSAVE_DLL, CreationSource::None, {
				MakeEdit("AutoSave", "A", "1"),
				MakeEdit("AutoSave", "B", "2"),
				MakeRuledEdit("autosave", "a", "3", NameMatch::WithCase, CommentsAfterValues::Keep),
			}), files);
			CHECK_EQUAL(run, DescribeQueuedEdits(own, AUTOSAVE_INI), "autosave/a=3 [WithCase] [Keep]|AutoSave/B=2|");

			run.BeginCase("Add: a new edit replaces the queued one in its place");
			PendingWrites queue;
			queue.Add(MakeItem(AUTOSAVE_INI, AUTOSAVE_DLL, CreationSource::None, { MakeEdit("S", "A", "1"), MakeEdit("S", "B", "2") }), files);
			queue.Add(MakeItem(AUTOSAVE_INI, AUTOSAVE_DLL, CreationSource::None, { MakeEdit("S", "A", "5") }), files);
			CHECK_EQUAL(run, DescribeQueuedEdits(queue, AUTOSAVE_INI), "S/A=5|S/B=2|");

			run.BeginCase("Add: an edit of a new key goes after the queued ones");
			queue.Add(MakeItem(AUTOSAVE_INI, AUTOSAVE_DLL, CreationSource::None, { MakeEdit("S", "C", "3") }), files);
			CHECK_EQUAL(run, DescribeQueuedEdits(queue, AUTOSAVE_INI), "S/A=5|S/B=2|S/C=3|");

			run.BeginCase("Add: an edit back to what the file holds removes the queued one");
			files.Set(AUTOSAVE_INI, "S", "A", "1");
			queue.Add(MakeItem(AUTOSAVE_INI, AUTOSAVE_DLL, CreationSource::None, { MakeEdit("S", "A", "1") }), files);
			CHECK_EQUAL(run, DescribeQueuedEdits(queue, AUTOSAVE_INI), "S/B=2|S/C=3|");

			run.BeginCase("Add: every queued edit is checked again, not only the new ones");
			files.Set(AUTOSAVE_INI, "S", "B", "2");
			queue.Add(MakeItem(AUTOSAVE_INI, AUTOSAVE_DLL, CreationSource::None, { MakeEdit("S", "D", "4") }), files);
			CHECK_EQUAL(run, DescribeQueuedEdits(queue, AUTOSAVE_INI), "S/C=3|S/D=4|");

			run.BeginCase("Add: an item left without edits goes");
			files.Set(AUTOSAVE_INI, "S", "C", "0");
			files.Set(AUTOSAVE_INI, "S", "D", "0");
			queue.Add(MakeItem(AUTOSAVE_INI, AUTOSAVE_DLL, CreationSource::None, { MakeEdit("S", "C", "0"), MakeEdit("S", "D", "0") }), files);
			CHECK(run, queue.IsEmpty());

			run.BeginCase("Add: a new target whose edits are all held is not queued");
			CHECK(run, queue.Add(MakeItem(AUTOSAVE_INI, AUTOSAVE_DLL, CreationSource::None, { MakeEdit("S", "A", "1") }), files));
			CHECK(run, queue.IsEmpty());

			// The FileRequired page's "Create X.ini with the settings below", which needs no edit
			run.BeginCase("Add: a creation request keeps an item without edits");
			PendingItem requested = MakeItem(AUTOSAVE_INI, AUTOSAVE_DLL, CreationSource::Declaration, { MakeEdit("S", "A", "1") });
			requested.createdKeys = MakeAutoSaveKeys();
			requested.isCreationRequested = true;
			queue.Add(requested, files);
			CHECK_EQUAL(run, queue.GetItems().size(), 1);
			CHECK_EQUAL(run, DescribeQueuedEdits(queue, AUTOSAVE_INI), "");

			run.BeginCase("Add: the request taken back, the empty item goes");
			requested.isCreationRequested = false;
			requested.edits.clear();
			queue.Add(requested, files);
			CHECK(run, queue.IsEmpty());

			run.BeginCase("Add: created keys alone keep nothing");
			queue.Add(requested, files);
			CHECK(run, queue.IsEmpty());

			// The page passes the item as it wants it now: a later opening may find the
			// _sc4pacnew file gone, or the player may tick the creation box
			run.BeginCase("Add: a queued item takes the new item's DLL, source, created keys, required keys and request");
			PendingItem first = MakeItem(AUTOSAVE_INI, AUTOSAVE_DLL, CreationSource::Pacnew, { MakeEdit("AutoSave", "IntervalInMinutes", "30") });
			first.createdKeys = { MakeEdit("AutoSave", "Old", "1") };
			first.requiredKeys = { MakeEdit("AutoSave", "Old", "1") };
			queue.Add(first, files);
			PendingItem second = MakeItem("c:\\games\\simcity 4\\plugins\\sc4autosave.INI", "D:\\Moved\\SC4AutoSave.dll", CreationSource::Declaration, {});
			second.createdKeys = MakeAutoSaveKeys();
			second.requiredKeys = { MakeEdit("AutoSave", "SaveOnPause", "false") };
			second.isCreationRequested = true;
			queue.Add(second, files);
			CHECK_EQUAL(run, DescribeQueue(queue), "C:\\Games\\SimCity 4\\Plugins\\SC4AutoSave.ini < D:\\Moved\\SC4AutoSave.dll: Declaration, requested; create {AutoSave/IntervalInMinutes=15|AutoSave/SaveOnPause=false|} required {AutoSave/SaveOnPause=false|} edit {AutoSave/IntervalInMinutes=30|}\n");

			// The player moved a key away and back within one Accept. Merged first, the key is
			// back at what the file holds and goes; dropping held edits first would drop the edit
			// back and queue the value the player left.
			run.BeginCase("Add: a new target's edits are merged before held ones are dropped");
			FileValues holdsOne;
			holdsOne.Set(QUERY_INI, "S", "A", "1");
			PendingWrites awayAndBack;
			CHECK(run, awayAndBack.Add(MakeItem(QUERY_INI, QUERY_DLL, CreationSource::None, { MakeEdit("S", "A", "5"), MakeEdit("S", "A", "1") }), holdsOne));
			CHECK(run, awayAndBack.IsEmpty());

			run.BeginCase("Add: a queued target's edits are merged before held ones are dropped");
			awayAndBack.Add(MakeItem(QUERY_INI, QUERY_DLL, CreationSource::None, { MakeEdit("S", "B", "2") }), holdsOne);
			CHECK(run, awayAndBack.Add(MakeItem(QUERY_INI, QUERY_DLL, CreationSource::None, { MakeEdit("S", "A", "5"), MakeEdit("S", "A", "1") }), holdsOne));
			CHECK_EQUAL(run, DescribeQueuedEdits(awayAndBack, QUERY_INI), "S/B=2|");

			// Windows ignores case in paths, but only ASCII letters are folded here, as in names
			run.BeginCase("Add: targets compare ignoring the case of ASCII letters only");
			PendingWrites targets;
			targets.Add(MakeItem("C:\\Plugins\\\xC3\x84.ini", "C:\\Plugins\\\xC3\x84.dll", CreationSource::None, { MakeEdit("S", "K", "1") }), files);
			targets.Add(MakeItem("c:\\PLUGINS\\\xC3\x84.INI", "C:\\Plugins\\\xC3\x84.dll", CreationSource::None, { MakeEdit("S", "K", "2") }), files);
			targets.Add(MakeItem("C:\\Plugins\\\xC3\xA4.ini", "C:\\Plugins\\\xC3\xA4.dll", CreationSource::None, { MakeEdit("S", "K", "3") }), files);
			CHECK_EQUAL(run, DescribeQueue(targets),
				"C:\\Plugins\\\xC3\x84.ini < C:\\Plugins\\\xC3\x84.dll: None; create {} required {} edit {S/K=2|}\n"
				"C:\\Plugins\\\xC3\xA4.ini < C:\\Plugins\\\xC3\xA4.dll: None; create {} required {} edit {S/K=3|}\n");

			run.BeginCase("Add: items keep the order their targets were first queued in");
			PendingWrites order;
			order.Add(MakeItem(AUTOSAVE_INI, AUTOSAVE_DLL, CreationSource::None, { MakeEdit("S", "K", "1") }), files);
			order.Add(MakeItem(PROBE_INI, PROBE_DLL, CreationSource::Edits, { MakeEdit("Admin", "Enabled", "false") }), files);
			order.Add(MakeItem(QUERY_INI, QUERY_DLL, CreationSource::None, { MakeEdit("S", "K", "1") }), files);
			order.Add(MakeItem(AUTOSAVE_INI, AUTOSAVE_DLL, CreationSource::None, { MakeEdit("S", "K", "2") }), files);
			if (CHECK_EQUAL(run, order.GetItems().size(), 3))
			{
				CHECK_EQUAL(run, order.GetItems()[0].targetPath, AUTOSAVE_INI);
				CHECK_EQUAL(run, order.GetItems()[1].targetPath, PROBE_INI);
				CHECK_EQUAL(run, order.GetItems()[2].targetPath, QUERY_INI);
			}
		}

		/** The sequences of G10, each of which must end where the player left it (6.3, 6.5). */
		void TestSessions(TestRun& run)
		{
			// A DLL without an ini runs: its missing file reads as Enabled=true. Switching it off
			// queues a creation of [Admin] and Enabled=false alone; switching it on again in the
			// same session must leave nothing to create.
			run.BeginCase("G10: off then on in one session, for a DLL without an ini");
			FileValues missing;
			missing.Set(PROBE_INI, "Admin", "Enabled", "true");
			PendingWrites offOn;
			offOn.Add(MakeItem(PROBE_INI, PROBE_DLL, CreationSource::Edits, { MakeEdit("Admin", "Enabled", "false") }), missing);
			CHECK_EQUAL(run, DescribeQueuedEdits(offOn, PROBE_INI), "Admin/Enabled=false|");
			offOn.Add(MakeItem(PROBE_INI, PROBE_DLL, CreationSource::Edits, { MakeEdit("Admin", "Enabled", "true") }), missing);
			CHECK(run, offOn.IsEmpty());

			// A DLL the game has not loaded, as its ini says Enabled=false: the loader ini is
			// written only at the flush, so both switches are queued
			run.BeginCase("G10: on then off in one session, for a DLL not loaded");
			FileValues off;
			off.Set(AUTOSAVE_INI, "Admin", "Enabled", "false");
			PendingWrites onOff;
			onOff.Add(MakeItem(AUTOSAVE_INI, AUTOSAVE_DLL, CreationSource::None, { MakeEdit("Admin", "Enabled", "true") }), off);
			CHECK_EQUAL(run, DescribeQueuedEdits(onOff, AUTOSAVE_INI), "Admin/Enabled=true|");
			onOff.Add(MakeItem(AUTOSAVE_INI, AUTOSAVE_DLL, CreationSource::None, { MakeEdit("Admin", "Enabled", "false") }), off);
			CHECK(run, onOff.IsEmpty());

			run.BeginCase("G10: off, on and off again ends off");
			PendingWrites offOnOff;
			offOnOff.Add(MakeItem(PROBE_INI, PROBE_DLL, CreationSource::Edits, { MakeEdit("Admin", "Enabled", "false") }), missing);
			offOnOff.Add(MakeItem(PROBE_INI, PROBE_DLL, CreationSource::Edits, { MakeEdit("Admin", "Enabled", "true") }), missing);
			offOnOff.Add(MakeItem(PROBE_INI, PROBE_DLL, CreationSource::Edits, { MakeEdit("Admin", "Enabled", "false") }), missing);
			CHECK_EQUAL(run, DescribeQueue(offOnOff), std::string(PROBE_INI) + " < " + PROBE_DLL + ": Edits; create {} required {} edit {Admin/Enabled=false|}\n");

			// The page shows the queued value over the file's, and the player puts it back at a
			// later opening, which Prune runs first
			run.BeginCase("G10: a later opening undoing an earlier Accept");
			FileValues settings;
			settings.Set(AUTOSAVE_INI, "AutoSave", "IntervalInMinutes", "15");
			PendingWrites undone;
			undone.Add(MakeItem(AUTOSAVE_INI, AUTOSAVE_DLL, CreationSource::None, { MakeEdit("AutoSave", "IntervalInMinutes", "30") }), settings);
			undone.Prune(settings);
			std::string shown;
			CHECK(run, undone.FindQueuedValue(AUTOSAVE_INI, "AutoSave", "IntervalInMinutes", shown));
			CHECK_EQUAL(run, shown, "30");
			undone.Add(MakeItem(AUTOSAVE_INI, AUTOSAVE_DLL, CreationSource::None, { MakeEdit("AutoSave", "IntervalInMinutes", "15") }), settings);
			CHECK(run, undone.IsEmpty());

			// Off with only SC4AutoSave_sc4pacnew.ini beside it queues a creation from that file
			// (6.5); switched back on, the creation is simply not made
			run.BeginCase("G10: a queued creation whose only edit was Enabled=false goes when switched back on");
			FileValues autoSaveMissing;
			autoSaveMissing.Set(AUTOSAVE_INI, "Admin", "Enabled", "true");
			PendingItem pacnewOff = MakeItem(AUTOSAVE_INI, AUTOSAVE_DLL, CreationSource::Pacnew, { MakeEdit("Admin", "Enabled", "false") });
			pacnewOff.createdKeys = MakeAutoSaveKeys();
			PendingWrites pacnew;
			pacnew.Add(pacnewOff, autoSaveMissing);
			CHECK_EQUAL(run, pacnew.GetItems().size(), 1);
			PendingItem pacnewOn = pacnewOff;
			pacnewOn.edits = { MakeEdit("Admin", "Enabled", "true") };
			pacnew.Add(pacnewOn, autoSaveMissing);
			CHECK(run, pacnew.IsEmpty());

			// A missing file reads at WhenMissing, so the interval edit is no change back to it
			// and stays, and with it the creation
			run.BeginCase("G10: a creation with a settings edit and Enabled=false keeps the edit when switched back on");
			autoSaveMissing.Set(AUTOSAVE_INI, "AutoSave", "IntervalInMinutes", "15");
			PendingItem declarationOff = MakeItem(AUTOSAVE_INI, AUTOSAVE_DLL, CreationSource::Declaration, {
				MakeEdit("AutoSave", "IntervalInMinutes", "30"),
				MakeEdit("Admin", "Enabled", "false"),
			});
			declarationOff.createdKeys = MakeAutoSaveKeys();
			PendingWrites declaration;
			declaration.Add(declarationOff, autoSaveMissing);
			PendingItem declarationOn = declarationOff;
			declarationOn.edits = { MakeEdit("Admin", "Enabled", "true") };
			declaration.Add(declarationOn, autoSaveMissing);
			CHECK_EQUAL(run, DescribeQueue(declaration), "C:\\Games\\SimCity 4\\Plugins\\SC4AutoSave.ini < C:\\Games\\SimCity 4\\Plugins\\SC4AutoSave.dll: Declaration; create {AutoSave/IntervalInMinutes=15|AutoSave/SaveOnPause=false|} required {} edit {AutoSave/IntervalInMinutes=30|}\n");

			// What that creation writes at the flush: the declaration's keys with the edit, and no
			// [Admin], so the mod runs
			if (CHECK_EQUAL(run, declaration.GetItems().size(), 1))
			{
				PendingItem const& item = declaration.GetItems().front();
				FlushAction const action = PlanFlush(item, { .isDllPresent = true, .isTargetPresent = false, .isPacnewPresent = false });
				CHECK_EQUAL(run, action, FlushAction::CreateFromDeclaration);
				CHECK_EQUAL(run, BuildCreatedFile(item, action), "; Created by SC4 Options API\n[AutoSave]\nIntervalInMinutes=30\nSaveOnPause=false\n");
			}
		}

		/**
		 * G10 for targets that do not exist yet (6.3), with a TargetFileState answering as its
		 * contract says. Row B's Default (5), WhenMissing (15) and _sc4pacnew value (10) all
		 * differ, so a test sees which one a dropped edit was compared with and which one the
		 * creation writes: the player's last choice must end in the file whichever it was.
		 */
		void TestMissingTargets(TestRun& run)
		{
			// Created from the declaration: the page shows each row at its WhenMissing, and the
			// item's created keys hold the same, not the Defaults (A=1, B=5)
			MissingTarget declared;
			declared.SetWhenMissing("S", "A", "1");
			declared.SetWhenMissing("S", "B", "15");
			PendingItem item = MakeItem(QUERY_INI, QUERY_DLL, CreationSource::Declaration, { MakeEdit("S", "A", "2"), MakeEdit("S", "B", "15") });
			item.createdKeys = { MakeEdit("S", "A", "1"), MakeEdit("S", "B", "15") };

			run.BeginCase("G10: a row set to its WhenMissing ends there in a file created from the declaration");
			PendingWrites declaration;
			declaration.Add(item, declared);
			CHECK_EQUAL(run, DescribeQueuedEdits(declaration, QUERY_INI), "S/A=2|");
			if (CHECK_EQUAL(run, declaration.GetItems().size(), 1))
			{
				CHECK_EQUAL(run, FlushMissingTarget(run, declaration.GetItems().front(), ""), "; Created by SC4 Options API\n[S]\nA=2\nB=15\n");
			}

			run.BeginCase("G10: a row set to its Default ends there in a file created from the declaration");
			item.edits = { MakeEdit("S", "B", "5") };
			PendingWrites toDefault;
			toDefault.Add(item, declared);
			if (CHECK_EQUAL(run, toDefault.GetItems().size(), 1))
			{
				std::string const created = FlushMissingTarget(run, toDefault.GetItems().front(), "");
				CHECK_EQUAL(run, ReadFlushedValue(run, created, "S", "A"), "1");
				CHECK_EQUAL(run, ReadFlushedValue(run, created, "S", "B"), "5");
			}

			// Put back at a later opening: the queued Default goes, and with it the creation
			run.BeginCase("G10: a row set back to its WhenMissing at a later Accept leaves nothing to create");
			item.edits = { MakeEdit("S", "B", "15") };
			toDefault.Add(item, declared);
			CHECK(run, toDefault.IsEmpty());

			// Created from _sc4pacnew: B shows the file's 10, and C, which the file lacks, its
			// WhenMissing 7. The created keys, the fallback when that file is gone at the flush,
			// hold what the page shows as well.
			MissingTarget pacnew;
			CHECK(run, pacnew.SetPacnew(ROWS_PACNEW_FILE));
			pacnew.SetWhenMissing("S", "A", "1");
			pacnew.SetWhenMissing("S", "B", "15");
			pacnew.SetWhenMissing("S", "C", "7");
			item = MakeItem(QUERY_INI, QUERY_DLL, CreationSource::Pacnew, { MakeEdit("S", "A", "2"), MakeEdit("S", "B", "15") });
			item.createdKeys = { MakeEdit("S", "A", "1"), MakeEdit("S", "B", "10"), MakeEdit("S", "C", "7") };

			run.BeginCase("G10: a row set to its WhenMissing ends there in a file created from _sc4pacnew");
			PendingWrites copied;
			copied.Add(item, pacnew);
			CHECK_EQUAL(run, DescribeQueuedEdits(copied, QUERY_INI), "S/A=2|S/B=15|");
			if (CHECK_EQUAL(run, copied.GetItems().size(), 1))
			{
				CHECK_EQUAL(run, FlushMissingTarget(run, copied.GetItems().front(), ROWS_PACNEW_FILE), "[S]\r\nA=2\r\nB=15\r\n");
				CHECK_EQUAL(run, FlushMissingTarget(run, copied.GetItems().front(), ""), "; Created by SC4 Options API\n[S]\nA=2\nB=15\nC=7\n");
			}

			run.BeginCase("G10: that row alone still creates the file from _sc4pacnew");
			item.edits = { MakeEdit("S", "B", "15") };
			PendingWrites alone;
			alone.Add(item, pacnew);
			if (CHECK_EQUAL(run, alone.GetItems().size(), 1))
			{
				CHECK_EQUAL(run, ReadFlushedValue(run, FlushMissingTarget(run, alone.GetItems().front(), ROWS_PACNEW_FILE), "S", "B"), "15");
			}

			run.BeginCase("G10: the _sc4pacnew value, or the WhenMissing of a key it lacks, chosen creates nothing");
			item.edits = { MakeEdit("S", "B", "10"), MakeEdit("S", "C", "7") };
			PendingWrites shown;
			shown.Add(item, pacnew);
			CHECK(run, shown.IsEmpty());

			// Rows the player left alone end at what the page showed, from the _sc4pacnew file or,
			// when it is gone at the flush, from the created keys
			run.BeginCase("G10: untouched rows of a file created from _sc4pacnew stay as the page showed them");
			item.edits = { MakeEdit("S", "C", "8") };
			PendingWrites untouched;
			untouched.Add(item, pacnew);
			if (CHECK_EQUAL(run, untouched.GetItems().size(), 1))
			{
				CHECK_EQUAL(run, FlushMissingTarget(run, untouched.GetItems().front(), ROWS_PACNEW_FILE), "[S]\r\nA=1\r\nB=10\r\nC=8\r\n");
				CHECK_EQUAL(run, FlushMissingTarget(run, untouched.GetItems().front(), ""), "; Created by SC4 Options API\n[S]\nA=1\nB=10\nC=8\n");
			}
		}

		/**
		 * Required and Hidden keys (6.2 rule 8): added where a file the flush writes lacks them,
		 * never changing a key it holds, never dropped as held and never keeping an item alone.
		 */
		void TestRequiredKeys(TestRun& run)
		{
			// SC4AutoSave as 4.7 declares it, every row Required with case, its _sc4pacnew file
			// lacking two keys, so the mod keeps failing until both are there. The page shows the
			// two missing rows at their WhenMissing, which is their Default here.
			MissingTarget autoSave;
			CHECK(run, autoSave.SetPacnew(AUTOSAVE_PARTIAL_PACNEW));
			for (PendingEdit const& required : MakeAutoSaveRequiredKeys())
			{
				autoSave.SetWhenMissing(required.section, required.key, required.value);
			}

			run.BeginCase("Required keys: SC4AutoSave's partial _sc4pacnew file gets the keys it lacks");
			PendingItem item = MakeItem(AUTOSAVE_INI, AUTOSAVE_DLL, CreationSource::Pacnew, { MakeRuledEdit("AutoSave", "IntervalInMinutes", "30", NameMatch::WithCase, CommentsAfterValues::Drop) });
			item.requiredKeys = MakeAutoSaveRequiredKeys();
			PendingWrites queue;
			queue.Add(item, autoSave);
			if (CHECK_EQUAL(run, queue.GetItems().size(), 1))
			{
				PendingItem const& queued = queue.GetItems().front();
				CHECK_EQUAL(run, DescribeEdits(queued.requiredKeys), DescribeEdits(MakeAutoSaveRequiredKeys()));
				IniDocument const pacnew = LoadDocument(run, AUTOSAVE_PARTIAL_PACNEW);
				IniDocument copy = pacnew;
				RefusedWrites refused;
				CHECK(run, ApplyPendingEdits(copy, queued, refused));
				CHECK_EQUAL(run, copy.Save(), "[AutoSave]\nIntervalInMinutes=30\nFastSave=true\nIgnoreTimePaused=true\nLogSaveEvents=true\n");
				CHECK(run, IsFaithfulEdit(pacnew, copy));
			}

			// The FileRequired page's creation box with no edit: the copy is the repair asked for
			run.BeginCase("Required keys: a creation request alone repairs the copy");
			PendingItem repair = MakeItem(AUTOSAVE_INI, AUTOSAVE_DLL, CreationSource::Pacnew, {});
			repair.requiredKeys = MakeAutoSaveRequiredKeys();
			repair.isCreationRequested = true;
			CHECK_EQUAL(run, FlushMissingTarget(run, repair, AUTOSAVE_PARTIAL_PACNEW), "[AutoSave]\nIntervalInMinutes=15\nFastSave=true\nIgnoreTimePaused=true\nLogSaveEvents=true\n");

			// Its own SC4AutoSave.ini while the DLL is not loaded, which is its loader ini, so the
			// edit waits for the flush. FastSave=1 is not the Default's spelling but is the file's,
			// and stays.
			run.BeginCase("Required keys: a partial file edited in place gets the keys it lacks and keeps the ones it holds");
			IniDocument const partial = LoadDocument(run, AUTOSAVE_PARTIAL_INI);
			IniDocument edited = partial;
			RefusedWrites refused;
			CHECK(run, ApplyPendingEdits(edited, item, refused));
			CHECK_EQUAL(run, edited.Save(), "[AutoSave]\r\nIntervalInMinutes=30\r\nFastSave=1\r\nIgnoreTimePaused=true\r\nLogSaveEvents=true\r\n");
			CHECK(run, IsFaithfulEdit(partial, edited));

			// Under MatchCase a key spelled otherwise is another key to the mod's reader
			run.BeginCase("Required keys: looked up under their own match");
			IniDocument spelled = LoadDocument(run, "[AutoSave]\nintervalinminutes=15\nFastSave=true\nIgnoreTimePaused=false\nLogSaveEvents=false\n");
			PendingItem onlyRequired = MakeItem(AUTOSAVE_INI, AUTOSAVE_DLL, CreationSource::None, {});
			onlyRequired.requiredKeys = MakeAutoSaveRequiredKeys();
			CHECK(run, ApplyPendingEdits(spelled, onlyRequired, refused));
			CHECK_EQUAL(run, spelled.Save(), "[AutoSave]\nintervalinminutes=15\nFastSave=true\nIgnoreTimePaused=false\nLogSaveEvents=false\nIntervalInMinutes=15\n");

			run.BeginCase("Required keys: an edit of the same key gives it the player's value");
			IniDocument lacking = LoadDocument(run, "[S]\nA=1\n");
			PendingItem both = MakeItem(QUERY_INI, QUERY_DLL, CreationSource::None, { MakeEdit("S", "K", "9") });
			both.requiredKeys = { MakeEdit("S", "K", "1"), MakeEdit("S", "A", "5") };
			CHECK(run, ApplyPendingEdits(lacking, both, refused));
			CHECK_EQUAL(run, lacking.Save(), "[S]\nA=1\nK=9\n");

			run.BeginCase("Required keys: a missing section is appended once, its keys in order");
			IniDocument other = LoadDocument(run, "[Other]\nX=1");
			PendingItem section = MakeItem(QUERY_INI, QUERY_DLL, CreationSource::None, {});
			section.requiredKeys = { MakeEdit("S", "A", "1"), MakeEdit("S", "B", "2") };
			CHECK(run, ApplyPendingEdits(other, section, refused));
			CHECK_EQUAL(run, other.Save(), "[Other]\nX=1\n\n[S]\nA=1\nB=2\n");

			// A duplicate or an unusual header makes the row read-only, which the page reports:
			// the required key is left alone there rather than refused
			run.BeginCase("Required keys: read-only sections and keys are left alone");
			std::string_view const readOnlyBytes = "[Dup]\nKey=1\nKey=2\n[Twice]\nA=1\n[Twice]\nB=1\n[Odd]\nK=1\n[ Odd ]\nX=1\n";
			IniDocument readOnly = LoadDocument(run, readOnlyBytes);
			PendingItem untouchable = MakeItem(QUERY_INI, QUERY_DLL, CreationSource::None, {});
			untouchable.requiredKeys = { MakeEdit("Dup", "Key", "5"), MakeEdit("Twice", "C", "1"), MakeEdit("Odd", "New", "1") };
			CHECK(run, ApplyPendingEdits(readOnly, untouchable, refused));
			CHECK_EQUAL(run, JoinIndices(refused.requiredKeys), "");
			CHECK_EQUAL(run, readOnly.Save(), readOnlyBytes);

			// Under Keep a value holding ';' would be cut by the mod's reader, so the editor
			// refuses it; it is listed by its own index, apart from the edits
			run.BeginCase("Required keys: a refused one is listed");
			IniDocument keep = LoadDocument(run, "[S]\nA=1\n");
			PendingItem refusing = MakeItem(QUERY_INI, QUERY_DLL, CreationSource::None, { MakeEdit("S", "A", "2") });
			refusing.requiredKeys = { MakeEdit("S", "B", "1"), MakeRuledEdit("S", "C", "a;b", NameMatch::IgnoringCase, CommentsAfterValues::Keep) };
			CHECK(run, !ApplyPendingEdits(keep, refusing, refused));
			CHECK_EQUAL(run, JoinIndices(refused.edits), "");
			CHECK_EQUAL(run, JoinIndices(refused.requiredKeys), "1");
			CHECK_EQUAL(run, keep.Save(), "[S]\nA=2\nB=1\n");

			// FileValues says every required key is held, as the file would if it had them all;
			// the queue still keeps them, as it never asks
			run.BeginCase("Required keys: never dropped as held");
			FileValues files;
			for (PendingEdit const& required : MakeAutoSaveRequiredKeys())
			{
				files.Set(AUTOSAVE_INI, required.section, required.key, required.value);
			}

			PendingWrites kept;
			kept.Add(item, files);
			kept.Prune(files);
			if (CHECK_EQUAL(run, kept.GetItems().size(), 1))
			{
				CHECK_EQUAL(run, DescribeEdits(kept.GetItems().front().requiredKeys), DescribeEdits(MakeAutoSaveRequiredKeys()));
			}

			run.BeginCase("Required keys alone keep nothing");
			files.Set(AUTOSAVE_INI, "AutoSave", "IntervalInMinutes", "30");
			kept.Prune(files);
			CHECK(run, kept.IsEmpty());
			PendingWrites none;
			CHECK(run, none.Add(item, files));
			CHECK(run, none.IsEmpty());

			// Created keys normally list every row; a required key they lack is added, one they or
			// an edit give is not changed, whatever the case of its names
			run.BeginCase("Required keys: a file created from the declaration gets those its keys and edits lack");
			PendingItem declared = MakeItem(QUERY_INI, QUERY_DLL, CreationSource::Declaration, { MakeEdit("S", "B", "2") });
			declared.createdKeys = { MakeEdit("S", "A", "1") };
			declared.requiredKeys = { MakeEdit("s", "a", "9"), MakeEdit("S", "B", "9"), MakeEdit("S", "C", "3"), MakeEdit("T", "D", "4") };
			CHECK_EQUAL(run, BuildCreatedFile(declared, FlushAction::CreateFromDeclaration), "; Created by SC4 Options API\n[S]\nA=1\nB=2\nC=3\n\n[T]\nD=4\n");

			run.BeginCase("Required keys: a loader ini created from edits alone holds none");
			CHECK_EQUAL(run, BuildCreatedFile(declared, FlushAction::CreateFromEdits), "; Created by SC4 Options API\n[S]\nB=2\n");
		}

		/**
		 * Add refuses a merge whose Pending.ini Load would refuse as too large, changing
		 * nothing.
		 */
		void TestQueueSize(TestRun& run)
		{
			// Items of 400 edits of 1024 bytes, the most a declaration's Text rows hold: two fit
			// in Pending.ini's 1 MiB, a third would not
			FileValues files;
			std::string const value(1024, 'x');
			std::vector<PendingItem> large;
			for (char const name : { 'A', 'B', 'C' })
			{
				PendingItem item = MakeItem(std::string("C:\\Plugins\\") + name + ".ini", std::string("C:\\Plugins\\") + name + ".dll", CreationSource::None, {});
				for (int row = 0; row < 400; ++row)
				{
					item.edits.push_back(MakeEdit("Settings", "Row" + std::to_string(row), value));
				}

				large.push_back(item);
			}

			run.BeginCase("Add: a queue Pending.ini can hold is taken");
			PendingWrites queue;
			CHECK(run, queue.Add(large[0], files));
			CHECK(run, queue.Add(large[1], files));
			std::string const before = queue.Save();
			CHECK(run, before.size() <= MAXIMUM_INI_BYTES);

			run.BeginCase("Add refuses a new target that would take Pending.ini over 1 MiB");
			CHECK(run, !queue.Add(large[2], files));
			CHECK_EQUAL(run, queue.Save(), before);

			// The queued item would grow past the limit; refused, it keeps its 400 edits
			run.BeginCase("Add refuses edits to a queued target that would take Pending.ini over 1 MiB");
			PendingItem grown = large[0];
			grown.edits.clear();
			for (int row = 400; row < 600; ++row)
			{
				grown.edits.push_back(MakeEdit("Settings", "Row" + std::to_string(row), value));
			}

			CHECK(run, !queue.Add(grown, files));
			CHECK_EQUAL(run, queue.Save(), before);

			// What was taken is what the next start reads back
			run.BeginCase("Load reads back the largest queue Add takes");
			PendingWrites loaded;
			std::vector<std::string> problems;
			CHECK(run, loaded.Load(before, problems));
			CHECK_EQUAL(run, loaded.GetItems().size(), 2);

			// The limit itself: one more item whose value fills Pending.ini to exactly 1 MiB is
			// taken, as Load takes that size, and one byte more is not
			run.BeginCase("Add: Pending.ini at exactly 1 MiB is taken, one byte more is not");
			PendingItem filler = MakeItem(QUERY_INI, QUERY_DLL, CreationSource::None, { MakeEdit("S", "K", "") });
			PendingWrites measured = queue;
			CHECK(run, measured.Add(filler, files));

			// A queue already past the limit, as a failure above leaves it, has no room to fill
			// and would make the subtraction wrap
			if (!CHECK(run, measured.Save().size() <= MAXIMUM_INI_BYTES))
			{
				return;
			}

			size_t const room = MAXIMUM_INI_BYTES - measured.Save().size();
			filler.edits[0].value.assign(room + 1, 'y');
			CHECK(run, !queue.Add(filler, files));
			CHECK_EQUAL(run, queue.Save(), before);
			filler.edits[0].value.assign(room, 'y');
			CHECK(run, queue.Add(filler, files));
			CHECK_EQUAL(run, queue.Save().size(), MAXIMUM_INI_BYTES);
			CHECK(run, loaded.Load(queue.Save(), problems));
			CHECK_EQUAL(run, loaded.GetItems().size(), 3);
		}

		/**
		 * Prune: edits back to what their files hold go, and items left empty, as at a
		 * new opening.
		 */
		void TestPrune(TestRun& run)
		{
			FileValues files;
			PendingWrites queue;
			queue.Add(MakeItem(AUTOSAVE_INI, AUTOSAVE_DLL, CreationSource::None, { MakeEdit("S", "A", "5"), MakeEdit("S", "B", "6") }), files);
			queue.Add(MakeItem(QUERY_INI, QUERY_DLL, CreationSource::None, { MakeEdit("S", "C", "1") }), files);
			PendingItem requested = MakeItem(PROBE_INI, PROBE_DLL, CreationSource::Declaration, { MakeEdit("S", "D", "1") });
			requested.isCreationRequested = true;
			queue.Add(requested, files);

			run.BeginCase("Prune: nothing held, nothing changes");
			std::string const before = queue.Save();
			queue.Prune(files);
			CHECK_EQUAL(run, queue.Save(), before);

			// The player edited the files by hand, or another tool did, between two sessions
			run.BeginCase("Prune: edits the files caught up with go, and items left empty");
			files.Set(AUTOSAVE_INI, "S", "A", "5");
			files.Set(QUERY_INI, "S", "C", "1");
			files.Set(PROBE_INI, "S", "D", "1");
			queue.Prune(files);
			CHECK_EQUAL(run, DescribeQueue(queue),
				"C:\\Games\\SimCity 4\\Plugins\\SC4AutoSave.ini < C:\\Games\\SimCity 4\\Plugins\\SC4AutoSave.dll: None; create {} required {} edit {S/B=6|}\n"
				+ std::string(PROBE_INI) + " < " + PROBE_DLL + ": Declaration, requested; create {} required {} edit {}\n");

			run.BeginCase("Prune: an empty queue stays empty");
			PendingWrites empty;
			empty.Prune(files);
			CHECK(run, empty.IsEmpty());
		}

		/** Remove, as after the flush wrote an item. */
		void TestRemove(TestRun& run)
		{
			FileValues files;
			PendingWrites queue;
			queue.Add(MakeItem(AUTOSAVE_INI, AUTOSAVE_DLL, CreationSource::None, { MakeEdit("S", "A", "1") }), files);
			queue.Add(MakeItem(PROBE_INI, PROBE_DLL, CreationSource::Edits, { MakeEdit("Admin", "Enabled", "false") }), files);

			run.BeginCase("Remove: a target's item, its path in another case");
			CHECK(run, queue.Remove("C:\\GAMES\\SIMCITY 4\\PLUGINS\\SC4AUTOSAVE.INI"));
			CHECK(run, FindQueued(queue, AUTOSAVE_INI) == nullptr);
			CHECK(run, FindQueued(queue, PROBE_INI) != nullptr);

			run.BeginCase("Remove: a target not queued");
			CHECK(run, !queue.Remove(AUTOSAVE_INI));
			CHECK(run, !queue.Remove(QUERY_INI));
			CHECK_EQUAL(run, queue.GetItems().size(), 1);

			run.BeginCase("Remove: the last item");
			CHECK(run, queue.Remove(PROBE_INI));
			CHECK(run, queue.IsEmpty());
			CHECK(run, !queue.Remove(PROBE_INI));
		}

		/** FindQueuedValue: the value the page shows over the file's, from the edits only. */
		void TestFindQueuedValue(TestRun& run)
		{
			FileValues files;
			PendingWrites queue;
			PendingItem item = MakeItem(AUTOSAVE_INI, AUTOSAVE_DLL, CreationSource::Declaration, { MakeEdit("AutoSave", "IntervalInMinutes", "30"), MakeEdit("AutoSave", "Label", "") });
			item.createdKeys = MakeAutoSaveKeys();
			item.requiredKeys = { MakeEdit("AutoSave", "LogSaveEvents", "true") };
			queue.Add(item, files);

			run.BeginCase("FindQueuedValue: an edit, names and path in any case");
			std::string value;
			CHECK(run, queue.FindQueuedValue(AUTOSAVE_INI, "AutoSave", "IntervalInMinutes", value));
			CHECK_EQUAL(run, value, "30");
			value.clear();
			CHECK(run, queue.FindQueuedValue("c:\\games\\simcity 4\\plugins\\sc4autosave.ini", "AUTOSAVE", "intervalinminutes", value));
			CHECK_EQUAL(run, value, "30");

			run.BeginCase("FindQueuedValue: an empty value is found");
			value = "unchanged";
			CHECK(run, queue.FindQueuedValue(AUTOSAVE_INI, "AutoSave", "Label", value));
			CHECK_EQUAL(run, value, "");

			// A created key is what a missing file shows already, and a required key never changes
			// a value the file holds; only edits show over it
			run.BeginCase("FindQueuedValue: not a created or required key, another key, section or target");
			value = "unchanged";
			CHECK(run, !queue.FindQueuedValue(AUTOSAVE_INI, "AutoSave", "SaveOnPause", value));
			CHECK(run, !queue.FindQueuedValue(AUTOSAVE_INI, "AutoSave", "LogSaveEvents", value));
			CHECK(run, !queue.FindQueuedValue(AUTOSAVE_INI, "AutoSave", "Missing", value));
			CHECK(run, !queue.FindQueuedValue(AUTOSAVE_INI, "Other", "IntervalInMinutes", value));
			CHECK(run, !queue.FindQueuedValue(QUERY_INI, "AutoSave", "IntervalInMinutes", value));
			CHECK_EQUAL(run, value, "unchanged");
		}

		/** Pending.ini's text, pinned byte for byte. */
		void TestSaveText(TestRun& run)
		{
			FileValues files;

			run.BeginCase("Save: an empty queue");
			PendingWrites empty;
			CHECK_EQUAL(run, empty.Save(), EMPTY_QUEUE);

			run.BeginCase("Save: the shared brief's example");
			PendingItem item = MakeItem(AUTOSAVE_INI, AUTOSAVE_DLL, CreationSource::Pacnew, { MakeRuledEdit("AutoSave", "IntervalInMinutes", "30", NameMatch::WithCase, CommentsAfterValues::Drop) });
			item.createdKeys = { MakeRuledEdit("AutoSave", "IntervalInMinutes", "15", NameMatch::WithCase, CommentsAfterValues::Drop) };
			item.requiredKeys = { MakeRuledEdit("AutoSave", "IgnoreTimePaused", "true", NameMatch::WithCase, CommentsAfterValues::Drop) };
			PendingWrites queue;
			queue.Add(item, files);
			CHECK_EQUAL(run, queue.Save(), EXAMPLE_QUEUE);

			run.BeginCase("Load: the shared brief's example");
			PendingWrites loaded;
			std::vector<std::string> problems;
			CHECK(run, loaded.Load(EXAMPLE_QUEUE, problems));
			CHECK_EQUAL(run, JoinLines(problems), "");
			CHECK_EQUAL(run, DescribeQueue(loaded), DescribeQueue(queue));
		}

		/**
		 * Save then Load gives the same queue, with every Source, Match, Comments and
		 * request value.
		 */
		void TestRoundTrips(TestRun& run)
		{
			FileValues files;
			PendingWrites queue;

			PendingItem pacnew = MakeItem(AUTOSAVE_INI, AUTOSAVE_DLL, CreationSource::Pacnew, { MakeRuledEdit("AutoSave", "IntervalInMinutes", "30", NameMatch::WithCase, CommentsAfterValues::Keep) });
			pacnew.createdKeys = {
				MakeRuledEdit("AutoSave", "IntervalInMinutes", "15", NameMatch::WithCase, CommentsAfterValues::Keep),
				MakeEdit("AutoSave", "Empty", ""),
			};
			pacnew.requiredKeys = {
				MakeRuledEdit("AutoSave", "LogSaveEvents", "true", NameMatch::WithCase, CommentsAfterValues::Keep),
				MakeEdit("Other", "Blank", ""),
			};
			queue.Add(pacnew, files);

			PendingItem edits = MakeItem(PROBE_INI, PROBE_DLL, CreationSource::Edits, { MakeEdit("Admin", "Enabled", "false") });
			edits.isCreationRequested = true;
			queue.Add(edits, files);

			// Names and values that would read as another kind of line on their own (a comment, a
			// header, a key), and UTF-8: Pending.ini holds each as text after its key's '='
			PendingItem declaration = MakeItem("D:\\Spiele\\Sim City\\Plugins\\Caf\xC3\xA9 Mod.ini", "D:\\Spiele\\Sim City\\Plugins\\Caf\xC3\xA9 Mod.dll", CreationSource::Declaration, {
				MakeEdit("My Section", "My Key", "a=b"),
				MakeRuledEdit("S", "Semicolon", "x ; y", NameMatch::IgnoringCase, CommentsAfterValues::Drop),
				MakeEdit("S", "Hash", "#1"),
				MakeEdit("S", "Leading", ";lead"),
				MakeEdit("S", "Equals", "="),
				MakeEdit("S", "Bracket", "[x]"),
				MakeEdit("S", "Empty", ""),
				MakeEdit("S", "Japanese", "\xE6\x97\xA5\xE6\x9C\xAC"),
				MakeEdit("S", "Inner", "a \t b"),
			});
			declaration.createdKeys = { MakeRuledEdit("[Odd]", "Key=", "v", NameMatch::WithCase, CommentsAfterValues::Keep) };
			declaration.isCreationRequested = true;
			queue.Add(declaration, files);

			queue.Add(MakeItem(QUERY_INI, QUERY_DLL, CreationSource::None, { MakeRuledEdit("Sounds", "QuerySound", "off", NameMatch::IgnoringCase, CommentsAfterValues::Keep) }), files);

			run.BeginCase("Save and Load: every field comes back");
			std::string const text = queue.Save();
			PendingWrites loaded;
			loaded.Add(MakeItem("C:\\Old.ini", "C:\\Old.dll", CreationSource::None, { MakeEdit("S", "K", "1") }), files);
			std::vector<std::string> problems = { "an earlier problem" };
			CHECK(run, loaded.Load(text, problems));
			CHECK_EQUAL(run, JoinLines(problems), "");
			CHECK_EQUAL(run, loaded.GetItems().size(), 4);
			CHECK_EQUAL(run, DescribeQueue(loaded), DescribeQueue(queue));
			CHECK_EQUAL(run, loaded.Save(), text);
			CHECK(run, FindQueued(loaded, "C:\\Old.ini") == nullptr);

			// Every item as Add took it, so the descriptions above are not of something else
			CHECK_EQUAL(run, DescribeQueue(queue),
				"C:\\Games\\SimCity 4\\Plugins\\SC4AutoSave.ini < C:\\Games\\SimCity 4\\Plugins\\SC4AutoSave.dll: Pacnew; create {AutoSave/IntervalInMinutes=15 [WithCase] [Keep]|AutoSave/Empty=|} required {AutoSave/LogSaveEvents=true [WithCase] [Keep]|Other/Blank=|} edit {AutoSave/IntervalInMinutes=30 [WithCase] [Keep]|}\n"
				+ std::string(PROBE_INI) + " < " + PROBE_DLL + ": Edits, requested; create {} required {} edit {Admin/Enabled=false|}\n"
				"D:\\Spiele\\Sim City\\Plugins\\Caf\xC3\xA9 Mod.ini < D:\\Spiele\\Sim City\\Plugins\\Caf\xC3\xA9 Mod.dll: Declaration, requested; create {[Odd]/Key==v [WithCase] [Keep]|} required {} edit {My Section/My Key=a=b|S/Semicolon=x ; y|S/Hash=#1|S/Leading=;lead|S/Equals==|S/Bracket=[x]|S/Empty=|S/Japanese=\xE6\x97\xA5\xE6\x9C\xAC|S/Inner=a \t b|}\n"
				"C:\\Games\\SimCity 4\\Plugins\\QueryUIHooks.ini < C:\\Games\\SimCity 4\\Plugins\\QueryUIHooks.dll: None; create {} required {} edit {Sounds/QuerySound=off [Keep]|}\n");

			// A player who saved the file in Notepad may have given it CRLF and a mark
			run.BeginCase("Load: CRLF endings and a byte order mark");
			std::string windows = "\xEF\xBB\xBF";
			for (char const character : text)
			{
				if (character == '\n')
				{
					windows.push_back('\r');
				}

				windows.push_back(character);
			}

			PendingWrites fromWindows;
			CHECK(run, fromWindows.Load(windows, problems));
			CHECK_EQUAL(run, JoinLines(problems), "");
			CHECK_EQUAL(run, DescribeQueue(fromWindows), DescribeQueue(queue));

			run.BeginCase("Load: names and words in any case, spaces around '=', a key repeated");
			std::string_view const loose =
				"[queue]\n"
				"format = 1\n"
				"[file]\n"
				"TARGET = C:\\X.ini\n"
				"dll=C:\\Wrong.dll\n"
				"Dll=C:\\X.dll\n"
				"source=DECLARATION\n"
				"creationrequested=No\n"
				"[EDIT]\n"
				"section=S\n"
				"key=K\n"
				"value=1\n"
				"match=WITHCASE\n"
				"comments=KEEP\n"
				"[required]\n"
				"section=S\n"
				"key=R\n"
				"value=3\n"
				"match=withcase\n"
				"comments=drop\n"
				"[edit]\n"
				"Section=s\n"
				"Key=k\n"
				"Value=2\n"
				"Match=IgnoringCase\n"
				"Comments=Drop\n";
			PendingWrites fromLoose;
			CHECK(run, fromLoose.Load(loose, problems));
			CHECK_EQUAL(run, JoinLines(problems), "");
			CHECK_EQUAL(run, DescribeQueue(fromLoose), "C:\\X.ini < C:\\X.dll: Declaration; create {} required {S/R=3 [WithCase]|} edit {s/k=2|}\n");
		}

		/** Load refuses text that is not a queue this plugin wrote, leaving the queue empty. */
		void TestLoadRefusals(TestRun& run)
		{
			FileValues files;
			for (RefusedBytes const& refused : REFUSED_BYTES)
			{
				std::string name = "Load refuses ";
				name.append(refused.name);
				run.BeginCase(name);

				PendingWrites queue;
				queue.Add(MakeItem(AUTOSAVE_INI, AUTOSAVE_DLL, CreationSource::None, { MakeEdit("S", "K", "1") }), files);
				std::vector<std::string> problems;
				CHECK(run, !queue.Load(refused.bytes, problems));
				CHECK(run, queue.IsEmpty());
				CHECK_EQUAL(run, problems.size(), 1);
			}

			run.BeginCase("Load refuses over 1 MiB");
			std::string large(EMPTY_QUEUE);
			large.append(MAXIMUM_INI_BYTES, ';');
			PendingWrites queue;
			std::vector<std::string> problems;
			CHECK(run, !queue.Load(large, problems));
			CHECK_EQUAL(run, JoinLines(problems), "Pending.ini is over 1 MiB, so it was not read\n");

			run.BeginCase("Load: what each refusal says");
			CHECK(run, !queue.Load("\0"sv, problems));
			CHECK_EQUAL(run, JoinLines(problems), "Pending.ini holds UTF-16 or NUL bytes, so it was not read\n");
			CHECK(run, !queue.Load("[Queue]\nFormat=2\n", problems));
			CHECK_EQUAL(run, JoinLines(problems), "Pending.ini does not start with [Queue] and Format=1, so it was not read\n");

			// Comments and blank lines before the header are what the plugin writes there; other
			// lines before it are passed over too
			run.BeginCase("Load: lines before [Queue] are passed over");
			CHECK(run, queue.Load("; note\n\nstray\nFormat=2\n[Queue]\nFormat=1\n", problems));
			CHECK(run, queue.IsEmpty());
			CHECK_EQUAL(run, JoinLines(problems), "");
		}

		/** Load skips each part it cannot read, names it, and reads the rest. */
		void TestLoadSkips(TestRun& run)
		{
			run.BeginCase("Load: damaged parts skipped and named, the rest read");
			PendingWrites queue;
			std::vector<std::string> problems;
			CHECK(run, queue.Load(DAMAGED_QUEUE, problems));
			CHECK_EQUAL(run, JoinLines(problems), DAMAGED_QUEUE_PROBLEMS);
			CHECK_EQUAL(run, DescribeQueue(queue), DAMAGED_QUEUE_ITEMS);

			// Add would not keep these items, and flushed they would create files from created
			// keys alone, or a loader ini holding only its comment line
			run.BeginCase("Load: an item left with no edits and no creation request is dropped and named");
			CHECK(run, queue.Load(LEFT_EMPTY_QUEUE, problems));
			CHECK_EQUAL(run, JoinLines(problems), LEFT_EMPTY_QUEUE_PROBLEMS);
			CHECK_EQUAL(run, DescribeQueue(queue), "C:\\Plugins\\Kept.ini < C:\\Plugins\\Kept.dll: Declaration, requested; create {} required {} edit {}\n");
		}

		/** CountItemChanges: one per edit, one for a creation asked for alone. */
		void TestCountItemChanges(TestRun& run)
		{
			run.BeginCase("CountItemChanges: edits, a creation asked for alone, both, neither");

			PendingItem edits = MakeItem(AUTOSAVE_INI, AUTOSAVE_DLL, CreationSource::None, { MakeEdit("Admin", "Enabled", "false"), MakeEdit("AutoSave", "IntervalInMinutes", "30") });
			CHECK_EQUAL(run, CountItemChanges(edits), static_cast<size_t>(2));

			PendingItem requested = MakeItem(AUTOSAVE_INI, AUTOSAVE_DLL, CreationSource::Pacnew, {});
			requested.isCreationRequested = true;
			CHECK_EQUAL(run, CountItemChanges(requested), static_cast<size_t>(1));

			// Beside edits the request is part of them: the file they go into is made anyway
			edits.isCreationRequested = true;
			CHECK_EQUAL(run, CountItemChanges(edits), static_cast<size_t>(2));

			PendingItem const empty = MakeItem(AUTOSAVE_INI, AUTOSAVE_DLL, CreationSource::None, {});
			CHECK_EQUAL(run, CountItemChanges(empty), static_cast<size_t>(0));
		}

		/** PlanFlush in every branch. */
		void TestPlanFlush(TestRun& run)
		{
			for (PlanCase const& planCase : PLAN_CASES)
			{
				std::string name = "PlanFlush: ";
				name.append(planCase.name);
				run.BeginCase(name);

				PendingItem item = MakeItem(AUTOSAVE_INI, AUTOSAVE_DLL, planCase.source, { MakeEdit("Admin", "Enabled", "false") });
				if (planCase.hasCreatedKeys)
				{
					item.createdKeys = MakeAutoSaveKeys();
				}

				CHECK_EQUAL(run, PlanFlush(item, planCase.facts), planCase.action);
			}
		}

		/** BuildCreatedFile for both actions it builds, and nothing for the others. */
		void TestCreatedFiles(TestRun& run)
		{
			// Created keys in two sections, AutoSave coming back after Other; edits overriding a
			// created key in another case, adding a key to a created section and adding a section
			PendingItem item = MakeItem(AUTOSAVE_INI, AUTOSAVE_DLL, CreationSource::Declaration, {
				MakeEdit("autosave", "intervalinminutes", "30"),
				MakeEdit("AutoSave", "NewKey", "5"),
				MakeEdit("Admin", "Enabled", "false"),
			});
			item.createdKeys = {
				MakeEdit("AutoSave", "IntervalInMinutes", "15"),
				MakeEdit("AutoSave", "SaveOnPause", "false"),
				MakeEdit("Other", "X", "1"),
				MakeEdit("AutoSave", "Late", "2"),
			};

			run.BeginCase("BuildCreatedFile: from the declaration, edits applied");
			std::string const fromDeclaration = BuildCreatedFile(item, FlushAction::CreateFromDeclaration);
			CHECK_EQUAL(run, fromDeclaration,
				"; Created by SC4 Options API\n"
				"[AutoSave]\n"
				"IntervalInMinutes=30\n"
				"SaveOnPause=false\n"
				"Late=2\n"
				"NewKey=5\n"
				"\n"
				"[Other]\n"
				"X=1\n"
				"\n"
				"[Admin]\n"
				"Enabled=false\n");

			// The file reads back as the editor reads it: each key once, with its value
			run.BeginCase("BuildCreatedFile: the file reads back");
			IniDocument const created = LoadDocument(run, fromDeclaration);
			CHECK(run, created.FindQuirks(NameMatch::IgnoringCase).duplicateSectionLines.empty());
			CHECK(run, created.FindQuirks(NameMatch::IgnoringCase).strayLines.empty());
			IniKeyLookup lookup = created.FindKey("AutoSave", "IntervalInMinutes", NameMatch::WithCase);
			CHECK_EQUAL(run, lookup.state, IniKeyState::Found);
			CHECK_EQUAL(run, lookup.value, "30");
			lookup = created.FindKey("AutoSave", "Late", NameMatch::IgnoringCase);
			CHECK_EQUAL(run, lookup.state, IniKeyState::Found);
			CHECK_EQUAL(run, lookup.value, "2");
			lookup = created.FindKey("Admin", "Enabled", NameMatch::IgnoringCase);
			CHECK_EQUAL(run, lookup.state, IniKeyState::Found);
			CHECK_EQUAL(run, lookup.value, "false");
			CHECK(run, !IsEnabledForGame(fromDeclaration));

			// The same item from its edits alone: the created keys are left out, and the first
			// edit of a section gives its spelling
			run.BeginCase("BuildCreatedFile: from edits alone, created keys left out");
			CHECK_EQUAL(run, BuildCreatedFile(item, FlushAction::CreateFromEdits),
				"; Created by SC4 Options API\n"
				"[autosave]\n"
				"intervalinminutes=30\n"
				"NewKey=5\n"
				"\n"
				"[Admin]\n"
				"Enabled=false\n");

			// What a DLL without an ini, switched off, gets when its declaration may not create
			// the file (6.5)
			run.BeginCase("BuildCreatedFile: [Admin] and Enabled=false alone");
			PendingItem const off = MakeItem(PROBE_INI, PROBE_DLL, CreationSource::Edits, { MakeEdit("Admin", "Enabled", "false") });
			std::string const bare = BuildCreatedFile(off, FlushAction::CreateFromEdits);
			CHECK_EQUAL(run, bare, "; Created by SC4 Options API\n[Admin]\nEnabled=false\n");
			CHECK(run, !IsEnabledForGame(bare));

			run.BeginCase("BuildCreatedFile: empty values, and an item without keys");
			PendingItem empty = MakeItem(AUTOSAVE_INI, AUTOSAVE_DLL, CreationSource::Declaration, {});
			empty.createdKeys = { MakeEdit("S", "Empty", "") };
			CHECK_EQUAL(run, BuildCreatedFile(empty, FlushAction::CreateFromDeclaration), "; Created by SC4 Options API\n[S]\nEmpty=\n");
			empty.createdKeys.clear();
			CHECK_EQUAL(run, BuildCreatedFile(empty, FlushAction::CreateFromDeclaration), "; Created by SC4 Options API\n");

			run.BeginCase("BuildCreatedFile: a created key twice keeps its first place and its last value");
			PendingItem twice = MakeItem(AUTOSAVE_INI, AUTOSAVE_DLL, CreationSource::Declaration, {});
			twice.createdKeys = { MakeEdit("S", "A", "1"), MakeEdit("S", "B", "2"), MakeEdit("s", "a", "3") };
			CHECK_EQUAL(run, BuildCreatedFile(twice, FlushAction::CreateFromDeclaration), "; Created by SC4 Options API\n[S]\nA=3\nB=2\n");

			run.BeginCase("BuildCreatedFile: nothing for the actions that create nothing from the item");
			for (FlushAction const action : { FlushAction::DropDllGone, FlushAction::EditInPlace, FlushAction::CreateFromPacnew, FlushAction::DropSourceGone })
			{
				CHECK_EQUAL(run, BuildCreatedFile(item, action), "");
			}
		}

		/** ApplyPendingEdits on a copied _sc4pacnew file and on files that refuse an edit. */
		void TestApplyEdits(TestRun& run)
		{
			run.BeginCase("ApplyPendingEdits: a copied _sc4pacnew file");
			IniDocument const pacnew = LoadDocument(run, PACNEW_FILE);
			IniDocument copy = pacnew;
			PendingItem const item = MakeItem(AUTOSAVE_INI, AUTOSAVE_DLL, CreationSource::Pacnew, {
				MakeEdit("AutoSave", "IntervalInMinutes", "30"),
				MakeRuledEdit("AutoSave", "Mode", "Fast", NameMatch::IgnoringCase, CommentsAfterValues::Keep),
				MakeEdit("AutoSave", "SaveOnPause", "false"),
				MakeEdit("Admin", "Enabled", "false"),
				MakeEdit("Dup", "Key", "3"),
			});
			RefusedWrites refused = { .edits = { 9 }, .requiredKeys = { 9 } };
			CHECK(run, !ApplyPendingEdits(copy, item, refused));
			CHECK_EQUAL(run, JoinIndices(refused.edits), "4");
			CHECK_EQUAL(run, JoinIndices(refused.requiredKeys), "");
			CHECK_EQUAL(run, copy.Save(), PACNEW_FILE_EDITED);
			CHECK(run, IsFaithfulEdit(pacnew, copy));
			CHECK_EQUAL(run, pacnew.Save(), PACNEW_FILE);

			// Under Keep the reader reads "Fast" already, so the line is not written at all
			if (CHECK_EQUAL(run, copy.GetLine(5).text, "Mode = Fast ; note"))
			{
				CHECK(run, !copy.GetLine(5).isValueEdited);
			}

			run.BeginCase("ApplyPendingEdits: an unchanged value is not written");
			IniDocument unchanged = LoadDocument(run, "[S]\nK = 15\n");
			CHECK(run, ApplyPendingEdits(unchanged, MakeItem(AUTOSAVE_INI, AUTOSAVE_DLL, CreationSource::None, { MakeEdit("S", "K", "15") }), refused));
			CHECK_EQUAL(run, JoinIndices(refused.edits), "");
			CHECK_EQUAL(run, unchanged.Save(), "[S]\nK = 15\n");
			CHECK(run, !unchanged.GetLine(1).isValueEdited);

			// Under Drop the reader has been reading the comment as part of its value
			run.BeginCase("ApplyPendingEdits: Drop rewrites a value read with its comment");
			IniDocument dropped = LoadDocument(run, "[S]\nMode = Fast ; note\n");
			CHECK(run, ApplyPendingEdits(dropped, MakeItem(AUTOSAVE_INI, AUTOSAVE_DLL, CreationSource::None, { MakeEdit("S", "Mode", "Fast") }), refused));
			CHECK_EQUAL(run, dropped.Save(), "[S]\nMode = Fast\n");

			run.BeginCase("ApplyPendingEdits: each edit's match is used");
			IniDocument withCase = LoadDocument(run, "[S]\nmode=1\n");
			CHECK(run, ApplyPendingEdits(withCase, MakeItem(AUTOSAVE_INI, AUTOSAVE_DLL, CreationSource::None, { MakeRuledEdit("S", "Mode", "2", NameMatch::WithCase, CommentsAfterValues::Drop) }), refused));
			CHECK_EQUAL(run, withCase.Save(), "[S]\nmode=1\nMode=2\n");
			IniDocument ignoringCase = LoadDocument(run, "[S]\nmode=1\n");
			CHECK(run, ApplyPendingEdits(ignoringCase, MakeItem(AUTOSAVE_INI, AUTOSAVE_DLL, CreationSource::None, { MakeEdit("S", "Mode", "2") }), refused));
			CHECK_EQUAL(run, ignoringCase.Save(), "[S]\nmode=2\n");

			// The read-only keys' first values equal their edits, as a reader taking the first
			// would read them: only a Found key is skipped as unchanged, so these are refused and
			// listed rather than passed over unreported
			run.BeginCase("ApplyPendingEdits: every refusal listed, the other edits applied");
			std::string_view const refusingBytes = "[Dup]\nKey=3\nKey=2\n[Odd]\nK=2\n[ Odd ]\nK=1\n";
			IniDocument refusing = LoadDocument(run, refusingBytes);
			CHECK_EQUAL(run, refusing.FindKey("Dup", "Key", NameMatch::IgnoringCase).value, "3");
			CHECK_EQUAL(run, refusing.FindKey("Odd", "K", NameMatch::IgnoringCase).value, "2");
			PendingItem const mixed = MakeItem(AUTOSAVE_INI, AUTOSAVE_DLL, CreationSource::None, {
				MakeEdit("Odd", "K", "2"),
				MakeEdit("S", "New", "1"),
				MakeEdit("Dup", "Key", "3"),
				MakeRuledEdit("S", "Kept", "a;b", NameMatch::IgnoringCase, CommentsAfterValues::Keep),
			});
			CHECK(run, !ApplyPendingEdits(refusing, mixed, refused));
			CHECK_EQUAL(run, JoinIndices(refused.edits), "0,2,3");
			CHECK_EQUAL(run, refusing.Save(), std::string(refusingBytes) + "\n[S]\nNew=1\n");

			run.BeginCase("ApplyPendingEdits: no edits");
			IniDocument untouched = LoadDocument(run, "[S]\nK=1");
			CHECK(run, ApplyPendingEdits(untouched, MakeItem(AUTOSAVE_INI, AUTOSAVE_DLL, CreationSource::None, {}), refused));
			CHECK_EQUAL(run, untouched.Save(), "[S]\nK=1");
		}
	}

	//// Public API

	void RunPendingWritesTests(TestRun& run)
	{
		TestAddGuards(run);
		TestMerging(run);
		TestSessions(run);
		TestMissingTargets(run);
		TestRequiredKeys(run);
		TestQueueSize(run);
		TestPrune(run);
		TestRemove(run);
		TestFindQueuedValue(run);
		TestSaveText(run);
		TestRoundTrips(run);
		TestLoadRefusals(run);
		TestLoadSkips(run);
		TestCountItemChanges(run);
		TestPlanFlush(run);
		TestCreatedFiles(run);
		TestApplyEdits(run);
	}
}
