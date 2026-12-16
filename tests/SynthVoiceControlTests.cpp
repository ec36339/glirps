#include "glirps/glirps.hpp"
#include "glirps/glirps_handles.hpp"

#include "SoundProgramTestSupport.hpp"
#include "SynthApiTestSupport.hpp"

#include <gtest/gtest.h>

#include <cstddef>
#include <cstdint>
#include <limits>
#include <span>
#include <vector>

// Headless integration tests for the shared filter overrides and the
// per-voice controls of `ControlParams` in `glirps/glirps.hpp`, observed in
// the blocks `synthEvaluateTick` emits and in rendered output.
using glirps::test_support::frames_per_base_tick;
using glirps::test_support::makeSustainedProgram;
using glirps::test_support::peakOf;
using glirps::test_support::test_oversampling_factor;
using glirps::test_support::test_sample_rate_hz;

namespace
{
	// A configured synth with grit off, so block values are not quantized,
	// and one started, gated sustained instance of `program`.
	class StartedInstance
	{
	public:
		explicit StartedInstance(const glirps::SoundProgram& program,
			glirps::ControlParams initial = {},
			glirps::OutputStageMode output_stage = glirps::test_support::getTestOutputStage())
			: owner_(glirps::synthCreate(1, 4).synth)
		{
			glirps::synthSetParameter(owner_.get(), glirps::parameters::output_stage, output_stage);
			glirps::synthConfigure(owner_.get(), test_sample_rate_hz, test_oversampling_factor);
			glirps::synthSetGritScale(owner_.get(), 0.0f);
			instance_ = glirps::synthStart(owner_.get(), program, 0, 0, initial).instance;
			glirps::synthSetGate(owner_.get(), instance_, true);
		}

		[[nodiscard]] glirps::SynthHandle synth() const { return owner_.get(); }
		[[nodiscard]] glirps::ChipInstanceHandle instance() const { return instance_; }

		void update(const glirps::ControlParams& params) const
		{
			glirps::synthUpdateControlParams(owner_.get(), instance_, params);
		}

		// Evaluates one base tick and returns its first block.
		[[nodiscard]] glirps::ParameterBlock nextBlock() const
		{
			std::vector<glirps::ParameterBlock> blocks(glirps::synthGetBlocksPerBaseTick(owner_.get(), instance_));
			const std::uint32_t written
				= glirps::synthEvaluateTick(owner_.get(), instance_, glirps::shims::toSpan(blocks));
			EXPECT_GT(written, 0u);
			return blocks.front();
		}

	private:
		glirps::SynthOwner owner_;
		glirps::ChipInstanceHandle instance_;
	};

	// A sustained program of `count` identical voices.
	[[nodiscard]] glirps::SoundProgram makeVoicesProgram(glirps::test_support::TestProgramStorage& storage,
		std::size_t count)
	{
		glirps::SoundProgram program = makeSustainedProgram(storage);
		glirps::test_support::setVoices(storage, program, std::vector(count, storage.voice_storage.front()));
		return program;
	}

	// `ControlParams` carrying `control` for voice `index` alone.
	[[nodiscard]] glirps::ControlParams voiceParams(std::size_t index, const glirps::VoiceControl& control)
	{
		glirps::ControlParams params;
		params.voices.at(index) = control;
		return params;
	}

	// Renders one base tick without evaluating a block, so the output comes
	// from the base block `synthStart` applied, and returns its peak.
	[[nodiscard]] float renderBaseBlockPeak(glirps::SynthHandle synth)
	{
		std::vector<float> output(frames_per_base_tick);
		glirps::synthRender(synth, glirps::shims::toSpan(output));
		return peakOf(output);
	}

	[[nodiscard]] bool sameModes(const glirps::FilterModeSet& a, const glirps::FilterModeSet& b)
	{
		return a.lowpass == b.lowpass && a.bandpass == b.bandpass && a.highpass == b.highpass && a.notch == b.notch;
	}
}

// A flagged `resonance_q` replaces the authored resonance; a reset restores it.
TEST(SynthVoiceControlTests, UpdateControlParams_ResonanceOverrideThenReset_OverridesThenRestores)
{
	// ARRANGE
	glirps::test_support::TestProgramStorage storage;
	glirps::SoundProgram program = makeSustainedProgram(storage);
	program.filter.resonance_q = 1.5f;
	const StartedInstance sound(program);

	// ACT
	const float authored = sound.nextBlock().resonance_q;
	sound.update(glirps::ControlParams{.flags = glirps::ControlFlag::resonance_q, .resonance_q = 6.0f});
	const float overridden = sound.nextBlock().resonance_q;
	sound.update(glirps::ControlParams{.reset_flags = glirps::ControlFlag::resonance_q});
	const float restored = sound.nextBlock().resonance_q;

	// ASSERT
	EXPECT_FLOAT_EQ(authored, 1.5f);
	EXPECT_FLOAT_EQ(overridden, 6.0f);
	EXPECT_FLOAT_EQ(restored, 1.5f);
}

// The resonance override holds against a resonance table, which keeps
// running underneath: a reset returns the table's current value.
TEST(SynthVoiceControlTests, UpdateControlParams_ResonanceOverrideOverTable_HoldsThenReturnsToTable)
{
	// ARRANGE
	glirps::test_support::TestProgramStorage storage;
	glirps::SoundProgram program = makeSustainedProgram(storage);
	program.filter.tables.resonance = glirps::test_support::makeFloatTable(storage, {1.0f, 2.0f, 3.0f, 4.0f});
	program.filter.tables.resonance.enabled = true;
	const StartedInstance sound(program);
	sound.update(glirps::ControlParams{.flags = glirps::ControlFlag::resonance_q, .resonance_q = 10.0f});

	// ACT
	const float first = sound.nextBlock().resonance_q;
	const float second = sound.nextBlock().resonance_q;
	sound.update(glirps::ControlParams{.reset_flags = glirps::ControlFlag::resonance_q});
	const float after_reset = sound.nextBlock().resonance_q;

	// ASSERT: the table reached its third value while overridden.
	EXPECT_FLOAT_EQ(first, 10.0f);
	EXPECT_FLOAT_EQ(second, 10.0f);
	EXPECT_FLOAT_EQ(after_reset, 3.0f);
}

// A flagged resonance outside the legal range is clamped like an authored one.
TEST(SynthVoiceControlTests, UpdateControlParams_ResonanceOutOfRange_IsClamped)
{
	// ARRANGE
	glirps::test_support::TestProgramStorage storage;
	const glirps::SoundProgram program = makeSustainedProgram(storage);
	const StartedInstance sound(program);

	// ACT
	sound.update(glirps::ControlParams{.flags = glirps::ControlFlag::resonance_q, .resonance_q = 1000.0f});
	const float high = sound.nextBlock().resonance_q;
	sound.update(glirps::ControlParams{.flags = glirps::ControlFlag::resonance_q, .resonance_q = 0.0f});
	const float low = sound.nextBlock().resonance_q;

	// ASSERT
	EXPECT_FLOAT_EQ(high, glirps::resonance_q_ceiling);
	EXPECT_FLOAT_EQ(low, glirps::resonance_q_floor);
}

// A flagged non-finite resonance is ignored, keeping the current override.
TEST(SynthVoiceControlTests, UpdateControlParams_NonFiniteResonance_IsIgnored)
{
	// ARRANGE
	glirps::test_support::TestProgramStorage storage;
	const glirps::SoundProgram program = makeSustainedProgram(storage);
	const StartedInstance sound(program);
	sound.update(glirps::ControlParams{.flags = glirps::ControlFlag::resonance_q, .resonance_q = 5.0f});

	// ACT
	sound.update(glirps::ControlParams{.flags = glirps::ControlFlag::resonance_q,
		.resonance_q = std::numeric_limits<float>::quiet_NaN()});

	// ASSERT
	EXPECT_FLOAT_EQ(sound.nextBlock().resonance_q, 5.0f);
}

// A flagged `filter_modes` replaces the authored modes; a reset restores them.
TEST(SynthVoiceControlTests, UpdateControlParams_FilterModesOverrideThenReset_OverridesThenRestores)
{
	// ARRANGE
	glirps::test_support::TestProgramStorage storage;
	glirps::SoundProgram program = makeSustainedProgram(storage);
	program.filter.modes = glirps::FilterModeSet{.lowpass = true};
	const StartedInstance sound(program);
	const glirps::FilterModeSet override{.lowpass = false, .highpass = true, .notch = true};

	// ACT
	const glirps::FilterModeSet authored = sound.nextBlock().filter_modes;
	sound.update(glirps::ControlParams{.flags = glirps::ControlFlag::filter_modes, .filter_modes = override});
	const glirps::FilterModeSet overridden = sound.nextBlock().filter_modes;
	sound.update(glirps::ControlParams{.reset_flags = glirps::ControlFlag::filter_modes});
	const glirps::FilterModeSet restored = sound.nextBlock().filter_modes;

	// ASSERT
	EXPECT_TRUE(sameModes(authored, program.filter.modes));
	EXPECT_TRUE(sameModes(overridden, override));
	EXPECT_TRUE(sameModes(restored, program.filter.modes));
}

// A field named in both `flags` and `reset_flags` resets.
TEST(SynthVoiceControlTests, UpdateControlParams_FlaggedAndReset_Resets)
{
	// ARRANGE
	glirps::test_support::TestProgramStorage storage;
	glirps::SoundProgram program = makeSustainedProgram(storage);
	program.filter.resonance_q = 1.5f;
	const StartedInstance sound(program);
	sound.update(glirps::ControlParams{.flags = glirps::ControlFlag::resonance_q | glirps::ControlFlag::filter_modes,
		.resonance_q = 6.0f,
		.filter_modes = glirps::FilterModeSet{.lowpass = false, .bandpass = true}});

	// ACT
	sound.update(glirps::ControlParams{.flags = glirps::ControlFlag::resonance_q | glirps::ControlFlag::filter_modes,
		.reset_flags = glirps::ControlFlag::resonance_q | glirps::ControlFlag::filter_modes,
		.resonance_q = 8.0f,
		.filter_modes = glirps::FilterModeSet{.lowpass = false, .notch = true}});
	const glirps::ParameterBlock block = sound.nextBlock();

	// ASSERT
	EXPECT_FLOAT_EQ(block.resonance_q, 1.5f);
	EXPECT_TRUE(sameModes(block.filter_modes, program.filter.modes));
}

// `synthStart` applies the shared overrides from the first evaluated block
// and ignores `reset_flags`.
TEST(SynthVoiceControlTests, Start_FilterOverrides_AppliedAndResetFlagsIgnored)
{
	// ARRANGE
	glirps::test_support::TestProgramStorage storage;
	const glirps::SoundProgram program = makeSustainedProgram(storage);
	const glirps::FilterModeSet override{.lowpass = false, .highpass = true};

	// ACT
	const StartedInstance sound(program,
		glirps::ControlParams{.flags = glirps::ControlFlag::resonance_q | glirps::ControlFlag::filter_modes,
			.reset_flags = glirps::ControlFlag::resonance_q | glirps::ControlFlag::filter_modes,
			.resonance_q = 4.0f,
			.filter_modes = override});
	const glirps::ParameterBlock block = sound.nextBlock();

	// ASSERT
	EXPECT_FLOAT_EQ(block.resonance_q, 4.0f);
	EXPECT_TRUE(sameModes(block.filter_modes, override));
}

// A reused slot does not inherit the previous instance's overrides.
TEST(SynthVoiceControlTests, Start_ReusedSlot_StartsWithoutPreviousOverrides)
{
	// ARRANGE
	glirps::test_support::TestProgramStorage storage;
	glirps::SoundProgram program = makeSustainedProgram(storage);
	program.filter.resonance_q = 1.5f;
	const glirps::SynthOwner owner(glirps::synthCreate(1, 4).synth);
	glirps::synthConfigure(owner.get(), test_sample_rate_hz, test_oversampling_factor);
	glirps::synthSetGritScale(owner.get(), 0.0f);
	const glirps::ChipInstanceHandle first = glirps::synthStart(owner.get(), program, 0).instance;
	glirps::synthUpdateControlParams(owner.get(),
		first,
		glirps::ControlParams{.flags = glirps::ControlFlag::resonance_q | glirps::ControlFlag::filter_modes,
			.resonance_q = 9.0f,
			.filter_modes = glirps::FilterModeSet{.lowpass = false}});
	glirps::synthRelease(owner.get(), first);
	// `render` retires the released slot before `start` may reuse it.
	std::vector<float> output(glirps::test_support::frames_per_base_tick);
	glirps::synthRender(owner.get(), glirps::shims::toSpan(output));

	// ACT
	const glirps::ChipInstanceHandle second = glirps::synthStart(owner.get(), program, 0).instance;
	ASSERT_FALSE(second.isNull());
	ASSERT_EQ(second.getSlot().get(), first.getSlot().get());
	std::vector<glirps::ParameterBlock> blocks(glirps::synthGetBlocksPerBaseTick(owner.get(), second));
	ASSERT_GT(glirps::synthEvaluateTick(owner.get(), second, glirps::shims::toSpan(blocks)), 0u);

	// ASSERT
	EXPECT_FLOAT_EQ(blocks.front().resonance_q, 1.5f);
	EXPECT_TRUE(sameModes(blocks.front().filter_modes, program.filter.modes));
}

// A voice's pitch offset shifts that voice alone, stacks with the
// instance-wide `pitch_cents`, and a reset removes it.
TEST(SynthVoiceControlTests, UpdateControlParams_VoicePitch_ShiftsOneVoiceAndStacks)
{
	// ARRANGE
	glirps::test_support::TestProgramStorage storage;
	const glirps::SoundProgram program = makeVoicesProgram(storage, 2);
	const StartedInstance sound(program);
	const float base_hz = sound.nextBlock().voices.at(0).frequency_hz;

	// ACT
	sound.update(voiceParams(1, {.flags = glirps::VoiceControlFlag::pitch_cents, .pitch_cents = 1200.0f}));
	const glirps::ParameterBlock shifted = sound.nextBlock();
	glirps::ControlParams stacked;
	stacked.flags = glirps::ControlFlag::pitch_cents;
	stacked.pitch_cents = 1200.0f;
	sound.update(stacked);
	const glirps::ParameterBlock both = sound.nextBlock();
	sound.update(voiceParams(1, {.reset_flags = glirps::VoiceControlFlag::pitch_cents}));
	const glirps::ParameterBlock reset = sound.nextBlock();

	// ASSERT
	EXPECT_FLOAT_EQ(shifted.voices.at(0).frequency_hz, base_hz);
	EXPECT_NEAR(shifted.voices.at(1).frequency_hz / base_hz, 2.0f, 1.0e-4f);
	EXPECT_NEAR(both.voices.at(0).frequency_hz / base_hz, 2.0f, 1.0e-4f);
	EXPECT_NEAR(both.voices.at(1).frequency_hz / base_hz, 4.0f, 1.0e-4f);
	EXPECT_FLOAT_EQ(reset.voices.at(1).frequency_hz, both.voices.at(0).frequency_hz);
}

// A pulse width offset rides on a running `pulse_width_delta` accumulator
// without entering it: after a reset, the accumulator's own value returns.
TEST(SynthVoiceControlTests, UpdateControlParams_PulseWidthOffsetOverDeltaTable_LeavesAccumulatorAlone)
{
	// ARRANGE
	glirps::test_support::TestProgramStorage storage;
	const glirps::SoundProgram program = makeSustainedProgram(storage);
	glirps::VoiceProgram& voice = storage.voice_storage.front();
	voice.pulse_width = 0.5f;
	voice.tables.pulse_width_delta = glirps::test_support::makeFloatTable(storage, {0.05f, 0.05f, 0.05f, 0.05f});
	voice.tables.pulse_width_delta.enabled = true;
	const StartedInstance sound(program,
		voiceParams(0, {.flags = glirps::VoiceControlFlag::pulse_width, .pulse_width = 0.2f}));

	// ACT
	const float first = sound.nextBlock().voices.at(0).pulse_width;
	const float second = sound.nextBlock().voices.at(0).pulse_width;
	sound.update(voiceParams(0, {.reset_flags = glirps::VoiceControlFlag::pulse_width}));
	const float third = sound.nextBlock().voices.at(0).pulse_width;

	// ASSERT
	EXPECT_NEAR(first, 0.75f, 1.0e-5f);
	EXPECT_NEAR(second, 0.8f, 1.0e-5f);
	EXPECT_NEAR(third, 0.65f, 1.0e-5f);
}

// The pulse width with its offset is clamped to the legal range.
TEST(SynthVoiceControlTests, UpdateControlParams_PulseWidthOffsetOutOfRange_IsClamped)
{
	// ARRANGE
	glirps::test_support::TestProgramStorage storage;
	const glirps::SoundProgram program = makeSustainedProgram(storage);
	const StartedInstance sound(program);

	// ACT
	sound.update(voiceParams(0, {.flags = glirps::VoiceControlFlag::pulse_width, .pulse_width = 2.0f}));
	const float high = sound.nextBlock().voices.at(0).pulse_width;
	sound.update(voiceParams(0, {.flags = glirps::VoiceControlFlag::pulse_width, .pulse_width = -2.0f}));
	const float low = sound.nextBlock().voices.at(0).pulse_width;

	// ASSERT
	EXPECT_FLOAT_EQ(high, glirps::pulse_width_ceiling);
	EXPECT_FLOAT_EQ(low, glirps::pulse_width_floor);
}

// A voice's gain multiplier scales a running gain table; a reset returns the
// table's current value.
TEST(SynthVoiceControlTests, UpdateControlParams_VoiceGainMultiplierOverTable_ScalesThenReturnsToTable)
{
	// ARRANGE
	glirps::test_support::TestProgramStorage storage;
	const glirps::SoundProgram program = makeSustainedProgram(storage);
	glirps::VoiceProgram& voice = storage.voice_storage.front();
	voice.tables.gain = glirps::test_support::makeFloatTable(storage, {0.8f, 0.6f, 0.4f, 0.2f});
	voice.tables.gain.enabled = true;
	const StartedInstance sound(program,
		voiceParams(0, {.flags = glirps::VoiceControlFlag::gain_multiplier, .gain_multiplier = 0.5f}));

	// ACT
	const float first = sound.nextBlock().voices.at(0).gain;
	const float second = sound.nextBlock().voices.at(0).gain;
	sound.update(voiceParams(0, {.reset_flags = glirps::VoiceControlFlag::gain_multiplier}));
	const float third = sound.nextBlock().voices.at(0).gain;

	// ASSERT
	EXPECT_FLOAT_EQ(first, 0.4f);
	EXPECT_FLOAT_EQ(second, 0.3f);
	EXPECT_FLOAT_EQ(third, 0.4f);
}

// A new gain multiplier replaces the previous one rather than compounding,
// and stacks with the instance-wide `gain_multiplier`, which scales the
// chip output gain.
TEST(SynthVoiceControlTests, UpdateControlParams_VoiceGainMultiplier_ReplacesAndStacks)
{
	// ARRANGE
	glirps::test_support::TestProgramStorage storage;
	glirps::SoundProgram program = makeSustainedProgram(storage);
	program.output_gain = 0.8f;
	storage.voice_storage.front().gain = 0.6f;
	const StartedInstance sound(program);
	const glirps::ControlParams half
		= voiceParams(0, {.flags = glirps::VoiceControlFlag::gain_multiplier, .gain_multiplier = 0.5f});

	// ACT
	sound.update(half);
	sound.update(half);
	const glirps::ParameterBlock repeated = sound.nextBlock();
	glirps::ControlParams stacked = half;
	stacked.flags = glirps::ControlFlag::gain_multiplier;
	stacked.gain_multiplier = 0.5f;
	sound.update(stacked);
	const glirps::ParameterBlock both = sound.nextBlock();

	// ASSERT
	EXPECT_FLOAT_EQ(repeated.voices.at(0).gain, 0.3f);
	EXPECT_FLOAT_EQ(repeated.output_gain, 0.8f);
	EXPECT_FLOAT_EQ(both.voices.at(0).gain, 0.3f);
	EXPECT_FLOAT_EQ(both.output_gain, 0.4f);
}

// A zero gain multiplier silences one voice while its gate stays on, and the
// other voice keeps sounding.
TEST(SynthVoiceControlTests, UpdateControlParams_ZeroVoiceGainMultiplier_SilencesVoiceWithGateOn)
{
	// ARRANGE
	glirps::test_support::TestProgramStorage storage;
	const glirps::SoundProgram program = makeVoicesProgram(storage, 2);
	const StartedInstance sound(program);

	// ACT
	sound.update(voiceParams(1, {.flags = glirps::VoiceControlFlag::gain_multiplier, .gain_multiplier = 0.0f}));
	const glirps::ParameterBlock block = sound.nextBlock();

	// ASSERT
	EXPECT_FLOAT_EQ(block.voices.at(1).gain, 0.0f);
	EXPECT_TRUE(block.voices.at(1).gate_on);
	EXPECT_GT(block.voices.at(0).gain, 0.0f);
}

// Non-finite per-voice values are ignored, keeping the current ones.
TEST(SynthVoiceControlTests, UpdateControlParams_NonFiniteVoiceValues_AreIgnored)
{
	// ARRANGE
	glirps::test_support::TestProgramStorage storage;
	const glirps::SoundProgram program = makeSustainedProgram(storage);
	const StartedInstance sound(program);
	constexpr std::uint32_t all_values = glirps::VoiceControlFlag::pitch_cents | glirps::VoiceControlFlag::pulse_width
		| glirps::VoiceControlFlag::gain_multiplier;
	sound.update(
		voiceParams(0, {.flags = all_values, .pitch_cents = 1200.0f, .pulse_width = -0.1f, .gain_multiplier = 0.5f}));
	const glirps::ParameterBlock before = sound.nextBlock();

	// ACT
	constexpr float nan = std::numeric_limits<float>::quiet_NaN();
	constexpr float inf = std::numeric_limits<float>::infinity();
	sound.update(
		voiceParams(0, {.flags = all_values, .pitch_cents = nan, .pulse_width = inf, .gain_multiplier = -inf}));
	const glirps::ParameterBlock after = sound.nextBlock();

	// ASSERT
	EXPECT_FLOAT_EQ(after.voices.at(0).frequency_hz, before.voices.at(0).frequency_hz);
	EXPECT_FLOAT_EQ(after.voices.at(0).pulse_width, before.voices.at(0).pulse_width);
	EXPECT_FLOAT_EQ(after.voices.at(0).gain, before.voices.at(0).gain);
}

// Entries past the program's `voice_count` are ignored.
TEST(SynthVoiceControlTests, UpdateControlParams_EntriesPastVoiceCount_AreIgnored)
{
	// ARRANGE
	glirps::test_support::TestProgramStorage storage;
	const glirps::SoundProgram program = makeSustainedProgram(storage);
	const StartedInstance sound(program);
	const glirps::ParameterBlock before = sound.nextBlock();
	glirps::ControlParams params;
	for (std::size_t v = 1; v < params.voices.size(); ++v)
		params.voices.at(v) = {.flags = glirps::VoiceControlFlag::gain_multiplier, .gain_multiplier = 0.0f};

	// ACT
	sound.update(params);
	const glirps::ParameterBlock after = sound.nextBlock();

	// ASSERT
	EXPECT_EQ(after.voice_count, 1u);
	EXPECT_FLOAT_EQ(after.voices.at(0).gain, before.voices.at(0).gain);
}

// `synthStart` applies per-voice controls to the base block it renders from
// before the first evaluated block, and ignores their `reset_flags`.
TEST(SynthVoiceControlTests, Start_VoiceControls_AppliedToBaseBlockAndResetFlagsIgnored)
{
	// ARRANGE
	glirps::test_support::TestProgramStorage storage;
	const glirps::SoundProgram program = makeSustainedProgram(storage);
	const glirps::ControlParams muted = voiceParams(0,
		{.flags = glirps::VoiceControlFlag::gain_multiplier,
			.reset_flags = glirps::VoiceControlFlag::gain_multiplier,
			.gain_multiplier = 0.0f});

	// ACT
	const StartedInstance plain(program);
	const float plain_peak = renderBaseBlockPeak(plain.synth());
	const StartedInstance silent(program, muted);
	const float silent_peak = renderBaseBlockPeak(silent.synth());
	const glirps::ParameterBlock first_block = silent.nextBlock();

	// ASSERT
	EXPECT_GT(plain_peak, 0.0f);
	EXPECT_LT(silent_peak, 1.0e-4f);
	EXPECT_FLOAT_EQ(first_block.voices.at(0).gain, 0.0f);
}

// A reused slot does not inherit the previous instance's per-voice controls.
TEST(SynthVoiceControlTests, Start_ReusedSlot_StartsWithoutPreviousVoiceControls)
{
	// ARRANGE
	glirps::test_support::TestProgramStorage storage;
	const glirps::SoundProgram program = makeSustainedProgram(storage);
	const glirps::SynthOwner owner(glirps::synthCreate(1, 4).synth);
	glirps::synthConfigure(owner.get(), test_sample_rate_hz, test_oversampling_factor);
	glirps::synthSetGritScale(owner.get(), 0.0f);
	const glirps::ChipInstanceHandle first = glirps::synthStart(owner.get(), program, 0).instance;
	glirps::synthUpdateControlParams(owner.get(),
		first,
		voiceParams(0,
			{.flags = glirps::VoiceControlFlag::pitch_cents | glirps::VoiceControlFlag::pulse_width
					| glirps::VoiceControlFlag::gain_multiplier,
				.pitch_cents = 700.0f,
				.pulse_width = 0.25f,
				.gain_multiplier = 0.25f}));
	glirps::synthRelease(owner.get(), first);
	std::vector<float> output(frames_per_base_tick);
	glirps::synthRender(owner.get(), glirps::shims::toSpan(output));
	const StartedInstance reference(program);
	const glirps::ParameterBlock expected = reference.nextBlock();

	// ACT
	const glirps::ChipInstanceHandle second = glirps::synthStart(owner.get(), program, 0).instance;
	ASSERT_EQ(second.getSlot().get(), first.getSlot().get());
	std::vector<glirps::ParameterBlock> blocks(glirps::synthGetBlocksPerBaseTick(owner.get(), second));
	ASSERT_GT(glirps::synthEvaluateTick(owner.get(), second, glirps::shims::toSpan(blocks)), 0u);

	// ASSERT
	EXPECT_FLOAT_EQ(blocks.front().voices.at(0).frequency_hz, expected.voices.at(0).frequency_hz);
	EXPECT_FLOAT_EQ(blocks.front().voices.at(0).pulse_width, expected.voices.at(0).pulse_width);
	EXPECT_FLOAT_EQ(blocks.front().voices.at(0).gain, expected.voices.at(0).gain);
}

namespace
{
	// Evaluates, applies and renders `ticks` base ticks of `sound`, and
	// returns the rendered samples. Every evaluated voice must stay gated on.
	[[nodiscard]] std::vector<float> renderTicks(const StartedInstance& sound, int ticks)
	{
		std::vector<float> samples;
		for (int t = 0; t < ticks; ++t)
		{
			std::vector<glirps::ParameterBlock> blocks(
				glirps::synthGetBlocksPerBaseTick(sound.synth(), sound.instance()));
			const std::uint32_t written
				= glirps::synthEvaluateTick(sound.synth(), sound.instance(), glirps::shims::toSpan(blocks));
			for (const glirps::ParameterBlock& block : std::span(blocks).first(written))
			{
				for (const glirps::VoiceParameters& voice : std::span(block.voices.data(), block.voice_count))
					EXPECT_TRUE(voice.gate_on);
				glirps::synthApplyBlock(sound.synth(), block);
			}
			std::vector<float> output(frames_per_base_tick);
			glirps::synthRender(sound.synth(), glirps::shims::toSpan(output));
			samples.insert(samples.end(), output.begin(), output.end());
		}
		return samples;
	}

	// The energy of the first difference of `samples` relative to their own
	// energy: higher for brighter content.
	[[nodiscard]] double brightness(const std::vector<float>& samples)
	{
		double energy = 0.0;
		double difference_energy = 0.0;
		for (std::size_t i = 1; i < samples.size(); ++i)
		{
			const double difference = static_cast<double>(samples.at(i)) - samples.at(i - 1);
			energy += static_cast<double>(samples.at(i)) * samples.at(i);
			difference_energy += difference * difference;
		}
		return energy > 0.0 ? difference_energy / energy : 0.0;
	}
}

// A waveform override holds against a waveform table, which keeps running
// underneath: a reset returns the table's current value.
TEST(SynthVoiceControlTests, UpdateControlParams_WaveformOverrideOverTable_HoldsThenReturnsToTable)
{
	// ARRANGE
	glirps::test_support::TestProgramStorage storage;
	const glirps::SoundProgram program = makeSustainedProgram(storage);
	glirps::VoiceProgram& voice = storage.voice_storage.front();
	voice.tables.waveform = glirps::test_support::makeWaveformTable(storage,
		{glirps::Waveform::triangle, glirps::Waveform::sawtooth, glirps::Waveform::pulse, glirps::Waveform::triangle});
	voice.tables.waveform.enabled = true;
	const StartedInstance sound(program,
		voiceParams(0, {.flags = glirps::VoiceControlFlag::waveform, .waveform = glirps::Waveform::noise}));

	// ACT
	const glirps::Waveform first = sound.nextBlock().voices.at(0).waveform;
	const glirps::Waveform second = sound.nextBlock().voices.at(0).waveform;
	sound.update(voiceParams(0, {.reset_flags = glirps::VoiceControlFlag::waveform}));
	const glirps::Waveform third = sound.nextBlock().voices.at(0).waveform;

	// ASSERT
	EXPECT_EQ(first, glirps::Waveform::noise);
	EXPECT_EQ(second, glirps::Waveform::noise);
	EXPECT_EQ(third, glirps::Waveform::pulse);
}

// A flagged value that is not a `Waveform` enumerator is ignored, keeping
// the current override.
TEST(SynthVoiceControlTests, UpdateControlParams_InvalidWaveform_IsIgnored)
{
	// ARRANGE
	glirps::test_support::TestProgramStorage storage;
	const glirps::SoundProgram program = makeSustainedProgram(storage);
	const StartedInstance sound(program);
	sound.update(voiceParams(0, {.flags = glirps::VoiceControlFlag::waveform, .waveform = glirps::Waveform::sawtooth}));

	// ACT
	sound.update(voiceParams(0, {.flags = glirps::VoiceControlFlag::waveform, .waveform = glirps::Waveform{99}}));

	// ASSERT
	EXPECT_EQ(sound.nextBlock().voices.at(0).waveform, glirps::Waveform::sawtooth);
}

// A routing override replaces the program's `bypass_filter` either way, and
// a reset restores it.
TEST(SynthVoiceControlTests, UpdateControlParams_BypassFilterOverrideThenReset_OverridesThenRestores)
{
	// ARRANGE
	glirps::test_support::TestProgramStorage storage;
	const glirps::SoundProgram program = makeVoicesProgram(storage, 2);
	storage.voice_storage.at(1).bypass_filter = true;
	const StartedInstance sound(program);
	glirps::ControlParams swap;
	swap.voices.at(0) = {.flags = glirps::VoiceControlFlag::bypass_filter, .bypass_filter = true};
	swap.voices.at(1) = {.flags = glirps::VoiceControlFlag::bypass_filter, .bypass_filter = false};
	glirps::ControlParams reset;
	reset.voices.at(0) = {.reset_flags = glirps::VoiceControlFlag::bypass_filter};
	reset.voices.at(1) = {.reset_flags = glirps::VoiceControlFlag::bypass_filter};

	// ACT
	sound.update(swap);
	const glirps::ParameterBlock swapped = sound.nextBlock();
	sound.update(reset);
	const glirps::ParameterBlock restored = sound.nextBlock();

	// ASSERT
	EXPECT_TRUE(swapped.voices.at(0).bypass_filter);
	EXPECT_FALSE(swapped.voices.at(1).bypass_filter);
	EXPECT_FALSE(restored.voices.at(0).bypass_filter);
	EXPECT_TRUE(restored.voices.at(1).bypass_filter);
}

// Routing a voice around a low lowpass filter while it plays brightens the
// output, and a reset routes it back through the filter.
TEST(SynthVoiceControlTests, Render_BypassFilterLive_BrightensThenRestores)
{
	// ARRANGE
	glirps::test_support::TestProgramStorage storage;
	glirps::SoundProgram program = makeSustainedProgram(storage);
	storage.voice_storage.front().waveform = glirps::Waveform::sawtooth;
	program.base_pitch = glirps::Pitch{.semitone = 60, .cents = 0};
	program.filter.modes = glirps::FilterModeSet{.lowpass = true};
	program.filter.cutoff_hz = 300.0f;
	const StartedInstance sound(program);
	static_cast<void>(renderTicks(sound, 2));

	// ACT
	const double filtered = brightness(renderTicks(sound, 4));
	sound.update(voiceParams(0, {.flags = glirps::VoiceControlFlag::bypass_filter, .bypass_filter = true}));
	const double bypassed = brightness(renderTicks(sound, 4));
	sound.update(voiceParams(0, {.reset_flags = glirps::VoiceControlFlag::bypass_filter}));
	static_cast<void>(renderTicks(sound, 2));
	const double refiltered = brightness(renderTicks(sound, 4));

	// ASSERT
	EXPECT_GT(bypassed, filtered * 4.0);
	EXPECT_NEAR(refiltered, filtered, filtered * 0.2);
}

// A sawtooth override brightens a triangle voice while it plays, and a reset
// brings the triangle back.
TEST(SynthVoiceControlTests, Render_WaveformOverrideLive_BrightensThenRestores)
{
	// ARRANGE
	glirps::test_support::TestProgramStorage storage;
	glirps::SoundProgram program = makeSustainedProgram(storage);
	program.base_pitch = glirps::Pitch{.semitone = 60, .cents = 0};
	const StartedInstance sound(program);
	static_cast<void>(renderTicks(sound, 2));

	// ACT
	const double triangle = brightness(renderTicks(sound, 4));
	sound.update(voiceParams(0, {.flags = glirps::VoiceControlFlag::waveform, .waveform = glirps::Waveform::sawtooth}));
	const double sawtooth = brightness(renderTicks(sound, 4));
	sound.update(voiceParams(0, {.reset_flags = glirps::VoiceControlFlag::waveform}));
	const double restored = brightness(renderTicks(sound, 4));

	// ASSERT
	EXPECT_GT(sawtooth, triangle * 2.0);
	EXPECT_NEAR(restored, triangle, triangle * 0.2);
}

// Changing every control while a voice is in a long attack does not
// retrigger its envelope: every block stays gated on, and the level keeps
// rising through the change instead of restarting from silence.
TEST(SynthVoiceControlTests, Render_EveryControlMidNote_DoesNotRetrigger)
{
	// ARRANGE
	glirps::test_support::TestProgramStorage storage;
	glirps::SoundProgram program = makeSustainedProgram(storage);
	program.base_pitch = glirps::Pitch{.semitone = 60, .cents = 0};
	storage.voice_storage.front().envelope.attack_seconds = 1.0f;
	const StartedInstance sound(program);
	const float before = peakOf(renderTicks(sound, 10));
	glirps::ControlParams params{.flags
		= glirps::ControlFlag::pitch_cents | glirps::ControlFlag::resonance_q | glirps::ControlFlag::filter_modes,
		.pitch_cents = 700.0f,
		.resonance_q = 0.707f,
		.filter_modes = glirps::FilterModeSet{.lowpass = false}};
	params.voices.at(0) = {.flags = glirps::VoiceControlFlag::pitch_cents | glirps::VoiceControlFlag::pulse_width
			| glirps::VoiceControlFlag::gain_multiplier | glirps::VoiceControlFlag::waveform
			| glirps::VoiceControlFlag::bypass_filter,
		.pitch_cents = 500.0f,
		.pulse_width = 0.1f,
		.gain_multiplier = 1.0f,
		.waveform = glirps::Waveform::sawtooth,
		.bypass_filter = true};

	// ACT
	sound.update(params);
	const std::vector<float> after = renderTicks(sound, 2);

	// ASSERT: the first sub-block after the change is no quieter than the
	// attack had already reached.
	EXPECT_GT(before, 0.01f);
	EXPECT_GT(peakOf(std::span(after).first(frames_per_base_tick / 4)), before * 0.9f);
	EXPECT_GT(peakOf(after), before);
}

namespace
{
	// Evaluates and applies one base tick of `sound`, renders one tick's
	// frames, and returns the first block.
	glirps::ParameterBlock stepTick(const StartedInstance& sound)
	{
		std::vector<glirps::ParameterBlock> blocks(glirps::synthGetBlocksPerBaseTick(sound.synth(), sound.instance()));
		const std::uint32_t written
			= glirps::synthEvaluateTick(sound.synth(), sound.instance(), glirps::shims::toSpan(blocks));
		EXPECT_GT(written, 0u);
		for (const glirps::ParameterBlock& block : std::span(blocks).first(written))
			glirps::synthApplyBlock(sound.synth(), block);
		std::vector<float> output(frames_per_base_tick);
		glirps::synthRender(sound.synth(), glirps::shims::toSpan(output));
		return blocks.front();
	}

	// Like `stepTick`, but returns the rendered samples.
	std::vector<float> renderTickSamples(const StartedInstance& sound, int ticks)
	{
		std::vector<float> samples;
		for (int t = 0; t < ticks; ++t)
		{
			std::vector<glirps::ParameterBlock> blocks(
				glirps::synthGetBlocksPerBaseTick(sound.synth(), sound.instance()));
			const std::uint32_t written
				= glirps::synthEvaluateTick(sound.synth(), sound.instance(), glirps::shims::toSpan(blocks));
			for (const glirps::ParameterBlock& block : std::span(blocks).first(written))
				glirps::synthApplyBlock(sound.synth(), block);
			std::vector<float> output(frames_per_base_tick);
			glirps::synthRender(sound.synth(), glirps::shims::toSpan(output));
			samples.insert(samples.end(), output.begin(), output.end());
		}
		return samples;
	}

	[[nodiscard]] glirps::VoiceControl gateControl(bool open)
	{
		return {.flags = glirps::VoiceControlFlag::gate, .gate = open};
	}
}

// A flagged `gate` closes one voice's gate and reopens it; a reset reopens
// it too. The other voice is not affected.
TEST(SynthVoiceControlTests, UpdateControlParams_VoiceGateThenReset_ClosesOneVoiceThenRestores)
{
	// ARRANGE
	glirps::test_support::TestProgramStorage storage;
	const glirps::SoundProgram program = makeVoicesProgram(storage, 2);
	const StartedInstance sound(program);

	// ACT
	const glirps::ParameterBlock authored = sound.nextBlock();
	sound.update(voiceParams(1, gateControl(false)));
	const glirps::ParameterBlock closed = sound.nextBlock();
	sound.update(voiceParams(1, {.reset_flags = glirps::VoiceControlFlag::gate}));
	const glirps::ParameterBlock restored = sound.nextBlock();

	// ASSERT
	EXPECT_TRUE(authored.voices.at(1).gate_on);
	EXPECT_TRUE(closed.voices.at(0).gate_on);
	EXPECT_FALSE(closed.voices.at(1).gate_on);
	EXPECT_TRUE(restored.voices.at(1).gate_on);
}

// A field named in both `flags` and `reset_flags` resets, so an attempt to
// close the gate with a reset in the same call leaves it open.
TEST(SynthVoiceControlTests, UpdateControlParams_VoiceGateFlaggedAndReset_Resets)
{
	// ARRANGE
	glirps::test_support::TestProgramStorage storage;
	const glirps::SoundProgram program = makeSustainedProgram(storage);
	const StartedInstance sound(program);
	glirps::VoiceControl control = gateControl(false);
	control.reset_flags = glirps::VoiceControlFlag::gate;

	// ACT
	sound.update(voiceParams(0, control));

	// ASSERT
	EXPECT_TRUE(sound.nextBlock().voices.at(0).gate_on);
}

// The per-voice gate is ANDed with the instance gate: opening it never
// opens a voice while the instance gate is closed.
TEST(SynthVoiceControlTests, UpdateControlParams_OpenVoiceGateWithInstanceGateClosed_StaysClosed)
{
	// ARRANGE
	glirps::test_support::TestProgramStorage storage;
	const glirps::SoundProgram program = makeSustainedProgram(storage);
	const StartedInstance sound(program);
	glirps::synthSetGate(sound.synth(), sound.instance(), false);

	// ACT
	sound.update(voiceParams(0, gateControl(true)));
	const glirps::ParameterBlock block = sound.nextBlock();

	// ASSERT
	EXPECT_FALSE(block.voices.at(0).gate_on);
}

// The instance gate reopening does not open a voice whose own gate is closed.
TEST(SynthVoiceControlTests, UpdateControlParams_ClosedVoiceGateWithInstanceGateReopened_StaysClosed)
{
	// ARRANGE
	glirps::test_support::TestProgramStorage storage;
	const glirps::SoundProgram program = makeSustainedProgram(storage);
	const StartedInstance sound(program);
	sound.update(voiceParams(0, gateControl(false)));
	glirps::synthSetGate(sound.synth(), sound.instance(), false);
	static_cast<void>(sound.nextBlock());

	// ACT
	glirps::synthSetGate(sound.synth(), sound.instance(), true);
	const glirps::ParameterBlock block = sound.nextBlock();

	// ASSERT
	EXPECT_FALSE(block.voices.at(0).gate_on);
}

// The per-voice gate is ANDed with the voice's `gate` table too: opening it
// does not override a table that holds the gate closed.
TEST(SynthVoiceControlTests, UpdateControlParams_OpenVoiceGateOverClosedGateTable_StaysClosed)
{
	// ARRANGE
	glirps::test_support::TestProgramStorage storage;
	glirps::SoundProgram program = makeSustainedProgram(storage);
	storage.voice_storage.at(0).tables.gate
		= glirps::test_support::makeBoolTable(storage, std::vector<bool>(16, false), 0);
	storage.voice_storage.at(0).tables.gate.enabled = true;
	program = storage.program;
	const StartedInstance sound(program);

	// ACT
	sound.update(voiceParams(0, gateControl(true)));
	const glirps::ParameterBlock block = sound.nextBlock();

	// ASSERT
	EXPECT_FALSE(block.voices.at(0).gate_on);
}

// On a one-shot instance, which `synthSetGate` cannot touch, a voice's gate
// closes early and reopens while the instance gate is still open, but it
// cannot hold the voice open past `release_subtick`.
TEST(SynthVoiceControlTests, UpdateControlParams_VoiceGateOnOneShot_ClosesEarlyAndCannotOutlastInstanceGate)
{
	// ARRANGE
	glirps::test_support::TestProgramStorage storage;
	glirps::SoundProgram program = makeSustainedProgram(storage);
	storage.program.gate.has_release_subtick = true;
	storage.program.gate.release_subtick = 6U * glirps::subticks_per_base_tick;
	program = storage.program;
	const StartedInstance sound(program);

	// ACT
	const glirps::ParameterBlock first = stepTick(sound);
	sound.update(voiceParams(0, gateControl(false)));
	const glirps::ParameterBlock closed = stepTick(sound);
	sound.update(voiceParams(0, gateControl(true)));
	const glirps::ParameterBlock reopened = stepTick(sound);
	for (int t = 0; t < 4; ++t)
		static_cast<void>(stepTick(sound));
	const glirps::ParameterBlock after_release = stepTick(sound);

	// ASSERT
	EXPECT_TRUE(first.voices.at(0).gate_on);
	EXPECT_FALSE(closed.voices.at(0).gate_on);
	EXPECT_TRUE(reopened.voices.at(0).gate_on);
	EXPECT_FALSE(after_release.voices.at(0).gate_on);
}

// `synthStart` can start a voice with its gate closed: the base block is
// silent and the first evaluated block is gated off. Opening the gate then
// starts the voice.
TEST(SynthVoiceControlTests, Start_VoiceGateClosed_StartsSilentThenOpens)
{
	// ARRANGE
	glirps::test_support::TestProgramStorage storage;
	const glirps::SoundProgram program = makeSustainedProgram(storage);
	const StartedInstance closed(program, voiceParams(0, gateControl(false)));

	// ACT
	const float base_peak = renderBaseBlockPeak(closed.synth());
	const glirps::ParameterBlock held = stepTick(closed);
	closed.update(voiceParams(0, gateControl(true)));
	const glirps::ParameterBlock opened = stepTick(closed);
	const float opened_peak = peakOf(renderTickSamples(closed, 2));

	// ASSERT
	EXPECT_LT(base_peak, 1.0e-4f);
	EXPECT_FALSE(held.voices.at(0).gate_on);
	EXPECT_TRUE(opened.voices.at(0).gate_on);
	EXPECT_GT(opened_peak, 0.0f);
}

// Closing a voice's gate releases its envelope and opening it starts a new
// attack: the voice falls silent, then sounds again.
TEST(SynthVoiceControlTests, Render_VoiceGateClosedThenOpened_ReleasesThenRetriggers)
{
	// ARRANGE
	glirps::test_support::TestProgramStorage storage;
	const glirps::SoundProgram program = makeSustainedProgram(storage);
	const StartedInstance sound(program);
	static_cast<void>(renderTickSamples(sound, 2));

	// ACT
	sound.update(voiceParams(0, gateControl(false)));
	static_cast<void>(stepTick(sound));
	static_cast<void>(stepTick(sound));
	const std::vector<float> silent = renderTickSamples(sound, 2);
	sound.update(voiceParams(0, gateControl(true)));
	const float sounding = peakOf(renderTickSamples(sound, 2));

	// ASSERT
	EXPECT_LT(peakOf(silent), 1.0e-3f);
	EXPECT_GT(sounding, 0.01f);
}

// Closing every voice's gate while the instance gate stays open releases
// the envelopes but does not complete the instance: it completes only after
// the instance gate closes.
TEST(SynthVoiceControlTests, UpdateControlParams_AllVoiceGatesClosed_CompletesOnlyAfterInstanceGateCloses)
{
	// ARRANGE
	glirps::test_support::TestProgramStorage storage;
	const glirps::SoundProgram program = makeVoicesProgram(storage, 2);
	const StartedInstance sound(program);
	static_cast<void>(renderTickSamples(sound, 2));
	glirps::ControlParams close_all = voiceParams(0, gateControl(false));
	close_all.voices.at(1) = gateControl(false);

	// ACT
	sound.update(close_all);
	for (int t = 0; t < 20; ++t)
		static_cast<void>(stepTick(sound));
	const bool complete_with_instance_gate_open = glirps::synthIsComplete(sound.synth(), sound.instance());
	glirps::synthSetGate(sound.synth(), sound.instance(), false);
	for (int t = 0; t < 4; ++t)
		static_cast<void>(stepTick(sound));
	const bool complete_after_instance_gate_closed = glirps::synthIsComplete(sound.synth(), sound.instance());

	// ASSERT
	EXPECT_FALSE(complete_with_instance_gate_open);
	EXPECT_TRUE(complete_after_instance_gate_closed);
}

namespace
{
	[[nodiscard]] glirps::VoiceControl envelopeControl(std::uint32_t flag, const glirps::VoiceControl& values)
	{
		glirps::VoiceControl control = values;
		control.flags = flag;
		return control;
	}

	// Evaluates one base tick without applying it and returns every block.
	[[nodiscard]] std::vector<glirps::ParameterBlock> evaluateBlocks(const StartedInstance& sound)
	{
		std::vector<glirps::ParameterBlock> blocks(glirps::synthGetBlocksPerBaseTick(sound.synth(), sound.instance()));
		const std::uint32_t written
			= glirps::synthEvaluateTick(sound.synth(), sound.instance(), glirps::shims::toSpan(blocks));
		blocks.resize(written);
		return blocks;
	}
}

// An envelope field is carried by the first block after it changes, with the
// voice's whole envelope, and by none after that.
TEST(SynthVoiceControlTests, UpdateControlParams_EnvelopeField_FirstBlockCarriesEnvelopeOnce)
{
	// ARRANGE
	glirps::test_support::TestProgramStorage storage;
	glirps::SoundProgram program = makeSustainedProgram(storage);
	storage.voice_storage.front().envelope = glirps::EnvelopeSpec{.attack_seconds = 0.05f,
		.decay_seconds = 0.2f,
		.sustain_level = 0.5f,
		.release_seconds = 0.3f};
	program = storage.program;
	const StartedInstance sound(program);

	// ACT
	const glirps::ParameterBlock before = sound.nextBlock();
	sound.update(voiceParams(0,
		envelopeControl(glirps::VoiceControlFlag::sustain_level, {.envelope = {.sustain_level = 0.25f}})));
	const glirps::ParameterBlock changed = sound.nextBlock();
	const glirps::ParameterBlock after = sound.nextBlock();

	// ASSERT
	EXPECT_FALSE(before.voices.at(0).has_envelope);
	EXPECT_TRUE(changed.voices.at(0).has_envelope);
	EXPECT_FLOAT_EQ(changed.voices.at(0).sustain_level, 0.25f);
	EXPECT_FLOAT_EQ(changed.voices.at(0).attack_seconds, 0.05f);
	EXPECT_FLOAT_EQ(changed.voices.at(0).decay_seconds, 0.2f);
	EXPECT_FLOAT_EQ(changed.voices.at(0).release_seconds, 0.3f);
	EXPECT_FALSE(after.voices.at(0).has_envelope);
}

// Every block of the base tick after a change carries the changed envelope,
// so a consumer that applies only the later of two blocks sharing a sub-block
// still applies it, and no block of the next base tick does.
TEST(SynthVoiceControlTests, UpdateControlParams_EnvelopeFieldWithTickMultiplier_EveryBlockOfTheTickCarriesIt)
{
	// ARRANGE
	glirps::test_support::TestProgramStorage storage;
	glirps::SoundProgram program = makeSustainedProgram(storage);
	storage.program.grit.tick_multiplier = 4;
	program = storage.program;
	const StartedInstance sound(program);

	// ACT
	sound.update(voiceParams(0,
		envelopeControl(glirps::VoiceControlFlag::release_seconds, {.envelope = {.release_seconds = 2.0f}})));
	const std::vector<glirps::ParameterBlock> blocks = evaluateBlocks(sound);
	const std::vector<glirps::ParameterBlock> next_blocks = evaluateBlocks(sound);

	// ASSERT
	ASSERT_EQ(blocks.size(), 4u);
	ASSERT_EQ(next_blocks.size(), 4u);
	for (const glirps::ParameterBlock& block : blocks)
	{
		EXPECT_TRUE(block.voices.at(0).has_envelope);
		EXPECT_FLOAT_EQ(block.voices.at(0).release_seconds, 2.0f);
	}
	for (const glirps::ParameterBlock& block : next_blocks)
		EXPECT_FALSE(block.voices.at(0).has_envelope);
}

// A reset brings back the authored envelope value, through a block, and a
// field named in both `flags` and `reset_flags` resets.
TEST(SynthVoiceControlTests, UpdateControlParams_EnvelopeFieldThenReset_RestoresAuthoredValue)
{
	// ARRANGE
	glirps::test_support::TestProgramStorage storage;
	glirps::SoundProgram program = makeSustainedProgram(storage);
	storage.voice_storage.front().envelope.decay_seconds = 0.2f;
	program = storage.program;
	const StartedInstance sound(program);
	sound.update(voiceParams(0,
		envelopeControl(glirps::VoiceControlFlag::decay_seconds, {.envelope = {.decay_seconds = 3.0f}})));
	const glirps::ParameterBlock changed = sound.nextBlock();
	glirps::VoiceControl reset
		= envelopeControl(glirps::VoiceControlFlag::decay_seconds, {.envelope = {.decay_seconds = 5.0f}});
	reset.reset_flags = glirps::VoiceControlFlag::decay_seconds;

	// ACT
	sound.update(voiceParams(0, reset));
	const glirps::ParameterBlock restored = sound.nextBlock();

	// ASSERT
	EXPECT_FLOAT_EQ(changed.voices.at(0).decay_seconds, 3.0f);
	EXPECT_TRUE(restored.voices.at(0).has_envelope);
	EXPECT_FLOAT_EQ(restored.voices.at(0).decay_seconds, 0.2f);
}

// Envelope values are clamped to the range of an authored value, and a
// non-finite one is ignored without a block.
TEST(SynthVoiceControlTests, UpdateControlParams_EnvelopeOutOfRangeAndNonFinite_ClampedAndIgnored)
{
	// ARRANGE
	glirps::test_support::TestProgramStorage storage;
	const glirps::SoundProgram program = makeSustainedProgram(storage);
	const StartedInstance sound(program);
	const std::uint32_t all = glirps::VoiceControlFlag::attack_seconds | glirps::VoiceControlFlag::decay_seconds
		| glirps::VoiceControlFlag::sustain_level | glirps::VoiceControlFlag::release_seconds;

	// ACT
	sound.update(voiceParams(0,
		envelopeControl(all,
			{.envelope = {.attack_seconds = 100.0f,
				 .decay_seconds = 0.0f,
				 .sustain_level = 2.0f,
				 .release_seconds = 1.0e9f}})));
	const glirps::VoiceParameters clamped = sound.nextBlock().voices.at(0);
	sound.update(voiceParams(0,
		envelopeControl(all,
			{.envelope = {.attack_seconds = std::numeric_limits<float>::quiet_NaN(),
				 .decay_seconds = std::numeric_limits<float>::infinity(),
				 .sustain_level = std::numeric_limits<float>::quiet_NaN(),
				 .release_seconds = -std::numeric_limits<float>::infinity()}})));
	const glirps::VoiceParameters ignored = sound.nextBlock().voices.at(0);

	// ASSERT
	EXPECT_FLOAT_EQ(clamped.attack_seconds, glirps::attack_seconds_ceiling);
	EXPECT_FLOAT_EQ(clamped.decay_seconds, glirps::fall_seconds_floor);
	EXPECT_FLOAT_EQ(clamped.sustain_level, glirps::sustain_level_ceiling);
	EXPECT_FLOAT_EQ(clamped.release_seconds, glirps::fall_seconds_ceiling);
	EXPECT_FALSE(ignored.has_envelope);
}

// An envelope field changes the voice alone.
TEST(SynthVoiceControlTests, UpdateControlParams_EnvelopeField_ChangesOneVoiceAlone)
{
	// ARRANGE
	glirps::test_support::TestProgramStorage storage;
	const glirps::SoundProgram program = makeVoicesProgram(storage, 2);
	const StartedInstance sound(program);

	// ACT
	sound.update(voiceParams(1,
		envelopeControl(glirps::VoiceControlFlag::sustain_level, {.envelope = {.sustain_level = 0.4f}})));
	const glirps::ParameterBlock block = sound.nextBlock();

	// ASSERT
	EXPECT_FALSE(block.voices.at(0).has_envelope);
	EXPECT_TRUE(block.voices.at(1).has_envelope);
}

// `synthStart` takes the envelope controls: a slower attack is slower from the
// first sample, and its `reset_flags` are not read.
TEST(SynthVoiceControlTests, Start_EnvelopeControl_AppliedToTheVoice)
{
	// ARRANGE
	glirps::test_support::TestProgramStorage storage;
	const glirps::SoundProgram program = makeSustainedProgram(storage);
	glirps::VoiceControl slow
		= envelopeControl(glirps::VoiceControlFlag::attack_seconds, {.envelope = {.attack_seconds = 2.0f}});
	slow.reset_flags = glirps::VoiceControlFlag::attack_seconds;
	const StartedInstance fast(program);
	const StartedInstance slowed(program, voiceParams(0, slow));

	// ACT
	const float fast_peak = peakOf(renderTickSamples(fast, 3));
	const float slow_peak = peakOf(renderTickSamples(slowed, 3));
	const glirps::ParameterBlock first = slowed.nextBlock();

	// ASSERT
	EXPECT_GT(fast_peak, 0.1f);
	EXPECT_LT(slow_peak, fast_peak * 0.1f);
	EXPECT_FALSE(first.voices.at(0).has_envelope);
}

// A sustain level change moves the level of a sounding voice without gating
// it again: no block closes the gate, and the output follows the new level.
TEST(SynthVoiceControlTests, Render_SustainLevelChange_MovesLevelWithoutRetrigger)
{
	// ARRANGE
	glirps::test_support::TestProgramStorage storage;
	glirps::SoundProgram program = makeSustainedProgram(storage);
	storage.voice_storage.front().envelope.sustain_level = 0.8f;
	program = storage.program;
	const StartedInstance sound(program);
	static_cast<void>(renderTickSamples(sound, 6));
	const float before = peakOf(renderTickSamples(sound, 2));

	// ACT
	sound.update(voiceParams(0,
		envelopeControl(glirps::VoiceControlFlag::sustain_level, {.envelope = {.sustain_level = 0.2f}})));
	static_cast<void>(renderTickSamples(sound, 2));
	const float after = peakOf(renderTickSamples(sound, 2));

	// ASSERT
	EXPECT_GT(before, 0.1f);
	EXPECT_NEAR(after, before * 0.25f, before * 0.05f);
}

// A release time change applies to the release that follows: a long release
// is still sounding well after a short one has ended.
TEST(SynthVoiceControlTests, Render_ReleaseTimeChange_LengthensTheRelease)
{
	// ARRANGE
	glirps::test_support::TestProgramStorage storage;
	const glirps::SoundProgram program = makeSustainedProgram(storage);
	const StartedInstance short_release(program);
	const StartedInstance long_release(program);
	long_release.update(voiceParams(0,
		envelopeControl(glirps::VoiceControlFlag::release_seconds, {.envelope = {.release_seconds = 2.0f}})));
	static_cast<void>(renderTickSamples(short_release, 2));
	const float full = peakOf(renderTickSamples(long_release, 3));

	// ACT
	glirps::synthSetGate(short_release.synth(), short_release.instance(), false);
	glirps::synthSetGate(long_release.synth(), long_release.instance(), false);
	static_cast<void>(renderTickSamples(short_release, 2));
	static_cast<void>(renderTickSamples(long_release, 2));
	const float short_tail = peakOf(renderTickSamples(short_release, 4));
	const float long_tail = peakOf(renderTickSamples(long_release, 4));

	// ASSERT
	EXPECT_GT(full, 0.1f);
	EXPECT_LT(short_tail, 1.0e-3f);
	EXPECT_GT(long_tail, full * 0.4f);
}

namespace
{
	// A sustained voice that decays in 50 ms to a sustain of 0.3, with a raised
	// sustain level treated as given.
	[[nodiscard]] glirps::SoundProgram makeDecayingProgram(glirps::test_support::TestProgramStorage& storage,
		glirps::RaisedSustain raised_sustain)
	{
		static_cast<void>(makeSustainedProgram(storage));
		storage.voice_storage.front().envelope = glirps::EnvelopeSpec{.attack_seconds = 0.002f,
			.decay_seconds = 0.05f,
			.sustain_level = 0.3f,
			.release_seconds = 0.05f};
		storage.program.grit.raised_sustain = raised_sustain;
		return storage.program;
	}
}

// By default a sustain level raised on a sounding voice lifts it to the new
// level.
TEST(SynthVoiceControlTests, Render_SustainRaised_Default_RaisesLevel)
{
	// ARRANGE
	glirps::test_support::TestProgramStorage storage;
	const glirps::SoundProgram program = makeDecayingProgram(storage, glirps::RaisedSustain::rise);
	const StartedInstance sound(program);
	static_cast<void>(renderTickSamples(sound, 8));
	const float before = peakOf(renderTickSamples(sound, 2));

	// ACT
	sound.update(voiceParams(0,
		envelopeControl(glirps::VoiceControlFlag::sustain_level, {.envelope = {.sustain_level = 0.9f}})));
	static_cast<void>(renderTickSamples(sound, 4));
	const float after = peakOf(renderTickSamples(sound, 2));

	// ASSERT
	EXPECT_GT(before, 0.03f);
	EXPECT_GT(after, before * 2.0f);
}

// With `RaisedSustain::hold`, a raised sustain level keeps the voice at its
// level.
TEST(SynthVoiceControlTests, Render_SustainRaised_Hold_KeepsLevel)
{
	// ARRANGE
	glirps::test_support::TestProgramStorage storage;
	const glirps::SoundProgram program = makeDecayingProgram(storage, glirps::RaisedSustain::hold);
	const StartedInstance sound(program);
	static_cast<void>(renderTickSamples(sound, 8));
	const float before = peakOf(renderTickSamples(sound, 2));

	// ACT
	sound.update(voiceParams(0,
		envelopeControl(glirps::VoiceControlFlag::sustain_level, {.envelope = {.sustain_level = 0.9f}})));
	static_cast<void>(renderTickSamples(sound, 4));
	const float after = peakOf(renderTickSamples(sound, 2));

	// ASSERT
	EXPECT_GT(before, 0.03f);
	EXPECT_NEAR(after, before, before * 0.05f);
}

// With `RaisedSustain::sid_fall`, as on the reference chip, a raised sustain
// level lets the voice fall to silence instead.
TEST(SynthVoiceControlTests, Render_SustainRaised_SidFall_FallsToSilence)
{
	// ARRANGE
	glirps::test_support::TestProgramStorage storage;
	const glirps::SoundProgram program = makeDecayingProgram(storage, glirps::RaisedSustain::sid_fall);
	const StartedInstance sound(program);
	static_cast<void>(renderTickSamples(sound, 8));
	const float before = peakOf(renderTickSamples(sound, 2));

	// ACT
	sound.update(voiceParams(0,
		envelopeControl(glirps::VoiceControlFlag::sustain_level, {.envelope = {.sustain_level = 0.9f}})));
	static_cast<void>(renderTickSamples(sound, 6));
	const float after = peakOf(renderTickSamples(sound, 4));

	// ASSERT
	EXPECT_GT(before, 0.03f);
	EXPECT_LT(after, 1.0e-3f);
}

// A voice that fell to silence under `sid_fall` sounds again at the raised
// level after its gate closes and opens.
TEST(SynthVoiceControlTests, Render_SustainRaisedSidFall_GateCycleSoundsAtRaisedLevel)
{
	// ARRANGE
	glirps::test_support::TestProgramStorage storage;
	const glirps::SoundProgram program = makeDecayingProgram(storage, glirps::RaisedSustain::sid_fall);
	const StartedInstance sound(program);
	static_cast<void>(renderTickSamples(sound, 8));
	sound.update(voiceParams(0,
		envelopeControl(glirps::VoiceControlFlag::sustain_level, {.envelope = {.sustain_level = 0.9f}})));
	static_cast<void>(renderTickSamples(sound, 10));

	// ACT
	sound.update(voiceParams(0, gateControl(false)));
	static_cast<void>(renderTickSamples(sound, 3));
	sound.update(voiceParams(0, gateControl(true)));
	static_cast<void>(renderTickSamples(sound, 6));
	const float level = peakOf(renderTickSamples(sound, 4));

	// ASSERT: 0.9 of a full level, which peaks near 0.22.
	EXPECT_GT(level, 0.15f);
}

namespace
{
	// A carrier and a modulator an octave above it, at gain 0, with the
	// carrier's routing to the modulator as given. The octave matters: hard
	// sync between equal frequencies and phases changes nothing.
	[[nodiscard]] glirps::SoundProgram
	makeRoutedProgram(glirps::test_support::TestProgramStorage& storage, bool ring_mod, bool hard_sync)
	{
		static_cast<void>(makeSustainedProgram(storage));
		glirps::VoiceProgram carrier = storage.voice_storage.front();
		carrier.waveform = glirps::Waveform::sawtooth;
		carrier.has_ring_mod_source = ring_mod;
		carrier.ring_mod_source = 1;
		carrier.has_hard_sync_source = hard_sync;
		carrier.hard_sync_source = 1;
		glirps::VoiceProgram modulator = carrier;
		modulator.has_ring_mod_source = false;
		modulator.has_hard_sync_source = false;
		modulator.waveform = glirps::Waveform::triangle;
		modulator.gain = 0.0f;
		modulator.tables.arpeggio = glirps::test_support::makeIntTable(storage, {12}, 0);
		modulator.tables.arpeggio.enabled = true;
		glirps::test_support::setVoices(storage, {carrier, modulator});
		return storage.program;
	}

	[[nodiscard]] glirps::VoiceControl routingControl(std::uint32_t flag, bool on)
	{
		glirps::VoiceControl control{.flags = flag};
		control.ring_mod = on;
		control.hard_sync = on;
		return control;
	}

	constexpr std::uint32_t both_routing_flags
		= glirps::VoiceControlFlag::ring_mod | glirps::VoiceControlFlag::hard_sync;
}

// The routing flags of a block are on by default, off after a control turns
// them off, and on again after a reset. They name the voice alone.
TEST(SynthVoiceControlTests, UpdateControlParams_RoutingOffThenReset_BlocksCarryTheState)
{
	// ARRANGE
	glirps::test_support::TestProgramStorage storage;
	const glirps::SoundProgram program = makeRoutedProgram(storage, true, true);
	const StartedInstance sound(program);

	// ACT
	const glirps::ParameterBlock authored = sound.nextBlock();
	sound.update(voiceParams(0, routingControl(glirps::VoiceControlFlag::ring_mod, false)));
	const glirps::ParameterBlock ring_off = sound.nextBlock();
	sound.update(voiceParams(0, routingControl(glirps::VoiceControlFlag::hard_sync, false)));
	const glirps::ParameterBlock both_off = sound.nextBlock();
	sound.update(voiceParams(0, {.reset_flags = both_routing_flags}));
	const glirps::ParameterBlock restored = sound.nextBlock();

	// ASSERT
	EXPECT_TRUE(authored.voices.at(0).ring_mod_on);
	EXPECT_TRUE(authored.voices.at(0).hard_sync_on);
	EXPECT_FALSE(ring_off.voices.at(0).ring_mod_on);
	EXPECT_TRUE(ring_off.voices.at(0).hard_sync_on);
	EXPECT_FALSE(both_off.voices.at(0).ring_mod_on);
	EXPECT_FALSE(both_off.voices.at(0).hard_sync_on);
	EXPECT_TRUE(both_off.voices.at(1).ring_mod_on);
	EXPECT_TRUE(restored.voices.at(0).ring_mod_on);
	EXPECT_TRUE(restored.voices.at(0).hard_sync_on);
}

// A field named in both `flags` and `reset_flags` resets.
TEST(SynthVoiceControlTests, UpdateControlParams_RoutingFlaggedAndReset_Resets)
{
	// ARRANGE
	glirps::test_support::TestProgramStorage storage;
	const glirps::SoundProgram program = makeRoutedProgram(storage, true, true);
	const StartedInstance sound(program);
	glirps::VoiceControl control = routingControl(both_routing_flags, false);
	control.reset_flags = both_routing_flags;

	// ACT
	sound.update(voiceParams(0, control));
	const glirps::ParameterBlock block = sound.nextBlock();

	// ASSERT
	EXPECT_TRUE(block.voices.at(0).ring_mod_on);
	EXPECT_TRUE(block.voices.at(0).hard_sync_on);
}

// Turning the ring modulation off while a voice plays leaves exactly what the
// same voice sounds like without a source, and turning it on again brings
// the modulation back.
TEST(SynthVoiceControlTests, Render_RingModOffAndOn_MatchesUnroutedAndRouted)
{
	// ARRANGE
	glirps::test_support::TestProgramStorage plain_storage;
	glirps::test_support::TestProgramStorage routed_storage;
	glirps::test_support::TestProgramStorage toggled_storage;
	const glirps::SoundProgram plain_program = makeRoutedProgram(plain_storage, false, false);
	const glirps::SoundProgram routed_program = makeRoutedProgram(routed_storage, true, false);
	const glirps::SoundProgram toggled_program = makeRoutedProgram(toggled_storage, true, false);
	// Without the output stage, whose state would hold the different
	// histories of the sounds, they can be compared sample by sample.
	constexpr glirps::OutputStageMode exact = glirps::OutputStageMode::none;
	const StartedInstance plain(plain_program, {}, exact);
	const StartedInstance routed(routed_program, {}, exact);
	const StartedInstance toggled(toggled_program, {}, exact);
	for (const StartedInstance* sound : {&plain, &routed, &toggled})
		static_cast<void>(renderTickSamples(*sound, 3));

	// ACT: the control applies from the next evaluated tick, so skip it.
	toggled.update(voiceParams(0, routingControl(glirps::VoiceControlFlag::ring_mod, false)));
	for (const StartedInstance* sound : {&plain, &routed, &toggled})
		static_cast<void>(renderTickSamples(*sound, 1));
	const std::vector<float> plain_off = renderTickSamples(plain, 2);
	const std::vector<float> routed_off = renderTickSamples(routed, 2);
	const std::vector<float> toggled_off = renderTickSamples(toggled, 2);
	toggled.update(voiceParams(0, routingControl(glirps::VoiceControlFlag::ring_mod, true)));
	for (const StartedInstance* sound : {&plain, &routed, &toggled})
		static_cast<void>(renderTickSamples(*sound, 1));
	const std::vector<float> routed_on = renderTickSamples(routed, 2);
	const std::vector<float> toggled_on = renderTickSamples(toggled, 2);

	// ASSERT
	EXPECT_GT(peakOf(plain_off), 0.05f);
	EXPECT_NE(routed_off, plain_off);
	EXPECT_EQ(toggled_off, plain_off);
	EXPECT_EQ(toggled_on, routed_on);
}

// A voice that starts with its hard sync off is the same as one with no
// source, and turning it off while it plays changes the sound from there on.
TEST(SynthVoiceControlTests, Render_HardSyncOff_MatchesUnroutedAndChangesTheSound)
{
	// ARRANGE
	glirps::test_support::TestProgramStorage plain_storage;
	glirps::test_support::TestProgramStorage routed_storage;
	glirps::test_support::TestProgramStorage off_storage;
	glirps::test_support::TestProgramStorage toggled_storage;
	const glirps::SoundProgram plain_program = makeRoutedProgram(plain_storage, false, false);
	const glirps::SoundProgram routed_program = makeRoutedProgram(routed_storage, false, true);
	const glirps::SoundProgram off_program = makeRoutedProgram(off_storage, false, true);
	const glirps::SoundProgram toggled_program = makeRoutedProgram(toggled_storage, false, true);
	const StartedInstance plain(plain_program);
	const StartedInstance routed(routed_program);
	const StartedInstance off_from_start(off_program,
		voiceParams(0, routingControl(glirps::VoiceControlFlag::hard_sync, false)));
	const StartedInstance toggled(toggled_program);

	// ACT
	const std::vector<float> plain_output = renderTickSamples(plain, 6);
	const std::vector<float> off_output = renderTickSamples(off_from_start, 6);
	const std::vector<float> routed_output = renderTickSamples(routed, 6);
	static_cast<void>(renderTickSamples(toggled, 2));
	toggled.update(voiceParams(0, routingControl(glirps::VoiceControlFlag::hard_sync, false)));
	const std::vector<float> toggled_output = renderTickSamples(toggled, 4);

	// ASSERT
	EXPECT_EQ(off_output, plain_output);
	EXPECT_NE(routed_output, plain_output);
	EXPECT_NE(toggled_output,
		std::vector<float>(routed_output.begin() + static_cast<std::ptrdiff_t>(frames_per_base_tick) * 2,
			routed_output.end()));
}

// Turning on a routing that the program gives no source has no effect.
TEST(SynthVoiceControlTests, Render_RoutingOnWithoutSource_ChangesNothing)
{
	// ARRANGE
	glirps::test_support::TestProgramStorage storage;
	const glirps::SoundProgram program = makeRoutedProgram(storage, false, false);
	const StartedInstance plain(program);
	const StartedInstance forced(program, voiceParams(0, routingControl(both_routing_flags, true)));

	// ACT
	const std::vector<float> plain_output = renderTickSamples(plain, 4);
	const std::vector<float> forced_output = renderTickSamples(forced, 4);

	// ASSERT
	EXPECT_EQ(forced_output, plain_output);
}

// An attack time change while the attack runs goes on from the level reached,
// so a shortened attack reaches full level while the unchanged one is still
// rising.
TEST(SynthVoiceControlTests, Render_AttackTimeChangeDuringAttack_ReachesFullLevelSooner)
{
	// ARRANGE
	glirps::test_support::TestProgramStorage storage;
	static_cast<void>(makeSustainedProgram(storage));
	storage.voice_storage.front().envelope = glirps::EnvelopeSpec{.attack_seconds = 2.0f,
		.decay_seconds = 0.006f,
		.sustain_level = 1.0f,
		.release_seconds = 0.006f};
	const glirps::SoundProgram program = storage.program;
	const StartedInstance unchanged(program);
	const StartedInstance shortened(program);
	static_cast<void>(renderTickSamples(unchanged, 2));
	static_cast<void>(renderTickSamples(shortened, 2));

	// ACT: the control applies from the next evaluated tick, so skip it.
	shortened.update(voiceParams(0,
		envelopeControl(glirps::VoiceControlFlag::attack_seconds, {.envelope = {.attack_seconds = 0.002f}})));
	static_cast<void>(renderTickSamples(unchanged, 1));
	static_cast<void>(renderTickSamples(shortened, 1));
	const float rising = peakOf(renderTickSamples(unchanged, 3));
	const float reached = peakOf(renderTickSamples(shortened, 3));

	// ASSERT
	EXPECT_GT(reached, 0.1f);
	EXPECT_LT(rising, reached * 0.2f);
}

// A decay time change while the level decays goes on from the level reached,
// so a shortened decay settles at the sustain level while the unchanged one is
// still falling.
TEST(SynthVoiceControlTests, Render_DecayTimeChangeDuringDecay_SettlesAtSustainSooner)
{
	// ARRANGE
	glirps::test_support::TestProgramStorage storage;
	static_cast<void>(makeDecayingProgram(storage, glirps::RaisedSustain::rise));
	storage.voice_storage.front().envelope.decay_seconds = 8.0f;
	const glirps::SoundProgram program = storage.program;
	const StartedInstance unchanged(program);
	const StartedInstance shortened(program);
	static_cast<void>(renderTickSamples(unchanged, 3));
	static_cast<void>(renderTickSamples(shortened, 3));

	// ACT: the control applies from the next evaluated tick, so skip it.
	shortened.update(voiceParams(0,
		envelopeControl(glirps::VoiceControlFlag::decay_seconds, {.envelope = {.decay_seconds = 0.006f}})));
	static_cast<void>(renderTickSamples(unchanged, 1));
	static_cast<void>(renderTickSamples(shortened, 1));
	const float falling = peakOf(renderTickSamples(unchanged, 4));
	const float settled = peakOf(renderTickSamples(shortened, 4));

	// ASSERT
	EXPECT_GT(settled, 0.02f);
	EXPECT_LT(settled, falling * 0.6f);
}
