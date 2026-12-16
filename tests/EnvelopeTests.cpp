#include "impl/Envelope.hpp"

#include <gtest/gtest.h>

#include <array>
#include <cmath>
#include <cstdint>
#include <limits>

namespace
{
	constexpr std::uint32_t test_sample_rate_hz_envelope = 48000;

	// Sustain levels at or below the release silence level, which count as 0.
	constexpr std::array<float, 5> silent_sustain_levels{0.0f,
		std::numeric_limits<float>::denorm_min(),
		1.0e-30f,
		0.0005f,
		0.001f};

	// Samples after the gate on that lie within each segment of an envelope
	// with a 10 ms attack and a 100 ms decay.
	constexpr std::array<std::uint32_t, 3> samples_before_release{
		240,  // attack
		2400,  // decay
		9600,  // sustain
	};

	// Advances the envelope until `predicate` is true and returns the number
	// of samples taken.
	template<typename Predicate>
	std::uint32_t advanceUntilEnvelope(glirps::impl::Envelope& envelope, Predicate predicate)
	{
		std::uint32_t samples = 0;
		while (!predicate(envelope.advance()))
			++samples;
		return samples;
	}
}

TEST(EnvelopeTests, Durations_MatchRateTableWithinOnePercent)
{
	// ARRANGE
	// Attack index 4, decay index 8, release index 10, sustain 0.5. The
	// expected durations are the presets' own.
	constexpr std::uint32_t attack_index = 4;
	constexpr std::uint32_t decay_index = 8;
	constexpr std::uint32_t release_index = 10;
	const float attack_seconds = glirps::impl::envelope_rate_presets.at(attack_index).attack_seconds;
	const float decay_seconds = glirps::impl::envelope_rate_presets.at(decay_index).decay_seconds;
	const float release_seconds = glirps::impl::envelope_rate_presets.at(release_index).release_seconds;
	constexpr float sustain_level = 0.5f;

	glirps::impl::Envelope envelope(test_sample_rate_hz_envelope);
	ASSERT_TRUE(envelope.setRates(attack_index, decay_index, release_index, sustain_level));

	// ACT
	envelope.setGate(true);

	// Attack: first sample reaching 0.99.
	const std::uint32_t attack_samples = advanceUntilEnvelope(envelope, [](float level) { return level >= 0.99f; });
	const float measured_attack = static_cast<float>(attack_samples) / static_cast<float>(test_sample_rate_hz_envelope);

	// Decay: the first sample within 1 percent of the sustain level.
	// `advanceUntilEnvelope` counts from the envelope's current state on each
	// call, so no prior call's count is subtracted.
	const std::uint32_t decay_samples
		= advanceUntilEnvelope(envelope, [sustain_level](float level) { return level <= sustain_level * 1.01f; });
	const float measured_decay = static_cast<float>(decay_samples) / static_cast<float>(test_sample_rate_hz_envelope);

	// Release: gate off at the sustain level, then until below 0.001. The
	// release time is the time from full level, so from 0.5 the release takes
	// log(500) / log(1000) of it.
	envelope.setGate(false);
	const std::uint32_t release_samples = advanceUntilEnvelope(envelope, [](float level) { return level < 0.001f; });
	const float measured_release
		= static_cast<float>(release_samples) / static_cast<float>(test_sample_rate_hz_envelope);

	// ASSERT
	EXPECT_NEAR(measured_attack, attack_seconds, attack_seconds * 0.01f);
	EXPECT_NEAR(measured_decay, decay_seconds, decay_seconds * 0.01f);
	const auto expected_release
		= static_cast<float>(release_seconds * std::log(sustain_level / 0.001) / std::log(1000.0));
	EXPECT_NEAR(measured_release, expected_release, expected_release * 0.01f);
}

// A sustain of zero decays to silence over the authored decay duration rather
// than collapsing to one sample.
TEST(EnvelopeTests, ZeroSustainDecaysToSilenceOverDecayDuration)
{
	// ARRANGE
	constexpr float decay_seconds = 0.18f;
	glirps::impl::Envelope envelope(test_sample_rate_hz_envelope);
	envelope.setRatesInSeconds(0.002f, decay_seconds, 0.06f, 0.0f);

	// ACT
	envelope.setGate(true);
	// Attack to full level, then measure the decay to silence. `advanceUntilEnvelope`
	// counts from the envelope's current state on each call, so the decay call
	// already spans attack-complete to silence; subtracting the attack call's
	// count would short the measurement by the whole attack.
	const std::uint32_t decay_samples = advanceUntilEnvelope(envelope, [](float level) { return level < 0.001f; });
	const float measured_decay = static_cast<float>(decay_samples) / static_cast<float>(test_sample_rate_hz_envelope);

	// ASSERT
	EXPECT_NEAR(measured_decay, decay_seconds, decay_seconds * 0.2f);
}

// An envelope that has never been gated on produces no segment at all: the
// attack does not run on an ungated voice. Without this a voice held back by
// a `start_subtick` or an instance onset delay would sound at full level
// while it is supposed to be silent.
TEST(EnvelopeTests, Advance_NeverGatedOn_StaysSilent)
{
	// ARRANGE
	glirps::impl::Envelope envelope(test_sample_rate_hz_envelope);
	envelope.setRatesInSeconds(0.002f, 0.006f, 0.006f, 1.0f);

	// ACT: advance far past the attack duration without ever gating on.
	float peak = 0.0f;
	for (std::uint32_t sample = 0; sample < test_sample_rate_hz_envelope / 10; ++sample)
	{
		const float level = envelope.advance();
		if (level > peak)
			peak = level;
	}

	// ASSERT
	EXPECT_EQ(peak, 0.0f);
}

// The same envelope also reports complete, so a chip instance whose voices
// were never gated on can be reclaimed. `setGate` is edge-triggered, so the
// gate-off that a one-shot's release tick produces is a no-op on a voice whose
// gate never rose, and without this the instance would hold its pool slot
// forever.
TEST(EnvelopeTests, IsComplete_NeverGatedOn_ReportsComplete)
{
	// ARRANGE
	glirps::impl::Envelope envelope(test_sample_rate_hz_envelope);
	envelope.setRatesInSeconds(0.002f, 0.006f, 0.006f, 1.0f);

	// ACT
	const bool complete_before_gate = envelope.isComplete();
	envelope.setGate(false);
	const bool complete_after_gate_off = envelope.isComplete();

	// ASSERT
	EXPECT_TRUE(complete_before_gate);
	EXPECT_TRUE(complete_after_gate_off);
}

// A repeated gate-on does not restart the attack: re-applying a gate-on block
// to an already sounding voice must not retrigger its envelope.
TEST(EnvelopeTests, SetGate_RepeatedGateOn_DoesNotRestartTheAttack)
{
	// ARRANGE
	glirps::impl::Envelope envelope(test_sample_rate_hz_envelope);
	envelope.setRatesInSeconds(0.05f, 0.05f, 0.05f, 1.0f);
	envelope.setGate(true);
	float level_before = 0.0f;
	for (std::uint32_t sample = 0; sample < 200; ++sample)
		level_before = envelope.advance();
	ASSERT_GT(level_before, 0.0f);

	// ACT
	envelope.setGate(true);
	const float level_after = envelope.advance();

	// ASSERT: the level continued rising from where it was, rather than
	// falling back toward zero.
	EXPECT_GE(level_after, level_before);
}

// Releasing a note with a sustain level at or below the release silence level
// never raises the level, in any segment, and the envelope completes within
// the release time.
TEST(EnvelopeTests, Release_SilentSustainLevel_NeverRisesAndCompletes)
{
	for (const float sustain_level : silent_sustain_levels)
		for (const float release_seconds : {0.006f, 0.5f, 24.0f})
			for (const std::uint32_t samples : samples_before_release)
			{
				SCOPED_TRACE(testing::Message() << "sustain " << sustain_level << ", release " << release_seconds
												<< " s, released after " << samples << " samples");
				// ARRANGE
				glirps::impl::Envelope envelope(test_sample_rate_hz_envelope);
				envelope.setRatesInSeconds(0.01f, 0.1f, release_seconds, sustain_level);
				envelope.setGate(true);
				float level_at_release = 0.0f;
				for (std::uint32_t sample = 0; sample < samples; ++sample)
					level_at_release = envelope.advance();
				const auto release_samples = static_cast<std::uint32_t>(
					std::ceil(static_cast<double>(release_seconds) * test_sample_rate_hz_envelope));

				// ACT
				envelope.setGate(false);
				float previous = level_at_release;
				bool rose = false;
				for (std::uint32_t sample = 0; sample < release_samples && !envelope.isComplete(); ++sample)
				{
					const float level = envelope.advance();
					rose = rose || level > previous;
					previous = level;
				}

				// ASSERT
				EXPECT_FALSE(rose);
				EXPECT_TRUE(envelope.isComplete());
			}
}

// With `release_from_sustain_level`, as before, releasing such a note cuts it
// off at once, in any segment.
TEST(EnvelopeTests, Release_SilentSustainLevelFromSustainLevel_CutsOff)
{
	for (const float sustain_level : silent_sustain_levels)
		for (const std::uint32_t samples : samples_before_release)
		{
			SCOPED_TRACE(
				testing::Message() << "sustain " << sustain_level << ", released after " << samples << " samples");
			// ARRANGE
			glirps::impl::Envelope envelope(test_sample_rate_hz_envelope);
			envelope.setBehavior({.release_from_sustain_level = true});
			envelope.setRatesInSeconds(0.01f, 0.1f, 0.5f, sustain_level);
			envelope.setGate(true);
			for (std::uint32_t sample = 0; sample < samples; ++sample)
				envelope.advance();

			// ACT
			envelope.setGate(false);
			const float level = envelope.advance();

			// ASSERT
			EXPECT_EQ(level, 0.0f);
			EXPECT_TRUE(envelope.isComplete());
		}
}

// The same holds for rates selected by preset index: a note released during
// the decay completes within the release time.
TEST(EnvelopeTests, Release_SilentSustainLevelWithRatePresets_Completes)
{
	for (const float sustain_level : silent_sustain_levels)
	{
		SCOPED_TRACE(testing::Message() << "sustain " << sustain_level);
		// ARRANGE: released during the decay.
		glirps::impl::Envelope envelope(test_sample_rate_hz_envelope);
		ASSERT_TRUE(envelope.setRates(0, 8, 10, sustain_level));
		envelope.setGate(true);
		for (std::uint32_t sample = 0; sample < 2400; ++sample)
			envelope.advance();
		const auto release_samples = static_cast<std::uint32_t>(
			std::ceil(static_cast<double>(glirps::impl::release_10) * test_sample_rate_hz_envelope));

		// ACT
		envelope.setGate(false);
		const float first = envelope.advance();
		for (std::uint32_t sample = 1; sample < release_samples && !envelope.isComplete(); ++sample)
			envelope.advance();

		// ASSERT
		EXPECT_GT(first, 0.0f);
		EXPECT_TRUE(envelope.isComplete());
	}
}

// While the gate is on, such a sustain level gives the same envelope as 0: the
// decay takes the same shape and ends in silence.
TEST(EnvelopeTests, Advance_SilentSustainLevel_MatchesZeroSustain)
{
	for (const float sustain_level : silent_sustain_levels)
	{
		SCOPED_TRACE(testing::Message() << "sustain " << sustain_level);
		// ARRANGE
		glirps::impl::Envelope envelope(test_sample_rate_hz_envelope);
		envelope.setRatesInSeconds(0.01f, 0.1f, 0.5f, sustain_level);
		glirps::impl::Envelope zero_sustain(test_sample_rate_hz_envelope);
		zero_sustain.setRatesInSeconds(0.01f, 0.1f, 0.5f, 0.0f);

		// ACT
		envelope.setGate(true);
		zero_sustain.setGate(true);

		// ASSERT
		for (std::uint32_t sample = 0; sample < 9600; ++sample)
			ASSERT_EQ(envelope.advance(), zero_sustain.advance()) << "sample " << sample;
	}
}

// A sustain level above the release silence level is held as given.
TEST(EnvelopeTests, Advance_SustainLevelAboveSilence_IsHeld)
{
	for (const float sustain_level : {std::nextafter(0.001f, 1.0f), 0.002f, 0.5f})
	{
		SCOPED_TRACE(testing::Message() << "sustain " << sustain_level);
		// ARRANGE
		glirps::impl::Envelope envelope(test_sample_rate_hz_envelope);
		envelope.setRatesInSeconds(0.01f, 0.1f, 0.5f, sustain_level);

		// ACT
		envelope.setGate(true);
		float level = 0.0f;
		for (std::uint32_t sample = 0; sample < 9600; ++sample)
			level = envelope.advance();

		// ASSERT
		EXPECT_EQ(level, sustain_level);
	}
}
