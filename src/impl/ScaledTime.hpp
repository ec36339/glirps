#pragma once

#include <cstdint>

namespace glirps::impl
{
	// A time scaled by the tick multiplier: subticks times `tick_multiplier`. The
	// block with zero-based index `n` sits at exactly `n * subticks_per_base_tick`
	// in this unit, so comparing a block time against a program time needs no
	// division and is exact for every multiplier, including one that is not a
	// power of two. 64 bits, so no instance lives long enough to overflow it.
	using ScaledTime = std::uint64_t;
}
