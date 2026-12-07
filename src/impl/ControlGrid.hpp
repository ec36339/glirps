#pragma once

#include "glirps/constants.hpp"

#include <cstdint>

namespace glirps::impl
{
	// Places effective ticks on the sample timeline at the rate `configure`
	// fixed: a base grid at `control_grid_base_rate_hz`, with each sound
	// definition ticking at an integer multiple of it. `tick_index` counts
	// effective ticks, at `control_grid_base_rate_hz * tick_multiplier`, not
	// base ticks, from the instance's own first tick.
	//
	// The grid of each instance starts at that instance's first tick, so
	// instances stay phase-aligned only if the consumer starts every one of
	// them on one global base grid. Aligning them is the consumer's job; the
	// onset delay serves it, by letting an instance start on a later base tick.
	//
	// Positions are computed from the tick index with the division last, so
	// rounding error stays below one sample and never accumulates. A tick need
	// not be a whole number of sub-blocks.
	struct ControlGrid
	{
		// Output sample rate the grid places ticks against, as fixed by
		// `Synth::configure`. Zero is not a usable grid.
		std::uint32_t sample_rate_hz = 0;

		// Sample position of `tick_index`, counting from tick 0 at sample 0.
		// The index is a 64-bit value, and the caller computes it as a 64-bit
		// product rather than a truncated 32-bit one.
		[[nodiscard]] std::uint64_t sampleForTick(std::uint64_t tick_index,
			std::uint32_t tick_multiplier) const noexcept
		{
			const std::uint64_t numerator = static_cast<std::uint64_t>(tick_index) * sample_rate_hz;
			const std::uint64_t denominator = static_cast<std::uint64_t>(control_grid_base_rate_hz) * tick_multiplier;
			return numerator / denominator;
		}

		// Samples spanned by the tick at `tick_index`, as the distance to the
		// next tick. Derived from two absolute positions rather than from a
		// rounded rate, so consecutive spans differ by at most one sample and
		// their running total stays exact.
		[[nodiscard]] std::uint64_t framesBetweenTicks(std::uint64_t tick_index,
			std::uint32_t tick_multiplier) const noexcept
		{
			return sampleForTick(tick_index + 1, tick_multiplier) - sampleForTick(tick_index, tick_multiplier);
		}

		// Index of the `sub_block_frame_count` boundary containing this tick's
		// position, which is where a renderer applies it, since rendering runs in
		// fixed sub-blocks.
		// Monotonic but not strictly so: an effective tick shorter than one
		// sub-block puts two ticks in the same sub-block, and the later one's
		// values win there. A renderer may apply only that later block: a live
		// envelope change is on every block of its base tick, so skipping the
		// earlier block does not lose it. It may also apply every block due in
		// the sub-block, in order.
		[[nodiscard]] std::uint64_t subBlockForTick(std::uint64_t tick_index,
			std::uint32_t tick_multiplier) const noexcept
		{
			return sampleForTick(tick_index, tick_multiplier) / sub_block_frame_count;
		}
	};
}
