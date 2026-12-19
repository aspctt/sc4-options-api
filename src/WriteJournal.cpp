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

#include "WriteJournal.h"

#include <charconv>
#include <system_error>
#include <utility>

namespace optionsapi
{
	//// Types

	namespace
	{
		/** One key a record may hold: its value once read, and whether a line gave it. */
		struct RecordField
		{
			std::string_view key;
			std::string_view value;
			bool isFound = false;
		};
	}

	//// Constants

	namespace
	{
		// The record's one section, written first
		constexpr std::string_view RECORD_HEADER = "[Write]";

		// The record's keys, in the order Save writes them
		constexpr std::string_view FORMAT_KEY = "Format";
		constexpr std::string_view KIND_KEY = "Kind";
		constexpr std::string_view TARGET_KEY = "Target";
		constexpr std::string_view LENGTH_KEY = "Length";
		constexpr std::string_view SHA256_KEY = "Sha256";
		constexpr std::string_view BACKUP_KEY = "Backup";

		// The only format this plugin reads, and the words of each kind
		constexpr std::string_view FORMAT_VERSION = "1";
		constexpr std::string_view EDIT_WORD = "Edit";
		constexpr std::string_view CREATE_WORD = "Create";

		// The digits of a SHA-256 written as Save writes it: 64 of them, lower case, as
		// HashBytesSha256 gives them. An upper-case hash is refused rather than folded, so a
		// record compares with the target's hash byte for byte.
		constexpr size_t SHA256_DIGITS = 64;
		constexpr std::string_view HEXADECIMAL_DIGITS = "0123456789abcdef";

		// What no value may hold: a NUL, and a CR, which is how a record saved with CRLF
		// endings shows (its LF splits the lines). Windows allows neither in a path, so a
		// target or backup holding one was not written by this plugin. Sized by hand, as a
		// literal holding a NUL would otherwise end there.
		constexpr std::string_view CR_AND_NUL("\r\0", 2);
	}

	//// Private Functions

	namespace
	{
		/** Appends a key line with no spaces around '=' and an LF ending. */
		void AppendField(std::string& text, std::string_view key, std::string_view value)
		{
			text.append(key);
			text.push_back('=');
			text.append(value);
			text.push_back('\n');
		}

		/** The word for a kind, or nothing for a value no enumerator names, which Load refuses. */
		std::string_view SpellKind(JournalKind kind)
		{
			switch (kind)
			{
			case JournalKind::Edit:
				return EDIT_WORD;

			case JournalKind::Create:
				return CREATE_WORD;
			}

			return std::string_view();
		}

		/** Reads a kind from its word, spelled exactly as Save spells it. */
		bool ReadKind(std::string_view word, JournalKind& outKind)
		{
			if (word == EDIT_WORD)
			{
				outKind = JournalKind::Edit;
				return true;
			}

			if (word == CREATE_WORD)
			{
				outKind = JournalKind::Create;
				return true;
			}

			return false;
		}

		/**
		 * Reads a length: decimal digits only, as std::to_string writes a uint64_t. A sign,
		 * spaces, a fraction, another base or a number too large for 64 bits is refused.
		 */
		bool ReadLength(std::string_view text, uint64_t& outLength)
		{
			if (text.empty() || text.find_first_not_of("0123456789") != std::string_view::npos)
			{
				return false;
			}

			// from_chars stops at the end and reports a number past uint64_t's range, which the
			// digit check above cannot see
			uint64_t length = 0;
			std::from_chars_result const result = std::from_chars(text.data(), text.data() + text.size(), length);
			if (result.ec != std::errc() || result.ptr != text.data() + text.size())
			{
				return false;
			}

			outLength = length;
			return true;
		}

		/** Whether text is a SHA-256 as Save writes it: 64 lower-case hexadecimal digits. */
		bool IsSha256Text(std::string_view text)
		{
			return text.size() == SHA256_DIGITS && text.find_first_not_of(HEXADECIMAL_DIGITS) == std::string_view::npos;
		}

		/**
		 * Reads the key lines after [Write] into their fields. False for any line that is not
		 * a known key written once: a blank or stray line, an unknown key, or one repeated.
		 * The value is everything after the line's first '=', untrimmed and with no comment
		 * cut, as a path may hold spaces, '=', ';' and '#'.
		 */
		template <size_t Count>
		bool ReadFields(std::string_view lines, RecordField (&fields)[Count])
		{
			while (!lines.empty())
			{
				// Every line ends in LF, which Load checked for the last one; a line without
				// one is refused all the same, should a caller pass other text
				size_t const lineEnd = lines.find('\n');
				if (lineEnd == std::string_view::npos)
				{
					return false;
				}

				std::string_view const line = lines.substr(0, lineEnd);
				lines.remove_prefix(lineEnd + 1);

				size_t const equals = line.find('=');
				if (equals == std::string_view::npos)
				{
					return false;
				}

				std::string_view const key = line.substr(0, equals);
				RecordField* found = nullptr;
				for (RecordField& field : fields)
				{
					if (field.key == key)
					{
						found = &field;
						break;
					}
				}

				if (found == nullptr || found->isFound)
				{
					return false;
				}

				found->value = line.substr(equals + 1);
				found->isFound = true;
			}

			return true;
		}
	}

	//// Public API

	std::string SaveJournalRecord(JournalRecord const& record)
	{
		std::string text(RECORD_HEADER);
		text.push_back('\n');
		AppendField(text, FORMAT_KEY, FORMAT_VERSION);
		AppendField(text, KIND_KEY, SpellKind(record.kind));
		AppendField(text, TARGET_KEY, record.targetPath);
		AppendField(text, LENGTH_KEY, std::to_string(record.length));
		AppendField(text, SHA256_KEY, record.sha256);

		// A creation has nothing from before to put back, so it names no backup, and Load
		// refuses a creation that does
		if (record.kind == JournalKind::Edit)
		{
			AppendField(text, BACKUP_KEY, record.backupPath);
		}

		return text;
	}

	bool LoadJournalRecord(std::string_view bytes, JournalRecord& outRecord)
	{
		// A refused record leaves nothing behind for the caller to act on by mistake
		outRecord = JournalRecord();

		// The header first, then key lines, every line ending in LF as Save writes them. A
		// last line without its ending is not text this plugin wrote, whatever it holds.
		std::string_view const header = bytes.substr(0, RECORD_HEADER.size());
		if (header != RECORD_HEADER || bytes.size() <= RECORD_HEADER.size() || bytes[RECORD_HEADER.size()] != '\n' || bytes.back() != '\n')
		{
			return false;
		}

		RecordField fields[] = {
			{ FORMAT_KEY, std::string_view(), false },
			{ KIND_KEY, std::string_view(), false },
			{ TARGET_KEY, std::string_view(), false },
			{ LENGTH_KEY, std::string_view(), false },
			{ SHA256_KEY, std::string_view(), false },
			{ BACKUP_KEY, std::string_view(), false },
		};
		if (!ReadFields(bytes.substr(RECORD_HEADER.size() + 1), fields))
		{
			return false;
		}

		RecordField const& format = fields[0];
		RecordField const& kind = fields[1];
		RecordField const& target = fields[2];
		RecordField const& length = fields[3];
		RecordField const& sha256 = fields[4];
		RecordField const& backup = fields[5];

		// No value may hold a CR or NUL: for the paths that is the rule, and for the other keys
		// their own checks below would refuse one anyway
		for (RecordField const& field : fields)
		{
			if (field.value.find_first_of(CR_AND_NUL) != std::string_view::npos)
			{
				return false;
			}
		}

		// Read into a record of its own first, so a refusal part way leaves the output empty
		JournalRecord record;
		if (!format.isFound || format.value != FORMAT_VERSION)
		{
			return false;
		}

		if (!kind.isFound || !ReadKind(kind.value, record.kind))
		{
			return false;
		}

		if (!target.isFound || target.value.empty())
		{
			return false;
		}

		if (!length.isFound || !ReadLength(length.value, record.length))
		{
			return false;
		}

		if (!sha256.isFound || !IsSha256Text(sha256.value))
		{
			return false;
		}

		// An edit needs its backup to be put back from; a creation has none to name
		bool const isEdit = record.kind == JournalKind::Edit;
		if (isEdit && (!backup.isFound || backup.value.empty()))
		{
			return false;
		}

		if (!isEdit && backup.isFound)
		{
			return false;
		}

		record.targetPath = target.value;
		record.sha256 = sha256.value;
		record.backupPath = backup.value;
		outRecord = std::move(record);
		return true;
	}

	TornWriteAction DecideTornWrite(JournalRecord const& record, TornWriteFacts const& facts)
	{
		// The order of 6.3: nothing there is nothing to repair
		if (!facts.isTargetPresent)
		{
			return TornWriteAction::TargetMissing;
		}

		// A file that cannot be read now cannot be judged, and is never overwritten blind. Its
		// record is kept rather than dropped: the backup or the queued item that repairs it is
		// still there for a start that can read it, and dropping the record would let the
		// next write in place take the torn bytes for the file's own and back them up over
		// the good .previous.
		if (!facts.wasTargetRead)
		{
			return TornWriteAction::RetryLater;
		}

		// The bytes meant for it: the write finished and only removing the record did not
		if (facts.targetLength == record.length && facts.targetSha256 == record.sha256)
		{
			return TornWriteAction::KeepTarget;
		}

		// A creation that stopped halfway holds at most the bytes meant for it. A longer file
		// is one someone put there since, such as sc4pac's copy renamed over it, and is kept.
		// The length decides rather than the bytes, as a power cut can leave zeros where written
		// bytes should be, which no comparison of bytes would take for a torn creation.
		if (record.kind == JournalKind::Create)
		{
			return facts.targetLength > record.length ? TornWriteAction::TargetReplaced : TornWriteAction::RewriteCreation;
		}

		// An edit is put back from the backup made before it, when that is still there
		return facts.isBackupPresent ? TornWriteAction::RestoreBackup : TornWriteAction::LeaveDamaged;
	}
}
