#include "glirps/glirps_render.hpp"

#include "BlockRendererApiTestSupport.hpp"

#include <gtest/gtest.h>

#include <cstddef>
#include <cstdint>
#include <vector>

// Headless integration tests for voice envelopes and gating in
// `glirps/glirps_render.hpp`.
using glirps::test_support::peakOf;
using glirps::test_support::test_frequency_hz;
using glirps::test_support::test_oversampling_factor;
using glirps::test_support::test_sample_rate_hz;
using glirps::test_support::test_seed;

// setVoiceEnvelope + setGate produce audio while gated on and reach
// isComplete after the gate is released and the tail finishes; resetState
// clears that completed state back to an inactive renderer.
TEST(BlockRendererEnvelopeTests, Envelope_GateOnThenOff_ProducesAudioThenCompletes)
{
	// ARRANGE
	const glirps::BlockRendererCreateResult created
		= glirps::blockRendererCreate(test_sample_rate_hz, test_oversampling_factor);
	ASSERT_TRUE(created);
	glirps::BlockRendererHandle renderer = created.renderer;
	glirps::blockRendererConfigureVoice(renderer,
		0,
		glirps::Waveform::sawtooth,
		test_frequency_hz,
		0.5f,
		1.0f,
		test_seed);
	// Rate index 0: the fastest preset, so the render-to-completion loop below
	// finishes quickly.
	glirps::blockRendererSetVoiceEnvelope(renderer, 0, 0, 0, 0, 0.5f);
	glirps::blockRendererSetGate(renderer, 0, true);

	// ACT: render while gated, then release and run to completion.
	std::vector<float> gated_samples(static_cast<std::size_t>(glirps::sub_block_frame_count) * 20);
	glirps::blockRendererRender(renderer, glirps::shims::toSpan(gated_samples));
	glirps::blockRendererSetGate(renderer, 0, false);

	bool complete = false;
	constexpr int max_blocks = 400;
	std::vector<float> tail_block(glirps::sub_block_frame_count);
	int blocks_run = 0;
	for (; blocks_run < max_blocks; ++blocks_run)
	{
		glirps::blockRendererRender(renderer, glirps::shims::toSpan(tail_block));
		if (glirps::blockRendererIsComplete(renderer))
		{
			complete = true;
			break;
		}
	}

	// ASSERT
	EXPECT_GT(peakOf(gated_samples), 0.0f);
	EXPECT_TRUE(complete);
	EXPECT_LT(blocks_run, max_blocks);

	// ACT: resetState returns the renderer to a fresh, reusable state; a
	// voice configured and gated on it afterward is no longer complete.
	glirps::blockRendererResetState(renderer);
	glirps::blockRendererConfigureVoice(renderer,
		0,
		glirps::Waveform::sawtooth,
		test_frequency_hz,
		0.5f,
		1.0f,
		test_seed);
	glirps::blockRendererSetVoiceEnvelope(renderer, 0, 0, 0, 0, 0.5f);
	glirps::blockRendererSetGate(renderer, 0, true);

	// ASSERT
	EXPECT_FALSE(glirps::blockRendererIsComplete(renderer));

	glirps::blockRendererDestroy(renderer);
}

namespace
{
	struct LowSustainRender
	{
		std::vector<float> samples;
		bool complete = false;
		float peak_of_last_block = 0.0f;
	};

	// Renders one pulse voice with `sustain_level` for `gated_blocks` blocks
	// with its gate on, releases it, and renders its tail.
	LowSustainRender renderAndRelease(float sustain_level, std::uint32_t gated_blocks)
	{
		// Longer than the release time of 0.5 s.
		constexpr std::uint32_t tail_blocks = 400;
		LowSustainRender render;
		const glirps::BlockRendererCreateResult created
			= glirps::blockRendererCreate(test_sample_rate_hz, test_oversampling_factor);
		if (!created)
			return render;
		glirps::BlockRendererHandle renderer = created.renderer;
		glirps::blockRendererConfigureVoice(renderer,
			0,
			glirps::Waveform::pulse,
			test_frequency_hz,
			0.5f,
			1.0f,
			test_seed);
		glirps::blockRendererSetVoiceEnvelopeSeconds(renderer, 0, 0.1f, 0.5f, 0.5f, sustain_level);
		glirps::blockRendererSetGate(renderer, 0, true);

		std::vector<float> block(glirps::sub_block_frame_count);
		for (std::uint32_t i = 0; i < gated_blocks + tail_blocks; ++i)
		{
			if (i == gated_blocks)
				glirps::blockRendererSetGate(renderer, 0, false);
			glirps::blockRendererRender(renderer, glirps::shims::toSpan(block));
			render.samples.insert(render.samples.end(), block.begin(), block.end());
		}
		render.complete = glirps::blockRendererIsComplete(renderer);
		render.peak_of_last_block = peakOf(block);
		glirps::blockRendererDestroy(renderer);
		return render;
	}
}

// A voice with a sustain level at or below 0.001 renders the same samples as
// one with a sustain level of 0, however far its envelope is when released,
// and completes.
TEST(BlockRendererEnvelopeTests, Release_SilentSustainLevel_MatchesZeroSustainAndCompletes)
{
	// Blocks of 64 frames that end during the attack, the decay, and the
	// sustain.
	for (const std::uint32_t gated_blocks : {40u, 200u, 600u})
	{
		const LowSustainRender zero_sustain = renderAndRelease(0.0f, gated_blocks);
		for (const float sustain_level : {1.0e-45f, 1.0e-30f, 0.0005f, 0.001f})
		{
			SCOPED_TRACE(testing::Message() << "sustain " << sustain_level << ", gated blocks " << gated_blocks);

			// ACT
			const LowSustainRender render = renderAndRelease(sustain_level, gated_blocks);

			// ASSERT
			EXPECT_TRUE(render.complete);
			EXPECT_EQ(render.samples, zero_sustain.samples);
			EXPECT_LT(render.peak_of_last_block, 1.0e-6f);
		}
	}
}
