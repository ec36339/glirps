#pragma once

#include <algorithm>

namespace glirps::impl
{
	// The magnitude from which `approximateTanh` is constant. Its fraction
	// reaches 1 just above this and would then grow past it.
	inline constexpr float tanh_input_limit = 4.97f;

	// Approximates the hyperbolic tangent to within 1e-4, for the render path.
	// It is several times as fast as `std::tanh`, and it needs only basic
	// arithmetic, so its result does not depend on the math library. The
	// result is odd in `x` and never exceeds 1 in magnitude.
	//
	// This is the continued fraction of tanh, x / (1 + x^2 / (3 + x^2 / (5 +
	// ...))), cut off after its seventh term and written as one fraction.
	[[nodiscard]] constexpr float approximateTanh(float x) noexcept
	{
		const float limited = std::clamp(x, -tanh_input_limit, tanh_input_limit);
		const float squared = limited * limited;
		// NOLINTBEGIN(cppcoreguidelines-avoid-magic-numbers): the coefficients of the fraction.
		const float numerator = limited * (135135.0f + squared * (17325.0f + squared * (378.0f + squared)));
		const float denominator = 135135.0f + squared * (62370.0f + squared * (3150.0f + squared * 28.0f));
		// NOLINTEND(cppcoreguidelines-avoid-magic-numbers)
		return numerator / denominator;
	}
}
