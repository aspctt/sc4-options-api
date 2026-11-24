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

#include "SliderSteps.h"
#include "GamePatch.h"
#include "Logger.h"
#include "SC4Version.h"

#include <cIGZWin.h>
#include <cIGZWinSlider.h>
#include <cRZAutoRefCount.h>

#include <algorithm>
#include <math.h>
#include <stdint.h>
#include <vector>

namespace optionsapi
{
	//// Types

	namespace
	{
		// The slider's function that moves its thumb (0x9C31E7): a __thiscall member taking
		// the position from 0 to 1, returning whether the thumb moved, and taking its one
		// argument off the stack (ret 4). A __fastcall function with an unused second
		// register receives the object and the argument in the same places and cleans up
		// the same way, which a plain function cannot be declared __thiscall to do.
		//
		// The object starts with its cIGZWin: the slider's virtual table (0xAE04D8) is laid
		// out as cIGZWin's, GetID at 0xFC among the rest, so it is taken as one directly.
		using SetThumbPositionFunction = bool (__fastcall*)(cIGZWin* slider, void* edx, float position);
	}

	//// Constants

	namespace
	{
		// The version the addresses below were found in
		constexpr uint16_t SUPPORTED_GAME_VERSION = 641;

		// The slot of the slider's virtual table that moves the thumb. That table is the one a
		// script's GZWinSlider gets (0x99701E builds it with 0x9C3836); a derived class with a
		// table of its own (0xAE0A80) shares the function and is left alone.
		constexpr uintptr_t SET_THUMB_POSITION_SLOT = 0x00AE04D8 + 0x270;
		constexpr uintptr_t GAME_SET_THUMB_POSITION = 0x009C31E7;
	}

	//// State

	namespace
	{
		// The game calls the replaced slot with no way to pass the plugin anything, so the
		// sliders to step are kept here, once per process like the patch

		std::vector<uint32_t> steppedSliderIds;

		GamePatch setThumbPositionPatch;
		bool isInstalled = false;
	}

	//// Private Functions

	namespace
	{
		/** Whether a slider was added to jump from step to step. */
		bool IsSteppedSlider(cIGZWin* slider)
		{
			return std::find(steppedSliderIds.begin(), steppedSliderIds.end(), slider->GetID()) != steppedSliderIds.end();
		}

		/**
		 * The position of the whole value nearest a position on a slider's track, for a
		 * slider whose last value is valueCount past its first.
		 *
		 * Rounds half up, as GetValue does (0x9C312D adds 0.5 and truncates), so the thumb
		 * lands on the value the slider reports and the window shows, never the one beside
		 * it. A position past an end stays past it, for the game to clamp as it always has.
		 */
		float NearestStepPosition(float position, int32_t valueCount)
		{
			float const steps = static_cast<float>(valueCount);
			return floorf(position * steps + 0.5f) / steps;
		}

		/** Moves a slider's thumb, to the nearest step's position for a stepped slider. */
		bool __fastcall OnSetThumbPosition(cIGZWin* slider, void* edx, float position)
		{
			// The game's function, at its address in this process. A function's address fits
			// a pointer in this 32-bit process, so it converts to the function type exactly.
			auto const gameFunction = reinterpret_cast<SetThumbPositionFunction>(ResolveGameAddress(GAME_SET_THUMB_POSITION));

			if (!IsSteppedSlider(slider))
			{
				return gameFunction(slider, edx, position);
			}

			// The range is the slider's own, which the window sets from the option's steps
			cRZAutoRefCount<cIGZWinSlider> sliderControl;
			if (!slider->QueryInterface(GZIID_cIGZWinSlider, sliderControl.AsPPVoid()))
			{
				return gameFunction(slider, edx, position);
			}

			// The game moves the thumb only when the position differs from the one it has, so
			// a drag within one step neither redraws the thumb nor tells the window again
			int32_t const valueCount = sliderControl->GetMaximumValue() - sliderControl->GetMinimumValue();
			if (valueCount <= 0)
			{
				return gameFunction(slider, edx, position);
			}

			return gameFunction(slider, edx, NearestStepPosition(position, valueCount));
		}
	}

	//// Public API

	bool InstallSteppedSliders(void)
	{
		if (isInstalled)
		{
			return true;
		}

		uint16_t const gameVersion = GetGameVersion();
		if (gameVersion != SUPPORTED_GAME_VERSION)
		{
			LogWarn("Sliders left gliding between steps: the slider is only known in version %u, not %u.", SUPPORTED_GAME_VERSION, gameVersion);
			return false;
		}

		setThumbPositionPatch = GamePatch::Pointer(SET_THUMB_POSITION_SLOT, GAME_SET_THUMB_POSITION, &OnSetThumbPosition);
		if (!setThumbPositionPatch.IsOriginal())
		{
			LogWarn("Sliders left gliding between steps: something else already changed the slider at 0x%08lX.", setThumbPositionPatch.GameAddress());
			return false;
		}

		if (!setThumbPositionPatch.Write())
		{
			LogWarn("Sliders left gliding between steps: the slider could not be changed at 0x%08lX.", setThumbPositionPatch.GameAddress());
			return false;
		}

		isInstalled = true;
		return true;
	}

	void AddSteppedSlider(uint32_t sliderId)
	{
		if (std::find(steppedSliderIds.begin(), steppedSliderIds.end(), sliderId) != steppedSliderIds.end())
		{
			return;
		}

		steppedSliderIds.push_back(sliderId);
	}
}
