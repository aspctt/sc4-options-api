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

#include <OptionsAPIRenderer.h>
#include <SC4VideoPreferences.h>

#include <stdint.h>

/**
 * The renderer the player chose in Graphic Options, and asking the game for it.
 *
 * The game picks its driver by class ID from three slots, which plugins take over:
 * scvk the OpenGL one, scd3d11 the DirectX one, and scvk the DirectX one too below
 * scd3d11, so that a player who installs nothing else draws with Vulkan. The game itself
 * only ever starts the DirectX or Software slot from its preferences (0x44CE40), so the
 * plugin asks for the chosen renderer's slot at every start (OptionsAPIRenderer.h has the
 * mapping). Legacy Hardware is the game's own DirectX 7, which no renderer leaves the
 * DirectX slot to, so the plugin claims that slot itself, above every renderer, with the
 * game's own driver in it.
 *
 * The choice is saved in SC4OptionsAPI Preferences.ini, since SimCity 4.cfg's driver type
 * only tells the slots apart, and SimCity 4.cfg gets the slot's type so that a game without
 * the plugin starts close to it. A -d launch option chooses for its launch alone.
 */
namespace optionsapi
{
	//// Constants

	// The game's DirectX slot, which the plugin claims for Legacy Hardware
	constexpr uint32_t DIRECTX_DRIVER_CLASS = 0xBADB6906;

	// The version the claim is made at. The game's COM keeps the highest version a class is
	// claimed at, compared unsigned, and the first claim on a tie (0x87BD51), so this one
	// wins over scd3d11's 1000000 and scvk's 999999 in whatever order the DLLs load. The
	// player chose the game's own driver over every renderer's, so nothing should outrank it.
	constexpr uint32_t DIRECTX_SLOT_CLAIM_VERSION = 0xFFFFFFFF;

	// The renderers' DLLs, by the names their releases ship them under. Windows matches
	// a loaded module's name in any case.
	constexpr char const* SCVK_MODULE_NAME = "scvk.dll";
	constexpr char const* SCD3D11_MODULE_NAME = "SCD3D11.dll";

	//// Public API

	/** The renderer's name, as it is saved and logged. */
	char const* RendererName(OptionsAPIRenderer renderer);

	/**
	 * The renderer's row in the Graphic Options window: its name, and why it cannot be
	 * chosen when it cannot, such as "Vulkan (SCVK Not Installed)".
	 */
	char const* RendererLabel(OptionsAPIRenderer renderer);

	/**
	 * Whether the renderer can be chosen: Vulkan needs scvk and a Vulkan driver, DirectX 11
	 * needs scd3d11, and Legacy Hardware the game's own DirectX 7 driver where the plugin
	 * knows it. Asks for loaded DLLs, so it is only right once every plugin is loaded.
	 */
	bool IsRendererOffered(OptionsAPIRenderer renderer);

	/** The plugin's default: the first renderer offered of Vulkan, DirectX 11 and Legacy Hardware. */
	OptionsAPIRenderer DefaultRenderer(void);

	/**
	 * Whether scvk or scd3d11 is loaded, whether or not it can start. Only right once
	 * every plugin is loaded.
	 */
	bool IsModernRendererInstalled(void);

	/**
	 * Whether the plugin claims the game's DirectX slot for Legacy Hardware. Decided once,
	 * from the saved choice, the first time it is asked, which the director does as the
	 * game loads the plugin: the game's COM only learns a DLL's classes then. A -d launch
	 * never claims it.
	 */
	bool IsDirectXSlotClaimed(void);

	/** Builds the game's own DirectX 7 driver for the claimed DirectX slot. */
	bool CreateLegacyDirectXDriver(uint32_t interfaceId, void** outInterface);

	/**
	 * The renderer a start without a -d launch option asks for: the saved choice when it
	 * is offered, else the default. None in a game version the plugin does not know, where
	 * it asks for nothing. Only right once every plugin is loaded.
	 */
	OptionsAPIRenderer GetChosenRenderer(void);

	/** The renderer this start asked for: the chosen one, or None when a -d launch option chose. */
	OptionsAPIRenderer GetRequestedRenderer(void);

	/**
	 * Asks the game for the chosen renderer's slot, unless a -d launch option chose one.
	 * Call once, after every plugin is loaded and before the graphic system starts, which
	 * is the plugin's PreFrameWorkInit.
	 */
	void RequestChosenRenderer(SC4VideoPreferences& video);

	/**
	 * Saves a renderer chosen in Graphic Options for the next start. Returns false when the
	 * game's folder is unknown or the file could not be written.
	 */
	bool SaveChosenRenderer(OptionsAPIRenderer renderer);

	/** The video preferences' driver type for the renderer's slot: 0 Software, 1 DirectX, 0xFF other. */
	uint8_t RendererDriverType(OptionsAPIRenderer renderer);

	/** Hands renderers the cIOptionsAPIRenderer object, as the game's COM asks for it. */
	bool GetRendererObject(uint32_t interfaceId, void** object);
}
