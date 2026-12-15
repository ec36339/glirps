#include "impl/Synth.hpp"

#include "glirps/StartError.hpp"
#include "glirps/constants.hpp"

#include "SoundProgramTestSupport.hpp"

#include <gmock/gmock.h>
#include <gtest/gtest.h>

#include <cmath>
#include <cstdint>
#include <functional>
#include <limits>
#include <optional>
#include <span>
#include <vector>

namespace
{
	using glirps::KeyTrackingSource;
	using glirps::Segment;
	using glirps::ValueRange;
	using glirps::test_support::makeSegmentTable;
	using glirps::test_support::TestProgramStorage;

	constexpr std::uint32_t test_sample_rate_hz = 48000;
	constexpr std::uint32_t base_tick = glirps::subticks_per_base_tick;
	// The authored cutoff of `makeProgram`, well inside the cutoff range.
	constexpr float authored_cutoff_hz = 1000.0f;
	// One octave, in semitones.
	constexpr std::int32_t octave = 12;

	// A sustained program of `voice_count` triangle voices at `semitone`,
	// with the authored cutoff above and no tables.
	glirps::SoundProgram&
	makeProgram(TestProgramStorage& storage, std::int32_t semitone = 36, std::uint32_t voice_count = 1)
	{
		storage.program.base_pitch = glirps::Pitch{.semitone = semitone, .cents = 0};
		storage.program.filter.cutoff_hz = authored_cutoff_hz;
		glirps::VoiceProgram voice;
		voice.waveform = glirps::Waveform::triangle;
		glirps::test_support::setVoices(storage, std::vector<glirps::VoiceProgram>(voice_count, voice));
		return storage.program;
	}

	// The cutoff of every block over `base_ticks` base ticks, starting with
	// `params`, and applying `update` before each tick when given.
	std::vector<float> cutoffs(const glirps::SoundProgram& program,
		std::uint32_t base_ticks,
		glirps::ControlParams params = {},
		const std::function<std::optional<glirps::ControlParams>(std::uint32_t)>& update = {})
	{
		glirps::impl::Synth synth(1, glirps::max_voices_per_instance);
		synth.configure(test_sample_rate_hz);
		synth.setGritScale(0.0f);
		auto handle = synth.start(program, 0, 0, params);
		if (!handle)
			return {};
		std::vector<float> values;
		std::vector<glirps::ParameterBlock> blocks(program.grit.tick_multiplier);
		for (std::uint32_t tick = 0; tick < base_ticks; ++tick)
		{
			if (update)
			{
				if (const auto next = update(tick))
					synth.updateControlParams(*handle, *next);
			}
			const std::uint32_t count = synth.evaluateTick(*handle, blocks);
			for (const glirps::ParameterBlock& block : std::span(blocks).first(count))
				values.push_back(block.cutoff_hz);
		}
		return values;
	}

	// The error `start` reports for `program`, or `std::nullopt` if it
	// accepts it.
	std::optional<glirps::StartError> startError(const glirps::SoundProgram& program)
	{
		glirps::impl::Synth synth(1, glirps::max_voices_per_instance);
		synth.configure(test_sample_rate_hz);
		const auto handle = synth.start(program, 0);
		if (handle)
			return std::nullopt;
		return handle.error();
	}

	// One fixed `std::int32_t` table value.
	ValueRange<std::int32_t> fixedSemitones(std::int32_t value) { return {.min = value, .max = value}; }
}

// The amount and the reference pitch

TEST(SynthKeyTrackingTests, EvaluateTick_AmountZero_KeepsCutoffExactly)
{
	// ARRANGE: two octaves above the reference, but no tracking.
	TestProgramStorage storage;
	auto& program = makeProgram(storage, 36 + (2 * octave));

	// ACT
	const auto values = cutoffs(program, 3);

	// ASSERT
	EXPECT_THAT(values, testing::Each(authored_cutoff_hz));
}

TEST(SynthKeyTrackingTests, EvaluateTick_FullAmountOctaveAboveReference_DoublesCutoff)
{
	// ARRANGE
	TestProgramStorage storage;
	auto& program = makeProgram(storage, 36 + octave);
	program.filter.key_tracking.amount = 1.0f;

	// ACT
	const auto values = cutoffs(program, 3);

	// ASSERT
	EXPECT_THAT(values, testing::Each(testing::FloatEq(2.0f * authored_cutoff_hz)));
}

TEST(SynthKeyTrackingTests, EvaluateTick_AtReference_KeepsCutoff)
{
	// ARRANGE: the default reference is C-3, the default base pitch.
	TestProgramStorage storage;
	auto& program = makeProgram(storage);
	program.filter.key_tracking.amount = 1.0f;

	// ACT
	const auto values = cutoffs(program, 2);

	// ASSERT
	EXPECT_THAT(values, testing::Each(testing::FloatEq(authored_cutoff_hz)));
}

TEST(SynthKeyTrackingTests, EvaluateTick_HalfAndNegativeAmounts_ScaleTheOctaves)
{
	// ARRANGE: one octave above the reference.
	TestProgramStorage half_storage;
	auto& half = makeProgram(half_storage, 36 + octave);
	half.filter.key_tracking.amount = 0.5f;
	TestProgramStorage negative_storage;
	auto& negative = makeProgram(negative_storage, 36 + octave);
	negative.filter.key_tracking.amount = -1.0f;

	// ACT
	const auto half_values = cutoffs(half, 1);
	const auto negative_values = cutoffs(negative, 1);

	// ASSERT: half an octave up, and one octave down.
	ASSERT_EQ(half_values.size(), 1U);
	ASSERT_EQ(negative_values.size(), 1U);
	EXPECT_FLOAT_EQ(half_values.front(), authored_cutoff_hz * std::sqrt(2.0f));
	EXPECT_FLOAT_EQ(negative_values.front(), 0.5f * authored_cutoff_hz);
}

TEST(SynthKeyTrackingTests, EvaluateTick_ReferenceWithCents_TracksFractionalSemitones)
{
	// ARRANGE: the reference is 600 cents, half an octave, below the pitch,
	// and the base pitch has cents of its own that the reference matches.
	TestProgramStorage storage;
	auto& program = makeProgram(storage);
	program.base_pitch.cents = 25;
	program.filter.key_tracking.amount = 1.0f;
	program.filter.key_tracking.reference_pitch = glirps::Pitch{.semitone = 30, .cents = 25};

	// ACT
	const auto values = cutoffs(program, 1);

	// ASSERT
	ASSERT_EQ(values.size(), 1U);
	EXPECT_FLOAT_EQ(values.front(), authored_cutoff_hz * std::sqrt(2.0f));
}

// What the cutoff follows

TEST(SynthKeyTrackingTests, EvaluateTick_LivePitchControl_MovesTrackedCutoff)
{
	// ARRANGE: the live pitch rises by an octave before the second tick.
	TestProgramStorage storage;
	auto& program = makeProgram(storage);
	program.filter.key_tracking.amount = 1.0f;
	const glirps::ControlParams octave_up{.flags = glirps::ControlFlag::pitch_cents, .pitch_cents = 1200.0f};

	// ACT
	const auto values = cutoffs(program,
		3,
		{},
		[&](std::uint32_t tick) { return tick == 1 ? std::optional(octave_up) : std::nullopt; });

	// ASSERT
	EXPECT_THAT(values,
		testing::ElementsAre(testing::FloatEq(authored_cutoff_hz),
			testing::FloatEq(2.0f * authored_cutoff_hz),
			testing::FloatEq(2.0f * authored_cutoff_hz)));
}

TEST(SynthKeyTrackingTests, EvaluateTick_CutoffTable_ScaledEachTickWithoutCompounding)
{
	// ARRANGE: a cutoff table of 1000 Hz and then 500 Hz held, one octave
	// above the reference.
	TestProgramStorage storage;
	auto& program = makeProgram(storage, 36 + octave);
	program.filter.key_tracking.amount = 1.0f;
	program.filter.tables.cutoff = makeSegmentTable<float>(storage,
		{Segment{.start_subtick = 0, .first_value = 0, .value_count = 2, .interval_subticks = base_tick}},
		{ValueRange<float>{.min = 1000.0f, .max = 1000.0f}, ValueRange<float>{.min = 500.0f, .max = 500.0f}});
	program.filter.tables.cutoff.enabled = true;

	// ACT
	const auto values = cutoffs(program, 4);

	// ASSERT
	EXPECT_THAT(values, testing::ElementsAre(2000.0f, 1000.0f, 1000.0f, 1000.0f));
}

TEST(SynthKeyTrackingTests, EvaluateTick_VoiceSource_FollowsArpeggioInSameTick)
{
	// ARRANGE: voice 1 alternates between its base pitch and an octave up
	// every base tick. Voice 0 holds still. The cutoff follows voice 1.
	TestProgramStorage storage;
	auto& program = makeProgram(storage, 36, 2);
	program.filter.key_tracking.amount = 1.0f;
	program.filter.key_tracking.source = KeyTrackingSource::voice;
	program.filter.key_tracking.voice = 1;
	glirps::VoiceTables& tables = storage.voice_storage.at(1).tables;
	tables.arpeggio = makeSegmentTable<std::int32_t>(storage,
		{Segment{.start_subtick = 0, .first_value = 0, .value_count = 2, .interval_subticks = base_tick}},
		{fixedSemitones(0), fixedSemitones(octave)},
		0);
	tables.arpeggio.enabled = true;

	// ACT
	const auto values = cutoffs(program, 4);

	// ASSERT: no lag, the cutoff moves in the tick the pitch does.
	EXPECT_THAT(values,
		testing::ElementsAre(testing::FloatEq(authored_cutoff_hz),
			testing::FloatEq(2.0f * authored_cutoff_hz),
			testing::FloatEq(authored_cutoff_hz),
			testing::FloatEq(2.0f * authored_cutoff_hz)));
}

TEST(SynthKeyTrackingTests, EvaluateTick_VoiceSource_FollowsThatVoicesLivePitch)
{
	// ARRANGE: voice 1's own live pitch is an octave up, voice 0's is not.
	TestProgramStorage storage;
	auto& program = makeProgram(storage, 36, 2);
	program.filter.key_tracking.amount = 1.0f;
	program.filter.key_tracking.source = KeyTrackingSource::voice;
	program.filter.key_tracking.voice = 1;
	glirps::ControlParams params;
	params.voices.at(1) = glirps::VoiceControl{.flags = glirps::VoiceControlFlag::pitch_cents, .pitch_cents = 1200.0f};

	// ACT
	const auto values = cutoffs(program, 2, params);

	// ASSERT
	EXPECT_THAT(values, testing::Each(testing::FloatEq(2.0f * authored_cutoff_hz)));
}

TEST(SynthKeyTrackingTests, EvaluateTick_BasePitchSource_IgnoresVoiceTables)
{
	// ARRANGE: the voice's arpeggio jumps an octave, but the cutoff follows
	// the base pitch.
	TestProgramStorage storage;
	auto& program = makeProgram(storage);
	program.filter.key_tracking.amount = 1.0f;
	glirps::VoiceTables& tables = storage.voice_storage.at(0).tables;
	tables.arpeggio = makeSegmentTable<std::int32_t>(storage,
		{Segment{.start_subtick = 0, .first_value = 0, .value_count = 1, .interval_subticks = base_tick}},
		{fixedSemitones(octave)});
	tables.arpeggio.enabled = true;

	// ACT
	const auto values = cutoffs(program, 2);

	// ASSERT
	EXPECT_THAT(values, testing::Each(testing::FloatEq(authored_cutoff_hz)));
}

// Limits and overrides

TEST(SynthKeyTrackingTests, EvaluateTick_LiveCutoff_ReplacesTrackedCutoff)
{
	// ARRANGE
	TestProgramStorage storage;
	auto& program = makeProgram(storage, 36 + octave);
	program.filter.key_tracking.amount = 1.0f;
	const glirps::ControlParams live_cutoff{.flags = glirps::ControlFlag::cutoff_hz, .cutoff_hz = 3000.0f};

	// ACT
	const auto values = cutoffs(program, 2, live_cutoff);

	// ASSERT
	EXPECT_THAT(values, testing::Each(3000.0f));
}

TEST(SynthKeyTrackingTests, EvaluateTick_TrackedBeyondCeiling_Clamped)
{
	// ARRANGE: four octaves above 15 kHz is far above the cutoff ceiling,
	// and four below 15 Hz far below the floor.
	TestProgramStorage high_storage;
	auto& high = makeProgram(high_storage, 36 + (4 * octave));
	high.filter.cutoff_hz = 15000.0f;
	high.filter.key_tracking.amount = 1.0f;
	TestProgramStorage huge_storage;
	auto& huge = makeProgram(huge_storage, 36 + octave);
	huge.filter.key_tracking.amount = std::numeric_limits<float>::max();
	TestProgramStorage tiny_storage;
	auto& tiny = makeProgram(tiny_storage, 36 + octave);
	tiny.filter.key_tracking.amount = -std::numeric_limits<float>::max();

	// ACT
	const auto high_values = cutoffs(high, 1);
	const auto huge_values = cutoffs(huge, 1);
	const auto tiny_values = cutoffs(tiny, 1);

	// ASSERT: the ceiling at 48 kHz is 0.49 times the sample rate, and an
	// infinite or zero factor still clamps to a finite cutoff.
	const float ceiling = 0.49f * static_cast<float>(test_sample_rate_hz);
	ASSERT_EQ(high_values.size(), 1U);
	ASSERT_EQ(huge_values.size(), 1U);
	ASSERT_EQ(tiny_values.size(), 1U);
	EXPECT_FLOAT_EQ(high_values.front(), ceiling);
	EXPECT_FLOAT_EQ(huge_values.front(), ceiling);
	EXPECT_FLOAT_EQ(tiny_values.front(), 1.0f);
}

// `start` validation

TEST(SynthKeyTrackingTests, Start_InvalidKeyTracking_RejectedAsInvalidProgram)
{
	// ARRANGE
	const std::vector<std::function<void(glirps::FilterKeyTracking&)>> cases{
		[](glirps::FilterKeyTracking& tracking) { tracking.amount = std::numeric_limits<float>::quiet_NaN(); },
		[](glirps::FilterKeyTracking& tracking) { tracking.amount = std::numeric_limits<float>::infinity(); },
		[](glirps::FilterKeyTracking& tracking)
		{
			tracking.source = KeyTrackingSource::voice;
			tracking.voice = 2;
		},
		[](glirps::FilterKeyTracking& tracking) { tracking.source = static_cast<KeyTrackingSource>(2); },
	};

	// ACT
	std::vector<std::optional<glirps::StartError>> errors;
	for (const auto& make_invalid : cases)
	{
		TestProgramStorage storage;
		auto& program = makeProgram(storage, 36, 2);
		make_invalid(program.filter.key_tracking);
		errors.push_back(startError(program));
	}

	// ASSERT
	ASSERT_EQ(errors.size(), cases.size());
	EXPECT_THAT(errors, testing::Each(testing::Optional(glirps::StartError::invalid_program)));
}

TEST(SynthKeyTrackingTests, Start_ValidKeyTracking_Accepted)
{
	// ARRANGE: the last voice as source, with a large finite amount.
	TestProgramStorage storage;
	auto& program = makeProgram(storage, 36, 2);
	program.filter.key_tracking
		= glirps::FilterKeyTracking{.amount = -8.0f, .source = KeyTrackingSource::voice, .voice = 1};

	// ACT
	const auto error = startError(program);

	// ASSERT
	EXPECT_EQ(error, std::nullopt);
}
