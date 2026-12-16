#include "impl/Synth.hpp"

#include "glirps/ControlParams.hpp"
#include "glirps/Lfo.hpp"
#include "glirps/StartError.hpp"
#include "glirps/constants.hpp"
#include "glirps/frequency.hpp"

#include "SoundProgramTestSupport.hpp"

#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <concepts>
#include <cstdint>
#include <functional>
#include <limits>
#include <optional>
#include <span>
#include <string>
#include <vector>

// The LFOs of `VoiceLfos` and `FilterLfos`, read from the parameter blocks
// that `evaluateTick` emits, with the grit scale at 0 so nothing is quantized.
namespace
{
	using glirps::Lfo;
	using glirps::LfoShape;
	using glirps::test_support::TestProgramStorage;

	constexpr std::uint32_t test_sample_rate_hz = 48000;
	// At 12.5 Hz a cycle is four base ticks, so the ticks sample it at
	// fractions 0, 0.25, 0.5 and 0.75 at a tick multiplier of 1.
	constexpr float quarter_cycle_hz = 12.5f;
	constexpr std::int32_t base_semitone = 36;
	constexpr float base_gain = 0.5f;
	constexpr float base_pulse_width = 0.5f;
	constexpr float base_cutoff_hz = 1000.0f;
	constexpr float cents_tolerance = 0.01f;
	constexpr float tolerance = 1.0e-5f;

	// One sustained triangle voice at C-3, with the base gain and pulse width
	// above, a lowpass filter at the base cutoff, and the given tick
	// multiplier.
	glirps::SoundProgram& makeProgram(TestProgramStorage& storage, std::uint32_t tick_multiplier = 1)
	{
		storage.program.base_pitch = glirps::Pitch{.semitone = base_semitone, .cents = 0};
		storage.program.grit.tick_multiplier = tick_multiplier;
		storage.program.filter.cutoff_hz = base_cutoff_hz;
		glirps::VoiceProgram voice;
		voice.waveform = glirps::Waveform::triangle;
		voice.gain = base_gain;
		voice.pulse_width = base_pulse_width;
		glirps::test_support::setVoices(storage, {voice});
		return storage.program;
	}

	glirps::VoiceProgram& editVoice(TestProgramStorage& storage) { return storage.voice_storage.front(); }

	// An enabled LFO at `quarter_cycle_hz`.
	Lfo makeLfo(LfoShape shape, float depth)
	{
		return Lfo{.enabled = true, .shape = shape, .hz = quarter_cycle_hz, .depth = depth};
	}

	// Starts `program` with `seed` and returns what `read` takes from every
	// block over `base_ticks` base ticks, after `control` if given. Empty if
	// `start` fails.
	template<std::invocable<const glirps::ParameterBlock&> Read>
	std::vector<float> run(const glirps::SoundProgram& program,
		std::uint32_t base_ticks,
		const Read& read,
		std::uint64_t seed = 0,
		const std::optional<glirps::ControlParams>& control = std::nullopt)
	{
		glirps::impl::Synth synth(1, glirps::max_voices_per_instance);
		synth.configure(test_sample_rate_hz);
		synth.setGritScale(0.0f);
		auto handle = synth.start(program, seed);
		if (!handle)
			return {};
		if (control)
			synth.updateControlParams(*handle, *control);
		std::vector<float> values;
		std::vector<glirps::ParameterBlock> blocks(program.grit.tick_multiplier);
		for (std::uint32_t tick = 0; tick < base_ticks; ++tick)
		{
			const std::uint32_t count = synth.evaluateTick(*handle, blocks);
			for (const glirps::ParameterBlock& block : std::span(blocks).first(count))
				values.push_back(read(block));
		}
		return values;
	}

	// Voice 0's pitch in cents from the base pitch.
	float readCents(const glirps::ParameterBlock& block)
	{
		const float base_hz = glirps::frequencyHertz(base_semitone, 0.0f);
		return 1200.0f * std::log2(block.voices.front().frequency_hz / base_hz);
	}

	float readGain(const glirps::ParameterBlock& block) { return block.voices.front().gain; }

	float readPulseWidth(const glirps::ParameterBlock& block) { return block.voices.front().pulse_width; }

	float readCutoff(const glirps::ParameterBlock& block) { return block.cutoff_hz; }

	void expectNear(const std::vector<float>& actual, const std::vector<float>& expected, float within)
	{
		ASSERT_EQ(actual.size(), expected.size());
		for (std::size_t i = 0; i < actual.size(); ++i)
			EXPECT_NEAR(actual.at(i), expected.at(i), within) << "at block " << i;
	}

	// Whether `start` accepts `program`.
	bool starts(const glirps::SoundProgram& program)
	{
		glirps::impl::Synth synth(1, glirps::max_voices_per_instance);
		synth.configure(test_sample_rate_hz);
		const auto handle = synth.start(program, 0);
		return handle.has_value();
	}

	struct ShapeCase
	{
		LfoShape shape;
		// The shape at fractions 0, 0.25, 0.5 and 0.75 of a cycle.
		std::vector<float> quarters;
	};

	class SynthLfoShapeTests : public testing::TestWithParam<ShapeCase>
	{
	};

	std::string shapeName(const testing::TestParamInfo<ShapeCase>& info)
	{
		const std::array<std::string, 4> names = {"Sine", "Triangle", "Square", "Saw"};
		return names.at(static_cast<std::size_t>(info.param.shape));
	}
}

// Shapes

// Each shape starts its cycle where `LfoShape` says, and repeats it.
TEST_P(SynthLfoShapeTests, EvaluateTick_PitchLfo_FollowsTheShape)
{
	// ARRANGE
	TestProgramStorage storage;
	const glirps::SoundProgram& program = makeProgram(storage);
	editVoice(storage).lfos.pitch_offset = makeLfo(GetParam().shape, 1.0f);
	std::vector<float> expected;
	for (int cycle = 0; cycle < 2; ++cycle)
		for (const float value : GetParam().quarters)
			expected.push_back(value * 100.0f);

	// ACT
	const std::vector<float> cents = run(program, 8, readCents);

	// ASSERT
	expectNear(cents, expected, cents_tolerance);
}

INSTANTIATE_TEST_SUITE_P(Shapes,
	SynthLfoShapeTests,
	testing::Values(ShapeCase{.shape = LfoShape::sine, .quarters = {0.0f, 1.0f, 0.0f, -1.0f}},
		ShapeCase{.shape = LfoShape::triangle, .quarters = {0.0f, 1.0f, 0.0f, -1.0f}},
		ShapeCase{.shape = LfoShape::square, .quarters = {1.0f, 1.0f, -1.0f, -1.0f}},
		ShapeCase{.shape = LfoShape::saw, .quarters = {-1.0f, -0.5f, 0.0f, 0.5f}}),
	shapeName);

// A negative depth turns the rising saw into a falling one.
TEST(SynthLfoTests, EvaluateTick_SawNegativeDepth_Falls)
{
	// ARRANGE
	TestProgramStorage storage;
	const glirps::SoundProgram& program = makeProgram(storage);
	editVoice(storage).lfos.pitch_offset = makeLfo(LfoShape::saw, -1.0f);

	// ACT
	const std::vector<float> cents = run(program, 4, readCents);

	// ASSERT
	expectNear(cents, {100.0f, 50.0f, 0.0f, -50.0f}, cents_tolerance);
}

// `phase` is where the cycle starts: a sine a quarter in starts at its peak.
TEST(SynthLfoTests, EvaluateTick_Phase_StartsTheCycleThere)
{
	// ARRANGE
	TestProgramStorage storage;
	const glirps::SoundProgram& program = makeProgram(storage);
	Lfo lfo = makeLfo(LfoShape::sine, 1.0f);
	lfo.phase = 0.25f;
	editVoice(storage).lfos.pitch_offset = lfo;

	// ACT
	const std::vector<float> cents = run(program, 4, readCents);

	// ASSERT
	expectNear(cents, {100.0f, 0.0f, -100.0f, 0.0f}, cents_tolerance);
}

// A rate that is not a whole number of ticks per cycle keeps its frequency:
// the phase comes from the time, so it does not drift.
TEST(SynthLfoTests, EvaluateTick_RateNotAWholeNumberOfTicks_KeepsItsFrequency)
{
	// ARRANGE
	TestProgramStorage storage;
	const glirps::SoundProgram& program = makeProgram(storage);
	Lfo lfo = makeLfo(LfoShape::saw, 1.0f);
	// 66 2/3 base ticks per cycle.
	lfo.hz = 0.75f;
	editVoice(storage).lfos.pitch_offset = lfo;

	// ACT
	const std::vector<float> cents = run(program, 201, readCents);

	// ASSERT: half way through the second cycle after 2 seconds, and back at
	// the start of a cycle after 4.
	EXPECT_NEAR(cents.at(100), 0.0f, cents_tolerance);
	EXPECT_NEAR(cents.at(200), -100.0f, cents_tolerance);
}

// Delay and fade-in

// The LFO is silent until its delay ends, then starts its cycle and ramps its
// depth in over the fade-in.
TEST(SynthLfoTests, EvaluateTick_DelayAndFadeIn_StartLateAndRampIn)
{
	// ARRANGE
	TestProgramStorage storage;
	const glirps::SoundProgram& program = makeProgram(storage);
	Lfo lfo = makeLfo(LfoShape::square, 1.0f);
	lfo.delay_subticks = 2 * glirps::subticks_per_base_tick;
	lfo.fade_in_subticks = 4 * glirps::subticks_per_base_tick;
	editVoice(storage).lfos.pitch_offset = lfo;

	// ACT
	const std::vector<float> cents = run(program, 8, readCents);

	// ASSERT
	expectNear(cents, {0.0f, 0.0f, 0.0f, 25.0f, -50.0f, -75.0f, 100.0f, 100.0f}, cents_tolerance);
}

// The delay and the fade-in are in subticks, so they last as long at any tick
// multiplier, and the LFO is sampled once per effective tick.
TEST(SynthLfoTests, EvaluateTick_TickMultiplier_SamplesEveryEffectiveTick)
{
	// ARRANGE
	TestProgramStorage storage;
	const glirps::SoundProgram& program = makeProgram(storage, 2);
	Lfo lfo = makeLfo(LfoShape::saw, 1.0f);
	lfo.delay_subticks = glirps::subticks_per_base_tick;
	editVoice(storage).lfos.pitch_offset = lfo;

	// ACT
	const std::vector<float> cents = run(program, 5, readCents);

	// ASSERT
	expectNear(cents, {0.0f, 0.0f, -100.0f, -75.0f, -50.0f, -25.0f, 0.0f, 25.0f, 50.0f, 75.0f}, cents_tolerance);
}

// A voice's LFOs count from the voice's start, as its tables do.
TEST(SynthLfoTests, EvaluateTick_VoiceStartsLate_LfoCountsFromItsStart)
{
	// ARRANGE
	TestProgramStorage storage;
	const glirps::SoundProgram& program = makeProgram(storage);
	editVoice(storage).start_subtick = 2 * glirps::subticks_per_base_tick;
	editVoice(storage).lfos.pitch_offset = makeLfo(LfoShape::saw, 1.0f);

	// ACT
	const std::vector<float> cents = run(program, 6, readCents);

	// ASSERT
	expectNear(std::vector<float>(cents.begin() + 2, cents.end()), {-100.0f, -50.0f, 0.0f, 50.0f}, cents_tolerance);
}

// Random

// A random LFO holds one value per cycle, from -1 to 1, drawn from the seed.
TEST(SynthLfoTests, EvaluateTick_Random_HoldsOneSeededValuePerCycle)
{
	// ARRANGE
	TestProgramStorage storage;
	const glirps::SoundProgram& program = makeProgram(storage);
	editVoice(storage).lfos.pitch_offset = makeLfo(LfoShape::random, 1.0f);

	// ACT
	const std::vector<float> first = run(program, 40, readCents, 7);
	const std::vector<float> again = run(program, 40, readCents, 7);
	const std::vector<float> other = run(program, 40, readCents, 8);

	// ASSERT
	ASSERT_EQ(first.size(), 40u);
	EXPECT_EQ(first, again);
	EXPECT_NE(first, other);
	std::vector<float> per_cycle;
	for (std::size_t i = 0; i < first.size(); i += 4)
	{
		for (std::size_t j = 1; j < 4; ++j)
			EXPECT_EQ(first.at(i + j), first.at(i)) << "in the cycle at block " << i;
		EXPECT_LE(std::fabs(first.at(i)), 100.0f + cents_tolerance);
		per_cycle.push_back(first.at(i));
	}
	std::ranges::sort(per_cycle);
	EXPECT_EQ(std::ranges::adjacent_find(per_cycle), per_cycle.end());
}

// A random LFO draws from seeds of its own, so adding one changes no random
// table value.
TEST(SynthLfoTests, EvaluateTick_RandomLfo_LeavesRandomTableValuesAlone)
{
	// ARRANGE
	TestProgramStorage storage;
	glirps::SoundProgram& program = makeProgram(storage);
	editVoice(storage).tables.gain = glirps::test_support::makeFloatTable(storage,
		{0.0f, 0.0f, 0.0f, 0.0f},
		0,
		1,
		{glirps::ValueRange<float>{.min = 0.1f, .max = 0.9f},
			glirps::ValueRange<float>{.min = 0.1f, .max = 0.9f},
			glirps::ValueRange<float>{.min = 0.1f, .max = 0.9f},
			glirps::ValueRange<float>{.min = 0.1f, .max = 0.9f}});
	editVoice(storage).tables.gain.enabled = true;
	const std::vector<float> without = run(program, 4, readGain, 3);
	editVoice(storage).lfos.pitch_offset = makeLfo(LfoShape::random, 1.0f);
	program.filter.lfos.cutoff = makeLfo(LfoShape::random, 1.0f);

	// ACT
	const std::vector<float> with = run(program, 4, readGain, 3);

	// ASSERT
	EXPECT_EQ(with, without);
}

// How each target combines

// The pitch LFO adds to the `pitch_offset` table.
TEST(SynthLfoTests, EvaluateTick_PitchLfo_AddsToThePitchOffsetTable)
{
	// ARRANGE
	TestProgramStorage storage;
	const glirps::SoundProgram& program = makeProgram(storage);
	editVoice(storage).tables.pitch_offset = glirps::test_support::makeFloatTable(storage, {2.0f});
	editVoice(storage).tables.pitch_offset.enabled = true;
	editVoice(storage).lfos.pitch_offset = makeLfo(LfoShape::square, 1.0f);

	// ACT
	const std::vector<float> cents = run(program, 4, readCents);

	// ASSERT
	expectNear(cents, {300.0f, 300.0f, 100.0f, 100.0f}, cents_tolerance);
}

// The pulse width LFO adds to the pulse width, which is then clamped to
// `[0, 1]`.
TEST(SynthLfoTests, EvaluateTick_PulseWidthLfo_AddsThenClamps)
{
	// ARRANGE
	TestProgramStorage storage;
	const glirps::SoundProgram& program = makeProgram(storage);
	editVoice(storage).pulse_width = 0.8f;
	editVoice(storage).lfos.pulse_width = makeLfo(LfoShape::square, 0.4f);

	// ACT
	const std::vector<float> widths = run(program, 4, readPulseWidth);

	// ASSERT
	expectNear(widths, {glirps::pulse_width_ceiling, glirps::pulse_width_ceiling, 0.4f, 0.4f}, tolerance);
}

// The pulse width LFO is not added up by a `pulse_width_delta` table: the
// table adds to its own running value, and the LFO goes on top of it.
TEST(SynthLfoTests, EvaluateTick_PulseWidthLfoWithDeltaTable_IsNotAddedUp)
{
	// ARRANGE
	TestProgramStorage storage;
	const glirps::SoundProgram& program = makeProgram(storage);
	editVoice(storage).tables.pulse_width_delta = glirps::test_support::makeFloatTable(storage, {0.01f});
	editVoice(storage).tables.pulse_width_delta.enabled = true;
	editVoice(storage).lfos.pulse_width = makeLfo(LfoShape::square, 0.2f);

	// ACT
	const std::vector<float> widths = run(program, 8, readPulseWidth);

	// ASSERT
	expectNear(widths, {0.71f, 0.72f, 0.33f, 0.34f, 0.75f, 0.76f, 0.37f, 0.38f}, tolerance);
}

// The gain LFO dips the gain below its value by up to the depth, and never
// raises it.
TEST(SynthLfoTests, EvaluateTick_GainLfo_OnlyDipsBelowTheGain)
{
	// ARRANGE
	TestProgramStorage storage;
	const glirps::SoundProgram& program = makeProgram(storage);
	editVoice(storage).lfos.gain = makeLfo(LfoShape::sine, 0.5f);

	// ACT
	const std::vector<float> gains = run(program, 4, readGain);

	// ASSERT: the factor is 1 - 0.5 * (value + 1) / 2.
	expectNear(gains, {base_gain * 0.75f, base_gain * 0.5f, base_gain * 0.75f, base_gain}, tolerance);
}

// The cutoff LFO multiplies the cutoff by its depth in octaves.
TEST(SynthLfoTests, EvaluateTick_CutoffLfo_MultipliesInOctaves)
{
	// ARRANGE
	TestProgramStorage storage;
	glirps::SoundProgram& program = makeProgram(storage);
	program.filter.lfos.cutoff = makeLfo(LfoShape::square, 1.0f);

	// ACT
	const std::vector<float> cutoffs = run(program, 4, readCutoff);

	// ASSERT
	expectNear(cutoffs, {2000.0f, 2000.0f, 500.0f, 500.0f}, 0.01f);
}

// The cutoff LFO wobbles around a live cutoff override.
TEST(SynthLfoTests, EvaluateTick_CutoffLfoWithOverride_WobblesAroundTheOverride)
{
	// ARRANGE
	TestProgramStorage storage;
	glirps::SoundProgram& program = makeProgram(storage);
	program.filter.lfos.cutoff = makeLfo(LfoShape::square, 1.0f);
	glirps::ControlParams control;
	control.flags = glirps::ControlFlag::cutoff_hz;
	control.cutoff_hz = 3000.0f;

	// ACT
	const std::vector<float> cutoffs = run(program, 4, readCutoff, 0, control);

	// ASSERT
	expectNear(cutoffs, {6000.0f, 6000.0f, 1500.0f, 1500.0f}, 0.01f);
}

// A disabled LFO changes nothing, whatever its other fields hold.
TEST(SynthLfoTests, EvaluateTick_DisabledLfo_ChangesNothing)
{
	// ARRANGE
	TestProgramStorage storage;
	const glirps::SoundProgram& program = makeProgram(storage);
	const std::vector<float> plain = run(program, 4, readCents);
	Lfo lfo = makeLfo(LfoShape::square, 1.0f);
	lfo.enabled = false;
	lfo.hz = std::numeric_limits<float>::quiet_NaN();
	editVoice(storage).lfos.pitch_offset = lfo;

	// ACT
	const std::vector<float> cents = run(program, 4, readCents);

	// ASSERT
	EXPECT_EQ(cents, plain);
}

// Validation

// `start` rejects an enabled LFO with a field out of range, on any target.
TEST(SynthLfoTests, Start_InvalidLfo_IsRejected)
{
	const std::vector<std::function<void(Lfo&)>> breakers = {
		[](Lfo& lfo) { lfo.shape = static_cast<LfoShape>(5); },
		[](Lfo& lfo) { lfo.hz = 0.0f; },
		[](Lfo& lfo) { lfo.hz = -1.0f; },
		[](Lfo& lfo) { lfo.hz = std::numeric_limits<float>::quiet_NaN(); },
		[](Lfo& lfo) { lfo.hz = std::numeric_limits<float>::infinity(); },
		[](Lfo& lfo) { lfo.phase = 1.0f; },
		[](Lfo& lfo) { lfo.phase = -0.1f; },
		[](Lfo& lfo) { lfo.phase = std::numeric_limits<float>::quiet_NaN(); },
		[](Lfo& lfo) { lfo.depth = std::numeric_limits<float>::quiet_NaN(); },
		[](Lfo& lfo) { lfo.depth = std::numeric_limits<float>::infinity(); },
	};
	const std::vector<std::function<Lfo&(TestProgramStorage&)>> targets = {
		[](TestProgramStorage& storage) -> Lfo& { return editVoice(storage).lfos.pitch_offset; },
		[](TestProgramStorage& storage) -> Lfo& { return editVoice(storage).lfos.pulse_width; },
		[](TestProgramStorage& storage) -> Lfo& { return editVoice(storage).lfos.gain; },
		[](TestProgramStorage& storage) -> Lfo& { return storage.program.filter.lfos.cutoff; },
	};
	for (std::size_t t = 0; t < targets.size(); ++t)
	{
		for (std::size_t b = 0; b < breakers.size(); ++b)
		{
			SCOPED_TRACE("target " + std::to_string(t) + ", case " + std::to_string(b));
			TestProgramStorage storage;
			const glirps::SoundProgram& program = makeProgram(storage);
			Lfo& lfo = targets.at(t)(storage);
			lfo = makeLfo(LfoShape::sine, 0.5f);
			ASSERT_TRUE(starts(program));
			breakers.at(b)(lfo);
			EXPECT_FALSE(starts(program));
		}
	}
}

// The gain LFO's depth is a fraction from 0 to 1.
TEST(SynthLfoTests, Start_GainDepthOutsideZeroToOne_IsRejected)
{
	for (const float depth : {-0.1f, 1.1f})
	{
		SCOPED_TRACE(depth);
		TestProgramStorage storage;
		const glirps::SoundProgram& program = makeProgram(storage);
		editVoice(storage).lfos.gain = makeLfo(LfoShape::sine, depth);
		EXPECT_FALSE(starts(program));
	}
	for (const float depth : {0.0f, 1.0f})
	{
		SCOPED_TRACE(depth);
		TestProgramStorage storage;
		const glirps::SoundProgram& program = makeProgram(storage);
		editVoice(storage).lfos.gain = makeLfo(LfoShape::sine, depth);
		EXPECT_TRUE(starts(program));
	}
}
