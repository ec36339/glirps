#include "impl/Envelope.hpp"

#include <gtest/gtest.h>

#include <cstdint>

// Changing an envelope's rates and sustain level while it runs, and the
// sustain no-rise behavior of the reference chip.
namespace
{
	constexpr std::uint32_t test_sample_rate_hz_envelope = 48000;
	constexpr float no_attack_seconds = 0.002f;
	constexpr float decay_seconds = 0.1f;
	constexpr float release_seconds = 0.1f;
	constexpr std::uint32_t decay_samples = 4800;

	// An envelope with a fast attack, a 100 ms decay to `sustain`, and the
	// sustain no-rise behavior as given, gated on and advanced `samples`.
	glirps::impl::Envelope makeRunning(float sustain, bool no_rise, std::uint32_t samples)
	{
		glirps::impl::Envelope envelope(test_sample_rate_hz_envelope);
		envelope.setSustainNoRise(no_rise);
		envelope.setRatesInSeconds(no_attack_seconds, decay_seconds, release_seconds, sustain);
		envelope.setGate(true);
		for (std::uint32_t i = 0; i < samples; ++i)
			envelope.advance();
		return envelope;
	}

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
		return samples;
	}
}

// By default, a sustain raised above a decaying level lifts the level to it.
TEST(EnvelopeLiveChangeTests, SustainRaisedDuringDecay_Default_RisesToNewSustain)
{
	// ARRANGE
	glirps::impl::Envelope envelope = makeRunning(0.2f, false, 600);
	const float before = envelope.advance();

	// ACT
	envelope.setRatesInSeconds(no_attack_seconds, decay_seconds, release_seconds, 0.9f);
	const float after = advanceBy(envelope, decay_samples * 3);

	// ASSERT
	EXPECT_LT(before, 0.9f);
	EXPECT_NEAR(after, 0.9f, 1.0e-3f);
}

// By default, a sustain raised while the envelope sustains takes the new
// level from the next sample.
TEST(EnvelopeLiveChangeTests, SustainRaisedDuringSustain_Default_TakesNewLevel)
{
	// ARRANGE
	glirps::impl::Envelope envelope = makeRunning(0.3f, false, decay_samples * 4);

	// ACT
	envelope.setRatesInSeconds(no_attack_seconds, decay_seconds, release_seconds, 0.8f);
	const float level = envelope.advance();

	// ASSERT
	EXPECT_FLOAT_EQ(level, 0.8f);
}

// With no-rise, a sustain raised above a decaying level never lifts it: the
// level falls to silence and stays there.
TEST(EnvelopeLiveChangeTests, SustainRaisedDuringDecay_NoRise_FallsToSilenceAndStays)
{
	// ARRANGE
	glirps::impl::Envelope envelope = makeRunning(0.2f, true, 600);

	// ACT
	envelope.setRatesInSeconds(no_attack_seconds, decay_seconds, release_seconds, 0.9f);
	const float soon = advanceBy(envelope, 480);
	const float later = advanceBy(envelope, decay_samples * 3);
	const float much_later = advanceBy(envelope, decay_samples * 10);

	// ASSERT
	EXPECT_LT(soon, 0.9f);
	EXPECT_FLOAT_EQ(later, 0.0f);
	EXPECT_FLOAT_EQ(much_later, 0.0f);
}

// With no-rise, a sustain raised while the envelope sustains drops the level
// to silence in about the decay time, and it stays there.
TEST(EnvelopeLiveChangeTests, SustainRaisedDuringSustain_NoRise_FallsAtDecayRate)
{
	// ARRANGE
	glirps::impl::Envelope envelope = makeRunning(0.5f, true, decay_samples * 4);

	// ACT
	envelope.setRatesInSeconds(no_attack_seconds, decay_seconds, release_seconds, 0.8f);
	const std::uint32_t samples = samplesToSilence(envelope, decay_samples * 3);
	const float after = advanceBy(envelope, decay_samples * 3);

	// ASSERT: from half the level to -60 dB takes a bit less than the decay time.
	EXPECT_GT(samples, decay_samples * 8 / 10);
	EXPECT_LE(samples, decay_samples);
	EXPECT_FLOAT_EQ(after, 0.0f);
}

// A sustain raised in the attack is not a fall: the attack reaches its peak
// and the decay ends at the new sustain.
TEST(EnvelopeLiveChangeTests, SustainRaisedDuringAttack_NoRise_DecaysToNewSustain)
{
	// ARRANGE
	glirps::impl::Envelope envelope(test_sample_rate_hz_envelope);
	envelope.setSustainNoRise(true);
	envelope.setRatesInSeconds(0.1f, decay_seconds, release_seconds, 0.2f);
	envelope.setGate(true);
	advanceBy(envelope, 1000);

	// ACT
	envelope.setRatesInSeconds(0.1f, decay_seconds, release_seconds, 0.9f);
	const float level = advanceBy(envelope, decay_samples * 8);

	// ASSERT
	EXPECT_NEAR(level, 0.9f, 1.0e-3f);
}

// A sustain lowered to the level, or below it, ends a fall: the level then
// meets it and holds there.
TEST(EnvelopeLiveChangeTests, SustainLoweredDuringFall_NoRise_EndsFallAndHoldsNewSustain)
{
	// ARRANGE
	glirps::impl::Envelope envelope = makeRunning(0.2f, true, 600);
	envelope.setRatesInSeconds(no_attack_seconds, decay_seconds, release_seconds, 0.9f);
	const float falling = advanceBy(envelope, 480);

	// ACT
	envelope.setRatesInSeconds(no_attack_seconds, decay_seconds, release_seconds, falling * 0.5f);
	const float level = advanceBy(envelope, decay_samples * 8);

	// ASSERT
	EXPECT_NEAR(level, falling * 0.5f, 1.0e-3f);
}

// The fall holds silence until the next gate on, which attacks as usual and
// sustains at the raised level.
TEST(EnvelopeLiveChangeTests, GateCycleAfterFall_NoRise_AttacksToRaisedSustain)
{
	// ARRANGE
	glirps::impl::Envelope envelope = makeRunning(0.2f, true, 600);
	envelope.setRatesInSeconds(no_attack_seconds, decay_seconds, release_seconds, 0.9f);
	advanceBy(envelope, decay_samples * 4);

	// ACT
	envelope.setGate(false);
	const float released = advanceBy(envelope, 100);
	const bool complete = envelope.isComplete();
	envelope.setGate(true);
	const float level = advanceBy(envelope, decay_samples * 4);

	// ASSERT
	EXPECT_FLOAT_EQ(released, 0.0f);
	EXPECT_TRUE(complete);
	EXPECT_NEAR(level, 0.9f, 1.0e-3f);
}

// Without a gate-off after the fall the envelope is not complete: the voice
// is still gated on.
TEST(EnvelopeLiveChangeTests, FallToSilence_NoRise_IsNotCompleteWhileGated)
{
	// ARRANGE
	glirps::impl::Envelope envelope = makeRunning(0.2f, true, 600);
	envelope.setRatesInSeconds(no_attack_seconds, decay_seconds, release_seconds, 0.9f);

	// ACT
	advanceBy(envelope, decay_samples * 4);

	// ASSERT
	EXPECT_FALSE(envelope.isComplete());
}

// A rate change keeps the phase and level: an attack that gets slower goes on
// from where it was.
TEST(EnvelopeLiveChangeTests, AttackChangedDuringAttack_KeepsLevel)
{
	// ARRANGE
	glirps::impl::Envelope envelope(test_sample_rate_hz_envelope);
	envelope.setRatesInSeconds(0.1f, decay_seconds, release_seconds, 0.5f);
	envelope.setGate(true);
	const float before = advanceBy(envelope, 2000);

	// ACT
	envelope.setRatesInSeconds(1.0f, decay_seconds, release_seconds, 0.5f);
	const float after = envelope.advance();

	// ASSERT
	EXPECT_GT(before, 0.2f);
	EXPECT_NEAR(after, before, 0.001f);
}

// `reset` turns the no-rise behavior off, as it does the rate counter delay.
TEST(EnvelopeLiveChangeTests, Reset_NoRise_TurnsItOff)
{
	// ARRANGE
	glirps::impl::Envelope envelope = makeRunning(0.2f, true, 600);
	envelope.reset();
	envelope.setRatesInSeconds(no_attack_seconds, decay_seconds, release_seconds, 0.2f);
	envelope.setGate(true);
	advanceBy(envelope, 600);

	// ACT
	envelope.setRatesInSeconds(no_attack_seconds, decay_seconds, release_seconds, 0.9f);
	const float level = advanceBy(envelope, decay_samples * 3);

	// ASSERT
	EXPECT_NEAR(level, 0.9f, 1.0e-3f);
}
