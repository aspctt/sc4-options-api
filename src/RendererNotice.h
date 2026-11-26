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

/**
 * A notice, shown once ever, that no modern renderer is installed, recommending scvk.
 *
 * Without scvk or scd3d11 the game draws with its own DirectX 7, the Legacy Hardware
 * renderer, which closes at screens past 2048 without a wrapper. The notice waits for the
 * region view, where the game can show a dialog and the player can read it, and
 * SC4OptionsAPI Preferences.ini remembers that it was shown.
 */
namespace optionsapi
{
	//// Public API

	/**
	 * Shows the notice once the region view opens, unless a modern renderer is installed
	 * or it was shown before. Call once the game is up, in PostAppInit. Calling it again
	 * changes nothing.
	 */
	void InstallRendererNotice(void);

	/** Stops waiting for the region view. Call as the game shuts down. */
	void UninstallRendererNotice(void);
}
