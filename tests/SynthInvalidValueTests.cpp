// What the synth does with sound program values outside their stated ranges: it
// rejects the program, or renders finite, bounded output from clamped blocks.

#include "glirps/glirps.hpp"
#include "glirps/glirps_handles.hpp"

#include "SynthApiTestSupport.hpp"

#include <gmock/gmock.h>
#include <gtest/gtest.h>

#include <cmath>
#include <cstdint>
#include <limits>
#include <ostream>
#include <span>
#include <string>
#include <vector>

namespace
{
	using glirps::test_support::frames_per_base_tick;
	using glirps::test_support::makeSegmentTable;
	using glirps::test_support::peakOf;
	using glirps::test_support::TestProgramStorage;

	constexpr float nan_value = std::numeric_limits<float>::quiet_NaN();
	constexpr float infinity = std::numeric_limits<float>::infinity();
	constexpr float huge_value = 1.0e30f;
	constexpr std::int32_t int32_max = std::numeric_limits<std::int32_t>::max();
	constexpr std::int32_t int32_min = std::numeric_limits<std::int32_t>::min();

	// The one-shot releases after this many base ticks.
	constexpr std::uint32_t gate_base_ticks = 5;
	// Long enough for every envelope these tests render to finish.
	constexpr std::uint32_t render_base_ticks = 20;
	// The cutoff range of an emitted block at the test sample rate.
	constexpr float lowest_block_cutoff_hz = 1.0f;
	constexpr float highest_block_cutoff_hz = 0.49f * glirps::test_support::test_sample_rate_hz;
	constexpr float nyquist_hz = 0.5f * glirps::test_support::test_sample_rate_hz;

	// One pulse voice, one-shot.
	void fillProgram(TestProgramStorage& storage)
	{
		storage.program.gate = glirps::GateProgram{.has_release_subtick = true,
			.release_subtick = gate_base_ticks * glirps::subticks_per_base_tick};
		glirps::VoiceProgram voice;
		voice.waveform = glirps::Waveform::pulse;
		glirps::test_support::setVoices(storage, {voice});
	}

	glirps::VoiceProgram& editVoice(TestProgramStorage& storage) { return storage.voice_storage.front(); }

	// The loudest output of the one voice with every block value at the end of
	// its range: both gains at `gain_ceiling`, relative to the nominal source
	// level of about 0.25, with room for the overshoot of the band-limiting.
	constexpr float loudest_peak = 0.5f * glirps::gain_ceiling * glirps::gain_ceiling;

	// One value outside its stated range, set on the program of `fillProgram`.
	struct InvalidValue
	{
		const char* name;
		void (*apply)(TestProgramStorage&);
		glirps::ControlParams params{};
		// What no sample may exceed. A case that leaves both gains in their
		// authored range stays within full scale.
		float peak_bound = glirps::full_scale;
	};

	void PrintTo(const InvalidValue& value, std::ostream* out) { *out << value.name; }

	// Everything one run of a program produces.
	struct ProgramRun
	{
		bool started = false;
		// Rendered before the first `synthEvaluateTick`, so from the values
		// `synthStart` applies.
		std::vector<float> base_samples;
		std::vector<float> samples;
		std::vector<glirps::ParameterBlock> blocks;
		bool completed = false;
	};

	ProgramRun
	runProgram(const glirps::SoundProgram& program, std::uint64_t instance_seed = 0, glirps::ControlParams params = {})
	{
		ProgramRun run;
		const glirps::SynthOwner synth(glirps::synthCreate(1, glirps::max_voices_per_instance).synth);
		glirps::synthConfigure(synth.get(),
			glirps::test_support::test_sample_rate_hz,
			glirps::test_support::test_oversampling_factor);
		const glirps::StartResult result = glirps::synthStart(synth.get(), program, instance_seed, 0, params);
		if (!result)
			return run;
		run.started = true;
		run.base_samples.assign(frames_per_base_tick, 0.0f);
		glirps::synthRender(synth.get(), glirps::shims::toSpan(run.base_samples));

		std::vector<glirps::ParameterBlock> blocks(glirps::synthGetBlocksPerBaseTick(synth.get(), result.instance));
		std::vector<float> output(frames_per_base_tick, 0.0f);
		for (std::uint32_t tick = 0; tick < render_base_ticks; ++tick)
		{
			const std::uint32_t count
				= glirps::synthEvaluateTick(synth.get(), result.instance, glirps::shims::toSpan(blocks));
			for (const glirps::ParameterBlock& block : std::span(blocks).first(count))
			{
				glirps::synthApplyBlock(synth.get(), block);
				run.blocks.push_back(block);
			}
			glirps::synthRender(synth.get(), glirps::shims::toSpan(output));
			run.samples.insert(run.samples.end(), output.begin(), output.end());
		}
		run.completed = glirps::synthIsComplete(synth.get(), result.instance);
		return run;
	}

	bool isWaveform(glirps::Waveform waveform)
	{
		switch (waveform)
		{
		case glirps::Waveform::triangle:
		case glirps::Waveform::sawtooth:
		case glirps::Waveform::pulse:
		case glirps::Waveform::noise:
			return true;
		}
		return false;
	}

	// `testing::AllOf(Ge, Le)` fails for NaN, which compares false to both.
	auto isWithin(float low, float high) { return testing::AllOf(testing::Ge(low), testing::Le(high)); }

	void expectBlocksInRange(std::span<const glirps::ParameterBlock> blocks)
	{
		ASSERT_FALSE(blocks.empty());
		for (const glirps::ParameterBlock& block : blocks)
		{
			ASSERT_THAT(block.cutoff_hz, isWithin(lowest_block_cutoff_hz, highest_block_cutoff_hz));
			ASSERT_THAT(block.resonance_q, isWithin(glirps::resonance_q_floor, glirps::resonance_q_ceiling));
			ASSERT_THAT(block.output_gain, isWithin(glirps::gain_floor, glirps::gain_ceiling));
			for (const glirps::VoiceParameters& voice : std::span(block.voices.data(), block.voice_count))
			{
				ASSERT_TRUE(isWaveform(voice.waveform));
				ASSERT_THAT(voice.frequency_hz, isWithin(glirps::frequency_hz_floor, nyquist_hz));
				ASSERT_THAT(voice.pulse_width, isWithin(glirps::pulse_width_floor, glirps::pulse_width_ceiling));
				ASSERT_THAT(voice.gain, isWithin(glirps::gain_floor, glirps::gain_ceiling));
			}
		}
	}

	void expectSamplesBounded(std::span<const float> samples, float bound)
	{
		for (const float sample : samples)
			ASSERT_THAT(sample, isWithin(-bound, bound));
	}

	class SynthInvalidValueTests : public testing::TestWithParam<InvalidValue>
	{
	};
}

TEST_P(SynthInvalidValueTests, Run_ValueOutOfRange_RendersBoundedOutputFromClampedBlocks)
{
	// ARRANGE
	TestProgramStorage storage;
	fillProgram(storage);
	GetParam().apply(storage);

	// ACT
	const ProgramRun run = runProgram(storage.program, 0, GetParam().params);

	// ASSERT
	ASSERT_TRUE(run.started);
	expectBlocksInRange(run.blocks);
	expectSamplesBounded(run.base_samples, GetParam().peak_bound);
	expectSamplesBounded(run.samples, GetParam().peak_bound);
	EXPECT_TRUE(run.completed);
}

INSTANTIATE_TEST_SUITE_P(Values,
	SynthInvalidValueTests,
	testing::Values(InvalidValue{"ScaleNullWithCount", [](TestProgramStorage& s) { s.program.scale_count = 3; }},
		InvalidValue{"BaseSemitoneMax",
			[](TestProgramStorage& s)
			{
				s.program.base_pitch.semitone = int32_max;
				glirps::test_support::setScale(s, {0, 2, 4});
			}},
		InvalidValue{"BaseSemitoneMin",
			[](TestProgramStorage& s)
			{
				s.program.base_pitch.semitone = int32_min;
				glirps::test_support::setScale(s, {0, 2, 4});
			}},
		InvalidValue{"ScaleExtremesWithoutZero",
			[](TestProgramStorage& s) { glirps::test_support::setScale(s, {int32_min, int32_max}); }},
		InvalidValue{"BaseCentsMax", [](TestProgramStorage& s) { s.program.base_pitch.cents = int32_max; }},
		InvalidValue{"ReleaseNegative", [](TestProgramStorage& s) { editVoice(s).envelope.release_seconds = -0.1f; }},
		InvalidValue{"ReleaseNan", [](TestProgramStorage& s) { editVoice(s).envelope.release_seconds = nan_value; }},
		InvalidValue{"DecayNegative",
			[](TestProgramStorage& s)
			{
				editVoice(s).envelope.decay_seconds = -0.1f;
				editVoice(s).envelope.sustain_level = 0.5f;
			}},
		InvalidValue{"DecayNan",
			[](TestProgramStorage& s)
			{
				editVoice(s).envelope.decay_seconds = nan_value;
				editVoice(s).envelope.sustain_level = 0.5f;
			}},
		InvalidValue{"AttackNegative", [](TestProgramStorage& s) { editVoice(s).envelope.attack_seconds = -0.1f; }},
		InvalidValue{"AttackNan", [](TestProgramStorage& s) { editVoice(s).envelope.attack_seconds = nan_value; }},
		InvalidValue{"SustainNan", [](TestProgramStorage& s) { editVoice(s).envelope.sustain_level = nan_value; }},
		InvalidValue{"SustainHuge", [](TestProgramStorage& s) { editVoice(s).envelope.sustain_level = huge_value; }},
		InvalidValue{"SaturationInfinite", [](TestProgramStorage& s) { s.program.filter.saturation = infinity; }},
		InvalidValue{"SaturationHuge", [](TestProgramStorage& s) { s.program.filter.saturation = huge_value; }},
		InvalidValue{"CutoffNan", [](TestProgramStorage& s) { s.program.filter.cutoff_hz = nan_value; }},
		InvalidValue{"CutoffInfinite", [](TestProgramStorage& s) { s.program.filter.cutoff_hz = infinity; }},
		InvalidValue{"CutoffNegative", [](TestProgramStorage& s) { s.program.filter.cutoff_hz = -huge_value; }},
		InvalidValue{"ResonanceNan", [](TestProgramStorage& s) { s.program.filter.resonance_q = nan_value; }},
		InvalidValue{"ResonanceZero", [](TestProgramStorage& s) { s.program.filter.resonance_q = 0.0f; }},
		InvalidValue{"OutputGainNan", [](TestProgramStorage& s) { s.program.output_gain = nan_value; }},
		InvalidValue{"OutputGainHuge",
			[](TestProgramStorage& s) { s.program.output_gain = huge_value; },
			{},
			loudest_peak},
		InvalidValue{"OutputGainInfiniteTimesZeroMultiplier",
			[](TestProgramStorage& s) { s.program.output_gain = infinity; },
			glirps::ControlParams{.flags = glirps::ControlFlag::gain_multiplier, .gain_multiplier = 0.0f}},
		InvalidValue{"VoiceGainNan", [](TestProgramStorage& s) { editVoice(s).gain = nan_value; }},
		InvalidValue{"VoiceGainHuge", [](TestProgramStorage& s) { editVoice(s).gain = huge_value; }, {}, loudest_peak},
		InvalidValue{"PulseWidthNan", [](TestProgramStorage& s) { editVoice(s).pulse_width = nan_value; }},
		InvalidValue{"PulseWidthHuge", [](TestProgramStorage& s) { editVoice(s).pulse_width = huge_value; }},
		InvalidValue{"PulseWidthNanWithDeltaTable",
			[](TestProgramStorage& s)
			{
				editVoice(s).pulse_width = nan_value;
				editVoice(s).tables.has_pulse_width_delta = true;
				editVoice(s).tables.pulse_width_delta = glirps::test_support::makeFloatTable(s, {0.1f});
			}},
		// Two finite tables whose values leave the float range in cents, with
        // opposite signs, so their sum is NaN.
		InvalidValue{"OpposingInfinitePitchCents",
			[](TestProgramStorage& s)
			{
				constexpr float float_max = std::numeric_limits<float>::max();
				editVoice(s).tables.has_pitch_slide = true;
				editVoice(s).tables.pitch_slide = glirps::test_support::makeFloatTable(s, {float_max});
				editVoice(s).tables.has_pitch_offset = true;
				editVoice(s).tables.pitch_offset = glirps::test_support::makeFloatTable(s, {-float_max});
			}},
		InvalidValue{"WaveformNotAnEnumerator",
			[](TestProgramStorage& s) { editVoice(s).waveform = static_cast<glirps::Waveform>(99); }},
		InvalidValue{"WaveformTableValueNotAnEnumerator",
			[](TestProgramStorage& s)
			{
				editVoice(s).tables.has_waveform = true;
				editVoice(s).tables.waveform
					= glirps::test_support::makeWaveformTable(s, {static_cast<glirps::Waveform>(-1)});
			}}),
	[](const testing::TestParamInfo<InvalidValue>& info) { return std::string(info.param.name); });

TEST(SynthInvalidProgramTests, Start_VoicesNullWithCount_FailsWithInvalidProgram)
{
	// ARRANGE
	glirps::SoundProgram program;
	program.voice_count = 1;
	const glirps::SynthOwner synth(glirps::synthCreate(1, glirps::max_voices_per_instance).synth);

	// ACT
	const glirps::StartResult result = glirps::synthStart(synth.get(), program, 0);

	// ASSERT
	ASSERT_FALSE(result);
	EXPECT_EQ(result.error, glirps::StartError::invalid_program);
}

TEST(SynthInvalidProgramTests, Start_ScaleNullWithCount_PlaysAsWithoutScale)
{
	// ARRANGE
	TestProgramStorage storage;
	fillProgram(storage);
	const ProgramRun unscaled = runProgram(storage.program, 1);
	storage.program.scale_count = 3;

	// ACT
	const ProgramRun run = runProgram(storage.program, 1);

	// ASSERT
	ASSERT_TRUE(run.started);
	EXPECT_EQ(run.samples, unscaled.samples);
}

TEST(SynthInvalidProgramTests, Start_ValuesOutOfRange_RendersBaseValuesAsTheClampedOnes)
{
	// ARRANGE
	TestProgramStorage clamped_storage;
	fillProgram(clamped_storage);
	clamped_storage.program.output_gain = glirps::gain_ceiling;
	clamped_storage.program.filter.cutoff_hz = highest_block_cutoff_hz;
	clamped_storage.program.filter.resonance_q = glirps::resonance_q_ceiling;
	editVoice(clamped_storage).gain = glirps::gain_floor + 0.5f;
	editVoice(clamped_storage).pulse_width = glirps::pulse_width_floor;
	TestProgramStorage storage;
	fillProgram(storage);
	storage.program.output_gain = huge_value;
	storage.program.filter.cutoff_hz = huge_value;
	storage.program.filter.resonance_q = huge_value;
	editVoice(storage).gain = 0.5f;
	editVoice(storage).pulse_width = -huge_value;
	const ProgramRun expected = runProgram(clamped_storage.program);

	// ACT
	const ProgramRun run = runProgram(storage.program);

	// ASSERT
	ASSERT_TRUE(run.started);
	EXPECT_GT(peakOf(run.base_samples), 0.0f);
	EXPECT_EQ(run.base_samples, expected.base_samples);
}

TEST(SynthInvalidProgramTests, Start_EnvelopeBelowRange_SoundsAsTheLowerEnds)
{
	// ARRANGE
	TestProgramStorage clamped_storage;
	fillProgram(clamped_storage);
	editVoice(clamped_storage).envelope = glirps::EnvelopeSpec{.attack_seconds = 0.002f,
		.decay_seconds = 0.006f,
		.sustain_level = 0.5f,
		.release_seconds = 0.006f};
	TestProgramStorage storage;
	fillProgram(storage);
	editVoice(storage).envelope = glirps::EnvelopeSpec{.attack_seconds = 0.0f,
		.decay_seconds = -1.0f,
		.sustain_level = 0.5f,
		.release_seconds = -1.0f};
	const ProgramRun expected = runProgram(clamped_storage.program);

	// ACT
	const ProgramRun run = runProgram(storage.program);

	// ASSERT
	ASSERT_TRUE(run.started);
	EXPECT_GT(peakOf(run.samples), 0.0f);
	EXPECT_EQ(run.samples, expected.samples);
	EXPECT_TRUE(run.completed);
}

TEST(SynthInvalidProgramTests, Start_EnvelopeAboveRange_SoundsAsTheUpperEnds)
{
	// ARRANGE
	TestProgramStorage clamped_storage;
	fillProgram(clamped_storage);
	editVoice(clamped_storage).envelope = glirps::EnvelopeSpec{.attack_seconds = 8.0f,
		.decay_seconds = 24.0f,
		.sustain_level = 1.0f,
		.release_seconds = 24.0f};
	TestProgramStorage storage;
	fillProgram(storage);
	editVoice(storage).envelope = glirps::EnvelopeSpec{.attack_seconds = infinity,
		.decay_seconds = infinity,
		.sustain_level = 2.0f,
		.release_seconds = infinity};
	const ProgramRun expected = runProgram(clamped_storage.program);

	// ACT
	const ProgramRun run = runProgram(storage.program);

	// ASSERT
	ASSERT_TRUE(run.started);
	EXPECT_GT(peakOf(run.samples), 0.0f);
	EXPECT_EQ(run.samples, expected.samples);
}

TEST(SynthInvalidProgramTests, Start_SaturationOutOfRange_SoundsAsTheNearestRangeEnd)
{
	// ARRANGE
	TestProgramStorage clamped_storage;
	fillProgram(clamped_storage);
	clamped_storage.program.filter.cutoff_hz = 1000.0f;
	clamped_storage.program.filter.saturation = 1.0f;
	TestProgramStorage storage;
	fillProgram(storage);
	storage.program.filter.cutoff_hz = 1000.0f;
	storage.program.filter.saturation = 5.0f;
	const ProgramRun expected = runProgram(clamped_storage.program);

	// ACT
	const ProgramRun run = runProgram(storage.program);

	// ASSERT
	ASSERT_TRUE(run.started);
	EXPECT_EQ(run.samples, expected.samples);
}
