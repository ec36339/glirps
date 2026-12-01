#include "glirps/glirps.hpp"
#include "glirps/glirps_handles.hpp"

#include "SoundProgramTestSupport.hpp"
#include "SynthApiTestSupport.hpp"

#include <gtest/gtest.h>

#include <cstdint>
#include <limits>
#include <vector>

// Headless integration tests for the shared filter overrides of
// `ControlParams` in `glirps/glirps.hpp`, observed in the blocks
// `synthEvaluateTick` emits.
using glirps::test_support::makeSustainedProgram;
using glirps::test_support::test_oversampling_factor;
using glirps::test_support::test_sample_rate_hz;

namespace
{
	// A configured synth with grit off, so block values are not quantized,
	// and one started, gated sustained instance of `program`.
	class StartedInstance
	{
	public:
		explicit StartedInstance(const glirps::SoundProgram& program, glirps::ControlParams initial = {})
			: owner_(glirps::synthCreate(1, 4).synth)
		{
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
	program.filter.tables.has_resonance = true;
	program.filter.tables.resonance = glirps::test_support::makeFloatTable(storage, {1.0f, 2.0f, 3.0f, 4.0f});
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
