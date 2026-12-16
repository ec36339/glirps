#include "impl/Envelope.hpp"

#include <gtest/gtest.h>

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <vector>

// The release runs at a fixed rate: its time is the time from full level to
// silence, and a gate off in any phase releases from the current level.
namespace
{
	constexpr std::uint32_t sample_rate_hz = 48000;
	constexpr float attack_seconds = 0.002f;
	constexpr float release_seconds = 0.1f;

	float advanceBy(glirps::impl::Envelope& envelope, std::uint32_t samples)
	{
		float level = 0.0f;
		for (std::uint32_t i = 0; i < samples; ++i)
			level = envelope.advance();
		return level;
	}

	// Samples until the level first reaches silence, or `limit`.
	std::uint32_t samplesToSilence(glirps::impl::Envelope& envelope, std::uint32_t limit)
	{
		std::uint32_t samples = 0;
		while (samples < limit && envelope.advance() > 0.0f)
			++samples;
		return samples + 1;
	}

	// Samples a release from `level` takes to fall below 0.001.
	double expectedReleaseSamples(double level)
	{
		return static_cast<double>(release_seconds) * sample_rate_hz * std::log(level / 0.001) / std::log(1000.0);
	}
}

// A voice with a sustain of 0 whose gate closes during its decay releases from
// the level it has then, over the time its release takes from that level.
TEST(EnvelopeReleaseTests, GateOffDuringDecay_ZeroSustain_ReleasesFromCurrentLevel)
{
	// ARRANGE
	glirps::impl::Envelope envelope(sample_rate_hz);
	envelope.setRatesInSeconds(attack_seconds, 1.0f, release_seconds, 0.0f);
	envelope.setGate(true);
	const float level = advanceBy(envelope, 12000);

	// ACT
	envelope.setGate(false);
	const float first = envelope.advance();
	const std::uint32_t samples = samplesToSilence(envelope, sample_rate_hz) + 1;

	// ASSERT
	EXPECT_GT(level, 0.1f);
	EXPECT_GT(first, level * 0.99f);
	EXPECT_NEAR(samples, expectedReleaseSamples(level), 2.0);
	EXPECT_TRUE(envelope.isComplete());
}

// The release falls at the same rate whatever the sustain level.
TEST(EnvelopeReleaseTests, Release_AnySustainLevel_SameSlope)
{
	// ARRANGE
	const auto ratio = [](float sustain_level)
	{
		glirps::impl::Envelope envelope(sample_rate_hz);
		envelope.setRatesInSeconds(attack_seconds, 0.01f, release_seconds, sustain_level);
		envelope.setGate(true);
		const float sustained = advanceBy(envelope, 4800);
		envelope.setGate(false);
		return static_cast<double>(advanceBy(envelope, 480)) / sustained;
	};

	// ACT
	const double half = ratio(0.5f);
	const double full = ratio(1.0f);
	const double low = ratio(0.01f);

	// ASSERT: 480 samples are a tenth of the release time, -6 dB.
	EXPECT_NEAR(half, std::pow(0.001, 0.1), 1.0e-5);
	EXPECT_NEAR(full, half, 1.0e-5);
	EXPECT_NEAR(low, half, 1.0e-4);
}

// A gate closed during the attack releases from the attack's level.
TEST(EnvelopeReleaseTests, GateOffDuringAttack_ReleasesFromCurrentLevel)
{
	// ARRANGE
	glirps::impl::Envelope envelope(sample_rate_hz);
	envelope.setRatesInSeconds(0.1f, 0.1f, release_seconds, 0.5f);
	envelope.setGate(true);
	const float level = advanceBy(envelope, 2000);

	// ACT
	envelope.setGate(false);
	const float first = envelope.advance();
	const std::uint32_t samples = samplesToSilence(envelope, sample_rate_hz) + 1;

	// ASSERT
	EXPECT_NEAR(level, 0.4125f, 0.001f);
	EXPECT_LT(first, level);
	EXPECT_NEAR(samples, expectedReleaseSamples(level), 2.0);
}

// A sustain level just above silence no longer stretches the release: it
// ends in the time a release from that level takes, a fraction of the
// release time.
TEST(EnvelopeReleaseTests, Release_SustainJustAboveSilence_EndsSoon)
{
	// ARRANGE
	glirps::impl::Envelope envelope(sample_rate_hz);
	envelope.setRatesInSeconds(attack_seconds, 0.01f, release_seconds, 0.0015f);
	envelope.setGate(true);
	advanceBy(envelope, 4800);

	// ACT
	envelope.setGate(false);
	const std::uint32_t samples = samplesToSilence(envelope, sample_rate_hz * 10);

	// ASSERT
	EXPECT_NEAR(samples, expectedReleaseSamples(0.0015), 2.0);
}

// With a sustain level of 1, `release_from_sustain_level` changes nothing:
// both measure the release from full level.
TEST(EnvelopeReleaseTests, FullSustain_ReleaseFromSustainLevel_SameSamples)
{
	// ARRANGE
	const auto render = [](bool from_sustain_level)
	{
		glirps::impl::Envelope envelope(sample_rate_hz);
		envelope.setBehavior({.release_from_sustain_level = from_sustain_level});
		envelope.setRatesInSeconds(attack_seconds, 0.05f, release_seconds, 1.0f);
		constexpr std::uint32_t samples_per_phase = 9600;
		std::vector<float> levels;
		levels.reserve(static_cast<std::size_t>(samples_per_phase) * 2);
		envelope.setGate(true);
		for (std::uint32_t i = 0; i < samples_per_phase; ++i)
			levels.push_back(envelope.advance());
		envelope.setGate(false);
		for (std::uint32_t i = 0; i < samples_per_phase; ++i)
			levels.push_back(envelope.advance());
		return levels;
	};

	// ACT
	const std::vector<float> fixed_rate = render(false);
	const std::vector<float> from_sustain = render(true);

	// ASSERT
	EXPECT_EQ(fixed_rate, from_sustain);
}
