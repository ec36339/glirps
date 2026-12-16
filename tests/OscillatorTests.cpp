#include "impl/LfsrNoise.hpp"
#include "impl/Oscillator.hpp"

#include <gtest/gtest.h>

#include <array>
#include <cstdint>
#include <limits>
#include <ranges>
#include <vector>

namespace
{
	// Counts the rises of accumulator bit 19 one by one: those past
	// `previous`, up to and including `next`, both unwrapped phases.
	std::uint32_t countRisesOneByOne(std::uint64_t previous, std::uint64_t next)
	{
		std::uint32_t rises = 0;
		for (std::uint64_t rise = glirps::impl::noise_clock_bit_mask; rise <= next;
			rise += glirps::impl::noise_clock_period)
		{
			if (rise > previous)
				++rises;
		}
		return rises;
	}

	// Whether two oscillators at `sample_rate_hz * oversampling_factor`, set to
	// the two frequencies, move alike.
	bool movesAlike(std::uint32_t sample_rate_hz,
		std::uint32_t oversampling_factor,
		float first_frequency_hz,
		float second_frequency_hz)
	{
		glirps::impl::Oscillator first(sample_rate_hz, oversampling_factor);
		glirps::impl::Oscillator second(sample_rate_hz, oversampling_factor);
		first.setFrequency(first_frequency_hz);
		second.setFrequency(second_frequency_hz);
		for (std::uint32_t step = 0; step < 100; ++step)
		{
			if (first.advance() != second.advance() || first.sawtooth() != second.sawtooth()
				|| first.didOverflow() != second.didOverflow())
				return false;
		}
		return true;
	}
}

// Steps below, at, and above the distances at which a step can skip a rise or
// cross several.
TEST(GlirpsOscillatorTests, Advance_AnyStepSize_ReportsEveryRisingEdge)
{
	// At this generation rate, a frequency of `increment / 256` hertz is
	// exactly `increment` phase units per step.
	constexpr std::uint32_t sample_rate_hz = 65536;
	constexpr float increments_per_hertz = 256.0f;
	constexpr std::uint32_t rise = glirps::impl::noise_clock_bit_mask;
	constexpr std::uint32_t period = glirps::impl::noise_clock_period;
	constexpr std::array<std::uint32_t, 10> increments{1u,
		rise - 1,
		rise,
		rise + 1,
		period - 1,
		period,
		period + 1,
		(3 * period) + 12345,
		(8 * period) - 1,
		8 * period};

	for (const std::uint32_t increment : increments)
	{
		SCOPED_TRACE(testing::Message() << "increment " << increment);
		// ARRANGE
		glirps::impl::Oscillator oscillator(sample_rate_hz, 1);
		oscillator.setFrequency(static_cast<float>(increment) / increments_per_hertz);

		// ACT and ASSERT
		std::uint64_t phase = 0;
		for (std::uint32_t step = 0; step < 4096; ++step)
		{
			const std::uint64_t next = phase + increment;
			ASSERT_EQ(oscillator.advance(), countRisesOneByOne(phase, next)) << "step " << step;
			phase = next;
		}
	}
}

// 16 rises per oscillator cycle, whatever the oversampling factor.
TEST(GlirpsOscillatorTests, Advance_HighPitchAtAnyOversampling_ClocksSixteenTimesPerCycle)
{
	constexpr std::uint32_t sample_rate_hz = 48000;
	constexpr std::array<float, 5> frequencies_hz{440.0f, 1760.0f, 3136.0f, 4186.0f, 7902.0f};
	constexpr std::array<std::uint32_t, 5> oversampling_factors{1, 2, 4, 8, 16};

	for (const float frequency_hz : frequencies_hz)
	{
		for (const std::uint32_t factor : oversampling_factors)
		{
			SCOPED_TRACE(testing::Message() << frequency_hz << " Hz at " << factor << "x");
			// ARRANGE
			glirps::impl::Oscillator oscillator(sample_rate_hz, factor);
			oscillator.setFrequency(frequency_hz);

			// ACT: one second.
			std::uint32_t edges = 0;
			for (std::uint32_t step = 0; step < sample_rate_hz * factor; ++step)
				edges += oscillator.advance();

			// ASSERT: rounding the increment to whole phase units moves the
			// total by less than one.
			EXPECT_NEAR(static_cast<float>(edges), 16.0f * frequency_hz, 2.0f);
		}
	}
}

TEST(GlirpsOscillatorTests, SetFrequency_AboveLimit_MovesAsAtLimit)
{
	struct Case
	{
		std::uint32_t sample_rate_hz;
		std::uint32_t oversampling_factor;
		float limit_hz;
	};
	// Half the sample rate; 8000 Hz where that is lower; the generation rate
	// where that is lower still.
	constexpr std::array<Case, 7> cases{{{.sample_rate_hz = 48000, .oversampling_factor = 1, .limit_hz = 24000.0f},
		{.sample_rate_hz = 44100, .oversampling_factor = 16, .limit_hz = 22050.0f},
		{.sample_rate_hz = 16000, .oversampling_factor = 16, .limit_hz = 8000.0f},
		{.sample_rate_hz = 8000, .oversampling_factor = 16, .limit_hz = 8000.0f},
		{.sample_rate_hz = 8000, .oversampling_factor = 1, .limit_hz = 8000.0f},
		{.sample_rate_hz = 4000, .oversampling_factor = 1, .limit_hz = 4000.0f},
		{.sample_rate_hz = 1, .oversampling_factor = 1, .limit_hz = 1.0f}}};

	for (const Case& test_case : cases)
	{
		SCOPED_TRACE(
			testing::Message() << test_case.sample_rate_hz << " Hz at " << test_case.oversampling_factor << "x");
		const std::array<float, 4> above{test_case.limit_hz * 1.01f,
			test_case.limit_hz * 3.0f,
			std::numeric_limits<float>::max(),
			std::numeric_limits<float>::infinity()};
		for (const float frequency_hz : above)
			EXPECT_TRUE(
				movesAlike(test_case.sample_rate_hz, test_case.oversampling_factor, frequency_hz, test_case.limit_hz))
				<< frequency_hz;
		EXPECT_FALSE(movesAlike(test_case.sample_rate_hz,
			test_case.oversampling_factor,
			test_case.limit_hz * 0.99f,
			test_case.limit_hz));
	}
}

TEST(GlirpsOscillatorTests, SetFrequency_LimitedToGenerationRate_CrossesSixteenEdgesPerStep)
{
	for (const std::uint32_t sample_rate_hz : {1u, 4000u, 8000u})
	{
		SCOPED_TRACE(testing::Message() << sample_rate_hz << " Hz");
		// ARRANGE
		glirps::impl::Oscillator oscillator(sample_rate_hz, 1);
		oscillator.setFrequency(std::numeric_limits<float>::infinity());

		// ACT and ASSERT
		for (std::uint32_t step = 0; step < 100; ++step)
		{
			ASSERT_EQ(oscillator.advance(), 16u);
			ASSERT_TRUE(oscillator.didOverflow());
		}
	}
}

TEST(GlirpsOscillatorTests, SetFrequency_NanOrNegativeInfinity_HoldsPhase)
{
	for (const float frequency_hz : {std::numeric_limits<float>::quiet_NaN(), -std::numeric_limits<float>::infinity()})
	{
		SCOPED_TRACE(testing::Message() << frequency_hz);
		// ARRANGE
		glirps::impl::Oscillator oscillator(48000, 1);
		oscillator.setFrequency(440.0f);
		static_cast<void>(oscillator.advance());
		const float held = oscillator.sawtooth();

		// ACT
		oscillator.setFrequency(frequency_hz);

		// ASSERT
		EXPECT_EQ(oscillator.advance(), 0u);
		EXPECT_EQ(oscillator.sawtooth(), held);
	}
}

TEST(GlirpsOscillatorTests, ZeroFrequency_HoldsPhaseAndNoise)
{
	// ARRANGE
	constexpr std::uint32_t sample_rate_hz = 48000;
	constexpr std::uint32_t frame_count = 128;
	glirps::impl::Oscillator oscillator(sample_rate_hz);
	oscillator.setFrequency(0.0f);
	glirps::impl::LfsrNoise noise(0x5a5au);

	// ACT
	std::vector<float> noise_samples(frame_count);
	for (float& sample : noise_samples)
	{
		for (std::uint32_t edges = oscillator.advance(); edges > 0; --edges)
			noise.shift();
		sample = noise.sample();
	}

	// ASSERT
	// The phase never advances at zero frequency, so the noise never shifts.
	for (const float sample : std::views::drop(noise_samples, 1))
		EXPECT_EQ(sample, noise_samples.front());

	// The oscillator resumes when the frequency becomes non-zero.
	oscillator.setFrequency(220.0f);
	bool advanced = false;
	for (std::uint32_t i = 0; i < frame_count; ++i)
		advanced = oscillator.advance() > 0 || advanced;
	EXPECT_TRUE(advanced);
}

TEST(GlirpsOscillatorTests, SetPhase_FractionOfCycle_SetsPhase)
{
	// ARRANGE
	glirps::impl::Oscillator oscillator(48000);

	// ACT and ASSERT: the sawtooth is 2 * phase - 1.
	oscillator.setPhase(0.25f);
	EXPECT_FLOAT_EQ(oscillator.sawtooth(), -0.5f);
	oscillator.setPhase(0.75f);
	EXPECT_FLOAT_EQ(oscillator.sawtooth(), 0.5f);
	// A whole cycle wraps to 0, and the range is clamped.
	oscillator.setPhase(1.0f);
	EXPECT_FLOAT_EQ(oscillator.sawtooth(), -1.0f);
	oscillator.setPhase(-0.5f);
	EXPECT_FLOAT_EQ(oscillator.sawtooth(), -1.0f);
	oscillator.setPhase(2.0f);
	EXPECT_FLOAT_EQ(oscillator.sawtooth(), -1.0f);
	oscillator.setPhase(std::numeric_limits<float>::quiet_NaN());
	EXPECT_FLOAT_EQ(oscillator.sawtooth(), -1.0f);
}
