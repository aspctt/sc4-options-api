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
#include "ColourDepth.h"
#include "DropdownLists.h"
#include "GamePatch.h"
#include "LaunchOptions.h"
#include "LiveScreen.h"
#include "Logger.h"
#include "OptionGroups.h"
#include "OptionSteps.h"
#include "Renderer.h"
#include "RendererChoice.h"
#include "SC4Version.h"
#include "ScreenOptions.h"
#include "SliderSteps.h"
#include "UIScripts.h"

#include <cGZMessage.h>
#include <cIGZApp.h>
#include <cIGZCOM.h>
#include <cIGZFrameWork.h>
#include <cIGZMessage2Standard.h>
#include <cIGZMessageServer2.h>
#include <cIGZWin.h>
#include <cIGZWinBtn.h>
#include <cIGZWinCombo.h>
#include <cIGZWinGen.h>
#include <cIGZWinMgr.h>
#include <cIGZWinSlider.h>
#include <cISC4App.h>
#include <cRZAutoRefCount.h>
#include <cRZBaseString.h>
#include <cRZBaseWinProc.h>
#include <cRZCOMDllDirector.h>
#include <OptionsAPIRenderer.h>
#include <SC4Preferences.h>

#include <algorithm>
#include <ctype.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <vector>

namespace optionsapi
{
	//// Types

	namespace
	{
		/** A control in the window and the option group it sets. */
		struct OptionControl
		{
			uint32_t controlId;
			uint32_t group;
		};

		/** A window mode's radio button. */
		struct WindowModeControl
		{
			uint32_t controlId;
			WindowMode mode;
		};

		/**
		 * A renderer's radio button and its two labels: one in the panel's text colour, and
		 * one greyed out for a renderer that cannot be chosen, since a label's colour is
		 * only set in the script.
		 */
		struct RendererControl
		{
			uint32_t controlId;
			uint32_t labelId;
			uint32_t unavailableLabelId;
			OptionsAPIRenderer renderer;
		};

		/** What the notice beside the panel says, which decides what its button does. */
		enum NoticeKind : uint32_t
		{
			// Choices that wait for the next start, which its button accepts
			NOTICE_NEXT_START,

			// Why a screen size is greyed out, which its button only closes
			NOTICE_DIRECTX_WRAPPER,
		};

		// The game's pause helper (0x5F91C0), a plain cdecl function: whether to pause or
		// resume, then which of four services to cover
		using PauseForDialogFunction = void (__cdecl*)(bool isPausing, bool first, bool second, bool third, bool fourth);

		/**
		 * The window procedure of the plugin's Graphic Options window, and the window and
		 * the choices in it while it is open.
		 *
		 * The choices are a copy of the video preferences and the sliders' steps, kept apart
		 * from the game's until Accept, so Cancel only has to close the window. There is
		 * only ever one, made on the heap and held by the plugin for the life of the
		 * process (see the state below).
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

			/** Has a control report to the window procedure, through the root window. */
			void TakeMessages(uint32_t controlId);

			/** Sets every control from the choices. */
			void ShowChoices(void);

			/** Flips a checkbox's choice. */
			void ToggleCheckbox(OptionControl const& checkbox);

			/** Takes a slider's new step from the slider, and the stock level nearest it. */
			void MoveSlider(OptionControl const& slider);

			/** Lists the screen sizes in the dropdown, the chosen and the desktop's among them. */
			void ListScreenSizesInDropdown(void);

			/**
			 * Whether a size is greyed out in the dropdown and turned away when picked: one
			 * the chosen renderer cannot start at, unless the window opened with it and the
			 * renderer it opened with.
			 */
			bool IsScreenSizeBlocked(ScreenSize size) const;

			/** Takes the screen size picked in the dropdown, or turns a greyed out one away. */
			void ChooseScreenSize(void);

			/** Takes a window mode. Borderless covers the whole screen, so it takes its size too. */
			void ChooseWindowMode(WindowMode mode);

			/** Writes each renderer's label, greyed out with the reason for one that cannot be chosen. */
			void ShowRendererLabels(void);

			/**
			 * Takes a renderer for the next start, and a screen it starts at when the chosen
			 * one is past its limit, which the notice then explains.
			 */
			void ChooseRenderer(OptionsAPIRenderer renderer);

			/** Whether the chosen screen is one the chosen renderer cannot start at. */
			bool IsChosenScreenBlocked(void) const;

			/** Puts every choice back to the plugin's defaults, without applying them yet. */
			void ChooseDefaults(void);

			/** Whether the chosen screen size or window mode differs from the saved one. */
			bool IsScreenChanged(SC4VideoPreferences const& saved) const;

			/** Applies the choices, or first says which of them wait for the next start. */
			void Accept(void);

			/**
			 * Shows the notice in the panel's place, with a text of its kind. Returns false,
			 * leaving the panel, when the window has no notice.
			 */
			bool ShowNotice(NoticeKind kind, char const* text);

			/** Puts the panel back in the notice's place. */
			void HideNotice(void);

			/** Saves and applies the choices, then closes the window. */
			void ApplyAndClose(void);

			/** Ends the modal loop, once. Run takes the window down after the loop returns. */
			void Close(void);

			//// State

			/** The open window, held with a reference while it runs, or null. */
			cIGZWin* window = nullptr;

			/** Whether Accept or Cancel already asked the modal loop to end. */
			bool wasCloseRequested = false;

			/** The app, which owns the preferences, held while the window is open. */
			cRZAutoRefCount<cISC4App> application;

			/** The video preferences as the window shows them, applied by Accept. */
			SC4VideoPreferences chosenPreferences{};

			/** Each slider's step, indexed by group like the preferences' levels. */
			uint32_t chosenSteps[OPTION_GROUP_COUNT] = {};

			/** The window mode as the window shows it, applied by Accept. */
			WindowMode chosenWindowMode = DEFAULT_WINDOW_MODE;

			/** The sizes in the dropdown, in its order. */
			std::vector<ScreenSize> screenSizes;

			/**
			 * The screen size the window opened with. The renderer is running at it, or
			 * will start at it, so it stays on offer whatever the renderer's limit says.
			 */
			ScreenSize openedSize{};

			/** What the notice says while it is shown. */
			NoticeKind shownNotice = NOTICE_NEXT_START;

			/** The renderer the next start asks for as the window shows it, saved by Accept. */
			OptionsAPIRenderer chosenRenderer = OptionsAPIRenderer::None;

			/** The renderer chosen when the window opened. */
			OptionsAPIRenderer openedRenderer = OptionsAPIRenderer::None;
		};
	}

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
		// window or other plugin uses them. 0x7D3E5A12 was the test window's Close button.
		constexpr uint32_t SCRIPT_INSTANCE = 0x7D3E5A00;
		constexpr uint32_t ROOT_ID = 0x7D3E5A10;
		constexpr uint32_t PANEL_ID = 0x7D3E5A11;
		constexpr uint32_t NOTICE_ID = 0x7D3E5A13;
		constexpr uint32_t NOTICE_ACCEPT_BUTTON_ID = 0x7D3E5A14;
		constexpr uint32_t NOTICE_TEXT_ID = 0x7D3E5A15;

		// The choices that can wait for the next start, as the notice names them, and the
		// rest of its sentence. Room for the longest one the notice can say, with all four.
		constexpr char const* RENDERER_CHANGE = "renderer";
		constexpr char const* SCREEN_SIZE_CHANGE = "screen size";
		constexpr char const* WINDOW_MODE_CHANGE = "window mode";
		constexpr char const* TRANSLUCENCY_CHANGE = "UI translucency";
		constexpr char const* NEXT_START_NOTICE_END = " changes take effect the next time you start the game.";
		constexpr size_t NEXT_START_NOTICE_CAPACITY = 160;

		// The notice when a greyed out screen size is picked, or Legacy Hardware moved the
		// screen. The text has room for about four lines.
		constexpr char const* DIRECTX_WRAPPER_NOTICE = "Legacy Hardware, the game's own DirectX 7, runs at up to 2048x2048. Larger sizes, and Borderless on a larger screen, need a DirectX wrapper such as dgVoodoo 2 or DxWrapper.";

		// The notice's button, which accepts the choices for the next start's notice and
		// only closes the wrapper's
		constexpr char const* NOTICE_ACCEPT_CAPTION = "Accept";
		constexpr char const* NOTICE_CLOSE_CAPTION = "OK";

		// The colour a greyed out size is written in, the dropdown's own disabled one. The
		// list draws a line that starts with #RRGGBB in that colour and leaves the code out
		// (0x9CA4AF), though only while the list is enabled, which an open one is; a line
		// that should start with # itself starts with ## instead (0x9CA46E).
		constexpr char const* BLOCKED_SIZE_COLOUR = "#969696";
		constexpr uint32_t ACCEPT_BUTTON_ID = 0x7D3E5A20;
		constexpr uint32_t CANCEL_BUTTON_ID = 0x7D3E5A21;
		constexpr uint32_t DEFAULT_SETTINGS_BUTTON_ID = 0x7D3E5A22;

		// The sliders, top to bottom in the stock rows' order
		constexpr OptionControl SLIDERS[] = {
			{ 0x7D3E5A30, OPTION_GROUP_VISUAL_EFFECTS },
			{ 0x7D3E5A31, OPTION_GROUP_CARS_SIMS },
			{ 0x7D3E5A32, OPTION_GROUP_SHADOWS },
			{ 0x7D3E5A33, OPTION_GROUP_BUILDING_LOADER_SPEED },
			{ 0x7D3E5A34, OPTION_GROUP_TEXTURE_QUALITY },
			{ 0x7D3E5A35, OPTION_GROUP_CITY_DETAIL },
		};

		// The checkboxes, top to bottom
		constexpr OptionControl CHECKBOXES[] = {
			{ 0x7D3E5A40, OPTION_GROUP_CLOUDS_FOG },
			{ 0x7D3E5A41, OPTION_GROUP_WAVES },
			{ 0x7D3E5A42, OPTION_GROUP_TRANSLUCENCY },
			{ 0x7D3E5A43, OPTION_GROUP_CURSOR },
			{ 0x7D3E5A44, OPTION_GROUP_VARIABLE_SPEED_AUTOMATA },
		};

		// The screen size dropdown, and the window modes' radio buttons, top to bottom
		constexpr uint32_t SCREEN_SIZE_DROPDOWN_ID = 0x7D3E5A50;
		constexpr WindowModeControl WINDOW_MODE_BUTTONS[] = {
			{ 0x7D3E5A51, WINDOW_MODE_FULLSCREEN },
			{ 0x7D3E5A52, WINDOW_MODE_BORDERLESS },
			{ 0x7D3E5A53, WINDOW_MODE_WINDOWED },
		};

		// The renderers' radio buttons and labels, top to bottom
		constexpr RendererControl RENDERER_BUTTONS[] = {
			{ 0x7D3E5A60, 0x7D3E5A64, 0x7D3E5A68, OptionsAPIRenderer::Vulkan },
			{ 0x7D3E5A61, 0x7D3E5A65, 0x7D3E5A69, OptionsAPIRenderer::DirectX11 },
			{ 0x7D3E5A62, 0x7D3E5A66, 0x7D3E5A6A, OptionsAPIRenderer::Software },
			{ 0x7D3E5A63, 0x7D3E5A67, 0x7D3E5A6B, OptionsAPIRenderer::LegacyHardware },
		};

		// The buttons that report to the window procedure, besides the checkboxes
		constexpr uint32_t BUTTON_IDS[] = { ACCEPT_BUTTON_ID, CANCEL_BUTTON_ID, DEFAULT_SETTINGS_BUTTON_ID, NOTICE_ACCEPT_BUTTON_ID };

		// The windows centred on the backdrop
		constexpr uint32_t CENTRED_WINDOW_IDS[] = { PANEL_ID, NOTICE_ID };

		// A command message's first value when a button was clicked, with the button's ID
		// as the second (0x792F50)
		constexpr uint32_t BUTTON_CLICKED = 0x287259F6;

		// A command message's first value when a slider moved, with the slider's ID as the
		// second and its new value as the third, as the Audio Options window reads them
		// (0x4F4280)
		constexpr uint32_t SLIDER_MOVED = 0x887113A3;

		// A command message's first value when a dropdown's selection changed, with the
		// dropdown's ID as the second; the selection itself has to be asked for (0x9CF071)
		constexpr uint32_t SELECTION_CHANGED = cIGZWinCombo::tComboWinProcCommands::SelectionChanged;

		// Room for a size written out, such as 15360x8640, after its colour code
		constexpr size_t SCREEN_SIZE_TEXT_CAPACITY = 32;

		// The result the window ends its modal loop with, as the stock window does
		constexpr uint32_t DIALOG_RESULT = 1;

		// The game's message server, as GetSystemService takes it (0x4496A5)
		constexpr uint32_t MESSAGE_SERVER_SERVICE_ID = 0x04FA845B;
		constexpr uint32_t MESSAGE_SERVER_INTERFACE = 0x652294C7;

		// What the stock window posts once it applied the preferences (0x792CE8), and the
		// Audio Options window once it applied its own. Its listeners refresh what the
		// preferences change, the clouds among them (0x7B0B6D).
		constexpr uint32_t PREFERENCES_CHANGED_MESSAGE = 0x231BBF91;

		// The window, in the game's UI script language. The root is a backdrop that the
		// window grows to the screen's size, so clicks outside the panel stay in the dialog
		// as with the stock one; the art is the game's own, named by its image keys. The
		// notice beside the panel stays hidden until Accept needs it.
		//
		// Split into several literals, because MSVC takes no single string literal over 16 KB
		// (C2026).
		// Controls in the boxes draw into their box's buffer, as the stock window's do; a
		// control placed straight on a GZWinGen would need a buffer of its own.
		constexpr char SCRIPT_TEXT[] =
			R"script(# SC4 Options API: Graphic Options
<LEGACY clsid=GZWinGen iid=IGZWinGen id=0x7d3e5a10 area=(0,0,800,600) fillcolor=(0,0,0) winflag_visible=yes winflag_enabled=yes winflag_moveable=no winflag_sizeable=yes winflag_sortable=no winflag_pbuff=no winflag_pbufftrans=yes winflag_pbufferase=yes winflag_pbuffvid=no winflag_alphablend=yes winflag_acceptfocus=yes winflag_mousetrans=no winflag_ignoremouse=no blttype=tiled userdata=0 moveable=no sizeable=no defaultkeys=yes titlebar=no fill=no outline=no paint=yes sidebar=no gutters=(0,0) >
<CHILDREN>
   <LEGACY clsid=GZWinGen iid=IGZWinGen id=0x7d3e5a11 area=(0,0,495,491) fillcolor=(204,204,204) winflag_visible=yes winflag_enabled=yes winflag_moveable=yes winflag_sizeable=no winflag_sortable=yes winflag_pbuff=no winflag_pbufftrans=yes winflag_pbufferase=yes winflag_pbuffvid=no winflag_alphablend=yes winflag_acceptfocus=yes winflag_mousetrans=no winflag_ignoremouse=no image={46a006b0,144161ee} blttype=edge userdata=0 moveable=yes sizeable=no defaultkeys=no titlebar=no fill=yes outline=no paint=yes sidebar=no gutters=(247,201) >
   <CHILDREN>
      <LEGACY clsid=GZWinBMP iid=IGZWinBMP area=(12,7,474,33) fillcolor=(0,0,0) winflag_visible=yes winflag_enabled=yes winflag_moveable=yes winflag_sizeable=no winflag_sortable=no winflag_pbuff=yes winflag_pbufftrans=yes winflag_pbufferase=yes winflag_pbuffvid=no winflag_alphablend=no winflag_acceptfocus=yes winflag_mousetrans=no winflag_ignoremouse=yes image={1abe787d,144161e4} imagerect=(12,12,78,78) notify=no transparentbkg=no edgeimage=yes >
      <CHILDREN>
         <LEGACY clsid=GZWinText iid=IGZWinText area=(0,0,462,27) fillcolor=(0,0,0) caption="Graphic Options" winflag_visible=yes winflag_enabled=yes winflag_moveable=yes winflag_sizeable=no winflag_sortable=no winflag_pbuff=no winflag_pbufftrans=yes winflag_pbufferase=yes winflag_pbuffvid=no winflag_alphablend=no winflag_acceptfocus=yes winflag_mousetrans=no winflag_ignoremouse=yes font=GenHeader align=lefttop notify=no wrapped=no opaque=no forecolor=(63,73,103) bkgcolor=(0,0,0) gutters=(2,2) textoffsets=(0,0) >
      </CHILDREN>
      <LEGACY clsid=GZWinBMP iid=IGZWinBMP area=(15,37,479,447) fillcolor=(0,0,0) winflag_visible=yes winflag_enabled=yes winflag_moveable=yes winflag_sizeable=no winflag_sortable=no winflag_pbuff=yes winflag_pbufftrans=yes winflag_pbufferase=yes winflag_pbuffvid=no winflag_alphablend=no winflag_acceptfocus=yes winflag_mousetrans=no winflag_ignoremouse=no image={1abe787d,144161ee} imagerect=(22,35,180,180) notify=no transparentbkg=no edgeimage=yes >
      <CHILDREN>
         <LEGACY clsid=GZWinText iid=IGZWinText area=(150,0,250,21) fillcolor=(0,0,0) caption="Low" winflag_visible=yes winflag_enabled=yes winflag_moveable=yes winflag_sizeable=no winflag_sortable=no winflag_pbuff=no winflag_pbufftrans=yes winflag_pbufferase=yes winflag_pbuffvid=no winflag_alphablend=no winflag_acceptfocus=yes winflag_mousetrans=no winflag_ignoremouse=yes font=GenBodyMedium align=lefttop notify=no wrapped=no opaque=no forecolor=(63,73,103) bkgcolor=(0,0,0) gutters=(2,2) textoffsets=(0,0) >
         <LEGACY clsid=GZWinText iid=IGZWinText area=(252,0,352,21) fillcolor=(0,0,0) caption="Medium" winflag_visible=yes winflag_enabled=yes winflag_moveable=yes winflag_sizeable=no winflag_sortable=no winflag_pbuff=no winflag_pbufftrans=yes winflag_pbufferase=yes winflag_pbuffvid=no winflag_alphablend=no winflag_acceptfocus=yes winflag_mousetrans=no winflag_ignoremouse=yes font=GenBodyMedium align=centertop notify=no wrapped=no opaque=no forecolor=(63,73,103) bkgcolor=(0,0,0) gutters=(2,2) textoffsets=(0,0) >
         <LEGACY clsid=GZWinText iid=IGZWinText area=(354,0,454,21) fillcolor=(0,0,0) caption="High" winflag_visible=yes winflag_enabled=yes winflag_moveable=yes winflag_sizeable=no winflag_sortable=no winflag_pbuff=no winflag_pbufftrans=yes winflag_pbufferase=yes winflag_pbuffvid=no winflag_alphablend=no winflag_acceptfocus=yes winflag_mousetrans=no winflag_ignoremouse=yes font=GenBodyMedium align=righttop notify=no wrapped=no opaque=no forecolor=(63,73,103) bkgcolor=(0,0,0) gutters=(2,2) textoffsets=(0,0) >
         <LEGACY clsid=GZWinText iid=IGZWinText area=(4,20,148,41) fillcolor=(0,0,0) caption="Visual Effects" winflag_visible=yes winflag_enabled=yes winflag_moveable=yes winflag_sizeable=no winflag_sortable=no winflag_pbuff=no winflag_pbufftrans=yes winflag_pbufferase=yes winflag_pbuffvid=no winflag_alphablend=no winflag_acceptfocus=yes winflag_mousetrans=no winflag_ignoremouse=yes font=GenBodyMedium align=lefttop notify=no wrapped=no opaque=no forecolor=(63,73,103) bkgcolor=(0,0,0) gutters=(2,2) textoffsets=(0,0) >
         <LEGACY clsid=GZWinSlider iid=IGZWinSlider id=0x7d3e5a30 area=(150,21,454,39) fillcolor=(0,0,0) winflag_visible=yes winflag_enabled=yes winflag_moveable=yes winflag_sizeable=no winflag_sortable=no winflag_pbuff=yes winflag_pbufftrans=yes winflag_pbufferase=yes winflag_pbuffvid=no winflag_alphablend=yes winflag_acceptfocus=yes winflag_mousetrans=no winflag_ignoremouse=no minmaxvalue=(0,10) direction=horizontal image={46a006b0,46a006a7} initvalue=10 >
         <LEGACY clsid=GZWinText iid=IGZWinText area=(4,42,148,63) fillcolor=(0,0,0) caption="# of Cars/Sims" winflag_visible=yes winflag_enabled=yes winflag_moveable=yes winflag_sizeable=no winflag_sortable=no winflag_pbuff=no winflag_pbufftrans=yes winflag_pbufferase=yes winflag_pbuffvid=no winflag_alphablend=no winflag_acceptfocus=yes winflag_mousetrans=no winflag_ignoremouse=yes font=GenBodyMedium align=lefttop notify=no wrapped=no opaque=no forecolor=(63,73,103) bkgcolor=(0,0,0) gutters=(2,2) textoffsets=(0,0) >
         <LEGACY clsid=GZWinSlider iid=IGZWinSlider id=0x7d3e5a31 area=(150,43,454,61) fillcolor=(0,0,0) winflag_visible=yes winflag_enabled=yes winflag_moveable=yes winflag_sizeable=no winflag_sortable=no winflag_pbuff=yes winflag_pbufftrans=yes winflag_pbufferase=yes winflag_pbuffvid=no winflag_alphablend=yes winflag_acceptfocus=yes winflag_mousetrans=no winflag_ignoremouse=no minmaxvalue=(0,10) direction=horizontal image={46a006b0,46a006a7} initvalue=10 >
         <LEGACY clsid=GZWinText iid=IGZWinText area=(4,64,148,85) fillcolor=(0,0,0) caption="Shadows" winflag_visible=yes winflag_enabled=yes winflag_moveable=yes winflag_sizeable=no winflag_sortable=no winflag_pbuff=no winflag_pbufftrans=yes winflag_pbufferase=yes winflag_pbuffvid=no winflag_alphablend=no winflag_acceptfocus=yes winflag_mousetrans=no winflag_ignoremouse=yes font=GenBodyMedium align=lefttop notify=no wrapped=no opaque=no forecolor=(63,73,103) bkgcolor=(0,0,0) gutters=(2,2) textoffsets=(0,0) >
         <LEGACY clsid=GZWinSlider iid=IGZWinSlider id=0x7d3e5a32 area=(150,65,454,83) fillcolor=(0,0,0) winflag_visible=yes winflag_enabled=yes winflag_moveable=yes winflag_sizeable=no winflag_sortable=no winflag_pbuff=yes winflag_pbufftrans=yes winflag_pbufferase=yes winflag_pbuffvid=no winflag_alphablend=yes winflag_acceptfocus=yes winflag_mousetrans=no winflag_ignoremouse=no minmaxvalue=(0,10) direction=horizontal image={46a006b0,46a006a7} initvalue=10 >
         <LEGACY clsid=GZWinText iid=IGZWinText area=(4,86,148,107) fillcolor=(0,0,0) caption="Building Draw Speed" winflag_visible=yes winflag_enabled=yes winflag_moveable=yes winflag_sizeable=no winflag_sortable=no winflag_pbuff=no winflag_pbufftrans=yes winflag_pbufferase=yes winflag_pbuffvid=no winflag_alphablend=no winflag_acceptfocus=yes winflag_mousetrans=no winflag_ignoremouse=yes font=GenBodyMedium align=lefttop notify=no wrapped=no opaque=no forecolor=(63,73,103) bkgcolor=(0,0,0) gutters=(2,2) textoffsets=(0,0) >
         <LEGACY clsid=GZWinSlider iid=IGZWinSlider id=0x7d3e5a33 area=(150,87,454,105) fillcolor=(0,0,0) winflag_visible=yes winflag_enabled=yes winflag_moveable=yes winflag_sizeable=no winflag_sortable=no winflag_pbuff=yes winflag_pbufftrans=yes winflag_pbufferase=yes winflag_pbuffvid=no winflag_alphablend=yes winflag_acceptfocus=yes winflag_mousetrans=no winflag_ignoremouse=no minmaxvalue=(0,2) direction=horizontal image={46a006b0,46a006a7} initvalue=2 >
         <LEGACY clsid=GZWinText iid=IGZWinText area=(4,108,148,129) fillcolor=(0,0,0) caption="Texture Quality" winflag_visible=yes winflag_enabled=yes winflag_moveable=yes winflag_sizeable=no winflag_sortable=no winflag_pbuff=no winflag_pbufftrans=yes winflag_pbufferase=yes winflag_pbuffvid=no winflag_alphablend=no winflag_acceptfocus=yes winflag_mousetrans=no winflag_ignoremouse=yes font=GenBodyMedium align=lefttop notify=no wrapped=no opaque=no forecolor=(63,73,103) bkgcolor=(0,0,0) gutters=(2,2) textoffsets=(0,0) >
         <LEGACY clsid=GZWinSlider iid=IGZWinSlider id=0x7d3e5a34 area=(150,109,454,127) fillcolor=(0,0,0) winflag_visible=yes winflag_enabled=yes winflag_moveable=yes winflag_sizeable=no winflag_sortable=no winflag_pbuff=yes winflag_pbufftrans=yes winflag_pbufferase=yes winflag_pbuffvid=no winflag_alphablend=yes winflag_acceptfocus=yes winflag_mousetrans=no winflag_ignoremouse=no minmaxvalue=(0,2) direction=horizontal image={46a006b0,46a006a7} initvalue=2 >
         <LEGACY clsid=GZWinText iid=IGZWinText area=(4,130,148,151) fillcolor=(0,0,0) caption="City Detail" winflag_visible=yes winflag_enabled=yes winflag_moveable=yes winflag_sizeable=no winflag_sortable=no winflag_pbuff=no winflag_pbufftrans=yes winflag_pbufferase=yes winflag_pbuffvid=no winflag_alphablend=no winflag_acceptfocus=yes winflag_mousetrans=no winflag_ignoremouse=yes font=GenBodyMedium align=lefttop notify=no wrapped=no opaque=no forecolor=(63,73,103) bkgcolor=(0,0,0) gutters=(2,2) textoffsets=(0,0) >
         <LEGACY clsid=GZWinSlider iid=IGZWinSlider id=0x7d3e5a35 area=(150,131,454,149) fillcolor=(0,0,0) winflag_visible=yes winflag_enabled=yes winflag_moveable=yes winflag_sizeable=no winflag_sortable=no winflag_pbuff=yes winflag_pbufftrans=yes winflag_pbufferase=yes winflag_pbuffvid=no winflag_alphablend=yes winflag_acceptfocus=yes winflag_mousetrans=no winflag_ignoremouse=no minmaxvalue=(0,10) direction=horizontal image={46a006b0,46a006a7} initvalue=10 >
         <LEGACY clsid=GZWinFlatRect iid=IGZWinFlatRect area=(9,157,457,158) fillcolor=(0,0,0) winflag_visible=yes winflag_enabled=yes winflag_moveable=yes winflag_sizeable=no winflag_sortable=no winflag_pbuff=yes winflag_pbufftrans=yes winflag_pbufferase=yes winflag_pbuffvid=no winflag_alphablend=no winflag_acceptfocus=yes winflag_mousetrans=no winflag_ignoremouse=no colorleft=(0,0,0) colortop=(0,0,0) colorright=(0,0,0) colorbottom=(0,0,0) >
         <LEGACY clsid=GZWinBtn iid=IGZWinBtn id=0x7d3e5a40 area=(8,167,24,183) fillcolor=(204,204,204) winflag_visible=yes winflag_enabled=yes winflag_moveable=yes winflag_sizeable=no winflag_sortable=no winflag_pbuff=yes winflag_pbufftrans=yes winflag_pbufferase=yes winflag_pbuffvid=no winflag_alphablend=no winflag_acceptfocus=yes winflag_mousetrans=no winflag_ignoremouse=no image={46a006b0,14416245} toggle=off triggerondown=off showcaption=no fill=yes autosize=no wrapcaption=no shiftcaption=no tips=no tipsdelay=no tipstimeout=no style=radiocheck gutters=(0,0,0,0) tiptext="" tipoffsets=(0,0) tipflag=0x01000000 align=center btnclicksnd={ca4d1943,2a5c322b} >
         <LEGACY clsid=GZWinText iid=IGZWinText area=(29,165,253,186) fillcolor=(0,0,0) caption="Clouds/Fog" winflag_visible=yes winflag_enabled=yes winflag_moveable=yes winflag_sizeable=no winflag_sortable=no winflag_pbuff=no winflag_pbufftrans=yes winflag_pbufferase=yes winflag_pbuffvid=no winflag_alphablend=no winflag_acceptfocus=yes winflag_mousetrans=no winflag_ignoremouse=yes font=GenBodyMedium align=lefttop notify=no wrapped=no opaque=no forecolor=(63,73,103) bkgcolor=(0,0,0) gutters=(2,2) textoffsets=(0,0) >
         <LEGACY clsid=GZWinBtn iid=IGZWinBtn id=0x7d3e5a41 area=(8,187,24,203) fillcolor=(204,204,204) winflag_visible=yes winflag_enabled=yes winflag_moveable=yes winflag_sizeable=no winflag_sortable=no winflag_pbuff=yes winflag_pbufftrans=yes winflag_pbufferase=yes winflag_pbuffvid=no winflag_alphablend=no winflag_acceptfocus=yes winflag_mousetrans=no winflag_ignoremouse=no image={46a006b0,14416245} toggle=off triggerondown=off showcaption=no fill=yes autosize=no wrapcaption=no shiftcaption=no tips=no tipsdelay=no tipstimeout=no style=radiocheck gutters=(0,0,0,0) tiptext="" tipoffsets=(0,0) tipflag=0x01000000 align=center btnclicksnd={ca4d1943,2a5c322b} >
         <LEGACY clsid=GZWinText iid=IGZWinText area=(29,185,253,206) fillcolor=(0,0,0) caption="Waves" winflag_visible=yes winflag_enabled=yes winflag_moveable=yes winflag_sizeable=no winflag_sortable=no winflag_pbuff=no winflag_pbufftrans=yes winflag_pbufferase=yes winflag_pbuffvid=no winflag_alphablend=no winflag_acceptfocus=yes winflag_mousetrans=no winflag_ignoremouse=yes font=GenBodyMedium align=lefttop notify=no wrapped=no opaque=no forecolor=(63,73,103) bkgcolor=(0,0,0) gutters=(2,2) textoffsets=(0,0) >
         <LEGACY clsid=GZWinBtn iid=IGZWinBtn id=0x7d3e5a42 area=(8,207,24,223) fillcolor=(204,204,204) winflag_visible=yes winflag_enabled=yes winflag_moveable=yes winflag_sizeable=no winflag_sortable=no winflag_pbuff=yes winflag_pbufftrans=yes winflag_pbufferase=yes winflag_pbuffvid=no winflag_alphablend=no winflag_acceptfocus=yes winflag_mousetrans=no winflag_ignoremouse=no image={46a006b0,14416245} toggle=off triggerondown=off showcaption=no fill=yes autosize=no wrapcaption=no shiftcaption=no tips=no tipsdelay=no tipstimeout=no style=radiocheck gutters=(0,0,0,0) tiptext="" tipoffsets=(0,0) tipflag=0x01000000 align=center btnclicksnd={ca4d1943,2a5c322b} >
         <LEGACY clsid=GZWinText iid=IGZWinText area=(29,205,253,226) fillcolor=(0,0,0) caption="UI Translucency" winflag_visible=yes winflag_enabled=yes winflag_moveable=yes winflag_sizeable=no winflag_sortable=no winflag_pbuff=no winflag_pbufftrans=yes winflag_pbufferase=yes winflag_pbuffvid=no winflag_alphablend=no winflag_acceptfocus=yes winflag_mousetrans=no winflag_ignoremouse=yes font=GenBodyMedium align=lefttop notify=no wrapped=no opaque=no forecolor=(63,73,103) bkgcolor=(0,0,0) gutters=(2,2) textoffsets=(0,0) >
         <LEGACY clsid=GZWinBtn iid=IGZWinBtn id=0x7d3e5a43 area=(8,227,24,243) fillcolor=(204,204,204) winflag_visible=yes winflag_enabled=yes winflag_moveable=yes winflag_sizeable=no winflag_sortable=no winflag_pbuff=yes winflag_pbufftrans=yes winflag_pbufferase=yes winflag_pbuffvid=no winflag_alphablend=no winflag_acceptfocus=yes winflag_mousetrans=no winflag_ignoremouse=no image={46a006b0,14416245} toggle=off triggerondown=off showcaption=no fill=yes autosize=no wrapcaption=no shiftcaption=no tips=no tipsdelay=no tipstimeout=no style=radiocheck gutters=(0,0,0,0) tiptext="" tipoffsets=(0,0) tipflag=0x01000000 align=center btnclicksnd={ca4d1943,2a5c322b} >
)script"
			R"script(         <LEGACY clsid=GZWinText iid=IGZWinText area=(29,225,253,246) fillcolor=(0,0,0) caption="Color Cursor" winflag_visible=yes winflag_enabled=yes winflag_moveable=yes winflag_sizeable=no winflag_sortable=no winflag_pbuff=no winflag_pbufftrans=yes winflag_pbufferase=yes winflag_pbuffvid=no winflag_alphablend=no winflag_acceptfocus=yes winflag_mousetrans=no winflag_ignoremouse=yes font=GenBodyMedium align=lefttop notify=no wrapped=no opaque=no forecolor=(63,73,103) bkgcolor=(0,0,0) gutters=(2,2) textoffsets=(0,0) >
         <LEGACY clsid=GZWinBtn iid=IGZWinBtn id=0x7d3e5a44 area=(8,247,24,263) fillcolor=(204,204,204) winflag_visible=yes winflag_enabled=yes winflag_moveable=yes winflag_sizeable=no winflag_sortable=no winflag_pbuff=yes winflag_pbufftrans=yes winflag_pbufferase=yes winflag_pbuffvid=no winflag_alphablend=no winflag_acceptfocus=yes winflag_mousetrans=no winflag_ignoremouse=no image={46a006b0,14416245} toggle=off triggerondown=off showcaption=no fill=yes autosize=no wrapcaption=no shiftcaption=no tips=no tipsdelay=no tipstimeout=no style=radiocheck gutters=(0,0,0,0) tiptext="" tipoffsets=(0,0) tipflag=0x01000000 align=center btnclicksnd={ca4d1943,2a5c322b} >
         <LEGACY clsid=GZWinText iid=IGZWinText area=(29,245,253,266) fillcolor=(0,0,0) caption="Variable Speed Automata" winflag_visible=yes winflag_enabled=yes winflag_moveable=yes winflag_sizeable=no winflag_sortable=no winflag_pbuff=no winflag_pbufftrans=yes winflag_pbufferase=yes winflag_pbuffvid=no winflag_alphablend=no winflag_acceptfocus=yes winflag_mousetrans=no winflag_ignoremouse=yes font=GenBodyMedium align=lefttop notify=no wrapped=no opaque=no forecolor=(63,73,103) bkgcolor=(0,0,0) gutters=(2,2) textoffsets=(0,0) >
         <LEGACY clsid=GZWinText iid=IGZWinText area=(266,165,457,186) fillcolor=(0,0,0) caption="Screen Size" winflag_visible=yes winflag_enabled=yes winflag_moveable=yes winflag_sizeable=no winflag_sortable=no winflag_pbuff=no winflag_pbufftrans=yes winflag_pbufferase=yes winflag_pbuffvid=no winflag_alphablend=no winflag_acceptfocus=yes winflag_mousetrans=no winflag_ignoremouse=yes font=GenBodyMedium align=lefttop notify=no wrapped=no opaque=no forecolor=(63,73,103) bkgcolor=(0,0,0) gutters=(2,2) textoffsets=(0,0) >
         <LEGACY clsid=GZWinText iid=IGZWinText area=(266,213,457,234) fillcolor=(0,0,0) caption="Window Mode" winflag_visible=yes winflag_enabled=yes winflag_moveable=yes winflag_sizeable=no winflag_sortable=no winflag_pbuff=no winflag_pbufftrans=yes winflag_pbufferase=yes winflag_pbuffvid=no winflag_alphablend=no winflag_acceptfocus=yes winflag_mousetrans=no winflag_ignoremouse=yes font=GenBodyMedium align=lefttop notify=no wrapped=no opaque=no forecolor=(63,73,103) bkgcolor=(0,0,0) gutters=(2,2) textoffsets=(0,0) >
         <LEGACY clsid=GZWinBtn iid=IGZWinBtn id=0x7d3e5a51 area=(270,235,286,251) fillcolor=(204,204,204) winflag_visible=yes winflag_enabled=yes winflag_moveable=yes winflag_sizeable=no winflag_sortable=no winflag_pbuff=yes winflag_pbufftrans=yes winflag_pbufferase=yes winflag_pbuffvid=no winflag_alphablend=no winflag_acceptfocus=yes winflag_mousetrans=no winflag_ignoremouse=no image={1abe787d,14416246} toggle=off triggerondown=off showcaption=no fill=yes autosize=no wrapcaption=no shiftcaption=no tips=no tipsdelay=no tipstimeout=no style=radiocheck gutters=(0,0,0,0) tiptext="" tipoffsets=(0,0) tipflag=0x01000000 align=center btnclicksnd={ca4d1943,2a5c322b} >
         <LEGACY clsid=GZWinText iid=IGZWinText area=(293,233,457,254) fillcolor=(0,0,0) caption="Fullscreen" winflag_visible=yes winflag_enabled=yes winflag_moveable=yes winflag_sizeable=no winflag_sortable=no winflag_pbuff=no winflag_pbufftrans=yes winflag_pbufferase=yes winflag_pbuffvid=no winflag_alphablend=no winflag_acceptfocus=yes winflag_mousetrans=no winflag_ignoremouse=yes font=GenBodyMedium align=lefttop notify=no wrapped=no opaque=no forecolor=(63,73,103) bkgcolor=(0,0,0) gutters=(2,2) textoffsets=(0,0) >
         <LEGACY clsid=GZWinBtn iid=IGZWinBtn id=0x7d3e5a52 area=(270,255,286,271) fillcolor=(204,204,204) winflag_visible=yes winflag_enabled=yes winflag_moveable=yes winflag_sizeable=no winflag_sortable=no winflag_pbuff=yes winflag_pbufftrans=yes winflag_pbufferase=yes winflag_pbuffvid=no winflag_alphablend=no winflag_acceptfocus=yes winflag_mousetrans=no winflag_ignoremouse=no image={1abe787d,14416246} toggle=off triggerondown=off showcaption=no fill=yes autosize=no wrapcaption=no shiftcaption=no tips=no tipsdelay=no tipstimeout=no style=radiocheck gutters=(0,0,0,0) tiptext="" tipoffsets=(0,0) tipflag=0x01000000 align=center btnclicksnd={ca4d1943,2a5c322b} >
         <LEGACY clsid=GZWinText iid=IGZWinText area=(293,253,457,274) fillcolor=(0,0,0) caption="Borderless" winflag_visible=yes winflag_enabled=yes winflag_moveable=yes winflag_sizeable=no winflag_sortable=no winflag_pbuff=no winflag_pbufftrans=yes winflag_pbufferase=yes winflag_pbuffvid=no winflag_alphablend=no winflag_acceptfocus=yes winflag_mousetrans=no winflag_ignoremouse=yes font=GenBodyMedium align=lefttop notify=no wrapped=no opaque=no forecolor=(63,73,103) bkgcolor=(0,0,0) gutters=(2,2) textoffsets=(0,0) >
         <LEGACY clsid=GZWinBtn iid=IGZWinBtn id=0x7d3e5a53 area=(270,275,286,291) fillcolor=(204,204,204) winflag_visible=yes winflag_enabled=yes winflag_moveable=yes winflag_sizeable=no winflag_sortable=no winflag_pbuff=yes winflag_pbufftrans=yes winflag_pbufferase=yes winflag_pbuffvid=no winflag_alphablend=no winflag_acceptfocus=yes winflag_mousetrans=no winflag_ignoremouse=no image={1abe787d,14416246} toggle=off triggerondown=off showcaption=no fill=yes autosize=no wrapcaption=no shiftcaption=no tips=no tipsdelay=no tipstimeout=no style=radiocheck gutters=(0,0,0,0) tiptext="" tipoffsets=(0,0) tipflag=0x01000000 align=center btnclicksnd={ca4d1943,2a5c322b} >
         <LEGACY clsid=GZWinText iid=IGZWinText area=(293,273,457,294) fillcolor=(0,0,0) caption="Windowed" winflag_visible=yes winflag_enabled=yes winflag_moveable=yes winflag_sizeable=no winflag_sortable=no winflag_pbuff=no winflag_pbufftrans=yes winflag_pbufferase=yes winflag_pbuffvid=no winflag_alphablend=no winflag_acceptfocus=yes winflag_mousetrans=no winflag_ignoremouse=yes font=GenBodyMedium align=lefttop notify=no wrapped=no opaque=no forecolor=(63,73,103) bkgcolor=(0,0,0) gutters=(2,2) textoffsets=(0,0) >
)script"
			R"script(         <LEGACY clsid=GZWinFlatRect iid=IGZWinFlatRect area=(9,298,457,299) fillcolor=(0,0,0) winflag_visible=yes winflag_enabled=yes winflag_moveable=yes winflag_sizeable=no winflag_sortable=no winflag_pbuff=yes winflag_pbufftrans=yes winflag_pbufferase=yes winflag_pbuffvid=no winflag_alphablend=no winflag_acceptfocus=yes winflag_mousetrans=no winflag_ignoremouse=no colorleft=(0,0,0) colortop=(0,0,0) colorright=(0,0,0) colorbottom=(0,0,0) >
         <LEGACY clsid=GZWinText iid=IGZWinText area=(4,302,457,323) fillcolor=(0,0,0) caption="Renderer" winflag_visible=yes winflag_enabled=yes winflag_moveable=yes winflag_sizeable=no winflag_sortable=no winflag_pbuff=no winflag_pbufftrans=yes winflag_pbufferase=yes winflag_pbuffvid=no winflag_alphablend=no winflag_acceptfocus=yes winflag_mousetrans=no winflag_ignoremouse=yes font=GenBodyMedium align=lefttop notify=no wrapped=no opaque=no forecolor=(63,73,103) bkgcolor=(0,0,0) gutters=(2,2) textoffsets=(0,0) >
         <LEGACY clsid=GZWinBtn iid=IGZWinBtn id=0x7d3e5a60 area=(8,324,24,340) fillcolor=(204,204,204) winflag_visible=yes winflag_enabled=yes winflag_moveable=yes winflag_sizeable=no winflag_sortable=no winflag_pbuff=yes winflag_pbufftrans=yes winflag_pbufferase=yes winflag_pbuffvid=no winflag_alphablend=no winflag_acceptfocus=yes winflag_mousetrans=no winflag_ignoremouse=no image={1abe787d,14416246} toggle=off triggerondown=off showcaption=no fill=yes autosize=no wrapcaption=no shiftcaption=no tips=no tipsdelay=no tipstimeout=no style=radiocheck gutters=(0,0,0,0) tiptext="" tipoffsets=(0,0) tipflag=0x01000000 align=center btnclicksnd={ca4d1943,2a5c322b} >
         <LEGACY clsid=GZWinText iid=IGZWinText id=0x7d3e5a64 area=(29,322,457,343) fillcolor=(0,0,0) caption="Vulkan" winflag_visible=yes winflag_enabled=yes winflag_moveable=yes winflag_sizeable=no winflag_sortable=no winflag_pbuff=no winflag_pbufftrans=yes winflag_pbufferase=yes winflag_pbuffvid=no winflag_alphablend=no winflag_acceptfocus=yes winflag_mousetrans=no winflag_ignoremouse=yes font=GenBodyMedium align=lefttop notify=no wrapped=no opaque=no forecolor=(63,73,103) bkgcolor=(0,0,0) gutters=(2,2) textoffsets=(0,0) >
         <LEGACY clsid=GZWinText iid=IGZWinText id=0x7d3e5a68 area=(29,322,457,343) fillcolor=(0,0,0) caption="Vulkan" winflag_visible=no winflag_enabled=yes winflag_moveable=yes winflag_sizeable=no winflag_sortable=no winflag_pbuff=no winflag_pbufftrans=yes winflag_pbufferase=yes winflag_pbuffvid=no winflag_alphablend=no winflag_acceptfocus=yes winflag_mousetrans=no winflag_ignoremouse=yes font=GenBodyMedium align=lefttop notify=no wrapped=no opaque=no forecolor=(150,150,150) bkgcolor=(0,0,0) gutters=(2,2) textoffsets=(0,0) >
         <LEGACY clsid=GZWinBtn iid=IGZWinBtn id=0x7d3e5a61 area=(8,344,24,360) fillcolor=(204,204,204) winflag_visible=yes winflag_enabled=yes winflag_moveable=yes winflag_sizeable=no winflag_sortable=no winflag_pbuff=yes winflag_pbufftrans=yes winflag_pbufferase=yes winflag_pbuffvid=no winflag_alphablend=no winflag_acceptfocus=yes winflag_mousetrans=no winflag_ignoremouse=no image={1abe787d,14416246} toggle=off triggerondown=off showcaption=no fill=yes autosize=no wrapcaption=no shiftcaption=no tips=no tipsdelay=no tipstimeout=no style=radiocheck gutters=(0,0,0,0) tiptext="" tipoffsets=(0,0) tipflag=0x01000000 align=center btnclicksnd={ca4d1943,2a5c322b} >
         <LEGACY clsid=GZWinText iid=IGZWinText id=0x7d3e5a65 area=(29,342,457,363) fillcolor=(0,0,0) caption="DirectX 11" winflag_visible=yes winflag_enabled=yes winflag_moveable=yes winflag_sizeable=no winflag_sortable=no winflag_pbuff=no winflag_pbufftrans=yes winflag_pbufferase=yes winflag_pbuffvid=no winflag_alphablend=no winflag_acceptfocus=yes winflag_mousetrans=no winflag_ignoremouse=yes font=GenBodyMedium align=lefttop notify=no wrapped=no opaque=no forecolor=(63,73,103) bkgcolor=(0,0,0) gutters=(2,2) textoffsets=(0,0) >
         <LEGACY clsid=GZWinText iid=IGZWinText id=0x7d3e5a69 area=(29,342,457,363) fillcolor=(0,0,0) caption="DirectX 11" winflag_visible=no winflag_enabled=yes winflag_moveable=yes winflag_sizeable=no winflag_sortable=no winflag_pbuff=no winflag_pbufftrans=yes winflag_pbufferase=yes winflag_pbuffvid=no winflag_alphablend=no winflag_acceptfocus=yes winflag_mousetrans=no winflag_ignoremouse=yes font=GenBodyMedium align=lefttop notify=no wrapped=no opaque=no forecolor=(150,150,150) bkgcolor=(0,0,0) gutters=(2,2) textoffsets=(0,0) >
         <LEGACY clsid=GZWinBtn iid=IGZWinBtn id=0x7d3e5a62 area=(8,364,24,380) fillcolor=(204,204,204) winflag_visible=yes winflag_enabled=yes winflag_moveable=yes winflag_sizeable=no winflag_sortable=no winflag_pbuff=yes winflag_pbufftrans=yes winflag_pbufferase=yes winflag_pbuffvid=no winflag_alphablend=no winflag_acceptfocus=yes winflag_mousetrans=no winflag_ignoremouse=no image={1abe787d,14416246} toggle=off triggerondown=off showcaption=no fill=yes autosize=no wrapcaption=no shiftcaption=no tips=no tipsdelay=no tipstimeout=no style=radiocheck gutters=(0,0,0,0) tiptext="" tipoffsets=(0,0) tipflag=0x01000000 align=center btnclicksnd={ca4d1943,2a5c322b} >
         <LEGACY clsid=GZWinText iid=IGZWinText id=0x7d3e5a66 area=(29,362,457,383) fillcolor=(0,0,0) caption="Software" winflag_visible=yes winflag_enabled=yes winflag_moveable=yes winflag_sizeable=no winflag_sortable=no winflag_pbuff=no winflag_pbufftrans=yes winflag_pbufferase=yes winflag_pbuffvid=no winflag_alphablend=no winflag_acceptfocus=yes winflag_mousetrans=no winflag_ignoremouse=yes font=GenBodyMedium align=lefttop notify=no wrapped=no opaque=no forecolor=(63,73,103) bkgcolor=(0,0,0) gutters=(2,2) textoffsets=(0,0) >
         <LEGACY clsid=GZWinText iid=IGZWinText id=0x7d3e5a6a area=(29,362,457,383) fillcolor=(0,0,0) caption="Software" winflag_visible=no winflag_enabled=yes winflag_moveable=yes winflag_sizeable=no winflag_sortable=no winflag_pbuff=no winflag_pbufftrans=yes winflag_pbufferase=yes winflag_pbuffvid=no winflag_alphablend=no winflag_acceptfocus=yes winflag_mousetrans=no winflag_ignoremouse=yes font=GenBodyMedium align=lefttop notify=no wrapped=no opaque=no forecolor=(150,150,150) bkgcolor=(0,0,0) gutters=(2,2) textoffsets=(0,0) >
         <LEGACY clsid=GZWinBtn iid=IGZWinBtn id=0x7d3e5a63 area=(8,384,24,400) fillcolor=(204,204,204) winflag_visible=yes winflag_enabled=yes winflag_moveable=yes winflag_sizeable=no winflag_sortable=no winflag_pbuff=yes winflag_pbufftrans=yes winflag_pbufferase=yes winflag_pbuffvid=no winflag_alphablend=no winflag_acceptfocus=yes winflag_mousetrans=no winflag_ignoremouse=no image={1abe787d,14416246} toggle=off triggerondown=off showcaption=no fill=yes autosize=no wrapcaption=no shiftcaption=no tips=no tipsdelay=no tipstimeout=no style=radiocheck gutters=(0,0,0,0) tiptext="" tipoffsets=(0,0) tipflag=0x01000000 align=center btnclicksnd={ca4d1943,2a5c322b} >
         <LEGACY clsid=GZWinText iid=IGZWinText id=0x7d3e5a67 area=(29,382,457,403) fillcolor=(0,0,0) caption="Legacy Hardware" winflag_visible=yes winflag_enabled=yes winflag_moveable=yes winflag_sizeable=no winflag_sortable=no winflag_pbuff=no winflag_pbufftrans=yes winflag_pbufferase=yes winflag_pbuffvid=no winflag_alphablend=no winflag_acceptfocus=yes winflag_mousetrans=no winflag_ignoremouse=yes font=GenBodyMedium align=lefttop notify=no wrapped=no opaque=no forecolor=(63,73,103) bkgcolor=(0,0,0) gutters=(2,2) textoffsets=(0,0) >
         <LEGACY clsid=GZWinText iid=IGZWinText id=0x7d3e5a6b area=(29,382,457,403) fillcolor=(0,0,0) caption="Legacy Hardware" winflag_visible=no winflag_enabled=yes winflag_moveable=yes winflag_sizeable=no winflag_sortable=no winflag_pbuff=no winflag_pbufftrans=yes winflag_pbufferase=yes winflag_pbuffvid=no winflag_alphablend=no winflag_acceptfocus=yes winflag_mousetrans=no winflag_ignoremouse=yes font=GenBodyMedium align=lefttop notify=no wrapped=no opaque=no forecolor=(150,150,150) bkgcolor=(0,0,0) gutters=(2,2) textoffsets=(0,0) >
      </CHILDREN>
      <LEGACY clsid=GZWinCombo iid=IGZWinCombo id=0x7d3e5a50 area=(285,224,455,244) fillcolor=(222,232,227) winflag_visible=yes winflag_enabled=yes winflag_moveable=no winflag_sizeable=no winflag_sortable=no winflag_pbuff=no winflag_pbufftrans=yes winflag_pbufferase=yes winflag_pbuffvid=no winflag_alphablend=yes winflag_acceptfocus=yes winflag_mousetrans=no winflag_ignoremouse=no font=GenBodyMedium colorfontnormal=(63,73,103) colorfontdisabled=(150,150,150) colorfonthilited=(255,255,255) highlightcolor=(17,34,102) editable=no outlinecolor=(0,0,0) initselection=-1 combodownarrowrect=(0,0,64,15) combodowncolor=(204,204,204) buttongutter=1 gutters=(3,2) >
      <LEGACY clsid=GZWinFlatRect iid=IGZWinFlatRect area=(9,453,487,483) fillcolor=(156,178,194) winflag_visible=yes winflag_enabled=yes winflag_moveable=yes winflag_sizeable=no winflag_sortable=no winflag_pbuff=yes winflag_pbufftrans=yes winflag_pbufferase=yes winflag_pbuffvid=no winflag_alphablend=yes winflag_acceptfocus=yes winflag_mousetrans=no winflag_ignoremouse=no colorleft=(0,0,0) colortop=(0,0,0) colorright=(0,0,0) colorbottom=(0,0,0) style=nofill >
      <CHILDREN>
         <LEGACY clsid=GZWinBtn iid=IGZWinBtn id=0x7d3e5a20 area=(0,0,158,30) fillcolor=(204,204,204) caption="Accept" winflag_visible=yes winflag_enabled=yes winflag_moveable=yes winflag_sizeable=no winflag_sortable=no winflag_pbuff=no winflag_pbufftrans=yes winflag_pbufferase=yes winflag_pbuffvid=no winflag_alphablend=no winflag_acceptfocus=yes winflag_mousetrans=no winflag_ignoremouse=no image={46a006b0,144161eb} font=GenButton colorfontnormal=(63,73,103) colorfontdisabled=(102,102,102) colorfonthilited=(63,73,103) colorfontnormalbkg=(0,0,0) colorfontdisabledbkg=(0,0,0) colorfonthilitedbkg=(0,0,0) toggle=off triggerondown=off showcaption=yes fill=yes autosize=no wrapcaption=no shiftcaption=yes tips=no tipsdelay=no tipstimeout=no style=standard gutters=(0,0,0,0) tiptext="" tipoffsets=(0,0) tipflag=0x01000000 align=center btnclicksnd={ca47efd9,4a5c31d7} >
         <LEGACY clsid=GZWinBtn iid=IGZWinBtn id=0x7d3e5a21 area=(160,0,318,30) fillcolor=(204,204,204) caption="Cancel" winflag_visible=yes winflag_enabled=yes winflag_moveable=yes winflag_sizeable=no winflag_sortable=no winflag_pbuff=no winflag_pbufftrans=yes winflag_pbufferase=yes winflag_pbuffvid=no winflag_alphablend=no winflag_acceptfocus=yes winflag_mousetrans=no winflag_ignoremouse=no image={46a006b0,144161eb} font=GenButton colorfontnormal=(63,73,103) colorfontdisabled=(102,102,102) colorfonthilited=(63,73,103) colorfontnormalbkg=(0,0,0) colorfontdisabledbkg=(0,0,0) colorfonthilitedbkg=(0,0,0) toggle=off triggerondown=off showcaption=yes fill=yes autosize=no wrapcaption=no shiftcaption=yes tips=no tipsdelay=no tipstimeout=no style=standard gutters=(0,0,0,0) tiptext="" tipoffsets=(0,0) tipflag=0x01000000 align=center btnclicksnd={ca47efd9,4a5c31d7} >
         <LEGACY clsid=GZWinBtn iid=IGZWinBtn id=0x7d3e5a22 area=(320,0,478,30) fillcolor=(204,204,204) caption="Default Settings" winflag_visible=yes winflag_enabled=yes winflag_moveable=yes winflag_sizeable=no winflag_sortable=no winflag_pbuff=no winflag_pbufftrans=yes winflag_pbufferase=yes winflag_pbuffvid=no winflag_alphablend=no winflag_acceptfocus=yes winflag_mousetrans=no winflag_ignoremouse=no image={46a006b0,144161eb} font=GenButton colorfontnormal=(63,73,103) colorfontdisabled=(102,102,102) colorfonthilited=(63,73,103) colorfontnormalbkg=(0,0,0) colorfontdisabledbkg=(0,0,0) colorfonthilitedbkg=(0,0,0) toggle=off triggerondown=off showcaption=yes fill=yes autosize=no wrapcaption=no shiftcaption=yes tips=no tipsdelay=no tipstimeout=no style=standard gutters=(0,0,0,0) tiptext="" tipoffsets=(0,0) tipflag=0x01000000 align=center btnclicksnd={ca47efd9,4a5c31d7} >
      </CHILDREN>
   </CHILDREN>
   <LEGACY clsid=GZWinGen iid=IGZWinGen id=0x7d3e5a13 area=(0,0,300,128) fillcolor=(204,204,204) winflag_visible=no winflag_enabled=yes winflag_moveable=yes winflag_sizeable=no winflag_sortable=yes winflag_pbuff=no winflag_pbufftrans=yes winflag_pbufferase=yes winflag_pbuffvid=no winflag_alphablend=yes winflag_acceptfocus=yes winflag_mousetrans=no winflag_ignoremouse=no image={1abe787d,14416240} blttype=edge userdata=0 moveable=yes sizeable=no defaultkeys=no titlebar=no fill=yes outline=no paint=yes sidebar=no gutters=(64,64) >
   <CHILDREN>
      <LEGACY clsid=GZWinBMP iid=IGZWinBMP area=(17,12,283,86) fillcolor=(0,0,0) winflag_visible=yes winflag_enabled=yes winflag_moveable=yes winflag_sizeable=no winflag_sortable=no winflag_pbuff=yes winflag_pbufftrans=yes winflag_pbufferase=yes winflag_pbuffvid=no winflag_alphablend=no winflag_acceptfocus=yes winflag_mousetrans=no winflag_ignoremouse=yes image={1abe787d,14416240} imagerect=(12,32,180,180) notify=no transparentbkg=no edgeimage=yes >
      <CHILDREN>
         <LEGACY clsid=GZWinText iid=IGZWinText id=0x7d3e5a15 area=(0,0,266,74) fillcolor=(0,0,0) caption="Screen size, window mode and UI translucency changes take effect the next time you start the game." winflag_visible=yes winflag_enabled=yes winflag_moveable=yes winflag_sizeable=no winflag_sortable=no winflag_pbuff=no winflag_pbufftrans=yes winflag_pbufferase=yes winflag_pbuffvid=no winflag_alphablend=no winflag_acceptfocus=yes winflag_mousetrans=no winflag_ignoremouse=yes font=GenBodyMedium align=lefttop notify=no wrapped=yes opaque=no forecolor=(63,73,103) bkgcolor=(0,0,0) gutters=(2,2) textoffsets=(0,0) >
      </CHILDREN>
      <LEGACY clsid=GZWinFlatRect iid=IGZWinFlatRect area=(141,90,291,120) fillcolor=(156,178,194) winflag_visible=yes winflag_enabled=yes winflag_moveable=yes winflag_sizeable=no winflag_sortable=no winflag_pbuff=yes winflag_pbufftrans=yes winflag_pbufferase=yes winflag_pbuffvid=no winflag_alphablend=yes winflag_acceptfocus=yes winflag_mousetrans=no winflag_ignoremouse=no colorleft=(0,0,0) colortop=(0,0,0) colorright=(0,0,0) colorbottom=(0,0,0) style=nofill >
      <CHILDREN>
         <LEGACY clsid=GZWinBtn iid=IGZWinBtn id=0x7d3e5a14 area=(0,0,150,30) fillcolor=(204,204,204) caption="Accept" winflag_visible=yes winflag_enabled=yes winflag_moveable=yes winflag_sizeable=no winflag_sortable=no winflag_pbuff=no winflag_pbufftrans=yes winflag_pbufferase=yes winflag_pbuffvid=no winflag_alphablend=no winflag_acceptfocus=yes winflag_mousetrans=no winflag_ignoremouse=no image={46a006b0,144161eb} font=GenButton colorfontnormal=(63,73,103) colorfontdisabled=(102,102,102) colorfonthilited=(63,73,103) colorfontnormalbkg=(0,0,0) colorfontdisabledbkg=(0,0,0) colorfonthilitedbkg=(0,0,0) toggle=off triggerondown=off showcaption=yes fill=yes autosize=no wrapcaption=no shiftcaption=yes tips=no tipsdelay=no tipstimeout=no style=standard gutters=(0,0,0,0) tiptext="" tipoffsets=(0,0) tipflag=0x01000000 align=center btnclicksnd={ca47efd9,4a5c31d7} >
      </CHILDREN>
   </CHILDREN>
</CHILDREN>
)script";

		constexpr UIScript SCRIPT = { SCRIPT_INSTANCE, SCRIPT_TEXT };
	}

	//// State

	namespace
	{
		// The game calls the replaced slot with no way to pass the plugin anything, so the
		// window procedure is held here, once per process like the window it runs.
		//
		// Its base class deletes it when the last reference goes (cRZUnknown), so it is made
		// on the heap, and this reference keeps it alive while windows take and drop theirs.
		// It was a plain object here while the base class only counted: the window letting
		// go of it would now delete an object that was never allocated.

		cRZAutoRefCount<cGraphicOptionsWinProc> winProc;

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

		/**
		 * A group's level in the video preferences. Each menu row has its own field, some a
		 * byte and some four, so the groups are spelt out rather than looked up.
		 */
		uint32_t PreferenceLevel(SC4VideoPreferences const& preferences, uint32_t group)
		{
			switch (group)
			{
			case OPTION_GROUP_VISUAL_EFFECTS:
				return preferences.visualEffects;

			case OPTION_GROUP_CARS_SIMS:
				return preferences.carsAnsSims;

			case OPTION_GROUP_SHADOWS:
				return preferences.shadows;

			case OPTION_GROUP_TEXTURE_QUALITY:
				return preferences.textureQuality;

			case OPTION_GROUP_CLOUDS_FOG:
				return preferences.bAtmosphericEffects;

			case OPTION_GROUP_WAVES:
				return preferences.bWaterEffects;

			case OPTION_GROUP_CURSOR:
				return preferences.cursorType;

			case OPTION_GROUP_TRANSLUCENCY:
				return preferences.bTranslucency;

			case OPTION_GROUP_CITY_DETAIL:
				return preferences.cityDetail;

			case OPTION_GROUP_VARIABLE_SPEED_AUTOMATA:
				return preferences.variableSpeedAutomata;

			case OPTION_GROUP_BUILDING_LOADER_SPEED:
				return preferences.buildingLoaderSpeedGroup;

			default:
				return 0;
			}
		}

		/** Sets a group's level in the video preferences, for the groups the window shows. */
		void SetPreferenceLevel(SC4VideoPreferences& preferences, uint32_t group, uint32_t level)
		{
			// Every level is 0 to 3, which the byte fields hold
			uint8_t const levelByte = static_cast<uint8_t>(level);

			switch (group)
			{
			case OPTION_GROUP_VISUAL_EFFECTS:
				preferences.visualEffects = levelByte;
				break;

			case OPTION_GROUP_CARS_SIMS:
				preferences.carsAnsSims = levelByte;
				break;

			case OPTION_GROUP_SHADOWS:
				preferences.shadows = levelByte;
				break;

			case OPTION_GROUP_TEXTURE_QUALITY:
				preferences.textureQuality = levelByte;
				break;

			case OPTION_GROUP_CLOUDS_FOG:
				preferences.bAtmosphericEffects = levelByte;
				break;

			case OPTION_GROUP_WAVES:
				preferences.bWaterEffects = levelByte;
				break;

			case OPTION_GROUP_CURSOR:
				preferences.cursorType = levelByte;
				break;

			case OPTION_GROUP_TRANSLUCENCY:
				preferences.bTranslucency = levelByte;
				break;

			case OPTION_GROUP_CITY_DETAIL:
				preferences.cityDetail = levelByte;
				break;

			case OPTION_GROUP_VARIABLE_SPEED_AUTOMATA:
				preferences.variableSpeedAutomata = level;
				break;

			case OPTION_GROUP_BUILDING_LOADER_SPEED:
				preferences.buildingLoaderSpeedGroup = level;
				break;

			default:
				break;
			}
		}

		/** Where a size is in the list, or -1 when it is not there. */
		int32_t FindScreenSize(std::vector<ScreenSize> const& sizes, uint32_t width, uint32_t height)
		{
			for (size_t index = 0; index < sizes.size(); ++index)
			{
				if (sizes[index].width == width && sizes[index].height == height)
				{
					// The list holds a few dozen sizes at most, which an int32_t indexes
					return static_cast<int32_t>(index);
				}
			}

			return -1;
		}

		/** Whether a comes before b in the dropdown: narrower first, then shorter. */
		bool IsSmallerScreenSize(ScreenSize const& a, ScreenSize const& b)
		{
			return (a.width != b.width) ? a.width < b.width : a.height < b.height;
		}

		/** Adds a size to the sorted list, where it belongs, unless it is there already. */
		void IncludeScreenSize(std::vector<ScreenSize>& sizes, ScreenSize size)
		{
			if (size.width == 0 || size.height == 0 || FindScreenSize(sizes, size.width, size.height) >= 0)
			{
				return;
			}

			sizes.insert(std::upper_bound(sizes.begin(), sizes.end(), size, IsSmallerScreenSize), size);
		}

		/** Tells the game's listeners that the preferences changed, as the stock window does. */
		void PostPreferencesChanged(void)
		{
			cRZAutoRefCount<cIGZMessageServer2> messageServer;
			if (!RZGetFrameWork()->GetSystemService(MESSAGE_SERVER_SERVICE_ID, MESSAGE_SERVER_INTERFACE, messageServer.AsPPVoid()))
			{
				LogWarn("The game has no message server, so it was not told the preferences changed.");
				return;
			}

			// The game's own message class, which the stock window builds directly (0x9134D6)
			cRZAutoRefCount<cIGZMessage2Standard> message;
			if (!GZCOM()->GetClassObject(GZCLSID_cRZMessage2Standard, GZIID_cIGZMessage2Standard, message.AsPPVoid()))
			{
				LogWarn("The game could not make a message, so it was not told the preferences changed.");
				return;
			}

			message->SetType(PREFERENCES_CHANGED_MESSAGE);
			messageServer->MessagePost(message, false);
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
			winProc->Run();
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

		// Find the app, its preferences and its windows
		cIGZApp* const gzApplication = RZGetFrameWork()->Application();
		cRZAutoRefCount<cISC4App> sc4Application;
		if (gzApplication == nullptr || !gzApplication->QueryInterface(GZIID_cISC4App, sc4Application.AsPPVoid()))
		{
			LogWarn("The game's app is not up yet, so the Graphic Options window was not opened.");
			return;
		}

		SC4Preferences* const preferences = sc4Application->GetPreferences();
		cIGZWin* const mainWindow = sc4Application->GetMainWindow();
		cIGZWinMgr* const manager = (mainWindow != nullptr) ? mainWindow->GetWindowManager() : nullptr;
		if (preferences == nullptr || manager == nullptr)
		{
			LogWarn("The game has no preferences or window manager yet, so the Graphic Options window was not opened.");
			return;
		}

		window = CreateWindowFromUIScript(SCRIPT_INSTANCE, ROOT_ID);
		if (window == nullptr)
		{
			return;
		}

		application = sc4Application;
		wasCloseRequested = false;

		// Start from the saved choices
		chosenPreferences = preferences->videoPreferences;
		for (OptionControl const& slider : SLIDERS)
		{
			chosenSteps[slider.group] = GetOptionStep(slider.group, PreferenceLevel(chosenPreferences, slider.group));
		}

		// A borderless window covers the screen whatever size was saved with it
		LoadWindowMode();
		chosenWindowMode = GetWindowMode(chosenPreferences.bFullScreen != 0);
		if (chosenWindowMode == WINDOW_MODE_BORDERLESS)
		{
			ScreenSize const desktop = DesktopScreenSize();
			chosenPreferences.width = desktop.width;
			chosenPreferences.height = desktop.height;
		}

		openedSize = { chosenPreferences.width, chosenPreferences.height };
		shownNotice = NOTICE_NEXT_START;

		// The renderer the next start asks for, which a -d launch option may not be the one
		// drawing now. Before the sizes are listed, since its limit greys some out.
		chosenRenderer = GetChosenRenderer();
		openedRenderer = chosenRenderer;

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

		for (OptionControl const& checkbox : CHECKBOXES)
		{
			TakeMessages(checkbox.controlId);
		}

		for (WindowModeControl const& button : WINDOW_MODE_BUTTONS)
		{
			TakeMessages(button.controlId);
		}

		for (RendererControl const& button : RENDERER_BUTTONS)
		{
			TakeMessages(button.controlId);
		}

		ShowRendererLabels();
		TakeMessages(SCREEN_SIZE_DROPDOWN_ID);
		ListScreenSizesInDropdown();

		// The sliders also take their range from the steps, so the script's own range
		// cannot drift from the plugin's tables
		for (OptionControl const& slider : SLIDERS)
		{
			TakeMessages(slider.controlId);

			cRZAutoRefCount<cIGZWinSlider> sliderControl;
			if (window->GetChildAsRecursive(slider.controlId, GZIID_cIGZWinSlider, sliderControl.AsPPVoid()))
			{
				sliderControl->SetMinimumValue(0);
				sliderControl->SetMaximumValue(static_cast<int32_t>(OptionGroupStepCount(slider.group)) - 1);
			}
		}

		ShowChoices();

		// Cover the screen with the backdrop, as the stock window does with its parent's size
		// (0x791490), and centre the panel and the notice on it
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

		// Run it modal as the game runs its own dialogs (0x7913A0): paused, with the focus,
		// which goes back where it was after
		PauseForDialog(true);
		cIGZWin* const previousFocus = manager->GZGetFocus();
		manager->GZSetFocus(window);

		LogInfo("Opened the Graphic Options window.");
		manager->DoModalWin(window);

		// Take the window down whatever ended the loop
		//
		// Accept and Cancel only end the loop, and the window goes here, outside its own
		// click: the manager puts off destroying a window while it is busy (0x9DC4AC). A
		// loop that ended some other way once left the window on screen with nothing behind
		// its buttons, and Accept on it crashed the game. The stock run also closes once
		// more after its loop (0x791462).
		if (!wasCloseRequested)
		{
			LogInfo("The Graphic Options window's loop ended without Accept or Cancel.");
		}

		if (manager->IsWindowValid(window))
		{
			manager->DestroyWindow(window);
		}

		LogInfo("Closed the Graphic Options window.");

		if (previousFocus != nullptr && manager->IsWindowValid(previousFocus))
		{
			manager->GZSetFocus(previousFocus);
		}

		PauseForDialog(false);

		window->Release();
		window = nullptr;
		application = nullptr;
		screenSizes.clear();
	}

	bool cGraphicOptionsWinProc::DoWinProcMessage(cIGZWin* /* messageWindow */, cGZMessage& message)
	{
		// Nothing is open to act on once the window is gone, nor once it is closing: a click
		// that slips in after Accept would apply everything twice
		if (window == nullptr || wasCloseRequested || message.dwMessageType != cIGZWin::tWinProcMessageTypes::Command)
		{
			return false;
		}

		uint32_t const controlId = message.dwData2;
		LogDebug("Graphic Options window: command 0x%08X from 0x%08X with 0x%08X.", message.dwData1, controlId, message.dwData3);

		// A slider moved
		if (message.dwData1 == SLIDER_MOVED)
		{
			for (OptionControl const& slider : SLIDERS)
			{
				if (slider.controlId == controlId)
				{
					MoveSlider(slider);
					return true;
				}
			}

			return false;
		}

		// A screen size was picked
		if (message.dwData1 == SELECTION_CHANGED && controlId == SCREEN_SIZE_DROPDOWN_ID)
		{
			ChooseScreenSize();
			return true;
		}

		if (message.dwData1 != BUTTON_CLICKED)
		{
			return false;
		}

		// A checkbox was clicked
		for (OptionControl const& checkbox : CHECKBOXES)
		{
			if (checkbox.controlId == controlId)
			{
				ToggleCheckbox(checkbox);
				return true;
			}
		}

		// A window mode was clicked
		for (WindowModeControl const& button : WINDOW_MODE_BUTTONS)
		{
			if (button.controlId == controlId)
			{
				ChooseWindowMode(button.mode);
				return true;
			}
		}

		// A renderer was clicked
		for (RendererControl const& button : RENDERER_BUTTONS)
		{
			if (button.controlId == controlId)
			{
				ChooseRenderer(button.renderer);
				return true;
			}
		}

		// A button was clicked
		switch (controlId)
		{
		case ACCEPT_BUTTON_ID:
			Accept();
			return true;

		case NOTICE_ACCEPT_BUTTON_ID:
			if (shownNotice == NOTICE_DIRECTX_WRAPPER)
			{
				HideNotice();
				return true;
			}

			ApplyAndClose();
			return true;

		case CANCEL_BUTTON_ID:
			LogInfo("Graphic Options cancelled.");
			Close();
			return true;

		case DEFAULT_SETTINGS_BUTTON_ID:
			ChooseDefaults();
			return true;

		default:
			return false;
		}
	}

	void cGraphicOptionsWinProc::TakeMessages(uint32_t controlId)
	{
		// A control reports to its notification target, which is not the root by default: a
		// button left alone tells its box, which has no window procedure, and the click is
		// lost. The stock window points each of its controls at the root (0x791490).
		cIGZWin* const control = window->GetChildWindowFromIDRecursive(controlId);
		if (control == nullptr)
		{
			LogWarn("The Graphic Options window has no control 0x%08X.", controlId);
			return;
		}

		control->SetNotificationTarget(window);
	}

	void cGraphicOptionsWinProc::ShowChoices(void)
	{
		for (OptionControl const& slider : SLIDERS)
		{
			cRZAutoRefCount<cIGZWinSlider> sliderControl;
			if (window->GetChildAsRecursive(slider.controlId, GZIID_cIGZWinSlider, sliderControl.AsPPVoid()))
			{
				// Steps are a dozen at most, which an int32_t holds
				sliderControl->SetValue(static_cast<int32_t>(chosenSteps[slider.group]));
			}
		}

		// The stock window marks its checkboxes the same way (0x78FFC0). They are set up not
		// to toggle themselves, so a click only changes the choice and this shows it.
		for (OptionControl const& checkbox : CHECKBOXES)
		{
			cRZAutoRefCount<cIGZWinBtn> button;
			if (!window->GetChildAsRecursive(checkbox.controlId, GZIID_cIGZWinBtn, button.AsPPVoid()))
			{
				continue;
			}

			if (PreferenceLevel(chosenPreferences, checkbox.group) == OPTION_LEVEL_ON)
			{
				button->ToggleOn();
			}
			else
			{
				button->ToggleOff();
			}
		}

		// The window modes are radio buttons in the same way, with one of the three on.
		// Borderless covers the desktop at its own size, so it is greyed out when the
		// renderer cannot start at that size, and the dropdown's greyed out sizes say why.
		bool const isBorderlessOffered = !IsScreenSizeBlocked(DesktopScreenSize());
		for (WindowModeControl const& windowModeButton : WINDOW_MODE_BUTTONS)
		{
			cRZAutoRefCount<cIGZWinBtn> button;
			if (!window->GetChildAsRecursive(windowModeButton.controlId, GZIID_cIGZWinBtn, button.AsPPVoid()))
			{
				continue;
			}

			if (windowModeButton.mode == WINDOW_MODE_BORDERLESS)
			{
				button->AsIGZWin()->SetFlag(cIGZWin::WinFlag_Enabled, isBorderlessOffered);
			}

			if (windowModeButton.mode == chosenWindowMode)
			{
				button->ToggleOn();
			}
			else
			{
				button->ToggleOff();
			}
		}

		// The renderers are radio buttons in the same way, with one of the four on. One that
		// cannot be chosen is greyed out, its label saying why (ShowRendererLabels).
		for (RendererControl const& rendererButton : RENDERER_BUTTONS)
		{
			cRZAutoRefCount<cIGZWinBtn> button;
			if (!window->GetChildAsRecursive(rendererButton.controlId, GZIID_cIGZWinBtn, button.AsPPVoid()))
			{
				continue;
			}

			button->AsIGZWin()->SetFlag(cIGZWin::WinFlag_Enabled, IsRendererOffered(rendererButton.renderer));
			if (rendererButton.renderer == chosenRenderer)
			{
				button->ToggleOn();
			}
			else
			{
				button->ToggleOff();
			}
		}

		// Show the size without telling the window it changed, which would come back here.
		// A borderless window takes the screen's size, so the dropdown has nothing to offer.
		cRZAutoRefCount<cIGZWinCombo> dropdown;
		if (window->GetChildAsRecursive(SCREEN_SIZE_DROPDOWN_ID, GZIID_cIGZWinCombo, dropdown.AsPPVoid()))
		{
			int32_t const index = FindScreenSize(screenSizes, chosenPreferences.width, chosenPreferences.height);
			if (index >= 0)
			{
				dropdown->SetSelection(index, false);
			}

			dropdown->AsIGZWin()->SetFlag(cIGZWin::WinFlag_Enabled, chosenWindowMode != WINDOW_MODE_BORDERLESS);
		}
	}

	void cGraphicOptionsWinProc::ToggleCheckbox(OptionControl const& checkbox)
	{
		bool const isOn = PreferenceLevel(chosenPreferences, checkbox.group) == OPTION_LEVEL_ON;
		SetPreferenceLevel(chosenPreferences, checkbox.group, isOn ? OPTION_LEVEL_OFF : OPTION_LEVEL_ON);
		ShowChoices();
	}

	void cGraphicOptionsWinProc::MoveSlider(OptionControl const& slider)
	{
		// Ask the slider, as the Audio Options window does (0x4F36C2): the message's third
		// value is not the slider's value, and reading it put every slider back at 0
		cRZAutoRefCount<cIGZWinSlider> sliderControl;
		if (!window->GetChildAsRecursive(slider.controlId, GZIID_cIGZWinSlider, sliderControl.AsPPVoid()))
		{
			return;
		}

		// The slider keeps to its range, but the step is kept on the slider regardless
		int32_t const value = sliderControl->GetValue();
		uint32_t const lastStep = OptionGroupStepCount(slider.group) - 1;
		uint32_t const step = (value <= 0) ? 0 : (static_cast<uint32_t>(value) > lastStep) ? lastStep : static_cast<uint32_t>(value);

		chosenSteps[slider.group] = step;
		SetPreferenceLevel(chosenPreferences, slider.group, OptionLevelFromStep(slider.group, step));
	}

	void cGraphicOptionsWinProc::ListScreenSizesInDropdown(void)
	{
		// The display's own sizes, with the saved one even when the display does not list it
		// (another plugin or -r may have set any size) and the desktop's for Default Settings
		screenSizes = ListScreenSizes();
		IncludeScreenSize(screenSizes, { chosenPreferences.width, chosenPreferences.height });
		IncludeScreenSize(screenSizes, DesktopScreenSize());

		cRZAutoRefCount<cIGZWinCombo> dropdown;
		if (!window->GetChildAsRecursive(SCREEN_SIZE_DROPDOWN_ID, GZIID_cIGZWinCombo, dropdown.AsPPVoid()))
		{
			LogWarn("The Graphic Options window has no screen size dropdown.");
			return;
		}

		// A string goes in front of the one at its index, or last when the index is the
		// count (0x9CF975); -1 would fail, unlike in a Windows combo box
		dropdown->RemoveAllStrings();
		for (size_t index = 0; index < screenSizes.size(); ++index)
		{
			// A size the renderer cannot start at stays listed, greyed out, so the list does
			// not look as if the display were missing it
			ScreenSize const& size = screenSizes[index];
			char text[SCREEN_SIZE_TEXT_CAPACITY];
			snprintf(text, sizeof(text), "%s%ux%u", IsScreenSizeBlocked(size) ? BLOCKED_SIZE_COLOUR : "", size.width, size.height);
			dropdown->InsertString(cRZBaseString(text), static_cast<int32_t>(index));
		}

		LogDebug("Listed %zu screen sizes in the Graphic Options window.", screenSizes.size());
	}

	bool cGraphicOptionsWinProc::IsScreenSizeBlocked(ScreenSize size) const
	{
		// The screen the window opened with is what the game runs at, so it stays on offer
		// for as long as the renderer is the one it opened with
		bool const isOpenedScreen = chosenRenderer == openedRenderer && size.width == openedSize.width && size.height == openedSize.height;
		return !isOpenedScreen && !CanRendererStartAt(chosenRenderer, size);
	}

	bool cGraphicOptionsWinProc::IsChosenScreenBlocked(void) const
	{
		// A borderless window covers the desktop at its own size
		ScreenSize const size = (chosenWindowMode == WINDOW_MODE_BORDERLESS) ? DesktopScreenSize() : ScreenSize{ chosenPreferences.width, chosenPreferences.height };
		return IsScreenSizeBlocked(size);
	}

	void cGraphicOptionsWinProc::ChooseScreenSize(void)
	{
		cRZAutoRefCount<cIGZWinCombo> dropdown;
		if (!window->GetChildAsRecursive(SCREEN_SIZE_DROPDOWN_ID, GZIID_cIGZWinCombo, dropdown.AsPPVoid()))
		{
			return;
		}

		// No selection is -1, and a selection past the list cannot happen, but is turned away
		int32_t const selection = dropdown->GetSelection();
		if (selection < 0 || static_cast<size_t>(selection) >= screenSizes.size())
		{
			return;
		}

		// A greyed out size goes back to the one chosen before, without telling the window,
		// which would come back here, and the notice says why
		ScreenSize const& size = screenSizes[static_cast<size_t>(selection)];
		if (IsScreenSizeBlocked(size))
		{
			int32_t const chosenIndex = FindScreenSize(screenSizes, chosenPreferences.width, chosenPreferences.height);
			if (chosenIndex >= 0)
			{
				dropdown->SetSelection(chosenIndex, false);
			}

			LogDebug("%ux%u was turned away: the renderer cannot start at it.", size.width, size.height);
			ShowNotice(NOTICE_DIRECTX_WRAPPER, DIRECTX_WRAPPER_NOTICE);
			return;
		}

		chosenPreferences.width = size.width;
		chosenPreferences.height = size.height;
	}

	void cGraphicOptionsWinProc::ChooseWindowMode(WindowMode mode)
	{
		// SimCity 4.cfg keeps a borderless window as fullscreen at the screen's own size,
		// which a game without this plugin falls back to
		chosenWindowMode = mode;
		chosenPreferences.bFullScreen = (mode == WINDOW_MODE_WINDOWED) ? 0 : 1;

		if (mode == WINDOW_MODE_BORDERLESS)
		{
			ScreenSize const desktop = DesktopScreenSize();
			chosenPreferences.width = desktop.width;
			chosenPreferences.height = desktop.height;
		}

		ShowChoices();
	}

	void cGraphicOptionsWinProc::ShowRendererLabels(void)
	{
		for (RendererControl const& rendererButton : RENDERER_BUTTONS)
		{
			cIGZWin* const label = window->GetChildWindowFromIDRecursive(rendererButton.labelId);
			cIGZWin* const unavailableLabel = window->GetChildWindowFromIDRecursive(rendererButton.unavailableLabelId);
			if (label == nullptr || unavailableLabel == nullptr)
			{
				LogWarn("The Graphic Options window has no label for the %s renderer.", RendererName(rendererButton.renderer));
				continue;
			}

			// Which DLLs are loaded does not change while the game runs, so this is done once
			bool const isOffered = IsRendererOffered(rendererButton.renderer);
			cIGZWin* const shownLabel = isOffered ? label : unavailableLabel;
			cIGZWin* const hiddenLabel = isOffered ? unavailableLabel : label;
			shownLabel->SetCaption(cRZBaseString(RendererLabel(rendererButton.renderer)));
			shownLabel->ShowWindow();
			hiddenLabel->HideWindow();
		}
	}

	void cGraphicOptionsWinProc::ChooseRenderer(OptionsAPIRenderer renderer)
	{
		// A greyed out button takes no clicks, but the choice is checked all the same
		if (!IsRendererOffered(renderer) || renderer == chosenRenderer)
		{
			return;
		}

		chosenRenderer = renderer;

		// The sizes it cannot start at are greyed out, which differs between renderers
		ListScreenSizesInDropdown();

		// Move a screen past its limit, such as Borderless on a larger desktop for Legacy
		// Hardware, to fullscreen at the largest size it starts at, and say why
		if (IsChosenScreenBlocked())
		{
			ScreenSize const largest = LargestScreenSizeFor(chosenRenderer);
			chosenPreferences.width = largest.width;
			chosenPreferences.height = largest.height;
			ChooseWindowMode(WINDOW_MODE_FULLSCREEN);
			ShowNotice(NOTICE_DIRECTX_WRAPPER, DIRECTX_WRAPPER_NOTICE);
			return;
		}

		ShowChoices();
	}

	void cGraphicOptionsWinProc::ChooseDefaults(void)
	{
		// The plugin's defaults, taken directly rather than from GetAutoVideoPreferences as
		// the game's own Default Settings does (0x792EAE), which would bring back its
		// fullscreen 1024x768
		for (OptionControl const& slider : SLIDERS)
		{
			uint32_t const level = DefaultOptionLevel(slider.group);
			SetPreferenceLevel(chosenPreferences, slider.group, level);
			chosenSteps[slider.group] = OptionStepFromLevel(slider.group, level);
		}

		for (OptionControl const& checkbox : CHECKBOXES)
		{
			SetPreferenceLevel(chosenPreferences, checkbox.group, DefaultOptionLevel(checkbox.group));
		}

		// The first renderer installed of Vulkan, DirectX 11 and Legacy Hardware, before the
		// screen, which it may hold to a limit
		chosenRenderer = DefaultRenderer();
		ListScreenSizesInDropdown();

		// The whole screen, at its own size, or fullscreen at the largest size the renderer
		// starts at when the screen's own is past it
		if (!IsScreenSizeBlocked(DesktopScreenSize()))
		{
			ChooseWindowMode(DEFAULT_WINDOW_MODE);
			return;
		}

		ScreenSize const largest = LargestScreenSizeFor(chosenRenderer);
		chosenPreferences.width = largest.width;
		chosenPreferences.height = largest.height;
		ChooseWindowMode(WINDOW_MODE_FULLSCREEN);
	}

	bool cGraphicOptionsWinProc::IsScreenChanged(SC4VideoPreferences const& saved) const
	{
		return chosenPreferences.width != saved.width || chosenPreferences.height != saved.height || chosenPreferences.bFullScreen != saved.bFullScreen || chosenWindowMode != GetWindowMode(saved.bFullScreen != 0);
	}

	void cGraphicOptionsWinProc::Accept(void)
	{
		SC4Preferences* const preferences = application->GetPreferences();
		if (preferences == nullptr)
		{
			Close();
			return;
		}

		// The renderer and UI translucency only change at the next start, and the screen too
		// unless the renderer can change it now, so say so first, as the stock window does
		// for the choices of its own that wait (0x792C2A)
		SC4VideoPreferences const& saved = preferences->videoPreferences;
		char const* waiting[4] = {};
		size_t waitingCount = 0;
		if (chosenRenderer != openedRenderer)
		{
			waiting[waitingCount++] = RENDERER_CHANGE;
		}

		if (IsScreenChanged(saved) && !CanApplyScreenLive())
		{
			waiting[waitingCount++] = SCREEN_SIZE_CHANGE;
			waiting[waitingCount++] = WINDOW_MODE_CHANGE;
		}

		if (chosenPreferences.bTranslucency != saved.bTranslucency)
		{
			waiting[waitingCount++] = TRANSLUCENCY_CHANGE;
		}

		if (waitingCount == 0)
		{
			ApplyAndClose();
			return;
		}

		// Name them in one sentence: "a", "a and b", "a, b and c", the first capitalised
		char text[NEXT_START_NOTICE_CAPACITY] = {};
		for (size_t index = 0; index < waitingCount; ++index)
		{
			char const* const separator = (index == 0) ? "" : (index + 1 == waitingCount) ? " and " : ", ";
			strncat_s(text, sizeof(text), separator, _TRUNCATE);
			strncat_s(text, sizeof(text), waiting[index], _TRUNCATE);
		}

		strncat_s(text, sizeof(text), NEXT_START_NOTICE_END, _TRUNCATE);

		// The names are plain ASCII, which toupper takes as an unsigned char's value
		text[0] = static_cast<char>(toupper(static_cast<unsigned char>(text[0])));

		// Without the notice there is nothing to wait for
		if (!ShowNotice(NOTICE_NEXT_START, text))
		{
			ApplyAndClose();
		}
	}

	bool cGraphicOptionsWinProc::ShowNotice(NoticeKind kind, char const* text)
	{
		cIGZWin* const panel = window->GetChildWindowFromID(PANEL_ID);
		cIGZWin* const notice = window->GetChildWindowFromID(NOTICE_ID);
		if (panel == nullptr || notice == nullptr)
		{
			LogWarn("The Graphic Options window has no notice, so it was not shown.");
			return false;
		}

		// Each kind sets both, since the notices take turns in the one box
		cIGZWin* const noticeText = notice->GetChildWindowFromIDRecursive(NOTICE_TEXT_ID);
		if (noticeText != nullptr)
		{
			noticeText->SetCaption(cRZBaseString(text));
		}

		cIGZWin* const noticeButton = notice->GetChildWindowFromIDRecursive(NOTICE_ACCEPT_BUTTON_ID);
		if (noticeButton != nullptr)
		{
			noticeButton->SetCaption(cRZBaseString((kind == NOTICE_DIRECTX_WRAPPER) ? NOTICE_CLOSE_CAPTION : NOTICE_ACCEPT_CAPTION));
		}

		shownNotice = kind;
		panel->HideWindow();
		notice->ShowWindow();
		return true;
	}

	void cGraphicOptionsWinProc::HideNotice(void)
	{
		cIGZWin* const panel = window->GetChildWindowFromID(PANEL_ID);
		cIGZWin* const notice = window->GetChildWindowFromID(NOTICE_ID);
		if (notice != nullptr)
		{
			notice->HideWindow();
		}

		if (panel != nullptr)
		{
			panel->ShowWindow();
		}

		shownNotice = NOTICE_NEXT_START;
	}

	void cGraphicOptionsWinProc::ApplyAndClose(void)
	{
		SC4Preferences* const preferences = application->GetPreferences();
		if (preferences == nullptr)
		{
			Close();
			return;
		}

		// Keep 32-bit colour, which the screen sizes are listed at, over whatever Default
		// Settings or the start left
		KeepColourDepth(chosenPreferences);

		// A new renderer is saved for the next start, with its slot's driver type in the
		// preferences, so a game without the plugin starts close to it. The game only reads
		// the driver type as it starts (0x44CE40 skips it for the message this window
		// posts), so the renderer drawing now stays.
		if (chosenRenderer != openedRenderer)
		{
			chosenPreferences.driverType = RendererDriverType(chosenRenderer);
			if (SaveChosenRenderer(chosenRenderer))
			{
				LogInfo("Graphic Options renderer: %s, from the next start.", RendererName(chosenRenderer));
			}
			else
			{
				LogWarn("The renderer could not be saved, so the next start asks for %s again.", RendererName(openedRenderer));
			}
		}

		// Keep the choices: the levels and the screen where the game saves them, the steps
		// and the window mode beside them
		bool const isScreenChanged = IsScreenChanged(preferences->videoPreferences);
		preferences->videoPreferences = chosenPreferences;
		for (OptionControl const& slider : SLIDERS)
		{
			SetOptionStep(slider.group, chosenSteps[slider.group]);
		}

		if (!SaveOptionSteps())
		{
			LogWarn("The Graphic Options steps could not be saved, so the next start begins from their levels.");
		}

		// The screen and the window mode only count as the player's when they changed. The
		// window opens on the screen the game runs at, which -r, -f or -w may have set for
		// this launch alone, and accepting other choices must not save that as theirs.
		if (isScreenChanged)
		{
			SetWindowMode(chosenWindowMode);
			if (!SaveWindowMode())
			{
				LogWarn("The window mode could not be saved, so a borderless window starts fullscreen next time.");
			}

			KeepChosenScreen();
		}

		application->SavePreferences();

		// Apply them as the stock window does (0x792C9A): the game hands each saved level to
		// the rules, which set the sliders' steps
		application->ApplyVideoPreferences(preferences->videoPreferences);
		PostPreferencesChanged();

		LogInfo("Graphic Options accepted: visual effects %u, cars and Sims %u, shadows %u, building draw speed %u, texture quality %u, city detail %u.", chosenSteps[OPTION_GROUP_VISUAL_EFFECTS], chosenSteps[OPTION_GROUP_CARS_SIMS], chosenSteps[OPTION_GROUP_SHADOWS], chosenSteps[OPTION_GROUP_BUILDING_LOADER_SPEED], chosenSteps[OPTION_GROUP_TEXTURE_QUALITY], chosenSteps[OPTION_GROUP_CITY_DETAIL]);
		LogInfo("Graphic Options screen: %ux%u, %s.", chosenPreferences.width, chosenPreferences.height, WindowModeName(chosenWindowMode));
		LogInfo("Graphic Options switches: clouds and fog %u, waves %u, UI translucency %u, color cursor %u, variable speed automata %u.", PreferenceLevel(chosenPreferences, OPTION_GROUP_CLOUDS_FOG), PreferenceLevel(chosenPreferences, OPTION_GROUP_WAVES), PreferenceLevel(chosenPreferences, OPTION_GROUP_TRANSLUCENCY), PreferenceLevel(chosenPreferences, OPTION_GROUP_CURSOR), PreferenceLevel(chosenPreferences, OPTION_GROUP_VARIABLE_SPEED_AUTOMATA));

		// The screen changes once this window has closed, when the renderer can change it
		// while the game runs; otherwise it was saved for the next start, as the notice said
		if (isScreenChanged && ApplyScreenLive(window->GetWindowManager(), { chosenPreferences.width, chosenPreferences.height }, chosenWindowMode))
		{
			LogInfo("Graphic Options: the screen changes to %ux%u %s now.", chosenPreferences.width, chosenPreferences.height, WindowModeName(chosenWindowMode));
		}

		Close();
	}

	void cGraphicOptionsWinProc::Close(void)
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

		// Make the window procedure before the slot can call it. The assignment takes the
		// plugin's reference, and the window procedure starts with none.
		winProc = new cGraphicOptionsWinProc();

		if (!openPatch.Write())
		{
			LogWarn("Graphic Options window left to the game: it could not be written at 0x%08lX.", openPatch.GameAddress());
			winProc.Reset();
			return false;
		}

		// The sliders jump from step to step. Without the patch they still work, with the
		// thumb stopping between steps, so the window goes on regardless.
		if (InstallSteppedSliders())
		{
			for (OptionControl const& slider : SLIDERS)
			{
				AddSteppedSlider(slider.controlId);
			}
		}

		// The screen size dropdown's list scrolls at small screen sizes. Without the patches
		// it still works, with its scrollbar's gutter magenta and no wheel.
		InstallDropdownLists();

		isInstalled = true;
		return true;
	}
}
