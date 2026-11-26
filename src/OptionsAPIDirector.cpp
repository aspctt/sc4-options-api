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

#include "ColourDepth.h"
#include "GraphicOptionsWindow.h"
#include "GraphicsReport.h"
#include "GraphicsRules.h"
#include "LaunchOptions.h"
#include "LiveScreen.h"
#include "Logger.h"
#include "PreferencesReload.h"
#include "Renderer.h"
#include "SC4Version.h"
#include "Settings.h"
#include "UIScripts.h"
#include "version.h"

#include <OptionsAPIScreen.h>

#include <cIGZApp.h>
#include <cIGZCOM.h>
#include <cIGZFrameWork.h>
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
			// Renderers ask for the player's window mode through the game's COM, which
			// learns a DLL's classes from its director as it loads the DLL
			AddCls(GZCLSID_cOptionsAPIScreen, &GetScreenObject);
		}

		uint32_t GetDirectorID(void) const override
		{
			return DIRECTOR_ID;
		}

		bool OnStart(cIGZCOM* com) override
		{
			LogOpen(LoadSettings().logLevel);
			LogInfo("SC4 Options API %s loaded.", OPTIONS_API_VERSION_STRING);
			LogInfo("Detected SimCity 4 version %u.", GetGameVersion());

			// Before anything reads the preferences: the game asks for its screen and checks
			// for a first start from them soon after the plugins load. The launch options
			// compare the file's own preferences with the launch's, so they go before the
			// colour depth changes either.
			ReloadPreferences();
			InstallLaunchOptions();
			InstallColourDepth();

			InstallGraphicsRules();

			// The window is built from one of the plugin's UI scripts, so it needs them first
			if (InstallUIScripts())
			{
				InstallGraphicOptionsWindow();
			}

			// Hear when the game is up, which is when the rules have run and the preferences
			// are loaded, and when it shuts down
			com->FrameWork()->AddHook(this);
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

			// A first start saves the desktop's size for the next one (0x44C4C9), which the
			// game's DirectX 7 may not start at, and would then close at every start. The
			// renderer is only known from here on. Saved now, so a crash before the game
			// quits cannot leave the size behind.
			SC4Preferences* const preferences = sc4Application->GetPreferences();
			if (preferences != nullptr && KeepSupportedScreenSize(preferences->videoPreferences) && !sc4Application->SavePreferences())
			{
				LogWarn("SimCity 4.cfg could not be saved, so it keeps the size until the game quits.");
			}

			return true;
		}

		bool PreAppShutdown(void) override
		{
			// Before the app releases its render properties, so the plugin's reference is not
			// the one left over
			ReleaseGraphicsRules();
			return true;
		}
	};
}

//// Exports

cRZCOMDllDirector* RZGetCOMDllDirector(void)
{
	static optionsapi::cOptionsAPIDirector director;
	return &director;
}
