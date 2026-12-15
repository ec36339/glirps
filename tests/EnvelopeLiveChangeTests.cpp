#include "impl/Envelope.hpp"

#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <numbers>

// Changing an envelope's rates and sustain level while it runs: a lowered
// sustain level is reached by decaying, a raised one is treated as
// `RaisedSustain` says, and `snap_sustain_changes` makes either take effect
// at once.
namespace
{
	using glirps::RaisedSustain;
	using glirps::impl::EnvelopeBehavior;

	constexpr std::uint32_t test_sample_rate_hz_envelope = 48000;
	constexpr float no_attack_seconds = 0.002f;
	constexpr float decay_seconds = 0.1f;
	constexpr float release_seconds = 0.1f;
	constexpr std::uint32_t decay_samples = 4800;

	// An envelope with the given behavior, attack time, a 100 ms decay to
	// `sustain`, gated on and advanced `samples`.
	glirps::impl::Envelope makeRunning(float sustain,
		const EnvelopeBehavior& behavior,
		std::uint32_t samples,
		float attack_seconds = no_attack_seconds)
	{
		glirps::impl::Envelope envelope(test_sample_rate_hz_envelope);
		envelope.setBehavior(behavior);
		envelope.setRatesInSeconds(attack_seconds, decay_seconds, release_seconds, sustain);
		envelope.setGate(true);
		for (std::uint32_t i = 0; i < samples; ++i)
			envelope.advance();
		return envelope;
	}

	EnvelopeBehavior raised(RaisedSustain mode) { return EnvelopeBehavior{.raised_sustain = mode}; }

	float advanceBy(glirps::impl::Envelope& envelope, std::uint32_t samples)
	{
		float level = 0.0f;
		for (std::uint32_t i = 0; i < samples; ++i)
			level = envelope.advance();
		return level;
	}

	// The largest change of the level from one sample to the next, over
	// `samples`, starting from `level`.
	float largestStep(glirps::impl::Envelope& envelope, float level, std::uint32_t samples)
	{
		float largest = 0.0f;
		for (std::uint32_t i = 0; i < samples; ++i)
		{
			const float next = envelope.advance();
			largest = std::max(largest, std::abs(next - level));
			level = next;
		}
		return largest;
	}

	// Samples until the level first reaches `target` from above, or `limit`.
	std::uint32_t samplesDownTo(glirps::impl::Envelope& envelope, float target, std::uint32_t limit)
	{
		std::uint32_t samples = 0;
		while (samples < limit && envelope.advance() > target)
			++samples;
		return samples + 1;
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

// A sustain lowered while the envelope sustains is reached by decaying to it,
// with no step: from 1 to 0.25 it comes within 1% of it after the decay time.
TEST(EnvelopeLiveChangeTests, SustainLoweredDuringSustain_Default_DecaysWithoutStep)
{
	// ARRANGE
	glirps::impl::Envelope envelope = makeRunning(1.0f, {}, 1000);

	// ACT
	envelope.setRatesInSeconds(no_attack_seconds, decay_seconds, release_seconds, 0.25f);
	const float largest_step = largestStep(envelope, 1.0f, decay_samples - 1);
	const float at_decay_time = envelope.advance();
	const float settled = advanceBy(envelope, decay_samples * 2);

	// ASSERT: the first step of the decay is the largest, about 0.75 * 0.0012.
	EXPECT_LT(largest_step, 0.002f);
	EXPECT_NEAR(at_decay_time, 0.25f * 1.01f, 0.25f * 0.001f);
	EXPECT_FLOAT_EQ(settled, 0.25f);
}

// A sustain lowered during the decay, still below the level, is where the
// decay now ends.
TEST(EnvelopeLiveChangeTests, SustainLoweredDuringDecay_Default_DecaysToNewSustain)
{
	// ARRANGE
	glirps::impl::Envelope envelope = makeRunning(0.6f, {}, 600);
	const float before = envelope.advance();

	// ACT
	envelope.setRatesInSeconds(no_attack_seconds, decay_seconds, release_seconds, 0.3f);
	const float largest_step = largestStep(envelope, before, 100);
	const float settled = advanceBy(envelope, decay_samples * 3);

	// ASSERT
	EXPECT_LT(largest_step, 0.002f);
	EXPECT_FLOAT_EQ(settled, 0.3f);
}

// A sustain lowered to 0 decays to silence and stays gated on.
TEST(EnvelopeLiveChangeTests, SustainLoweredToZero_Default_DecaysToSilence)
{
	// ARRANGE
	glirps::impl::Envelope envelope = makeRunning(0.5f, {}, decay_samples * 3);

	// ACT
	envelope.setRatesInSeconds(no_attack_seconds, decay_seconds, release_seconds, 0.0f);
	const float largest_step = largestStep(envelope, 0.5f, 100);
	const float settled = advanceBy(envelope, decay_samples * 2);

	// ASSERT
	EXPECT_LT(largest_step, 0.002f);
	EXPECT_FLOAT_EQ(settled, 0.0f);
	EXPECT_FALSE(envelope.isComplete());
}

// With `RaisedSustain::rise`, the default, a sustain raised while the envelope
// sustains is reached at the attack rate.
TEST(EnvelopeLiveChangeTests, SustainRaisedDuringSustain_Rise_RampsAtAttackRate)
{
	// ARRANGE: a 100 ms attack rises by 0.99 / 4800 per sample.
	constexpr float attack_seconds = 0.1f;
	constexpr double increment = 0.99 / 4800.0;
	glirps::impl::Envelope envelope = makeRunning(0.3f, {}, decay_samples * 4, attack_seconds);

	// ACT
	envelope.setRatesInSeconds(attack_seconds, decay_seconds, release_seconds, 0.8f);
	const float first = envelope.advance();
	const float halfway = advanceBy(envelope, 1211);
	const float reached = advanceBy(envelope, 1213);

	// ASSERT: 0.5 / increment, about 2424 samples, to reach 0.8.
	EXPECT_NEAR(first, 0.3 + increment, 1.0e-6);
	EXPECT_NEAR(halfway, 0.55f, 0.001f);
	EXPECT_LT(halfway, 0.8f);
	EXPECT_FLOAT_EQ(reached, 0.8f);
	EXPECT_FLOAT_EQ(envelope.advance(), 0.8f);
}

// With `RaisedSustain::rise`, a sustain raised above a decaying level ends the
// decay and is reached at the attack rate.
TEST(EnvelopeLiveChangeTests, SustainRaisedDuringDecay_Rise_RisesToNewSustain)
{
	// ARRANGE
	glirps::impl::Envelope envelope = makeRunning(0.2f, {}, 600);
	const float before = envelope.advance();

	// ACT
	envelope.setRatesInSeconds(no_attack_seconds, decay_seconds, release_seconds, 0.9f);
	const float largest_step = largestStep(envelope, before, 200);
	const float after = advanceBy(envelope, decay_samples);

	// ASSERT: a 2 ms attack rises by about 0.0103 per sample.
	EXPECT_LT(before, 0.9f);
	EXPECT_LT(largest_step, 0.011f);
	EXPECT_FLOAT_EQ(after, 0.9f);
}

// A sustain lowered while the level rises to a raised one decays to it.
TEST(EnvelopeLiveChangeTests, SustainLoweredDuringRise_Rise_DecaysToNewSustain)
{
	// ARRANGE
	glirps::impl::Envelope envelope = makeRunning(0.2f, {}, decay_samples * 4, 0.1f);
	envelope.setRatesInSeconds(0.1f, decay_seconds, release_seconds, 0.9f);
	const float rising = advanceBy(envelope, 1000);

	// ACT
	envelope.setRatesInSeconds(0.1f, decay_seconds, release_seconds, 0.3f);
	const float next = envelope.advance();
	const float settled = advanceBy(envelope, decay_samples * 3);

	// ASSERT
	EXPECT_GT(rising, 0.35f);
	EXPECT_LT(next, rising);
	EXPECT_FLOAT_EQ(settled, 0.3f);
}

// With `RaisedSustain::hold`, a sustain raised while the envelope sustains
// keeps the level, and the next gate on sustains at the raised level.
TEST(EnvelopeLiveChangeTests, SustainRaisedDuringSustain_Hold_KeepsLevelUntilNextGateOn)
{
	// ARRANGE
	glirps::impl::Envelope envelope = makeRunning(0.3f, raised(RaisedSustain::hold), decay_samples * 4);

	// ACT
	envelope.setRatesInSeconds(no_attack_seconds, decay_seconds, release_seconds, 0.8f);
	const float held = advanceBy(envelope, decay_samples * 4);
	envelope.setGate(false);
	advanceBy(envelope, decay_samples * 2);
	envelope.setGate(true);
	const float next_note = advanceBy(envelope, decay_samples * 4);

	// ASSERT
	EXPECT_FLOAT_EQ(held, 0.3f);
	EXPECT_FLOAT_EQ(next_note, 0.8f);
}

// With `RaisedSustain::hold`, a sustain raised above a decaying level stops
// the decay where it is.
TEST(EnvelopeLiveChangeTests, SustainRaisedDuringDecay_Hold_StopsTheDecay)
{
	// ARRANGE
	glirps::impl::Envelope envelope = makeRunning(0.2f, raised(RaisedSustain::hold), 600);
	const float before = envelope.advance();

	// ACT
	envelope.setRatesInSeconds(no_attack_seconds, decay_seconds, release_seconds, 0.9f);
	const float held = advanceBy(envelope, decay_samples * 2);

	// ASSERT
	EXPECT_FLOAT_EQ(held, before);
}

// With `RaisedSustain::hold`, a held level decays to a sustain later lowered
// below it, and stays where it is for one still above it.
TEST(EnvelopeLiveChangeTests, SustainLoweredAfterHold_Hold_DecaysOnlyBelowTheLevel)
{
	// ARRANGE
	glirps::impl::Envelope envelope = makeRunning(0.3f, raised(RaisedSustain::hold), decay_samples * 4);
	envelope.setRatesInSeconds(no_attack_seconds, decay_seconds, release_seconds, 0.8f);
	advanceBy(envelope, 100);

	// ACT
	envelope.setRatesInSeconds(no_attack_seconds, decay_seconds, release_seconds, 0.5f);
	const float still_held = advanceBy(envelope, decay_samples);
	envelope.setRatesInSeconds(no_attack_seconds, decay_seconds, release_seconds, 0.1f);
	const float lowered = advanceBy(envelope, decay_samples * 3);

	// ASSERT
	EXPECT_FLOAT_EQ(still_held, 0.3f);
	EXPECT_FLOAT_EQ(lowered, 0.1f);
}

// With `RaisedSustain::sid_fall`, a sustain raised above a decaying level
// never lifts it: the level falls to silence and stays there.
TEST(EnvelopeLiveChangeTests, SustainRaisedDuringDecay_SidFall_FallsToSilenceAndStays)
{
	// ARRANGE
	glirps::impl::Envelope envelope = makeRunning(0.2f, raised(RaisedSustain::sid_fall), 600);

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

// With `RaisedSustain::sid_fall`, a sustain raised while the envelope
// sustains drops the level to silence in about the decay time, and it stays
// there.
TEST(EnvelopeLiveChangeTests, SustainRaisedDuringSustain_SidFall_FallsAtDecayRate)
{
	// ARRANGE
	glirps::impl::Envelope envelope = makeRunning(0.5f, raised(RaisedSustain::sid_fall), decay_samples * 4);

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
TEST(EnvelopeLiveChangeTests, SustainRaisedDuringAttack_SidFall_DecaysToNewSustain)
{
	// ARRANGE
	glirps::impl::Envelope envelope = makeRunning(0.2f, raised(RaisedSustain::sid_fall), 1000, 0.1f);

	// ACT
	envelope.setRatesInSeconds(0.1f, decay_seconds, release_seconds, 0.9f);
	const float level = advanceBy(envelope, decay_samples * 8);

	// ASSERT
	EXPECT_NEAR(level, 0.9f, 1.0e-3f);
}

// A sustain lowered below the level ends a fall: the level then decays to it
// and holds there.
TEST(EnvelopeLiveChangeTests, SustainLoweredDuringFall_SidFall_EndsFallAndHoldsNewSustain)
{
	// ARRANGE
	glirps::impl::Envelope envelope = makeRunning(0.2f, raised(RaisedSustain::sid_fall), 600);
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
TEST(EnvelopeLiveChangeTests, GateCycleAfterFall_SidFall_AttacksToRaisedSustain)
{
	// ARRANGE
	glirps::impl::Envelope envelope = makeRunning(0.2f, raised(RaisedSustain::sid_fall), 600);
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
TEST(EnvelopeLiveChangeTests, FallToSilence_SidFall_IsNotCompleteWhileGated)
{
	// ARRANGE
	glirps::impl::Envelope envelope = makeRunning(0.2f, raised(RaisedSustain::sid_fall), 600);
	envelope.setRatesInSeconds(no_attack_seconds, decay_seconds, release_seconds, 0.9f);

	// ACT
	advanceBy(envelope, decay_samples * 4);

	// ASSERT
	EXPECT_FALSE(envelope.isComplete());
}

// With `snap_sustain_changes`, a lowered sustain is taken from the next sample.
TEST(EnvelopeLiveChangeTests, SustainLoweredDuringSustain_Snap_TakesNewLevel)
{
	// ARRANGE
	glirps::impl::Envelope envelope = makeRunning(1.0f, {.snap_sustain_changes = true}, 1000);

	// ACT
	envelope.setRatesInSeconds(no_attack_seconds, decay_seconds, release_seconds, 0.25f);
	const float level = envelope.advance();

	// ASSERT
	EXPECT_FLOAT_EQ(level, 0.25f);
}

// With `snap_sustain_changes` and `RaisedSustain::rise`, a raised sustain is
// taken from the next sample.
TEST(EnvelopeLiveChangeTests, SustainRaisedDuringSustain_SnapRise_TakesNewLevel)
{
	// ARRANGE
	glirps::impl::Envelope envelope = makeRunning(0.3f, {.snap_sustain_changes = true}, decay_samples * 4);

	// ACT
	envelope.setRatesInSeconds(no_attack_seconds, decay_seconds, release_seconds, 0.8f);
	const float level = envelope.advance();

	// ASSERT
	EXPECT_FLOAT_EQ(level, 0.8f);
}

// With `snap_sustain_changes` and `RaisedSustain::hold`, a raised sustain
// keeps the level, and a sustain then lowered below it is taken at once.
TEST(EnvelopeLiveChangeTests, SustainRaisedThenLowered_SnapHold_HoldsThenTakesLoweredLevel)
{
	// ARRANGE
	glirps::impl::Envelope envelope
		= makeRunning(0.3f, {.raised_sustain = RaisedSustain::hold, .snap_sustain_changes = true}, decay_samples * 4);

	// ACT
	envelope.setRatesInSeconds(no_attack_seconds, decay_seconds, release_seconds, 0.8f);
	const float held = advanceBy(envelope, decay_samples);
	envelope.setRatesInSeconds(no_attack_seconds, decay_seconds, release_seconds, 0.1f);
	const float lowered = envelope.advance();

	// ASSERT
	EXPECT_FLOAT_EQ(held, 0.3f);
	EXPECT_FLOAT_EQ(lowered, 0.1f);
}

// With `enable_sid_decay_rate`, a decay runs at a fixed rate, from full level
// to silence in the decay time, and stops at the sustain level: a decay to
// 0.5 takes log(2) / log(1000) of the decay time.
TEST(EnvelopeLiveChangeTests, Decay_SidDecayRate_EndsAtSustainAfterFixedRateTime)
{
	// ARRANGE
	glirps::impl::Envelope envelope(test_sample_rate_hz_envelope);
	envelope.setBehavior({.sid_decay_rate = true});
	envelope.setRatesInSeconds(no_attack_seconds, 2.4f, release_seconds, 0.5f);
	envelope.setGate(true);
	advanceBy(envelope, 95);
	const auto expected = static_cast<std::uint32_t>(2.4 * 48000.0 * std::numbers::ln2 / std::log(1000.0));

	// ACT
	const std::uint32_t samples = samplesDownTo(envelope, 0.5f, 48000 * 3);
	const float held = advanceBy(envelope, 1000);

	// ASSERT
	EXPECT_NEAR(samples, expected, expected * 0.02);
	EXPECT_FLOAT_EQ(held, 0.5f);
}

// With `enable_sid_decay_rate`, a sustain lowered from 1 to 0.25 is reached
// after a time that depends on the distance: about 0.48 s at a decay time of
// 2.4 s.
TEST(EnvelopeLiveChangeTests, SustainLoweredDuringSustain_SidDecayRate_ReachedAfterDistanceDependentTime)
{
	// ARRANGE
	glirps::impl::Envelope envelope(test_sample_rate_hz_envelope);
	envelope.setBehavior({.sid_decay_rate = true});
	envelope.setRatesInSeconds(no_attack_seconds, 2.4f, release_seconds, 1.0f);
	envelope.setGate(true);
	advanceBy(envelope, 1000);
	const auto expected = static_cast<std::uint32_t>(2.4 * 48000.0 * std::log(4.0) / std::log(1000.0));

	// ACT
	envelope.setRatesInSeconds(no_attack_seconds, 2.4f, release_seconds, 0.25f);
	const std::uint32_t samples = samplesDownTo(envelope, 0.25f, 48000 * 3);
	const float held = advanceBy(envelope, 1000);

	// ASSERT
	EXPECT_NEAR(samples, expected, expected * 0.02);
	EXPECT_FLOAT_EQ(held, 0.25f);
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

// `reset` restores the default behavior, as it turns the rate counter delay
// off.
TEST(EnvelopeLiveChangeTests, Reset_SidFall_RestoresRise)
{
	// ARRANGE
	glirps::impl::Envelope envelope = makeRunning(0.2f, raised(RaisedSustain::sid_fall), 600);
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
