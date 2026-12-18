#pragma once

#include <cmath>

namespace glirps::impl
{
	// Values smaller than this in magnitude become zero where a recursive state
	// decays, so it never turns subnormal: WebAssembly has no flush-to-zero
	// mode, and subnormal arithmetic is slow.
	inline constexpr float flush_threshold = 1e-20f;

	// Returns `value`, or zero when its magnitude is below `flush_threshold`.
	[[nodiscard]] inline float flushToZero(float value) noexcept
	{
		return std::fabs(value) < flush_threshold ? 0.0f : value;
	}
}
