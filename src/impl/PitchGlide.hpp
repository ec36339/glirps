#pragma once

#include <cstdint>

namespace glirps::impl
{
	// A live pitch that glides to each new value in equal steps, one per
	// effective tick, as a C64 player's portamento does once per frame.
	struct PitchGlide
	{
		// The pitch the glide is at, in cents.
		float current = 0.0f;
		// The pitch the glide moves to, and the glide time it was set
		// with. A change of either starts the rest of the glide anew from
		// `current`.
		float target = 0.0f;
		float target_seconds = 0.0f;
		// What each remaining step adds.
		float step = 0.0f;
		std::uint32_t remaining_steps = 0;

		// Starts at `value`, with nothing to glide.
		void reset(float value) noexcept { *this = PitchGlide{.current = value, .target = value}; }

		// Moves one effective tick towards `new_target`, reached over
		// `seconds` at `ticks_per_second`, and returns the pitch. A glide
		// of 0 seconds reaches the target in one step, at once. The last
		// step lands on the target exactly.
		float advance(float new_target, float seconds, float ticks_per_second) noexcept;
	};
}
