#include "glirps/glirps_render.hpp"

#include "BlockRendererApiTestSupport.hpp"

#include <gtest/gtest.h>

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <vector>

// Headless integration tests for the shared filter in
// `glirps/glirps_render.hpp`.
using glirps::test_support::peakOf;
using glirps::test_support::test_oversampling_factor;
using glirps::test_support::test_sample_rate_hz;
using glirps::test_support::test_seed;

// setFilter + setFilterCutoff sweep the shared filter over a render and still
// produce non-silent audio.
TEST(BlockRendererFilterTests, Filter_CutoffSweep_ProducesNonSilentAudio)
{
	// ARRANGE
	const glirps::BlockRendererCreateResult created
		= glirps::blockRendererCreate(test_sample_rate_hz, test_oversampling_factor);
	ASSERT_TRUE(created);
	glirps::BlockRendererHandle renderer = created.renderer;
	constexpr std::uint32_t frame_count = test_sample_rate_hz / 4;
	glirps::blockRendererConfigureVoice(renderer, 0, glirps::Waveform::sawtooth, 110.0f, 0.5f, 1.0f, test_seed);
	glirps::blockRendererSetFilter(renderer, 8000.0f, 4.0f, glirps::FilterMode::lowpass, 0.0f);
	glirps::blockRendererSetGate(renderer, 0, true);

	// ACT: sweep cutoff exponentially from 8000 Hz down to 200 Hz.
	std::vector<float> samples(frame_count);
	for (std::uint32_t frame = 0; frame < frame_count; ++frame)
	{
		const float t = static_cast<float>(frame) / static_cast<float>(frame_count - 1);
		glirps::blockRendererSetFilterCutoff(renderer, 8000.0f * std::pow(200.0f / 8000.0f, t));
		samples.at(frame) = glirps::blockRendererRenderOne(renderer);
	}

	// ASSERT
	EXPECT_GT(peakOf(samples), 0.0f);

	glirps::blockRendererDestroy(renderer);
}

// setFilterSaturation changes the filter's feedback-path waveshaping; with a
// filter mode enabled, two different saturation amounts render differently
// for an otherwise identical setup.
TEST(BlockRendererFilterTests, FilterSaturation_DifferentAmounts_ProduceDifferentOutput)
{
	// ARRANGE
	const glirps::BlockRendererCreateResult created
		= glirps::blockRendererCreate(test_sample_rate_hz, test_oversampling_factor);
	ASSERT_TRUE(created);
	glirps::BlockRendererHandle renderer = created.renderer;
	glirps::blockRendererConfigureVoice(renderer, 0, glirps::Waveform::sawtooth, 110.0f, 0.5f, 1.0f, test_seed);
	glirps::blockRendererSetFilter(renderer, 400.0f, 8.0f, glirps::FilterMode::lowpass, 0.0f);
	glirps::blockRendererSetGate(renderer, 0, true);

	// ACT: render at zero saturation, then reset and render the identical
	// setup again with saturation raised.
	std::vector<float> unsaturated_samples(static_cast<std::size_t>(glirps::sub_block_frame_count) * 10);
	glirps::blockRendererRender(renderer, glirps::shims::toSpan(unsaturated_samples));

	glirps::blockRendererReconfigure(renderer, test_sample_rate_hz, test_oversampling_factor);
	glirps::blockRendererResetState(renderer);
	glirps::blockRendererConfigureVoice(renderer, 0, glirps::Waveform::sawtooth, 110.0f, 0.5f, 1.0f, test_seed);
	glirps::blockRendererSetFilter(renderer, 400.0f, 8.0f, glirps::FilterMode::lowpass, 0.0f);
	glirps::blockRendererSetFilterSaturation(renderer, 5.0f);
	glirps::blockRendererSetGate(renderer, 0, true);
	std::vector<float> saturated_samples(static_cast<std::size_t>(glirps::sub_block_frame_count) * 10);
	glirps::blockRendererRender(renderer, glirps::shims::toSpan(saturated_samples));

	// ASSERT
	EXPECT_NE(unsaturated_samples, saturated_samples);

	glirps::blockRendererDestroy(renderer);
}

namespace
{
	constexpr std::uint32_t routing_frame_count = glirps::sub_block_frame_count * 40;
	// The largest rounding difference between one render of two voices and the
	// sum of their separate renders.
	constexpr float routing_tolerance = 1.0e-5f;

	// How one render routes its two voices: a low sawtooth on voice 0 and a
	// high pulse on voice 1. A gain of 0 leaves a voice out of the output.
	struct RoutingSetup
	{
		float low_gain = 1.0f;
		float high_gain = 1.0f;
		bool bypass_low = false;
		bool bypass_high = false;
		bool use_filter = true;
	};

	void startTwoVoices(glirps::BlockRendererHandle renderer, const RoutingSetup& setup)
	{
		glirps::blockRendererConfigureVoice(renderer,
			0,
			glirps::Waveform::sawtooth,
			110.0f,
			0.5f,
			setup.low_gain,
			test_seed);
		glirps::blockRendererConfigureVoice(renderer,
			1,
			glirps::Waveform::pulse,
			1760.0f,
			0.5f,
			setup.high_gain,
			test_seed);
		glirps::blockRendererSetGate(renderer, 0, true);
		glirps::blockRendererSetGate(renderer, 1, true);
	}

	std::vector<float> renderRouted(const RoutingSetup& setup)
	{
		const glirps::BlockRendererCreateResult created
			= glirps::blockRendererCreate(test_sample_rate_hz, test_oversampling_factor);
		EXPECT_TRUE(created);
		std::vector<float> samples(routing_frame_count);
		if (!created)
			return samples;
		// A new renderer has no filter response selected.
		if (setup.use_filter)
			glirps::blockRendererSetFilter(created.renderer, 300.0f, 2.0f, glirps::FilterMode::lowpass, 0.0f);
		startTwoVoices(created.renderer, setup);
		glirps::blockRendererSetVoiceFilterBypass(created.renderer, 0, setup.bypass_low);
		glirps::blockRendererSetVoiceFilterBypass(created.renderer, 1, setup.bypass_high);
		glirps::blockRendererRender(created.renderer, glirps::shims::toSpan(samples));
		glirps::blockRendererDestroy(created.renderer);
		return samples;
	}
}

// With every voice bypassing, the selected response has no effect on the output.
TEST(BlockRendererFilterTests, VoiceFilterBypass_AllVoices_ResponseHasNoEffect)
{
	// ARRANGE / ACT
	const std::vector<float> bypassed = renderRouted({.bypass_low = true, .bypass_high = true});
	const std::vector<float> without_filter = renderRouted({.use_filter = false});
	const std::vector<float> all_filtered = renderRouted({});

	// ASSERT
	EXPECT_EQ(bypassed, without_filter);
	EXPECT_NE(bypassed, all_filtered);
}

// A filtered voice and a bypassing voice sound as they would on their own.
TEST(BlockRendererFilterTests, VoiceFilterBypass_Mixed_EqualsSumOfSeparateRenders)
{
	// ARRANGE / ACT
	const std::vector<float> mixed = renderRouted({.bypass_high = true});
	const std::vector<float> filtered_low = renderRouted({.high_gain = 0.0f});
	const std::vector<float> dry_high = renderRouted({.low_gain = 0.0f, .use_filter = false});

	// ASSERT
	EXPECT_GT(peakOf(filtered_low), 0.0f);
	EXPECT_GT(peakOf(dry_high), 0.0f);
	for (std::size_t i = 0; i < mixed.size(); ++i)
		ASSERT_NEAR(mixed.at(i), filtered_low.at(i) + dry_high.at(i), routing_tolerance) << "frame " << i;
}

// With no filter response selected, routing changes nothing, bit for bit.
TEST(BlockRendererFilterTests, VoiceFilterBypass_NoFilterResponse_OutputIsIdentical)
{
	// ARRANGE / ACT
	const std::vector<float> routed = renderRouted({.bypass_high = true, .use_filter = false});
	const std::vector<float> unrouted = renderRouted({.use_filter = false});

	// ASSERT
	EXPECT_EQ(routed, unrouted);
}

// `blockRendererResetState` routes every voice through the filter again.
TEST(BlockRendererFilterTests, ResetState_AfterBypass_RestoresFiltering)
{
	// ARRANGE: two renderers that differ only in the routing chosen before the
	// reset.
	const auto render_after_reset = [](bool bypass_before_reset)
	{
		const glirps::BlockRendererCreateResult created
			= glirps::blockRendererCreate(test_sample_rate_hz, test_oversampling_factor);
		EXPECT_TRUE(created);
		std::vector<float> samples(routing_frame_count);
		if (!created)
			return samples;
		glirps::blockRendererSetVoiceFilterBypass(created.renderer, 0, bypass_before_reset);
		glirps::blockRendererSetVoiceFilterBypass(created.renderer, 1, bypass_before_reset);
		glirps::blockRendererResetState(created.renderer);
		glirps::blockRendererSetFilter(created.renderer, 300.0f, 2.0f, glirps::FilterMode::lowpass, 0.0f);
		startTwoVoices(created.renderer, {});
		glirps::blockRendererRender(created.renderer, glirps::shims::toSpan(samples));
		glirps::blockRendererDestroy(created.renderer);
		return samples;
	};

	// ACT
	const std::vector<float> after_bypass = render_after_reset(true);
	const std::vector<float> after_filtering = render_after_reset(false);

	// ASSERT
	EXPECT_GT(peakOf(after_filtering), 0.0f);
	EXPECT_EQ(after_bypass, after_filtering);
}
