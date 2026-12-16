#include "impl/Envelope.hpp"

#include <gtest/gtest.h>

#include <cstdint>
#include <vector>

// The rate counter delay, at a sample rate equal to the reference clock, so
// that one sample is one cycle of the chip's rate counter.
namespace
{
	constexpr std::uint32_t one_cycle_per_sample_hz = 1000000;

	// Durations whose rate periods are whole cycles: a time of `period * 256`
	// microseconds for an attack, and three times that for a decay or release.
	constexpr float attackWithPeriod(std::uint32_t period_cycles)
	{
		return static_cast<float>(period_cycles) * 256.0f / 1.0e6f;
	}

	constexpr float fallWithPeriod(std::uint32_t period_cycles) { return 3.0f * attackWithPeriod(period_cycles); }

	// How many cycles the counter wraps after, and the tolerance of a measured
	// delay: the counter's comparison falls on one sample or the next.
	constexpr std::uint32_t counter_wrap = 32768;
	constexpr std::uint32_t allowed_delay_error_samples = 1;

	// Advances the envelope until its level reaches full, the sample on which
	// its decay starts and the counter restarts at zero.
	void advanceThroughAttack(glirps::impl::Envelope& envelope)
	{
		while (envelope.advance() < 1.0f)
		{
		}
	}

	void advance(glirps::impl::Envelope& envelope, std::uint32_t samples)
	{
		for (std::uint32_t sample = 0; sample < samples; ++sample)
			envelope.advance();
	}

	// Advances the envelope until its level differs from `level` and returns
	// the number of samples on which it stayed at `level`.
	std::uint32_t samplesHeldAt(glirps::impl::Envelope& envelope, float level)
	{
		std::uint32_t held = 0;
		while (envelope.advance() == level && held <= counter_wrap)
			++held;
		return held;
	}

	// An envelope at full level, its decay just started, so its counter is at
	// zero.
	glirps::impl::Envelope
	envelopeAtPeak(float attack_seconds, float decay_seconds, float sustain_level, float release_seconds)
	{
		glirps::impl::Envelope envelope(one_cycle_per_sample_hz);
		envelope.setRatesInSeconds(attack_seconds, decay_seconds, release_seconds, sustain_level);
		envelope.setBehavior({.rate_counter_delay = true});
		envelope.setGate(true);
		advanceThroughAttack(envelope);
		return envelope;
	}
}

// A new note after a slow release, with the counter past the attack period:
// the attack waits until the counter wraps.
TEST(EnvelopeRateCounterDelayTests, GateOn_CounterPastAttackPeriod_HoldsLevelUntilWrap)
{
	// ARRANGE: attack period 100, decay and release periods 1000. The counter
	// counts from 0 at the peak, through the gate off, to 600 at the gate on.
	constexpr std::uint32_t counter_at_gate_on = 600;
	glirps::impl::Envelope envelope
		= envelopeAtPeak(attackWithPeriod(100), fallWithPeriod(1000), 0.5f, fallWithPeriod(1000));
	advance(envelope, 400);
	envelope.setGate(false);
	advance(envelope, counter_at_gate_on - 400);
	const float level_at_gate_on = envelope.advance();
	ASSERT_GT(level_at_gate_on, 0.0f);

	// ACT
	envelope.setGate(true);
	const std::uint32_t held = samplesHeldAt(envelope, level_at_gate_on);

	// ASSERT: the counter is one past 600 after the sample read above.
	EXPECT_NEAR(held, counter_wrap - (counter_at_gate_on + 1), allowed_delay_error_samples);
}

// With the counter below the new period, the attack starts at once.
TEST(EnvelopeRateCounterDelayTests, GateOn_CounterBelowAttackPeriod_DoesNotHold)
{
	// ARRANGE: as above, with the counter at 50 at the gate on.
	glirps::impl::Envelope envelope
		= envelopeAtPeak(attackWithPeriod(100), fallWithPeriod(1000), 0.5f, fallWithPeriod(1000));
	advance(envelope, 20);
	envelope.setGate(false);
	advance(envelope, 29);
	const float level_at_gate_on = envelope.advance();

	// ACT
	envelope.setGate(true);
	const float first_level = envelope.advance();

	// ASSERT
	EXPECT_GT(first_level, level_at_gate_on);
}

// A fast release after a slow decay is delayed too.
TEST(EnvelopeRateCounterDelayTests, GateOff_CounterPastReleasePeriod_HoldsLevelUntilWrap)
{
	// ARRANGE: decay period 3000 and release period 100. The counter is at
	// 600 at the gate off.
	constexpr std::uint32_t counter_at_gate_off = 600;
	glirps::impl::Envelope envelope
		= envelopeAtPeak(attackWithPeriod(100), fallWithPeriod(3000), 0.5f, fallWithPeriod(100));
	advance(envelope, counter_at_gate_off - 1);
	const float level_at_gate_off = envelope.advance();

	// ACT
	envelope.setGate(false);
	const std::uint32_t held = samplesHeldAt(envelope, level_at_gate_off);

	// ASSERT
	EXPECT_NEAR(held, counter_wrap - (counter_at_gate_off + 1), allowed_delay_error_samples);
}

// A gate off into a slower release finds the counter below its period.
TEST(EnvelopeRateCounterDelayTests, GateOff_IntoSlowerRelease_DoesNotHold)
{
	// ARRANGE: decay period 1000 and release period 3000.
	glirps::impl::Envelope envelope
		= envelopeAtPeak(attackWithPeriod(100), fallWithPeriod(1000), 0.5f, fallWithPeriod(3000));
	advance(envelope, 899);
	const float level_at_gate_off = envelope.advance();

	// ACT
	envelope.setGate(false);
	const float first_level = envelope.advance();

	// ASSERT
	EXPECT_LT(first_level, level_at_gate_off);
}

// A rate change during a phase is compared with the counter as well.
TEST(EnvelopeRateCounterDelayTests, SetRatesInSeconds_FasterReleaseWhileReleasing_HoldsLevelUntilWrap)
{
	// ARRANGE: release period 3000, with the counter at 600 when the release
	// is made faster, with a period of 100.
	constexpr std::uint32_t counter_at_change = 600;
	glirps::impl::Envelope envelope
		= envelopeAtPeak(attackWithPeriod(100), fallWithPeriod(3000), 0.5f, fallWithPeriod(3000));
	envelope.setGate(false);
	advance(envelope, counter_at_change - 1);
	const float level_at_change = envelope.advance();

	// ACT
	envelope.setRatesInSeconds(attackWithPeriod(100), fallWithPeriod(3000), fallWithPeriod(100), 0.5f);
	const std::uint32_t held = samplesHeldAt(envelope, level_at_change);

	// ASSERT
	EXPECT_NEAR(held, counter_wrap - (counter_at_change + 1), allowed_delay_error_samples);
}

// A rise to a raised sustain level runs at the attack rate, so it takes the
// attack's period: with the counter past it, the rise waits until the counter
// wraps.
TEST(EnvelopeRateCounterDelayTests, SustainRaised_CounterPastAttackPeriod_HoldsLevelUntilWrap)
{
	// ARRANGE: attack period 100, decay period 1000. The counter is at 600,
	// in the decay.
	constexpr std::uint32_t counter_at_raise = 600;
	glirps::impl::Envelope envelope
		= envelopeAtPeak(attackWithPeriod(100), fallWithPeriod(1000), 0.5f, fallWithPeriod(1000));
	advance(envelope, counter_at_raise - 1);
	const float level_at_raise = envelope.advance();
	ASSERT_LT(level_at_raise, 1.0f);

	// ACT
	envelope.setRatesInSeconds(attackWithPeriod(100), fallWithPeriod(1000), fallWithPeriod(1000), 1.0f);
	const std::uint32_t held = samplesHeldAt(envelope, level_at_raise);
	const float after = envelope.advance();

	// ASSERT
	EXPECT_NEAR(held, counter_wrap - (counter_at_raise + 1), allowed_delay_error_samples);
	EXPECT_GT(after, level_at_raise);
}

// With the counter below the attack period, the rise starts at once.
TEST(EnvelopeRateCounterDelayTests, SustainRaised_CounterBelowAttackPeriod_RisesAtOnce)
{
	// ARRANGE: as above, with the counter at 50.
	glirps::impl::Envelope envelope
		= envelopeAtPeak(attackWithPeriod(100), fallWithPeriod(1000), 0.5f, fallWithPeriod(1000));
	advance(envelope, 49);
	const float level_at_raise = envelope.advance();

	// ACT
	envelope.setRatesInSeconds(attackWithPeriod(100), fallWithPeriod(1000), fallWithPeriod(1000), 1.0f);
	advance(envelope, 60);
	const float level = envelope.advance();

	// ASSERT
	EXPECT_GT(level, level_at_raise);
}

// A voice that has never sounded starts with the counter at zero.
TEST(EnvelopeRateCounterDelayTests, GateOn_FreshVoice_DoesNotHold)
{
	// ARRANGE
	glirps::impl::Envelope envelope(one_cycle_per_sample_hz);
	envelope.setRatesInSeconds(attackWithPeriod(100), fallWithPeriod(1000), 0.5f, fallWithPeriod(1000));
	envelope.setBehavior({.rate_counter_delay = true});

	// ACT
	envelope.setGate(true);
	const float first_level = envelope.advance();

	// ASSERT
	EXPECT_GT(first_level, 0.0f);
}

// Where no change of phase finds the counter past its period, the delay
// changes nothing: a note whose every period is longer than the one before.
TEST(EnvelopeRateCounterDelayTests, Advance_NoPhaseChangePastItsPeriod_MatchesEnvelopeWithoutDelay)
{
	// ARRANGE: attack, decay, and release periods 100, 1000, and 3000, at the
	// generation rate of 48 kHz at 16x oversampling.
	constexpr std::uint32_t sample_rate_hz = 768000;
	const auto make = [](bool delay)
	{
		glirps::impl::Envelope envelope(sample_rate_hz);
		envelope.setRatesInSeconds(attackWithPeriod(100), fallWithPeriod(1000), fallWithPeriod(3000), 0.5f);
		envelope.setBehavior({.rate_counter_delay = delay});
		return envelope;
	};
	glirps::impl::Envelope with_delay = make(true);
	glirps::impl::Envelope without_delay = make(false);

	// ACT
	std::vector<float> levels_with_delay;
	std::vector<float> levels_without_delay;
	for (const bool gate_on : {true, false})
	{
		with_delay.setGate(gate_on);
		without_delay.setGate(gate_on);
		for (std::uint32_t sample = 0; sample < sample_rate_hz; ++sample)
		{
			levels_with_delay.push_back(with_delay.advance());
			levels_without_delay.push_back(without_delay.advance());
		}
	}

	// ASSERT
	EXPECT_EQ(levels_with_delay, levels_without_delay);
}

// `reset` turns the delay off, so a reused voice does not keep it.
TEST(EnvelopeRateCounterDelayTests, Reset_GateOnAfterwards_DoesNotHold)
{
	// ARRANGE: the setup of the first test, reset before the gate on.
	glirps::impl::Envelope envelope
		= envelopeAtPeak(attackWithPeriod(100), fallWithPeriod(1000), 0.5f, fallWithPeriod(1000));
	advance(envelope, 400);
	envelope.setGate(false);
	advance(envelope, 200);

	// ACT
	envelope.reset();
	envelope.setGate(true);
	const float first_level = envelope.advance();

	// ASSERT
	EXPECT_GT(first_level, 0.0f);
}
