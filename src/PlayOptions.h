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

/**
 * The play settings the plugin adds to Play Options, each in place of one of the game's
 * launch options: -Intro:off, -gp and -ExceptionHandling:off.
 *
 * The stock five live in SimCity 4.cfg, where the game reads them. These three have no
 * place there, so they are saved in SC4OptionsAPI Preferences.ini beside it. A launch
 * option still counts for its own launch, over the saved choice, as -r and -f do for the
 * screen.
 */
namespace optionsapi
{
	//// Types

	/** The three choices, as Play Options shows them. */
	struct PlayChoices
	{
		bool shouldSkipIntro;
		bool shouldPauseWhenUnfocused;
		bool shouldUseSystemCrashHandler;
	};

	//// Constants

	// The choices before any are saved: the intro videos skipped, the game running on when
	// it loses focus, as it always has, and crashes left to Windows instead of the game's own
	// handler. That one writes a report and a minidump of its own and closes the game
	// without a word, while Windows logs a crash with the DLL it happened in, which says
	// more with a Plugins folder full of mods.
	constexpr PlayChoices DEFAULT_PLAY_CHOICES = { true, false, true };

	//// Public API

	/**
	 * Reads the saved choices and applies them to this start, leaving any the launch
	 * options decide. Must run in OnStart, after ReloadPreferences: the intro is read from
	 * the command line later on, and the pause from the preferences. Calling it again
	 * does nothing.
	 */
	void InstallPlayOptions(void);

	/** The saved choices, or the defaults before InstallPlayOptions read them. */
	PlayChoices GetPlayChoices(void);

	/**
	 * Saves the choices. Returns false when the game's folder is unknown or the file could
	 * not be written, leaving the previous ones saved.
	 */
	bool SavePlayChoices(PlayChoices const& choices);

	/**
	 * Applies the choices that can change while the game runs, the pause and which crash
	 * handler takes a crash, unless this launch's options decide them. The intro waits for
	 * the next start.
	 */
	void ApplyPlayChoices(PlayChoices const& choices);
}
