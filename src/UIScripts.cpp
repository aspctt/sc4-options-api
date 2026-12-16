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

#include "UIScripts.h"
#include "GamePatch.h"
#include "Logger.h"
#include "SC4Version.h"

#include <cGZPersistResourceKey.h>
#include <cIGZFrameWork.h>
#include <cIGZUIScriptService.h>
#include <cIGZWin.h>
#include <cRZAutoRefCount.h>
#include <cRZBaseString.h>
#include <cRZCOMDllDirector.h>

#include <stddef.h>

namespace optionsapi
{
	//// Constants

	namespace
	{
		// The version the addresses below were found in
		constexpr uint16_t SUPPORTED_GAME_VERSION = 641;

		// The UI script service, as GetSystemService takes it
		constexpr uint32_t UI_SCRIPT_SERVICE_ID = 0x5A356E15;
		constexpr uint32_t UI_SCRIPT_SERVICE_INTERFACE = 0xFA3562FA;

		// ExecuteScriptResource, slot 7 of the service's virtual table (0xAD5158)
		constexpr uintptr_t EXECUTE_SCRIPT_RESOURCE_SLOT = 0x00AD5158 + 7 * sizeof(uint32_t);
		constexpr uintptr_t GAME_EXECUTE_SCRIPT_RESOURCE = 0x0094BA80;

		// Where the game keeps its UI scripts
		constexpr uint32_t UI_SCRIPT_TYPE = 0x00000000;
		constexpr uint32_t UI_SCRIPT_GROUP = 0x96A006B0;

		// Room for every window the plugin will have, with some to spare
		constexpr size_t MAXIMUM_SCRIPTS = 8;
	}

	//// Types

	namespace
	{
		// The game's ExecuteScriptResource, a member function: the service in ecx, the key on
		// the stack. __fastcall puts its first two parameters in ecx and edx and pops the
		// rest the same way, so it can call the game's function with an unused edx.
		using ExecuteScriptResourceFunction = cIGZScriptableControlSet* (__fastcall*)(cIGZUIScriptService* service, void* edx, cGZPersistResourceKey const& key);
	}

	//// State

	namespace
	{
		// The service calls the replacement with no way to pass the plugin anything, so the
		// scripts it serves live here, once per process like the service itself.

		UIScript const* scripts[MAXIMUM_SCRIPTS] = {};
		size_t scriptCount = 0;

		GamePatch executeScriptResourcePatch;
		bool isInstalled = false;
	}

	//// Private Functions

	namespace
	{
		/** The plugin's script for a resource key, or null when the key is the game's. */
		UIScript const* FindScript(cGZPersistResourceKey const& key)
		{
			if (key.type != UI_SCRIPT_TYPE || key.group != UI_SCRIPT_GROUP)
			{
				return nullptr;
			}

			for (size_t index = 0; index < scriptCount; ++index)
			{
				if (scripts[index]->instance == key.instance)
				{
					return scripts[index];
				}
			}

			return nullptr;
		}

		/**
		 * Stands in for ExecuteScriptResource (0x94BA80), which CreateWindowFromScript
		 * (0x94B210) calls to run the script it builds a window from. The plugin's keys run
		 * from their text through ExecuteScriptString, every other key goes to the game.
		 */
		cIGZScriptableControlSet* __fastcall OnExecuteScriptResource(cIGZUIScriptService* service, void* /* edx */, cGZPersistResourceKey const& key)
		{
			UIScript const* const script = FindScript(key);
			if (script != nullptr)
			{
				return service->ExecuteScriptString(cRZBaseString(script->text));
			}

			// The game's function, at its address in this process. A function's address fits
			// a pointer in this 32-bit process, so it converts to the function type exactly.
			auto const gameFunction = reinterpret_cast<ExecuteScriptResourceFunction>(ResolveGameAddress(GAME_EXECUTE_SCRIPT_RESOURCE));
			return gameFunction(service, nullptr, key);
		}
	}

	namespace
	{
		/**
		 * Builds a script's window tree through the game's script service, which sets the
		 * parent itself when one is given, and finds the root by its ID. Null when the
		 * service is missing or the script did not build.
		 */
		cIGZWin* BuildWindow(uint32_t instance, uint32_t rootId, cIGZWin* parent)
		{
			if (!isInstalled)
			{
				return nullptr;
			}

			cRZAutoRefCount<cIGZUIScriptService> service;
			if (!RZGetFrameWork()->GetSystemService(UI_SCRIPT_SERVICE_ID, UI_SCRIPT_SERVICE_INTERFACE, service.AsPPVoid()))
			{
				LogWarn("The game has no UI script service, so window 0x%08X was not built.", rootId);
				return nullptr;
			}

			cIGZWin* const window = service->CreateWindowFromScript(cGZPersistResourceKey(UI_SCRIPT_TYPE, UI_SCRIPT_GROUP, instance), parent, rootId);
			if (window == nullptr)
			{
				LogWarn("UI script 0x%08X did not build a window 0x%08X.", instance, rootId);
			}

			return window;
		}
	}

	//// Public API

	bool InstallUIScripts(void)
	{
		if (isInstalled)
		{
			return true;
		}

		uint16_t const gameVersion = GetGameVersion();
		if (gameVersion != SUPPORTED_GAME_VERSION)
		{
			LogWarn("UI scripts left to the game: its script service is only known in version %u, not %u.", SUPPORTED_GAME_VERSION, gameVersion);
			return false;
		}

		executeScriptResourcePatch = GamePatch::Pointer(EXECUTE_SCRIPT_RESOURCE_SLOT, GAME_EXECUTE_SCRIPT_RESOURCE, &OnExecuteScriptResource);
		if (!executeScriptResourcePatch.IsOriginal())
		{
			LogWarn("UI scripts left to the game: something else already changed its script service at 0x%08lX.", executeScriptResourcePatch.GameAddress());
			return false;
		}

		if (!executeScriptResourcePatch.Write())
		{
			LogWarn("UI scripts left to the game: its script service at 0x%08lX could not be written.", executeScriptResourcePatch.GameAddress());
			return false;
		}

		isInstalled = true;
		return true;
	}

	bool AddUIScript(UIScript const& script)
	{
		if (scriptCount >= MAXIMUM_SCRIPTS)
		{
			LogWarn("No room for UI script 0x%08X: the plugin serves %u at most.", script.instance, static_cast<unsigned>(MAXIMUM_SCRIPTS));
			return false;
		}

		scripts[scriptCount] = &script;
		++scriptCount;
		return true;
	}

	cIGZWin* CreateWindowFromUIScript(uint32_t instance, uint32_t rootId)
	{
		// No parent, which is what the game's own dialogs pass (0x791490)
		return BuildWindow(instance, rootId, nullptr);
	}

	cIGZWin* CreateChildWindowFromUIScript(uint32_t instance, uint32_t rootId, cIGZWin* parent)
	{
		if (parent == nullptr)
		{
			LogWarn("Window 0x%08X has no parent to be built in.", rootId);
			return nullptr;
		}

		return BuildWindow(instance, rootId, parent);
	}
}
