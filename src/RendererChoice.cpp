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

#include "RendererChoice.h"
#include "GamePatch.h"
#include "GraphicSystem.h"
#include "LaunchOptions.h"
#include "Logger.h"
#include "PreferencesFile.h"
#include "SC4Version.h"

#include <cIGZFrameWork.h>
#include <cRZAutoRefCount.h>
#include <cRZCOMDllDirector.h>

#include <windows.h>

#include <string.h>

namespace optionsapi
{
	//// Types

	namespace
	{
		/**
		 * The object renderers ask for the player's renderer.
		 *
		 * There is one, for the whole process, so its reference count only says how many
		 * holders it has and never frees it.
		 */
		class cOptionsAPIRenderer final : public cIOptionsAPIRenderer
		{
		public:
			bool QueryInterface(uint32_t interfaceId, void** object) override
			{
				if (interfaceId != GZIID_cIOptionsAPIRenderer && interfaceId != GZIID_cIGZUnknown)
				{
					*object = nullptr;
					return false;
				}

				*object = static_cast<cIOptionsAPIRenderer*>(this);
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

			uint32_t GetVersion(void) override
			{
				return OPTIONS_API_RENDERER_VERSION;
			}

			OptionsAPIRenderer GetRenderer(void) override
			{
				return GetRequestedRenderer();
			}

		private:
			uint32_t referenceCount = 0;
		};

		// The game's DirectX 7 driver factory, as its own director registers it: no
		// arguments, the new driver back with no reference held, or null
		using GameDriverFactory = cIGZUnknown* (__cdecl*)(void);
	}

	//// Constants

	namespace
	{
		// The version the addresses below were found in
		constexpr uint16_t SUPPORTED_GAME_VERSION = 641;

		// The game's other two slots
		constexpr uint32_t OPENGL_DRIVER_CLASS = 0xC4554841;
		constexpr uint32_t SOFTWARE_DRIVER_CLASS = 0x7ACA35C6;

		// The video preferences' driver types, as the game's screen setup reads them
		// (0x44CE40): 0 starts the Software slot and 1 the DirectX one, and any other value,
		// which -d stores for every other class, starts neither, leaving the class asked for
		// to decide
		constexpr uint8_t SOFTWARE_DRIVER_TYPE = 0;
		constexpr uint8_t DIRECTX_DRIVER_TYPE = 1;
		constexpr uint8_t OTHER_DRIVER_TYPE = 0xFF;

		// The game's DirectX 7 driver factory, which its own director registers for the
		// DirectX slot (0x466250), and its first instruction, PUSH 0x2E0 with the driver's
		// size, which is checked before it is called
		constexpr uintptr_t GAME_DIRECTX_FACTORY = 0x00886700;
		constexpr uint8_t GAME_DIRECTX_FACTORY_START[] = { 0x68, 0xE0, 0x02, 0x00, 0x00 };

		// The renderers' DLLs, by the names their releases ship them under. Windows matches
		// a loaded module's name in any case.
		constexpr char const* SCVK_MODULE_NAME = "scvk.dll";
		constexpr char const* SCD3D11_MODULE_NAME = "SCD3D11.dll";

		// The Vulkan loader, which every Vulkan driver installs into the system folder,
		// the 32-bit one into the folder this 32-bit process sees as System32
		constexpr wchar_t const* VULKAN_LOADER_NAME = L"vulkan-1.dll";

		// The key the choice is saved under, in the plugin's Graphics section
		constexpr char const* RENDERER_KEY = "Renderer";

		// Room for a renderer's name. A longer value is cut short and matches none.
		constexpr size_t RENDERER_TEXT_CAPACITY = 32;

		// The renderers the window lists, in its order, which is also the order a saved
		// name is looked up in
		constexpr OptionsAPIRenderer RENDERERS[] = {
			OptionsAPIRenderer::Vulkan,
			OptionsAPIRenderer::DirectX11,
			OptionsAPIRenderer::Software,
			OptionsAPIRenderer::LegacyHardware,
		};
	}

	//// State

	namespace
	{
		// The game asks for the object with no way to pass the plugin anything, so it lives
		// here, once per process like the choice it answers
		cOptionsAPIRenderer rendererObject;

		// Whether Legacy Hardware was saved, and whether the DirectX slot is claimed for it,
		// both decided once as the game loads the plugin
		bool isClaimDecided = false;
		bool isLegacyHardwareSaved = false;
		bool isClaimed = false;

		// The chosen renderer, resolved once the plugins are loaded and changed by a save
		bool isChoiceResolved = false;
		OptionsAPIRenderer chosenRenderer = OptionsAPIRenderer::None;

		// The renderer this start asks for, fixed the first time it is asked, so that a save
		// for the next start does not change what renderers are told about this one
		bool isStartRendererKnown = false;
		OptionsAPIRenderer startRenderer = OptionsAPIRenderer::None;

		// Whether the request was made, which only happens once
		bool isRequestDone = false;

		// Whether the system folder has a Vulkan loader, looked for once
		bool isVulkanLoaderKnown = false;
		bool hasVulkanLoader = false;
	}

	//// Private Functions

	namespace
	{
		/** Reads the saved renderer. False when the file, the key or a known name is missing. */
		bool ReadSavedRenderer(OptionsAPIRenderer& outRenderer)
		{
			char path[MAX_PATH];
			if (!PreferencesFilePath(path, sizeof(path)))
			{
				return false;
			}

			char text[RENDERER_TEXT_CAPACITY];
			GetPrivateProfileStringA(PREFERENCES_GRAPHICS_SECTION, RENDERER_KEY, "", text, static_cast<DWORD>(sizeof(text)), path);

			// Names are matched in any case, since the file is there to be edited by hand too
			for (OptionsAPIRenderer const renderer : RENDERERS)
			{
				if (_stricmp(text, RendererName(renderer)) == 0)
				{
					outRenderer = renderer;
					return true;
				}
			}

			return false;
		}

		/** Whether the game's DirectX 7 factory is where the plugin knows it, so it can be called. */
		bool IsGameDirectXFactoryKnown(void)
		{
			if (GetGameVersion() != SUPPORTED_GAME_VERSION)
			{
				return false;
			}

			return memcmp(ResolveGameAddress(GAME_DIRECTX_FACTORY), GAME_DIRECTX_FACTORY_START, sizeof(GAME_DIRECTX_FACTORY_START)) == 0;
		}

		/** Whether the system folder has a Vulkan loader, without running any of its code. */
		bool HasVulkanLoader(void)
		{
			if (isVulkanLoaderKnown)
			{
				return hasVulkanLoader;
			}

			isVulkanLoaderKnown = true;

			// scvk may have loaded it already. Otherwise it is mapped as data from the system
			// folder alone, which runs nothing in it and finds no copy a folder on the path
			// might hold.
			if (GetModuleHandleW(VULKAN_LOADER_NAME) != nullptr)
			{
				hasVulkanLoader = true;
				return true;
			}

			HMODULE const loader = LoadLibraryExW(VULKAN_LOADER_NAME, nullptr, LOAD_LIBRARY_AS_DATAFILE | LOAD_LIBRARY_SEARCH_SYSTEM32);
			hasVulkanLoader = loader != nullptr;
			if (hasVulkanLoader)
			{
				FreeLibrary(loader);
			}

			return hasVulkanLoader;
		}

		/** The class of the renderer's slot, which the game picks its driver by. */
		uint32_t RendererDriverClass(OptionsAPIRenderer renderer)
		{
			switch (renderer)
			{
			case OptionsAPIRenderer::Vulkan:
				return OPENGL_DRIVER_CLASS;

			case OptionsAPIRenderer::Software:
				return SOFTWARE_DRIVER_CLASS;

			default:
				return DIRECTX_DRIVER_CLASS;
			}
		}

		/** The slot's name, for the log. */
		char const* RendererSlotName(OptionsAPIRenderer renderer)
		{
			switch (renderer)
			{
			case OptionsAPIRenderer::Vulkan:
				return "OpenGL";

			case OptionsAPIRenderer::Software:
				return "Software";

			default:
				return "DirectX";
			}
		}

		/** Decides once whether Legacy Hardware was saved and whether its slot is claimed. */
		void DecideClaim(void)
		{
			if (isClaimDecided)
			{
				return;
			}

			// The log is not open yet as the game loads the plugin, so the decision is logged
			// with the request
			isClaimDecided = true;
			OptionsAPIRenderer saved = OptionsAPIRenderer::None;
			isLegacyHardwareSaved = ReadSavedRenderer(saved) && saved == OptionsAPIRenderer::LegacyHardware && IsGameDirectXFactoryKnown();

			// A -d launch leaves every slot to the game and the renderers, as they would be
			// without the plugin. With the claim, -d:DirectX would start the game's DirectX 7
			// in place of the scd3d11 or scvk it names. The game has read its command line
			// before it loads any plugin, and the framework is known once InitializeCOM ran.
			isClaimed = isLegacyHardwareSaved && !HasDriverLaunchOption();
		}

		/** The saved renderer when it can start, else the default. */
		OptionsAPIRenderer ResolveChosenRenderer(void)
		{
			// Another build has other code at every address the slots go through, so the
			// game and the renderers choose there as they would without the plugin
			if (GetGameVersion() != SUPPORTED_GAME_VERSION)
			{
				return OptionsAPIRenderer::None;
			}

			// A saved Legacy Hardware only gets the game's own driver through the claim,
			// decided as the plugin loaded. A -d launch goes without the claim but keeps the
			// choice, which the window shows and the next start asks for.
			OptionsAPIRenderer saved = OptionsAPIRenderer::None;
			if (!ReadSavedRenderer(saved))
			{
				return DefaultRenderer();
			}

			DecideClaim();
			bool const isSavedStartable = (saved == OptionsAPIRenderer::LegacyHardware) ? isLegacyHardwareSaved : IsRendererOffered(saved);
			if (isSavedStartable)
			{
				return saved;
			}

			// The choice stays saved, so it comes back once its DLL does
			OptionsAPIRenderer const fallback = DefaultRenderer();
			LogInfo("The saved renderer, %s, is not available, so this start asks for %s.", RendererLabel(saved), RendererName(fallback));
			return fallback;
		}
	}

	//// Public API

	char const* RendererName(OptionsAPIRenderer renderer)
	{
		switch (renderer)
		{
		case OptionsAPIRenderer::Vulkan:
			return "Vulkan";

		case OptionsAPIRenderer::DirectX11:
			return "DirectX11";

		case OptionsAPIRenderer::Software:
			return "Software";

		case OptionsAPIRenderer::LegacyHardware:
			return "LegacyHardware";

		default:
			return "none";
		}
	}

	char const* RendererLabel(OptionsAPIRenderer renderer)
	{
		switch (renderer)
		{
		case OptionsAPIRenderer::Vulkan:
			if (GetModuleHandleA(SCVK_MODULE_NAME) == nullptr)
			{
				return "Vulkan (SCVK Not Installed)";
			}

			return HasVulkanLoader() ? "Vulkan" : "Vulkan (No Vulkan Driver)";

		case OptionsAPIRenderer::DirectX11:
			return (GetModuleHandleA(SCD3D11_MODULE_NAME) != nullptr) ? "DirectX 11" : "DirectX 11 (SCD3D11 Not Installed)";

		case OptionsAPIRenderer::Software:
			return "Software";

		case OptionsAPIRenderer::LegacyHardware:
			return IsGameDirectXFactoryKnown() ? "Legacy Hardware" : "Legacy Hardware (Not Available)";

		default:
			return "None";
		}
	}

	bool IsRendererOffered(OptionsAPIRenderer renderer)
	{
		switch (renderer)
		{
		case OptionsAPIRenderer::Vulkan:
			return GetModuleHandleA(SCVK_MODULE_NAME) != nullptr && HasVulkanLoader();

		case OptionsAPIRenderer::DirectX11:
			return GetModuleHandleA(SCD3D11_MODULE_NAME) != nullptr;

		case OptionsAPIRenderer::Software:
			return true;

		case OptionsAPIRenderer::LegacyHardware:
			return IsGameDirectXFactoryKnown();

		default:
			return false;
		}
	}

	OptionsAPIRenderer DefaultRenderer(void)
	{
		// The Software renderer is never the default, only a choice: it is the game's last
		// resort, and every PC it runs on has some DirectX 7
		constexpr OptionsAPIRenderer DEFAULT_ORDER[] = { OptionsAPIRenderer::Vulkan, OptionsAPIRenderer::DirectX11, OptionsAPIRenderer::LegacyHardware };
		for (OptionsAPIRenderer const renderer : DEFAULT_ORDER)
		{
			if (IsRendererOffered(renderer))
			{
				return renderer;
			}
		}

		return OptionsAPIRenderer::Software;
	}

	bool IsModernRendererInstalled(void)
	{
		return GetModuleHandleA(SCVK_MODULE_NAME) != nullptr || GetModuleHandleA(SCD3D11_MODULE_NAME) != nullptr;
	}

	bool IsDirectXSlotClaimed(void)
	{
		DecideClaim();
		return isClaimed;
	}

	bool CreateLegacyDirectXDriver(uint32_t interfaceId, void** outInterface)
	{
		*outInterface = nullptr;
		if (!IsGameDirectXFactoryKnown())
		{
			LogError("The game's DirectX 7 factory is not the code expected at 0x%08X, so the DirectX slot has no driver.", static_cast<unsigned>(GAME_DIRECTX_FACTORY));
			return false;
		}

		// Create it the way the game's own director does
		//
		// The address is code, which has to become a function pointer to be called. A new
		// driver holds no reference until it is asked for an interface, so one it refuses is
		// deleted by taking a reference and releasing it.
		GameDriverFactory const factory = reinterpret_cast<GameDriverFactory>(ResolveGameAddress(GAME_DIRECTX_FACTORY));
		cIGZUnknown* const driver = factory();
		if (driver == nullptr)
		{
			LogError("The game's DirectX 7 factory made no driver, so the DirectX slot has none.");
			return false;
		}

		if (driver->QueryInterface(interfaceId, outInterface))
		{
			LogInfo("Legacy Hardware: the DirectX slot has the game's own DirectX 7 driver.");
			return true;
		}

		driver->AddRef();
		driver->Release();
		return false;
	}

	OptionsAPIRenderer GetChosenRenderer(void)
	{
		if (!isChoiceResolved)
		{
			isChoiceResolved = true;
			chosenRenderer = ResolveChosenRenderer();
		}

		return chosenRenderer;
	}

	OptionsAPIRenderer GetRequestedRenderer(void)
	{
		// A launch's -d chose for it, and the game started that slot from the launch option
		// (0x44CE40), so the plugin asked for nothing
		if (!isStartRendererKnown)
		{
			isStartRendererKnown = true;
			startRenderer = HasDriverLaunchOption() ? OptionsAPIRenderer::None : GetChosenRenderer();
		}

		return startRenderer;
	}

	void RequestChosenRenderer(SC4VideoPreferences& video)
	{
		if (isRequestDone)
		{
			return;
		}

		isRequestDone = true;
		if (IsDirectXSlotClaimed())
		{
			LogInfo("Legacy Hardware is saved, so the plugin claims the game's DirectX slot for its own DirectX 7 driver.");
		}

		if (HasDriverLaunchOption())
		{
			LogInfo("Renderer: -d chooses it for this start, so the saved one, %s, waits for the next.", RendererName(GetChosenRenderer()));
			return;
		}

		OptionsAPIRenderer const renderer = GetRequestedRenderer();
		if (renderer == OptionsAPIRenderer::None)
		{
			LogInfo("Renderer: left to the game, which the plugin only knows in version %u.", SUPPORTED_GAME_VERSION);
			return;
		}

		cRZAutoRefCount<cIGZGraphicSystem2Drivers> graphicSystem;
		if (!RZGetFrameWork()->GetSystemService(GRAPHIC_SYSTEM_SERVICE_ID, GZIID_cIGZGraphicSystem2, graphicSystem.AsPPVoid()))
		{
			LogWarn("Renderer: the graphic system is not up, so the game starts the renderer its preferences say.");
			return;
		}

		// Ask both ways the game takes it: the class is what the graphic system starts, and
		// the driver type is what the game asks for it by and saves. This runs after the
		// game asked from its preferences (0x44CE40, in its PreFrameWorkInit), so it wins
		// over that, and before any service starts, the graphic system among them.
		graphicSystem->SetDefaultDriverClassID(RendererDriverClass(renderer));
		video.driverType = RendererDriverType(renderer);
		LogInfo("Renderer: %s, in the game's %s slot.", RendererName(renderer), RendererSlotName(renderer));
	}

	bool SaveChosenRenderer(OptionsAPIRenderer renderer)
	{
		char path[MAX_PATH];
		if (renderer == OptionsAPIRenderer::None || !PreferencesFilePath(path, sizeof(path)))
		{
			return false;
		}

		// The next start asks for it; this one goes on with the renderer it started
		isChoiceResolved = true;
		chosenRenderer = renderer;
		return WritePrivateProfileStringA(PREFERENCES_GRAPHICS_SECTION, RENDERER_KEY, RendererName(renderer), path) != FALSE;
	}

	uint8_t RendererDriverType(OptionsAPIRenderer renderer)
	{
		switch (renderer)
		{
		case OptionsAPIRenderer::Software:
			return SOFTWARE_DRIVER_TYPE;

		case OptionsAPIRenderer::DirectX11:
		case OptionsAPIRenderer::LegacyHardware:
			return DIRECTX_DRIVER_TYPE;

		default:
			return OTHER_DRIVER_TYPE;
		}
	}

	bool GetRendererObject(uint32_t interfaceId, void** object)
	{
		return rendererObject.QueryInterface(interfaceId, object);
	}
}
