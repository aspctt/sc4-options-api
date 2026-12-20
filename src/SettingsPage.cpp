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

#include "SettingsPage.h"

#include "IniDocument.h"
#include "ModSwitches.h"
#include "SettingValues.h"

#include <stddef.h>
#include <stdint.h>

#include <algorithm>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

/*
 * A page is built in one pass over the declaration's rows, each reading the one document its
 * value comes from: the file itself, or sc4pac's copy while the file is missing, or nothing
 * at all, which leaves WhenMissing. Every later question (why the row is read-only, when a
 * change takes effect, which host notes the page shows) is answered from that same view of
 * the file, so the page never says one thing on a row and another in a note.
 *
 * Nothing here reads a file or calls Windows: the bytes come in SettingsFileFacts, which the
 * registry fills (ModRegistry.h), and every sentence is built from names alone.
 */
namespace optionsapi
{
	//// Types

	namespace
	{
		/** Why a file's rows cannot be changed, as far as the file itself goes (6.2 rule 1). */
		enum class FileProblem : uint32_t
		{
			None,

			// There, but Windows did not give its bytes, for a reason readProblem words
			NotRead,

			// Windows refused to read it with access denied, as it would refuse a write
			AccessDenied,

			// Read, but the editor refuses the bytes (IniDocument::Load)
			TooLarge,
			Utf16,

			// Read, but its read-only attribute is set
			ReadOnlyAttribute,
		};

		/** What a file's problem keeps from being saved, which its host note names. */
		enum class BlockedSaves : uint32_t
		{
			// The settings in it
			Settings,

			// Those and the DLL's switch: the file is the loader ini of a DLL with a switch,
			// which is saved in the same file and read from the same bytes (6.5)
			SettingsAndSwitch,
		};

		/**
		 * One file of a page as its rows read it: the file loaded when it is there, sc4pac's
		 * copy loaded when it is not, and whether a missing one can be made at the close.
		 */
		struct FileView
		{
			// The facts the registry read. Points into the page's input, which outlives every
			// view, as views live only while one call builds a page.
			SettingsFileFacts const* facts = nullptr;

			// The file, when it is there, was read whole and the editor accepted its bytes
			bool isLoaded = false;
			IniRefusal refusal = IniRefusal::None;
			IniDocument document;

			// sc4pac's copy, when the file is missing and the copy was read and loads
			bool isCopyLoaded = false;
			IniDocument copyDocument;

			// For a missing file: whether the close would make it from the copy (a usable
			// copy, CreateFile not Never), and whether it can be made at all (that, or
			// CreateFile=Declaration). The same rule the save plans by (SettingsSave.h).
			bool isCreatedFromCopy = false;
			bool canBeCreated = false;

			// What the page reports about the loaded file as a whole (6.2 rules 2 and 6)
			IniQuirks quirks;
		};

		/** What one storing row read, and from where. */
		struct RowReading
		{
			// The view of the row's file, null when the registry gave no file of that name
			FileView const* view = nullptr;

			// The document the value came from, the file or its copy, and its name for the
			// row's sentences; null when the row reads WhenMissing alone
			IniDocument const* document = nullptr;
			std::string documentName;

			DocumentReading reading;
		};
	}

	//// Constants

	namespace
	{
		// The read-only reasons that name nothing (docs/mod-options.md 4.6, 7.4 and 8)
		constexpr char const* NO_SESSION_REASON = "Mod Options could not start this session, so nothing can be saved. See SC4OptionsAPI.log.";
		constexpr char const* NEEDS_NEWER_REASON = "Needs a newer SC4 Options API.";
		constexpr char const* QUEUE_READ_ONLY_REASON = "Pending.ini could not be read at this start, so changes that wait for the game to close cannot be kept until the next start. The Options API page says why.";

		// What the description says of a number the row cannot offer as it is (4.5)
		constexpr char const* MORE_PRECISE_NOTE = "More precise than this menu offers. It stays until you change it.";

		// The effect line of a row whose mod reads its file at the start (2.4)
		constexpr char const* NEXT_START_TEXT = "Takes effect at the next start.";

		// The start of every effect line for a file the game's close writes (6.3)
		constexpr char const* NEXT_START_LEAD = "Takes effect at the next start: ";

		// The note of a declaration whose header needs a later level (4.6)
		constexpr char const* NEWER_DECLARATION_NOTE = "These settings need a newer SC4 Options API.";

		// The label of the extra entry a choice gets for a value it does not list (4.5)
		constexpr char const* OTHER_LABEL_START = "Other: ";

		// What the description says over no row, before the waiting rows' labels (7.5)
		constexpr char const* WAITING_START = "* Takes effect at the next start: ";

		// The most line numbers a note lists before it counts the rest, so a file full of
		// stray lines does not fill the page with numbers
		constexpr size_t MAXIMUM_LISTED_LINES = 5;

		// The words of the host CreateFile row's made-up checkbox, the declaration defaults,
		// so its value reads as every other checkbox's does
		constexpr char const* CREATE_FILE_ON = "true";
		constexpr char const* CREATE_FILE_OFF = "false";

		// The last byte of plain ASCII, which a file without UTF-8 can take (6.2 rule 4)
		constexpr unsigned char LAST_ASCII = 0x7F;

		// What a file note says cannot be done for a file that cannot be read or written: its
		// settings, and for the loader ini of a DLL with a switch, the switch too, as step 5's
		// switch reads the same file (6.5)
		constexpr char const* SETTINGS_CONSEQUENCE = "so its settings cannot be changed here.";
		constexpr char const* SETTINGS_AND_SWITCH_CONSEQUENCE = "so its settings cannot be changed and the mod cannot be switched here.";

		// What the player can do about a file Windows refused or marked read-only (6.2 rule 1)
		constexpr char const* ACCESS_DENIED_ADVICE = "Move the mod to Documents\\SimCity 4\\Plugins, or fix the folder's permissions.";
		constexpr char const* READ_ONLY_ADVICE = "Clear its read-only attribute in its Properties to change them.";

		// SC4 Options API's own DLL, which the list shows without a switch (7.3): its
		// SC4OptionsAPI.ini is its loader ini by name, but nothing switches it here
		constexpr std::string_view OWN_DLL_NAME = "SC4OptionsAPI.dll";

		// A text over MaximumLength that holds letters outside plain ASCII: the limit counts
		// bytes (4.4), which such letters take two to four of, so no count of characters the
		// player could act on is true
		constexpr char const* TOO_LONG_NON_ASCII_REFUSAL = "This text is too long. Letters outside English take more room.";
	}

	//// Private Functions

	namespace
	{
		/** Whether a kind stores a value in a file: everything but headings and notes. */
		bool IsStoringKind(SettingKind kind)
		{
			return kind != SettingKind::Heading && kind != SettingKind::Note;
		}

		/**
		 * Whether a declaration's row stores a value this plugin can read and write. A row that
		 * needs a newer plugin keeps a storing kind without the fields that read it, so it
		 * stores nothing here (4.6).
		 */
		bool IsStoringRow(DeclaredSetting const& row)
		{
			return IsStoringKind(row.kind) && !row.needsNewerPlugin;
		}

		/** Whether text is plain ASCII, which a file without UTF-8 can take (6.2 rule 4). */
		bool IsAscii(std::string_view text)
		{
			for (char const character : text)
			{
				// Read as a number from 0 to 255, since char is signed with both compilers
				if (static_cast<unsigned char>(character) > LAST_ASCII)
				{
					return false;
				}
			}

			return true;
		}

		/** Why a file that is there takes plain ASCII alone (6.2 rule 4), naming it. */
		std::string DescribeAsciiOnlyFile(std::string const& fileName)
		{
			return fileName + " does not hold UTF-8 text, so only plain ASCII can be saved here.";
		}

		/**
		 * "Takes effect at the next start: X.ini is written when the game closes.", or
		 * "created" for a file the close makes, in the words the notice box uses for the same
		 * write (DescribeQueuedWrite), so the row and the notice never differ.
		 */
		std::string DescribeCloseWrite(std::string const& fileName, CreationSource source)
		{
			return NEXT_START_LEAD + DescribeQueuedWrite(fileName, source);
		}

		/**
		 * Reads one file of a page: loads it when it is there and was read, else loads
		 * sc4pac's copy, and works out whether a missing one can be made at the close.
		 */
		FileView ViewFile(SettingsFileFacts const& facts, CreateFileRule rule)
		{
			FileView view;
			view.facts = &facts;

			// A file that is there is read from itself alone: its copy never stands in for
			// it, as the mod reads the file
			if (facts.isPresent)
			{
				if (facts.isRead)
				{
					view.isLoaded = view.document.Load(facts.bytes, view.refusal);
				}

				return view;
			}

			// The copy gives the values the page shows while the file is missing, whenever the
			// editor loads it, as the save's created keys and the queue's merging read it the
			// same way (SettingsSave.h, IsEditHeldByRow)
			if (facts.hasPacnew && facts.isPacnewRead)
			{
				IniRefusal ignoredRefusal = IniRefusal::None;
				view.isCopyLoaded = view.copyDocument.Load(facts.pacnewBytes, ignoredRefusal);
			}

			// The file is made from the copy only when the copy is usable: for a loader ini it
			// must not hide its [Admin] behind a byte order mark, which would hide the switch
			// in the file made from it too (6.5)
			bool const isCopyUsable = view.isCopyLoaded && (!facts.isLoaderIni || IsPacnewUsable(facts.pacnewBytes));
			view.isCreatedFromCopy = isCopyUsable && rule != CreateFileRule::Never;
			view.canBeCreated = view.isCreatedFromCopy || rule == CreateFileRule::Declaration;
			return view;
		}

		/**
		 * Where the close makes a missing file from, as the queue's item will say: sc4pac's
		 * copy, else the declaration. A file that is there is edited in place.
		 */
		CreationSource FindCreationSource(FileView const& view)
		{
			if (view.facts->isPresent)
			{
				return CreationSource::None;
			}

			return view.isCreatedFromCopy ? CreationSource::Pacnew : CreationSource::Declaration;
		}

		/** The view of a file by the name the rows give it, ignoring ASCII case, or null. */
		FileView const* FindFileView(std::vector<FileView> const& views, std::string_view name)
		{
			for (FileView const& view : views)
			{
				if (IsSameName(view.facts->name, name, NameMatch::IgnoringCase))
				{
					return &view;
				}
			}

			return nullptr;
		}

		/**
		 * The match a file's duplicate sections are counted under: ignoring case when any of
		 * its rows reads names so, since that row's mod then sees "[A]" and "[a]" as one
		 * section twice (DoE's file mixes both rules, 6.4).
		 */
		NameMatch FindQuirksMatch(Declaration const& declaration, std::string_view fileName)
		{
			NameMatch match = NameMatch::WithCase;
			for (DeclaredSetting const& row : declaration.settings)
			{
				if (IsStoringRow(row) && IsSameName(row.file, fileName, NameMatch::IgnoringCase) && row.match == NameMatch::IgnoringCase)
				{
					match = NameMatch::IgnoringCase;
				}
			}

			return match;
		}

		/** Every file of a page, viewed, in the registry's order. */
		std::vector<FileView> ViewFiles(Declaration const& declaration, std::vector<SettingsFileFacts> const& files)
		{
			std::vector<FileView> views;
			views.reserve(files.size());
			for (SettingsFileFacts const& facts : files)
			{
				views.push_back(ViewFile(facts, declaration.createFile));
				FileView& view = views.back();
				if (view.isLoaded)
				{
					view.quirks = view.document.FindQuirks(FindQuirksMatch(declaration, facts.name));
				}
			}

			return views;
		}

		/**
		 * Reads a storing row's value from the document it lives in: the file when it is there
		 * and loads, the copy while it is missing, else nothing, which gives WhenMissing (2.3).
		 */
		RowReading ReadRow(DeclaredSetting const& row, std::vector<FileView> const& views)
		{
			RowReading read;
			read.view = FindFileView(views, row.file);
			if (read.view != nullptr && read.view->isLoaded)
			{
				read.document = &read.view->document;
				read.documentName = read.view->facts->name;
			}
			else if (read.view != nullptr && !read.view->facts->isPresent && read.view->isCopyLoaded)
			{
				read.document = &read.view->copyDocument;
				read.documentName = PacnewPathOf(read.view->facts->name);
			}

			if (read.document != nullptr)
			{
				read.reading = ReadSettingFromDocument(row, *read.document);
			}
			else
			{
				read.reading.reading = ReadSettingValue(row, StoredKey(), StoredKey());
			}

			return read;
		}

		/**
		 * The value a row shows for what it read. A text holding bytes that are not UTF-8 is
		 * shown with '?' for them (6.2 rule 4), as the window draws UTF-8; the row is read-only
		 * then, so the shown text is never written back. Running values go through the same
		 * step, so such a row never looks changed against them.
		 */
		std::string ShowValue(DeclaredSetting const& row, std::string const& value)
		{
			if (row.kind == SettingKind::Text && !IsValidUtf8(value))
			{
				return ShowAsUtf8(value);
			}

			return value;
		}

		/** What keeps a file's rows from being changed, the first that applies (6.2 rule 1). */
		FileProblem FindFileProblem(FileView const& view)
		{
			SettingsFileFacts const& facts = *view.facts;

			// Access denied on the read says more than "cannot be read" and tells the player
			// what to do. The registry sets it only for a read Windows refused (SettingsPage.h),
			// as no file is opened for writing to ask, so a file that was read has none.
			if (!facts.isRead)
			{
				return facts.isAccessDenied ? FileProblem::AccessDenied : FileProblem::NotRead;
			}

			if (!view.isLoaded)
			{
				return view.refusal == IniRefusal::TooLarge ? FileProblem::TooLarge : FileProblem::Utf16;
			}

			return facts.isReadOnlyAttribute ? FileProblem::ReadOnlyAttribute : FileProblem::None;
		}

		/**
		 * A file problem as a clause naming the file, without its full stop, so a row's reason
		 * and a note's longer sentence say the same words: "X.ini is over 1 MiB".
		 */
		std::string DescribeFileProblemClause(FileProblem problem, std::string const& fileName)
		{
			switch (problem)
			{
			case FileProblem::NotRead:
				return fileName + " cannot be read";

			case FileProblem::AccessDenied:
				return fileName + " cannot be written: access denied";

			case FileProblem::TooLarge:
				return fileName + " is over 1 MiB";

			case FileProblem::Utf16:
				return fileName + " is saved as UTF-16, which SC4 Options API does not edit";

			case FileProblem::ReadOnlyAttribute:
				return fileName + " is read-only";

			case FileProblem::None:
				break;
			}

			return std::string();
		}

		/** A file problem as a row's read-only reason, naming the file. */
		std::string DescribeRowFileProblem(FileProblem problem, std::string const& fileName)
		{
			return DescribeFileProblemClause(problem, fileName) + ".";
		}

		/**
		 * What a problem with one of a page's files keeps from being saved: the settings in it,
		 * and the switch too when it is the loader ini of a DLL that has one. Every DLL has one
		 * but SC4 Options API's own, which the list shows without one (7.3), though its
		 * SC4OptionsAPI.ini is its loader ini by name.
		 */
		BlockedSaves FindBlockedSaves(Declaration const& declaration, SettingsFileFacts const& facts)
		{
			bool const hasSwitch = !IsSameName(declaration.dll, OWN_DLL_NAME, NameMatch::IgnoringCase);
			return (facts.isLoaderIni && hasSwitch) ? BlockedSaves::SettingsAndSwitch : BlockedSaves::Settings;
		}

		/**
		 * A file problem as the page's host note, with what the player can do about it. When
		 * the same problem keeps the switch from being saved too, one sentence says both and
		 * the window leaves out the switch's own note (SettingsPage.h): two notes in two styles
		 * for one file read as two problems.
		 */
		std::string DescribeNoteFileProblem(FileProblem problem, SettingsFileFacts const& facts, BlockedSaves blocked)
		{
			std::string const& name = facts.name;
			bool const isSwitchBlocked = blocked == BlockedSaves::SettingsAndSwitch;
			std::string const consequence = isSwitchBlocked ? SETTINGS_AND_SWITCH_CONSEQUENCE : SETTINGS_CONSEQUENCE;
			switch (problem)
			{
			case FileProblem::NotRead:
				// The registry words the reason; a check Windows could not answer may leave
				// none, and empty brackets would read as a mistake
				if (facts.readProblem.empty())
				{
					return name + " cannot be read, " + consequence;
				}

				return name + " cannot be read (" + facts.readProblem + "), " + consequence;

			case FileProblem::AccessDenied:
				// "cannot be written" is the settings part already, so the sentence alone names
				// no other; the switch's part needs saying when there is one
				if (isSwitchBlocked)
				{
					return DescribeFileProblemClause(problem, name) + ", " + consequence + " " + ACCESS_DENIED_ADVICE;
				}

				return DescribeRowFileProblem(problem, name) + " " + ACCESS_DENIED_ADVICE;

			case FileProblem::TooLarge:
			case FileProblem::Utf16:
				if (isSwitchBlocked)
				{
					return DescribeFileProblemClause(problem, name) + ", " + consequence;
				}

				return DescribeRowFileProblem(problem, name) + " Its settings cannot be changed here.";

			case FileProblem::ReadOnlyAttribute:
				return DescribeFileProblemClause(problem, name) + ", " + consequence + " " + READ_ONLY_ADVICE;

			case FileProblem::None:
				break;
			}

			return std::string();
		}

		/** The queue's item for a target file, by its path ignoring ASCII case, or null. */
		PendingItem const* FindQueuedItem(std::vector<PendingItem> const& items, std::string_view targetPath)
		{
			for (PendingItem const& item : items)
			{
				if (IsSameName(item.targetPath, targetPath, NameMatch::IgnoringCase))
				{
					return &item;
				}
			}

			return nullptr;
		}

		/**
		 * The value the queue holds for a row's key in its file, the section and key compared
		 * under the row's match, as its mod reads them. False when none is queued. The close
		 * writes each edit under its own match, which agrees: MakeRowEdit copies the row's,
		 * and the window re-keys an item left by an earlier session to the rows' rules at the
		 * opening (AlignQueuedEdits, SettingsSave.h) before it builds any page. An edit under
		 * another match would show a value the close does not write, or hide one it does.
		 */
		bool FindQueuedValue(std::vector<PendingItem> const& items, std::string_view targetPath, DeclaredSetting const& row, std::string& outValue)
		{
			PendingItem const* const item = FindQueuedItem(items, targetPath);
			if (item == nullptr)
			{
				return false;
			}

			for (PendingEdit const& edit : item->edits)
			{
				if (IsSameName(edit.section, row.section, row.match) && IsSameName(edit.key, row.key, row.match))
				{
					outValue = edit.value;
					return true;
				}
			}

			return false;
		}

		/** The first name of a set of flags the row does not declare, as the file spells it. */
		std::string FindUnknownFlag(DeclaredSetting const& row, std::string_view value)
		{
			// Split as the row's mod splits it: at the separator, each name trimmed, empty
			// names skipped (2.3)
			size_t start = 0;
			while (start <= value.size())
			{
				size_t end = value.find(row.separator, start);
				if (end == std::string_view::npos)
				{
					end = value.size();
				}

				std::string_view const name = TrimSpaces(value.substr(start, end - start));
				bool isDeclared = name.empty();
				for (ChoiceItem const& item : row.items)
				{
					isDeclared = isDeclared || IsSameName(item.value, name, row.match);
				}

				if (!isDeclared)
				{
					return std::string(name);
				}

				start = end + 1;
			}

			return std::string();
		}

		/**
		 * What the description says of a file's value the row did not read as expected (4.5),
		 * or nothing. Text from the file goes through ShowAsUtf8, as the window draws UTF-8.
		 */
		std::string DescribeValueNote(DeclaredSetting const& row, ValueReading const& reading, std::string const& modName)
		{
			switch (reading.state)
			{
			case ValueState::BeyondRange:
				return "Beyond what this menu offers (" + FormatScaledNumber(row.minimum, row.decimals) + " to " + FormatScaledNumber(row.maximum, row.decimals) + "). It stays until you change it.";

			case ValueState::MorePrecise:
				return MORE_PRECISE_NOTE;

			case ValueState::Unreadable:
				return "The file holds '" + ShowAsUtf8(reading.fileValue) + "', which " + modName + " does not read. Choose a value to fix it.";

			default:
				return std::string();
			}
		}

		/**
		 * Why a row of a build the declaration does not know cannot be changed, in the page
		 * note's words (AddHostNotes): "This version of X" when the DLL has a version, else
		 * "This build of X". A DLL checked by its hash alone, as DoE is, may have the very
		 * version the entry targets, so "version" would send the player after the wrong fix.
		 */
		std::string DescribeUnknownBuild(SettingsPageInput const& input)
		{
			std::string const which = input.versionText.empty() ? "This build of " : "This version of ";
			return which + input.modName + " is not one SC4 Options API knows.";
		}

		/**
		 * Why a storing row cannot be changed, the first reason that applies, or empty. The
		 * order runs from the whole session to the row's own value, so the reason shown is the
		 * one the player must deal with first.
		 */
		std::string FindReadOnlyReason(DeclaredSetting const& row, SettingsPageInput const& input, RowReading const& read, bool needsQueue)
		{
			// Nothing can be saved at all, or nothing for this build of the mod (6.4)
			if (!input.isSessionStarted)
			{
				return NO_SESSION_REASON;
			}

			if (!input.isKnownBuild)
			{
				return DescribeUnknownBuild(input);
			}

			// The file itself: one the registry did not give is as unreadable as one Windows
			// refused, since nothing can be checked against it
			if (read.view == nullptr)
			{
				return row.file + " cannot be read.";
			}

			SettingsFileFacts const& facts = *read.view->facts;
			if (facts.isPresent)
			{
				FileProblem const problem = FindFileProblem(*read.view);
				if (problem != FileProblem::None)
				{
					return DescribeRowFileProblem(problem, facts.name);
				}
			}
			else if (!read.view->canBeCreated)
			{
				return facts.name + " is missing.";
			}

			// A missing file not made from sc4pac's copy is made from the declaration
			// (SettingsSave.h). A copy that loads but cannot be used (a byte order mark before a
			// loader ini's [Admin]) gives the values the page shows, but not the file, so none
			// of its lines can refuse a row: the save writes into the file the declaration
			// makes, which holds each section and key once, cleanly. Judged by the copy, a row
			// would be read-only for a quirk the file never has, naming a copy it is not made
			// from, while the save would write it.
			bool const isMadeFromDeclaration = !facts.isPresent && !read.view->isCreatedFromCopy;
			IniDocument const* const writtenDocument = isMadeFromDeclaration ? nullptr : read.document;

			// Where the row's key sits in the document the save writes into (6.2 rules 5 and
			// 6). A missing file is made from its copy, which carries these over, so the copy is
			// named then; without a document the file itself is.
			std::string const& documentName = (read.document != nullptr) ? read.documentName : facts.name;
			IniKeyState const state = read.reading.lookup.state;
			if (writtenDocument != nullptr && state == IniKeyState::UnusualHeader)
			{
				return "The [" + row.section + "] line in " + documentName + " has spaces inside its brackets or text after them, so " + input.modName + " may not see that section. Mod Options leaves it alone.";
			}

			if (writtenDocument != nullptr && state == IniKeyState::DuplicateSection)
			{
				return documentName + " has [" + row.section + "] more than once, and mods disagree on which counts, so Mod Options leaves it alone.";
			}

			if (writtenDocument != nullptr && state == IniKeyState::DuplicateKey)
			{
				return documentName + " has " + row.key + " more than once in [" + row.section + "], and mods disagree on which counts, so Mod Options leaves it alone.";
			}

			// A key the mod does not want added cannot be saved where it is missing. The
			// declaration's created keys leave every such row out (SettingsSave.h), so the key is
			// missing from a file made from them whatever the copy holds, and the save refuses
			// the row in these words. Judged by the copy, such a row would look editable and
			// fail at Accept, or name a copy the file is not made from. The file is not there
			// yet, so the sentence says how it is made rather than what it holds.
			if (!row.canAddKey && isMadeFromDeclaration)
			{
				return facts.name + " is created without " + row.key + ", and " + input.modName + " does not want it added, so Mod Options leaves it alone.";
			}

			// Otherwise the document the row read decides: the file there, or the copy a missing
			// one is made from, which carries the key over or not
			bool const isKeyMissing = state == IniKeyState::MissingKey || state == IniKeyState::MissingSection;
			if (!row.canAddKey && isKeyMissing)
			{
				return documentName + " has no " + row.key + ", and " + input.modName + " does not want it added, so Mod Options leaves it alone.";
			}

			// Another spelling of the same value, which the mod refuses beside this one (2.5),
			// in the file there or the copy it is made from, never in a copy that only gives
			// the values of a file the declaration makes
			if (writtenDocument != nullptr)
			{
				for (std::string const& blockingKey : row.blockedByKeys)
				{
					if (writtenDocument->FindKey(row.section, blockingKey, row.match).hasValue)
					{
						return "The file sets " + blockingKey + " for this, so Mod Options leaves it alone.";
					}
				}
			}

			// The value itself: a name the row has no checkbox for would be lost on the next
			// write, and text shown with '?' would be written back so
			ValueReading const& reading = read.reading.reading;
			if (reading.state == ValueState::UnknownFlag)
			{
				return "The file lists '" + ShowAsUtf8(FindUnknownFlag(row, reading.fileValue)) + "', which this menu does not know, so Mod Options leaves it alone.";
			}

			if (row.kind == SettingKind::Text && !IsValidUtf8(reading.shownValue))
			{
				return documentName + " holds text here that is not UTF-8, so Mod Options leaves it alone.";
			}

			// Last, the queue: only a row whose save waits for the close needs it (6.3)
			if (needsQueue && input.isQueueReadOnly)
			{
				return QUEUE_READ_ONLY_REASON;
			}

			return std::string();
		}

		/** A page row for one row of the declaration, its value read and its reasons worded. */
		PageSetting BuildDeclaredRow(DeclaredSetting const& row, SettingsPageInput const& input, std::vector<FileView> const& views)
		{
			PageSetting setting = MakePageSetting(row);

			// A row this plugin cannot read in full shows its label alone, read-only: its
			// kind's fields were never read, so no value of it can be shown or written (4.6)
			if (row.needsNewerPlugin)
			{
				setting.isNextStart = false;
				setting.readOnlyReason = NEEDS_NEWER_REASON;
				return setting;
			}

			// Headings and notes store nothing, so nothing waits and nothing is saved
			if (!IsStoringKind(row.kind))
			{
				setting.isNextStart = false;
				return setting;
			}

			RowReading const read = ReadRow(row, views);
			ValueReading const& reading = read.reading.reading;
			FileView const* const view = read.view;
			bool const isPresent = view != nullptr && view->facts->isPresent;

			// The key as the file held it, which Accept checks again before writing (6.2 rule
			// 9); never the copy's or the queue's, which are not in the file
			if (view != nullptr)
			{
				setting.filePath = view->facts->path;
			}

			if (view != nullptr && view->isLoaded)
			{
				setting.openedFileKey = read.reading.key;
			}

			// The value: what the queue will write over the file when it holds the key, else
			// what the file holds (6.3, "the page shows every file as it will be")
			std::string value = ShowValue(row, reading.shownValue);
			bool const isQueued = view != nullptr && FindQueuedValue(input.queuedItems, view->facts->path, row, value);
			setting.value = value;
			setting.openedValue = value;

			// A choice the row does not list keeps its own entry, selected, so leaving the row
			// alone leaves the file alone (4.5). The value stays the file's bytes, so picking
			// the entry again matches them; the label is shown as UTF-8.
			if (reading.state == ValueState::NotListed)
			{
				setting.items.push_back({ reading.fileValue, OTHER_LABEL_START + ShowAsUtf8(reading.fileValue) });
			}

			// The note speaks of the file's value, which a queued value has replaced already
			if (!isQueued)
			{
				setting.valueNote = DescribeValueNote(row, reading, input.modName);
			}

			// When a change takes effect (2.4, 6.3): a file the close makes or writes first,
			// then the row's own Effect and whether its mod runs to hear it
			bool const isCreatedAtClose = view != nullptr && !isPresent && view->canBeCreated;
			bool const isWrittenAtClose = isPresent && view->facts->isLoaderIni && !input.isDllRunning;
			if (isCreatedAtClose || isWrittenAtClose)
			{
				setting.isNextStart = true;
				setting.effectText = DescribeCloseWrite(view->facts->name, FindCreationSource(*view));
			}
			else if (row.effect != SettingEffect::Now)
			{
				setting.isNextStart = true;
				setting.effectText = row.effectNote.empty() ? std::string(NEXT_START_TEXT) : row.effectNote;
			}
			else if (!input.isDllRunning)
			{
				// A Now row's note says how its running mod takes the change ("Applied at
				// once."), which a mod that does not run never does, so the next start is all
				// there is to say
				setting.isNextStart = true;
				setting.effectText = NEXT_START_TEXT;
			}
			else
			{
				setting.isNextStart = false;
				setting.effectText = row.effectNote;
			}

			setting.placeText = "Saved in " + row.file + ", [" + row.section + "], " + row.key + ".";

			// The value the session runs with, from the start's reading of the files
			for (RunningValue const& running : input.runningValues)
			{
				if (IsSameName(running.settingId, row.id, NameMatch::IgnoringCase))
				{
					setting.hasRunningValue = true;
					setting.runningValue = running.value;
					break;
				}
			}

			// A text goes into a file only in the encoding it holds: a file made at the close
			// is ASCII unless it is copied from a copy holding UTF-8 (6.2 rule 4). The refusal
			// speaks of a missing file as the close makes it, since it holds nothing yet.
			if (row.kind == SettingKind::Text)
			{
				if (view != nullptr && view->isLoaded)
				{
					setting.isAsciiOnly = !view->document.HoldsUtf8();
					setting.asciiOnlyReason = DescribeAsciiOnlyFile(view->facts->name);
				}
				else if (view != nullptr && !isPresent && view->isCreatedFromCopy)
				{
					setting.isAsciiOnly = !view->copyDocument.HoldsUtf8();
					setting.asciiOnlyReason = view->facts->name + " is created from " + PacnewPathOf(view->facts->name) + ", which holds no UTF-8, so only plain ASCII can be saved here.";
				}
				else if (view != nullptr && !isPresent)
				{
					setting.isAsciiOnly = true;
					setting.asciiOnlyReason = view->facts->name + " is created as plain ASCII, so only plain ASCII can be saved here.";
				}
				else
				{
					// A file not read, or not given: the row is read-only, so this is only
					// what a hand-made call would be told
					setting.isAsciiOnly = true;
					setting.asciiOnlyReason = DescribeAsciiOnlyFile(row.file);
				}

				// A row that takes any text keeps no sentence it can never show
				if (!setting.isAsciiOnly)
				{
					setting.asciiOnlyReason.clear();
				}
			}

			// A missing file, or the loader ini of a DLL that does not run, is written only by
			// the queue at the close, which a read-only Pending.ini cannot hold (6.3)
			bool const needsQueue = (view != nullptr && !isPresent) || isWrittenAtClose;
			setting.readOnlyReason = FindReadOnlyReason(row, input, read, needsQueue);
			return setting;
		}

		/**
		 * The host row "Create X.ini with the settings below" (6.3), for a FileRequired page
		 * whose file is missing and can be made. False when the page has none.
		 */
		bool BuildCreateFileRow(SettingsPageInput const& input, std::vector<FileView> const& views, PageSetting& outSetting)
		{
			Declaration const& declaration = input.declaration;
			if (!declaration.isFileRequired)
			{
				return false;
			}

			// The file the mod needs is the one its first storing row lives in
			DeclaredSetting const* firstStoring = nullptr;
			for (DeclaredSetting const& row : declaration.settings)
			{
				if (IsStoringRow(row))
				{
					firstStoring = &row;
					break;
				}
			}

			if (firstStoring == nullptr)
			{
				return false;
			}

			FileView const* const view = FindFileView(views, firstStoring->file);
			if (view == nullptr || view->facts->isPresent || !view->canBeCreated)
			{
				return false;
			}

			// A checkbox row made up for it, with the declaration's default words, so it reads,
			// compares and toggles as any other checkbox does
			SettingsFileFacts const& facts = *view->facts;
			DeclaredSetting row;
			row.kind = SettingKind::Checkbox;
			row.label = "Create " + facts.name + " with the settings below";
			row.description = input.modName + " does not run without " + facts.name + ". Ticked, Accept creates it when the game closes, from sc4pac's copy when there is one.";
			row.file = facts.name;
			row.onWord = CREATE_FILE_ON;
			row.offWord = CREATE_FILE_OFF;
			row.defaultValue = CREATE_FILE_OFF;
			row.whenMissing = CREATE_FILE_OFF;

			PageSetting setting = MakePageSetting(row);
			setting.role = SettingRole::CreateFileRow;
			setting.filePath = facts.path;
			setting.isNextStart = true;
			setting.effectText = DescribeCloseWrite(facts.name, FindCreationSource(*view));

			// Ticked when an earlier Accept already asked for the file, as the queue says
			PendingItem const* const item = FindQueuedItem(input.queuedItems, facts.path);
			bool const isRequested = item != nullptr && item->isCreationRequested;
			setting.value = isRequested ? row.onWord : row.offWord;
			setting.openedValue = setting.value;

			// Asking for the file is a change like any other: it needs a session, a build the
			// declaration knows, and the queue, which alone makes files (6.3)
			if (!input.isSessionStarted)
			{
				setting.readOnlyReason = NO_SESSION_REASON;
			}
			else if (!input.isKnownBuild)
			{
				setting.readOnlyReason = DescribeUnknownBuild(input);
			}
			else if (input.isQueueReadOnly)
			{
				setting.readOnlyReason = QUEUE_READ_ONLY_REASON;
			}

			outSetting = setting;
			return true;
		}

		/** Adds a host note, and marks the page red when the note is a problem (7.3). */
		void AddNote(SettingsPage& page, std::string text, NoteSeverity severity, bool isProblem)
		{
			page.notes.push_back({ std::move(text), severity });
			page.hasProblem = page.hasProblem || isProblem;
		}

		/** Line numbers counted from 1, at most five, then how many more: "line 4, line 9". */
		std::string DescribeLines(std::vector<size_t> const& indexes)
		{
			size_t const shown = std::min(indexes.size(), MAXIMUM_LISTED_LINES);
			std::string text;
			for (size_t position = 0; position < shown; ++position)
			{
				if (position > 0)
				{
					text.append(", ");
				}

				text.append("line " + std::to_string(indexes[position] + 1));
			}

			if (indexes.size() > shown)
			{
				text.append(" and " + std::to_string(indexes.size() - shown) + " more");
			}

			return text;
		}

		/**
		 * The lines of a file's duplicate sections that are none of its rows' own sections:
		 * a row's own duplicate makes that row read-only with its own reason instead (6.2
		 * rule 6). Names are compared trimmed, so "[ A ]" counts as A's own too.
		 */
		std::vector<size_t> FindOtherDuplicates(Declaration const& declaration, FileView const& view)
		{
			std::vector<size_t> lines;
			for (size_t const index : view.quirks.duplicateSectionLines)
			{
				std::string_view const name = TrimSpaces(view.document.GetLine(index).sectionName);
				bool isRowSection = false;
				for (DeclaredSetting const& row : declaration.settings)
				{
					bool const isInFile = IsStoringRow(row) && IsSameName(row.file, view.facts->name, NameMatch::IgnoringCase);
					isRowSection = isRowSection || (isInFile && IsSameName(row.section, name, row.match));
				}

				if (!isRowSection)
				{
					lines.push_back(index);
				}
			}

			return lines;
		}

		/**
		 * How many sections a file's duplicate lines repeat, the names trimmed and compared
		 * under the match its duplicates were found by: "[A]" twice and "[B]" twice are two,
		 * which the note words as "sections" rather than "a section".
		 */
		size_t CountRepeatedSections(Declaration const& declaration, FileView const& view, std::vector<size_t> const& lines)
		{
			// The names point into the view's document, which outlives this call
			NameMatch const match = FindQuirksMatch(declaration, view.facts->name);
			std::vector<std::string_view> names;
			for (size_t const index : lines)
			{
				std::string_view const name = TrimSpaces(view.document.GetLine(index).sectionName);
				bool isCounted = false;
				for (std::string_view const counted : names)
				{
					isCounted = isCounted || IsSameName(counted, name, match);
				}

				if (!isCounted)
				{
					names.push_back(name);
				}
			}

			return names.size();
		}

		/** Whether a shown storing row keeps its value in the DLL's loader ini. */
		bool HasLoaderIniRows(Declaration const& declaration, std::vector<FileView> const& views)
		{
			for (DeclaredSetting const& row : declaration.settings)
			{
				FileView const* const view = IsStoringRow(row) && !row.isHidden ? FindFileView(views, row.file) : nullptr;
				if (view != nullptr && view->facts->isLoaderIni)
				{
					return true;
				}
			}

			return false;
		}

		/** "2 settings in X.OptionsAPI.ini were left out; see SC4OptionsAPI.log." or the built-in's. */
		std::string DescribeRowsLeftOut(SettingsPageInput const& input)
		{
			bool const isOne = input.rowsLeftOut == 1;
			std::string text = std::to_string(input.rowsLeftOut) + (isOne ? " setting " : " settings ");
			if (input.declarationFileName.empty())
			{
				text.append("of SC4 Options API's entry for " + input.modName);
			}
			else
			{
				text.append("in " + input.declarationFileName);
			}

			text.append(isOne ? " was left out; see SC4OptionsAPI.log." : " were left out; see SC4OptionsAPI.log.");
			return text;
		}

		/** The notes about the declaration itself: rows left out, files not used (4.6). */
		void AddDeclarationNotes(SettingsPageInput const& input, SettingsPage& page)
		{
			if (input.rowsLeftOut > 0)
			{
				AddNote(page, DescribeRowsLeftOut(input), NoteSeverity::Warning, true);
			}

			if (input.declaration.needsNewerPlugin)
			{
				AddNote(page, NEWER_DECLARATION_NOTE, NoteSeverity::Warning, true);
			}
		}

		/** Adds the page's host notes, in the order of 7.4, each kind of note file by file. */
		void AddHostNotes(SettingsPageInput const& input, std::vector<FileView> const& views, SettingsPage& page)
		{
			std::string const& mod = input.modName;

			// A declaration that needs a newer plugin shows no rows, so nothing about its
			// files or its build would mean anything; only why the page is empty
			if (input.declaration.needsNewerPlugin)
			{
				AddDeclarationNotes(input, page);
				for (std::string const& note : input.unusedDeclarationNotes)
				{
					AddNote(page, note, NoteSeverity::Warning, true);
				}

				return;
			}

			// Missing files: made from sc4pac's copy, made from the declaration, or not at all.
			// Only one that cannot be made is a problem; the mod runs without the others.
			for (FileView const& view : views)
			{
				SettingsFileFacts const& facts = *view.facts;
				if (facts.isPresent)
				{
					continue;
				}

				if (view.isCreatedFromCopy)
				{
					AddNote(page, facts.name + " is missing, so " + mod + " runs without its settings. sc4pac installed " + PacnewPathOf(facts.name) + "; your changes create " + facts.name + " from it when the game closes.", NoteSeverity::Warning, false);
				}
				else if (view.canBeCreated)
				{
					AddNote(page, facts.name + " does not exist yet. Your changes create it when the game closes.", NoteSeverity::Information, false);
				}
				else
				{
					AddNote(page, facts.name + " is missing, and " + mod + " needs the one it ships with. Reinstall " + mod + " to get it back.", NoteSeverity::Error, true);
				}
			}

			// A loader ini the game's loader may read is written only at the close (6.3)
			if (!input.isDllRunning && HasLoaderIniRows(input.declaration, views))
			{
				AddNote(page, mod + " is not running, so changes to it are saved when the game closes.", NoteSeverity::Information, false);
			}

			// Files that cannot be read or written. The DLL's loader ini is where its switch is
			// saved too, and the switch reads the same bytes, so its note says both (6.5).
			for (FileView const& view : views)
			{
				FileProblem const problem = view.facts->isPresent ? FindFileProblem(view) : FileProblem::None;
				if (problem != FileProblem::None)
				{
					AddNote(page, DescribeNoteFileProblem(problem, *view.facts, FindBlockedSaves(input.declaration, *view.facts)), NoteSeverity::Error, true);
				}
			}

			// What some readers trip over, which stops no write (6.2 rules 2 and 6)
			for (FileView const& view : views)
			{
				if (view.isLoaded && view.quirks.hasMarkBeforeFirstSection)
				{
					AddNote(page, view.facts->name + " starts with a byte order mark, which some mods cannot read.", NoteSeverity::Warning, false);
				}
			}

			for (FileView const& view : views)
			{
				if (!view.isLoaded)
				{
					continue;
				}

				// One line, or one section repeated, gets the singular, so the sentence agrees
				// with the numbers in its brackets
				size_t const strayCount = view.quirks.strayLines.size();
				if (strayCount == 1)
				{
					AddNote(page, view.facts->name + " has a line that is not a setting (" + DescribeLines(view.quirks.strayLines) + "). It stays as it is.", NoteSeverity::Information, false);
				}
				else if (strayCount > 1)
				{
					AddNote(page, view.facts->name + " has lines that are not settings (" + DescribeLines(view.quirks.strayLines) + "). They stay as they are.", NoteSeverity::Information, false);
				}

				std::vector<size_t> const duplicates = FindOtherDuplicates(input.declaration, view);
				size_t const repeatedSections = CountRepeatedSections(input.declaration, view, duplicates);
				if (repeatedSections == 1)
				{
					AddNote(page, view.facts->name + " has a section more than once (" + DescribeLines(duplicates) + "). Mod Options leaves the settings in it alone.", NoteSeverity::Information, false);
				}
				else if (repeatedSections > 1)
				{
					AddNote(page, view.facts->name + " has sections more than once (" + DescribeLines(duplicates) + "). Mod Options leaves the settings in them alone.", NoteSeverity::Information, false);
				}
			}

			// The declaration and the build it was checked against (4.6, 6.4)
			AddDeclarationNotes(input, page);
			if (!input.isKnownBuild)
			{
				std::string const which = input.versionText.empty() ? "This build of " + mod : "This version of " + mod + " (" + input.versionText + ")";
				AddNote(page, which + " is not one SC4 Options API knows, so its settings are shown but cannot be changed here.", NoteSeverity::Warning, true);
			}

			for (std::string const& note : input.unusedDeclarationNotes)
			{
				AddNote(page, note, NoteSeverity::Warning, true);
			}
		}

		/** An earlier declared row by its ID, ignoring ASCII case, or null. */
		PageSetting const* FindEarlierSetting(std::vector<PageSetting> const& settings, size_t before, std::string_view settingId)
		{
			for (size_t index = 0; index < before; ++index)
			{
				PageSetting const& candidate = settings[index];
				if (candidate.role == SettingRole::Declared && !candidate.id.empty() && IsSameName(candidate.id, settingId, NameMatch::IgnoringCase))
				{
					return &candidate;
				}
			}

			return nullptr;
		}

		/** Whether a condition holds for the value its row has now (2.5). */
		bool IsConditionMet(PageSetting const& parent, SettingCondition const& condition)
		{
			if (parent.kind == SettingKind::Checkbox)
			{
				bool const isOn = IsCheckboxOn(parent);
				return condition.isNegated ? !isOn : isOn;
			}

			if (parent.kind == SettingKind::Choice)
			{
				for (std::string const& value : condition.values)
				{
					if (IsSameValue(parent, parent.value, value))
					{
						return true;
					}
				}

				return false;
			}

			// The parser lets only checkboxes and choices be named, so nothing else greys
			return true;
		}

		/** A choice's values by their labels, "A", "A or B", "A, B or C". */
		std::string JoinItemLabels(PageSetting const& parent, std::vector<std::string> const& values)
		{
			std::string text;
			for (size_t position = 0; position < values.size(); ++position)
			{
				// The row's own items, so the "Other:" entry never names a value
				std::string label = values[position];
				for (ChoiceItem const& item : parent.row.items)
				{
					if (IsSameName(item.value, values[position], parent.row.match))
					{
						label = item.label.empty() ? item.value : item.label;
						break;
					}
				}

				if (position > 0)
				{
					text.append(position + 1 == values.size() ? " or " : ", ");
				}

				text.append(label);
			}

			return text;
		}

		/** Why a row is greyed by its condition, in the condition row's words (2.5). */
		std::string DescribeCondition(PageSetting const& parent, SettingCondition const& condition)
		{
			if (parent.kind == SettingKind::Choice)
			{
				return "Needs " + parent.label + " set to " + JoinItemLabels(parent, condition.values) + ".";
			}

			return "Needs " + parent.label + (condition.isNegated ? " off." : " on.");
		}
	}

	//// Public API

	SettingsPage BuildSettingsPage(SettingsPageInput const& input)
	{
		SettingsPage page;
		std::vector<FileView> const views = ViewFiles(input.declaration, input.files);
		AddHostNotes(input, views, page);

		// A declaration that needs a newer plugin shows no rows (4.6)
		if (input.declaration.needsNewerPlugin)
		{
			return page;
		}

		// The host row first, then the declaration's rows in order, Hidden ones left out:
		// they are never shown, and the save adds them as required keys
		PageSetting createFileRow;
		if (BuildCreateFileRow(input, views, createFileRow))
		{
			page.settings.push_back(createFileRow);
		}

		for (DeclaredSetting const& row : input.declaration.settings)
		{
			if (row.isHidden)
			{
				continue;
			}

			page.settings.push_back(BuildDeclaredRow(row, input, views));
		}

		RefreshGreyedSettings(page.settings);
		return page;
	}

	PageSetting MakePageSetting(DeclaredSetting const& row)
	{
		PageSetting setting;
		setting.id = row.id;
		setting.kind = row.kind;
		setting.label = row.label;
		setting.description = row.description;
		setting.indent = row.indent;
		setting.items = row.items;
		setting.choiceStyle = row.choiceStyle;
		setting.numberStyle = row.numberStyle;
		setting.minimum = row.minimum;
		setting.maximum = row.maximum;
		setting.step = row.step;
		setting.decimals = row.decimals;
		setting.unit = row.unit;
		setting.onWord = row.onWord;
		setting.offWord = row.offWord;
		setting.maximumLength = row.maximumLength;
		setting.defaultValue = row.defaultValue;
		setting.row = row;
		return setting;
	}

	std::vector<RunningValue> ReadFileValues(Declaration const& declaration, std::vector<SettingsFileFacts> const& files)
	{
		// Read exactly as a page reads them, so a row the page shows unchanged never differs
		// from its running value
		std::vector<FileView> const views = ViewFiles(declaration, files);
		std::vector<RunningValue> values;
		for (DeclaredSetting const& row : declaration.settings)
		{
			if (!IsStoringRow(row))
			{
				continue;
			}

			// A file that is there but could not be read gives no value to run on: what the
			// page shows for it then is a guess
			RowReading const read = ReadRow(row, views);
			if (read.view == nullptr || (read.view->facts->isPresent && !read.view->isLoaded))
			{
				continue;
			}

			values.push_back({ row.id, ShowValue(row, read.reading.reading.shownValue) });
		}

		return values;
	}

	void RefreshGreyedSettings(std::vector<PageSetting>& settings)
	{
		// In order, so a condition's row is settled before the rows that name it, which the
		// parser guarantees by letting a row name only an earlier one
		for (size_t index = 0; index < settings.size(); ++index)
		{
			PageSetting& setting = settings[index];
			setting.greyedReason.clear();

			// A row that needs a newer plugin is read-only with that reason alone: its condition
			// may name a row whose values were never read, and the parser makes every row
			// under such a condition need a newer plugin too (4.6), so none of them greys
			SettingCondition const& condition = setting.row.enabledBy;
			if (setting.role != SettingRole::Declared || condition.settingId.empty() || setting.row.needsNewerPlugin)
			{
				continue;
			}

			// A condition naming no shown row (a Hidden one) cannot be checked here, so the
			// row stays as its mod would treat it without the menu: enabled
			PageSetting const* const parent = FindEarlierSetting(settings, index, condition.settingId);
			if (parent == nullptr)
			{
				continue;
			}

			// A chain greys with the reason at its root, as DoE's own walk does (2.5)
			if (!parent->greyedReason.empty())
			{
				setting.greyedReason = parent->greyedReason;
				continue;
			}

			if (!IsConditionMet(*parent, condition))
			{
				setting.greyedReason = DescribeCondition(*parent, condition);
			}
		}
	}

	bool IsSettingEditable(PageSetting const& setting)
	{
		bool const isOwnRow = setting.role == SettingRole::Declared || setting.role == SettingRole::CreateFileRow;
		return isOwnRow && IsStoringKind(setting.kind) && !setting.row.needsNewerPlugin && setting.readOnlyReason.empty() && setting.greyedReason.empty();
	}

	bool IsSettingChanged(PageSetting const& setting)
	{
		// The host CreateFile row compares by its made-up checkbox's words, as any row does
		bool const isOwnRow = setting.role == SettingRole::Declared || setting.role == SettingRole::CreateFileRow;
		return isOwnRow && IsStoringKind(setting.kind) && !IsSameValue(setting, setting.value, setting.openedValue);
	}

	bool IsWaitingForNextStart(PageSetting const& setting)
	{
		// The host CreateFile row makes a file; it is no value a mod runs on
		if (setting.role != SettingRole::Declared || !IsStoringKind(setting.kind) || !setting.isNextStart)
		{
			return false;
		}

		std::string const& reference = setting.hasRunningValue ? setting.runningValue : setting.openedValue;
		return !IsSameValue(setting, setting.value, reference);
	}

	bool ResetSettingsToDefaults(std::vector<PageSetting>& settings)
	{
		bool isChanged = false;
		for (PageSetting& setting : settings)
		{
			bool const isResettable = setting.role == SettingRole::Declared && IsStoringKind(setting.kind) && !setting.row.needsNewerPlugin && setting.readOnlyReason.empty();
			if (!isResettable || IsSameValue(setting, setting.value, setting.row.defaultValue))
			{
				continue;
			}

			setting.value = setting.row.defaultValue;
			isChanged = true;
		}

		// A condition's row may have changed, so its rows may come back or go grey
		RefreshGreyedSettings(settings);
		return isChanged;
	}

	std::string DescribeWaitingSettings(std::vector<PageSetting> const& settings)
	{
		std::string labels;
		for (PageSetting const& setting : settings)
		{
			if (!IsWaitingForNextStart(setting))
			{
				continue;
			}

			if (!labels.empty())
			{
				labels.append(", ");
			}

			labels.append(setting.label);
		}

		if (labels.empty())
		{
			return std::string();
		}

		return WAITING_START + labels + ".";
	}

	bool CheckTypedText(PageSetting const& setting, std::string const& text, std::string& outValue, std::string& outRefusal)
	{
		// Spaces at either end are left out, as every reader trims them anyway (7.4, Text)
		std::string const value(TrimSpaces(text));
		DeclaredSetting const& row = setting.row;
		switch (CheckSettingValue(row, value))
		{
		case ValueRefusal::None:
			break;

		case ValueRefusal::TooLong:
			// MaximumLength counts bytes (4.4), which are characters only in plain ASCII. The
			// field's own byte limit stops most longer text before it gets here.
			outRefusal = IsAscii(value) ? "Enter at most " + std::to_string(row.maximumLength) + " characters." : std::string(TOO_LONG_NON_ASCII_REFUSAL);
			return false;

		case ValueRefusal::BadText:
			// A reader that cuts comments would cut the value at ';' or '#' too
			outRefusal = "Leave out control characters, spaces or quotes at either end";
			if (row.comments == CommentsAfterValues::Keep)
			{
				outRefusal.append(", and ';' and '#'");
			}

			outRefusal.append(".");
			return false;

		case ValueRefusal::NotOfKind:
		case ValueRefusal::OutOfRange:
			// Only a row that is no text gets here, which the window never asks about
			outRefusal = "This value cannot be saved here.";
			return false;
		}

		// A file without UTF-8 takes plain ASCII only (6.2 rule 4), in the sentence the page
		// worked out for the file as it is or as the close makes it
		if (setting.isAsciiOnly && !IsAscii(value))
		{
			outRefusal = setting.asciiOnlyReason.empty() ? DescribeAsciiOnlyFile(row.file) : setting.asciiOnlyReason;
			return false;
		}

		outValue = value;
		outRefusal.clear();
		return true;
	}
}
