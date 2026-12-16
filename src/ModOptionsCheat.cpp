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

#include "ModOptionsCheat.h"
#include "Logger.h"
#include "ModOptionsWindow.h"
#include "SC4Version.h"

#include <cIGZApp.h>
#include <cIGZCheatCodeManager.h>
#include <cIGZFrameWork.h>
#include <cIGZMessage2.h>
#include <cIGZMessage2Standard.h>
#include <cIGZMessageTarget2.h>
#include <cISC4App.h>
#include <cRZAutoRefCount.h>
#include <cRZBaseString.h>
#include <cRZCOMDllDirector.h>

#include <stdint.h>

namespace optionsapi
{
	//// Types

	namespace
	{
		// The interface a message target answers to, which the target below needs before the
		// constants
		constexpr uint32_t GZIID_MESSAGE_TARGET2 = 0x452294AA;

		/**
		 * Hears the cheat box send the ModOptions cheat.
		 *
		 * There is one, for the whole process, so its reference count only says how many
		 * holders it has and never frees it: the cheat manager holds a reference until the
		 * cheat is taken back.
		 */
		class cCheatTarget final : public cIGZMessageTarget2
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

			/** Opens the Mod Options window for the cheat. Defined with the constants it reads. */
			bool DoMessage(cIGZMessage2* message) override;

		private:
			uint32_t referenceCount = 0;
		};
	}

	//// Constants

	namespace
	{
		// The version the cheat manager was read in
		constexpr uint16_t SUPPORTED_GAME_VERSION = 641;

		// What the cheat box sends for a registered cheat, with the cheat's ID as its first
		// value (0x920ECE)
		constexpr uint32_t CHEAT_ISSUED_MESSAGE = 0x230E27AC;

		// The cheat's ID, drawn at random, since the cheat manager does not check IDs for
		// clashes, and its name, which the cheat box matches without case
		constexpr uint32_t MOD_OPTIONS_CHEAT_ID = 0x2D6B8E15;
		constexpr char const* MOD_OPTIONS_CHEAT_NAME = "ModOptions";
	}

	//// State

	namespace
	{
		// The cheat manager holds the target with no way to pass the plugin anything, so it
		// lives here, once per process
		cCheatTarget cheatTarget;

		bool isInstalled = false;
		bool isListening = false;
		bool isRegistered = false;
	}

	//// Private Functions

	namespace
	{
		/** The game's cheat manager, or null before the app is up. */
		cIGZCheatCodeManager* FindCheatManager(void)
		{
			cIGZApp* const gzApplication = RZGetFrameWork()->Application();
			cRZAutoRefCount<cISC4App> sc4Application;
			if (gzApplication == nullptr || !gzApplication->QueryInterface(GZIID_cISC4App, sc4Application.AsPPVoid()))
			{
				return nullptr;
			}

			return sc4Application->GetCheatCodeManager();
		}

		bool cCheatTarget::DoMessage(cIGZMessage2* message)
		{
			if (message == nullptr || message->GetType() != CHEAT_ISSUED_MESSAGE)
			{
				return true;
			}

			// The cheat manager makes every message of this type as a cIGZMessage2Standard
			// (0x920ECE), so the downcast holds. The ID it carries is a 32-bit value kept in a
			// pointer-sized field.
			cIGZMessage2Standard const* const standard = static_cast<cIGZMessage2Standard const*>(message);
			if (static_cast<uint32_t>(standard->GetData1()) != MOD_OPTIONS_CHEAT_ID)
			{
				return true;
			}

			// Sent from inside the cheat box's own handling, before the box closes, so the
			// window runs modal on top of it, as the Credits run on top of Play Options
			LogInfo("The ModOptions cheat opens Mod Options.");
			OpenModOptionsWindow();
			return true;
		}
	}

	//// Public API

	void InstallModOptionsCheat(void)
	{
		if (isInstalled)
		{
			return;
		}

		isInstalled = true;
		if (GetGameVersion() != SUPPORTED_GAME_VERSION)
		{
			return;
		}

		cIGZCheatCodeManager* const cheats = FindCheatManager();
		if (cheats == nullptr)
		{
			LogWarn("The game's cheat manager is not up, so there is no ModOptions cheat.");
			return;
		}

		// Heard by the cheat's own ID only: 0 would deliver every cheat typed (0x9212A6)
		isListening = cheats->AddNotification2(&cheatTarget, MOD_OPTIONS_CHEAT_ID);
		if (!isListening)
		{
			LogWarn("The game's cheat manager did not take the ModOptions cheat's listener.");
			return;
		}

		// The manager refuses a name another plugin registered first
		isRegistered = cheats->RegisterCheatCode(MOD_OPTIONS_CHEAT_ID, cRZBaseString(MOD_OPTIONS_CHEAT_NAME));
		if (!isRegistered)
		{
			LogWarn("Another plugin has the %s cheat, so SC4 Options API's is not registered.", MOD_OPTIONS_CHEAT_NAME);
		}
	}

	void UninstallModOptionsCheat(void)
	{
		cIGZCheatCodeManager* const cheats = (isListening || isRegistered) ? FindCheatManager() : nullptr;
		if (cheats != nullptr)
		{
			if (isRegistered)
			{
				cheats->UnregisterCheatCode(MOD_OPTIONS_CHEAT_ID);
			}

			if (isListening)
			{
				cheats->RemoveNotification2(&cheatTarget, MOD_OPTIONS_CHEAT_ID);
			}
		}

		isListening = false;
		isRegistered = false;
	}
}
