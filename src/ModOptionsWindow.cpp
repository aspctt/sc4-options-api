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

#include "ModOptionsWindow.h"
#include "GameDialogs.h"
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
	//// Types

	namespace
	{
		/**
		 * The window procedure of the Mod Options window, and the window while it is open.
		 *
		 * There is only ever one, made on the heap and held by the plugin for the life of the
		 * process, since its base class deletes it when the last reference goes.
		 */
		class cModOptionsWinProc final : public cRZBaseWinProc
		{
		public:
			//// Public API

			/** Builds the window and runs it until it is closed. Does nothing while it is open. */
			void Run(void);

			bool DoWinProcMessage(cIGZWin* window, cGZMessage& message) override;

		private:
			//// Private Functions

			/** Has a control report to the window procedure, through the root window. */
			void TakeMessages(uint32_t controlId);

			/** Ends the modal loop, once. Run takes the window down after the loop returns. */
			void Close(void);

			//// State

			/** The open window, held with a reference while it runs, or null. */
			cIGZWin* window = nullptr;

			/** Whether Accept or Cancel already asked the modal loop to end. */
			bool wasCloseRequested = false;
		};
	}

	//// Constants

	namespace
	{
		// The version the window manager's behaviour below was read in
		constexpr uint16_t SUPPORTED_GAME_VERSION = 641;

		// The window's script and windows. The IDs were drawn at random and checked against
		// the game's scripts and the cloned mods (docs/mod-options.md, appendix).
		constexpr uint32_t SCRIPT_INSTANCE = 0x57FC6264;
		constexpr uint32_t ROOT_ID = 0x04120000;
		constexpr uint32_t PANEL_ID = 0x04120001;
		constexpr uint32_t ACCEPT_BUTTON_ID = 0x04120010;
		constexpr uint32_t CANCEL_BUTTON_ID = 0x04120011;

		// The buttons that report to the window procedure. Default Settings stays greyed out
		// until the window has settings to reset.
		constexpr uint32_t BUTTON_IDS[] = { ACCEPT_BUTTON_ID, CANCEL_BUTTON_ID };

		// A command message's first value when a button was clicked, with the button's ID as
		// the second (docs/graphics-options.md, the controls' messages)
		constexpr uint32_t BUTTON_CLICKED = 0x287259F6;

		// The result the window ends its modal loop with, as the stock windows do
		constexpr uint32_t DIALOG_RESULT = 1;

		// The window, in the game's UI script language and drawn with the game's art, laid out
		// as docs/mod-options.md 7.2 has it: 760 by 556, so it fits an 800x600 screen with 20
		// pixels at the sides. The mod list goes in the left box and the chosen mod's page in
		// the right one. The root is a backdrop the size of the screen, so clicks outside the
		// panel stay in the dialog, and its default keys let Escape close it.
		//
		// The buttons cannot take the keyboard's focus: a focused button clicks itself on
		// Enter and Space, so a stray key would press it (docs/mod-options.md 7.5).
		constexpr char SCRIPT_TEXT[] =
			R"script(# SC4 Options API: Mod Options
<LEGACY clsid=GZWinGen iid=IGZWinGen id=0x04120000 area=(0,0,800,600) fillcolor=(0,0,0) winflag_visible=yes winflag_enabled=yes winflag_moveable=no winflag_sizeable=yes winflag_sortable=no winflag_pbuff=no winflag_pbufftrans=yes winflag_pbufferase=yes winflag_pbuffvid=no winflag_alphablend=yes winflag_acceptfocus=yes winflag_mousetrans=no winflag_ignoremouse=no blttype=tiled userdata=0 moveable=no sizeable=no defaultkeys=yes titlebar=no fill=no outline=no paint=yes sidebar=no gutters=(0,0) >
<CHILDREN>
   <LEGACY clsid=GZWinGen iid=IGZWinGen id=0x04120001 area=(0,0,760,556) fillcolor=(204,204,204) winflag_visible=yes winflag_enabled=yes winflag_moveable=yes winflag_sizeable=no winflag_sortable=yes winflag_pbuff=no winflag_pbufftrans=yes winflag_pbufferase=yes winflag_pbuffvid=no winflag_alphablend=yes winflag_acceptfocus=yes winflag_mousetrans=no winflag_ignoremouse=no image={46a006b0,144161ee} blttype=edge userdata=0 moveable=yes sizeable=no defaultkeys=no titlebar=no fill=yes outline=no paint=yes sidebar=no gutters=(64,64) >
   <CHILDREN>
      <LEGACY clsid=GZWinBMP iid=IGZWinBMP area=(12,7,748,33) fillcolor=(0,0,0) winflag_visible=yes winflag_enabled=yes winflag_moveable=yes winflag_sizeable=no winflag_sortable=no winflag_pbuff=yes winflag_pbufftrans=yes winflag_pbufferase=yes winflag_pbuffvid=no winflag_alphablend=no winflag_acceptfocus=yes winflag_mousetrans=no winflag_ignoremouse=yes image={1abe787d,144161e4} imagerect=(12,12,78,78) notify=no transparentbkg=no edgeimage=yes >
      <CHILDREN>
         <LEGACY clsid=GZWinText iid=IGZWinText area=(0,0,736,27) fillcolor=(0,0,0) caption="Mod Options" winflag_visible=yes winflag_enabled=yes winflag_moveable=yes winflag_sizeable=no winflag_sortable=no winflag_pbuff=no winflag_pbufftrans=yes winflag_pbufferase=yes winflag_pbuffvid=no winflag_alphablend=no winflag_acceptfocus=yes winflag_mousetrans=no winflag_ignoremouse=yes font=GenHeader align=lefttop notify=no wrapped=no opaque=no forecolor=(63,73,103) bkgcolor=(0,0,0) gutters=(2,2) textoffsets=(0,0) >
      </CHILDREN>
      <LEGACY clsid=GZWinBMP iid=IGZWinBMP id=0x04120002 area=(12,38,232,510) fillcolor=(0,0,0) winflag_visible=yes winflag_enabled=yes winflag_moveable=yes winflag_sizeable=no winflag_sortable=no winflag_pbuff=yes winflag_pbufftrans=yes winflag_pbufferase=yes winflag_pbuffvid=no winflag_alphablend=no winflag_acceptfocus=yes winflag_mousetrans=no winflag_ignoremouse=no image={1abe787d,144161ee} imagerect=(22,35,180,180) notify=no transparentbkg=no edgeimage=yes >
      <CHILDREN>
         <LEGACY clsid=GZWinText iid=IGZWinText area=(10,8,210,29) fillcolor=(0,0,0) caption="Options API" winflag_visible=yes winflag_enabled=yes winflag_moveable=yes winflag_sizeable=no winflag_sortable=no winflag_pbuff=no winflag_pbufftrans=yes winflag_pbufferase=yes winflag_pbuffvid=no winflag_alphablend=no winflag_acceptfocus=yes winflag_mousetrans=no winflag_ignoremouse=yes font=GenBodyMedium align=lefttop notify=no wrapped=no opaque=no forecolor=(63,73,103) bkgcolor=(0,0,0) gutters=(2,2) textoffsets=(0,0) >
      </CHILDREN>
      <LEGACY clsid=GZWinBMP iid=IGZWinBMP id=0x04120003 area=(238,38,748,510) fillcolor=(0,0,0) winflag_visible=yes winflag_enabled=yes winflag_moveable=yes winflag_sizeable=no winflag_sortable=no winflag_pbuff=yes winflag_pbufftrans=yes winflag_pbufferase=yes winflag_pbuffvid=no winflag_alphablend=no winflag_acceptfocus=yes winflag_mousetrans=no winflag_ignoremouse=no image={1abe787d,144161ee} imagerect=(22,35,180,180) notify=no transparentbkg=no edgeimage=yes >
      <CHILDREN>
         <LEGACY clsid=GZWinText iid=IGZWinText area=(10,8,500,80) fillcolor=(0,0,0) caption="Mod Options is still being built. Your DLL mods and their settings will be listed here." winflag_visible=yes winflag_enabled=yes winflag_moveable=yes winflag_sizeable=no winflag_sortable=no winflag_pbuff=no winflag_pbufftrans=yes winflag_pbufferase=yes winflag_pbuffvid=no winflag_alphablend=no winflag_acceptfocus=yes winflag_mousetrans=no winflag_ignoremouse=yes font=GenBodyMedium align=lefttop notify=no wrapped=yes opaque=no forecolor=(63,73,103) bkgcolor=(0,0,0) gutters=(2,2) textoffsets=(0,0) >
      </CHILDREN>
      <LEGACY clsid=GZWinFlatRect iid=IGZWinFlatRect area=(12,516,748,546) fillcolor=(156,178,194) winflag_visible=yes winflag_enabled=yes winflag_moveable=yes winflag_sizeable=no winflag_sortable=no winflag_pbuff=yes winflag_pbufftrans=yes winflag_pbufferase=yes winflag_pbuffvid=no winflag_alphablend=yes winflag_acceptfocus=yes winflag_mousetrans=no winflag_ignoremouse=no colorleft=(0,0,0) colortop=(0,0,0) colorright=(0,0,0) colorbottom=(0,0,0) style=nofill >
      <CHILDREN>
         <LEGACY clsid=GZWinBtn iid=IGZWinBtn id=0x04120010 area=(0,0,240,30) fillcolor=(204,204,204) caption="Accept" winflag_visible=yes winflag_enabled=yes winflag_moveable=yes winflag_sizeable=no winflag_sortable=no winflag_pbuff=no winflag_pbufftrans=yes winflag_pbufferase=yes winflag_pbuffvid=no winflag_alphablend=no winflag_acceptfocus=no winflag_mousetrans=no winflag_ignoremouse=no image={46a006b0,144161eb} font=GenButton colorfontnormal=(63,73,103) colorfontdisabled=(102,102,102) colorfonthilited=(63,73,103) colorfontnormalbkg=(0,0,0) colorfontdisabledbkg=(0,0,0) colorfonthilitedbkg=(0,0,0) toggle=off triggerondown=off showcaption=yes fill=yes autosize=no wrapcaption=no shiftcaption=yes tips=no tipsdelay=no tipstimeout=no style=standard gutters=(0,0,0,0) tiptext="" tipoffsets=(0,0) tipflag=0x01000000 align=center btnclicksnd={ca47efd9,4a5c31d7} >
         <LEGACY clsid=GZWinBtn iid=IGZWinBtn id=0x04120011 area=(248,0,488,30) fillcolor=(204,204,204) caption="Cancel" winflag_visible=yes winflag_enabled=yes winflag_moveable=yes winflag_sizeable=no winflag_sortable=no winflag_pbuff=no winflag_pbufftrans=yes winflag_pbufferase=yes winflag_pbuffvid=no winflag_alphablend=no winflag_acceptfocus=no winflag_mousetrans=no winflag_ignoremouse=no image={46a006b0,144161eb} font=GenButton colorfontnormal=(63,73,103) colorfontdisabled=(102,102,102) colorfonthilited=(63,73,103) colorfontnormalbkg=(0,0,0) colorfontdisabledbkg=(0,0,0) colorfonthilitedbkg=(0,0,0) toggle=off triggerondown=off showcaption=yes fill=yes autosize=no wrapcaption=no shiftcaption=yes tips=no tipsdelay=no tipstimeout=no style=standard gutters=(0,0,0,0) tiptext="" tipoffsets=(0,0) tipflag=0x01000000 align=center btnclicksnd={ca47efd9,4a5c31d7} >
         <LEGACY clsid=GZWinBtn iid=IGZWinBtn id=0x04120012 area=(496,0,736,30) fillcolor=(204,204,204) caption="Default Settings" winflag_visible=yes winflag_enabled=no winflag_moveable=yes winflag_sizeable=no winflag_sortable=no winflag_pbuff=no winflag_pbufftrans=yes winflag_pbufferase=yes winflag_pbuffvid=no winflag_alphablend=no winflag_acceptfocus=no winflag_mousetrans=no winflag_ignoremouse=no image={46a006b0,144161eb} font=GenButton colorfontnormal=(63,73,103) colorfontdisabled=(102,102,102) colorfonthilited=(63,73,103) colorfontnormalbkg=(0,0,0) colorfontdisabledbkg=(0,0,0) colorfonthilitedbkg=(0,0,0) toggle=off triggerondown=off showcaption=yes fill=yes autosize=no wrapcaption=no shiftcaption=yes tips=no tipsdelay=no tipstimeout=no style=standard gutters=(0,0,0,0) tiptext="" tipoffsets=(0,0) tipflag=0x01000000 align=center btnclicksnd={ca47efd9,4a5c31d7} >
      </CHILDREN>
   </CHILDREN>
</CHILDREN>
)script";

		constexpr UIScript SCRIPT = { SCRIPT_INSTANCE, SCRIPT_TEXT };
	}

	//// State

	namespace
	{
		// The toolbar button opens the window with no way to pass the plugin anything, so the
		// window procedure is held here, once per process like the window it runs. Its base
		// class deletes it when the last reference goes (cRZUnknown), so it is made on the
		// heap, and this reference keeps it alive while windows take and drop theirs.
		cRZAutoRefCount<cModOptionsWinProc> winProc;

		bool isInstalled = false;
	}

	//// Public API

	void cModOptionsWinProc::Run(void)
	{
		if (window != nullptr)
		{
			return;
		}

		// Find the app and its windows
		cIGZApp* const gzApplication = RZGetFrameWork()->Application();
		cRZAutoRefCount<cISC4App> sc4Application;
		if (gzApplication == nullptr || !gzApplication->QueryInterface(GZIID_cISC4App, sc4Application.AsPPVoid()))
		{
			LogWarn("The game's app is not up yet, so the Mod Options window was not opened.");
			return;
		}

		cIGZWin* const mainWindow = sc4Application->GetMainWindow();
		cIGZWinMgr* const manager = (mainWindow != nullptr) ? mainWindow->GetWindowManager() : nullptr;
		if (manager == nullptr)
		{
			LogWarn("The game has no window manager yet, so the Mod Options window was not opened.");
			return;
		}

		window = CreateWindowFromUIScript(SCRIPT_INSTANCE, ROOT_ID);
		if (window == nullptr)
		{
			return;
		}

		wasCloseRequested = false;

		// Take its messages
		cRZAutoRefCount<cIGZWinGen> windowGeneric;
		if (window->QueryInterface(GZIID_cIGZWinGen, windowGeneric.AsPPVoid()))
		{
			windowGeneric->SetWinProc(this);
		}

		for (uint32_t const buttonId : BUTTON_IDS)
		{
			TakeMessages(buttonId);
		}

		// Cover the screen with the backdrop and centre the panel on it, as the Play Options
		// window does
		cIGZWin* const parent = window->GetParentWin();
		cIGZWin* const screen = (parent != nullptr) ? parent : mainWindow;
		window->SetSize(screen->GetW(), screen->GetH());

		cIGZWin* const panel = window->GetChildWindowFromID(PANEL_ID);
		if (panel != nullptr)
		{
			panel->GZWinMoveTo((window->GetW() - panel->GetW()) / 2, (window->GetH() - panel->GetH()) / 2);
		}

		// Run it modal as the game runs its own dialogs: paused, with the focus, which goes
		// back where it was after
		PauseForDialog(true);
		cIGZWin* const previousFocus = manager->GZGetFocus();
		manager->GZSetFocus(window);

		LogInfo("Opened the Mod Options window.");
		manager->DoModalWin(window);

		// Take the window down whatever ended the loop, outside its own click: the manager puts
		// off destroying a window while it is busy (0x9DC4AC), as the Graphic Options window
		// found
		if (!wasCloseRequested)
		{
			LogInfo("The Mod Options window's loop ended without Accept or Cancel.");
		}

		if (manager->IsWindowValid(window))
		{
			manager->DestroyWindow(window);
		}

		LogInfo("Closed the Mod Options window.");

		if (previousFocus != nullptr && manager->IsWindowValid(previousFocus))
		{
			manager->GZSetFocus(previousFocus);
		}

		PauseForDialog(false);
		window->Release();
		window = nullptr;
	}

	bool cModOptionsWinProc::DoWinProcMessage(cIGZWin* /* messageWindow */, cGZMessage& message)
	{
		// Nothing is open to act on once the window is gone, nor once it is closing
		if (window == nullptr || wasCloseRequested || message.dwMessageType != cIGZWin::tWinProcMessageTypes::Command || message.dwData1 != BUTTON_CLICKED)
		{
			return false;
		}

		// Accept has nothing to save yet, so both buttons only close the window
		switch (message.dwData2)
		{
		case ACCEPT_BUTTON_ID:
			LogInfo("Mod Options accepted.");
			Close();
			return true;

		case CANCEL_BUTTON_ID:
			LogInfo("Mod Options cancelled.");
			Close();
			return true;

		default:
			return false;
		}
	}

	void cModOptionsWinProc::TakeMessages(uint32_t controlId)
	{
		// A control reports to its notification target, which is not the root by default: a
		// button left alone tells its box, which has no window procedure, and the click is lost
		cIGZWin* const control = window->GetChildWindowFromIDRecursive(controlId);
		if (control == nullptr)
		{
			LogWarn("The Mod Options window has no control 0x%08X.", controlId);
			return;
		}

		control->SetNotificationTarget(window);
	}

	void cModOptionsWinProc::Close(void)
	{
		if (window == nullptr || wasCloseRequested)
		{
			return;
		}

		cIGZWinMgr* const manager = window->GetWindowManager();
		if (manager == nullptr)
		{
			return;
		}

		// The modal loop (0x9DA84F) only ends on a DialogEnd message carrying its window, as a
		// number, which a pointer is in this 32-bit process. It is posted once: a second one
		// would outlive this loop.
		if (window->GetFlag(cIGZWin::WinFlag_Modal))
		{
			manager->GZWinMsgPost(cIGZWin::tWinProcMessageTypes::DialogEnd, static_cast<uint32_t>(reinterpret_cast<uintptr_t>(window)), DIALOG_RESULT);
			wasCloseRequested = true;
		}
	}

	bool InstallModOptionsWindow(void)
	{
		if (isInstalled)
		{
			return true;
		}

		uint16_t const gameVersion = GetGameVersion();
		if (gameVersion != SUPPORTED_GAME_VERSION)
		{
			LogWarn("No Mod Options window: it is only known in version %u, not %u.", SUPPORTED_GAME_VERSION, gameVersion);
			return false;
		}

		if (!AddUIScript(SCRIPT))
		{
			return false;
		}

		// The assignment takes the plugin's reference, and the window procedure starts with none
		winProc = new cModOptionsWinProc();
		isInstalled = true;
		return true;
	}

	void OpenModOptionsWindow(void)
	{
		if (!isInstalled)
		{
			return;
		}

		winProc->Run();
	}
}
