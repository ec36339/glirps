#include "impl/Envelope.hpp"

#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>

// Compares each running segment of the envelope with its exact curve, at the
// generation rates of 48 kHz output at 1x, 4x, and 16x oversampling.
namespace
{
	constexpr std::array<std::uint32_t, 3> generation_rates_hz{48000, 192000, 768000};

	// A hundredth of one of the reference chip's 255 envelope steps.
	constexpr double allowed_level_error = 0.01 / 255.0;

	// How many samples apart levels are compared. A segment's last running
	// sample is compared as well.
	constexpr std::uint64_t compare_interval = 997;

	// The longest durations of a sound program, the shortest, and one between.
	constexpr std::array<float, 3> attack_durations_seconds{0.002f, 1.0f, 8.0f};
	constexpr std::array<float, 2> short_durations_seconds{0.006f, 1.0f};
	constexpr float longest_duration_seconds = 24.0f;

	// Sustain levels near the release silence level and near full, and
	// between. Above about 0.9901, the decay ends with its first sample.
	constexpr std::array<float, 6> decay_sustain_levels{0.0f, 0.0011f, 0.5f, 0.9f, 0.99f, 0.995f};
	constexpr std::array<float, 4> longest_decay_sustain_levels{0.0f, 0.0011f, 0.9f, 0.99f};
	constexpr std::array<float, 5> release_sustain_levels{0.0011f, 0.5f, 0.9f, 0.99f, 1.0f};
	constexpr std::array<float, 3> longest_release_sustain_levels{0.0011f, 0.5f, 1.0f};

	// What a segment is expected to do: its exact level `n` samples in, and
	// the sample it ends with.
	template<typename Curve, typename Finished>
	void expectSegment(glirps::impl::Envelope& envelope, double end_samples, Curve exact_level, Finished finished)
	{
		// Rounding can move the end by a sample, and by a few more over many
		// millions of samples.
		const double allowed_end_error = std::max(2.0, end_samples * 1.0e-5);
		const auto limit = static_cast<std::uint64_t>(end_samples + allowed_end_error) + 1;

		double worst_level_error = 0.0;
		float previous_level = 0.0f;
		std::uint64_t n = 1;
		for (; n <= limit; ++n)
		{
			const float level = envelope.advance();
			if (finished(level))
				break;
			if (n % compare_interval == 0)
				worst_level_error = std::max(worst_level_error, std::fabs(level - exact_level(n)));
			previous_level = level;
		}

		ASSERT_LE(n, limit) << "The segment did not end in time";
		if (n > 1)
			worst_level_error = std::max(worst_level_error, std::fabs(previous_level - exact_level(n - 1)));
		EXPECT_LE(worst_level_error, allowed_level_error);
		EXPECT_NEAR(static_cast<double>(n), end_samples, allowed_end_error);
	}

	void expectAccurateAttack(std::uint32_t rate_hz, float attack_seconds)
	{
		SCOPED_TRACE(testing::Message() << "attack " << attack_seconds << " s at " << rate_hz << " Hz");
		glirps::impl::Envelope envelope(rate_hz);
		envelope.setRatesInSeconds(attack_seconds, 0.006f, 0.006f, 0.5f);
		envelope.setGate(true);

		const double span = static_cast<double>(attack_seconds) * rate_hz;
		const auto crossing = static_cast<double>(glirps::impl::attack_crossing_level);
		expectSegment(
			envelope,
			std::ceil(span / crossing),
			[&](std::uint64_t n) { return crossing * static_cast<double>(n) / span; },
			[](float level) { return level >= 1.0f; });
	}

	void expectAccurateDecay(std::uint32_t rate_hz, float decay_seconds, float sustain_level)
	{
		SCOPED_TRACE(
			testing::Message() << "decay " << decay_seconds << " s to " << sustain_level << " at " << rate_hz << " Hz");
		glirps::impl::Envelope envelope(rate_hz);
		envelope.setRatesInSeconds(0.002f, decay_seconds, 0.006f, sustain_level);
		envelope.setGate(true);
		while (envelope.advance() < 1.0f)
		{
		}

		const double span = static_cast<double>(decay_seconds) * rate_hz;
		const auto sustain = static_cast<double>(sustain_level);
		// A decay to silence falls to the release silence level; any other
		// comes within `decay_proximity` of the sustain level.
		const double ratio = sustain_level <= 0.0f
			? static_cast<double>(glirps::impl::release_silence_level)
			: static_cast<double>(glirps::impl::decay_proximity) * sustain / (1.0 - sustain);
		expectSegment(
			envelope,
			ratio >= 1.0 ? 1.0 : std::ceil(span),
			[&](std::uint64_t n)
			{ return sustain + ((1.0 - sustain) * std::pow(ratio, static_cast<double>(n) / span)); },
			[sustain_level](float level) { return level == sustain_level; });
	}

	void expectAccurateSidDecay(std::uint32_t rate_hz, float decay_seconds, float sustain_level)
	{
		SCOPED_TRACE(testing::Message() << "SID-rate decay " << decay_seconds << " s to " << sustain_level << " at "
										<< rate_hz << " Hz");
		glirps::impl::Envelope envelope(rate_hz);
		envelope.setBehavior({.sid_decay_rate = true});
		envelope.setRatesInSeconds(0.002f, decay_seconds, 0.006f, sustain_level);
		envelope.setGate(true);
		while (envelope.advance() < 1.0f)
		{
		}

		// At a fixed rate, from full level to the silence level in the decay
		// time, until the level reaches the sustain level.
		const double span = static_cast<double>(decay_seconds) * rate_hz;
		const auto silence = static_cast<double>(glirps::impl::release_silence_level);
		const double target = sustain_level <= 0.0f ? silence : static_cast<double>(sustain_level);
		const double end = std::log(1.0 / target) / std::log(1.0 / silence) * span;
		expectSegment(
			envelope,
			sustain_level >= 1.0f ? 1.0 : std::ceil(end),
			[&](std::uint64_t n) { return std::pow(silence, static_cast<double>(n) / span); },
			[sustain_level](float level) { return level == sustain_level; });
	}

	void expectAccurateRelease(std::uint32_t rate_hz, float release_seconds, float sustain_level)
	{
		SCOPED_TRACE(testing::Message() << "release " << release_seconds << " s from " << sustain_level << " at "
										<< rate_hz << " Hz");
		glirps::impl::Envelope envelope(rate_hz);
		envelope.setRatesInSeconds(0.002f, 0.006f, release_seconds, sustain_level);
		envelope.setGate(true);
		// Long enough for the attack and the decay to end.
		float level = 0.0f;
		for (std::uint32_t sample = 0; sample < rate_hz / 10; ++sample)
			level = envelope.advance();
		ASSERT_EQ(level, sustain_level);
		envelope.setGate(false);

		// The release time is the time from full level to the silence level,
		// so from a lower sustain level the release ends sooner.
		const double span = static_cast<double>(release_seconds) * rate_hz;
		const auto sustain = static_cast<double>(sustain_level);
		const auto silence = static_cast<double>(glirps::impl::release_silence_level);
		expectSegment(
			envelope,
			std::ceil(span * std::log(sustain / silence) / std::log(1.0 / silence)),
			[&](std::uint64_t n) { return sustain * std::pow(silence, static_cast<double>(n) / span); },
			[](float released) { return released == 0.0f; });
		EXPECT_TRUE(envelope.isComplete());
	}
}

TEST(EnvelopeAccuracyTests, Attack_FollowsTheExactCurve)
{
	for (const std::uint32_t rate_hz : generation_rates_hz)
		for (const float attack_seconds : attack_durations_seconds)
			expectAccurateAttack(rate_hz, attack_seconds);
}

TEST(EnvelopeAccuracyTests, Decay_FollowsTheExactCurve)
{
	for (const std::uint32_t rate_hz : generation_rates_hz)
		for (const float decay_seconds : short_durations_seconds)
			for (const float sustain_level : decay_sustain_levels)
				expectAccurateDecay(rate_hz, decay_seconds, sustain_level);
}

TEST(EnvelopeAccuracyTests, Decay_LongestDuration_FollowsTheExactCurve)
{
	for (const std::uint32_t rate_hz : generation_rates_hz)
		for (const float sustain_level : longest_decay_sustain_levels)
			expectAccurateDecay(rate_hz, longest_duration_seconds, sustain_level);
}

TEST(EnvelopeAccuracyTests, SidDecay_FollowsTheExactCurve)
{
	for (const std::uint32_t rate_hz : generation_rates_hz)
		for (const float decay_seconds : short_durations_seconds)
			for (const float sustain_level : decay_sustain_levels)
				expectAccurateSidDecay(rate_hz, decay_seconds, sustain_level);
}

TEST(EnvelopeAccuracyTests, Release_FollowsTheExactCurve)
{
	for (const std::uint32_t rate_hz : generation_rates_hz)
		for (const float release_seconds : short_durations_seconds)
			for (const float sustain_level : release_sustain_levels)
				expectAccurateRelease(rate_hz, release_seconds, sustain_level);
}

TEST(EnvelopeAccuracyTests, Release_LongestDuration_FollowsTheExactCurve)
{
	for (const std::uint32_t rate_hz : generation_rates_hz)
		for (const float sustain_level : longest_release_sustain_levels)
			expectAccurateRelease(rate_hz, longest_duration_seconds, sustain_level);
}

// A preset index and its durations in seconds give the same envelope.
TEST(EnvelopeAccuracyTests, SetRates_MatchesSetRatesInSecondsOfThePreset)
{
	for (const std::uint32_t rate_hz : generation_rates_hz)
		for (std::uint32_t index = 0; index < glirps::impl::envelope_rate_preset_count; ++index)
		{
			SCOPED_TRACE(testing::Message() << "preset " << index << " at " << rate_hz << " Hz");
			// ARRANGE
			const glirps::impl::EnvelopeRateEntry& preset = glirps::impl::envelope_rate_presets.at(index);
			glirps::impl::Envelope by_index(rate_hz);
			ASSERT_TRUE(by_index.setRates(index, index, index, 0.5f));
			glirps::impl::Envelope by_seconds(rate_hz);
			by_seconds.setRatesInSeconds(preset.attack_seconds, preset.decay_seconds, preset.release_seconds, 0.5f);

			// ACT and ASSERT
			for (const bool gate_on : {true, false})
			{
				by_index.setGate(gate_on);
				by_seconds.setGate(gate_on);
				for (std::uint32_t sample = 0; sample < rate_hz; ++sample)
					ASSERT_EQ(by_index.advance(), by_seconds.advance()) << "sample " << sample;
			}
		}
}
