#include "impl/TanhApproximation.hpp"

#include <gtest/gtest.h>

#include <cmath>
#include <cstdint>
#include <limits>

namespace
{
	// The tests sweep the inputs from 0 to 20, far past the input limit.
	constexpr std::uint32_t sweep_steps = 200000;
	constexpr float sweep_step = 1e-4f;

	float sweepInput(std::uint32_t step) { return static_cast<float>(step) * sweep_step; }
}

TEST(TanhApproximationTests, Sweep_BothSigns_StaysWithinTheErrorBound)
{
	// ACT
	float largest_error = 0.0f;
	for (std::uint32_t step = 0; step <= sweep_steps; ++step)
	{
		const float x = sweepInput(step);
		largest_error = std::fmax(largest_error, std::fabs(glirps::impl::approximateTanh(x) - std::tanh(x)));
		largest_error = std::fmax(largest_error, std::fabs(glirps::impl::approximateTanh(-x) - std::tanh(-x)));
	}

	// ASSERT
	EXPECT_LE(largest_error, 1e-4f);
}

TEST(TanhApproximationTests, Sweep_BothSigns_IsOddAndNeverExceedsOne)
{
	// ACT
	std::uint32_t asymmetric_count = 0;
	std::uint32_t too_large_count = 0;
	for (std::uint32_t step = 0; step <= sweep_steps; ++step)
	{
		const float x = sweepInput(step);
		const float y = glirps::impl::approximateTanh(x);
		if (glirps::impl::approximateTanh(-x) != -y)
			++asymmetric_count;
		if (y > 1.0f)
			++too_large_count;
	}

	// ASSERT
	EXPECT_EQ(asymmetric_count, 0u);
	EXPECT_EQ(too_large_count, 0u);
}

TEST(TanhApproximationTests, HugeInput_StaysJustBelowOne)
{
	for (const float x : {1e6f, std::numeric_limits<float>::max(), std::numeric_limits<float>::infinity()})
	{
		EXPECT_NEAR(glirps::impl::approximateTanh(x), 1.0f, 1e-4f) << "input " << x;
		EXPECT_NEAR(glirps::impl::approximateTanh(-x), -1.0f, 1e-4f) << "input " << -x;
	}
}

// A quiet signal passes the saturation unchanged but for the drive.
TEST(TanhApproximationTests, SmallInput_ReturnsTheInput)
{
	for (const float x : {0.0f, 1e-20f, 1e-6f, -1e-6f})
		EXPECT_FLOAT_EQ(glirps::impl::approximateTanh(x), x);
}
