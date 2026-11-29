#include "glirps/glirps.hpp"
#include "glirps/glirps_handles.hpp"

#include "SoundProgramTestSupport.hpp"
#include "SynthApiTestSupport.hpp"

#include <gtest/gtest.h>

#include <algorithm>
#include <cstdint>
#include <vector>

// Headless integration tests for the synth lifecycle free functions in
// `glirps/glirps.hpp` (create, configure, start, completion, release).
namespace
{
	// A one-voice program with an instant attack and fast release.
	// `release_tick` makes it a one-shot: the chip-wide gate releases itself
	// at that base tick.
	glirps::SoundProgram makeOneShotProgram(glirps::test_support::TestProgramStorage& storage,
		std::uint32_t release_tick)
	{
		storage.program.base_pitch = glirps::Pitch{.semitone = 36, .cents = 0};
		storage.program.gate.has_release_subtick = true;
		storage.program.gate.release_subtick = release_tick * glirps::subticks_per_base_tick;
		glirps::VoiceProgram voice;
		voice.waveform = glirps::Waveform::triangle;
		voice.gain = 1.0f;
		voice.envelope = glirps::EnvelopeSpec{.attack_seconds = 0.002f,
			.decay_seconds = 0.006f,
			.sustain_level = 1.0f,
			.release_seconds = 0.006f};
		glirps::test_support::setVoices(storage, {voice});
		return storage.program;
	}
}

using glirps::test_support::makeSustainedProgram;
using glirps::test_support::renderOneBaseTick;
using glirps::test_support::test_oversampling_factor;
using glirps::test_support::test_sample_rate_hz;

// A one-shot instance runs create -> configure -> start -> the per-tick
// evaluate/apply/render loop, produces non-silent output, and reports
// `synthIsComplete` once its release tail finishes; then release and destroy.
TEST(SynthLifecycleTests, OneShotLifecycle_RunToCompletion_ProducesAudioThenCompletes)
{
	// ARRANGE
	glirps::test_support::TestProgramStorage storage;
	const glirps::SoundProgram program = makeOneShotProgram(storage, 3);
	const glirps::CreateResult created = glirps::synthCreate(8, 32);
	ASSERT_TRUE(created);
	const glirps::SynthOwner synth_owner(created.synth);
	const glirps::SynthHandle synth = synth_owner.get();
	glirps::synthConfigure(synth, test_sample_rate_hz, test_oversampling_factor);

	// ACT
	const glirps::StartResult started = glirps::synthStart(synth, program, 0);
	ASSERT_TRUE(started);

	float peak = 0.0f;
	bool complete = false;
	constexpr int max_ticks = 400;
	int ticks_run = 0;
	for (; ticks_run < max_ticks; ++ticks_run)
	{
		peak = std::max(peak, renderOneBaseTick(synth, started.instance));
		if (glirps::synthIsComplete(synth, started.instance))
		{
			complete = true;
			break;
		}
	}

	// ASSERT: audible while playing, and eventually complete.
	EXPECT_GT(peak, 0.0f);
	EXPECT_TRUE(complete);
	EXPECT_LT(ticks_run, max_ticks);

	glirps::synthRelease(synth, started.instance);
}

// `synthStart` returns a falsy `StartResult` carrying the expected `StartError`
// once every chip-instance slot is taken.
TEST(SynthLifecycleTests, Start_WhenChipInstancesExhausted_ReturnsFalsyWithError)
{
	// ARRANGE: a single chip-instance slot.
	glirps::test_support::TestProgramStorage storage;
	const glirps::SoundProgram program = makeSustainedProgram(storage);
	const glirps::CreateResult created = glirps::synthCreate(1, 4);
	ASSERT_TRUE(created);
	glirps::SynthHandle synth = created.synth;
	glirps::synthConfigure(synth, test_sample_rate_hz, test_oversampling_factor);

	// ACT
	const glirps::StartResult first = glirps::synthStart(synth, program, 0);
	const glirps::StartResult second = glirps::synthStart(synth, program, 0);

	// ASSERT
	EXPECT_TRUE(first);
	EXPECT_FALSE(second);
	EXPECT_TRUE(second.instance.isNull());
	EXPECT_EQ(second.error, glirps::StartError::chip_instances_exhausted);

	glirps::synthDestroy(synth);
}

// `synthCreate` returns a falsy `CreateResult` carrying `invalid_arguments`
// for a zero pool size, and a truthy result with a valid handle for nonzero
// sizes.
TEST(SynthLifecycleTests, Create_ZeroPoolSize_ReturnsFalsyWithInvalidArguments)
{
	// ACT
	const glirps::CreateResult zero_instances = glirps::synthCreate(0, 4);
	const glirps::CreateResult zero_voices = glirps::synthCreate(4, 0);
	const glirps::CreateResult valid = glirps::synthCreate(4, 4);

	// ASSERT
	EXPECT_FALSE(zero_instances);
	EXPECT_EQ(zero_instances.error, glirps::CreateError::invalid_arguments);
	EXPECT_FALSE(zero_voices);
	EXPECT_EQ(zero_voices.error, glirps::CreateError::invalid_arguments);
	EXPECT_TRUE(valid);

	glirps::synthDestroy(valid.synth);
	glirps::synthDestroy(zero_instances.synth);
	glirps::synthDestroy(zero_voices.synth);
}

namespace
{
	struct ReleasedRender
	{
		std::vector<float> tick_peaks;
		bool complete = false;
	};

	// Plays a sustained program with `sustain_level`, closes its gate after
	// `gated_ticks` base ticks, and renders it for a second or until it
	// completes. Returns the peak of every base tick.
	ReleasedRender renderSustainedAndRelease(float sustain_level, std::uint32_t gated_ticks)
	{
		glirps::test_support::TestProgramStorage storage;
		const glirps::SoundProgram program = makeSustainedProgram(storage);
		storage.voice_storage.at(0).envelope = glirps::EnvelopeSpec{.attack_seconds = 0.25f,
			.decay_seconds = 1.0f,
			.sustain_level = sustain_level,
			.release_seconds = 0.5f};

		ReleasedRender render;
		const glirps::CreateResult created = glirps::synthCreate(1, 4);
		if (!created)
			return render;
		const glirps::SynthOwner synth_owner(created.synth);
		const glirps::SynthHandle synth = synth_owner.get();
		glirps::synthConfigure(synth, test_sample_rate_hz, test_oversampling_factor);
		const glirps::StartResult started = glirps::synthStart(synth, program, 0);
		if (!started)
			return render;

		for (std::uint32_t tick = 0; tick < gated_ticks; ++tick)
			render.tick_peaks.push_back(renderOneBaseTick(synth, started.instance));
		glirps::synthSetGate(synth, started.instance, false);
		for (std::uint32_t tick = 0; tick < glirps::control_grid_base_rate_hz && !render.complete; ++tick)
		{
			render.tick_peaks.push_back(renderOneBaseTick(synth, started.instance));
			render.complete = glirps::synthIsComplete(synth, started.instance);
		}
		glirps::synthRelease(synth, started.instance);
		return render;
	}
}

// An instance with a sustain level at or below 0.001 sounds like one with a
// sustain level of 0, however far its envelope is when released, and
// completes.
TEST(SynthLifecycleTests, Release_SilentSustainLevel_MatchesZeroSustainAndCompletes)
{
	// Base ticks that end during the attack, the decay, and the sustain.
	for (const std::uint32_t gated_ticks : {5u, 20u, 100u})
	{
		const ReleasedRender zero_sustain = renderSustainedAndRelease(0.0f, gated_ticks);
		for (const float sustain_level : {1.0e-45f, 1.0e-30f, 0.0005f, 0.001f})
		{
			SCOPED_TRACE(testing::Message() << "sustain " << sustain_level << ", gated ticks " << gated_ticks);

			// ACT
			const ReleasedRender render = renderSustainedAndRelease(sustain_level, gated_ticks);

			// ASSERT
			EXPECT_TRUE(render.complete);
			EXPECT_EQ(render.tick_peaks, zero_sustain.tick_peaks);
		}
	}
}

// Each voice's routing reaches its own part of the blocks.
TEST(SynthLifecycleTests, EvaluateTick_VoiceFilterBypass_BlocksCarryEachVoicesValue)
{
	// ARRANGE
	glirps::test_support::TestProgramStorage storage;
	makeSustainedProgram(storage);
	const glirps::VoiceProgram filtered_voice = storage.voice_storage.front();
	glirps::VoiceProgram bypassing_voice = filtered_voice;
	bypassing_voice.bypass_filter = true;
	glirps::test_support::setVoices(storage, {filtered_voice, bypassing_voice});

	const glirps::CreateResult created = glirps::synthCreate(1, 2);
	ASSERT_TRUE(created);
	const glirps::SynthOwner synth(created.synth);
	glirps::synthConfigure(created.synth, test_sample_rate_hz, test_oversampling_factor);
	const glirps::StartResult started = glirps::synthStart(created.synth, storage.program, 0);
	ASSERT_TRUE(started);
	std::vector<glirps::ParameterBlock> blocks(glirps::synthGetBlocksPerBaseTick(created.synth, started.instance));

	// ACT
	const std::uint32_t written
		= glirps::synthEvaluateTick(created.synth, started.instance, glirps::shims::toSpan(blocks));

	// ASSERT
	ASSERT_GT(written, 0u);
	blocks.resize(written);
	for (const glirps::ParameterBlock& block : blocks)
	{
		EXPECT_FALSE(block.voices[0].bypass_filter);
		EXPECT_TRUE(block.voices[1].bypass_filter);
	}
}

// The routing applies from the start, before any block is evaluated or applied.
TEST(SynthLifecycleTests, Start_VoiceFilterBypass_RoutesBeforeFirstBlock)
{
	// ARRANGE
	const auto render_after_start = [](bool bypass_filter, glirps::FilterModeSet modes)
	{
		glirps::test_support::TestProgramStorage storage;
		makeSustainedProgram(storage);
		storage.voice_storage.front().bypass_filter = bypass_filter;
		storage.program.filter.modes = modes;
		storage.program.filter.cutoff_hz = 100.0f;

		std::vector<float> samples(glirps::test_support::frames_per_base_tick);
		const glirps::CreateResult created = glirps::synthCreate(1, 1);
		EXPECT_TRUE(created);
		if (!created)
			return samples;
		const glirps::SynthOwner synth(created.synth);
		glirps::synthConfigure(created.synth, test_sample_rate_hz, test_oversampling_factor);
		EXPECT_TRUE(glirps::synthStart(created.synth, storage.program, 0));
		glirps::synthRender(created.synth, glirps::shims::toSpan(samples));
		return samples;
	};

	// ACT
	const std::vector<float> bypassing = render_after_start(true, {.lowpass = true});
	const std::vector<float> filtered = render_after_start(false, {.lowpass = true});
	const std::vector<float> without_filter = render_after_start(false, {.lowpass = false});

	// ASSERT: bypassing sounds exactly like having no filter. The filtered
	// render shows that the filter would otherwise be heard.
	EXPECT_GT(glirps::test_support::peakOf(without_filter), 0.0f);
	EXPECT_NE(filtered, without_filter);
	EXPECT_EQ(bypassing, without_filter);
}
