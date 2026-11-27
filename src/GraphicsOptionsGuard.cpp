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

#include "GraphicsOptionsGuard.h"
#include "GamePatch.h"
#include "Logger.h"
#include "SC4Version.h"

#include <cIGZCOM.h>
#include <cIGZCOMDirector.h>
#include <cIGZCOMLibrary.h>
#include <cIGZFrameWork.h>
#include <cIGZFrameWorkHooks.h>
#include <cRZAutoRefCount.h>
#include <cRZBaseString.h>

#include <windows.h>

#include <algorithm>
#include <stdint.h>
#include <stdio.h>
#include <vector>
#include <wchar.h>

namespace optionsapi
{
	//// Types

	namespace
	{
		// cGZCOM's AddLibrary (0x87C081): a __thiscall member taking the library's path and
		// returning whether it is loaded, taking the path off the stack (ret 4). A __fastcall
		// function with an unused second register receives it the same way, as in
		// DropdownLists.
		using AddLibraryFunction = bool (__fastcall*)(cIGZCOM* com, void* edx, cIGZString const& path);

		// One entry of a version resource's translation table: the language and code page
		// its strings are kept under
		struct VersionTranslation
		{
			WORD language;
			WORD codePage;
		};
	}

	//// Constants

	namespace
	{
		// The version the addresses below were found in
		constexpr uint16_t SUPPORTED_GAME_VERSION = 641;

		// The file name sc4-graphics-options' version resource gives, in every release so
		// far. It stays the same when the player renames the file.
		constexpr wchar_t const* GRAPHICS_OPTIONS_FILE_NAME = L"SC4GraphicsOptions.dll";

		// The interface the framework calls the hooks through. A director built on gzcom-dll's
		// cRZCOMDllDirector hands out the hooks it added to the framework for it, as
		// sc4-graphics-options' does.
		constexpr uint32_t FRAMEWORK_HOOKS_INTERFACE_ID = 0x03FA40BF;

		// cGZCOM's virtual table (0xAC3368) and its AddLibrary slot. The game's folder loader
		// (0x451260) loads each plugin through it (0x45191F).
		constexpr uintptr_t ADD_LIBRARY_SLOT = 0x00AC337C;
		constexpr uintptr_t GAME_ADD_LIBRARY = 0x0087C081;
	}

	//// State

	namespace
	{
		GamePatch addLibraryPatch;

		// The DLLs already checked, so each one's file is read once however often the
		// libraries are listed
		std::vector<HMODULE> checkedModules;

		bool isInstalled = false;
		bool isWatching = false;
	}

	//// Private Functions

	namespace
	{
		/** The game's function at an address in this process, as the type given. */
		template <typename Function>
		Function GameFunction(uintptr_t address)
		{
			// A function's address fits a pointer in this 32-bit process, so it converts to the
			// function type exactly
			return reinterpret_cast<Function>(ResolveGameAddress(address));
		}

		/**
		 * Whether a loaded DLL is sc4-graphics-options, by the file name in its version
		 * resource.
		 *
		 * Its director ID would say so too, but asking a director for it is not safe:
		 * gzcom-dll put GetDirectorID in slot 13 of cIGZCOMDirector only in 2026, where the
		 * game's own directors have it, and plugins built before have AddDirector there and
		 * GetDirectorID after their destructor. Calling slot 13 of SC4AutoSave's director
		 * closed the game while it loaded (2026-11-27). The version resource is the DLL's
		 * own, read through Windows.
		 */
		bool IsGraphicsOptionsModule(HMODULE module)
		{
			// Find its file, through the wide functions, since the folder can be anywhere the
			// player keeps plugins, under any name
			wchar_t path[MAX_PATH] = {};
			DWORD const pathLength = GetModuleFileNameW(module, path, MAX_PATH);
			if (pathLength == 0 || pathLength >= MAX_PATH)
			{
				return false;
			}

			// Read its version resource, as Windows documents it
			DWORD unused = 0;
			DWORD const size = GetFileVersionInfoSizeW(path, &unused);
			if (size == 0)
			{
				return false;
			}

			std::vector<uint8_t> versionData(size);
			if (!GetFileVersionInfoW(path, 0, size, versionData.data()))
			{
				return false;
			}

			// The strings are kept under each language and code page the translation table
			// lists. VerQueryValueW hands out a pointer into the data as a void pointer, which
			// points at that table here.
			VersionTranslation* translations = nullptr;
			UINT translationsSize = 0;
			if (!VerQueryValueW(versionData.data(), L"\\VarFileInfo\\Translation", reinterpret_cast<LPVOID*>(&translations), &translationsSize) || translations == nullptr)
			{
				return false;
			}

			size_t const translationCount = translationsSize / sizeof(VersionTranslation);
			for (size_t index = 0; index < translationCount; ++index)
			{
				// The key takes each as four hexadecimal digits, language first
				wchar_t key[64] = {};
				swprintf(key, sizeof(key) / sizeof(key[0]), L"\\StringFileInfo\\%04x%04x\\OriginalFilename", translations[index].language, translations[index].codePage);

				// Here the pointer is to the value's characters
				wchar_t* fileName = nullptr;
				UINT fileNameLength = 0;
				if (VerQueryValueW(versionData.data(), key, reinterpret_cast<LPVOID*>(&fileName), &fileNameLength) && fileName != nullptr && _wcsicmp(fileName, GRAPHICS_OPTIONS_FILE_NAME) == 0)
				{
					return true;
				}
			}

			return false;
		}

		/** Takes one sc4-graphics-options' hook out of the framework. */
		void LeaveOutLibrary(cIGZCOM& com, cIGZCOMLibrary& library, char const* loadOrder)
		{
			// The path tells the player which copy it was, when there is one in each Plugins
			// folder
			cRZBaseString path;
			library.GetPath(path);

			// QueryInterface is slot 0 in every director, whichever gzcom-dll built it
			cIGZCOMDirector* const director = library.GetDirector();
			cRZAutoRefCount<cIGZFrameWorkHooks> hooks;
			if (director == nullptr || !director->QueryInterface(FRAMEWORK_HOOKS_INTERFACE_ID, hooks.AsPPVoid()))
			{
				LogWarn("sc4-graphics-options, loaded %s from %s, could not be left out, so its settings may still change the screen and the renderer.", loadOrder, path.ToChar());
				return;
			}

			// The framework refuses only while it copies its list to run the hooks (0x87A178),
			// and no plugin starts while it does
			cIGZFrameWork* const framework = com.FrameWork();
			if (framework == nullptr || !framework->RemoveHook(hooks))
			{
				LogWarn("sc4-graphics-options, loaded %s from %s, could not be taken out of the game's start, so its settings may still change the screen and the renderer.", loadOrder, path.ToChar());
				return;
			}

			LogInfo("sc4-graphics-options, loaded %s from %s, is left out, so none of its settings take effect. The Graphic Options window holds the same settings.", loadOrder, path.ToChar());
		}

		/** Takes the hook of every sc4-graphics-options the game has loaded out of the framework. */
		void LeaveOutGraphicsOptions(cIGZCOM& com, char const* loadOrder)
		{
			// Ask how many libraries there are, with no array to fill
			//
			// This is the game's array version (0x87B6C4) at slot 0x34, where its own folder
			// loader calls it (0x4513DE), because MSVC orders the two EnumerateLibraries
			// overloads in reverse in the table; GCC would call the other one, which with no
			// function to call returns at once and leaves the count at 0.
			cIGZCOMLibrary** const noLibraries = nullptr;
			uint32_t count = 0;
			com.EnumerateLibraries(noLibraries, count);
			if (count == 0)
			{
				return;
			}

			// Then fill one entry per library. Each comes with a reference added, which goes
			// once the library is checked.
			std::vector<cIGZCOMLibrary*> libraries(count, nullptr);
			com.EnumerateLibraries(libraries.data(), count);

			for (uint32_t index = 0; index < count; ++index)
			{
				cIGZCOMLibrary* const library = libraries[index];

				// The game keeps the module LoadLibrary returned (0x87BA7E) and hands it out as
				// a number, so it converts back exactly. A file that did not load has none.
				HMODULE const module = reinterpret_cast<HMODULE>(library->GetHandle());
				bool const isChecked = std::find(checkedModules.begin(), checkedModules.end(), module) != checkedModules.end();
				if (module != nullptr && !isChecked)
				{
					checkedModules.push_back(module);
					if (IsGraphicsOptionsModule(module))
					{
						LeaveOutLibrary(com, *library, loadOrder);
					}
				}

				library->Release();
			}
		}

		/** Loads a plugin as the game does, then leaves it out if it is sc4-graphics-options. */
		bool __fastcall OnAddLibrary(cIGZCOM* com, void* edx, cIGZString const& path)
		{
			// The game has started the plugin, and so the plugin has added its hook, by the
			// time this returns true. It returns false for a file it could not load.
			bool const isLoaded = GameFunction<AddLibraryFunction>(GAME_ADD_LIBRARY)(com, edx, path);
			if (isLoaded && isWatching)
			{
				LeaveOutGraphicsOptions(*com, "after this plugin");
			}

			return isLoaded;
		}
	}

	//// Public API

	void InstallGraphicsOptionsGuard(cIGZCOM& com)
	{
		if (isInstalled)
		{
			return;
		}

		isInstalled = true;

		// The plugins loaded before this one have started, and added their hooks, already.
		// This needs nothing but the game's COM, so it works in any version.
		LeaveOutGraphicsOptions(com, "before this plugin");

		// Watch the plugins still to load
		uint16_t const gameVersion = GetGameVersion();
		if (gameVersion != SUPPORTED_GAME_VERSION)
		{
			LogWarn("sc4-graphics-options is only left out when it loads before this plugin: the game's plugin loading is only known in version %u, not %u.", SUPPORTED_GAME_VERSION, gameVersion);
			return;
		}

		addLibraryPatch = GamePatch::Pointer(ADD_LIBRARY_SLOT, GAME_ADD_LIBRARY, &OnAddLibrary);
		if (!addLibraryPatch.IsOriginal())
		{
			LogWarn("sc4-graphics-options is only left out when it loads before this plugin: something else already changed the game's plugin loading at 0x%08lX.", addLibraryPatch.GameAddress());
			return;
		}

		if (!addLibraryPatch.Write())
		{
			LogWarn("sc4-graphics-options is only left out when it loads before this plugin: the game's plugin loading could not be changed at 0x%08lX.", addLibraryPatch.GameAddress());
			return;
		}

		isWatching = true;
	}

	void FinishGraphicsOptionsGuard(void)
	{
		if (!isWatching)
		{
			return;
		}

		// No plugin loads after this, so nothing more is watched
		isWatching = false;
		checkedModules.clear();

		if (!addLibraryPatch.Restore())
		{
			LogDebug("Something else hooked the game's plugin loading since, so the plugin's hook stays in front of it and passes every plugin on.");
		}
	}
}
