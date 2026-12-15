#include "LegacyEnvelope.hpp"
#include "impl/Envelope.hpp"

#include <gtest/gtest.h>

#include <cstdint>
#include <string>
#include <vector>

// `release_from_sustain_level` and `snap_sustain_changes` restore the envelope
// of GLIRPS 0.2 bit for bit, alone or with the rate counter delay, and with
// `RaisedSustain::sid_fall` its former sustain no-rise behavior.
namespace
{
	using glirps::RaisedSustain;

	struct CompatibilityCase
	{
		std::uint32_t sample_rate_hz;
		bool rate_counter_delay;
		bool sid_fall;
	};

	class EnvelopeCompatibilityTests : public testing::TestWithParam<CompatibilityCase>
	{
	};

	std::string caseName(const testing::TestParamInfo<CompatibilityCase>& info)
	{
		return std::to_string(info.param.sample_rate_hz) + (info.param.rate_counter_delay ? "_Delay" : "_NoDelay")
			+ (info.param.sid_fall ? "_SidFall" : "_Rise");
	}

	struct Rates
	{
		float attack_seconds;
		float decay_seconds;
		float release_seconds;
		float sustain_level;
	};

	// One change to an envelope, at a time in milliseconds: new rates, or a
	// gate change.
	struct Event
	{
		std::uint32_t millisecond;
		bool is_gate;
		bool gate_on;
		Rates rates;
	};

	Event rates(std::uint32_t millisecond, Rates values)
	{
		return Event{.millisecond = millisecond, .is_gate = false, .gate_on = false, .rates = values};
	}

	Event gate(std::uint32_t millisecond, bool on)
	{
		return Event{.millisecond = millisecond, .is_gate = true, .gate_on = on, .rates = {}};
	}

	// Notes that close their gate in each phase, with sustain levels of 0, at
	// and just above silence, and in between, and live changes that lower and
	// raise the sustain level in decay and sustain.
	std::vector<Event> scenario()
	{
		return {
			// A pluck to 0, gated off during its decay.
			rates(0, {.attack_seconds = 0.002f, .decay_seconds = 0.3f, .release_seconds = 0.2f, .sustain_level = 0.0f}),
			gate(0, true),
			gate(100, false),
			// Gated off during the attack.
			rates(400, {.attack_seconds = 0.1f, .decay_seconds = 0.1f, .release_seconds = 0.1f, .sustain_level = 0.5f}),
			gate(400, true),
			gate(450, false),
			// A sustain at silence, and one just above it.
			rates(700,
				{.attack_seconds = 0.002f, .decay_seconds = 0.05f, .release_seconds = 0.1f, .sustain_level = 0.001f}),
			gate(700, true),
			gate(800, false),
			rates(900,
				{.attack_seconds = 0.002f, .decay_seconds = 0.05f, .release_seconds = 0.1f, .sustain_level = 0.0015f}),
			gate(900, true),
			gate(1000, false),
			// Live changes: lowered and raised in decay and in sustain.
			rates(1500,
				{.attack_seconds = 0.01f, .decay_seconds = 0.2f, .release_seconds = 0.3f, .sustain_level = 0.6f}),
			gate(1500, true),
			rates(1550,
				{.attack_seconds = 0.01f, .decay_seconds = 0.2f, .release_seconds = 0.3f, .sustain_level = 0.3f}),
			rates(1600,
				{.attack_seconds = 0.01f, .decay_seconds = 0.2f, .release_seconds = 0.3f, .sustain_level = 0.9f}),
			rates(2200,
				{.attack_seconds = 0.01f, .decay_seconds = 0.2f, .release_seconds = 0.3f, .sustain_level = 0.4f}),
			rates(2600,
				{.attack_seconds = 0.01f, .decay_seconds = 0.1f, .release_seconds = 0.3f, .sustain_level = 0.8f}),
			rates(2900,
				{.attack_seconds = 0.01f, .decay_seconds = 0.1f, .release_seconds = 0.3f, .sustain_level = 0.2f}),
			gate(3200, false),
			// A full sustain, released.
			rates(3800,
				{.attack_seconds = 0.02f, .decay_seconds = 0.1f, .release_seconds = 0.2f, .sustain_level = 1.0f}),
			gate(3800, true),
			gate(4000, false),
		};
	}

	constexpr std::uint32_t scenario_milliseconds = 4500;

	// Renders the scenario on an envelope with the interface of either kind.
	template<typename Envelope>
	std::vector<float> render(Envelope& envelope, std::uint32_t sample_rate_hz)
	{
		const std::uint64_t total = static_cast<std::uint64_t>(sample_rate_hz) * scenario_milliseconds / 1000;
		const std::vector<Event> events = scenario();
		auto next = events.begin();
		std::vector<float> levels;
		levels.reserve(total);
		for (std::uint64_t frame = 0; frame < total; ++frame)
		{
			while (
				next != events.end() && static_cast<std::uint64_t>(next->millisecond) * sample_rate_hz / 1000 == frame)
			{
				if (next->is_gate)
					envelope.setGate(next->gate_on);
				else
					envelope.setRatesInSeconds(next->rates.attack_seconds,
						next->rates.decay_seconds,
						next->rates.release_seconds,
						next->rates.sustain_level);
				++next;
			}
			levels.push_back(envelope.advance());
		}
		return levels;
	}

	std::vector<float> renderLegacy(const CompatibilityCase& test_case)
	{
		glirps::test::legacy::Envelope envelope(test_case.sample_rate_hz);
		envelope.setRateCounterDelay(test_case.rate_counter_delay);
		envelope.setSustainNoRise(test_case.sid_fall);
		return render(envelope, test_case.sample_rate_hz);
	}

	// The index of the first level that differs, or the size if none does.
	std::size_t firstDifference(const std::vector<float>& a, const std::vector<float>& b)
	{
		std::size_t i = 0;
		while (i < a.size() && i < b.size() && a.at(i) == b.at(i))
			++i;
		return i;
	}
}

// Both compatibility flags together reproduce the former envelope.
TEST_P(EnvelopeCompatibilityTests, BothFlags_MatchFormerEnvelopeBitForBit)
{
	// ARRANGE
	const CompatibilityCase test_case = GetParam();
	glirps::impl::Envelope envelope(test_case.sample_rate_hz);
	envelope.setBehavior({.rate_counter_delay = test_case.rate_counter_delay,
		.raised_sustain = test_case.sid_fall ? RaisedSustain::sid_fall : RaisedSustain::rise,
		.snap_sustain_changes = true,
		.release_from_sustain_level = true});

	// ACT
	const std::vector<float> levels = render(envelope, test_case.sample_rate_hz);
	const std::vector<float> former = renderLegacy(test_case);

	// ASSERT
	ASSERT_EQ(levels.size(), former.size());
	EXPECT_EQ(firstDifference(levels, former), levels.size());
}

// Without them, the scenario sounds different: the flags are what restores it.
TEST_P(EnvelopeCompatibilityTests, NoFlags_DifferFromFormerEnvelope)
{
	// ARRANGE
	const CompatibilityCase test_case = GetParam();
	glirps::impl::Envelope envelope(test_case.sample_rate_hz);
	envelope.setBehavior({.rate_counter_delay = test_case.rate_counter_delay,
		.raised_sustain = test_case.sid_fall ? RaisedSustain::sid_fall : RaisedSustain::rise});

	// ACT
	const std::vector<float> levels = render(envelope, test_case.sample_rate_hz);
	const std::vector<float> former = renderLegacy(test_case);

	// ASSERT
	EXPECT_NE(levels, former);
}

INSTANTIATE_TEST_SUITE_P(EnvelopeCompatibility,
	EnvelopeCompatibilityTests,
	testing::Values(CompatibilityCase{.sample_rate_hz = 48000, .rate_counter_delay = false, .sid_fall = false},
		CompatibilityCase{.sample_rate_hz = 48000, .rate_counter_delay = false, .sid_fall = true},
		CompatibilityCase{.sample_rate_hz = 44100, .rate_counter_delay = true, .sid_fall = false},
		CompatibilityCase{.sample_rate_hz = 768000, .rate_counter_delay = true, .sid_fall = true}),
	caseName);
