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

#include "BorderlessWindow.h"
#include "ColourDepth.h"
#include "GraphicOptionsWindow.h"
#include "GraphicsOptionsGuard.h"
#include "GraphicsReport.h"
#include "GraphicsRules.h"
#include "LaunchOptions.h"
#include "LiveScreen.h"
#include "Logger.h"
#include "ModOptionsButton.h"
#include "ModOptionsCheat.h"
#include "ModOptionsWindow.h"
#include "PlayOptions.h"
#include "PlayOptionsWindow.h"
#include "PreferencesReload.h"
#include "Renderer.h"
#include "RendererChoice.h"
#include "RendererNotice.h"
#include "SC4Version.h"
#include "ScreenOptions.h"
#include "Settings.h"
#include "UIScripts.h"
#include "version.h"

#include <OptionsAPIRenderer.h>
#include <OptionsAPIScreen.h>

#include <cIGZApp.h>
#include <cIGZCOM.h>
#include <cIGZFrameWork.h>
#include <cIGZWin.h>
#include <cIGZWinMgr.h>
#include <cISC4App.h>
#include <cRZAutoRefCount.h>
#include <cRZCOMDllDirector.h>
#include <SC4Preferences.h>

#include <stdint.h>

namespace optionsapi
{
	//// Constants

	namespace
	{
		// Identifies this plugin to the GZCOM. Must be unique across every installed DLL, so
		// it was drawn at random rather than counted up from another plugin's.
		constexpr uint32_t DIRECTOR_ID = 0x4FB1A5C9;
	}

	//// Types

	/**
	 * Registers SC4 Options API with the game and hears its lifecycle.
	 *
	 * It puts the plugin's graphics rules and its Graphic Options window in place as soon as
	 * it loads, which is before the app creates its rules object, and once the game is up it
	 * reports the graphics state those rules and the saved preferences produced.
	 */
	class cOptionsAPIDirector final : public cRZCOMDllDirector
	{
	public:
		//// Public API

		cOptionsAPIDirector(void)
		{
			// Renderers ask for the player's window mode and renderer through the game's
			// COM, which learns a DLL's classes from its director as it loads the DLL. The
			// DirectX slot's factory only counts while EnumClassObjects claims the slot.
			AddCls(GZCLSID_cOptionsAPIScreen, &GetScreenObject);
			AddCls(GZCLSID_cOptionsAPIRenderer, &GetRendererObject);
			AddCls(DIRECTX_DRIVER_CLASS, &CreateLegacyDirectXDriver);
		}

		uint32_t GetDirectorID(void) const override
		{
			return DIRECTOR_ID;
		}

		/**
		 * Tells the game's COM which classes the plugin has, and at which version.
		 *
		 * The inherited one reports every class at version 0, which would tie with the
		 * game's own DirectX 7 for the DirectX slot. That slot is claimed only for Legacy
		 * Hardware, and then above every renderer. The game calls this as it loads the
		 * plugin (0x87BDDF), inside its own PreFrameWorkInit once it has read -UserDir
		 * (0x452CFC), so the saved choice can be read here.
		 */
		void EnumClassObjects(ClassObjectEnumerationCallback callback, void* context) override
		{
			callback(GZCLSID_cOptionsAPIScreen, 0, context);
			callback(GZCLSID_cOptionsAPIRenderer, 0, context);

			if (IsDirectXSlotClaimed())
			{
				callback(DIRECTX_DRIVER_CLASS, DIRECTX_SLOT_CLAIM_VERSION, context);
			}
		}

		bool OnStart(cIGZCOM* com) override
		{
			LogOpen(LoadSettings().logLevel);
			LogInfo("SC4 Options API %s loaded.", OPTIONS_API_VERSION_STRING);
			LogInfo("Detected SimCity 4 version %u.", GetGameVersion());

			// sc4-graphics-options sets the same settings, so it is kept from setting any,
			// before the game runs its hooks
			InstallGraphicsOptionsGuard(*com);

			// Before anything reads the preferences: the game asks for its screen and checks
			// for a first start from them soon after the plugins load. The launch options
			// compare the file's own preferences with the launch's, so they go before the
			// colour depth changes either.
			ReloadPreferences();
			InstallLaunchOptions();
			InstallColourDepth();

			// The play settings that stand in for launch options: the intro is read from the
			// command line once the region screen is built, and the pause from the
			// preferences soon after the plugins load
			InstallPlayOptions();

			// A first start takes the plugin's own screen, before the renderer asks for it as
			// it creates the game's window, and a window saved at the desktop's size, which is
			// sc4-graphics-options' borderless, becomes Borderless. With Legacy Hardware the
			// game's DirectX 7 starts at the saved screen, and closes at one past its limit,
			// so a saved screen is kept within it first; the claim is known already, unlike
			// the renderers' DLLs.
			cIGZApp* const application = RZGetFrameWork()->Application();
			cRZAutoRefCount<cISC4App> sc4Application;
			if (application != nullptr && application->QueryInterface(GZIID_cISC4App, sc4Application.AsPPVoid()) && sc4Application->GetPreferences() != nullptr)
			{
				SC4VideoPreferences& video = sc4Application->GetPreferences()->videoPreferences;
				ChooseFirstStartScreen(video);
				AdoptDesktopWindowAsBorderless(video);
				if (IsDirectXSlotClaimed())
				{
					KeepSupportedScreenSize(video, OptionsAPIRenderer::LegacyHardware);
				}
			}

			InstallGraphicsRules();

			// The windows are built from the plugin's UI scripts, so they need them first
			if (InstallUIScripts())
			{
				InstallGraphicOptionsWindow();
				InstallPlayOptionsWindow();
				isModOptionsWindowInstalled = InstallModOptionsWindow();
			}

			// Hear when the game is up, which is when the rules have run and the preferences
			// are loaded, and when it shuts down
			com->FrameWork()->AddHook(this);
			return true;
		}

		bool PreFrameWorkInit(void) override
		{
			// Every plugin is loaded by now, so none needs watching for sc4-graphics-options and
			// the renderers' DLLs can be looked for. No service has started, so the graphic
			// system has no driver yet.
			FinishGraphicsOptionsGuard();

			cIGZApp* const application = RZGetFrameWork()->Application();
			cRZAutoRefCount<cISC4App> sc4Application;
			if (application == nullptr || !application->QueryInterface(GZIID_cISC4App, sc4Application.AsPPVoid()) || sc4Application->GetPreferences() == nullptr)
			{
				LogWarn("The game's preferences are not up yet, so it starts the renderer they say.");
				return true;
			}

			// The game's own renderers and scd3d11 make no borderless window from the player's
			// choice, so they get a window that covers the monitor, asked for once the
			// renderer is
			SC4VideoPreferences& video = sc4Application->GetPreferences()->videoPreferences;
			RequestChosenRenderer(video);
			InstallBorderlessWindow(video);
			return true;
		}

		bool PostAppInit(void) override
		{
			// Reach the game's own interface through the framework's application object
			cIGZApp* const application = RZGetFrameWork()->Application();
			if (application == nullptr)
			{
				LogWarn("The framework has no application, so the graphics state is not logged.");
				return true;
			}

			cRZAutoRefCount<cISC4App> sc4Application;
			if (!application->QueryInterface(GZIID_cISC4App, sc4Application.AsPPVoid()))
			{
				LogWarn("The application is not SimCity 4's, so the graphics state is not logged.");
				return true;
			}

			LogGraphicsState(*sc4Application);

			// Whether screen changes wait for the next start, which depends on the renderer
			LogInfo("The renderer %s change the screen while the game runs.", CanApplyScreenLive() ? "can" : "cannot");

			// The renderer drawing is only known from here on: a first start takes the
			// desktop's size once the renderer starts at it, and a saved screen the
			// renderer cannot start at, such as Borderless on a desktop past DirectX 7's
			// limit, becomes one it can. Saved now, so a crash before the game quits cannot
			// leave the old one behind. A -d launch goes by the renderer drawing and leaves
			// the saved screen to the saved choice: its next start checks it in OnStart.
			LogRunningDriver();

			// The renderer has made its window, so the plugin stops changing new ones
			FinishBorderlessWindow();

			// Without scvk or scd3d11, say once that a modern renderer is worth installing
			InstallRendererNotice();

			// The Mod Options button joins each view's toolbar as the view is built, which the
			// game's message server reports, up by now, and the ModOptions cheat opens it too
			if (isModOptionsWindowInstalled)
			{
				InstallModOptionsButton();
				InstallModOptionsCheat();
			}

			SC4Preferences* const preferences = sc4Application->GetPreferences();
			if (preferences == nullptr)
			{
				return true;
			}

			// The game's SavePreferences has no result of its own: 0x44BDB0 returns whatever
			// its last Release left behind, so its answer is not read
			SC4VideoPreferences& video = preferences->videoPreferences;
			bool const isFirstStartFinished = FinishFirstStartScreen(video);
			bool const isSizeKept = KeepSupportedScreenSize(video, GetRequestedRenderer());
			if (isFirstStartFinished || isSizeKept)
			{
				sc4Application->SavePreferences();
			}

			// The first start runs at the screen it took too, when the renderer can change it
			cIGZWin* const mainWindow = sc4Application->GetMainWindow();
			cIGZWinMgr* const manager = (mainWindow != nullptr) ? mainWindow->GetWindowManager() : nullptr;
			if (isFirstStartFinished && !ApplyScreenLive(manager, { video.width, video.height }, GetWindowMode(video.bFullScreen != 0)))
			{
				LogInfo("The first start's screen takes effect at the next start.");
			}

			return true;
		}

		bool PreAppShutdown(void) override
		{
			// Before the app releases its render properties, so the plugin's reference is not
			// the one left over
			ReleaseGraphicsRules();
			UninstallRendererNotice();
			UninstallModOptionsButton();
			UninstallModOptionsCheat();
			UninstallBorderlessWindow();
			return true;
		}

	private:
		//// State

		/** Whether the Mod Options window is there for the toolbar button to open. */
		bool isModOptionsWindowInstalled = false;
	};
}

//// Exports

cRZCOMDllDirector* RZGetCOMDllDirector(void)
{
	static optionsapi::cOptionsAPIDirector director;
	return &director;
}
