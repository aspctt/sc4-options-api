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

#include "PlayOptionsWindow.h"
#include "GameDialogs.h"
#include "GamePatch.h"
#include "Logger.h"
#include "PlayOptions.h"
#include "SC4Version.h"
#include "UIScripts.h"

#include <cGZMessage.h>
#include <cIGZApp.h>
#include <cIGZFrameWork.h>
#include <cIGZUnknown.h>
#include <cIGZWin.h>
#include <cIGZWinBtn.h>
#include <cIGZWinGen.h>
#include <cIGZWinMgr.h>
#include <cISC4App.h>
#include <cRZAutoRefCount.h>
#include <cRZBaseWinProc.h>
#include <cRZCOMDllDirector.h>
#include <SC4Preferences.h>

#include <stddef.h>
#include <stdint.h>
#include <string.h>

namespace optionsapi
{
	//// Types

	namespace
	{
		/** The window's settings, top to bottom: the stock window's five, then the plugin's three. */
		enum PlaySetting : uint32_t
		{
			PLAY_SETTING_AUTO_GO_TO_DISASTER,
			PLAY_SETTING_EDGE_SCROLLING,
			PLAY_SETTING_AUTO_EDGE_RECONCILIATION,
			PLAY_SETTING_URGENT_ADVICE_DIALOGS,
			PLAY_SETTING_EXPANDED_TOOLTIPS,
			PLAY_SETTING_SKIP_INTRO,
			PLAY_SETTING_PAUSE_WHEN_UNFOCUSED,
			PLAY_SETTING_USE_SYSTEM_CRASH_HANDLER,
			PLAY_SETTING_COUNT,
		};

		/** A setting's checkbox. */
		struct SettingControl
		{
			uint32_t controlId;
			PlaySetting setting;
		};

		// The game's allocator (0x5E55E0), which objects the game deletes itself must come
		// from, as the credits window procedure does when its last reference goes
		using AllocateFunction = void* (__cdecl*)(size_t size);

		// The credits window procedure's constructor (0x76A060, returns the object), the
		// function that builds its window (0x76A2C0, takes 0 as the stock click does, ret 4)
		// and the one that runs it modal (0x769F70). All __thiscall, declared __fastcall with
		// an unused second register, which lays the calls out the same way.
		using ConstructCreditsFunction = void* (__fastcall*)(void* memory, void* edx);
		using BuildCreditsFunction = void (__fastcall*)(void* credits, void* edx, uint32_t windowIndex);
		using RunCreditsFunction = void (__fastcall*)(void* credits, void* edx);

		// The game's helper that posts a command to the app (0x5F98F0), cdecl with the
		// command and five values, all 0 for Reset Tutorials (0x76B4D3)
		using PostCommandFunction = void (__cdecl*)(uint32_t command, uint32_t first, uint32_t second, uint32_t third, uint32_t fourth, uint32_t fifth);

		/**
		 * The window procedure of the plugin's Play Options window, and the window and the
		 * choices in it while it is open.
		 *
		 * The choices are a copy of the saved settings, kept apart from them until Accept, so
		 * Cancel only has to close the window. There is only ever one, made on the heap and
		 * held by the plugin for the life of the process (see the state below).
		 */
		class cPlayOptionsWinProc final : public cRZBaseWinProc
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

			/** Ticks each checkbox whose setting is chosen. */
			void ShowChoices(void);

			/** Lets Reset Tutorials be pressed in the region view alone, as the stock window does. */
			void ShowResetTutorials(void);

			/** Shows the warning before Reset Tutorials in the panel's place, or the panel again. */
			void ShowWarning(bool isShown);

			/** Runs the game's own credits window on top of this one, as the stock Credits does. */
			void ShowCredits(void);

			/** Asks the game to put the tutorial cities back, then closes without saving. */
			void ResetTutorials(void);

			/** Saves and applies the choices, then closes the window. */
			void ApplyAndClose(void);

			/** Ends the modal loop, once. Run takes the window down after the loop returns. */
			void Close(void);

			//// State

			/** The open window, held with a reference while it runs, or null. */
			cIGZWin* window = nullptr;

			/** Whether Accept, Cancel or Reset Tutorials already asked the modal loop to end. */
			bool wasCloseRequested = false;

			/** The app, which owns the preferences, held while the window is open. */
			cRZAutoRefCount<cISC4App> application;

			/** Each setting as the window shows it, indexed by PlaySetting, applied by Accept. */
			bool chosenSettings[PLAY_SETTING_COUNT] = {};
		};
	}

	//// Constants

	namespace
	{
		// The version the addresses below were found in
		constexpr uint16_t SUPPORTED_GAME_VERSION = 641;

		// Slot 5 of the stock window procedure's virtual table (0xAB4B64), which builds the
		// stock window
		constexpr uintptr_t OPEN_SLOT = 0x00AB4B64 + 5 * sizeof(uint32_t);
		constexpr uintptr_t GAME_OPEN = 0x0076AC30;

		// The stock run (0x76AB50), which reads the stock window without checking it is
		// there, unlike Graphic Options' run. Its first instructions, sub esp, 8 then push
		// ebx and push esi, make room for the jump that skips it.
		constexpr uintptr_t GAME_RUN = 0x0076AB50;

		// The credits window, as the stock Credits button opens it (0x76B3AB): a window
		// procedure of 0x10 bytes from the game's allocator, built and run modal
		constexpr uintptr_t GAME_ALLOCATE = 0x005E55E0;
		constexpr uintptr_t GAME_CONSTRUCT_CREDITS = 0x0076A060;
		constexpr uintptr_t GAME_BUILD_CREDITS = 0x0076A2C0;
		constexpr uintptr_t GAME_RUN_CREDITS = 0x00769F70;
		constexpr size_t CREDITS_SIZE = 0x10;

		// The command that puts the tutorial cities back, posted through the game's helper
		// as the stock warning's Accept does (0x76B4D8)
		constexpr uintptr_t GAME_POST_COMMAND = 0x005F98F0;
		constexpr uint32_t RESET_TUTORIALS_COMMAND = 0xAC3B3FA6;

		// The open city, null in the region view, which the stock window checks before it
		// lets Reset Tutorials be pressed (0x76B015)
		constexpr uintptr_t GAME_CITY = 0x00B43CEC;

		// The window's script and windows. The IDs were drawn at random, so that no stock
		// window or other plugin uses them.
		constexpr uint32_t SCRIPT_INSTANCE = 0x5C2B7700;
		constexpr uint32_t ROOT_ID = 0x5C2B7710;
		constexpr uint32_t PANEL_ID = 0x5C2B7711;
		constexpr uint32_t WARNING_ID = 0x5C2B7713;
		constexpr uint32_t WARNING_ACCEPT_BUTTON_ID = 0x5C2B7714;
		constexpr uint32_t WARNING_CANCEL_BUTTON_ID = 0x5C2B7716;
		constexpr uint32_t ACCEPT_BUTTON_ID = 0x5C2B7720;
		constexpr uint32_t CANCEL_BUTTON_ID = 0x5C2B7721;
		constexpr uint32_t RESET_TUTORIALS_BUTTON_ID = 0x5C2B7722;
		constexpr uint32_t CREDITS_BUTTON_ID = 0x5C2B7723;

		// The checkboxes, top to bottom
		constexpr SettingControl CHECKBOXES[] = {
			{ 0x5C2B7740, PLAY_SETTING_AUTO_GO_TO_DISASTER },
			{ 0x5C2B7741, PLAY_SETTING_EDGE_SCROLLING },
			{ 0x5C2B7742, PLAY_SETTING_AUTO_EDGE_RECONCILIATION },
			{ 0x5C2B7743, PLAY_SETTING_URGENT_ADVICE_DIALOGS },
			{ 0x5C2B7744, PLAY_SETTING_EXPANDED_TOOLTIPS },
			{ 0x5C2B7745, PLAY_SETTING_SKIP_INTRO },
			{ 0x5C2B7746, PLAY_SETTING_PAUSE_WHEN_UNFOCUSED },
			{ 0x5C2B7747, PLAY_SETTING_USE_SYSTEM_CRASH_HANDLER },
		};

		// The buttons that report to the window procedure, besides the checkboxes
		constexpr uint32_t BUTTON_IDS[] = { ACCEPT_BUTTON_ID, CANCEL_BUTTON_ID, RESET_TUTORIALS_BUTTON_ID, CREDITS_BUTTON_ID, WARNING_ACCEPT_BUTTON_ID, WARNING_CANCEL_BUTTON_ID };

		// The windows centred on the backdrop
		constexpr uint32_t CENTRED_WINDOW_IDS[] = { PANEL_ID, WARNING_ID };

		// A command message's first value when a button was clicked, with the button's ID
		// as the second (0x76B540)
		constexpr uint32_t BUTTON_CLICKED = 0x287259F6;

		// The result the window ends its modal loop with, as the stock windows do
		constexpr uint32_t DIALOG_RESULT = 1;

		// The window, in the game's UI script language, laid out like the plugin's Graphic
		// Options window and drawn with the game's own art. The root is a backdrop that the
		// window grows to the screen's size, so clicks outside the panel stay in the dialog
		// as with the stock one. The warning beside the panel stays hidden until Reset
		// Tutorials needs it.
		//
		// Controls in the boxes draw into their box's buffer, as the stock window's do; a
		// control placed straight on a GZWinGen would need a buffer of its own.
		constexpr char SCRIPT_TEXT[] =
			R"script(# SC4 Options API: Play Options
<LEGACY clsid=GZWinGen iid=IGZWinGen id=0x5c2b7710 area=(0,0,800,600) fillcolor=(0,0,0) winflag_visible=yes winflag_enabled=yes winflag_moveable=no winflag_sizeable=yes winflag_sortable=no winflag_pbuff=no winflag_pbufftrans=yes winflag_pbufferase=yes winflag_pbuffvid=no winflag_alphablend=yes winflag_acceptfocus=yes winflag_mousetrans=no winflag_ignoremouse=no blttype=tiled userdata=0 moveable=no sizeable=no defaultkeys=yes titlebar=no fill=no outline=no paint=yes sidebar=no gutters=(0,0) >
<CHILDREN>
   <LEGACY clsid=GZWinGen iid=IGZWinGen id=0x5c2b7711 area=(0,0,360,339) fillcolor=(204,204,204) winflag_visible=yes winflag_enabled=yes winflag_moveable=yes winflag_sizeable=no winflag_sortable=yes winflag_pbuff=no winflag_pbufftrans=yes winflag_pbufferase=yes winflag_pbuffvid=no winflag_alphablend=yes winflag_acceptfocus=yes winflag_mousetrans=no winflag_ignoremouse=no image={46a006b0,144161ee} blttype=edge userdata=0 moveable=yes sizeable=no defaultkeys=no titlebar=no fill=yes outline=no paint=yes sidebar=no gutters=(64,64) >
   <CHILDREN>
      <LEGACY clsid=GZWinBMP iid=IGZWinBMP area=(12,7,348,33) fillcolor=(0,0,0) winflag_visible=yes winflag_enabled=yes winflag_moveable=yes winflag_sizeable=no winflag_sortable=no winflag_pbuff=yes winflag_pbufftrans=yes winflag_pbufferase=yes winflag_pbuffvid=no winflag_alphablend=no winflag_acceptfocus=yes winflag_mousetrans=no winflag_ignoremouse=yes image={1abe787d,144161e4} imagerect=(12,12,78,78) notify=no transparentbkg=no edgeimage=yes >
      <CHILDREN>
         <LEGACY clsid=GZWinText iid=IGZWinText area=(0,0,336,27) fillcolor=(0,0,0) caption="Play Options" winflag_visible=yes winflag_enabled=yes winflag_moveable=yes winflag_sizeable=no winflag_sortable=no winflag_pbuff=no winflag_pbufftrans=yes winflag_pbufferase=yes winflag_pbuffvid=no winflag_alphablend=no winflag_acceptfocus=yes winflag_mousetrans=no winflag_ignoremouse=yes font=GenHeader align=lefttop notify=no wrapped=no opaque=no forecolor=(63,73,103) bkgcolor=(0,0,0) gutters=(2,2) textoffsets=(0,0) >
      </CHILDREN>
      <LEGACY clsid=GZWinBMP iid=IGZWinBMP area=(15,37,345,295) fillcolor=(0,0,0) winflag_visible=yes winflag_enabled=yes winflag_moveable=yes winflag_sizeable=no winflag_sortable=no winflag_pbuff=yes winflag_pbufftrans=yes winflag_pbufferase=yes winflag_pbuffvid=no winflag_alphablend=no winflag_acceptfocus=yes winflag_mousetrans=no winflag_ignoremouse=no image={1abe787d,144161ee} imagerect=(22,35,180,180) notify=no transparentbkg=no edgeimage=yes >
      <CHILDREN>
         <LEGACY clsid=GZWinBtn iid=IGZWinBtn id=0x5c2b7740 area=(8,6,24,22) fillcolor=(204,204,204) winflag_visible=yes winflag_enabled=yes winflag_moveable=yes winflag_sizeable=no winflag_sortable=no winflag_pbuff=yes winflag_pbufftrans=yes winflag_pbufferase=yes winflag_pbuffvid=no winflag_alphablend=no winflag_acceptfocus=yes winflag_mousetrans=no winflag_ignoremouse=no image={46a006b0,14416245} toggle=off triggerondown=off showcaption=no fill=yes autosize=no wrapcaption=no shiftcaption=no tips=no tipsdelay=no tipstimeout=no style=radiocheck gutters=(0,0,0,0) tiptext="" tipoffsets=(0,0) tipflag=0x01000000 align=center btnclicksnd={ca4d1943,2a5c322b} >
         <LEGACY clsid=GZWinText iid=IGZWinText area=(29,4,323,25) fillcolor=(0,0,0) caption="Auto Go To Disaster" winflag_visible=yes winflag_enabled=yes winflag_moveable=yes winflag_sizeable=no winflag_sortable=no winflag_pbuff=no winflag_pbufftrans=yes winflag_pbufferase=yes winflag_pbuffvid=no winflag_alphablend=no winflag_acceptfocus=yes winflag_mousetrans=no winflag_ignoremouse=yes font=GenBodyMedium align=lefttop notify=no wrapped=no opaque=no forecolor=(63,73,103) bkgcolor=(0,0,0) gutters=(2,2) textoffsets=(0,0) >
         <LEGACY clsid=GZWinBtn iid=IGZWinBtn id=0x5c2b7741 area=(8,26,24,42) fillcolor=(204,204,204) winflag_visible=yes winflag_enabled=yes winflag_moveable=yes winflag_sizeable=no winflag_sortable=no winflag_pbuff=yes winflag_pbufftrans=yes winflag_pbufferase=yes winflag_pbuffvid=no winflag_alphablend=no winflag_acceptfocus=yes winflag_mousetrans=no winflag_ignoremouse=no image={46a006b0,14416245} toggle=off triggerondown=off showcaption=no fill=yes autosize=no wrapcaption=no shiftcaption=no tips=no tipsdelay=no tipstimeout=no style=radiocheck gutters=(0,0,0,0) tiptext="" tipoffsets=(0,0) tipflag=0x01000000 align=center btnclicksnd={ca4d1943,2a5c322b} >
         <LEGACY clsid=GZWinText iid=IGZWinText area=(29,24,323,45) fillcolor=(0,0,0) caption="Edge Scrolling" winflag_visible=yes winflag_enabled=yes winflag_moveable=yes winflag_sizeable=no winflag_sortable=no winflag_pbuff=no winflag_pbufftrans=yes winflag_pbufferase=yes winflag_pbuffvid=no winflag_alphablend=no winflag_acceptfocus=yes winflag_mousetrans=no winflag_ignoremouse=yes font=GenBodyMedium align=lefttop notify=no wrapped=no opaque=no forecolor=(63,73,103) bkgcolor=(0,0,0) gutters=(2,2) textoffsets=(0,0) >
         <LEGACY clsid=GZWinBtn iid=IGZWinBtn id=0x5c2b7742 area=(8,46,24,62) fillcolor=(204,204,204) winflag_visible=yes winflag_enabled=yes winflag_moveable=yes winflag_sizeable=no winflag_sortable=no winflag_pbuff=yes winflag_pbufftrans=yes winflag_pbufferase=yes winflag_pbuffvid=no winflag_alphablend=no winflag_acceptfocus=yes winflag_mousetrans=no winflag_ignoremouse=no image={46a006b0,14416245} toggle=off triggerondown=off showcaption=no fill=yes autosize=no wrapcaption=no shiftcaption=no tips=no tipsdelay=no tipstimeout=no style=radiocheck gutters=(0,0,0,0) tiptext="" tipoffsets=(0,0) tipflag=0x01000000 align=center btnclicksnd={ca4d1943,2a5c322b} >
         <LEGACY clsid=GZWinText iid=IGZWinText area=(29,44,323,65) fillcolor=(0,0,0) caption="Auto Edge Reconciliation" winflag_visible=yes winflag_enabled=yes winflag_moveable=yes winflag_sizeable=no winflag_sortable=no winflag_pbuff=no winflag_pbufftrans=yes winflag_pbufferase=yes winflag_pbuffvid=no winflag_alphablend=no winflag_acceptfocus=yes winflag_mousetrans=no winflag_ignoremouse=yes font=GenBodyMedium align=lefttop notify=no wrapped=no opaque=no forecolor=(63,73,103) bkgcolor=(0,0,0) gutters=(2,2) textoffsets=(0,0) >
         <LEGACY clsid=GZWinBtn iid=IGZWinBtn id=0x5c2b7743 area=(8,66,24,82) fillcolor=(204,204,204) winflag_visible=yes winflag_enabled=yes winflag_moveable=yes winflag_sizeable=no winflag_sortable=no winflag_pbuff=yes winflag_pbufftrans=yes winflag_pbufferase=yes winflag_pbuffvid=no winflag_alphablend=no winflag_acceptfocus=yes winflag_mousetrans=no winflag_ignoremouse=no image={46a006b0,14416245} toggle=off triggerondown=off showcaption=no fill=yes autosize=no wrapcaption=no shiftcaption=no tips=no tipsdelay=no tipstimeout=no style=radiocheck gutters=(0,0,0,0) tiptext="" tipoffsets=(0,0) tipflag=0x01000000 align=center btnclicksnd={ca4d1943,2a5c322b} >
         <LEGACY clsid=GZWinText iid=IGZWinText area=(29,64,323,85) fillcolor=(0,0,0) caption="Urgent Advice Dialogs" winflag_visible=yes winflag_enabled=yes winflag_moveable=yes winflag_sizeable=no winflag_sortable=no winflag_pbuff=no winflag_pbufftrans=yes winflag_pbufferase=yes winflag_pbuffvid=no winflag_alphablend=no winflag_acceptfocus=yes winflag_mousetrans=no winflag_ignoremouse=yes font=GenBodyMedium align=lefttop notify=no wrapped=no opaque=no forecolor=(63,73,103) bkgcolor=(0,0,0) gutters=(2,2) textoffsets=(0,0) >
         <LEGACY clsid=GZWinBtn iid=IGZWinBtn id=0x5c2b7744 area=(8,86,24,102) fillcolor=(204,204,204) winflag_visible=yes winflag_enabled=yes winflag_moveable=yes winflag_sizeable=no winflag_sortable=no winflag_pbuff=yes winflag_pbufftrans=yes winflag_pbufferase=yes winflag_pbuffvid=no winflag_alphablend=no winflag_acceptfocus=yes winflag_mousetrans=no winflag_ignoremouse=no image={46a006b0,14416245} toggle=off triggerondown=off showcaption=no fill=yes autosize=no wrapcaption=no shiftcaption=no tips=no tipsdelay=no tipstimeout=no style=radiocheck gutters=(0,0,0,0) tiptext="" tipoffsets=(0,0) tipflag=0x01000000 align=center btnclicksnd={ca4d1943,2a5c322b} >
         <LEGACY clsid=GZWinText iid=IGZWinText area=(29,84,323,105) fillcolor=(0,0,0) caption="Expanded Tooltips" winflag_visible=yes winflag_enabled=yes winflag_moveable=yes winflag_sizeable=no winflag_sortable=no winflag_pbuff=no winflag_pbufftrans=yes winflag_pbufferase=yes winflag_pbuffvid=no winflag_alphablend=no winflag_acceptfocus=yes winflag_mousetrans=no winflag_ignoremouse=yes font=GenBodyMedium align=lefttop notify=no wrapped=no opaque=no forecolor=(63,73,103) bkgcolor=(0,0,0) gutters=(2,2) textoffsets=(0,0) >
         <LEGACY clsid=GZWinFlatRect iid=IGZWinFlatRect area=(9,110,321,111) fillcolor=(0,0,0) winflag_visible=yes winflag_enabled=yes winflag_moveable=yes winflag_sizeable=no winflag_sortable=no winflag_pbuff=yes winflag_pbufftrans=yes winflag_pbufferase=yes winflag_pbuffvid=no winflag_alphablend=no winflag_acceptfocus=yes winflag_mousetrans=no winflag_ignoremouse=no colorleft=(0,0,0) colortop=(0,0,0) colorright=(0,0,0) colorbottom=(0,0,0) >
         <LEGACY clsid=GZWinBtn iid=IGZWinBtn id=0x5c2b7745 area=(8,114,24,130) fillcolor=(204,204,204) winflag_visible=yes winflag_enabled=yes winflag_moveable=yes winflag_sizeable=no winflag_sortable=no winflag_pbuff=yes winflag_pbufftrans=yes winflag_pbufferase=yes winflag_pbuffvid=no winflag_alphablend=no winflag_acceptfocus=yes winflag_mousetrans=no winflag_ignoremouse=no image={46a006b0,14416245} toggle=off triggerondown=off showcaption=no fill=yes autosize=no wrapcaption=no shiftcaption=no tips=no tipsdelay=no tipstimeout=no style=radiocheck gutters=(0,0,0,0) tiptext="" tipoffsets=(0,0) tipflag=0x01000000 align=center btnclicksnd={ca4d1943,2a5c322b} >
         <LEGACY clsid=GZWinText iid=IGZWinText area=(29,112,323,133) fillcolor=(0,0,0) caption="Skip Intro Videos" winflag_visible=yes winflag_enabled=yes winflag_moveable=yes winflag_sizeable=no winflag_sortable=no winflag_pbuff=no winflag_pbufftrans=yes winflag_pbufferase=yes winflag_pbuffvid=no winflag_alphablend=no winflag_acceptfocus=yes winflag_mousetrans=no winflag_ignoremouse=yes font=GenBodyMedium align=lefttop notify=no wrapped=no opaque=no forecolor=(63,73,103) bkgcolor=(0,0,0) gutters=(2,2) textoffsets=(0,0) >
         <LEGACY clsid=GZWinBtn iid=IGZWinBtn id=0x5c2b7746 area=(8,134,24,150) fillcolor=(204,204,204) winflag_visible=yes winflag_enabled=yes winflag_moveable=yes winflag_sizeable=no winflag_sortable=no winflag_pbuff=yes winflag_pbufftrans=yes winflag_pbufferase=yes winflag_pbuffvid=no winflag_alphablend=no winflag_acceptfocus=yes winflag_mousetrans=no winflag_ignoremouse=no image={46a006b0,14416245} toggle=off triggerondown=off showcaption=no fill=yes autosize=no wrapcaption=no shiftcaption=no tips=no tipsdelay=no tipstimeout=no style=radiocheck gutters=(0,0,0,0) tiptext="" tipoffsets=(0,0) tipflag=0x01000000 align=center btnclicksnd={ca4d1943,2a5c322b} >
         <LEGACY clsid=GZWinText iid=IGZWinText area=(29,132,323,153) fillcolor=(0,0,0) caption="Pause When Unfocused" winflag_visible=yes winflag_enabled=yes winflag_moveable=yes winflag_sizeable=no winflag_sortable=no winflag_pbuff=no winflag_pbufftrans=yes winflag_pbufferase=yes winflag_pbuffvid=no winflag_alphablend=no winflag_acceptfocus=yes winflag_mousetrans=no winflag_ignoremouse=yes font=GenBodyMedium align=lefttop notify=no wrapped=no opaque=no forecolor=(63,73,103) bkgcolor=(0,0,0) gutters=(2,2) textoffsets=(0,0) >
)script"
			R"script(         <LEGACY clsid=GZWinBtn iid=IGZWinBtn id=0x5c2b7747 area=(8,154,24,170) fillcolor=(204,204,204) winflag_visible=yes winflag_enabled=yes winflag_moveable=yes winflag_sizeable=no winflag_sortable=no winflag_pbuff=yes winflag_pbufftrans=yes winflag_pbufferase=yes winflag_pbuffvid=no winflag_alphablend=no winflag_acceptfocus=yes winflag_mousetrans=no winflag_ignoremouse=no image={46a006b0,14416245} toggle=off triggerondown=off showcaption=no fill=yes autosize=no wrapcaption=no shiftcaption=no tips=no tipsdelay=no tipstimeout=no style=radiocheck gutters=(0,0,0,0) tiptext="" tipoffsets=(0,0) tipflag=0x01000000 align=center btnclicksnd={ca4d1943,2a5c322b} >
         <LEGACY clsid=GZWinText iid=IGZWinText area=(29,152,323,173) fillcolor=(0,0,0) caption="Use OS' Crash Handler" winflag_visible=yes winflag_enabled=yes winflag_moveable=yes winflag_sizeable=no winflag_sortable=no winflag_pbuff=no winflag_pbufftrans=yes winflag_pbufferase=yes winflag_pbuffvid=no winflag_alphablend=no winflag_acceptfocus=yes winflag_mousetrans=no winflag_ignoremouse=yes font=GenBodyMedium align=lefttop notify=no wrapped=no opaque=no forecolor=(63,73,103) bkgcolor=(0,0,0) gutters=(2,2) textoffsets=(0,0) >
         <LEGACY clsid=GZWinFlatRect iid=IGZWinFlatRect area=(9,178,321,179) fillcolor=(0,0,0) winflag_visible=yes winflag_enabled=yes winflag_moveable=yes winflag_sizeable=no winflag_sortable=no winflag_pbuff=yes winflag_pbufftrans=yes winflag_pbufferase=yes winflag_pbuffvid=no winflag_alphablend=no winflag_acceptfocus=yes winflag_mousetrans=no winflag_ignoremouse=no colorleft=(0,0,0) colortop=(0,0,0) colorright=(0,0,0) colorbottom=(0,0,0) >
         <LEGACY clsid=GZWinBtn iid=IGZWinBtn id=0x5c2b7722 area=(8,186,322,216) fillcolor=(204,204,204) caption="Reset Tutorials" winflag_visible=yes winflag_enabled=yes winflag_moveable=yes winflag_sizeable=no winflag_sortable=no winflag_pbuff=no winflag_pbufftrans=yes winflag_pbufferase=yes winflag_pbuffvid=no winflag_alphablend=no winflag_acceptfocus=yes winflag_mousetrans=no winflag_ignoremouse=no image={46a006b0,144161eb} font=GenButton colorfontnormal=(63,73,103) colorfontdisabled=(102,102,102) colorfonthilited=(63,73,103) colorfontnormalbkg=(0,0,0) colorfontdisabledbkg=(0,0,0) colorfonthilitedbkg=(0,0,0) toggle=off triggerondown=off showcaption=yes fill=yes autosize=no wrapcaption=no shiftcaption=yes tips=yes tipsdelay=no tipstimeout=no style=standard gutters=(0,0,0,0) tiptext="Puts the tutorial cities back in Maxisland. Only in the region view." tipoffsets=(0,0) tipflag=0x01000000 align=center btnclicksnd={ca47efd9,4a5c31d7} >
         <LEGACY clsid=GZWinBtn iid=IGZWinBtn id=0x5c2b7723 area=(8,220,322,250) fillcolor=(204,204,204) caption="Credits" winflag_visible=yes winflag_enabled=yes winflag_moveable=yes winflag_sizeable=no winflag_sortable=no winflag_pbuff=no winflag_pbufftrans=yes winflag_pbufferase=yes winflag_pbuffvid=no winflag_alphablend=no winflag_acceptfocus=yes winflag_mousetrans=no winflag_ignoremouse=no image={46a006b0,144161eb} font=GenButton colorfontnormal=(63,73,103) colorfontdisabled=(102,102,102) colorfonthilited=(63,73,103) colorfontnormalbkg=(0,0,0) colorfontdisabledbkg=(0,0,0) colorfonthilitedbkg=(0,0,0) toggle=off triggerondown=off showcaption=yes fill=yes autosize=no wrapcaption=no shiftcaption=yes tips=no tipsdelay=no tipstimeout=no style=standard gutters=(0,0,0,0) tiptext="" tipoffsets=(0,0) tipflag=0x01000000 align=center btnclicksnd={ca47efd9,4a5c31d7} >
      </CHILDREN>
      <LEGACY clsid=GZWinFlatRect iid=IGZWinFlatRect area=(9,301,351,331) fillcolor=(156,178,194) winflag_visible=yes winflag_enabled=yes winflag_moveable=yes winflag_sizeable=no winflag_sortable=no winflag_pbuff=yes winflag_pbufftrans=yes winflag_pbufferase=yes winflag_pbuffvid=no winflag_alphablend=yes winflag_acceptfocus=yes winflag_mousetrans=no winflag_ignoremouse=no colorleft=(0,0,0) colortop=(0,0,0) colorright=(0,0,0) colorbottom=(0,0,0) style=nofill >
      <CHILDREN>
         <LEGACY clsid=GZWinBtn iid=IGZWinBtn id=0x5c2b7720 area=(0,0,170,30) fillcolor=(204,204,204) caption="Accept" winflag_visible=yes winflag_enabled=yes winflag_moveable=yes winflag_sizeable=no winflag_sortable=no winflag_pbuff=no winflag_pbufftrans=yes winflag_pbufferase=yes winflag_pbuffvid=no winflag_alphablend=no winflag_acceptfocus=yes winflag_mousetrans=no winflag_ignoremouse=no image={46a006b0,144161eb} font=GenButton colorfontnormal=(63,73,103) colorfontdisabled=(102,102,102) colorfonthilited=(63,73,103) colorfontnormalbkg=(0,0,0) colorfontdisabledbkg=(0,0,0) colorfonthilitedbkg=(0,0,0) toggle=off triggerondown=off showcaption=yes fill=yes autosize=no wrapcaption=no shiftcaption=yes tips=no tipsdelay=no tipstimeout=no style=standard gutters=(0,0,0,0) tiptext="" tipoffsets=(0,0) tipflag=0x01000000 align=center btnclicksnd={ca47efd9,4a5c31d7} >
         <LEGACY clsid=GZWinBtn iid=IGZWinBtn id=0x5c2b7721 area=(172,0,342,30) fillcolor=(204,204,204) caption="Cancel" winflag_visible=yes winflag_enabled=yes winflag_moveable=yes winflag_sizeable=no winflag_sortable=no winflag_pbuff=no winflag_pbufftrans=yes winflag_pbufferase=yes winflag_pbuffvid=no winflag_alphablend=no winflag_acceptfocus=yes winflag_mousetrans=no winflag_ignoremouse=no image={46a006b0,144161eb} font=GenButton colorfontnormal=(63,73,103) colorfontdisabled=(102,102,102) colorfonthilited=(63,73,103) colorfontnormalbkg=(0,0,0) colorfontdisabledbkg=(0,0,0) colorfonthilitedbkg=(0,0,0) toggle=off triggerondown=off showcaption=yes fill=yes autosize=no wrapcaption=no shiftcaption=yes tips=no tipsdelay=no tipstimeout=no style=standard gutters=(0,0,0,0) tiptext="" tipoffsets=(0,0) tipflag=0x01000000 align=center btnclicksnd={ca47efd9,4a5c31d7} >
      </CHILDREN>
   </CHILDREN>
   <LEGACY clsid=GZWinGen iid=IGZWinGen id=0x5c2b7713 area=(0,0,300,128) fillcolor=(204,204,204) winflag_visible=no winflag_enabled=yes winflag_moveable=yes winflag_sizeable=no winflag_sortable=yes winflag_pbuff=no winflag_pbufftrans=yes winflag_pbufferase=yes winflag_pbuffvid=no winflag_alphablend=yes winflag_acceptfocus=yes winflag_mousetrans=no winflag_ignoremouse=no image={1abe787d,14416240} blttype=edge userdata=0 moveable=yes sizeable=no defaultkeys=no titlebar=no fill=yes outline=no paint=yes sidebar=no gutters=(64,64) >
   <CHILDREN>
      <LEGACY clsid=GZWinBMP iid=IGZWinBMP area=(17,12,283,86) fillcolor=(0,0,0) winflag_visible=yes winflag_enabled=yes winflag_moveable=yes winflag_sizeable=no winflag_sortable=no winflag_pbuff=yes winflag_pbufftrans=yes winflag_pbufferase=yes winflag_pbuffvid=no winflag_alphablend=no winflag_acceptfocus=yes winflag_mousetrans=no winflag_ignoremouse=yes image={1abe787d,14416240} imagerect=(12,32,180,180) notify=no transparentbkg=no edgeimage=yes >
      <CHILDREN>
         <LEGACY clsid=GZWinText iid=IGZWinText id=0x5c2b7715 area=(0,0,266,74) fillcolor=(0,0,0) caption="Reset Tutorials puts the tutorial cities back in Maxisland and deletes any city in their place." winflag_visible=yes winflag_enabled=yes winflag_moveable=yes winflag_sizeable=no winflag_sortable=no winflag_pbuff=no winflag_pbufftrans=yes winflag_pbufferase=yes winflag_pbuffvid=no winflag_alphablend=no winflag_acceptfocus=yes winflag_mousetrans=no winflag_ignoremouse=yes font=GenBodyMedium align=lefttop notify=no wrapped=yes opaque=no forecolor=(63,73,103) bkgcolor=(0,0,0) gutters=(2,2) textoffsets=(0,0) >
      </CHILDREN>
      <LEGACY clsid=GZWinFlatRect iid=IGZWinFlatRect area=(9,90,147,120) fillcolor=(156,178,194) winflag_visible=yes winflag_enabled=yes winflag_moveable=yes winflag_sizeable=no winflag_sortable=no winflag_pbuff=yes winflag_pbufftrans=yes winflag_pbufferase=yes winflag_pbuffvid=no winflag_alphablend=yes winflag_acceptfocus=yes winflag_mousetrans=no winflag_ignoremouse=no colorleft=(0,0,0) colortop=(0,0,0) colorright=(0,0,0) colorbottom=(0,0,0) style=nofill >
      <CHILDREN>
         <LEGACY clsid=GZWinBtn iid=IGZWinBtn id=0x5c2b7714 area=(0,0,138,30) fillcolor=(204,204,204) caption="Accept" winflag_visible=yes winflag_enabled=yes winflag_moveable=yes winflag_sizeable=no winflag_sortable=no winflag_pbuff=no winflag_pbufftrans=yes winflag_pbufferase=yes winflag_pbuffvid=no winflag_alphablend=no winflag_acceptfocus=yes winflag_mousetrans=no winflag_ignoremouse=no image={46a006b0,144161eb} font=GenButton colorfontnormal=(63,73,103) colorfontdisabled=(102,102,102) colorfonthilited=(63,73,103) colorfontnormalbkg=(0,0,0) colorfontdisabledbkg=(0,0,0) colorfonthilitedbkg=(0,0,0) toggle=off triggerondown=off showcaption=yes fill=yes autosize=no wrapcaption=no shiftcaption=yes tips=no tipsdelay=no tipstimeout=no style=standard gutters=(0,0,0,0) tiptext="" tipoffsets=(0,0) tipflag=0x01000000 align=center btnclicksnd={ca47efd9,4a5c31d7} >
      </CHILDREN>
      <LEGACY clsid=GZWinFlatRect iid=IGZWinFlatRect area=(153,90,291,120) fillcolor=(156,178,194) winflag_visible=yes winflag_enabled=yes winflag_moveable=yes winflag_sizeable=no winflag_sortable=no winflag_pbuff=yes winflag_pbufftrans=yes winflag_pbufferase=yes winflag_pbuffvid=no winflag_alphablend=yes winflag_acceptfocus=yes winflag_mousetrans=no winflag_ignoremouse=no colorleft=(0,0,0) colortop=(0,0,0) colorright=(0,0,0) colorbottom=(0,0,0) style=nofill >
      <CHILDREN>
         <LEGACY clsid=GZWinBtn iid=IGZWinBtn id=0x5c2b7716 area=(0,0,138,30) fillcolor=(204,204,204) caption="Cancel" winflag_visible=yes winflag_enabled=yes winflag_moveable=yes winflag_sizeable=no winflag_sortable=no winflag_pbuff=no winflag_pbufftrans=yes winflag_pbufferase=yes winflag_pbuffvid=no winflag_alphablend=no winflag_acceptfocus=yes winflag_mousetrans=no winflag_ignoremouse=no image={46a006b0,144161eb} font=GenButton colorfontnormal=(63,73,103) colorfontdisabled=(102,102,102) colorfonthilited=(63,73,103) colorfontnormalbkg=(0,0,0) colorfontdisabledbkg=(0,0,0) colorfonthilitedbkg=(0,0,0) toggle=off triggerondown=off showcaption=yes fill=yes autosize=no wrapcaption=no shiftcaption=yes tips=no tipsdelay=no tipstimeout=no style=standard gutters=(0,0,0,0) tiptext="" tipoffsets=(0,0) tipflag=0x01000000 align=center btnclicksnd={ca47efd9,4a5c31d7} >
      </CHILDREN>
   </CHILDREN>
</CHILDREN>
)script"
			;

		constexpr UIScript SCRIPT = { SCRIPT_INSTANCE, SCRIPT_TEXT };
	}

	//// State

	namespace
	{
		// The game calls the replaced slot with no way to pass the plugin anything, so the
		// window procedure is held here, once per process like the window it runs. Its base
		// class deletes it when the last reference goes (cRZUnknown), so it is made on the
		// heap, and this reference keeps it alive while windows take and drop theirs.
		cRZAutoRefCount<cPlayOptionsWinProc> winProc;

		GamePatch openPatch;
		GamePatch runPatch;
		bool isInstalled = false;
	}

	//// Private Functions

	namespace
	{
		/**
		 * The byte in the game's preferences behind one of the stock window's settings, or
		 * null for the plugin's own. Four are the game options' bytes, in another order than
		 * the rows, and Auto Edge Reconciliation is one of the app's (0x76AE81).
		 */
		uint8_t* StockSettingByte(SC4Preferences& preferences, PlaySetting setting)
		{
			switch (setting)
			{
			case PLAY_SETTING_AUTO_GO_TO_DISASTER:
				return &preferences.gameOptionPreferences.field0_0x0;

			case PLAY_SETTING_EDGE_SCROLLING:
				return &preferences.gameOptionPreferences.field1_0x1;

			case PLAY_SETTING_AUTO_EDGE_RECONCILIATION:
				return &preferences.appPreferences.field3_0x48;

			case PLAY_SETTING_URGENT_ADVICE_DIALOGS:
				return &preferences.gameOptionPreferences.field3_0x3;

			case PLAY_SETTING_EXPANDED_TOOLTIPS:
				return &preferences.gameOptionPreferences.field2_0x2;

			default:
				return nullptr;
			}
		}

		/** Whether a city is open, so the game is not in the region view. */
		bool IsCityOpen(void)
		{
			// The game's own global, a pointer that is null while no city is open, read from
			// its fixed address in the image
			uintptr_t city = 0;
			memcpy(&city, ResolveGameAddress(GAME_CITY), sizeof(city));
			return city != 0;
		}

		/**
		 * Stands in for slot 5 of the stock window procedure (0x76AC30), which builds the
		 * stock window. It runs the plugin's window instead and leaves the stock procedure
		 * without one.
		 *
		 * The game calls it as a member function, with the stock procedure in ecx and one
		 * argument on the stack for the callee to pop; __fastcall with an unused edx has the
		 * same layout. Both callers ignore the result (0x7AFCD6, 0x7F2C56).
		 */
		uint32_t __fastcall OnOpen(void* /* stockWinProc */, void* /* edx */, uint32_t /* windowIndex */)
		{
			winProc->Run();
			return 1;
		}

		/**
		 * Stands in for the stock run (0x76AB50), which would read the window the stock
		 * procedure no longer has. The plugin's window already ran and closed in OnOpen, so
		 * there is nothing left to run. A member function with no arguments, as above.
		 */
		void __fastcall OnRun(void* /* stockWinProc */, void* /* edx */)
		{
		}
	}

	//// Public API

	void cPlayOptionsWinProc::Run(void)
	{
		if (window != nullptr)
		{
			return;
		}

		// Find the app, its preferences and its windows
		cIGZApp* const gzApplication = RZGetFrameWork()->Application();
		cRZAutoRefCount<cISC4App> sc4Application;
		if (gzApplication == nullptr || !gzApplication->QueryInterface(GZIID_cISC4App, sc4Application.AsPPVoid()))
		{
			LogWarn("The game's app is not up yet, so the Play Options window was not opened.");
			return;
		}

		SC4Preferences* const preferences = sc4Application->GetPreferences();
		cIGZWin* const mainWindow = sc4Application->GetMainWindow();
		cIGZWinMgr* const manager = (mainWindow != nullptr) ? mainWindow->GetWindowManager() : nullptr;
		if (preferences == nullptr || manager == nullptr)
		{
			LogWarn("The game has no preferences or window manager yet, so the Play Options window was not opened.");
			return;
		}

		window = CreateWindowFromUIScript(SCRIPT_INSTANCE, ROOT_ID);
		if (window == nullptr)
		{
			return;
		}

		application = sc4Application;
		wasCloseRequested = false;

		// Start from the saved settings: the game's bytes, which it saves as 0 and 1, and the
		// plugin's own
		for (SettingControl const& checkbox : CHECKBOXES)
		{
			uint8_t const* const stockByte = StockSettingByte(*preferences, checkbox.setting);
			if (stockByte != nullptr)
			{
				chosenSettings[checkbox.setting] = *stockByte != 0;
			}
		}

		PlayChoices const savedChoices = GetPlayChoices();
		chosenSettings[PLAY_SETTING_SKIP_INTRO] = savedChoices.shouldSkipIntro;
		chosenSettings[PLAY_SETTING_PAUSE_WHEN_UNFOCUSED] = savedChoices.shouldPauseWhenUnfocused;
		chosenSettings[PLAY_SETTING_USE_SYSTEM_CRASH_HANDLER] = savedChoices.shouldUseSystemCrashHandler;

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

		for (SettingControl const& checkbox : CHECKBOXES)
		{
			TakeMessages(checkbox.controlId);
		}

		ShowChoices();
		ShowResetTutorials();

		// Cover the screen with the backdrop, as the stock window does with its parent's size
		// (0x76AC30), and centre the panel and the warning on it
		cIGZWin* const parent = window->GetParentWin();
		cIGZWin* const screen = (parent != nullptr) ? parent : mainWindow;
		window->SetSize(screen->GetW(), screen->GetH());

		for (uint32_t const childId : CENTRED_WINDOW_IDS)
		{
			cIGZWin* const child = window->GetChildWindowFromID(childId);
			if (child != nullptr)
			{
				child->GZWinMoveTo((window->GetW() - child->GetW()) / 2, (window->GetH() - child->GetH()) / 2);
			}
		}

		// Run it modal as the game runs its own dialogs (0x76AB50): paused, with the focus,
		// which goes back where it was after
		PauseForDialog(true);
		cIGZWin* const previousFocus = manager->GZGetFocus();
		manager->GZSetFocus(window);

		LogInfo("Opened the Play Options window.");
		manager->DoModalWin(window);

		// Take the window down whatever ended the loop, outside its own click: the manager
		// puts off destroying a window while it is busy (0x9DC4AC), as the Graphic Options
		// window found
		if (!wasCloseRequested)
		{
			LogInfo("The Play Options window's loop ended without Accept or Cancel.");
		}

		if (manager->IsWindowValid(window))
		{
			manager->DestroyWindow(window);
		}

		LogInfo("Closed the Play Options window.");

		if (previousFocus != nullptr && manager->IsWindowValid(previousFocus))
		{
			manager->GZSetFocus(previousFocus);
		}

		PauseForDialog(false);

		window->Release();
		window = nullptr;
		application = nullptr;
	}

	bool cPlayOptionsWinProc::DoWinProcMessage(cIGZWin* /* messageWindow */, cGZMessage& message)
	{
		// Nothing is open to act on once the window is gone, nor once it is closing: a click
		// that slips in after Accept would save everything twice
		if (window == nullptr || wasCloseRequested || message.dwMessageType != cIGZWin::tWinProcMessageTypes::Command || message.dwData1 != BUTTON_CLICKED)
		{
			return false;
		}

		uint32_t const controlId = message.dwData2;
		LogDebug("Play Options window: click from 0x%08X with 0x%08X.", controlId, message.dwData3);

		// A checkbox was clicked. They are set up not to toggle themselves, so a click only
		// changes the choice and ShowChoices shows it.
		for (SettingControl const& checkbox : CHECKBOXES)
		{
			if (checkbox.controlId == controlId)
			{
				chosenSettings[checkbox.setting] = !chosenSettings[checkbox.setting];
				ShowChoices();
				return true;
			}
		}

		// A button was clicked
		switch (controlId)
		{
		case ACCEPT_BUTTON_ID:
			ApplyAndClose();
			return true;

		case CANCEL_BUTTON_ID:
			LogInfo("Play Options cancelled.");
			Close();
			return true;

		case RESET_TUTORIALS_BUTTON_ID:
			ShowWarning(true);
			return true;

		case WARNING_ACCEPT_BUTTON_ID:
			ResetTutorials();
			return true;

		case WARNING_CANCEL_BUTTON_ID:
			ShowWarning(false);
			return true;

		case CREDITS_BUTTON_ID:
			ShowCredits();
			return true;

		default:
			return false;
		}
	}

	void cPlayOptionsWinProc::TakeMessages(uint32_t controlId)
	{
		// A control reports to its notification target, which is not the root by default: a
		// button left alone tells its box, which has no window procedure, and the click is
		// lost. The stock window points each of its controls at the root (0x76AF6C).
		cIGZWin* const control = window->GetChildWindowFromIDRecursive(controlId);
		if (control == nullptr)
		{
			LogWarn("The Play Options window has no control 0x%08X.", controlId);
			return;
		}

		control->SetNotificationTarget(window);
	}

	void cPlayOptionsWinProc::ShowChoices(void)
	{
		// The stock window marks its checkboxes the same way (0x76ADE9)
		for (SettingControl const& checkbox : CHECKBOXES)
		{
			cRZAutoRefCount<cIGZWinBtn> button;
			if (!window->GetChildAsRecursive(checkbox.controlId, GZIID_cIGZWinBtn, button.AsPPVoid()))
			{
				continue;
			}

			if (chosenSettings[checkbox.setting])
			{
				button->ToggleOn();
			}
			else
			{
				button->ToggleOff();
			}
		}
	}

	void cPlayOptionsWinProc::ShowResetTutorials(void)
	{
		// The tutorial cities are in a region, so the stock window greys the button out
		// while a city is open, and its tooltip says why (0x76B047)
		cIGZWin* const button = window->GetChildWindowFromIDRecursive(RESET_TUTORIALS_BUTTON_ID);
		if (button != nullptr)
		{
			button->SetFlag(cIGZWin::WinFlag_Enabled, !IsCityOpen());
		}
	}

	void cPlayOptionsWinProc::ShowWarning(bool isShown)
	{
		cIGZWin* const panel = window->GetChildWindowFromID(PANEL_ID);
		cIGZWin* const warning = window->GetChildWindowFromID(WARNING_ID);
		if (panel == nullptr || warning == nullptr)
		{
			LogWarn("The Play Options window has no warning, so it was not shown.");
			return;
		}

		if (isShown)
		{
			panel->HideWindow();
			warning->ShowWindow();
		}
		else
		{
			warning->HideWindow();
			panel->ShowWindow();
		}
	}

	void cPlayOptionsWinProc::ShowCredits(void)
	{
		if (GetGameVersion() != SUPPORTED_GAME_VERSION)
		{
			return;
		}

		cIGZWinMgr* const manager = window->GetWindowManager();
		if (manager == nullptr)
		{
			return;
		}

		// Make the credits window procedure as the stock button does (0x76B3AB). The game's
		// functions, at their addresses in this process: a function's address fits a pointer
		// in this 32-bit process, so each converts to its function type exactly.
		auto const allocate = reinterpret_cast<AllocateFunction>(ResolveGameAddress(GAME_ALLOCATE));
		auto const constructCredits = reinterpret_cast<ConstructCreditsFunction>(ResolveGameAddress(GAME_CONSTRUCT_CREDITS));
		auto const buildCredits = reinterpret_cast<BuildCreditsFunction>(ResolveGameAddress(GAME_BUILD_CREDITS));
		auto const runCredits = reinterpret_cast<RunCreditsFunction>(ResolveGameAddress(GAME_RUN_CREDITS));

		void* const memory = allocate(CREDITS_SIZE);
		if (memory == nullptr)
		{
			LogWarn("The game had no memory for the credits.");
			return;
		}

		// The credits procedure is one of the game's COM objects: its virtual table starts
		// with cIGZUnknown's three slots, which the stock button calls by number to hold and
		// let go of it (0x76B3CC, 0x76B401), and it deletes itself when the last reference
		// goes. It starts with none, so the reference taken here is the one that ends it.
		void* const credits = constructCredits(memory, nullptr);
		cIGZUnknown* const creditsObject = static_cast<cIGZUnknown*>(credits);
		creditsObject->AddRef();

		// It runs modal on top of this window, which gets the focus back after
		cIGZWin* const previousFocus = manager->GZGetFocus();
		LogInfo("Opened the credits.");
		buildCredits(credits, nullptr, 0);
		runCredits(credits, nullptr);
		LogInfo("Closed the credits.");

		if (previousFocus != nullptr && manager->IsWindowValid(previousFocus))
		{
			manager->GZSetFocus(previousFocus);
		}

		creditsObject->Release();
	}

	void cPlayOptionsWinProc::ResetTutorials(void)
	{
		// The stock warning's Accept closes the window without saving its checkboxes
		// (0x76B4C8), and so does this one
		auto const postCommand = reinterpret_cast<PostCommandFunction>(ResolveGameAddress(GAME_POST_COMMAND));
		postCommand(RESET_TUTORIALS_COMMAND, 0, 0, 0, 0, 0);
		LogInfo("Play Options reset the tutorials.");
		Close();
	}

	void cPlayOptionsWinProc::ApplyAndClose(void)
	{
		SC4Preferences* const preferences = application->GetPreferences();
		if (preferences == nullptr)
		{
			Close();
			return;
		}

		// The stock settings go where the game keeps them, as 0 and 1 (0x76B19A), and the
		// plugin's own beside SimCity 4.cfg
		for (SettingControl const& checkbox : CHECKBOXES)
		{
			uint8_t* const stockByte = StockSettingByte(*preferences, checkbox.setting);
			if (stockByte != nullptr)
			{
				*stockByte = chosenSettings[checkbox.setting] ? 1 : 0;
			}
		}

		PlayChoices const choices = {
			chosenSettings[PLAY_SETTING_SKIP_INTRO],
			chosenSettings[PLAY_SETTING_PAUSE_WHEN_UNFOCUSED],
			chosenSettings[PLAY_SETTING_USE_SYSTEM_CRASH_HANDLER],
		};

		if (!SavePlayChoices(choices))
		{
			LogWarn("The Play Options settings could not be saved, so the next start keeps the previous ones.");
		}

		// Apply the pause and the crash handler choice before the game hears of the change,
		// so its listeners read the new pause from the preferences (0x451ED0). The game's
		// SavePreferences has no result of its own (0x44BDB0), so its answer is not read.
		ApplyPlayChoices(choices);
		application->SavePreferences();
		PostPreferencesChanged();

		LogInfo("Play Options accepted: auto go to disaster %u, edge scrolling %u, auto edge reconciliation %u, urgent advice dialogs %u, expanded tooltips %u.", chosenSettings[PLAY_SETTING_AUTO_GO_TO_DISASTER] ? 1 : 0, chosenSettings[PLAY_SETTING_EDGE_SCROLLING] ? 1 : 0, chosenSettings[PLAY_SETTING_AUTO_EDGE_RECONCILIATION] ? 1 : 0, chosenSettings[PLAY_SETTING_URGENT_ADVICE_DIALOGS] ? 1 : 0, chosenSettings[PLAY_SETTING_EXPANDED_TOOLTIPS] ? 1 : 0);
		LogInfo("Play Options accepted: skip intro videos %u, pause when unfocused %u, use OS crash handler %u.", choices.shouldSkipIntro ? 1 : 0, choices.shouldPauseWhenUnfocused ? 1 : 0, choices.shouldUseSystemCrashHandler ? 1 : 0);
		Close();
	}

	void cPlayOptionsWinProc::Close(void)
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

		// The modal loop (0x9DA84F) only ends on a DialogEnd message carrying its window, as
		// a number, which a pointer is in this 32-bit process. It is posted once: a second
		// one would outlive this loop.
		if (window->GetFlag(cIGZWin::WinFlag_Modal))
		{
			manager->GZWinMsgPost(cIGZWin::tWinProcMessageTypes::DialogEnd, static_cast<uint32_t>(reinterpret_cast<uintptr_t>(window)), DIALOG_RESULT);
			wasCloseRequested = true;
		}
	}

	bool InstallPlayOptionsWindow(void)
	{
		if (isInstalled)
		{
			return true;
		}

		uint16_t const gameVersion = GetGameVersion();
		if (gameVersion != SUPPORTED_GAME_VERSION)
		{
			LogWarn("Play Options window left to the game: it is only known in version %u, not %u.", SUPPORTED_GAME_VERSION, gameVersion);
			return false;
		}

		if (!AddUIScript(SCRIPT))
		{
			return false;
		}

		// Both are checked before either is written: the slot alone would leave the stock
		// run reading a window that is not there
		openPatch = GamePatch::Pointer(OPEN_SLOT, GAME_OPEN, &OnOpen);
		runPatch = GamePatch::Jump(GAME_RUN, { 0x83, 0xEC, 0x08, 0x53, 0x56 }, &OnRun);
		if (!openPatch.IsOriginal() || !runPatch.IsOriginal())
		{
			LogWarn("Play Options window left to the game: something else already changed it at 0x%08lX or 0x%08lX.", openPatch.GameAddress(), runPatch.GameAddress());
			return false;
		}

		// Make the window procedure before the slot can call it. The assignment takes the
		// plugin's reference, and the window procedure starts with none.
		winProc = new cPlayOptionsWinProc();

		if (!runPatch.Write())
		{
			LogWarn("Play Options window left to the game: it could not be written at 0x%08lX.", runPatch.GameAddress());
			winProc.Reset();
			return false;
		}

		if (!openPatch.Write())
		{
			LogWarn("Play Options window left to the game: it could not be written at 0x%08lX.", openPatch.GameAddress());
			runPatch.Restore();
			winProc.Reset();
			return false;
		}

		isInstalled = true;
		return true;
	}
}
