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

#include "GameDialogs.h"
#include "GamePatch.h"
#include "Logger.h"

#include <cIGZCOM.h>
#include <cIGZFrameWork.h>
#include <cIGZMessage2Standard.h>
#include <cIGZMessageServer2.h>
#include <cRZAutoRefCount.h>
#include <cRZCOMDllDirector.h>

#include <stdint.h>

namespace optionsapi
{
	//// Types

	namespace
	{
		// The game's pause helper (0x5F91C0), a plain cdecl function: whether to pause or
		// resume, then which of four services to cover
		using PauseForDialogFunction = void (__cdecl*)(bool isPausing, bool first, bool second, bool third, bool fourth);
	}

	//// Constants

	namespace
	{
		// The game's helper that pauses and resumes services around a modal dialog
		// (0x5F91C0). The stock windows pass 0, 0, 1, 1 for the services they cover
		// (0x7913B1, 0x76AB56), which pauses services 0x46956659 and 0x66.
		constexpr uintptr_t GAME_PAUSE_FOR_DIALOG = 0x005F91C0;

		// The game's message server, as GetSystemService takes it (0x4496A5)
		constexpr uint32_t MESSAGE_SERVER_SERVICE_ID = 0x04FA845B;
		constexpr uint32_t MESSAGE_SERVER_INTERFACE = 0x652294C7;

		// What the stock options windows post once they saved the preferences (0x792CE8,
		// 0x76B320), and the Audio Options window once it applied its own. Its listeners
		// refresh what the preferences change, the clouds among them (0x7B0B6D), and the app
		// applies them again (0x451ED0).
		constexpr uint32_t PREFERENCES_CHANGED_MESSAGE = 0x231BBF91;
	}

	//// Public API

	void PauseForDialog(bool isPausing)
	{
		// The game's function, at its address in this process. A function's address fits
		// a pointer in this 32-bit process, so it converts to the function type exactly.
		auto const gameFunction = reinterpret_cast<PauseForDialogFunction>(ResolveGameAddress(GAME_PAUSE_FOR_DIALOG));
		gameFunction(isPausing, false, false, true, true);
	}

	void PostPreferencesChanged(void)
	{
		cRZAutoRefCount<cIGZMessageServer2> messageServer;
		if (!RZGetFrameWork()->GetSystemService(MESSAGE_SERVER_SERVICE_ID, MESSAGE_SERVER_INTERFACE, messageServer.AsPPVoid()))
		{
			LogWarn("The game has no message server, so it was not told the preferences changed.");
			return;
		}

		// The game's own message class, which the stock windows build directly (0x9134D6)
		cRZAutoRefCount<cIGZMessage2Standard> message;
		if (!GZCOM()->GetClassObject(GZCLSID_cRZMessage2Standard, GZIID_cIGZMessage2Standard, message.AsPPVoid()))
		{
			LogWarn("The game could not make a message, so it was not told the preferences changed.");
			return;
		}

		message->SetType(PREFERENCES_CHANGED_MESSAGE);
		messageServer->MessagePost(message, false);
	}
}
