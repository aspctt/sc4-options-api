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

#include "ModOptionsButton.h"
#include "Logger.h"
#include "ModOptionsWindow.h"
#include "SC4Version.h"
#include "UIScripts.h"

#include <cGZMessage.h>
#include <cIGZApp.h>
#include <cIGZFrameWork.h>
#include <cIGZMessage2.h>
#include <cIGZMessageServer2.h>
#include <cIGZMessageTarget2.h>
#include <cIGZWin.h>
#include <cIGZWinBtn.h>
#include <cIGZWinGen.h>
#include <cISC4App.h>
#include <cRZAutoRefCount.h>
#include <cRZBaseWinProc.h>
#include <cRZCOMDllDirector.h>

#include <algorithm>
#include <stddef.h>
#include <stdint.h>
#include <stdlib.h>

namespace optionsapi
{
	//// Types

	namespace
	{
		// The interface a message target answers to, which the target below needs before the
		// constants
		constexpr uint32_t GZIID_MESSAGE_TARGET2 = 0x452294AA;

		// The most buttons one toolbar row is read with. The stock rows hold five and eight.
		constexpr size_t MAXIMUM_ROW_BUTTONS = 16;

		/** One of the buttons in the toolbar's row, where it is now. */
		struct RowButton
		{
			cIGZWin* window;
			int32_t left;
		};

		/** The buttons in the Play Options button's row, left to right once sorted. */
		struct ToolbarRow
		{
			cIGZWin* bar;
			int32_t top;
			RowButton buttons[MAXIMUM_ROW_BUTTONS];
			size_t count;
			bool isFull;
		};

		/** Where every button of the row goes, and the Mod Options button after them. */
		struct RowLayout
		{
			int32_t lefts[MAXIMUM_ROW_BUTTONS];
			int32_t ourLeft;
		};

		/**
		 * Hears the region and city views finish building their windows.
		 *
		 * There is one, for the whole process, so its reference count only says how many
		 * holders it has and never frees it.
		 */
		class cToolbarMessageTarget final : public cIGZMessageTarget2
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

			/** Adds the button to the view's toolbar. Defined with the private functions it calls. */
			bool DoMessage(cIGZMessage2* message) override;

		private:
			uint32_t referenceCount = 0;
		};

		/**
		 * The window procedure of the small window holding the button, which hears its clicks:
		 * a button tells its parent, and this window is its parent.
		 *
		 * One serves every toolbar the button is added to. Its base class deletes it when the
		 * last reference goes, so it is made on the heap and held by the plugin.
		 */
		class cModOptionsButtonWinProc final : public cRZBaseWinProc
		{
		public:
			/** Opens the Mod Options window on a click. Defined with the constants it reads. */
			bool DoWinProcMessage(cIGZWin* window, cGZMessage& message) override;
		};
	}

	//// Constants

	namespace
	{
		// The version the toolbars and messages below were read in
		constexpr uint16_t SUPPORTED_GAME_VERSION = 641;

		// The game's message server, as GetSystemService takes it (0x4496A5)
		constexpr uint32_t MESSAGE_SERVER_SERVICE_ID = 0x04FA845B;
		constexpr uint32_t MESSAGE_SERVER_INTERFACE = 0x652294C7;

		// What the game posts once a view has built its windows, each time it builds them:
		// PostRegionInit after the region's toolbar (0x7B22DD), PostCityInit after the city's,
		// which the view builds on PreCityInit just before (0x7F5423)
		constexpr uint32_t REGION_BUILT_MESSAGE = 0xCBB5BB45;
		constexpr uint32_t CITY_BUILT_MESSAGE = 0x26D31EC1;

		// The Play Options button of each view's toolbar (scripts AA920991 and 49889894)
		constexpr uint32_t REGION_PLAY_OPTIONS_ID = 0x0A5510A9;
		constexpr uint32_t CITY_PLAY_OPTIONS_ID = 0xCA58EBB7;

		// The toolbar script and its windows, drawn at random (docs/mod-options.md, appendix)
		constexpr uint32_t SCRIPT_INSTANCE = 0x3460F41F;
		constexpr uint32_t CONTAINER_ID = 0x862ACADD;
		constexpr uint32_t BUTTON_ID = 0xD4A37C7A;

		// The button's size, one cell of its image strip, as the stock buttons have it
		constexpr int32_t BUTTON_WIDTH = 40;

		// How far a button's top may sit from the Play Options button's and still be in its
		// row: the region's icons start between 4 and 8 pixels down
		constexpr int32_t SAME_ROW_DISTANCE = 8;

		// The city toolbar's first pixels sit under the main puck's art, so no button moves
		// left of this (the puck covers about 8)
		constexpr int32_t LEFT_CLEARANCE = 15;

		// What a button keeps from the toolbar's right end when it fits without moving others
		constexpr int32_t RIGHT_CLEARANCE = 4;

		// Below this, buttons spread across the toolbar would crowd each other, and the button
		// is left out. The region's five fit with ours at 38.
		constexpr int32_t MINIMUM_PITCH = 32;

		// A command message's first value when a button was clicked, with the button's ID as
		// the second
		constexpr uint32_t BUTTON_CLICKED = 0x287259F6;

		// A small window the size of one button, holding the button, which the plugin puts in
		// a toolbar. Neither may take the keyboard's focus: the views clear that flag on every
		// window of their toolbars once built (0x7AAB19, 0x78DAC0), a window built with it
		// takes the focus from the view at once (0x99B06B), and a focused button clicks itself
		// on Enter and Space (docs/mod-options.md 7.1). The button needs its own buffer and
		// alpha blending to draw on a window of the plugin's, as the plugin's first window
		// found.
		//
		// The image is the game's unused page icon in the city toolbar's own colours
		// ({46a006b0,13e14fb4}), a stand-in until the plugin draws its own icon.
		constexpr char SCRIPT_TEXT[] =
			R"script(# SC4 Options API: the Mod Options toolbar button
<LEGACY clsid=GZWinGen iid=IGZWinGen id=0x862acadd area=(0,0,40,36) fillcolor=(0,0,0) winflag_visible=yes winflag_enabled=yes winflag_moveable=no winflag_sizeable=no winflag_sortable=no winflag_pbuff=no winflag_pbufftrans=yes winflag_pbufferase=yes winflag_pbuffvid=no winflag_alphablend=yes winflag_acceptfocus=no winflag_mousetrans=no winflag_ignoremouse=no blttype=tiled userdata=0 moveable=no sizeable=no defaultkeys=no titlebar=no fill=no outline=no paint=yes sidebar=no gutters=(0,0) >
<CHILDREN>
   <LEGACY clsid=GZWinBtn iid=IGZWinBtn id=0xd4a37c7a area=(0,0,40,36) fillcolor=(204,204,204) winflag_visible=yes winflag_enabled=yes winflag_moveable=no winflag_sizeable=no winflag_sortable=no winflag_pbuff=yes winflag_pbufftrans=yes winflag_pbufferase=yes winflag_pbuffvid=no winflag_alphablend=yes winflag_acceptfocus=no winflag_mousetrans=no winflag_ignoremouse=no image={46a006b0,13e14fb4} colorfontnormal=(0,0,0) colorfontdisabled=(0,0,0) colorfonthilited=(0,0,0) colorfontnormalbkg=(0,0,0) colorfontdisabledbkg=(0,0,0) colorfonthilitedbkg=(0,0,0) toggle=off triggerondown=off showcaption=no fill=yes autosize=no wrapcaption=no shiftcaption=yes tips=yes tipsdelay=no tipstimeout=no style=standard gutters=(0,0,0,0) tiptext="Mod Options|Change your DLL mods' settings and switch them on or off." tipoffsets=(0,0) tipflag=0x01000000 align=center btnclicksnd={ca47efd9,8a5c321b} >
</CHILDREN>
)script";

		constexpr UIScript SCRIPT = { SCRIPT_INSTANCE, SCRIPT_TEXT };
	}

	//// State

	namespace
	{
		// The message server holds the target with no way to pass the plugin anything, so it
		// lives here, once per process
		cToolbarMessageTarget messageTarget;

		// The window procedure every toolbar's button window takes, held for the process
		cRZAutoRefCount<cModOptionsButtonWinProc> buttonWinProc;

		bool isInstalled = false;
		bool isListening = false;

		// A toolbar without its Play Options button, as a UI mod may make it, is reported once
		// per view, since the views are built again at every visit
		bool wasRegionProblemLogged = false;
		bool wasCityProblemLogged = false;
	}

	//// Private Functions

	namespace
	{
		/** Finds the game's message server. False before it is up. */
		bool FindMessageServer(cRZAutoRefCount<cIGZMessageServer2>& outServer)
		{
			return RZGetFrameWork()->GetSystemService(MESSAGE_SERVER_SERVICE_ID, MESSAGE_SERVER_INTERFACE, outServer.AsPPVoid());
		}

		/** The game's main window, or null before the app is up. */
		cIGZWin* FindMainWindow(void)
		{
			cIGZApp* const gzApplication = RZGetFrameWork()->Application();
			cRZAutoRefCount<cISC4App> sc4Application;
			if (gzApplication == nullptr || !gzApplication->QueryInterface(GZIID_cISC4App, sc4Application.AsPPVoid()))
			{
				return nullptr;
			}

			return sc4Application->GetMainWindow();
		}

		/**
		 * Takes one of the toolbar's buttons into the row, for EnumChildren. The game hands
		 * each window that answers the interface asked for, at any depth and without a
		 * reference, so only the toolbar's own buttons beside the Play Options button count.
		 */
		bool OnToolbarButton(cIGZWin* /* parent */, uint32_t /* childId */, void* child, void* context)
		{
			// Both arrive untyped through the game's callback: the context is the row passed
			// below, and the child the button interface EnumChildren was asked for
			ToolbarRow& row = *static_cast<ToolbarRow*>(context);
			cIGZWin* const window = (child != nullptr) ? static_cast<cIGZWinBtn*>(child)->AsIGZWin() : nullptr;
			if (window == nullptr || window->GetParentWin() != row.bar || abs(window->GetT() - row.top) > SAME_ROW_DISTANCE)
			{
				return true;
			}

			if (row.count >= MAXIMUM_ROW_BUTTONS)
			{
				row.isFull = true;
				return true;
			}

			row.buttons[row.count] = { window, window->GetL() };
			++row.count;
			return true;
		}

		/** Whether one button sits left of another, to sort the row. */
		bool IsLeftOf(RowButton const& first, RowButton const& second)
		{
			return first.left < second.left;
		}

		/**
		 * Finds room for one more button in the row, from where its buttons really are, since a
		 * UI mod may have moved them. Tried in turn: room after the last button; every button
		 * moved left into the space before the first, keeping the toolbar's margins even (the
		 * city's, which has about 60 pixels free on its left); every button spread evenly
		 * across the toolbar (the region's, whose five icons are narrower than their cells).
		 * False when none fits.
		 */
		bool PlanRow(ToolbarRow const& row, RowLayout& outLayout)
		{
			RowButton const& first = row.buttons[0];
			RowButton const& last = row.buttons[row.count - 1];
			int32_t const barWidth = row.bar->GetW();
			int32_t const pitch = (row.count >= 2) ? last.left - row.buttons[row.count - 2].left : BUTTON_WIDTH + RIGHT_CLEARANCE;

			// Room after the last button, at the row's own pitch
			if (last.left + pitch + BUTTON_WIDTH <= barWidth - RIGHT_CLEARANCE)
			{
				for (size_t index = 0; index < row.count; ++index)
				{
					outLayout.lefts[index] = row.buttons[index].left;
				}

				outLayout.ourLeft = last.left + pitch;
				return true;
			}

			// Every button moved left, the space left over shared between both ends
			int32_t const spaceLeft = first.left;
			int32_t const spaceRight = barWidth - (last.left + last.window->GetW());
			int32_t const spaceAfter = spaceLeft + spaceRight - pitch;
			if (spaceAfter >= LEFT_CLEARANCE)
			{
				int32_t const shift = first.left - std::max(LEFT_CLEARANCE, spaceAfter / 2);
				for (size_t index = 0; index < row.count; ++index)
				{
					outLayout.lefts[index] = row.buttons[index].left - shift;
				}

				outLayout.ourLeft = last.left - shift + pitch;
				return outLayout.ourLeft + BUTTON_WIDTH <= barWidth;
			}

			// Every button spread evenly from one end of the toolbar to the other
			int32_t const evenPitch = (barWidth - BUTTON_WIDTH) / static_cast<int32_t>(row.count);
			if (evenPitch < MINIMUM_PITCH)
			{
				return false;
			}

			for (size_t index = 0; index < row.count; ++index)
			{
				outLayout.lefts[index] = static_cast<int32_t>(index) * evenPitch;
			}

			outLayout.ourLeft = static_cast<int32_t>(row.count) * evenPitch;
			return true;
		}

		/** Reports a toolbar the button could not be added to, once per view. */
		void LogToolbarProblem(bool& wasLogged, char const* viewName, char const* problem)
		{
			if (wasLogged)
			{
				return;
			}

			wasLogged = true;
			LogWarn("No Mod Options button in the %s view: %s", viewName, problem);
		}

		/**
		 * Adds the button beside a view's Play Options button, moving its neighbours to make
		 * room. Does nothing when the toolbar has the button already.
		 */
		void AddButton(uint32_t playOptionsId, char const* viewName, bool& wasProblemLogged)
		{
			cIGZWin* const mainWindow = FindMainWindow();
			cIGZWin* const playOptions = (mainWindow != nullptr) ? mainWindow->GetChildWindowFromIDRecursive(playOptionsId) : nullptr;
			cIGZWin* const bar = (playOptions != nullptr) ? playOptions->GetParentWin() : nullptr;
			if (bar == nullptr)
			{
				LogToolbarProblem(wasProblemLogged, viewName, "its toolbar has no Play Options button, as a UI mod may make it.");
				return;
			}

			if (bar->GetChildWindowFromID(CONTAINER_ID) != nullptr)
			{
				return;
			}

			// Read the row and plan the room before changing anything, so a toolbar the
			// button does not fit is left as it was
			ToolbarRow row = {};
			row.bar = bar;
			row.top = playOptions->GetT();
			bar->EnumChildren(GZIID_cIGZWinBtn, &OnToolbarButton, &row);
			if (row.count == 0 || row.isFull)
			{
				LogToolbarProblem(wasProblemLogged, viewName, "its toolbar's buttons could not be read.");
				return;
			}

			std::sort(row.buttons, row.buttons + row.count, &IsLeftOf);

			RowLayout layout = {};
			if (!PlanRow(row, layout))
			{
				LogToolbarProblem(wasProblemLogged, viewName, "its toolbar has no room for one more button.");
				return;
			}

			cIGZWin* const container = CreateChildWindowFromUIScript(SCRIPT_INSTANCE, CONTAINER_ID, bar);
			if (container == nullptr)
			{
				LogToolbarProblem(wasProblemLogged, viewName, "its window could not be built.");
				return;
			}

			// Clicks on the button go to its parent, this window, and from there to the plugin
			cRZAutoRefCount<cIGZWinGen> containerGeneric;
			if (container->QueryInterface(GZIID_cIGZWinGen, containerGeneric.AsPPVoid()))
			{
				containerGeneric->SetWinProc(buttonWinProc);
			}

			// Make room, then put the button in it, and have the toolbar drawn again
			for (size_t index = 0; index < row.count; ++index)
			{
				cIGZWin* const button = row.buttons[index].window;
				button->GZWinMoveTo(layout.lefts[index], button->GetT());
			}

			container->GZWinMoveTo(layout.ourLeft, row.top);
			bar->InvalidateSelfAndParents();

			LogInfo("Added the Mod Options button to the %s view's toolbar at %d, %d.", viewName, layout.ourLeft, row.top);
			LogDebug("The %s view's toolbar: %u buttons, the first moved from %d to %d, its parent %s the toolbar.", viewName, static_cast<unsigned>(row.count), row.buttons[0].left, layout.lefts[0], (container->GetParentWin() == bar) ? "is" : "is not");

			// The toolbar holds the window from now on, and destroys it with itself
			container->Release();
		}

		bool cToolbarMessageTarget::DoMessage(cIGZMessage2* message)
		{
			if (message == nullptr)
			{
				return true;
			}

			switch (message->GetType())
			{
			case REGION_BUILT_MESSAGE:
				AddButton(REGION_PLAY_OPTIONS_ID, "region", wasRegionProblemLogged);
				break;

			case CITY_BUILT_MESSAGE:
				AddButton(CITY_PLAY_OPTIONS_ID, "city", wasCityProblemLogged);
				break;

			default:
				break;
			}

			return true;
		}

		bool cModOptionsButtonWinProc::DoWinProcMessage(cIGZWin* /* window */, cGZMessage& message)
		{
			if (message.dwMessageType != cIGZWin::tWinProcMessageTypes::Command || message.dwData1 != BUTTON_CLICKED || message.dwData2 != BUTTON_ID)
			{
				return false;
			}

			// The click was posted, so it arrives from the window manager's message pump,
			// where the game's own toolbar buttons open their modal windows too
			OpenModOptionsWindow();
			return true;
		}
	}

	//// Public API

	void InstallModOptionsButton(void)
	{
		if (isInstalled)
		{
			return;
		}

		isInstalled = true;
		uint16_t const gameVersion = GetGameVersion();
		if (gameVersion != SUPPORTED_GAME_VERSION)
		{
			LogWarn("No Mod Options button: the toolbars are only known in version %u, not %u.", SUPPORTED_GAME_VERSION, gameVersion);
			return;
		}

		if (!AddUIScript(SCRIPT))
		{
			return;
		}

		cRZAutoRefCount<cIGZMessageServer2> messageServer;
		if (!FindMessageServer(messageServer))
		{
			LogWarn("The game's message server is not up, so no Mod Options button is added.");
			return;
		}

		// The assignment takes the plugin's reference, and the window procedure starts with none
		buttonWinProc = new cModOptionsButtonWinProc();

		bool const isRegionHeard = messageServer->AddNotification(&messageTarget, REGION_BUILT_MESSAGE);
		bool const isCityHeard = messageServer->AddNotification(&messageTarget, CITY_BUILT_MESSAGE);
		isListening = isRegionHeard || isCityHeard;
		if (!isRegionHeard || !isCityHeard)
		{
			LogWarn("The game's message server took %s of the two view messages, so the Mod Options button may be missing from a toolbar.", isListening ? "one" : "neither");
		}
	}

	void UninstallModOptionsButton(void)
	{
		if (!isListening)
		{
			return;
		}

		isListening = false;
		cRZAutoRefCount<cIGZMessageServer2> messageServer;
		if (FindMessageServer(messageServer))
		{
			messageServer->RemoveNotification(&messageTarget, REGION_BUILT_MESSAGE);
			messageServer->RemoveNotification(&messageTarget, CITY_BUILT_MESSAGE);
		}
	}
}
