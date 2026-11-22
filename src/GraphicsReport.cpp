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

#include "GraphicsReport.h"
#include "Logger.h"

#include <cISC4App.h>
#include <cISC4RenderProperties.h>
#include <SC4Preferences.h>

#include <stdint.h>

namespace optionsapi
{
	//// Private Functions

	namespace
	{
		/** The preferences behind the Graphic Options menu, as the game saved them. */
		void LogVideoPreferences(SC4VideoPreferences const& video)
		{
			// The values are logged raw rather than as Low, Medium and High: which number
			// means which level is one of the things this report is here to establish.
			LogInfo("Video mode: %ux%u at %u bits, %s, driver type %u.", video.width, video.height, video.bitDepth, (video.bFullScreen != 0) ? "fullscreen" : "windowed", video.driverType);
			LogInfo("Levels: visual effects %u, cars and sims %u, shadows %u, texture quality %u, city detail %u, building draw speed %u.", video.visualEffects, video.carsAnsSims, video.shadows, video.textureQuality, video.cityDetail, video.buildingLoaderSpeedGroup);
			LogInfo("Switches: clouds and fog %u, waves %u, translucency %u, cursor %u, variable speed automata %u.", video.bAtmosphericEffects, video.bWaterEffects, video.bTranslucency, video.cursorType, video.variableSpeedAutomata);

			// While this byte is set, the next start fills every level in afresh from the
			// rules' picks and clears it (0x44C4BA). Graphics Rules.sgr saw it as
			// prefsFirstTime (0x7CFFE2).
			LogInfo("First-time flag: %u.", video.field0_0x0);
		}

		/**
		 * Every property the property store registered, with its value. The IDs are indexes
		 * into the store's bool, int and float tables (0x7E3210 registers them in order), so
		 * counting up to each table's size visits every one.
		 */
		void LogRenderProperties(cISC4RenderProperties& properties)
		{
			int32_t const boolCount  = properties.NumBoolProperties();
			int32_t const intCount   = properties.NumIntProperties();
			int32_t const floatCount = properties.NumFloatProperties();

			LogInfo("Render properties: %d bool, %d int, %d float.", boolCount, intCount, floatCount);

			if (!IsLogged(LOG_LEVEL_DEBUG))
			{
				return;
			}

			// List each table
			//
			// A name can come back null for an ID the store skipped, which is logged rather
			// than dereferenced, so a gap shows up in the list instead of crashing the game.
			for (int32_t id = 0; id < boolCount; ++id)
			{
				char const* const name = properties.NameFromBoolPropertyID(id);
				LogDebug("bool  %3d %-32s %s", id, (name != nullptr) ? name : "(unnamed)", properties.BoolValue(id) ? "true" : "false");
			}

			for (int32_t id = 0; id < intCount; ++id)
			{
				char const* const name = properties.NameFromIntPropertyID(id);
				LogDebug("int   %3d %-32s %d", id, (name != nullptr) ? name : "(unnamed)", properties.IntValue(id));
			}

			// printf takes floats as doubles, so the value is widened on the way in
			for (int32_t id = 0; id < floatCount; ++id)
			{
				char const* const name = properties.NameFromFloatPropertyID(id);
				LogDebug("float %3d %-32s %g", id, (name != nullptr) ? name : "(unnamed)", double{ properties.FloatValue(id) });
			}
		}
	}

	//// Public API

	void LogGraphicsState(cISC4App& application)
	{
		SC4Preferences* const preferences = application.GetPreferences();
		if (preferences != nullptr)
		{
			LogVideoPreferences(preferences->videoPreferences);
		}
		else
		{
			LogWarn("The game has no preferences loaded, so the video preferences are not logged.");
		}

		cISC4RenderProperties* const properties = application.GetRenderProperties();
		if (properties == nullptr)
		{
			LogWarn("The game has no render properties, so they are not logged.");
			return;
		}

		LogRenderProperties(*properties);
	}
}
