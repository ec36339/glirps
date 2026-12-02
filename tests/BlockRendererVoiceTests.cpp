#include "glirps/glirps_render.hpp"

#include "BlockRendererApiTestSupport.hpp"

#include <gtest/gtest.h>

#include <cstddef>
#include <cstdint>
#include <optional>
#include <vector>

// Headless integration tests for voice configuration and rendering in
// `glirps/glirps_render.hpp`.
using glirps::test_support::peakOf;
using glirps::test_support::test_frequency_hz;
using glirps::test_support::test_oversampling_factor;
using glirps::test_support::test_sample_rate_hz;
using glirps::test_support::test_seed;

// create -> configureVoice -> render produces non-silent audio, then destroy.
TEST(BlockRendererVoiceTests, ConfigureVoice_Render_ProducesNonSilentAudio)
{
	// ARRANGE
	const glirps::BlockRendererCreateResult created
		= glirps::blockRendererCreate(test_sample_rate_hz, test_oversampling_factor);
	ASSERT_TRUE(created);
	glirps::BlockRendererHandle renderer = created.renderer;
	glirps::blockRendererConfigureVoice(renderer,
		0,
		glirps::Waveform::triangle,
		test_frequency_hz,
		0.5f,
		1.0f,
		test_seed);

	// ACT
	std::vector<float> samples(static_cast<std::size_t>(glirps::sub_block_frame_count) * 20);
	glirps::blockRendererRender(renderer, glirps::shims::toSpan(samples));

	// ASSERT
	EXPECT_GT(peakOf(samples), 0.0f);

	glirps::blockRendererDestroy(renderer);
}

// setVoiceFrequency + renderOne (per-sample rendering with a per-frame
// parameter sweep) produces non-silent audio.
TEST(BlockRendererVoiceTests, RenderOne_FrequencySweep_ProducesNonSilentAudio)
{
	// ARRANGE
	const glirps::BlockRendererCreateResult created
		= glirps::blockRendererCreate(test_sample_rate_hz, test_oversampling_factor);
	ASSERT_TRUE(created);
	glirps::BlockRendererHandle renderer = created.renderer;
	constexpr std::uint32_t frame_count = test_sample_rate_hz / 4;
	glirps::blockRendererConfigureVoice(renderer, 0, glirps::Waveform::sawtooth, 110.0f, 0.5f, 1.0f, test_seed);
	glirps::blockRendererSetGate(renderer, 0, true);

	// ACT: sweep frequency linearly from 110 Hz to 880 Hz across the render.
	std::vector<float> samples(frame_count);
	for (std::uint32_t frame = 0; frame < frame_count; ++frame)
	{
		const float t = static_cast<float>(frame) / static_cast<float>(frame_count - 1);
		glirps::blockRendererSetVoiceFrequency(renderer, 0, 110.0f + (880.0f - 110.0f) * t);
		samples.at(frame) = glirps::blockRendererRenderOne(renderer);
	}

	// ASSERT
	EXPECT_GT(peakOf(samples), 0.0f);

	glirps::blockRendererDestroy(renderer);
}

namespace
{
	// Renders one noise voice configured with `configure_seed` and, if given,
	// reseeded with `reseed`.
	std::vector<float> renderNoise(std::uint64_t configure_seed, std::optional<std::uint32_t> reseed = std::nullopt)
	{
		const glirps::BlockRendererCreateResult created
			= glirps::blockRendererCreate(test_sample_rate_hz, test_oversampling_factor);
		EXPECT_TRUE(created);
		glirps::BlockRendererHandle renderer = created.renderer;
		// High enough for the register to shift many times in the render.
		glirps::blockRendererConfigureVoice(renderer, 0, glirps::Waveform::noise, 2000.0f, 0.5f, 1.0f, configure_seed);
		if (reseed.has_value())
			glirps::blockRendererSeedVoiceNoise(renderer, 0, *reseed);
		glirps::blockRendererSetGate(renderer, 0, true);
		std::vector<float> samples(std::size_t{glirps::sub_block_frame_count} * 16);
		glirps::blockRendererRender(renderer, glirps::shims::toSpan(samples));
		glirps::blockRendererDestroy(renderer);
		return samples;
	}
}

TEST(BlockRendererVoiceTests, ConfigureVoice_AnySingleSeedBit_ChangesNoise)
{
	const std::vector<float> at_base_seed = renderNoise(test_seed);
	for (std::uint32_t bit = 0; bit < 64; ++bit)
		EXPECT_NE(renderNoise(test_seed ^ (std::uint64_t{1} << bit)), at_base_seed) << "bit " << bit;
}

TEST(BlockRendererVoiceTests, SeedVoiceNoise_AnySingleSeedBit_ChangesNoise)
{
	constexpr auto base_seed = static_cast<std::uint32_t>(test_seed);
	const std::vector<float> at_base_seed = renderNoise(test_seed, base_seed);
	for (std::uint32_t bit = 0; bit < 32; ++bit)
		EXPECT_NE(renderNoise(test_seed, base_seed ^ (1u << bit)), at_base_seed) << "bit " << bit;
}

// Both functions give the same noise for the same value.
TEST(BlockRendererVoiceTests, SeedVoiceNoise_SameValueAsConfigureVoice_GivesSameNoise)
{
	for (const std::uint32_t seed : {0u, 1u, 5u, 0xffffffffu})
		EXPECT_EQ(renderNoise(test_seed, seed), renderNoise(seed)) << seed;
}

// seedVoiceNoise reseeds one voice's LFSR independently of the others: two
// noise voices seeded differently on the same renderer produce different
// output.
TEST(BlockRendererVoiceTests, SeedVoiceNoise_DifferentSeeds_ProduceDifferentOutput)
{
	// ARRANGE
	const glirps::BlockRendererCreateResult created
		= glirps::blockRendererCreate(test_sample_rate_hz, test_oversampling_factor);
	ASSERT_TRUE(created);
	glirps::BlockRendererHandle renderer = created.renderer;
	glirps::blockRendererConfigureVoice(renderer, 0, glirps::Waveform::noise, test_frequency_hz, 0.5f, 1.0f, test_seed);
	glirps::blockRendererSetGate(renderer, 0, true);
	std::vector<float> first_seed_samples(static_cast<std::size_t>(glirps::sub_block_frame_count) * 4);
	glirps::blockRendererRender(renderer, glirps::shims::toSpan(first_seed_samples));

	// ACT: reconfigure back to the construction state, then render the same
	// voice again with a different noise seed.
	glirps::blockRendererReconfigure(renderer, test_sample_rate_hz, test_oversampling_factor);
	glirps::blockRendererResetState(renderer);
	glirps::blockRendererConfigureVoice(renderer, 0, glirps::Waveform::noise, test_frequency_hz, 0.5f, 1.0f, test_seed);
	glirps::blockRendererSeedVoiceNoise(renderer, 0, test_seed + 1);
	glirps::blockRendererSetGate(renderer, 0, true);
	std::vector<float> second_seed_samples(static_cast<std::size_t>(glirps::sub_block_frame_count) * 4);
	glirps::blockRendererRender(renderer, glirps::shims::toSpan(second_seed_samples));

	// ASSERT
	EXPECT_NE(first_seed_samples, second_seed_samples);

	glirps::blockRendererDestroy(renderer);
}
