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

#include "LiveScreen.h"
#include "GamePatch.h"
#include "Logger.h"
#include "OptionsAPIScreen.h"
#include "SC4Version.h"

#include <cIGZApp.h>
#include <cIGZFrameWork.h>
#include <cIGZWin.h>
#include <cIGZWinMgr.h>
#include <cISC4App.h>
#include <cRZAutoRefCount.h>
#include <cRZCOMDllDirector.h>
#include <SC4Preferences.h>

#include <windows.h>

#include <stddef.h>
#include <stdlib.h>
#include <stdint.h>
#include <unordered_map>
#include <vector>

namespace optionsapi
{
	//// Types

	namespace
	{
		/**
		 * The one function of the game's cIGZGraphicSystem2 this needs, the first after
		 * cIGZUnknown's (0x98D9C0 calls it at 0xC to reach the driver for its video modes).
		 *
		 * The driver is a cIGZGDriver, which starts with cIGZUnknown like every GZCOM
		 * interface, so it is declared as that: the plugin only ever asks it for another
		 * interface. The game hands it out without a reference, as 0x98D9C0 releases none.
		 */
		class cIGZGraphicSystem2Driver : public cIGZUnknown
		{
		public:
			virtual cIGZUnknown* GetGDriver(void) = 0;
		};

		/**
		 * The start of the game's 3D renderer (cISC43DRender), up to the functions this
		 * needs. The city's view and the region view each draw through one.
		 *
		 * Laid out as gzcom-dll declares it, whose GetCamera at 0x38 other plugins call. The
		 * functions this never calls are declared with no arguments; they only hold their
		 * slots. GetViewUtilities and GetDrawContext hand out the renderer's view state and
		 * draw context (its +0x114 and +0x11C, 0x7C9FB0 and 0x4E82A0), which the plugin has
		 * no types for.
		 */
		class cISC43DRenderViewport : public cIGZUnknown
		{
		public:
			virtual bool Init(void) = 0;
			virtual bool Shutdown(void) = 0;
			virtual bool SetMapScaleFactorSlot(void) = 0;
			virtual bool SetGraphicSystemSlot(void) = 0;
			virtual bool SetGDriverSlot(void) = 0;
			virtual void* GetViewUtilities(void) = 0;
			virtual intptr_t GetLightingManager(void) = 0;
			virtual void* GetDrawContext(void) = 0;
			virtual bool GetViewportSize(uint32_t& width, uint32_t& height) = 0;
			virtual bool SetViewportSize(uint32_t width, uint32_t height) = 0;
			virtual bool SetSubpixelImageBiasSlot(void) = 0;
			virtual intptr_t GetCamera(void) = 0;
			virtual bool SetCameraSlot(void) = 0;
			virtual void* GetCameraControl(void) = 0;
			virtual bool SetCameraControlSlot(void) = 0;
			virtual intptr_t GetProjectionMatrixEntries(void) = 0;
			virtual intptr_t GetViewMatrixEntities(void) = 0;
			virtual bool ForceFullRedraw(void) = 0;
		};

		/** The start of the city's 3D view window (cISC4View3DWin), up to its renderer. */
		class cISC4View3DWinRenderer : public cIGZUnknown
		{
		public:
			virtual cIGZWin* AsIGZWin(void) = 0;
			virtual cISC43DRenderViewport* GetRenderer(void) = 0;
		};

		/**
		 * The object renderers ask for the player's window mode.
		 *
		 * There is one, for the whole process, so its reference count only says how many
		 * holders it has and never frees it.
		 */
		class cOptionsAPIScreen final : public cIOptionsAPIScreen
		{
		public:
			bool QueryInterface(uint32_t interfaceId, void** object) override
			{
				if (interfaceId != GZIID_cIOptionsAPIScreen && interfaceId != GZIID_cIGZUnknown)
				{
					*object = nullptr;
					return false;
				}

				*object = static_cast<cIOptionsAPIScreen*>(this);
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
				return OPTIONS_API_SCREEN_VERSION;
			}

			OptionsAPIWindowMode GetWindowMode(void) override;

		private:
			uint32_t referenceCount = 0;
		};

		/**
		 * The game's resolution as the graphic system keeps it (cGZDisplayMetrics): the size
		 * and colour depth, then four values this leaves as they are.
		 */
		struct GameDisplayMetrics
		{
			uint32_t width;
			uint32_t height;
			uint32_t bitDepth;
			uint32_t otherValues[4];
		};

		// The graphic system's functions that read and set the game's resolution (its slots
		// 0x2C and 0xD4, GetGameMetrics and PreInitSetDesiredGameResolution). Both are
		// __thiscall members taking the metrics by pointer and removing it from the stack
		// (ret 4); a __fastcall function with an unused second register receives them the
		// same way.
		using GameMetricsFunction = void (__fastcall*)(cIGZUnknown* graphicSystem, void* edx, GameDisplayMetrics* metrics);

		// The camera control's functions (cSC4CameraControl, the renderer's GetCameraControl):
		// one takes the view's size in pixels and hands it on to the camera (__thiscall,
		// ret 8), the other works the camera's projection out again from that size and the
		// zoom (__thiscall, no arguments), as every zoom and rotation does. Declared
		// __fastcall with an unused second register, as above.
		using SetCameraViewportFunction = void (__fastcall*)(void* cameraControl, void* edx, int32_t width, int32_t height);
		using UpdateCameraFunction = void (__fastcall*)(void* cameraControl, void* edx);

		// The view state's function that copies the camera control's size, scale and place
		// (__thiscall, the camera control on the stack, ret 4), declared as above
		using SyncViewStateFunction = void (__fastcall*)(void* viewState, void* edx, void* cameraControl);

		// The camera's (cS3DCamera) viewport size (ret 8), its orthographic box, nearest and
		// farthest depths (ret 18h) and its projection matrix, 16 floats in rows, worked out
		// first if anything changed. All __thiscall, declared as above.
		using CameraViewportFunction = void (__fastcall*)(void* camera, void* edx, float width, float height);
		using CameraOrthoFunction = void (__fastcall*)(void* camera, void* edx, float left, float right, float top, float bottom, float nearest, float farthest);
		using CameraProjectionFunction = float const* (__fastcall*)(void* camera, void* edx);

		// The region view's function that works its scroll limits out from its size
		// (__thiscall, no arguments), declared as above
		using RegionViewFunction = void (__fastcall*)(cIGZWin* regionView, void* edx);

		// The region tile layer's functions that move its tiles to the view's top left corner
		// (__thiscall, ret 8) and mark every tile to be drawn again (__thiscall, no
		// arguments), declared as above
		using MoveRegionTilesFunction = void (__fastcall*)(void* tileLayer, void* edx, int32_t left, int32_t top);
		using RedrawRegionTilesFunction = void (__fastcall*)(void* tileLayer, void* edx);

		/** Which edge of its parent a window keeps its distance to, along one side. */
		enum class EdgeAnchor
		{
			Start,
			Middle,
			End,
		};

		/**
		 * The edges a window keeps to as the screen changes size, decided once from the
		 * place the game gave it, with its ID to tell a new window at a freed address.
		 */
		struct WindowAnchors
		{
			uint32_t windowId;
			EdgeAnchor across;
			EdgeAnchor down;
		};

		/** The places a window had, and has now, while its children are laid out again. */
		struct WindowSizes
		{
			int32_t oldWidth;
			int32_t oldHeight;
			int32_t newWidth;
			int32_t newHeight;
		};
	}

	//// Constants

	namespace
	{
		// The game's graphic system, and the interface of it that holds the driver
		constexpr uint32_t GRAPHIC_SYSTEM_SERVICE_ID = 0xC416025C;
		constexpr uint32_t GZIID_cIGZGraphicSystem2 = 0xC47B747C;

		// How often the change checks whether the modal window it waits for has closed
		constexpr UINT IDLE_CHECK_MILLISECONDS = 50;

		// The game's cIGZGraphicSystem, the interface with its resolutions
		constexpr uint32_t GZIID_cIGZGraphicSystem = 0x0073283C;

		// The version the addresses below were found in
		constexpr uint16_t SUPPORTED_GAME_VERSION = 641;

		// The graphic system's functions for the game's resolution: GetGameMetrics copies it
		// out of 0xB17AE4, and PreInitSetDesiredGameResolution copies it in, with no check
		// that the game is still starting
		constexpr uintptr_t GAME_GET_GAME_METRICS = 0x0098E1D0;
		constexpr uintptr_t GAME_SET_GAME_RESOLUTION = 0x00989E30;

		// The camera control's size and projection: 0x7CB9B0 keeps the size (+0x12C) and
		// gives it to the camera (0x7FF150), and 0x7CBE40 builds the camera's box from it at
		// the zoom's scale (setOrtho, 0x7FF2E0). The city view (0x7F4291) and the region view
		// (0x7ACED5) set the size once, when they are made.
		constexpr uintptr_t GAME_SET_CAMERA_VIEWPORT = 0x007CB9B0;
		constexpr uintptr_t GAME_UPDATE_CAMERA = 0x007CBE40;

		// What every zoom and rotation does after that (0x7CCF9C on, and the camera control's
		// own 0x7CDAA0): the camera's place (0x7CC290), then the view state, a copy of the
		// camera control's size, scale and place that the renderer cuts each strip scrolling
		// into view out of (0x7F9F50, against its +0x28)
		constexpr uintptr_t GAME_UPDATE_CAMERA_PLACE = 0x007CC290;
		constexpr uintptr_t GAME_SYNC_VIEW_STATE = 0x007F83F0;

		// The renderer's 2D camera, which every strip scrolling into view and the interface's
		// view are drawn through (Set2DCameraView, 0x7C1A90), and the copy of its projection
		// the renderer keeps, both in the renderer object. Its Init (0x7C6410) sets the camera
		// up once, from the view's size, with these functions and the farthest depth.
		constexpr size_t RENDERER_2D_CAMERA_OFFSET = 0xD8;
		constexpr size_t RENDERER_2D_PROJECTION_OFFSET = 0x98;

		// The draw context's copy of the viewport's width and height, two ints, which the
		// renderer's Init gives it (0x7C6410) and SetViewportSize (0x7C1940) does not
		constexpr size_t DRAW_CONTEXT_SIZE_OFFSET = 0x8;
		constexpr uintptr_t GAME_CAMERA_SET_VIEWPORT = 0x007FF150;
		constexpr uintptr_t GAME_CAMERA_SET_ORTHO = 0x007FF2E0;
		constexpr uintptr_t GAME_CAMERA_GET_PROJECTION = 0x007FFEF0;
		constexpr float CAMERA_2D_FARTHEST = 32767.0f;

		// The guard of the interface's full-screen projection. The graphic system works the
		// projection out from the driver's viewport the first time it draws the interface
		// (0x98EB5C) and sets bit 0 here so it never does again; cleared, it does it once more.
		constexpr uintptr_t UI_PROJECTION_GUARD = 0x00BAC000;
		constexpr uint32_t UI_PROJECTION_GUARD_BIT = 0x1;

		// The city's 3D view window
		constexpr uint32_t GZIID_cISC4View3DWin = 0xFA47B3F9;

		// The region view, and its function that works out how far it scrolls: the corners
		// the region's top left may take, from the region's extent and the view's size
		// (+0x180 to +0x18C). Its Init calls it once (0x7B18D5), after sizing the windows
		// inside it to its own size.
		constexpr uint32_t REGION_VIEW_WINDOW_ID = 0xEA659793;
		constexpr uintptr_t GAME_UPDATE_REGION_SCROLL_LIMITS = 0x007AB7C0;

		// Where the region view shows the region from: its top left corner in the region's
		// pixels, two floats in the view object, which it keeps between the scroll limits
		// as it scrolls (0x7AC953)
		constexpr size_t REGION_VIEW_CORNER_OFFSET = 0x178;

		// The renderer the region view draws through, the city's kind (its table is
		// 0xABAB60 too), which the region view makes along with its camera control and
		// sizes once (0x7ACF87 on)
		constexpr size_t REGION_VIEW_RENDERER_OFFSET = 0x168;

		// The region view's tile layer (+0xE0, a window inside it), which puts the region
		// together from the cities' pictures in 256 pixel tiles and keeps them as the view
		// scrolls. Resized, it makes a new, empty tile for each place in its grid and puts the
		// grid back at the region's top left (0x7B6240, 0x7B5EF0), but leaves the tiles marked
		// as drawn. The layer keeps the view's corner it last moved the grid to (+0xE8) and
		// moves it only when that changes (0x7B4A60); 0x7B29E0 marks every tile to be drawn
		// again, as the game does when the map mode changes (0x7B30C4).
		constexpr size_t REGION_VIEW_TILE_LAYER_OFFSET = 0xE0;
		constexpr size_t TILE_LAYER_CORNER_OFFSET = 0xE8;
		constexpr uintptr_t GAME_MOVE_REGION_TILES = 0x007B4A60;
		constexpr uintptr_t GAME_REDRAW_REGION_TILES = 0x007B29E0;

		// How much the gaps either side of a window may differ, as a share of its parent's
		// width or height, for it to count as centred. The region view's buttons sit 6 pixels
		// off the middle of a 2560 wide screen, and a window kept to one edge is far nearer it.
		constexpr int32_t CENTRE_TOLERANCE_DIVISOR = 100;
	}

	//// State

	namespace
	{
		cOptionsAPIScreen screenObject;

		// The change waiting for the modal window to close, held from ApplyScreenLive until
		// the timer makes it. The window manager carries a reference while it is held.
		cIGZWinMgr* pendingManager = nullptr;
		ScreenSize pendingSize = {};
		WindowMode pendingMode = DEFAULT_WINDOW_MODE;
		UINT_PTR pendingTimer = 0;

		// The edges each window laid out so far keeps to. Decided again at every change,
		// a window that a small screen left hanging over an edge would then count as kept to
		// that edge: the toolbar went to the right and a menu to the top.
		std::unordered_map<cIGZWin*, WindowAnchors> windowAnchors;
	}

	//// Private Functions

	namespace
	{
		void CALLBACK OnIdleCheckTimer(HWND window, UINT message, UINT_PTR timer, DWORD time);

		/** The window mode as the contract with renderers numbers it. */
		OptionsAPIWindowMode RendererWindowMode(WindowMode mode)
		{
			switch (mode)
			{
			case WINDOW_MODE_FULLSCREEN:
				return OptionsAPIWindowMode::Fullscreen;
			case WINDOW_MODE_BORDERLESS:
				return OptionsAPIWindowMode::Borderless;
			default:
				return OptionsAPIWindowMode::Windowed;
			}
		}

		/** Whether the video preferences ask for fullscreen, the launch options included. */
		bool IsFullscreenPreferred(void)
		{
			cIGZApp* const application = RZGetFrameWork()->Application();
			cRZAutoRefCount<cISC4App> sc4Application;
			if (application == nullptr || !application->QueryInterface(GZIID_cISC4App, sc4Application.AsPPVoid()))
			{
				return true;
			}

			// Without preferences a renderer still only asks for a fullscreen mode, so the
			// answer is the choice for one
			SC4Preferences const* const preferences = sc4Application->GetPreferences();
			return preferences == nullptr || preferences->videoPreferences.bFullScreen != 0;
		}

		/** The renderer's screen interface, when the renderer drawing the game has one. */
		bool FindScreenDriver(cRZAutoRefCount<cIOptionsAPIScreenDriver>& screenDriver)
		{
			cRZAutoRefCount<cIGZGraphicSystem2Driver> graphicSystem;
			if (!RZGetFrameWork()->GetSystemService(GRAPHIC_SYSTEM_SERVICE_ID, GZIID_cIGZGraphicSystem2, graphicSystem.AsPPVoid()))
			{
				return false;
			}

			cIGZUnknown* const driver = graphicSystem->GetGDriver();
			return driver != nullptr && driver->QueryInterface(GZIID_cIOptionsAPIScreenDriver, screenDriver.AsPPVoid());
		}

		/** Adds a child window to the list, for EnumChildren. */
		bool CollectChildWindow(cIGZWin* /* parent */, uint32_t /* childId */, void* child, void* context)
		{
			// EnumChildren passes each child and the context as plain pointers; the children are
			// windows, asked for as such, and the context is the list FitChildWindows made
			static_cast<std::vector<cIGZWin*>*>(context)->push_back(static_cast<cIGZWin*>(child));
			return true;
		}

		/** The edge a window keeps to along one side of its parent, from where it is. */
		EdgeAnchor DecideEdgeAnchor(int32_t start, int32_t length, int32_t space)
		{
			int32_t const startGap = start;
			int32_t const endGap = space - (start + length);
			if (abs(startGap - endGap) <= space / CENTRE_TOLERANCE_DIVISOR)
			{
				return EdgeAnchor::Middle;
			}

			return (endGap < startGap) ? EdgeAnchor::End : EdgeAnchor::Start;
		}

		/** Where a window starts along one side of its parent once that side has a new length. */
		int32_t PlaceOnEdge(EdgeAnchor anchor, int32_t start, int32_t length, int32_t oldSpace, int32_t newSpace)
		{
			switch (anchor)
			{
			case EdgeAnchor::Middle:
				return (newSpace - length) / 2;
			case EdgeAnchor::End:
				return start + newSpace - oldSpace;
			default:
				return start;
			}
		}

		/** The edges a window keeps to, decided from its place the first time it moves. */
		WindowAnchors FindWindowAnchors(cIGZWin* window, int32_t const* area, WindowSizes const& sizes)
		{
			uint32_t const windowId = window->GetID();
			auto const found = windowAnchors.find(window);
			if (found != windowAnchors.end() && found->second.windowId == windowId)
			{
				return found->second;
			}

			WindowAnchors const anchors{ windowId, DecideEdgeAnchor(area[0], area[2] - area[0], sizes.oldWidth), DecideEdgeAnchor(area[1], area[3] - area[1], sizes.oldHeight) };
			windowAnchors.insert_or_assign(window, anchors);
			return anchors;
		}

		/** Drops the edges of windows the game has closed since. */
		void ForgetClosedWindows(cIGZWinMgr* manager)
		{
			for (auto entry = windowAnchors.begin(); entry != windowAnchors.end();)
			{
				if (manager->IsWindowValid(entry->first))
				{
					++entry;
					continue;
				}

				entry = windowAnchors.erase(entry);
			}
		}

		/**
		 * Lays a window's children out again once the window has its new size.
		 *
		 * A child that covered the whole of the old size covers the new one, and its own
		 * children are laid out the same way, since they were placed for the old size too.
		 * Every other child keeps its size and its distance from the edges it keeps to, so
		 * the panels along the bottom stay along the bottom; one that was centred stays
		 * centred. Its own children move with it.
		 */
		void FitChildWindows(cIGZWin* window, WindowSizes const& sizes)
		{
			// Collect them first, since moving a child while the window walks its list could
			// change the order it walks it in
			std::vector<cIGZWin*> children;
			window->EnumChildren(GZIID_cIGZWin, &CollectChildWindow, &children);

			for (cIGZWin* const child : children)
			{
				int32_t const* const area = child->GetArea();
				int32_t const left = area[0];
				int32_t const top = area[1];
				int32_t const width = area[2] - area[0];
				int32_t const height = area[3] - area[1];

				// Cover the window again, and lay out what is inside the same way
				if (left == 0 && top == 0 && width == sizes.oldWidth && height == sizes.oldHeight)
				{
					child->SetArea(0, 0, sizes.newWidth, sizes.newHeight);
					FitChildWindows(child, sizes);
					continue;
				}

				WindowAnchors const anchors = FindWindowAnchors(child, area, sizes);
				int32_t const newLeft = PlaceOnEdge(anchors.across, left, width, sizes.oldWidth, sizes.newWidth);
				int32_t const newTop = PlaceOnEdge(anchors.down, top, height, sizes.oldHeight, sizes.newHeight);
				if (newLeft != left || newTop != top)
				{
					child->SetArea(newLeft, newTop, newLeft + width, newTop + height);
				}
			}
		}

		/** The game's function at an address in this process, as the type given. */
		template <typename Function>
		Function GameFunction(uintptr_t address)
		{
			// A function's address fits a pointer in this 32-bit process, so it converts to the
			// function type exactly
			return reinterpret_cast<Function>(ResolveGameAddress(address));
		}

		/**
		 * Gives the game the new resolution.
		 *
		 * The graphic system keeps the resolution the game asked for at startup apart from
		 * the screen's size, which followed the window. Anything that asks it for the game's
		 * size would otherwise go on with the old one.
		 */
		void SetGameResolution(ScreenSize size)
		{
			cRZAutoRefCount<cIGZUnknown> graphicSystem;
			if (!RZGetFrameWork()->GetSystemService(GRAPHIC_SYSTEM_SERVICE_ID, GZIID_cIGZGraphicSystem, graphicSystem.AsPPVoid()))
			{
				LogWarn("The game has no graphic system, so its resolution stays as it started.");
				return;
			}

			// Keep the colour depth and the rest, and change only the size
			GameDisplayMetrics metrics{};
			GameFunction<GameMetricsFunction>(GAME_GET_GAME_METRICS)(graphicSystem, nullptr, &metrics);
			metrics.width = size.width;
			metrics.height = size.height;
			GameFunction<GameMetricsFunction>(GAME_SET_GAME_RESOLUTION)(graphicSystem, nullptr, &metrics);
		}

		/**
		 * Has the graphic system work the interface's full-screen projection out again, from
		 * the driver's viewport, the next time it draws the interface. It did so only once,
		 * at the size the game started at.
		 */
		void ResetInterfaceProjection(void)
		{
			// The guard is a plain variable in the game's data, which is always writable. It
			// holds the guards of other one-time values too, so only its own bit is cleared.
			uint32_t* const guard = reinterpret_cast<uint32_t*>(ResolveGameAddress(UI_PROJECTION_GUARD));
			*guard &= ~UI_PROJECTION_GUARD_BIT;
		}

		/**
		 * Sets the renderer's 2D camera up again at a size, as the renderer's Init does.
		 *
		 * Left at the old size, it turned each strip that scrolls into view upside down
		 * against the old height, so the strip's fill went to the wrong rows and the copied
		 * picture smeared over the edge instead.
		 */
		void FitRenderer2DCamera(cISC43DRenderViewport* renderer, int32_t width, int32_t height)
		{
			// The camera and the copy of its projection are fields of the renderer object,
			// which the interface pointer starts, as its table is the object's own (0xABAB60).
			// Read through bytes, since the plugin has no type for the object.
			uint8_t* const rendererObject = reinterpret_cast<uint8_t*>(renderer);
			void* const camera = *reinterpret_cast<void**>(rendererObject + RENDERER_2D_CAMERA_OFFSET);
			if (camera == nullptr)
			{
				return;
			}

			// Whole pixel counts, which a float holds exactly at any screen size
			float const cameraWidth = static_cast<float>(width);
			float const cameraHeight = static_cast<float>(height);
			GameFunction<CameraViewportFunction>(GAME_CAMERA_SET_VIEWPORT)(camera, nullptr, cameraWidth, cameraHeight);
			GameFunction<CameraOrthoFunction>(GAME_CAMERA_SET_ORTHO)(camera, nullptr, 0.0f, cameraWidth, cameraHeight, 0.0f, 0.0f, CAMERA_2D_FARTHEST);

			// The renderer keeps the projection turned rows into columns (0x7C669A)
			float const* const projection = GameFunction<CameraProjectionFunction>(GAME_CAMERA_GET_PROJECTION)(camera, nullptr);
			float* const copy = reinterpret_cast<float*>(rendererObject + RENDERER_2D_PROJECTION_OFFSET);
			for (size_t row = 0; row < 4; ++row)
			{
				for (size_t column = 0; column < 4; ++column)
				{
					copy[column * 4 + row] = projection[row * 4 + column];
				}
			}
		}

		/**
		 * Gives a renderer, and the camera it draws through, a view's new size.
		 *
		 * The renderer and the camera control each keep the size the view had when it was
		 * made. The camera's projection is built from the camera control's, at the zoom's
		 * scale, and each strip that scrolls into view is cut out of that projection by
		 * the renderer's size: with the two apart, the strips landed on a part of the view
		 * shrunk by the new size over the old, and the rest was never drawn again.
		 */
		void FitRenderer(cISC43DRenderViewport* renderer, WindowSizes const& sizes)
		{
			uint32_t width = 0;
			uint32_t height = 0;
			renderer->GetViewportSize(width, height);
			LogDebug("A renderer had a %ux%u viewport, the view is %dx%d.", width, height, sizes.newWidth, sizes.newHeight);

			// The sizes come from the display's list, never negative
			renderer->SetViewportSize(static_cast<uint32_t>(sizes.newWidth), static_cast<uint32_t>(sizes.newHeight));
			FitRenderer2DCamera(renderer, sizes.newWidth, sizes.newHeight);

			// The draw context's copy, read through bytes, since the plugin has no type for it
			void* const drawContext = renderer->GetDrawContext();
			if (drawContext != nullptr)
			{
				int32_t* const drawContextSize = reinterpret_cast<int32_t*>(static_cast<uint8_t*>(drawContext) + DRAW_CONTEXT_SIZE_OFFSET);
				drawContextSize[0] = sizes.newWidth;
				drawContextSize[1] = sizes.newHeight;
			}

			// Then the camera and the view state, as a zoom rebuilds them, at the same scale
			void* const cameraControl = renderer->GetCameraControl();
			if (cameraControl != nullptr)
			{
				GameFunction<SetCameraViewportFunction>(GAME_SET_CAMERA_VIEWPORT)(cameraControl, nullptr, sizes.newWidth, sizes.newHeight);
				GameFunction<UpdateCameraFunction>(GAME_UPDATE_CAMERA)(cameraControl, nullptr);
				GameFunction<UpdateCameraFunction>(GAME_UPDATE_CAMERA_PLACE)(cameraControl, nullptr);

				// The game skips the view state while there is none, as here
				void* const viewState = renderer->GetViewUtilities();
				if (viewState != nullptr)
				{
					GameFunction<SyncViewStateFunction>(GAME_SYNC_VIEW_STATE)(viewState, nullptr, cameraControl);
				}
			}

			renderer->ForceFullRedraw();
		}

		/** Gives the city's 3D view its new size inside its renderer, when a city is open. */
		void FitCityView(cIGZWin* window, WindowSizes const& sizes)
		{
			cRZAutoRefCount<cISC4View3DWinRenderer> view;
			if (window->QueryInterface(GZIID_cISC4View3DWin, view.AsPPVoid()))
			{
				cISC43DRenderViewport* const renderer = view->GetRenderer();
				if (renderer != nullptr)
				{
					FitRenderer(renderer, sizes);
				}

				return;
			}

			// The view fills the screen, so it is among the windows that do
			std::vector<cIGZWin*> children;
			window->EnumChildren(GZIID_cIGZWin, &CollectChildWindow, &children);
			for (cIGZWin* const child : children)
			{
				if (child->GetW() == sizes.newWidth && child->GetH() == sizes.newHeight)
				{
					FitCityView(child, sizes);
				}
			}
		}

		/**
		 * Gives the region view its new size inside its renderer and its scroll limits, when
		 * the region is shown, keeping the part of the region in its middle.
		 *
		 * The region view works these out once, as it is made (its Init, 0x7B1900): at the
		 * old size it would not scroll to the region's edges, or not at all, and its renderer
		 * smeared the strips scrolling into view as the city's did. Making the whole view
		 * again, as the game does each time it shows the region, fixed it too but took over
		 * four seconds, with the old picture on the screen.
		 */
		void FitRegionView(cIGZWin* root, WindowSizes const& sizes)
		{
			cIGZWin* const regionView = root->GetChildWindowFromIDRecursive(REGION_VIEW_WINDOW_ID);
			if (regionView == nullptr)
			{
				return;
			}

			// Move the corner so the middle stays where it was. The corner is a field of the
			// view object, which the window pointer starts, as cIGZWin is its first base (its
			// Init reaches the corner through the same pointer); read through bytes, since the
			// plugin has no type for the object.
			float* const corner = reinterpret_cast<float*>(reinterpret_cast<uint8_t*>(regionView) + REGION_VIEW_CORNER_OFFSET);
			corner[0] += static_cast<float>(sizes.oldWidth - sizes.newWidth) / 2.0f;
			corner[1] += static_cast<float>(sizes.oldHeight - sizes.newHeight) / 2.0f;

			// Then the limits, which the view brings the corner back inside of as it next
			// scrolls, should the middle now leave a gap at an edge
			GameFunction<RegionViewFunction>(GAME_UPDATE_REGION_SCROLL_LIMITS)(regionView, nullptr);

			// The renderer is a field of the view object too, read the same way
			cISC43DRenderViewport* const renderer = *reinterpret_cast<cISC43DRenderViewport**>(reinterpret_cast<uint8_t*>(regionView) + REGION_VIEW_RENDERER_OFFSET);
			if (renderer != nullptr)
			{
				FitRenderer(renderer, sizes);
			}

			// The tile layer, read the same way, had its grid made again as FitChildWindows
			// resized it. Put the grid back where the layer last moved it, so the tiles stand
			// for the right places, then have them all drawn: tiles keep the region's places,
			// not the screen's, so the view's next scroll moves the grid to the new corner like
			// any other. Left alone, the empty tiles showed the sky behind the region until a
			// scroll wrapped them round.
			uint8_t* const tileLayer = *reinterpret_cast<uint8_t**>(reinterpret_cast<uint8_t*>(regionView) + REGION_VIEW_TILE_LAYER_OFFSET);
			if (tileLayer != nullptr)
			{
				// Forget the corner first, as the layer skips a move to the corner it has
				int32_t* const tileCorner = reinterpret_cast<int32_t*>(tileLayer + TILE_LAYER_CORNER_OFFSET);
				int32_t const left = tileCorner[0];
				int32_t const top = tileCorner[1];
				tileCorner[0] = INT32_MIN;
				tileCorner[1] = INT32_MIN;

				GameFunction<MoveRegionTilesFunction>(GAME_MOVE_REGION_TILES)(tileLayer, nullptr, left, top);
				GameFunction<RedrawRegionTilesFunction>(GAME_REDRAW_REGION_TILES)(tileLayer, nullptr);
			}
		}

		/**
		 * Makes the waiting change: the renderer's window first, then the game's windows at
		 * the window's new size.
		 */
		void ApplyPendingScreen(void)
		{
			cRZAutoRefCount<cIOptionsAPIScreenDriver> screenDriver;
			if (!FindScreenDriver(screenDriver))
			{
				LogWarn("The renderer no longer changes the screen while the game runs, so %ux%u %s waits for the next start.", pendingSize.width, pendingSize.height, WindowModeName(pendingMode));
				return;
			}

			cIGZWin* const root = pendingManager->GetMainWindow();
			if (root == nullptr)
			{
				LogWarn("The game has no main window, so the screen change waits for the next start.");
				return;
			}

			// The size the game's windows were laid out for, which a -r launch option or an
			// earlier change can make other than the saved one
			int32_t const oldWidth = root->GetW();
			int32_t const oldHeight = root->GetH();

			if (!screenDriver->ApplyScreen(pendingSize.width, pendingSize.height, RendererWindowMode(pendingMode)))
			{
				LogWarn("The renderer could not change the screen to %ux%u %s, so it waits for the next start.", pendingSize.width, pendingSize.height, WindowModeName(pendingMode));
				return;
			}

			// The sizes come from the display's own list, far below INT32_MAX
			WindowSizes const sizes{ oldWidth, oldHeight, static_cast<int32_t>(pendingSize.width), static_cast<int32_t>(pendingSize.height) };

			// The window's resize already told the game's canvas its new area (0x98D37B).
			// Resize the root as the window manager does after a drag of the frame
			// (0x9DABAA), then everything in it, which the game leaves where it was.
			if (sizes.newWidth != sizes.oldWidth || sizes.newHeight != sizes.oldHeight)
			{
				SetGameResolution(pendingSize);
				ResetInterfaceProjection();
				root->SetArea(0, 0, sizes.newWidth, sizes.newHeight);
				ForgetClosedWindows(pendingManager);
				FitChildWindows(root, sizes);
				FitCityView(root, sizes);
				FitRegionView(root, sizes);
			}

			LogInfo("The screen is now %ux%u %s, from %dx%d.", pendingSize.width, pendingSize.height, WindowModeName(pendingMode), oldWidth, oldHeight);
		}

		/** Lets go of the waiting change, made or not. */
		void ClearPendingScreen(void)
		{
			if (pendingTimer != 0)
			{
				KillTimer(nullptr, pendingTimer);
				pendingTimer = 0;
			}

			if (pendingManager != nullptr)
			{
				pendingManager->Release();
				pendingManager = nullptr;
			}
		}

		/** Makes the waiting change once no modal window is open. */
		void CALLBACK OnIdleCheckTimer(HWND /* window */, UINT /* message */, UINT_PTR /* timer */, DWORD /* time */)
		{
			// The Graphic Options window asks for the change before its modal loop has ended
			// (0x9DA84F), and the timer runs inside that loop too, which dispatches every
			// message on the thread
			if (pendingManager->IsModal())
			{
				return;
			}

			ApplyPendingScreen();
			ClearPendingScreen();
		}
	}

	//// Private Functions (cOptionsAPIScreen)

	OptionsAPIWindowMode cOptionsAPIScreen::GetWindowMode(void)
	{
		// Read from the file each time, since a renderer asks while the game creates its
		// window, long before the Graphic Options window first loads it
		LoadWindowMode();
		return RendererWindowMode(optionsapi::GetWindowMode(IsFullscreenPreferred()));
	}

	//// Public API

	bool GetScreenObject(uint32_t interfaceId, void** object)
	{
		return screenObject.QueryInterface(interfaceId, object);
	}

	bool CanApplyScreenLive(void)
	{
		// The game's side of the change goes through its own functions and data, which are
		// only known in one version
		if (GetGameVersion() != SUPPORTED_GAME_VERSION)
		{
			return false;
		}

		cRZAutoRefCount<cIOptionsAPIScreenDriver> screenDriver;
		return FindScreenDriver(screenDriver);
	}

	bool ApplyScreenLive(cIGZWinMgr* manager, ScreenSize size, WindowMode mode)
	{
		if (manager == nullptr || !CanApplyScreenLive())
		{
			return false;
		}

		// A later choice replaces one still waiting
		ClearPendingScreen();

		pendingTimer = SetTimer(nullptr, 0, IDLE_CHECK_MILLISECONDS, &OnIdleCheckTimer);
		if (pendingTimer == 0)
		{
			LogWarn("No timer for the screen change, error %lu, so it waits for the next start.", GetLastError());
			return false;
		}

		manager->AddRef();
		pendingManager = manager;
		pendingSize = size;
		pendingMode = mode;
		return true;
	}
}
