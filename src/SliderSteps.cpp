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
#include <cIGZWinMgr.h>
#include <cIGZWinSlider.h>
#include <cRZAutoRefCount.h>

#include <windows.h>

#include <chrono>
#include <math.h>
#include <stdint.h>
#include <vector>

namespace optionsapi
{
	//// Types

	namespace
	{
		using Clock = std::chrono::steady_clock;

		// The slider's function that moves its thumb (0x9C31E7): a __thiscall member taking
		// the position from 0 to 1, returning whether the thumb moved, and taking its one
		// argument off the stack (ret 4). A __fastcall function with an unused second
		// register receives the object and the argument in the same places and cleans up
		// the same way, which a plain function cannot be declared __thiscall to do.
		//
		// The object starts with its cIGZWin: the slider's virtual table (0xAE04D8) is laid
		// out as cIGZWin's, GetID at 0xFC among the rest, so it is taken as one directly.
		using SetThumbPositionFunction = bool (__fastcall*)(cIGZWin* slider, void* edx, float position);

		/**
		 * A slider added to jump from step to step, and its thumb's way to the next step
		 * while it slides there.
		 *
		 * The slider is held by a plain pointer, its reference taken and released by hand,
		 * rather than by a cRZAutoRefCount, whose move assignment overwrites a reference
		 * without releasing it. The entry stays a plain struct that the list can copy.
		 */
		struct SteppedSlider
		{
			uint32_t id;

			/** The slider while its thumb slides, held with a reference, or null. */
			cIGZWin* slidingSlider;

			float startPosition;
			float targetPosition;
			Clock::time_point startTime;
		};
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

		// How long the thumb takes to slide to its step. Short enough to read as a jump, so
		// the slider does not look as if it stopped anywhere between, and long enough to
		// show which way it went.
		constexpr float SLIDE_MILLISECONDS = 80.0f;

		// How often the thumb moves while it slides. Windows times a thread's timers in its
		// own ticks, about 16 ms unless something asks for finer, so this is the shortest
		// it takes rather than what it gets.
		constexpr UINT SLIDE_INTERVAL_MILLISECONDS = USER_TIMER_MINIMUM;
	}

	//// State

	namespace
	{
		// The game calls the replaced slot with no way to pass the plugin anything, so the
		// sliders to step are kept here, once per process like the patch

		std::vector<SteppedSlider> steppedSliders;

		// The thread timer that moves sliding thumbs, or 0 while none slides
		UINT_PTR slideTimer = 0;

		GamePatch setThumbPositionPatch;
		bool isInstalled = false;
	}

	//// Private Functions

	namespace
	{
		void CALLBACK OnSlideTimer(HWND window, UINT message, UINT_PTR timer, DWORD time);

		/** The game's function that moves the thumb, at its address in this process. */
		SetThumbPositionFunction GameSetThumbPosition(void)
		{
			// A function's address fits a pointer in this 32-bit process, so it converts to the
			// function type exactly
			return reinterpret_cast<SetThumbPositionFunction>(ResolveGameAddress(GAME_SET_THUMB_POSITION));
		}

		/** The added slider with this ID, or null. */
		SteppedSlider* FindSteppedSlider(uint32_t sliderId)
		{
			for (SteppedSlider& steppedSlider : steppedSliders)
			{
				if (steppedSlider.id == sliderId)
				{
					return &steppedSlider;
				}
			}

			return nullptr;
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

		/** Where a sliding thumb is drawn at a time, easing out as it nears its step. */
		float SlidingPosition(SteppedSlider const& steppedSlider, Clock::time_point now)
		{
			float const progress = std::chrono::duration<float, std::milli>(now - steppedSlider.startTime).count() / SLIDE_MILLISECONDS;
			if (progress >= 1.0f)
			{
				return steppedSlider.targetPosition;
			}

			float const remaining = 1.0f - progress;
			float const eased = 1.0f - remaining * remaining * remaining;
			return steppedSlider.startPosition + (steppedSlider.targetPosition - steppedSlider.startPosition) * eased;
		}

		/** Lets go of a sliding thumb's slider, wherever its thumb is. */
		void StopSliding(SteppedSlider& steppedSlider)
		{
			if (steppedSlider.slidingSlider == nullptr)
			{
				return;
			}

			steppedSlider.slidingSlider->Release();
			steppedSlider.slidingSlider = nullptr;
		}

		/** Starts a slider's thumb sliding from one position to another. */
		void StartSliding(SteppedSlider& steppedSlider, cIGZWin* slider, float startPosition, float targetPosition, Clock::time_point now)
		{
			// The reference keeps the slider whole until the last move, even when its window
			// is closed on the way; the timer checks for that before moving it again
			if (steppedSlider.slidingSlider != slider)
			{
				StopSliding(steppedSlider);
				slider->AddRef();
				steppedSlider.slidingSlider = slider;
			}

			steppedSlider.startPosition = startPosition;
			steppedSlider.targetPosition = targetPosition;
			steppedSlider.startTime = now;

			// The modal loop the plugin's windows run in (0x9DA84F) dispatches every message
			// on the thread, so a thread timer's callback runs there as it does in the game's
			// own loop. Without one the thumb just jumps.
			if (slideTimer == 0)
			{
				slideTimer = SetTimer(nullptr, 0, SLIDE_INTERVAL_MILLISECONDS, &OnSlideTimer);
			}

			if (slideTimer == 0)
			{
				GameSetThumbPosition()(slider, nullptr, targetPosition);
				StopSliding(steppedSlider);
			}
		}

		/** Moves a slider's thumb, sliding it to the nearest step for a stepped slider. */
		bool __fastcall OnSetThumbPosition(cIGZWin* slider, void* edx, float position)
		{
			SteppedSlider* const steppedSlider = FindSteppedSlider(slider->GetID());
			if (steppedSlider == nullptr)
			{
				return GameSetThumbPosition()(slider, edx, position);
			}

			// The range is the slider's own, which the window sets from the option's steps
			cRZAutoRefCount<cIGZWinSlider> sliderControl;
			if (!slider->QueryInterface(GZIID_cIGZWinSlider, sliderControl.AsPPVoid()))
			{
				return GameSetThumbPosition()(slider, edx, position);
			}

			int32_t const minimumValue = sliderControl->GetMinimumValue();
			int32_t const valueCount = sliderControl->GetMaximumValue() - minimumValue;
			if (valueCount <= 0)
			{
				return GameSetThumbPosition()(slider, edx, position);
			}

			// A drag within the step the thumb already slides to changes nothing. The callers
			// ignore what this returns (0x9C2E86, 0x9C2EC9, 0x9C2F35).
			float const targetPosition = NearestStepPosition(position, valueCount);
			bool const isSliding = steppedSlider->slidingSlider == slider;
			if (isSliding && steppedSlider->targetPosition == targetPosition)
			{
				return false;
			}

			// From where the thumb is drawn: part of the way while it slides, else on the step
			// the slider reports, where SetValue and the last slide both left it
			Clock::time_point const now = Clock::now();
			float const startPosition = isSliding ? SlidingPosition(*steppedSlider, now) : NearestStepPosition(static_cast<float>(sliderControl->GetValue() - minimumValue) / static_cast<float>(valueCount), valueCount);
			if (startPosition == targetPosition)
			{
				StopSliding(*steppedSlider);
				return GameSetThumbPosition()(slider, edx, targetPosition);
			}

			StartSliding(*steppedSlider, slider, startPosition, targetPosition, now);
			return false;
		}

		/** Moves every sliding thumb along, and stops the timer once none slides. */
		void CALLBACK OnSlideTimer(HWND /* window */, UINT /* message */, UINT_PTR /* timer */, DWORD /* time */)
		{
			Clock::time_point const now = Clock::now();
			bool isAnySliding = false;

			for (SteppedSlider& steppedSlider : steppedSliders)
			{
				cIGZWin* const slider = steppedSlider.slidingSlider;
				if (slider == nullptr)
				{
					continue;
				}

				// A slider whose window was closed on the way is left where it is
				cIGZWinMgr* const manager = slider->GetWindowManager();
				if (manager == nullptr || !manager->IsWindowValid(slider))
				{
					StopSliding(steppedSlider);
					continue;
				}

				// Through the game's own function, which redraws the thumb and tells the window
				// the value it now reports, the last move with the step's own
				float const position = SlidingPosition(steppedSlider, now);
				GameSetThumbPosition()(slider, nullptr, position);

				if (position == steppedSlider.targetPosition)
				{
					StopSliding(steppedSlider);
					continue;
				}

				isAnySliding = true;
			}

			if (!isAnySliding)
			{
				KillTimer(nullptr, slideTimer);
				slideTimer = 0;
			}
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
		if (FindSteppedSlider(sliderId) != nullptr)
		{
			return;
		}

		steppedSliders.push_back({ sliderId, nullptr, 0.0f, 0.0f, Clock::time_point() });
	}
}
