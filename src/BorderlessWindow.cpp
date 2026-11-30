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
#include "GamePatch.h"
#include "GraphicSystem.h"
#include "ImportPatch.h"
#include "Logger.h"
#include "RendererChoice.h"
#include "SC4Version.h"
#include "ScreenOptions.h"

#include <cIGZFrameWork.h>
#include <cRZAutoRefCount.h>
#include <cRZCOMDllDirector.h>

#include <windows.h>

#include <stdint.h>
#include <string.h>

namespace optionsapi
{
	//// Types

	namespace
	{
		// Windows' CreateWindowExA, as a module's import of it holds it
		using CreateWindowFunction = HWND (WINAPI*)(DWORD extendedStyle, LPCSTR className, LPCSTR windowName, DWORD style, int left, int top, int width, int height, HWND parent, HMENU menu, HINSTANCE instance, LPVOID parameter);

		/** One module's import of CreateWindowExA with the plugin's hook in it, and what the hook calls on to. */
		struct WindowImport
		{
			ImportPatch patch;
			CreateWindowFunction next = nullptr;
		};
	}

	//// Constants

	namespace
	{
		// The version the addresses in GraphicSystem.h were found in
		constexpr uint16_t SUPPORTED_GAME_VERSION = 641;

		// Where CreateWindowExA comes from. Every window the game's own code makes goes
		// through the game's import of it (0xA804E8): DirectX 7's at 0x889101 and Software's
		// at 0x8E182B among them. scd3d11 imports it into its own DLL (0x100A22C4 at its
		// preferred base in 0.5.0), so its window only passes through that import. scvk's
		// goes through scvk's own, which the plugin leaves alone: scvk makes its own
		// borderless window.
		constexpr char const* WINDOW_FUNCTIONS_DLL = "USER32.dll";
		constexpr char const* CREATE_WINDOW_FUNCTION = "CreateWindowExA";

		// The classes of the windows the renderers draw in: the game's DirectX 7 and Software
		// (0x888F50, 0x8E1610), and scd3d11's. Software also makes a small window of its own,
		// of another class, for its statistics.
		constexpr char const* DRIVER_WINDOW_CLASSES[] = { "GDriverClass--DirectX", "GDriverClass--Software", "GDriverClass--Direct3D11" };

		// The styles a borderless window keeps from the renderer's: whether it starts shown,
		// which each renderer decides for itself, and how it clips. The rest is the frame.
		constexpr DWORD KEPT_WINDOW_STYLES = WS_VISIBLE | WS_CLIPSIBLINGS | WS_CLIPCHILDREN;
	}

	//// State

	namespace
	{
		bool isInstallDone = false;

		// Whether the hooks make renderers' windows borderless. A hook stays in its import
		// when something else hooked over it, so it only stops changing windows then.
		bool isMakingBorderless = false;

		// The game's import, for its own renderers' windows, and scd3d11's, for its own
		WindowImport gameImport;
		WindowImport scd3d11Import;

		// The main monitor's bounds, which the window covers and is held at
		RECT heldBounds{};

		// The window held there, and the procedure it had before the plugin's
		HWND heldWindow = nullptr;
		WNDPROC previousWindowProcedure = nullptr;
		bool wasWindowMade = false;
	}

	//// Private Functions

	namespace
	{
		LRESULT CALLBACK OnHeldWindowMessage(HWND window, UINT message, WPARAM wParam, LPARAM lParam);

		template <typename Function>
		Function GameFunction(uintptr_t address)
		{
			// A function's address fits a pointer in this 32-bit process, so it converts to the
			// function type exactly
			return reinterpret_cast<Function>(ResolveGameAddress(address));
		}

		/** The main monitor's bounds, which a borderless window covers. */
		bool ReadMainMonitorBounds(RECT& bounds)
		{
			MONITORINFO monitor{};
			monitor.cbSize = sizeof(monitor);

			POINT const origin{ 0, 0 };
			if (GetMonitorInfoW(MonitorFromPoint(origin, MONITOR_DEFAULTTOPRIMARY), &monitor) == 0)
			{
				return false;
			}

			bounds = monitor.rcMonitor;
			return true;
		}

		/** Whether a window about to be made is the one a renderer draws in. */
		bool IsDriverWindow(LPCSTR className, HWND parent)
		{
			// A class can also be given as an atom, a number below 0x10000 in place of its
			// name, which none of the drivers' windows is
			if (parent != nullptr || className == nullptr || IS_INTRESOURCE(className))
			{
				return false;
			}

			for (char const* const driverClass : DRIVER_WINDOW_CLASSES)
			{
				if (strcmp(className, driverClass) == 0)
				{
					return true;
				}
			}

			return false;
		}

		/** Puts the held window's own procedure back, as it is destroyed or the game shuts down. */
		void ReleaseWindow(void)
		{
			if (heldWindow == nullptr)
			{
				return;
			}

			// Only while the plugin's procedure is still the window's: a procedure put in front
			// of it since would be cut off otherwise. A function's address fits a LONG_PTR in
			// this 32-bit process, which is how the window keeps it.
			if (GetWindowLongPtrA(heldWindow, GWLP_WNDPROC) == reinterpret_cast<LONG_PTR>(&OnHeldWindowMessage))
			{
				SetWindowLongPtrA(heldWindow, GWLP_WNDPROC, reinterpret_cast<LONG_PTR>(previousWindowProcedure));
			}

			heldWindow = nullptr;
		}

		/** Stops making new windows borderless, leaving the one made as it is. */
		void StopMakingBorderless(void)
		{
			isMakingBorderless = false;

			// Both are tried, as either may have been hooked over
			bool const isGameRestored = gameImport.patch.Restore();
			bool const isSCD3D11Restored = scd3d11Import.patch.Restore();
			if (!isGameRestored || !isSCD3D11Restored)
			{
				LogDebug("Borderless: something else hooked window making since, so the plugin's hook stays in front of it and passes every window on.");
			}
		}

		/**
		 * Holds the window at the main monitor's bounds while it is not minimised.
		 *
		 * DirectX 7 sizes its window to the outer size of the frame it asked for, which is
		 * larger than the screen, and the graphic system centres a window in the work area,
		 * off the taskbar (0x889139, 0x98B8E0). Either would move the drawing off the
		 * monitor's corner. Every move and size goes through WM_WINDOWPOSCHANGING, which may
		 * still change them. A window being minimised already says so, and keeps its place.
		 */
		LRESULT CALLBACK OnHeldWindowMessage(HWND window, UINT message, WPARAM wParam, LPARAM lParam)
		{
			// Taken first, since a window being destroyed lets go of it below
			WNDPROC const previous = previousWindowProcedure;

			if (message == WM_WINDOWPOSCHANGING && !IsIconic(window))
			{
				// The message's lParam is the change about to be made, a WINDOWPOS the window
				// may still alter (WM_WINDOWPOSCHANGING)
				WINDOWPOS* const change = reinterpret_cast<WINDOWPOS*>(lParam);
				change->x = heldBounds.left;
				change->y = heldBounds.top;
				change->cx = heldBounds.right - heldBounds.left;
				change->cy = heldBounds.bottom - heldBounds.top;
			}
			else if (message == WM_NCDESTROY && window == heldWindow)
			{
				ReleaseWindow();
			}

			return CallWindowProcA(previous, window, message, wParam, lParam);
		}

		/** Holds the window the renderer just made at the main monitor's bounds. */
		void HoldWindow(HWND window)
		{
			// One window is held at a time. A renderer that fails destroys its window before
			// the next one makes another.
			if (heldWindow != nullptr)
			{
				LogWarn("Borderless: another window of a renderer was made while one was held, so the new one is not held in place.");
				return;
			}

			// The procedure the window had is the class's, kept as a LONG_PTR the same way as
			// the plugin's goes in (ReleaseWindow)
			LONG_PTR const previous = SetWindowLongPtrA(window, GWLP_WNDPROC, reinterpret_cast<LONG_PTR>(&OnHeldWindowMessage));
			if (previous == 0)
			{
				LogWarn("Borderless: the window could not be held in place (error %lu), so the game may move it.", GetLastError());
				return;
			}

			previousWindowProcedure = reinterpret_cast<WNDPROC>(previous);
			heldWindow = window;
		}

		/** Makes a window through next, borderless at the main monitor's bounds when a renderer draws in it. */
		HWND CreateWindowThrough(CreateWindowFunction next, DWORD extendedStyle, LPCSTR className, LPCSTR windowName, DWORD style, int left, int top, int width, int height, HWND parent, HMENU menu, HINSTANCE instance, LPVOID parameter)
		{
			if (!isMakingBorderless || !IsDriverWindow(className, parent))
			{
				return next(extendedStyle, className, windowName, style, left, top, width, height, parent, menu, instance, parameter);
			}

			// A popup has no frame, so its outer size is the drawing's, and covering the
			// monitor exactly is what Windows takes for a fullscreen window, hiding the
			// taskbar while it is in front
			LONG const monitorWidth = heldBounds.right - heldBounds.left;
			LONG const monitorHeight = heldBounds.bottom - heldBounds.top;
			HWND const window = next(extendedStyle, className, windowName, WS_POPUP | (style & KEPT_WINDOW_STYLES), heldBounds.left, heldBounds.top, monitorWidth, monitorHeight, parent, menu, instance, parameter);
			if (window == nullptr)
			{
				return nullptr;
			}

			wasWindowMade = true;
			HoldWindow(window);
			LogInfo("Borderless: the window of class %s covers the main monitor at %ldx%ld, in place of the renderer's %dx%d with style 0x%08lX.", className, monitorWidth, monitorHeight, width, height, style);
			return window;
		}

		/** The game's import of CreateWindowExA, for its own renderers' windows. */
		HWND WINAPI OnGameCreateWindow(DWORD extendedStyle, LPCSTR className, LPCSTR windowName, DWORD style, int left, int top, int width, int height, HWND parent, HMENU menu, HINSTANCE instance, LPVOID parameter)
		{
			return CreateWindowThrough(gameImport.next, extendedStyle, className, windowName, style, left, top, width, height, parent, menu, instance, parameter);
		}

		/** scd3d11's import of CreateWindowExA, for its window. */
		HWND WINAPI OnSCD3D11CreateWindow(DWORD extendedStyle, LPCSTR className, LPCSTR windowName, DWORD style, int left, int top, int width, int height, HWND parent, HMENU menu, HINSTANCE instance, LPVOID parameter)
		{
			// Leave a window scd3d11 makes borderless itself as it is
			//
			// A scd3d11 that reads the window mode from the plugin asks for a popup covering
			// the monitor when Borderless is chosen, and changes its window while the game
			// runs (cIOptionsAPIScreenDriver). Held at the monitor's bounds, a switch to
			// another size or to a window would be undone. One that reads nothing asks for a
			// window with a frame, which the hook still makes borderless.
			if (isMakingBorderless && IsDriverWindow(className, parent) && (style & WS_POPUP) != 0)
			{
				HWND const window = scd3d11Import.next(extendedStyle, className, windowName, style, left, top, width, height, parent, menu, instance, parameter);
				wasWindowMade = window != nullptr;
				LogInfo("Borderless: scd3d11 makes its window borderless itself, at %dx%d, so it is not held in place.", width, height);
				return window;
			}

			return CreateWindowThrough(scd3d11Import.next, extendedStyle, className, windowName, style, left, top, width, height, parent, menu, instance, parameter);
		}

		/**
		 * Puts hook in a module's import of CreateWindowExA. Returns false when the module
		 * imports none or the import could not be written.
		 */
		bool HookWindowImport(HMODULE module, CreateWindowFunction hook, WindowImport& windowImport)
		{
			// The hook calls on to whatever the import holds now, Windows' own function or a
			// compatibility shim or another plugin's hook in front of it, so that is taken
			// before the hook can be called
			windowImport.patch = ImportPatch::Find(module, WINDOW_FUNCTIONS_DLL, CREATE_WINDOW_FUNCTION);
			windowImport.next = windowImport.patch.Read<CreateWindowFunction>();
			return windowImport.next != nullptr && windowImport.patch.Write(hook);
		}

		/**
		 * Asks the graphic system to start in a window of the size given, in place of the
		 * fullscreen the preferences asked for (0x44CE40). The colour depth stays theirs: a
		 * window takes the desktop's, which is 32 bits from Windows 8 on, as the preferences
		 * are unless -r asks for 16, and the graphic system starts fullscreen when they differ.
		 */
		bool AskForWindow(LONG width, LONG height)
		{
			cRZAutoRefCount<cIGZUnknown> graphicSystem;
			if (!RZGetFrameWork()->GetSystemService(GRAPHIC_SYSTEM_SERVICE_ID, GZIID_cIGZGraphicSystem, graphicSystem.AsPPVoid()))
			{
				return false;
			}

			// Monitor sizes are a few thousand pixels, positive, which the metrics hold
			GameDisplayMetrics metrics{};
			GameFunction<GameMetricsFunction>(GAME_GET_GAME_METRICS)(graphicSystem, nullptr, &metrics);
			metrics.width = static_cast<uint32_t>(width);
			metrics.height = static_cast<uint32_t>(height);
			GameFunction<GameMetricsFunction>(GAME_SET_GAME_RESOLUTION)(graphicSystem, nullptr, &metrics);
			GameFunction<WindowedModeFunction>(GAME_SET_WINDOWED_MODE)(graphicSystem, nullptr, true);
			return true;
		}
	}

	//// Public API

	bool InstallBorderlessWindow(SC4VideoPreferences const& video)
	{
		if (isInstallDone)
		{
			return isMakingBorderless;
		}

		// Only the renderers without a borderless window from the player's choice, and only
		// for Borderless: the window mode already says Fullscreen for -f or a -r size that is
		// not the desktop's, and Windowed for -w. A -d launch asked for no renderer, so the
		// one drawing is not known here. The saved mode is only read when asked for, and
		// nothing may have asked yet: a start that is not the first and not Legacy Hardware
		// has not read it by now (OnStart)
		isInstallDone = true;
		LoadWindowMode();
		OptionsAPIRenderer const renderer = GetRequestedRenderer();
		bool const isRendererHeldHere = renderer == OptionsAPIRenderer::LegacyHardware || renderer == OptionsAPIRenderer::Software || renderer == OptionsAPIRenderer::DirectX11;
		if (!isRendererHeldHere || GetWindowMode(video.bFullScreen != 0) != WINDOW_MODE_BORDERLESS)
		{
			return false;
		}

		uint16_t const gameVersion = GetGameVersion();
		if (gameVersion != SUPPORTED_GAME_VERSION)
		{
			LogWarn("Borderless: %s starts fullscreen at the desktop's size, since the graphic system is only known in version %u, not %u.", RendererName(renderer), SUPPORTED_GAME_VERSION, gameVersion);
			return false;
		}

		if (!ReadMainMonitorBounds(heldBounds))
		{
			LogWarn("Borderless: the main monitor is unknown, so %s starts fullscreen at the desktop's size.", RendererName(renderer));
			return false;
		}

		// The hooks go in first: a window asked for without them would have a frame. Both
		// whenever scd3d11 is loaded, since it can draw in place of a chosen Software, and
		// the game's renderers make a window when scd3d11 fails to start. The chosen
		// renderer's own is the one that must go in.
		bool const isGameHooked = HookWindowImport(GetModuleHandleW(nullptr), &OnGameCreateWindow, gameImport);
		HMODULE const scd3d11Module = GetModuleHandleA(SCD3D11_MODULE_NAME);
		bool const isSCD3D11Hooked = scd3d11Module != nullptr && HookWindowImport(scd3d11Module, &OnSCD3D11CreateWindow, scd3d11Import);
		bool const isRendererHooked = (renderer == OptionsAPIRenderer::DirectX11) ? isSCD3D11Hooked : isGameHooked;
		if (!isRendererHooked)
		{
			LogWarn("Borderless: the window making of %s could not be changed, so it starts fullscreen at the desktop's size.", RendererName(renderer));
			StopMakingBorderless();
			return false;
		}

		LogDebug("Borderless: hooked the game's window making at 0x%08lX and scd3d11's at 0x%08lX.", gameImport.patch.SlotAddress(), scd3d11Import.patch.SlotAddress());

		isMakingBorderless = true;
		LONG const monitorWidth = heldBounds.right - heldBounds.left;
		LONG const monitorHeight = heldBounds.bottom - heldBounds.top;
		if (!AskForWindow(monitorWidth, monitorHeight))
		{
			LogWarn("Borderless: the graphic system is not up, so %s starts fullscreen at the desktop's size.", RendererName(renderer));
			StopMakingBorderless();
			return false;
		}

		// The preferences hold the desktop's size, which the monitor's matches unless
		// Windows scales the game's coordinates for the display
		ScreenSize const desktop = DesktopScreenSize();
		if (desktop.width != static_cast<uint32_t>(monitorWidth) || desktop.height != static_cast<uint32_t>(monitorHeight))
		{
			LogInfo("Borderless: the main monitor is %ldx%ld to the game, and the desktop %ux%u.", monitorWidth, monitorHeight, desktop.width, desktop.height);
		}

		LogInfo("Borderless: %s starts in a window covering the main monitor at %ldx%ld.", RendererName(renderer), monitorWidth, monitorHeight);
		return true;
	}

	void FinishBorderlessWindow(void)
	{
		if (!isMakingBorderless)
		{
			return;
		}

		// The window made stays borderless and held; only new windows are left alone
		StopMakingBorderless();

		// Without a window of a known class, a renderer the plugin does not know drew
		// instead, in a window it made itself
		if (!wasWindowMade)
		{
			LogWarn("Borderless: none of the renderers the plugin knows made a window, so the renderer drawing runs in a window with a frame.");
			return;
		}

		// Where the window ended up once the game was up, after every move it asked for. The
		// style is a bit set the API returns as a signed number.
		if (heldWindow != nullptr)
		{
			RECT bounds{};
			RECT client{};
			GetWindowRect(heldWindow, &bounds);
			GetClientRect(heldWindow, &client);
			unsigned long const style = static_cast<unsigned long>(GetWindowLongA(heldWindow, GWL_STYLE));
			LogDebug("Borderless: the window is at %ld,%ld..%ld,%ld with a %ldx%ld drawing area, style 0x%08lX, in front %d.", bounds.left, bounds.top, bounds.right, bounds.bottom, client.right, client.bottom, style, (GetForegroundWindow() == heldWindow) ? 1 : 0);
		}
	}

	void UninstallBorderlessWindow(void)
	{
		// The window can outlive the plugin's DLL as the game shuts down, so it gets its own
		// procedure back while the plugin is still loaded
		FinishBorderlessWindow();
		ReleaseWindow();
	}
}
