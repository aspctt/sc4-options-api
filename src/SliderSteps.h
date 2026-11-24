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

#include <stdint.h>

/**
 * Sliders whose thumb jumps from step to step instead of gliding between them.
 *
 * The game's slider (GZWinSlider) keeps its thumb as a position along the track, from 0 to
 * 1, which a click or a drag sets straight from the pointer (0x9C31E7). Only GetValue rounds
 * it to the nearest whole value (0x9C312D), so with a few values the thumb stops anywhere
 * between them. The window procedure cannot put it back with SetValue: that does nothing
 * while the slider is still telling its window it moved, nor when the value is the one the
 * slider already has (0x9C3153).
 *
 * So the slider's own function is replaced in its virtual table, and the thumbs of the
 * sliders added here go to the position of their nearest value instead, sliding there in a
 * fraction of a second so that the jump reads as a move without suggesting stops between.
 * The value a slider ends up reporting is the same either way. Every other slider in the
 * game, the stock ones and other plugins', is left as it was.
 */
namespace optionsapi
{
	//// Public API

	/**
	 * Puts the patch in place. Calling it again once it has worked does nothing.
	 *
	 * Returns false, leaving every slider gliding as the game has it, on another build of
	 * the game or when something else changed the same function first.
	 */
	bool InstallSteppedSliders(void);

	/**
	 * Makes the slider with this window ID jump from step to step, once the patch is in
	 * place. Adding one twice does nothing.
	 */
	void AddSteppedSlider(uint32_t sliderId);
}
