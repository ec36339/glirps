#include "glirps/glirps.hpp"
#include "glirps/glirps_handles.hpp"
#include "impl/Envelope.hpp"

#include "SoundProgramTestSupport.hpp"
#include "SynthApiTestSupport.hpp"

#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <span>
#include <string>
#include <utility>
#include <vector>

// A live envelope change reaches a consumer that renders in sub-blocks and
// applies only the last block due in each one, and sending the same envelope
// on several blocks leaves the sound unchanged.
using glirps::test_support::makeSustainedProgram;
using glirps::test_support::peakOf;
using glirps::test_support::test_oversampling_factor;

namespace
{
	// One emitted block and the sub-block span it was given.
	struct PlacedBlock
	{
		glirps::ParameterBlock block;
		glirps::TickSubBlockSpan span;
	};

	// A configured synth with grit off, so block values are not quantized,
	// and one started, gated sustained instance of `program`.
	class SubBlockInstance
	{
	public:
		SubBlockInstance(const glirps::SoundProgram& program, std::uint32_t sample_rate_hz, float grit_scale = 0.0f)
			: owner_(glirps::synthCreate(1, 4).synth)
		{
			glirps::synthConfigure(owner_.get(), sample_rate_hz, test_oversampling_factor);
			glirps::synthSetGritScale(owner_.get(), grit_scale);
			instance_ = glirps::synthStart(owner_.get(), program, 0, 0, {}).instance;
			glirps::synthSetGate(owner_.get(), instance_, true);
		}

		[[nodiscard]] glirps::SynthHandle synth() const { return owner_.get(); }

		void update(const glirps::ControlParams& params) const
		{
			glirps::synthUpdateControlParams(owner_.get(), instance_, params);
		}

		void setGate(bool gate_on) const { glirps::synthSetGate(owner_.get(), instance_, gate_on); }

		// Evaluates one base tick and returns its blocks with their spans.
		[[nodiscard]] std::vector<PlacedBlock> evaluate() const
		{
			const std::uint32_t count = glirps::synthGetBlocksPerBaseTick(owner_.get(), instance_);
			std::vector<glirps::ParameterBlock> blocks(count);
			std::vector<glirps::TickSubBlockSpan> spans(count);
			const std::uint32_t written = glirps::synthEvaluateTick(owner_.get(),
				instance_,
				glirps::shims::toSpan(blocks),
				glirps::shims::toSpan(spans));
			std::vector<PlacedBlock> placed;
			placed.reserve(written);
			for (std::uint32_t t = 0; t < written; ++t)
				placed.push_back(PlacedBlock{.block = blocks.at(t), .span = spans.at(t)});
			return placed;
		}

	private:
		glirps::SynthOwner owner_;
		glirps::ChipInstanceHandle instance_;
	};

	// How a consumer applies the blocks due in one sub-block.
	enum class SubBlockPolicy : std::uint8_t
	{
		// Only the last block due, as `ControlGrid::subBlockForTick`'s "the
		// later one wins" allows.
		last_block_wins,
		// Every block due, in order, as glirps-js does.
		every_block,
	};

	// Renders `blocks`, which start at sub-block 0 and cover a whole number of
	// sub-blocks, the way a consumer that renders in sub-blocks does: before
	// each sub-block it applies the blocks due there under `policy`.
	[[nodiscard]] std::vector<float>
	renderInSubBlocks(glirps::SynthHandle synth, const std::vector<PlacedBlock>& blocks, SubBlockPolicy policy)
	{
		const std::uint64_t sub_block_count = blocks.empty() ? 0 : blocks.back().span.next_start;
		std::vector<float> output(sub_block_count * glirps::sub_block_frame_count, 0.0f);
		auto next = blocks.begin();
		for (std::uint64_t sub_block = 0; sub_block < sub_block_count; ++sub_block)
		{
			const glirps::ParameterBlock* last = nullptr;
			for (; next != blocks.end() && next->span.start == sub_block; ++next)
			{
				if (policy == SubBlockPolicy::every_block)
					glirps::synthApplyBlock(synth, next->block);
				last = &next->block;
			}
			if (policy == SubBlockPolicy::last_block_wins && last != nullptr)
				glirps::synthApplyBlock(synth, *last);
			glirps::synthRender(synth,
				glirps::shims::toSpan(std::span<float>(output).subspan(sub_block * glirps::sub_block_frame_count,
					glirps::sub_block_frame_count)));
		}
		return output;
	}

	// `ControlParams` setting voice 0's sustain level alone.
	[[nodiscard]] glirps::ControlParams sustainParams(float sustain_level)
	{
		glirps::ControlParams params;
		params.voices.at(0).flags = glirps::VoiceControlFlag::sustain_level;
		params.voices.at(0).envelope.sustain_level = sustain_level;
		return params;
	}

	// The sub-block at which base tick `tick` starts, counted from the
	// instance's first block.
	[[nodiscard]] std::uint64_t firstSubBlockOfBaseTick(std::uint64_t tick, std::uint32_t sample_rate_hz)
	{
		return tick * sample_rate_hz / glirps::control_grid_base_rate_hz / glirps::sub_block_frame_count;
	}

	// A sustained voice at a pitch high enough that a few sub-blocks hold
	// whole cycles, so their peak follows the envelope, with `sustain_level`
	// and `tick_multiplier`.
	[[nodiscard]] glirps::SoundProgram makeHighProgram(glirps::test_support::TestProgramStorage& storage,
		std::uint32_t tick_multiplier,
		float sustain_level)
	{
		static_cast<void>(makeSustainedProgram(storage));
		storage.program.base_pitch = glirps::Pitch{.semitone = 72, .cents = 0};
		storage.voice_storage.front().envelope.sustain_level = sustain_level;
		storage.program.grit.tick_multiplier = tick_multiplier;
		return storage.program;
	}

	struct SubBlockCase
	{
		std::uint32_t sample_rate_hz;
		std::uint32_t tick_multiplier;
	};

	class SynthEnvelopeSubBlockTests : public testing::TestWithParam<SubBlockCase>
	{
	};

	std::string subBlockCaseName(const testing::TestParamInfo<SubBlockCase>& info)
	{
		return std::to_string(info.param.sample_rate_hz) + "Hz_x" + std::to_string(info.param.tick_multiplier);
	}
}

// A sustain level changed on every base tick is heard on every base tick,
// for a consumer that applies only the last block due in each sub-block, even
// where an effective tick is shorter than a sub-block and so block 0 of a
// base tick shares its sub-block with block 1. Which base ticks are hit
// repeats every 32, counted from the instance's first, so 64 in a row cover
// every one of them twice.
TEST_P(SynthEnvelopeSubBlockTests, LastBlockWins_SustainChangedEveryBaseTick_HeardEveryTime)
{
	// ARRANGE
	const auto [sample_rate_hz, tick_multiplier] = GetParam();
	constexpr std::uint64_t base_tick_count = 64;
	constexpr std::uint64_t measured_sub_blocks = 4;
	constexpr float low_sustain = 0.25f;
	constexpr float high_sustain = 1.0f;
	glirps::test_support::TestProgramStorage storage;
	const glirps::SoundProgram program = makeHighProgram(storage, tick_multiplier, 0.5f);
	glirps::test_support::TestProgramStorage full_storage;
	const glirps::SoundProgram full_program = makeHighProgram(full_storage, tick_multiplier, high_sustain);
	const SubBlockInstance sound(program, sample_rate_hz);
	const SubBlockInstance full_sound(full_program, sample_rate_hz);
	std::vector<PlacedBlock> full_blocks;
	std::vector<float> sustains;
	std::vector<PlacedBlock> blocks;
	for (std::uint64_t tick = 0; tick < base_tick_count; ++tick)
	{
		sustains.push_back(tick % 2 == 0 ? low_sustain : high_sustain);
		sound.update(sustainParams(sustains.back()));
		const std::vector<PlacedBlock> tick_blocks = sound.evaluate();
		ASSERT_EQ(tick_blocks.size(), tick_multiplier);
		blocks.insert(blocks.end(), tick_blocks.begin(), tick_blocks.end());
		const std::vector<PlacedBlock> full_tick_blocks = full_sound.evaluate();
		full_blocks.insert(full_blocks.end(), full_tick_blocks.begin(), full_tick_blocks.end());
	}
	// The level at full sustain, from an instance held there throughout.
	const std::vector<float> full_output
		= renderInSubBlocks(full_sound.synth(), full_blocks, SubBlockPolicy::last_block_wins);
	const float full = peakOf(std::span<const float>(full_output).last(full_output.size() / 2));

	// ACT
	const std::vector<float> output = renderInSubBlocks(sound.synth(), blocks, SubBlockPolicy::last_block_wins);

	// ASSERT
	// The peak of each base tick's last sub-blocks, by when the level has
	// settled on that tick's sustain, against the sustain the tick set.
	std::vector<float> peaks;
	for (std::uint64_t tick = 0; tick < base_tick_count; ++tick)
	{
		const std::uint64_t end = firstSubBlockOfBaseTick(tick + 1, sample_rate_hz);
		peaks.push_back(
			peakOf(std::span<const float>(output).subspan((end - measured_sub_blocks) * glirps::sub_block_frame_count,
				measured_sub_blocks * glirps::sub_block_frame_count)));
	}
	ASSERT_GT(full, 0.1f);
	std::vector<std::uint64_t> unheard;
	for (std::uint64_t tick = 0; tick < base_tick_count; ++tick)
		if (std::abs(peaks.at(tick) - (sustains.at(tick) * full)) > 0.1f * full)
			unheard.push_back(tick);
	EXPECT_TRUE(unheard.empty()) << "base ticks whose sustain change was not heard: "
								 << testing::PrintToString(unheard);
}

INSTANTIATE_TEST_SUITE_P(SubBlockGrids,
	SynthEnvelopeSubBlockTests,
	testing::Values(SubBlockCase{.sample_rate_hz = 44100, .tick_multiplier = 14},
		SubBlockCase{.sample_rate_hz = 44100, .tick_multiplier = 15},
		SubBlockCase{.sample_rate_hz = 44100, .tick_multiplier = 16},
		SubBlockCase{.sample_rate_hz = 48000, .tick_multiplier = 16}),
	subBlockCaseName);

namespace
{
	struct EnvelopeFlags
	{
		bool rate_counter_delay;
		glirps::RaisedSustain raised_sustain;
		bool snap_sustain_changes;
	};

	class EnvelopeRepeatedSendTests : public testing::TestWithParam<EnvelopeFlags>
	{
	};

	std::string envelopeFlagsName(const testing::TestParamInfo<EnvelopeFlags>& info)
	{
		const auto raised = [](glirps::RaisedSustain mode)
		{
			switch (mode)
			{
			case glirps::RaisedSustain::rise:
				return "_Rise";
			case glirps::RaisedSustain::hold:
				return "_Hold";
			case glirps::RaisedSustain::sid_fall:
				break;
			}
			return "_SidFall";
		};
		return std::string(info.param.rate_counter_delay ? "Delay" : "NoDelay") + raised(info.param.raised_sustain)
			+ (info.param.snap_sustain_changes ? "_Snap" : "");
	}

	struct EnvelopeValues
	{
		float attack_seconds;
		float decay_seconds;
		float release_seconds;
		float sustain_level;
	};

	void setValues(glirps::impl::Envelope& envelope, const EnvelopeValues& values)
	{
		envelope.setRatesInSeconds(values.attack_seconds,
			values.decay_seconds,
			values.release_seconds,
			values.sustain_level);
	}
}

// Setting an envelope to the values it already has changes its level on no
// frame, once per block or several times in a row with no frame between,
// through attack, decay, sustain, live changes that lower and raise the
// sustain level and change the rates, and release.
TEST_P(EnvelopeRepeatedSendTests, SameValuesSentAgain_LevelMatchesFrameByFrame)
{
	// ARRANGE
	const EnvelopeFlags flags = GetParam();
	constexpr std::uint32_t sample_rate_hz = 48000;
	// One effective tick at ×16.
	constexpr std::uint32_t frames_per_block = 60;
	constexpr std::uint32_t sends_per_block = 3;
	constexpr std::uint32_t total_frames = 24000;
	constexpr std::uint32_t gate_off_frame = 18000;
	struct Change
	{
		std::uint32_t frame;
		EnvelopeValues values;
	};
	// Starts in attack, changes in attack, then in decay, in sustain (lower,
	// raised, and new rates), and in release.
	const std::vector<Change> changes{
		{.frame = 0,
			.values
			= {.attack_seconds = 0.03f, .decay_seconds = 0.08f, .release_seconds = 0.1f, .sustain_level = 0.5f}},
		{.frame = 600,
			.values
			= {.attack_seconds = 0.05f, .decay_seconds = 0.08f, .release_seconds = 0.1f, .sustain_level = 0.5f}},
		{.frame = 3600,
			.values
			= {.attack_seconds = 0.05f, .decay_seconds = 0.12f, .release_seconds = 0.1f, .sustain_level = 0.4f}},
		{.frame = 9000,
			.values
			= {.attack_seconds = 0.05f, .decay_seconds = 0.12f, .release_seconds = 0.1f, .sustain_level = 0.2f}},
		{.frame = 12000,
			.values
			= {.attack_seconds = 0.05f, .decay_seconds = 0.12f, .release_seconds = 0.1f, .sustain_level = 0.7f}},
		{.frame = 15000,
			.values
			= {.attack_seconds = 0.05f, .decay_seconds = 0.03f, .release_seconds = 0.2f, .sustain_level = 0.6f}},
		{.frame = 20000,
			.values
			= {.attack_seconds = 0.05f, .decay_seconds = 0.03f, .release_seconds = 0.08f, .sustain_level = 0.6f}},
	};
	glirps::impl::Envelope once(sample_rate_hz);
	glirps::impl::Envelope repeated(sample_rate_hz);
	for (glirps::impl::Envelope* envelope : {&once, &repeated})
	{
		envelope->setBehavior({.rate_counter_delay = flags.rate_counter_delay,
			.raised_sustain = flags.raised_sustain,
			.snap_sustain_changes = flags.snap_sustain_changes});
	}
	EnvelopeValues current = changes.front().values;
	auto next_change = changes.begin();
	std::vector<std::uint32_t> differing_frames;

	// ACT
	for (std::uint32_t frame = 0; frame < total_frames; ++frame)
	{
		if (next_change != changes.end() && next_change->frame == frame)
		{
			current = next_change->values;
			setValues(once, current);
			setValues(repeated, current);
			++next_change;
		}
		if (frame % frames_per_block == 0)
			for (std::uint32_t send = 0; send < sends_per_block; ++send)
				setValues(repeated, current);
		if (frame == 0 || frame == gate_off_frame)
		{
			once.setGate(frame == 0);
			repeated.setGate(frame == 0);
		}
		if (once.advance() != repeated.advance())
			differing_frames.push_back(frame);
	}

	// ASSERT
	EXPECT_TRUE(differing_frames.empty()) << differing_frames.size() << " frames differ, the first at "
										  << (differing_frames.empty() ? 0U : differing_frames.front());
}

INSTANTIATE_TEST_SUITE_P(EnvelopeFlags,
	EnvelopeRepeatedSendTests,
	testing::Values(EnvelopeFlags{.rate_counter_delay = false,
						.raised_sustain = glirps::RaisedSustain::rise,
						.snap_sustain_changes = false},
		EnvelopeFlags{.rate_counter_delay = true,
			.raised_sustain = glirps::RaisedSustain::rise,
			.snap_sustain_changes = false},
		EnvelopeFlags{.rate_counter_delay = false,
			.raised_sustain = glirps::RaisedSustain::hold,
			.snap_sustain_changes = false},
		EnvelopeFlags{.rate_counter_delay = true,
			.raised_sustain = glirps::RaisedSustain::hold,
			.snap_sustain_changes = false},
		EnvelopeFlags{.rate_counter_delay = false,
			.raised_sustain = glirps::RaisedSustain::sid_fall,
			.snap_sustain_changes = false},
		EnvelopeFlags{.rate_counter_delay = true,
			.raised_sustain = glirps::RaisedSustain::sid_fall,
			.snap_sustain_changes = false},
		EnvelopeFlags{.rate_counter_delay = true,
			.raised_sustain = glirps::RaisedSustain::rise,
			.snap_sustain_changes = true},
		EnvelopeFlags{.rate_counter_delay = true,
			.raised_sustain = glirps::RaisedSustain::sid_fall,
			.snap_sustain_changes = true}),
	envelopeFlagsName);

namespace
{
	// `blocks` with each voice's envelope kept only on the first block of a
	// base tick that carries it, as `synthEvaluateTick` sent it before every
	// block of the base tick carried it.
	[[nodiscard]] std::vector<PlacedBlock> envelopeOnFirstBlockOnly(std::vector<PlacedBlock> blocks,
		std::uint32_t blocks_per_base_tick)
	{
		for (std::size_t i = 0; i < blocks.size(); ++i)
			if (i % blocks_per_base_tick != 0)
				for (glirps::VoiceParameters& voice : blocks.at(i).block.voices)
					voice.has_envelope = false;
		return blocks;
	}
}

// A consumer that applies every block due in a sub-block, in order, applies
// a changed envelope several times in a row with no frame between. The
// output matches, sample for sample, one that applies it once per base tick,
// with the rate counter delay on and off, and each way of treating a sustain
// change.
TEST_P(EnvelopeRepeatedSendTests, EveryBlockApplied_EnvelopeOnEveryBlock_MatchesOnceSampleForSample)
{
	// ARRANGE
	const EnvelopeFlags flags = GetParam();
	constexpr std::uint32_t sample_rate_hz = 48000;
	constexpr std::uint32_t tick_multiplier = 16;
	constexpr std::uint64_t base_tick_count = 48;
	constexpr std::uint64_t gate_off_tick = 36;
	glirps::test_support::TestProgramStorage storage;
	static_cast<void>(makeSustainedProgram(storage));
	storage.voice_storage.front().envelope = glirps::EnvelopeSpec{.attack_seconds = 0.03f,
		.decay_seconds = 0.08f,
		.sustain_level = 0.5f,
		.release_seconds = 0.1f};
	storage.program.grit.tick_multiplier = tick_multiplier;
	storage.program.grit.enable_sid_adsr_delay_bug = flags.rate_counter_delay;
	storage.program.grit.raised_sustain = flags.raised_sustain;
	storage.program.grit.snap_sustain_changes = flags.snap_sustain_changes;
	// Grit on, as a program with these flags would play.
	const SubBlockInstance repeated_sound(storage.program, sample_rate_hz, 1.0f);
	const SubBlockInstance once_sound(storage.program, sample_rate_hz, 1.0f);
	std::vector<PlacedBlock> blocks;
	std::vector<PlacedBlock> once_blocks;
	for (std::uint64_t tick = 0; tick < base_tick_count; ++tick)
	{
		glirps::ControlParams params;
		glirps::VoiceControl& control = params.voices.at(0);
		if (tick == 1)
		{
			control.flags = glirps::VoiceControlFlag::attack_seconds;
			control.envelope.attack_seconds = 0.05f;
		}
		else if (tick == 8)
		{
			control.flags = glirps::VoiceControlFlag::sustain_level | glirps::VoiceControlFlag::decay_seconds;
			control.envelope.sustain_level = 0.3f;
			control.envelope.decay_seconds = 0.12f;
		}
		else if (tick == 18 || tick == 26)
		{
			control.flags = glirps::VoiceControlFlag::sustain_level;
			control.envelope.sustain_level = tick == 18 ? 0.7f : 0.2f;
		}
		else if (tick == 34)
		{
			control.flags = glirps::VoiceControlFlag::release_seconds;
			control.envelope.release_seconds = 0.2f;
		}
		for (const SubBlockInstance* sound : {&repeated_sound, &once_sound})
		{
			if (tick == gate_off_tick)
				sound->setGate(false);
			sound->update(params);
		}
		const std::vector<PlacedBlock> tick_blocks = repeated_sound.evaluate();
		const std::vector<PlacedBlock> once_tick_blocks = once_sound.evaluate();
		ASSERT_EQ(tick_blocks.size(), tick_multiplier);
		ASSERT_EQ(once_tick_blocks.size(), tick_multiplier);
		blocks.insert(blocks.end(), tick_blocks.begin(), tick_blocks.end());
		once_blocks.insert(once_blocks.end(), once_tick_blocks.begin(), once_tick_blocks.end());
	}
	const std::size_t envelope_blocks = static_cast<std::size_t>(std::ranges::count_if(blocks,
		[](const PlacedBlock& placed) { return placed.block.voices.at(0).has_envelope; }));
	once_blocks = envelopeOnFirstBlockOnly(std::move(once_blocks), tick_multiplier);

	// ACT
	const std::vector<float> repeated_output
		= renderInSubBlocks(repeated_sound.synth(), blocks, SubBlockPolicy::every_block);
	const std::vector<float> once_output
		= renderInSubBlocks(once_sound.synth(), once_blocks, SubBlockPolicy::every_block);

	// ASSERT
	// Five base ticks change the envelope, and each of their blocks carries it.
	EXPECT_EQ(envelope_blocks, 5u * tick_multiplier);
	EXPECT_GT(peakOf(repeated_output), 0.1f);
	ASSERT_EQ(repeated_output.size(), once_output.size());
	std::size_t differing = 0;
	for (std::size_t i = 0; i < repeated_output.size(); ++i)
		if (repeated_output.at(i) != once_output.at(i))
			++differing;
	EXPECT_EQ(differing, 0u);
}
