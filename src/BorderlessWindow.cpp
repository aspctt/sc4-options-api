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
		// Windows' CreateWindowExA, as the game's import of it holds it
		using CreateWindowFunction = HWND (WINAPI*)(DWORD extendedStyle, LPCSTR className, LPCSTR windowName, DWORD style, int left, int top, int width, int height, HWND parent, HMENU menu, HINSTANCE instance, LPVOID parameter);
	}

	//// Constants

	namespace
	{
		// The version the addresses below and in GraphicSystem.h were found in
		constexpr uint16_t SUPPORTED_GAME_VERSION = 641;

		// The game's import of CreateWindowExA, the entry of its import address table that
		// every window the game's own code makes goes through: DirectX 7's at 0x889101 and
		// Software's at 0x8E182B among them. scvk and scd3d11 import it into their own DLLs,
		// so their windows never pass here.
		constexpr uintptr_t CREATE_WINDOW_IMPORT = 0x00A804E8;

		// The classes of the windows the game's DirectX 7 and Software renderers draw in
		// (0x888F50, 0x8E1610). Software also makes a small window of its own, of another
		// class, for its statistics.
		constexpr char const* GAME_DRIVER_WINDOW_CLASSES[] = { "GDriverClass--DirectX", "GDriverClass--Software" };

		// The styles a borderless window keeps from the renderer's: whether it starts shown,
		// which each renderer decides for itself, and how it clips. The rest is the frame.
		constexpr DWORD KEPT_WINDOW_STYLES = WS_VISIBLE | WS_CLIPSIBLINGS | WS_CLIPCHILDREN;

		static_assert(sizeof(CreateWindowFunction) == 4, "The import holds a 32-bit pointer");
	}

	//// State

	namespace
	{
		bool isInstallDone = false;

		// Whether the hook makes driver windows borderless. It stays in the import when
		// something else hooked over it, so it only stops changing windows then.
		bool isMakingBorderless = false;

		GamePatch createWindowPatch;
		CreateWindowFunction nextCreateWindow = nullptr;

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

		/** Whether a window about to be made is the one a renderer of the game's own draws in. */
		bool IsGameDriverWindow(LPCSTR className, HWND parent)
		{
			// A class can also be given as an atom, a number below 0x10000 in place of its
			// name, which none of the drivers' windows is
			if (parent != nullptr || className == nullptr || IS_INTRESOURCE(className))
			{
				return false;
			}

			for (char const* const driverClass : GAME_DRIVER_WINDOW_CLASSES)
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
			if (!createWindowPatch.Restore())
			{
				LogDebug("Borderless: something else hooked the game's window making since, so the plugin's hook stays in front of it and passes every window on.");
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
				LogWarn("Borderless: another window of the game's renderer was made while one was held, so the new one is not held in place.");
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

		/** The game's import of CreateWindowExA: makes the renderer's window borderless. */
		HWND WINAPI OnCreateWindow(DWORD extendedStyle, LPCSTR className, LPCSTR windowName, DWORD style, int left, int top, int width, int height, HWND parent, HMENU menu, HINSTANCE instance, LPVOID parameter)
		{
			if (!isMakingBorderless || !IsGameDriverWindow(className, parent))
			{
				return nextCreateWindow(extendedStyle, className, windowName, style, left, top, width, height, parent, menu, instance, parameter);
			}

			// A popup has no frame, so its outer size is the drawing's, and covering the
			// monitor exactly is what Windows takes for a fullscreen window, hiding the
			// taskbar while it is in front
			LONG const monitorWidth = heldBounds.right - heldBounds.left;
			LONG const monitorHeight = heldBounds.bottom - heldBounds.top;
			HWND const window = nextCreateWindow(extendedStyle, className, windowName, WS_POPUP | (style & KEPT_WINDOW_STYLES), heldBounds.left, heldBounds.top, monitorWidth, monitorHeight, parent, menu, instance, parameter);
			if (window == nullptr)
			{
				return nullptr;
			}

			wasWindowMade = true;
			HoldWindow(window);
			LogInfo("Borderless: the window of class %s covers the main monitor at %ldx%ld, in place of the renderer's %dx%d with style 0x%08lX.", className, monitorWidth, monitorHeight, width, height, style);
			return window;
		}

		/** Puts the plugin's hook in the game's import of CreateWindowExA. */
		bool PatchCreateWindowImport(void)
		{
			uint8_t const* const import = ResolveGameAddress(CREATE_WINDOW_IMPORT);
			CreateWindowFunction current = nullptr;
			if (import == nullptr || !ReadGameMemory(import, current) || current == nullptr)
			{
				return false;
			}

			// The patch replaces whatever the import holds now, Windows' own function or a
			// compatibility shim or another plugin's hook in front of it, and the hook calls on
			// to that. Both pointers are the four bytes the import holds.
			CreateWindowFunction const hook = &OnCreateWindow;
			uint8_t currentBytes[sizeof(current)] = {};
			uint8_t hookBytes[sizeof(hook)] = {};
			memcpy(currentBytes, &current, sizeof(current));
			memcpy(hookBytes, &hook, sizeof(hook));

			nextCreateWindow = current;
			createWindowPatch = GamePatch::Bytes(CREATE_WINDOW_IMPORT, { currentBytes[0], currentBytes[1], currentBytes[2], currentBytes[3] }, { hookBytes[0], hookBytes[1], hookBytes[2], hookBytes[3] });
			return createWindowPatch.Write();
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

		// Only the game's own renderers, and only for Borderless: the window mode already
		// says Fullscreen for -f or a -r size that is not the desktop's, and Windowed for -w.
		// A -d launch asked for no renderer, so the one drawing is not known here.
		// The saved mode is only read when asked for, and nothing may have asked yet: a start
		// that is not the first and not Legacy Hardware has not read it by now (OnStart)
		isInstallDone = true;
		LoadWindowMode();
		OptionsAPIRenderer const renderer = GetRequestedRenderer();
		bool const isGameRenderer = renderer == OptionsAPIRenderer::LegacyHardware || renderer == OptionsAPIRenderer::Software;
		if (!isGameRenderer || GetWindowMode(video.bFullScreen != 0) != WINDOW_MODE_BORDERLESS)
		{
			return false;
		}

		uint16_t const gameVersion = GetGameVersion();
		if (gameVersion != SUPPORTED_GAME_VERSION)
		{
			LogWarn("Borderless: %s starts fullscreen at the desktop's size, since its window is only known in version %u, not %u.", RendererName(renderer), SUPPORTED_GAME_VERSION, gameVersion);
			return false;
		}

		if (!ReadMainMonitorBounds(heldBounds))
		{
			LogWarn("Borderless: the main monitor is unknown, so %s starts fullscreen at the desktop's size.", RendererName(renderer));
			return false;
		}

		// The hook goes in first: a window asked for without it would have a frame
		if (!PatchCreateWindowImport())
		{
			LogWarn("Borderless: the game's window making could not be changed at 0x%08lX, so %s starts fullscreen at the desktop's size.", createWindowPatch.GameAddress(), RendererName(renderer));
			return false;
		}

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

		// Without a window of the game's, a renderer in a DLL drew instead, such as scd3d11
		// switching a chosen Software to its own DirectX, in a window it made itself
		if (!wasWindowMade)
		{
			LogWarn("Borderless: no renderer of the game's own made a window, so the renderer drawing runs in a window with a frame.");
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
