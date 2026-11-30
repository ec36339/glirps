#include "glirps/constants.hpp"
#include "impl/LfsrNoise.hpp"
#include "impl/Oscillator.hpp"

#include <gtest/gtest.h>

#include <array>
#include <cstdint>
#include <ranges>
#include <utility>
#include <vector>

namespace
{
	constexpr std::uint32_t test_seed_lfsr_noise = 0x5a5au;
	constexpr std::uint32_t lfsr_period = 8388607;

	// The register `seed` starts with, as it is after one shift. The shift is
	// reversible, so two seeds give equal values exactly if their registers
	// start equal.
	std::uint32_t firstShiftOf(std::uint64_t seed) { return glirps::impl::LfsrNoise(seed).shift(); }

	// Renders `sample_count` noise samples at `frequency_hz` by driving one
	// oscillator and one LFSR, counting sample-to-sample value changes in the
	// output buffer. The noise changes value only when the register shifts, so
	// transitions measure the shift rate.
	std::uint32_t countTransitions(std::uint32_t sample_count, float frequency_hz)
	{
		constexpr std::uint32_t sample_rate_hz = 48000;
		// Drive the oscillator at 1x here: the shift-rate relationship under
		// test is factor-independent, and the renderer owns the oversampling.
		glirps::impl::Oscillator oscillator(sample_rate_hz, 1);
		oscillator.setFrequency(frequency_hz);
		glirps::impl::LfsrNoise noise(test_seed_lfsr_noise);

		std::vector<float> buffer(sample_count);
		for (float& sample : buffer)
		{
			for (std::uint32_t edges = oscillator.advance(); edges > 0; --edges)
				noise.shift();
			sample = noise.sample();
		}

		std::uint32_t transitions = 0;
		for (auto&& [previous, current] : std::views::zip(buffer, std::views::drop(buffer, 1)))
		{
			if (current != previous)
				++transitions;
		}
		return transitions;
	}
}

TEST(GlirpsLfsrNoiseTests, Shift_FromSeedUntilRepeat_PeriodIsMaximal)
{
	// ARRANGE
	glirps::impl::LfsrNoise noise(test_seed_lfsr_noise);
	const std::uint32_t start = noise.shift();

	// ACT
	std::uint32_t state = start;
	std::uint32_t steps = 0;
	while (true)
	{
		state = noise.shift();
		++steps;
		ASSERT_NE(state, 0u);
		if (state == start)
			break;
	}

	// ASSERT
	EXPECT_EQ(steps, lfsr_period);
}

TEST(GlirpsLfsrNoiseTests, Shift_ThroughOscillator_TransitionCountMatchesShiftRate)
{
	// ARRANGE & ACT
	constexpr std::uint32_t sample_count = 48000;
	const std::uint32_t at_440 = countTransitions(sample_count, 440.0f);
	const std::uint32_t at_880 = countTransitions(sample_count, 880.0f);

	// ASSERT
	// 16 shifts per oscillator cycle at 440 Hz over one second is 7040 shifts.
	constexpr float expected_440 = 16.0f * 440.0f;
	EXPECT_NEAR(static_cast<float>(at_440), expected_440, expected_440 * 0.01f);
	constexpr float expected_880 = 16.0f * 880.0f;
	EXPECT_NEAR(static_cast<float>(at_880), expected_880, expected_880 * 0.01f);
	// Doubling the frequency doubles the shift rate.
	EXPECT_NEAR(static_cast<float>(at_880),
		2.0f * static_cast<float>(at_440),
		2.0f * static_cast<float>(at_440) * 0.01f);
}

TEST(GlirpsLfsrNoiseTests, Sample_OverFullPeriod_HasZeroMeanAndReachesBothRails)
{
	// ARRANGE
	glirps::impl::LfsrNoise noise(test_seed_lfsr_noise);

	// ACT
	double sum = 0.0;
	float low = glirps::full_scale;
	float high = -glirps::full_scale;
	for (std::uint32_t i = 0; i < lfsr_period; ++i)
	{
		const float sample = noise.sample();
		sum += static_cast<double>(sample);
		low = std::min(low, sample);
		high = std::max(high, sample);
		noise.shift();
	}
	const double mean = sum / static_cast<double>(lfsr_period);

	// ASSERT
	EXPECT_NEAR(mean, 0.0, 0.01 * glirps::full_scale);
	EXPECT_FLOAT_EQ(low, -glirps::full_scale);
	EXPECT_FLOAT_EQ(high, glirps::full_scale);
}

TEST(GlirpsLfsrNoiseTests, Seed_AnySingleBit_ChangesRegister)
{
	constexpr std::uint64_t base_seed = 0x0123456789abcdefULL;
	for (std::uint32_t bit = 0; bit < 64; ++bit)
		EXPECT_NE(firstShiftOf(base_seed), firstShiftOf(base_seed ^ (std::uint64_t{1} << bit))) << "bit " << bit;
}

// Seeds that used to give the same noise.
TEST(GlirpsLfsrNoiseTests, Seed_DifferingAboveTheRegisterWidthOrZeroAndOne_ChangesRegister)
{
	constexpr std::array<std::pair<std::uint64_t, std::uint64_t>, 5> seed_pairs{
		{{0, 1}, {0, 1u << 23}, {5, 5 + (1u << 23)}, {5, 5 + (1ULL << 32)}, {5, 0xffffffffff800005ULL}}};
	for (const auto& [first, second] : seed_pairs)
		EXPECT_NE(firstShiftOf(first), firstShiftOf(second)) << first << " and " << second;
}

// A seed used directly as the register put these pairs one clock apart.
TEST(GlirpsLfsrNoiseTests, Seed_SmallSeeds_DoNotStartOneClockApart)
{
	constexpr std::array<std::pair<std::uint64_t, std::uint64_t>, 3> seed_pairs{{{1, 2}, {2, 4}, {100, 200}}};
	for (const auto& [first, second] : seed_pairs)
	{
		glirps::impl::LfsrNoise one_clock_on(first);
		one_clock_on.shift();
		EXPECT_NE(one_clock_on.shift(), firstShiftOf(second)) << first << " and " << second;
	}
}

// All zero never changes, so the register starts at 1 instead. The first seed
// mixes to all zero and the second to 1.
TEST(GlirpsLfsrNoiseTests, Seed_MixingToZero_StartsAtOne)
{
	constexpr std::uint64_t seed_mixing_to_zero = 0xb07dcc7451276ee8ULL;
	constexpr std::uint64_t seed_mixing_to_one = 0x29830c35385ba4beULL;
	EXPECT_EQ(firstShiftOf(seed_mixing_to_zero), 2u);
	EXPECT_EQ(firstShiftOf(seed_mixing_to_one), 2u);
}
