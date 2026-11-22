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

#include "GraphicOptionsWindow.h"
#include "GamePatch.h"
#include "Logger.h"
#include "SC4Version.h"
#include "UIScripts.h"

#include <cGZMessage.h>
#include <cIGZApp.h>
#include <cIGZFrameWork.h>
#include <cIGZWin.h>
#include <cIGZWinGen.h>
#include <cIGZWinMgr.h>
#include <cISC4App.h>
#include <cRZAutoRefCount.h>
#include <cRZBaseWinProc.h>
#include <cRZCOMDllDirector.h>

#include <stdint.h>

namespace optionsapi
{
	//// Constants

	namespace
	{
		// The version the addresses below were found in
		constexpr uint16_t SUPPORTED_GAME_VERSION = 641;

		// Slot 5 of the stock window procedure's virtual table (0xAB55F8), which builds the
		// stock window
		constexpr uintptr_t OPEN_SLOT = 0x00AB55F8 + 5 * sizeof(uint32_t);
		constexpr uintptr_t GAME_OPEN = 0x00791490;

		// The game's helper that pauses and resumes services around a modal dialog
		// (0x5F91C0). The stock window passes 0, 0, 1, 1 for the services it covers
		// (0x7913B1), which pauses services 0x46956659 and 0x66.
		constexpr uintptr_t GAME_PAUSE_FOR_DIALOG = 0x005F91C0;

		// The window's script and windows. The IDs were drawn at random, so that no stock
		// window or other plugin uses them.
		constexpr uint32_t SCRIPT_INSTANCE = 0x7D3E5A00;
		constexpr uint32_t ROOT_ID = 0x7D3E5A10;
		constexpr uint32_t PANEL_ID = 0x7D3E5A11;
		constexpr uint32_t CLOSE_BUTTON_ID = 0x7D3E5A12;

		// The controls that report to the window procedure
		constexpr uint32_t CONTROL_IDS[] = { CLOSE_BUTTON_ID };

		// A command message's first value when a button was clicked, with the button's ID
		// as the second (0x792F50)
		constexpr uint32_t BUTTON_CLICKED = 0x287259F6;

		// The result the window ends its modal loop with, as the stock window does
		constexpr uint32_t DIALOG_RESULT = 1;

		// The window, in the game's UI script language. The root is a backdrop that the
		// window grows to the screen's size, so clicks outside the panel stay in the dialog
		// as with the stock one; the art is the game's own, named by its image keys.
		//
		// A button on a GZWinGen draws into a buffer of its own with alpha blending, as 74 of
		// the 81 stock buttons placed that way do. Without either, the button image's
		// magenta colour key showed, with a black strip along its lower and right edges.
		constexpr char SCRIPT_TEXT[] = R"(# SC4 Options API: Graphic Options
<LEGACY clsid=GZWinGen iid=IGZWinGen id=0x7d3e5a10 area=(0,0,800,600) fillcolor=(0,0,0) winflag_visible=yes winflag_enabled=yes winflag_moveable=no winflag_sizeable=yes winflag_sortable=no winflag_pbuff=no winflag_pbufftrans=yes winflag_pbufferase=yes winflag_pbuffvid=no winflag_alphablend=yes winflag_acceptfocus=yes winflag_mousetrans=no winflag_ignoremouse=no blttype=tiled userdata=0 moveable=no sizeable=no defaultkeys=yes titlebar=no fill=no outline=no paint=yes sidebar=no gutters=(0,0) >
<CHILDREN>
   <LEGACY clsid=GZWinGen iid=IGZWinGen id=0x7d3e5a11 area=(0,0,495,260) fillcolor=(204,204,204) winflag_visible=yes winflag_enabled=yes winflag_moveable=yes winflag_sizeable=no winflag_sortable=yes winflag_pbuff=no winflag_pbufftrans=yes winflag_pbufferase=yes winflag_pbuffvid=no winflag_alphablend=yes winflag_acceptfocus=yes winflag_mousetrans=no winflag_ignoremouse=no image={46a006b0,144161ee} blttype=edge userdata=0 moveable=yes sizeable=no defaultkeys=no titlebar=no fill=yes outline=no paint=yes sidebar=no gutters=(247,201) >
   <CHILDREN>
      <LEGACY clsid=GZWinBMP iid=IGZWinBMP area=(12,7,474,33) fillcolor=(0,0,0) winflag_visible=yes winflag_enabled=yes winflag_moveable=yes winflag_sizeable=no winflag_sortable=no winflag_pbuff=yes winflag_pbufftrans=yes winflag_pbufferase=yes winflag_pbuffvid=no winflag_alphablend=no winflag_acceptfocus=yes winflag_mousetrans=no winflag_ignoremouse=yes image={1abe787d,144161e4} imagerect=(12,12,78,78) notify=no transparentbkg=no edgeimage=yes >
      <CHILDREN>
         <LEGACY clsid=GZWinText iid=IGZWinText area=(0,0,462,27) fillcolor=(0,0,0) caption="Graphic Options" winflag_visible=yes winflag_enabled=yes winflag_moveable=yes winflag_sizeable=no winflag_sortable=no winflag_pbuff=no winflag_pbufftrans=yes winflag_pbufferase=yes winflag_pbuffvid=no winflag_alphablend=no winflag_acceptfocus=yes winflag_mousetrans=no winflag_ignoremouse=yes font=GenHeader align=lefttop notify=no wrapped=no opaque=no forecolor=(63,73,103) bkgcolor=(0,0,0) gutters=(2,2) textoffsets=(0,0) >
      </CHILDREN>
      <LEGACY clsid=GZWinText iid=IGZWinText area=(24,52,471,190) fillcolor=(0,0,0) caption="SC4 Options API is replacing this window. The new graphic options, with sliders for the quality settings, every resolution your display supports and a choice of renderer, will appear here." winflag_visible=yes winflag_enabled=yes winflag_moveable=yes winflag_sizeable=no winflag_sortable=no winflag_pbuff=no winflag_pbufftrans=yes winflag_pbufferase=yes winflag_pbuffvid=no winflag_alphablend=no winflag_acceptfocus=yes winflag_mousetrans=no winflag_ignoremouse=yes font=GenBodyMedium align=lefttop notify=no wrapped=yes opaque=no forecolor=(63,73,103) bkgcolor=(0,0,0) gutters=(2,2) textoffsets=(0,0) >
      <LEGACY clsid=GZWinBtn iid=IGZWinBtn id=0x7d3e5a12 area=(168,212,326,242) fillcolor=(204,204,204) caption="Close" winflag_visible=yes winflag_enabled=yes winflag_moveable=yes winflag_sizeable=no winflag_sortable=no winflag_pbuff=yes winflag_pbufftrans=no winflag_pbufferase=yes winflag_pbuffvid=no winflag_alphablend=yes winflag_acceptfocus=yes winflag_mousetrans=no winflag_ignoremouse=no image={46a006b0,144161eb} font=GenButton colorfontnormal=(63,73,103) colorfontdisabled=(102,102,102) colorfonthilited=(63,73,103) colorfontnormalbkg=(0,0,0) colorfontdisabledbkg=(0,0,0) colorfonthilitedbkg=(0,0,0) toggle=off triggerondown=off showcaption=yes fill=yes autosize=no wrapcaption=no shiftcaption=yes tips=no tipsdelay=no tipstimeout=no style=standard gutters=(0,0,0,0) tiptext="" tipoffsets=(0,0) tipflag=0x01000000 align=center btnclicksnd={ca47efd9,4a5c31d7} >
   </CHILDREN>
</CHILDREN>
)";

		constexpr UIScript SCRIPT = { SCRIPT_INSTANCE, SCRIPT_TEXT };
	}

	//// Types

	namespace
	{
		// The game's pause helper (0x5F91C0), a plain cdecl function: whether to pause or
		// resume, then which of four services to cover
		using PauseForDialogFunction = void (__cdecl*)(bool isPausing, bool first, bool second, bool third, bool fourth);

		/**
		 * The window procedure of the plugin's Graphic Options window, and the window while
		 * it is open.
		 *
		 * There is only ever one, kept for the life of the process, so the base class's
		 * reference count, which never deletes, suits it.
		 */
		class cGraphicOptionsWinProc final : public cRZBaseWinProc
		{
		public:
			//// Public API

			/** Builds the window and runs it until it is closed. Does nothing while it is open. */
			void Run(void);

			bool DoWinProcMessage(cIGZWin* window, cGZMessage& message) override;

		private:
			//// Private Functions

			/** Ends the modal loop and takes the window down, as the stock window does (0x78FF40). */
			void Close(void);

			//// State

			/** The open window, held with a reference while it runs, or null. */
			cIGZWin* window = nullptr;
		};
	}

	//// State

	namespace
	{
		// The game calls the replaced slot with no way to pass the plugin anything, so the
		// window procedure lives here, once per process like the window it runs.

		cGraphicOptionsWinProc winProc;

		GamePatch openPatch;
		bool isInstalled = false;
	}

	//// Private Functions

	namespace
	{
		/** Pauses or resumes what the game pauses around its own dialogs. */
		void PauseForDialog(bool isPausing)
		{
			// The game's function, at its address in this process. A function's address fits
			// a pointer in this 32-bit process, so it converts to the function type exactly.
			auto const gameFunction = reinterpret_cast<PauseForDialogFunction>(ResolveGameAddress(GAME_PAUSE_FOR_DIALOG));
			gameFunction(isPausing, false, false, true, true);
		}

		/** The app's main window, or null when the game is not up yet. */
		cIGZWin* MainWindow(void)
		{
			cIGZApp* const application = RZGetFrameWork()->Application();
			cRZAutoRefCount<cISC4App> sc4Application;
			if (application == nullptr || !application->QueryInterface(GZIID_cISC4App, sc4Application.AsPPVoid()))
			{
				return nullptr;
			}

			return sc4Application->GetMainWindow();
		}

		/**
		 * Stands in for slot 5 of the stock window procedure (0x791490), which builds the
		 * stock window. It runs the plugin's window instead and leaves the stock procedure
		 * without one, so the run that follows (0x7913A0) does nothing.
		 *
		 * The game calls it as a member function, with the stock procedure in ecx and one
		 * argument on the stack for the callee to pop; __fastcall with an unused edx has the
		 * same layout. Both callers ignore the result (0x7AFC02, 0x7F2CA7).
		 */
		uint32_t __fastcall OnOpen(void* /* stockWinProc */, void* /* edx */, uint32_t /* windowIndex */)
		{
			winProc.Run();
			return 1;
		}
	}

	//// Public API

	void cGraphicOptionsWinProc::Run(void)
	{
		if (window != nullptr)
		{
			return;
		}

		cIGZWin* const mainWindow = MainWindow();
		cIGZWinMgr* const manager = (mainWindow != nullptr) ? mainWindow->GetWindowManager() : nullptr;
		if (manager == nullptr)
		{
			LogWarn("The game has no window manager yet, so the Graphic Options window was not opened.");
			return;
		}

		window = CreateWindowFromUIScript(SCRIPT_INSTANCE, ROOT_ID);
		if (window == nullptr)
		{
			return;
		}

		// Take its messages
		//
		// A control reports to its notification target, which is not the root by default: a
		// button left alone tells its panel, which has no window procedure, and the click is
		// lost. The stock window points each of its controls at the root (0x791490).
		cRZAutoRefCount<cIGZWinGen> windowGeneric;
		if (window->QueryInterface(GZIID_cIGZWinGen, windowGeneric.AsPPVoid()))
		{
			windowGeneric->SetWinProc(this);
		}

		for (uint32_t const controlId : CONTROL_IDS)
		{
			cIGZWin* const control = window->GetChildWindowFromIDRecursive(controlId);
			if (control != nullptr)
			{
				control->SetNotificationTarget(window);
			}
			else
			{
				LogWarn("The Graphic Options window has no control 0x%08X.", controlId);
			}
		}

		// Cover the screen with the backdrop, as the stock window does with its parent's size
		// (0x791490), and centre the panel on it
		cIGZWin* const parent = window->GetParentWin();
		cIGZWin* const screen = (parent != nullptr) ? parent : mainWindow;
		window->SetSize(screen->GetW(), screen->GetH());

		cIGZWin* const panel = window->GetChildWindowFromID(PANEL_ID);
		if (panel != nullptr)
		{
			panel->GZWinMoveTo((window->GetW() - panel->GetW()) / 2, (window->GetH() - panel->GetH()) / 2);
		}

		// Run it modal as the game runs its own dialogs (0x7913A0): paused, with the focus,
		// which goes back where it was after
		PauseForDialog(true);
		cIGZWin* const previousFocus = manager->GZGetFocus();
		manager->GZSetFocus(window);

		LogInfo("Opened the Graphic Options window.");
		manager->DoModalWin(window);
		LogInfo("Closed the Graphic Options window.");

		if (previousFocus != nullptr && manager->IsWindowValid(previousFocus))
		{
			manager->GZSetFocus(previousFocus);
		}

		PauseForDialog(false);

		window->Release();
		window = nullptr;
	}

	bool cGraphicOptionsWinProc::DoWinProcMessage(cIGZWin* /* messageWindow */, cGZMessage& message)
	{
		bool const isButtonClick = message.dwMessageType == cIGZWin::tWinProcMessageTypes::Command && message.dwData1 == BUTTON_CLICKED;
		if (!isButtonClick)
		{
			return false;
		}

		LogDebug("Graphic Options window: button 0x%08X clicked.", message.dwData2);

		if (message.dwData2 == CLOSE_BUTTON_ID)
		{
			Close();
			return true;
		}

		return false;
	}

	void cGraphicOptionsWinProc::Close(void)
	{
		if (window == nullptr)
		{
			return;
		}

		cIGZWinMgr* const manager = window->GetWindowManager();
		if (manager == nullptr)
		{
			return;
		}

		// End the modal loop before the window goes, or the loop would run on without it.
		// The message carries the window as a number, which a pointer is in this 32-bit
		// process.
		if (window->GetFlag(cIGZWin::WinFlag_Modal))
		{
			manager->GZWinMsgPost(cIGZWin::tWinProcMessageTypes::DialogEnd, static_cast<uint32_t>(reinterpret_cast<uintptr_t>(window)), DIALOG_RESULT);
		}

		manager->DestroyWindow(window);
	}

	bool InstallGraphicOptionsWindow(void)
	{
		if (isInstalled)
		{
			return true;
		}

		uint16_t const gameVersion = GetGameVersion();
		if (gameVersion != SUPPORTED_GAME_VERSION)
		{
			LogWarn("Graphic Options window left to the game: it is only known in version %u, not %u.", SUPPORTED_GAME_VERSION, gameVersion);
			return false;
		}

		if (!AddUIScript(SCRIPT))
		{
			return false;
		}

		openPatch = GamePatch::Pointer(OPEN_SLOT, GAME_OPEN, &OnOpen);
		if (!openPatch.IsOriginal())
		{
			LogWarn("Graphic Options window left to the game: something else already changed it at 0x%08lX.", openPatch.GameAddress());
			return false;
		}

		if (!openPatch.Write())
		{
			LogWarn("Graphic Options window left to the game: it could not be written at 0x%08lX.", openPatch.GameAddress());
			return false;
		}

		isInstalled = true;
		return true;
	}
}
