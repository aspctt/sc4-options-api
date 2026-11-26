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

#pragma once

//// Dependencies

#include "ScreenOptions.h"

#include <OptionsAPIRenderer.h>
#include <SC4VideoPreferences.h>

#include <stdint.h>

class cIGZUnknown;

/**
 * The renderer drawing the game, and the screen sizes a renderer can start at.
 *
 * The game picks its driver by class ID, from three slots: DirectX, OpenGL and Software.
 * Plugins take those slots over: scvk the OpenGL one, and the DirectX one too so that it
 * draws without any other setup, handing that one back to the game's DirectX 7 when Vulkan
 * is missing; scd3d11 the DirectX one. So only the driver in use says which renderer draws;
 * the one the player chose for the next start is in RendererChoice.h.
 *
 * The game's own DirectX 7 closes without a message at a screen wider or taller than 2048,
 * unless a DirectX wrapper such as dgVoodoo 2 or DxWrapper stands in for DirectX. A wrapper
 * is a ddraw.dll beside the game's executable, which Windows loads in place of its own.
 * No other renderer is held to a size here.
 */
namespace optionsapi
{
	//// Constants

	// The widest and the tallest screen the game's DirectX 7 starts at without a wrapper
	constexpr uint32_t DIRECTX7_LARGEST_SIDE = 2048;

	//// Public API

	/**
	 * The graphic system's driver, as a cIGZGDriver, or null before the graphic system has
	 * started. The game holds it for as long as it runs and hands it out without a
	 * reference.
	 */
	cIGZUnknown* GetRunningDriver(void);

	/** Logs which DLL the driver drawing comes from, which says which renderer it is. */
	void LogRunningDriver(void);

	/**
	 * Whether the renderer drawing the game is the game's own DirectX 7 without a DirectX
	 * wrapper, so that it only starts at sizes up to DIRECTX7_LARGEST_SIDE. False before
	 * the graphic system has started, since nothing is known of the renderer then.
	 */
	bool IsScreenSizeLimited(void);

	/** Whether the renderer drawing the game starts at a screen of this size. */
	bool IsScreenSizeSupported(ScreenSize size);

	/**
	 * Whether a renderer starts at a screen of this size: Legacy Hardware up to the game's
	 * DirectX 7 limit without a wrapper, the others at any. None, when the plugin asked for
	 * no renderer, goes by the one drawing.
	 */
	bool CanRendererStartAt(OptionsAPIRenderer renderer, ScreenSize size);

	/**
	 * The largest size the display offers that a renderer starts at, of the desktop's
	 * shape where the display has one, so the picture is not stretched.
	 */
	ScreenSize LargestScreenSizeFor(OptionsAPIRenderer renderer);

	/**
	 * Moves a size the renderer cannot start at to the largest one it can, so its start
	 * does not close the game. A saved borderless window counts at the desktop's size and
	 * becomes fullscreen. Returns whether the size moved.
	 */
	bool KeepSupportedScreenSize(SC4VideoPreferences& video, OptionsAPIRenderer renderer);
}
