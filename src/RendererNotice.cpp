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

#include "RendererNotice.h"
#include "GamePatch.h"
#include "Logger.h"
#include "PreferencesFile.h"
#include "RendererChoice.h"
#include "SC4Version.h"

#include <cIGZFrameWork.h>
#include <cIGZMessage2.h>
#include <cIGZMessageServer2.h>
#include <cIGZMessageTarget2.h>
#include <cIGZString.h>
#include <cRZAutoRefCount.h>
#include <cRZBaseString.h>
#include <cRZCOMDllDirector.h>

#include <windows.h>

#include <stdint.h>
#include <string.h>

namespace optionsapi
{
	//// Types

	namespace
	{
		// The interface a message target answers to, which the target below needs before
		// the constants
		constexpr uint32_t GZIID_MESSAGE_TARGET2 = 0x452294AA;

		// The game's notification dialog: the caption, then the text, both as strings
		using GameDialogFunction = bool (__cdecl*)(cIGZString const& caption, cIGZString const& message);

		/**
		 * Hears the region view open and shows the notice then.
		 *
		 * There is one, for the whole process, so its reference count only says how many
		 * holders it has and never frees it.
		 */
		class cRendererNoticeTarget final : public cIGZMessageTarget2
		{
		public:
			bool QueryInterface(uint32_t interfaceId, void** object) override
			{
				if (interfaceId != GZIID_MESSAGE_TARGET2 && interfaceId != GZIID_cIGZUnknown)
				{
					*object = nullptr;
					return false;
				}

				*object = static_cast<cIGZMessageTarget2*>(this);
				AddRef();
				return true;
			}

			uint32_t AddRef(void) override
			{
				return ++referenceCount;
			}

			uint32_t Release(void) override
			{
				if (referenceCount > 0)
				{
					--referenceCount;
				}

				return referenceCount;
			}

			/** Shows the notice the first time a region opens. Defined with the private functions it calls. */
			bool DoMessage(cIGZMessage2* message) override;

		private:
			uint32_t referenceCount = 0;
		};
	}

	//// Constants

	namespace
	{
		// The version the dialog's address was found in
		constexpr uint16_t SUPPORTED_GAME_VERSION = 641;

		// The game's message server, as GetSystemService takes it (0x4496A5)
		constexpr uint32_t MESSAGE_SERVER_SERVICE_ID = 0x04FA845B;
		constexpr uint32_t MESSAGE_SERVER_INTERFACE = 0x652294C7;

		// What the game sends once a region has opened, for every region it opens. scvk
		// waits for it with its own dialog, so both show where a player can read them.
		constexpr uint32_t REGION_OPENED_MESSAGE = 0xCBB5BB45;

		// The game's notification dialog, the one sc4-dll-utilities and scvk call. It works
		// in every window mode, where a Windows message box can sit behind an exclusive
		// fullscreen game. It starts with SUB ESP,0x28 and a call, which is checked before it
		// is called.
		constexpr uintptr_t GAME_DIALOG = 0x0078DD80;
		constexpr uint8_t GAME_DIALOG_START[] = { 0x83, 0xEC, 0x28, 0xE8, 0x08, 0xB3, 0xE6, 0xFF };

		constexpr char const* NOTICE_CAPTION = "SC4 Options API";
		constexpr char const* NOTICE_TEXT = "No modern renderer was found, SimCity 4 is drawing through the legacy DirectX 7 driver. Installing one is recommended: try scvk, on the STEX or through sc4pac.";

		// The key that remembers the notice was shown, in the plugin's Graphics section
		constexpr char const* NOTICE_SHOWN_KEY = "ModernRendererNoticeShown";
		constexpr char const* NOTICE_SHOWN_VALUE = "true";

		// Room for the key's value. A longer one is cut short and reads as not shown.
		constexpr size_t NOTICE_SHOWN_TEXT_CAPACITY = 8;
	}

	//// State

	namespace
	{
		// The message server holds the target with no way to pass the plugin anything, so
		// it lives here, once per process like the notice
		cRendererNoticeTarget noticeTarget;

		bool isInstalled = false;
		bool isListening = false;
		bool wasShown = false;
	}

	//// Private Functions

	namespace
	{
		/** Whether SC4OptionsAPI Preferences.ini says the notice was shown before. */
		bool WasNoticeShownBefore(void)
		{
			char path[MAX_PATH];
			if (!PreferencesFilePath(path, sizeof(path)))
			{
				return false;
			}

			char text[NOTICE_SHOWN_TEXT_CAPACITY];
			GetPrivateProfileStringA(PREFERENCES_GRAPHICS_SECTION, NOTICE_SHOWN_KEY, "", text, static_cast<DWORD>(sizeof(text)), path);
			return _stricmp(text, NOTICE_SHOWN_VALUE) == 0;
		}

		/** Remembers that the notice was shown. Returns false when it could not be written. */
		bool SaveNoticeShown(void)
		{
			char path[MAX_PATH];
			if (!PreferencesFilePath(path, sizeof(path)))
			{
				return false;
			}

			return WritePrivateProfileStringA(PREFERENCES_GRAPHICS_SECTION, NOTICE_SHOWN_KEY, NOTICE_SHOWN_VALUE, path) != FALSE;
		}

		/** Shows the notice in the game's own dialog, where it is the code expected. */
		void ShowNotice(void)
		{
			uint8_t const* const dialogStart = ResolveGameAddress(GAME_DIALOG);
			if (memcmp(dialogStart, GAME_DIALOG_START, sizeof(GAME_DIALOG_START)) != 0)
			{
				LogWarn("The game's dialog is not the code expected at 0x%08X, so the notice about renderers was not shown.", static_cast<unsigned>(GAME_DIALOG));
				return;
			}

			// The address is code, which has to become a function pointer to be called
			GameDialogFunction const showDialog = reinterpret_cast<GameDialogFunction>(dialogStart);
			showDialog(cRZBaseString(NOTICE_CAPTION), cRZBaseString(NOTICE_TEXT));
		}

		/** Finds the game's message server. False before it is up. */
		bool FindMessageServer(cRZAutoRefCount<cIGZMessageServer2>& outServer)
		{
			return RZGetFrameWork()->GetSystemService(MESSAGE_SERVER_SERVICE_ID, MESSAGE_SERVER_INTERFACE, outServer.AsPPVoid());
		}

		bool cRendererNoticeTarget::DoMessage(cIGZMessage2* message)
		{
			// The game sends it for every region it opens, and once is enough
			if (wasShown || message == nullptr || message->GetType() != REGION_OPENED_MESSAGE)
			{
				return true;
			}

			// Remembered before it shows, so a game that closes while the dialog is up does
			// not show it again
			wasShown = true;
			if (!SaveNoticeShown())
			{
				LogWarn("SC4OptionsAPI Preferences.ini could not be written, so the notice about renderers may show again.");
			}

			LogInfo("No modern renderer is installed, so the one-time notice recommending scvk is shown.");
			ShowNotice();
			return true;
		}
	}

	//// Public API

	void InstallRendererNotice(void)
	{
		if (isInstalled)
		{
			return;
		}

		isInstalled = true;
		if (GetGameVersion() != SUPPORTED_GAME_VERSION || IsModernRendererInstalled() || WasNoticeShownBefore())
		{
			return;
		}

		cRZAutoRefCount<cIGZMessageServer2> messageServer;
		if (!FindMessageServer(messageServer) || !messageServer->AddNotification(&noticeTarget, REGION_OPENED_MESSAGE))
		{
			LogWarn("The game's message server is not up, so the notice about renderers waits for the next start.");
			return;
		}

		isListening = true;
		LogInfo("No modern renderer is installed, so a notice recommending one waits for the region view.");
	}

	void UninstallRendererNotice(void)
	{
		if (!isListening)
		{
			return;
		}

		isListening = false;
		cRZAutoRefCount<cIGZMessageServer2> messageServer;
		if (FindMessageServer(messageServer))
		{
			messageServer->RemoveNotification(&noticeTarget, REGION_OPENED_MESSAGE);
		}
	}
}
