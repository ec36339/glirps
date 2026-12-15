#pragma once

#include "glirps/constants.hpp"
#include "glirps/queries.hpp"

#include <algorithm>
#include <cstdint>

namespace glirps::impl
{
	// The highest tick multiplier at which no two effective ticks fall in the
	// same sub-block at `sample_rate_hz`, from 1 to `max_tick_multiplier`.
	[[nodiscard]] constexpr std::uint32_t maxCollisionFreeTickMultiplier(std::uint32_t sample_rate_hz) noexcept
	{
		constexpr std::uint32_t frames_per_unit = control_grid_base_rate_hz * sub_block_frame_count;
		return std::clamp(sample_rate_hz / frames_per_unit, std::uint32_t{1}, max_tick_multiplier);
	}

	// Answers `key` for a synth whose applied sample rate is `sample_rate_hz`,
	// 0 while none has been applied.
	[[nodiscard]] constexpr QueryF64Result queryF64(std::uint32_t sample_rate_hz, SynthQuery key) noexcept
	{
		switch (key)
		{
		case SynthQuery::max_collision_free_tick_multiplier:
			if (sample_rate_hz == 0)
				return QueryF64Result{.error = QueryError::not_configured};
			return QueryF64Result{.value = static_cast<double>(maxCollisionFreeTickMultiplier(sample_rate_hz)),
				.ok = true};
		default:
			return QueryF64Result{.error = QueryError::unknown_key};
		}
	}
}
