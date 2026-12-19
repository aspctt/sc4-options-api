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

#include "BuiltInDeclarations.h"
#include "IniDocument.h"

#include <string>
#include <string_view>

namespace optionsapi
{
	//// Types

	namespace
	{
		/** A DLL other mods need, by file name, and the sentence saying why. */
		struct NeededDll
		{
			std::string_view fileName;
			std::string_view reason;
		};
	}

	//// Constants

	namespace
	{
		// The sentence for the DLLs the Colossus Addon Mod's core package
		// (cam:sc4-system-integration-module) lists among its dependencies in the sc4pac
		// channel. For SC4SIM, the Lua sandbox and the gambling upgrade the channel sweep counts
		// CAM packages alone (channel-sweep.md 2a); for Lua Extensions and Custom Budget
		// Departments it gives no count, and CAM's package file is what names them
		// (cam/36978-sc4-system-integration-module-sim.yaml).
		constexpr std::string_view NEEDED_BY_CAM = "The Colossus Addon Mod (CAM) depends on it.";

		// The sentence for both renderers: Graphic Options looks for each renderer's DLL among
		// the modules loaded (RendererChoice.cpp, RendererLabel), so from the next start one
		// switched off shows there as not installed
		constexpr std::string_view NEEDED_BY_GRAPHIC_OPTIONS = "Graphic Options counts this renderer as missing while it is off.";

		/*
		 * The DLLs other mods need (docs/mod-options.md 6.5), file names as the sc4pac channels
		 * install them. Each reason is a whole sentence ending in a full stop, as the notice
		 * puts it between "<Name> is needed by other mods:" and "They may stop working while it
		 * is off." The counts are the sc4pac packages that list the DLL as a dependency, from
		 * the channel sweep of December 2026; a DLL without a count there names who needs it
		 * instead. What a city saved without one loses is unverified, so no sentence says.
		 */
		constexpr NeededDll NEEDED_DLLS[] = {
			{ "NAM.dll", "The Network Addon Mod's networks are built on it." },
			{ "memo.submenus.dll", "20 sc4pac packages depend on it." },
			{ "SC4ResourceLoadingHooks.dll", "20 sc4pac packages depend on it." },
			{ "memo.transparent-texture-fix.dll", "11 sc4pac packages depend on it." },
			{ "SC4CustomOrdinanceHost.dll", "7 sc4pac packages depend on it." },
			{ "SC4MoreBuildingStyles.dll", "7 sc4pac packages depend on it." },
			{ "SC4RenderServices.dll", "Plop and Paint, Terrain Extensions and Zoning Extensions use its services." },
			{ "SC4LuaExtensions.dll", NEEDED_BY_CAM },
			{ "CustomBudgetDepartments.dll", NEEDED_BY_CAM },
			{ "SC4SIM.dll", NEEDED_BY_CAM },
			{ "memo.lua-sandbox.dll", NEEDED_BY_CAM },
			{ "SC4LegalizeGamblingUpgrade.dll", NEEDED_BY_CAM },
			{ "scvk.dll", NEEDED_BY_GRAPHIC_OPTIONS },
			{ "SCD3D11.dll", NEEDED_BY_GRAPHIC_OPTIONS },
		};
	}

	//// Public API

	bool FindNeededByReason(std::string_view dllFileName, std::string& outReason)
	{
		// Ignoring ASCII case: Windows ignores case in file names, and every name in the table
		// is ASCII, so no other letter needs folding. A name spelt any other way does not
		// match, and that DLL is switched off without asking, like every DLL outside the table.
		for (NeededDll const& needed : NEEDED_DLLS)
		{
			if (IsSameName(needed.fileName, dllFileName, NameMatch::IgnoringCase))
			{
				outReason = needed.reason;
				return true;
			}
		}

		return false;
	}
}
