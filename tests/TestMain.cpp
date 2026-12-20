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

#include "TestHarness.h"

#include <windows.h>

#if defined(_MSC_VER)
#include <crtdbg.h>
#endif

#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>

#include <exception>
#include <filesystem>
#include <initializer_list>
#include <string>
#include <string_view>
#include <system_error>

//// Constants

namespace
{
	// What the program prints when its arguments are wrong
	constexpr std::string_view USAGE = "Usage: SC4OptionsAPITests [--corpus <folder of *.ini files>]\n";

	// The exit codes: every check passed, a check failed or the run stopped part way, the
	// arguments were wrong
	constexpr int EXIT_PASSED = 0;
	constexpr int EXIT_FAILED = 1;
	constexpr int EXIT_USAGE = 2;
}

//// State

namespace
{
	// The run in progress, for the stop handlers below. The runtime calls them as plain
	// functions with nothing of ours passed in, so the run has to be reachable from here.
	// Set in main before the first test, and cleared before main returns, since the run
	// ends with main while a handler could still be called as static objects are destroyed.
	optionsapi::TestRun const* runningTests = nullptr;
}

//// Private Functions

namespace
{
	/** Writes text to stdout as it is. */
	void Print(std::string_view text)
	{
		fwrite(text.data(), 1, text.size(), stdout);
	}

	/**
	 * Prints a line naming what a part of the run counted, such as
	 * "IniDocument: 412 checks, 0 failed".
	 */
	void PrintCounts(std::string_view name, size_t checks, size_t failures)
	{
		std::string line(name);
		line.append(": ");
		line.append(std::to_string(checks));
		line.append(" checks, ");
		line.append(std::to_string(failures));
		line.append(" failed\n");
		Print(line);
	}

	/**
	 * Names the part of the run about to start. A crash the handlers below cannot see, such
	 * as an access violation, ends the program without a word, and this line is then the
	 * last one printed, naming where it stopped.
	 */
	void PrintStart(std::string_view name)
	{
		std::string line = "Running ";
		line.append(name);
		line.append(" tests\n");
		Print(line);
	}

	/** Runs one module's tests and prints what they counted. */
	void RunModule(optionsapi::TestRun& run, std::string_view name, void (*runTests)(optionsapi::TestRun& run))
	{
		PrintStart(name);
		size_t const checksBefore = run.CountChecks();
		size_t const failuresBefore = run.CountFailures();
		runTests(run);
		PrintCounts(name, run.CountChecks() - checksBefore, run.CountFailures() - failuresBefore);
	}

	/** Reads the arguments: none, or --corpus and a folder. False when they are anything else. */
	bool ReadArguments(int argumentCount, char** arguments, std::filesystem::path& outCorpusFolder)
	{
		int index = 1;
		while (index < argumentCount)
		{
			bool const isCorpus = std::string_view(arguments[index]) == "--corpus" && index + 1 < argumentCount;
			if (!isCorpus)
			{
				return false;
			}

			outCorpusFolder = arguments[index + 1];
			index += 2;
		}

		return true;
	}

	/**
	 * Ends the program as failed, naming the case that was running and why it could not go
	 * on. _Exit rather than exit, as the program is in a state where running destructors
	 * and atexit handlers could fail again; stdout is unbuffered, so nothing printed is lost.
	 */
	[[noreturn]] void StopRun(std::string_view reason)
	{
		std::string line = "SC4OptionsAPITests: stopped in ";
		line.append(runningTests != nullptr ? runningTests->GetCaseName() : "(before the tests began)");
		line.append(": ");
		line.append(reason);
		line.append(": FAILED\n");
		Print(line);
		_Exit(EXIT_FAILED);
	}

	/**
	 * std::terminate's handler, which runs above all when an exception escapes a test. The
	 * default one calls abort(), which in a Debug build opens a message box and waits.
	 */
	[[noreturn]] void OnTerminate(void)
	{
		std::exception_ptr const exception = std::current_exception();
		if (!exception)
		{
			StopRun("std::terminate was called");
		}

		// Thrown again only to read what() from it, the one way to look inside an
		// exception_ptr
		try
		{
			std::rethrow_exception(exception);
		}
		catch (std::exception const& error)
		{
			StopRun(std::string("an exception escaped: ") + error.what());
		}
		catch (...)
		{
			StopRun("an exception that is not a std::exception escaped");
		}
	}

	/**
	 * SIGABRT's handler: abort() was called, by a failed assert() or by the code under test.
	 * It runs on the thread that called abort(), as Windows raises the signal there and then,
	 * so printing from it is safe in practice even though C++ does not promise so.
	 */
	[[noreturn]] void __cdecl OnAbort(int)
	{
		StopRun("abort() was called");
	}

#if defined(_MSC_VER)
	/**
	 * The CRT's invalid parameter handler, called when a C runtime function is handed an
	 * argument it refuses, such as fclose(nullptr), once the Debug runtime has printed its
	 * report. The default one ends the process through Windows Error Reporting. The standard
	 * library's own Debug checks (an index out of range) do not come here: they end the
	 * process with __fastfail, which nothing inside it can catch, so their report on stderr
	 * and the "Running" line of the module are what show where it stopped.
	 */
	[[noreturn]] void __cdecl OnInvalidParameter(wchar_t const*, wchar_t const*, wchar_t const*, unsigned int, uintptr_t)
	{
		StopRun("a C runtime function was handed an invalid argument");
	}
#endif

	/**
	 * Makes every way the program can fail end it with text and an exit code, never with a
	 * window waiting for a click. A Debug build reports a failed check of its standard
	 * library and an abort() in a message box by default, and a crash can open Windows' own
	 * error report. Either would hang a run nobody watches (CI, or run-tests.ps1 piped
	 * elsewhere) instead of failing it.
	 */
	void PreventDialogs(void)
	{
		// Windows' error boxes: the one a crash opens and the one for a drive without a disc
		SetErrorMode(SEM_FAILCRITICALERRORS | SEM_NOGPFAULTERRORBOX);

#if defined(_MSC_VER)
		// No message box and no fault report from abort(), whatever the report modes below
		// say: OnAbort names the case and ends the run itself, and should a handler ever be
		// missing, abort() then ends the process quietly with exit code 3
		_set_abort_behavior(0, _WRITE_ABORT_MSG | _CALL_REPORTFAULT);
		_set_invalid_parameter_handler(OnInvalidParameter);

#if defined(_DEBUG)
		// The Debug runtime's reports (warnings, errors and failed assertions, the Debug
		// standard library's checks among them) go to stderr rather than to a message box
		for (int const reportType : { _CRT_WARN, _CRT_ERROR, _CRT_ASSERT })
		{
			_CrtSetReportMode(reportType, _CRTDBG_MODE_FILE);
			_CrtSetReportFile(reportType, _CRTDBG_FILE_STDERR);
		}
#endif
#endif

		std::set_terminate(OnTerminate);
		signal(SIGABRT, OnAbort);
	}
}

//// Entry Point

int main(int argumentCount, char** arguments)
{
	// Unbuffered, so each failure and count line is written out as it is printed. When stdout
	// is a pipe or a file, as in CI, the runtime would otherwise hold the text until the end
	// of main, and a crash part way would lose every line printed before it.
	setvbuf(stdout, nullptr, _IONBF, 0);
	PreventDialogs();

	std::filesystem::path corpusFolder;
	if (!ReadArguments(argumentCount, arguments, corpusFolder))
	{
		Print(USAGE);
		return EXIT_USAGE;
	}

	// Checked before any test runs, so a mistyped folder does not pass as a corpus of none
	std::error_code error;
	if (!corpusFolder.empty() && !std::filesystem::is_directory(corpusFolder, error))
	{
		Print("No such folder: " + corpusFolder.string() + "\n");
		return EXIT_USAGE;
	}

	optionsapi::TestRun run;
	runningTests = &run;
	RunModule(run, "IniDocument", optionsapi::RunIniDocumentTests);
	RunModule(run, "SettingValues", optionsapi::RunSettingValuesTests);
	RunModule(run, "Declarations", optionsapi::RunDeclarationsTests);
	RunModule(run, "BuiltInDeclarations", optionsapi::RunBuiltInDeclarationsTests);
	RunModule(run, "PendingWrites", optionsapi::RunPendingWritesTests);
	RunModule(run, "FileHash", optionsapi::RunFileHashTests);
	RunModule(run, "WriteJournal", optionsapi::RunWriteJournalTests);
	RunModule(run, "IniFiles", optionsapi::RunIniFilesTests);
	RunModule(run, "ModSwitches", optionsapi::RunModSwitchesTests);
	RunModule(run, "QueueStore", optionsapi::RunQueueStoreTests);
	RunModule(run, "ModOptionsPage", optionsapi::RunModOptionsPageTests);
	RunModule(run, "SettingsPage", optionsapi::RunSettingsPageTests);
	RunModule(run, "SettingsSave", optionsapi::RunSettingsSaveTests);
	RunModule(run, "ModRegistry", optionsapi::RunModRegistryTests);
	RunModule(run, "PluginNames", optionsapi::RunPluginNamesTests);
	RunModule(run, "HelperParity", optionsapi::RunHelperParityTests);
	RunModule(run, "HelperSwitch", optionsapi::RunHelperSwitchTests);
	RunModule(run, "TestHarness", optionsapi::RunTestHarnessTests);

	if (!corpusFolder.empty())
	{
		PrintStart("Corpus");
		size_t const checksBefore = run.CountChecks();
		size_t const failuresBefore = run.CountFailures();
		optionsapi::RunCorpusTests(run, corpusFolder);
		PrintCounts("Corpus", run.CountChecks() - checksBefore, run.CountFailures() - failuresBefore);
	}

	std::string summary = "SC4OptionsAPITests: ";
	summary.append(std::to_string(run.CountCases()));
	summary.append(" cases, ");
	summary.append(std::to_string(run.CountChecks()));
	summary.append(" checks, ");
	summary.append(std::to_string(run.CountFailures()));
	summary.append(run.CountFailures() == 0 ? " failed: passed\n" : " failed: FAILED\n");
	Print(summary);

	runningTests = nullptr;
	return run.CountFailures() == 0 ? EXIT_PASSED : EXIT_FAILED;
}
