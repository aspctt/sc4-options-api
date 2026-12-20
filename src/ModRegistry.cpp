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

#include "ModRegistry.h"

#include "BuiltInDeclarations.h"
#include "FileHash.h"
#include "IniDocument.h"
#include "IniFiles.h"
#include "Logger.h"
#include "ModSwitches.h"
#include "SettingsSave.h"
#include "WindowsText.h"

#include <windows.h>

#include <stddef.h>
#include <stdint.h>

#include <iterator>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

/*
 * The registry decides what is read and from where, and nothing else: which declaration a
 * DLL's page uses (docs/mod-options.md 2.1 and 4.1), the files its rows name, and the values
 * those rows showed at the start (2.4). What a page makes of the bytes is SettingsPage's, and
 * what Accept writes is SettingsSave's, so every rule about values stays pure and is tested
 * on bytes in memory; this file only reads files, hashes DLLs and says in the log, once a
 * session, what it found.
 *
 * Everything here runs on the game's main thread, from the director's PreFrameWorkInit and
 * from the window, so the session's state below needs no lock.
 */
namespace optionsapi
{
	//// Types

	namespace
	{
		/** One declaration file beside a DLL, as read and parsed for that DLL. */
		struct DeclarationFile
		{
			// Its full path, and its plain name as the page's notes say it
			std::string path;
			std::string name;

			// Whether it parsed as a declaration this DLL can use (ParseDeclaration's result),
			// with what it gave
			bool isUsable = false;
			Declaration declaration;
			std::vector<DeclarationProblem> problems;

			// Why a file that is there was not used, a whole sentence for the page (4.6);
			// empty for a usable file and for no file at all
			std::string unusedNote;
		};

		/** One file as read now: whether it is there, its bytes, and why it was not read. */
		struct FileReading
		{
			bool isPresent = false;
			bool isRead = false;
			std::string bytes;

			// Why a file that is there was not read, in words that sit inside the page's
			// brackets ("the file is in use, error 32")
			std::string problem;

			// Its read-only attribute, and whether Windows refused to open it for reading
			bool isReadOnly = false;
			bool isAccessDenied = false;
		};

		/** A DLL's SHA-256, kept for the process with the size and write time it was read at. */
		struct DllHash
		{
			std::string path;
			uint64_t size = 0;
			uint64_t lastWriteTime = 0;
			std::string sha256;
		};
	}

	//// Constants

	namespace
	{
		// This plugin's level, which a declaration's MinimumLevel is compared with (4.6)
		constexpr uint32_t PLUGIN_LEVEL = 1;

		// What takes the place of a DLL's last extension to name its declaration files: its
		// own, and the copy sc4pac installs beside it rather than replace a file (4.1)
		constexpr std::string_view DECLARATION_ENDING = ".OptionsAPI.ini";
		constexpr std::string_view PACNEW_DECLARATION_ENDING = ".OptionsAPI_sc4pacnew.ini";

		// SC4 Options API's own DLL, as its built-in entry names it (6.4)
		constexpr std::string_view OPTIONS_API_DLL_NAME = "SC4OptionsAPI.dll";

		// Our own entry's log row, whose effect follows whether the log was opened (6.4)
		constexpr std::string_view LOG_LEVEL_SETTING_ID = "LogLevel";

		// The separators a folder ends with in a path, as Windows and the game write them
		constexpr std::string_view FOLDER_SEPARATORS = "\\/";

		// Why a file that Windows could not check is not read. It sits inside the page's
		// brackets ("X.ini cannot be read (...)"), so it has no full stop of its own.
		constexpr std::string_view UNKNOWN_PRESENCE_WORDS = "Windows could not say whether it is there";

		// Why a declaration file over 256 KiB is not read (4.2). ReadWholeFile reads up to
		// 1 MiB, so a file between the two is read, but no more of it is used.
		constexpr std::string_view TOO_LARGE_DECLARATION_WORDS = "it is over 256 KiB";

		// How the log names a built-in entry as the source of a DLL's page
		constexpr std::string_view BUILT_IN_SOURCE_WORDS = "its built-in entry";

		// The end of every page note that sends the player to the log for the details
		constexpr std::string_view SEE_LOG_SENTENCE = " See SC4OptionsAPI.log.";

		// What keeps the parts of a key apart in the lists of what the log said: a line
		// break is in no path, file name or Windows error's words
		constexpr char KEY_SEPARATOR = '\n';
	}

	//// State

	namespace
	{
		// The values each mod's rows showed at the start (2.4), filled by RecordRunningValues
		RunningValueStore runningValues;

		// Each DLL hashed this session, so Department of Efficiency's DLL, the one entry that
		// lists DllSha256, is not read whole at every opening of the window
		std::vector<DllHash> dllHashes;

		// What the log said once a session, so the window's openings do not repeat it: which
		// declaration each DLL uses (the DLL's path and the source); each problem of each
		// declaration source (the file's path or the built-in entry's name, and the problem as
		// described, line and field included); and each file that could not be read, written
		// or hashed (its path and the reason). A key is noted only once its line was written
		// (ShouldLogOnce), so a problem added to a file mid-session, as its author tests it,
		// and a line a quieter level held back before the player raised it on the Options API
		// page, are still written at a later opening, where the page points to the log.
		std::vector<std::string> loggedUses;
		std::vector<std::string> loggedSourceProblems;
		std::vector<std::string> loggedFileProblems;
	}

	//// Private Functions

	namespace
	{
		/**
		 * Whether a line at this level should be written now for what a key stands for: the
		 * log lets the level through and has not said it yet this session. The key is noted
		 * only then, and the caller logs only then. A line the log's level holds back is not
		 * noted, or a later read, after the player raised the level from the Options API page,
		 * could never write it while the page still sends the player to the log. Keys hold
		 * paths, so they compare as NTFS compares names, ignoring case.
		 */
		bool ShouldLogOnce(LogLevel level, std::vector<std::string>& logged, std::string const& key)
		{
			if (!IsLogged(level))
			{
				return false;
			}

			for (std::string const& said : logged)
			{
				if (IsSamePathText(said, key))
				{
					return false;
				}
			}

			logged.push_back(key);
			return true;
		}

		/**
		 * A path without its last extension: cut at the last '.' of its file name. A dot in a
		 * folder's name is never taken for an extension, and a name without one is kept whole,
		 * as ModSwitches cuts a DLL's path for its loader ini.
		 */
		std::string_view CutLastExtension(std::string_view path)
		{
			size_t const dot = path.rfind('.');
			if (dot == std::string_view::npos)
			{
				return path;
			}

			size_t const lastSeparator = path.find_last_of(FOLDER_SEPARATORS);
			if (lastSeparator != std::string_view::npos && lastSeparator > dot)
			{
				return path;
			}

			return path.substr(0, dot);
		}

		/** A declaration file beside a DLL: its path with the last extension replaced (4.1). */
		std::string DeclarationPathOf(std::string_view dllPath, std::string_view ending)
		{
			std::string path(CutLastExtension(dllPath));
			path.append(ending);
			return path;
		}

		/** Text that ends a sentence, given a full stop when it has none. */
		std::string EndWithFullStop(std::string text)
		{
			if (text.empty() || (text.back() != '.' && text.back() != '!' && text.back() != '?'))
			{
				text.push_back('.');
			}

			return text;
		}

		/**
		 * Whether a declaration's row keeps a value in a file this plugin reads and writes: any
		 * kind but a heading or a note, unless it needs a newer plugin, which keeps its kind
		 * without the fields that read it (4.6), as SettingsPage counts rows.
		 */
		bool IsStoringRow(DeclaredSetting const& row)
		{
			return row.kind != SettingKind::Heading && row.kind != SettingKind::Note && !row.needsNewerPlugin;
		}

		/** How many rows a declaration left out (4.6), which the page's note counts. */
		size_t CountRowsLeftOut(std::vector<DeclarationProblem> const& problems)
		{
			size_t count = 0;
			for (DeclarationProblem const& problem : problems)
			{
				if (problem.weight == ProblemWeight::RowLeftOut)
				{
					++count;
				}
			}

			return count;
		}

		/**
		 * Logs each problem of a declaration under the name of where it came from, once a
		 * session per source and problem (8: "warn once a session, per row: file, line,
		 * field"): a row left out and a declaration not used as warnings, which the page
		 * points to; what was only put right or ignored at debug level (4.6). The source's
		 * words, its path or the built-in entry's name, also key what was said.
		 */
		void LogProblems(std::string const& sourceWords, std::vector<DeclarationProblem> const& problems)
		{
			for (DeclarationProblem const& problem : problems)
			{
				std::string const described = DescribeProblem(problem);
				bool const isWarning = problem.weight == ProblemWeight::RowLeftOut || problem.weight == ProblemWeight::NotUsed;
				if (!ShouldLogOnce(isWarning ? LOG_LEVEL_WARN : LOG_LEVEL_DEBUG, loggedSourceProblems, sourceWords + KEY_SEPARATOR + described))
				{
					continue;
				}

				if (isWarning)
				{
					LogWarn("Mod Options, %s: %s", sourceWords.c_str(), described.c_str());
				}
				else
				{
					LogDebug("Mod Options, %s: %s", sourceWords.c_str(), described.c_str());
				}
			}
		}

		/**
		 * The page's note for a declaration file the parser did not use (4.6):
		 * "SC4Foo.OptionsAPI.ini was not used: line 3, Format: ... See SC4OptionsAPI.log.",
		 * naming the first problem that stopped it, as the rest may only follow from it.
		 */
		std::string DescribeUnusedFile(std::string const& name, std::vector<DeclarationProblem> const& problems)
		{
			for (DeclarationProblem const& problem : problems)
			{
				if (problem.weight == ProblemWeight::NotUsed)
				{
					return name + " was not used: " + EndWithFullStop(DescribeProblem(problem)) + std::string(SEE_LOG_SENTENCE);
				}
			}

			// The parser always names why it refused, so this is only a guard that still
			// tells the player where to look
			return name + " was not used." + std::string(SEE_LOG_SENTENCE);
		}

		/**
		 * Reads one file now as a page needs it (6.2 rule 1): whether it is there, its bytes,
		 * and why it was not read. A file Windows cannot say is there counts as there and not
		 * read: taken as missing, the page would offer to create it over one that may be
		 * there. A file opened for writing is not tried: Accept finds a write refusal itself,
		 * and opening the file to write could wake a mod watching it.
		 */
		FileReading ReadFileNow(std::string const& path)
		{
			FileReading reading;
			PathState const state = GetPathState(path);
			if (state == PathState::Missing)
			{
				return reading;
			}

			reading.isPresent = true;
			if (state == PathState::Unknown)
			{
				reading.problem = UNKNOWN_PRESENCE_WORDS;
				return reading;
			}

			FileRead read = ReadWholeFile(path);
			switch (read.result)
			{
			case FileReadResult::Read:
				reading.isRead = true;
				reading.bytes = std::move(read.bytes);
				reading.isReadOnly = read.isReadOnly;
				return reading;

			// Gone between the check and the read, as when the player renames it: missing
			case FileReadResult::Missing:
				reading.isPresent = false;
				return reading;

			// Access denied has a sentence of its own on the page, which says what to do
			case FileReadResult::AccessDenied:
				reading.isAccessDenied = true;
				reading.problem = DescribeReadFailureInsideBrackets(read);
				return reading;

			case FileReadResult::TooLarge:
			case FileReadResult::InUse:
			case FileReadResult::Failed:
				reading.problem = DescribeReadFailureInsideBrackets(read);
				return reading;
			}

			// A result no enumerator names: there, and not read, which keeps its rows unchanged
			reading.problem = DescribeReadFailureInsideBrackets(read);
			return reading;
		}

		/**
		 * One settings file as a page reads it (SettingsPage.h): the file, and sc4pac's copy
		 * beside it, each read now.
		 */
		SettingsFileFacts ReadFileFacts(std::string const& name, std::string const& path, bool isLoaderIni)
		{
			SettingsFileFacts facts;
			facts.name = name;
			facts.path = path;
			facts.isLoaderIni = isLoaderIni;

			FileReading file = ReadFileNow(path);
			facts.isPresent = file.isPresent;
			facts.isRead = file.isRead;
			facts.bytes = std::move(file.bytes);
			facts.readProblem = std::move(file.problem);
			facts.isReadOnlyAttribute = file.isReadOnly;
			facts.isAccessDenied = file.isAccessDenied;

			// The copy is read whether the file is there or not: the page uses it only while
			// the file is missing, but a file read at the opening may be gone by Accept, which
			// reads the files again through here and then needs the copy's bytes
			FileReading copy = ReadFileNow(PacnewPathOf(path));
			facts.hasPacnew = copy.isPresent;
			facts.isPacnewRead = copy.isRead;
			facts.pacnewBytes = std::move(copy.bytes);
			return facts;
		}

		/**
		 * Says in the log, once a session per file and reason, why a settings file's rows
		 * cannot be changed as far as reading it showed (8): it could not be read, or its
		 * read-only attribute is set. What the editor refuses in the bytes (UTF-16, over
		 * 1 MiB) and the file's lines are the page's to find.
		 */
		void LogFileProblem(SettingsFileFacts const& facts)
		{
			if (facts.isPresent && !facts.isRead)
			{
				if (ShouldLogOnce(LOG_LEVEL_WARN, loggedFileProblems, facts.path + KEY_SEPARATOR + facts.readProblem))
				{
					LogWarn("Mod Options could not read %s (%s), so its settings cannot be changed.", facts.path.c_str(), facts.readProblem.c_str());
				}

				return;
			}

			if (facts.isRead && facts.isReadOnlyAttribute && ShouldLogOnce(LOG_LEVEL_WARN, loggedFileProblems, facts.path + KEY_SEPARATOR + "read-only"))
			{
				LogWarn("Mod Options: %s is read-only, so its settings cannot be changed.", facts.path.c_str());
			}
		}

		/**
		 * Reads one declaration file beside a DLL and parses it for that DLL (4.1, 4.2): a
		 * missing file is skipped quietly; one that cannot be read, is over 256 KiB, or does
		 * not parse gets a note. Its problems are logged once a session.
		 */
		DeclarationFile ReadDeclarationFile(std::string const& path, PluginDll const& dll)
		{
			DeclarationFile file;
			file.path = path;
			file.name = std::string(FileNameOf(path));

			FileRead const read = ReadWholeFile(path);
			if (read.result == FileReadResult::Missing)
			{
				return file;
			}

			// Read whole up to 1 MiB, but a declaration holds at most 256 KiB (4.2), so a larger
			// one is refused here with the same words, whichever limit it passed
			std::string words;
			if (read.result == FileReadResult::TooLarge || (read.result == FileReadResult::Read && read.bytes.size() > MAXIMUM_DECLARATION_BYTES))
			{
				words = TOO_LARGE_DECLARATION_WORDS;
			}
			else if (read.result != FileReadResult::Read)
			{
				words = DescribeReadFailureInsideBrackets(read);
			}

			if (!words.empty())
			{
				file.unusedNote = file.name + " could not be read (" + words + "), so it was not used.";
				if (ShouldLogOnce(LOG_LEVEL_WARN, loggedSourceProblems, path + KEY_SEPARATOR + words))
				{
					LogWarn("Mod Options could not read %s (%s), so it was not used.", path.c_str(), words.c_str());
				}

				return file;
			}

			// Parsed for the DLL it sits beside: a Dll naming another refuses it (4.3), and a
			// row's File defaults to that DLL's own name with .ini
			DeclarationSource source;
			source.dllFileName = dll.fileName;
			source.originalFilename = dll.originalFileName;
			source.isBuiltIn = false;
			source.pluginLevel = PLUGIN_LEVEL;
			file.isUsable = ParseDeclaration(read.bytes, source, file.declaration, file.problems);
			if (!file.isUsable)
			{
				file.unusedNote = DescribeUnusedFile(file.name, file.problems);
			}

			// Every read, as each problem is said once by itself: one added since the last read
			// is new, and one said already is not repeated
			LogProblems(path, file.problems);
			return file;
		}

		/**
		 * SC4 Options API's built-in entry for a DLL (6.4), by its OriginalFilename, else its
		 * file name, parsed as a built-in for that DLL. False for a DLL without one, and for
		 * an entry that does not parse, which is a bug in this plugin: the error goes to the
		 * log and the mod is listed without settings.
		 */
		bool ReadBuiltInDeclaration(PluginDll const& dll, ModDeclaration& inOutDeclaration)
		{
			std::string_view text;
			if (!FindBuiltInDeclaration(dll.fileName, dll.originalFileName, text))
			{
				return false;
			}

			// The name the entry was found by, for the log: the OriginalFilename survives a
			// renamed DLL, so it is the one the entry's Dll names
			std::string const entryName = dll.originalFileName.empty() ? dll.fileName : dll.originalFileName;
			std::string const sourceWords = "SC4 Options API's entry for " + entryName;

			// Parsed with the DLL's own file name, so a row whose File is not given reads the
			// file a renamed DLL reads, as for a declaration file beside it (4.3)
			DeclarationSource source;
			source.dllFileName = dll.fileName;
			source.originalFilename = dll.originalFileName;
			source.isBuiltIn = true;
			source.pluginLevel = PLUGIN_LEVEL;
			Declaration declaration;
			std::vector<DeclarationProblem> problems;
			bool const isParsed = ParseDeclaration(text, source, declaration, problems);
			if (!isParsed && ShouldLogOnce(LOG_LEVEL_ERROR, loggedSourceProblems, sourceWords))
			{
				LogError("Mod Options: SC4 Options API's entry for %s does not parse, so %s is listed without settings. This is a bug in SC4 Options API.", entryName.c_str(), dll.path.c_str());
			}

			LogProblems(sourceWords, problems);
			if (!isParsed)
			{
				return false;
			}

			inOutDeclaration.origin = DeclarationOrigin::BuiltIn;
			inOutDeclaration.sourcePath.clear();
			inOutDeclaration.sourceName.clear();
			inOutDeclaration.declaration = std::move(declaration);
			inOutDeclaration.problems = std::move(problems);
			return true;
		}

		/**
		 * A file's size and last write time, which tell one build of a DLL from another
		 * without reading it. False when Windows cannot say.
		 */
		bool ReadFileStamp(std::string const& path, uint64_t& outSize, uint64_t& outLastWriteTime)
		{
			WIN32_FILE_ATTRIBUTE_DATA data{};
			if (!GetFileAttributesExW(WidenUtf8(path).c_str(), GetFileExInfoStandard, &data))
			{
				return false;
			}

			// Each pair of 32-bit halves joined into one 64-bit number. The high half is widened
			// before the shift, as a 32-bit value shifted by 32 would lose it; widening an
			// unsigned 32-bit value to 64 bits is exact.
			outSize = (static_cast<uint64_t>(data.nFileSizeHigh) << 32) | static_cast<uint64_t>(data.nFileSizeLow);
			outLastWriteTime = (static_cast<uint64_t>(data.ftLastWriteTime.dwHighDateTime) << 32) | static_cast<uint64_t>(data.ftLastWriteTime.dwLowDateTime);
			return true;
		}

		/**
		 * A DLL's SHA-256 as lower-case hexadecimal (4.3, DllSha256): the one hashed earlier
		 * this session while the DLL's size and write time are unchanged, else read whole now.
		 * False when it cannot be read or hashed.
		 */
		bool FindDllSha256(std::string const& path, std::string& outSha256)
		{
			uint64_t size = 0;
			uint64_t lastWriteTime = 0;
			bool const hasStamp = ReadFileStamp(path, size, lastWriteTime);
			if (hasStamp)
			{
				for (DllHash const& hash : dllHashes)
				{
					if (hash.size == size && hash.lastWriteTime == lastWriteTime && IsSamePathText(hash.path, path))
					{
						outSha256 = hash.sha256;
						return true;
					}
				}
			}

			std::string sha256;
			if (!HashFileSha256(WidenUtf8(path), sha256))
			{
				return false;
			}

			// Kept only when the stamp after the read is the one before it: a DLL replaced while
			// it was read is hashed again next time, rather than its new stamp standing for
			// bytes partly of the old build. One entry per path, so an older build's goes.
			uint64_t sizeAfter = 0;
			uint64_t lastWriteTimeAfter = 0;
			if (hasStamp && ReadFileStamp(path, sizeAfter, lastWriteTimeAfter) && sizeAfter == size && lastWriteTimeAfter == lastWriteTime)
			{
				std::vector<DllHash> kept;
				for (DllHash& hash : dllHashes)
				{
					if (!IsSamePathText(hash.path, path))
					{
						kept.push_back(std::move(hash));
					}
				}

				kept.push_back({ path, size, lastWriteTime, sha256 });
				dllHashes = std::move(kept);
			}

			outSha256 = std::move(sha256);
			return true;
		}

		/**
		 * Whether a DLL's build is one its declaration was checked against (IsKnownBuild): its
		 * version resource's FILEVERSION, and its hash only when the declaration lists any, as
		 * hashing reads the whole DLL. A DLL that cannot be hashed counts as unknown, so its
		 * page is read-only rather than writing values a changed build may reject (6.4, G4).
		 */
		bool CheckKnownBuild(Declaration const& declaration, PluginDll const& dll)
		{
			// The scan keeps the version resource's FILEVERSION as four numbers of the same type
			FileVersion version;
			static_assert(sizeof(FileVersion::parts) == sizeof(PluginDll::version), "A FileVersion holds the four parts of a PluginDll's version");
			for (size_t index = 0; index < std::size(version.parts); ++index)
			{
				version.parts[index] = dll.version[index];
			}

			// Said once a session per DLL, as every opening of the window checks the build again
			std::string sha256;
			if (!declaration.dllSha256.empty() && !FindDllSha256(dll.path, sha256) && ShouldLogOnce(LOG_LEVEL_WARN, loggedFileProblems, dll.path + KEY_SEPARATOR + "hash"))
			{
				LogWarn("Mod Options could not hash %s, so it counts as a build its declaration does not know.", dll.path.c_str());
			}

			return IsKnownBuild(declaration, dll.hasVersion ? &version : nullptr, sha256);
		}

		/**
		 * Says in the log which declaration a DLL's page uses (8), once a session per DLL and
		 * source, and whether its build is one the declaration knows.
		 */
		void LogUseOnce(PluginDll const& dll, ModDeclaration const& found)
		{
			std::string const sourceWords = found.origin == DeclarationOrigin::File ? found.sourceName : std::string(BUILT_IN_SOURCE_WORDS);
			if (!ShouldLogOnce(LOG_LEVEL_INFO, loggedUses, dll.path + KEY_SEPARATOR + sourceWords))
			{
				return;
			}

			LogInfo("Mod Options: %s uses %s.", dll.path.c_str(), sourceWords.c_str());
			if (!found.isKnownBuild)
			{
				LogInfo("Mod Options: %s is not a build %s was checked against, so its settings are shown but cannot be changed.", dll.path.c_str(), sourceWords.c_str());
			}
		}

		/**
		 * The values a mod's rows show from its files now, the ones it runs with when read at
		 * the start (2.4).
		 */
		std::vector<RunningValue> ReadModValues(std::string const& dllPath, Declaration const& declaration)
		{
			return ReadFileValues(declaration, ReadSettingsFiles(declaration, dllPath));
		}

		/**
		 * Sets a row's value among a mod's values, found by its ID in any case (4.2), adding
		 * the row when it is not there.
		 */
		void PutRunningValue(std::vector<RunningValue>& values, std::string_view settingId, std::string const& value)
		{
			for (RunningValue& running : values)
			{
				if (IsSameName(running.settingId, settingId, NameMatch::IgnoringCase))
				{
					running.value = value;
					return;
				}
			}

			values.push_back({ std::string(settingId), value });
		}

		/** Keeps a mod's values as the ones it runs with this session, one debug line each. */
		void RecordModValues(std::string const& dllPath, std::vector<RunningValue> values)
		{
			for (RunningValue const& value : values)
			{
				LogDebug("Mod Options: %s started with %s=%s.", dllPath.c_str(), value.settingId.c_str(), value.value.c_str());
			}

			runningValues.Record(dllPath, std::move(values));
		}
	}

	//// Public API

	void SettingsFileState::AddRows(std::string const& targetPath, std::vector<DeclaredSetting> const& rows)
	{
		// One entry per file, as NTFS compares names: a second call for the same file adds to
		// the rows already known for it
		for (FileRows& file : files)
		{
			if (IsSamePathText(file.path, targetPath))
			{
				file.rows.insert(file.rows.end(), rows.begin(), rows.end());
				return;
			}
		}

		files.push_back({ targetPath, rows });
	}

	bool SettingsFileState::IsHeldNow(std::string_view targetPath, PendingEdit const& edit)
	{
		// A switch is the game's, read by its loader's own rule, whatever row names the key
		if (IsSwitchEdit(edit))
		{
			return fallback.IsHeldNow(targetPath, edit);
		}

		// The row whose key the edit is, its section and key compared under the edit's
		// match, which MakeRowEdit gives the row's own
		DeclaredSetting const* row = nullptr;
		for (FileRows const& file : files)
		{
			if (!IsSamePathText(file.path, targetPath))
			{
				continue;
			}

			for (DeclaredSetting const& candidate : file.rows)
			{
				if (IsSameName(candidate.section, edit.section, edit.match) && IsSameName(candidate.key, edit.key, edit.match))
				{
					row = &candidate;
					break;
				}
			}

			if (row != nullptr)
			{
				break;
			}
		}

		// A key no row known here names: compared as written, as before plan step 6
		if (row == nullptr)
		{
			return fallback.IsHeldNow(targetPath, edit);
		}

		// The file and its copy as they are now, the row's rules deciding. Whether the file is
		// a loader ini is not known here and does not change what a row reads from it or from
		// the copy (SettingsSave.h, IsEditHeldByRow), so it is left false.
		std::string const path(targetPath);
		SettingsFileFacts const facts = ReadFileFacts(std::string(FileNameOf(path)), path, false);
		return IsEditHeldByRow(*row, facts, edit.value);
	}

	void RunningValueStore::Record(std::string const& dllPath, std::vector<RunningValue> values)
	{
		for (ModValues& mod : mods)
		{
			if (IsSamePathText(mod.dllPath, dllPath))
			{
				mod.values = std::move(values);
				return;
			}
		}

		mods.push_back({ dllPath, std::move(values) });
	}

	std::vector<RunningValue> RunningValueStore::Find(std::string_view dllPath) const
	{
		for (ModValues const& mod : mods)
		{
			if (IsSamePathText(mod.dllPath, dllPath))
			{
				return mod.values;
			}
		}

		return std::vector<RunningValue>();
	}

	void RunningValueStore::MoveOn(std::string_view dllPath, std::string_view settingId, std::string const& value)
	{
		// The mod, added when it was not recorded at the start, so the row's saved value still
		// counts as what it runs with from now on
		ModValues* found = nullptr;
		for (ModValues& mod : mods)
		{
			if (IsSamePathText(mod.dllPath, dllPath))
			{
				found = &mod;
				break;
			}
		}

		if (found == nullptr)
		{
			mods.push_back({ std::string(dllPath), std::vector<RunningValue>() });
			found = &mods.back();
		}

		// IDs are unique ignoring ASCII case (4.2), so a row is found however a caller spells it
		for (RunningValue& running : found->values)
		{
			if (IsSameName(running.settingId, settingId, NameMatch::IgnoringCase))
			{
				running.value = value;
				return;
			}
		}

		found->values.push_back({ std::string(settingId), value });
	}

	bool FindModDeclaration(PluginDll const& dll, ModDeclaration& outDeclaration)
	{
		outDeclaration = ModDeclaration();

		// Both declaration files beside the DLL, its own first, so it wins a tie (4.1)
		DeclarationFile files[] = {
			ReadDeclarationFile(DeclarationPathOf(dll.path, DECLARATION_ENDING), dll),
			ReadDeclarationFile(DeclarationPathOf(dll.path, PACNEW_DECLARATION_ENDING), dll),
		};

		// The usable one with the higher Revision, the earlier on a tie; every file there but
		// not used gets its note, which the page shows whatever is used in its place (4.6)
		DeclarationFile* chosen = nullptr;
		for (DeclarationFile& file : files)
		{
			if (!file.unusedNote.empty())
			{
				outDeclaration.unusedNotes.push_back(file.unusedNote);
			}

			if (file.isUsable && (chosen == nullptr || file.declaration.revision > chosen->declaration.revision))
			{
				chosen = &file;
			}
		}

		// Else the built-in entry, the next source down (2.1). Without one the DLL has no
		// settings, and the notes say why a file beside it did not give any.
		if (chosen != nullptr)
		{
			outDeclaration.origin = DeclarationOrigin::File;
			outDeclaration.sourcePath = chosen->path;
			outDeclaration.sourceName = chosen->name;
			outDeclaration.declaration = std::move(chosen->declaration);
			outDeclaration.problems = std::move(chosen->problems);
		}
		else if (!ReadBuiltInDeclaration(dll, outDeclaration))
		{
			return false;
		}

		outDeclaration.rowsLeftOut = CountRowsLeftOut(outDeclaration.problems);
		outDeclaration.isKnownBuild = CheckKnownBuild(outDeclaration.declaration, dll);
		LogUseOnce(dll, outDeclaration);
		return true;
	}

	ModDeclaration FindOptionsApiDeclaration(bool wasLogOpenAtStart)
	{
		// Our own entry, parsed as a built-in for SC4OptionsAPI.dll. Its File is given, so the
		// DLL's own name, renamed or not, does not change which ini it reads.
		ModDeclaration found;
		DeclarationSource source;
		source.dllFileName = OPTIONS_API_DLL_NAME;
		source.isBuiltIn = true;
		source.pluginLevel = PLUGIN_LEVEL;
		std::string const sourceWords = "SC4 Options API's own entry";
		bool const isParsed = ParseDeclaration(GetOptionsApiDeclaration(), source, found.declaration, found.problems);
		if (!isParsed && ShouldLogOnce(LOG_LEVEL_ERROR, loggedSourceProblems, sourceWords))
		{
			LogError("Mod Options: SC4 Options API's own entry does not parse, so its page has no log setting. This is a bug in SC4 Options API.");
		}

		LogProblems(sourceWords, found.problems);
		if (!isParsed)
		{
			return ModDeclaration();
		}

		found.origin = DeclarationOrigin::BuiltIn;
		found.rowsLeftOut = CountRowsLeftOut(found.problems);
		found.isKnownBuild = true;

		// A log that was not opened at this start cannot take a new level now: opening it
		// would empty SC4OptionsAPI.log, or create it in a Plugins folder while the game runs
		// (Logger.h, LogSetLevel), so the row waits for the next start like any other
		if (!wasLogOpenAtStart)
		{
			for (DeclaredSetting& row : found.declaration.settings)
			{
				if (IsSameName(row.id, LOG_LEVEL_SETTING_ID, NameMatch::IgnoringCase))
				{
					row.effect = SettingEffect::NextStart;
				}
			}
		}

		return found;
	}

	std::string SettingsFilePathOf(std::string_view dllPath, std::string_view fileName)
	{
		// The DLL's folder with its separator, then the name. A declaration's File is a plain
		// name (4.4), so nothing in it climbs out of that folder. A path without a folder,
		// which no caller passes, gives the name alone.
		size_t const lastSeparator = dllPath.find_last_of(FOLDER_SEPARATORS);
		std::string path(lastSeparator == std::string_view::npos ? std::string_view() : dllPath.substr(0, lastSeparator + 1));
		path.append(fileName);
		return path;
	}

	std::vector<SettingsFileFacts> ReadSettingsFiles(Declaration const& declaration, std::string const& dllPath)
	{
		// The loader ini, which the game's loader reads for a DLL it has not loaded, is written
		// only when the game closes (6.3), so the page needs to know which file it is
		std::string const loaderIniPath = LoaderIniPathOf(dllPath);

		// One per name, in the order the rows first name them, Hidden rows included, as the
		// save writes their keys too. Names compare ignoring ASCII case, as the page finds a
		// row's file (SettingsPage.cpp); the first spelling is the one the page shows.
		std::vector<SettingsFileFacts> files;
		for (DeclaredSetting const& row : declaration.settings)
		{
			if (!IsStoringRow(row) || row.file.empty())
			{
				continue;
			}

			bool isKnown = false;
			for (SettingsFileFacts const& file : files)
			{
				if (IsSameName(file.name, row.file, NameMatch::IgnoringCase))
				{
					isKnown = true;
					break;
				}
			}

			if (isKnown)
			{
				continue;
			}

			std::string const path = SettingsFilePathOf(dllPath, row.file);
			files.push_back(ReadFileFacts(row.file, path, IsSamePathText(path, loaderIniPath)));
			LogFileProblem(files.back());
		}

		return files;
	}

	RunningValueStore& GetRunningValues(void)
	{
		return runningValues;
	}

	void RecordRunningValues(std::vector<PluginDll> const& dlls, std::string const& ownDllPath)
	{
		// Every DLL with a declaration, running or not: a change to one that does not run
		// waits for the next start too, and shows "*" while it differs from what the files
		// held at this one
		for (PluginDll const& dll : dlls)
		{
			// Another copy of SC4 Options API gets no settings page, so nothing of it is kept
			if (dll.isOptionsApiCopy)
			{
				continue;
			}

			ModDeclaration found;
			if (!FindModDeclaration(dll, found))
			{
				continue;
			}

			RecordModValues(dll.path, ReadModValues(dll.path, found.declaration));
		}

		// Our own page, under our own DLL's path, as the window finds it. Without that path
		// the file's place is unknown, and the window gives the page no setting either.
		if (ownDllPath.empty())
		{
			LogDebug("Mod Options kept no running values for SC4 Options API itself: its own DLL's path is unknown.");
			return;
		}

		ModDeclaration const own = FindOptionsApiDeclaration(IsLogOpen());
		if (own.origin == DeclarationOrigin::None)
		{
			return;
		}

		// The log runs at the level the director opened it at, at OnStart, which is not
		// always what SC4OptionsAPI.ini holds by now: a start that applied the queue after a
		// crash may have created or changed the file since. Read from the file, a level the
		// log is not running at would show as running, with no "*", and picking it again would
		// count as no change. So the row keeps the log's own level, off included, whether or
		// not the log is open and whether or not the file could be read.
		std::vector<RunningValue> ownValues = ReadModValues(ownDllPath, own.declaration);
		PutRunningValue(ownValues, LOG_LEVEL_SETTING_ID, GetLogLevelName(GetLogLevel()));
		RecordModValues(ownDllPath, std::move(ownValues));
	}
}
