#include "glirps/glirps_render.hpp"

#include "BlockRendererApiTestSupport.hpp"

#include <gtest/gtest.h>

#include <array>
#include <cstddef>
#include <cstdint>
#include <vector>

// Headless integration tests for ring modulation and hard sync in
// `glirps/glirps_render.hpp`.
using glirps::test_support::peakOf;
using glirps::test_support::test_frequency_hz;
using glirps::test_support::test_oversampling_factor;
using glirps::test_support::test_sample_rate_hz;
using glirps::test_support::test_seed;

namespace
{
	using SourceSetter = void (*)(glirps::BlockRendererHandle, std::uint32_t, std::uint32_t) noexcept;

	// Renders voice 0, with voice 1 as a silent possible source, after passing
	// each of `source_indices` in turn to `set_source` for voice 0.
	std::vector<float> renderRouted(SourceSetter set_source, const std::vector<std::uint32_t>& source_indices)
	{
		const glirps::BlockRendererCreateResult created
			= glirps::blockRendererCreate(test_sample_rate_hz, test_oversampling_factor);
		std::vector<float> samples(std::size_t{glirps::sub_block_frame_count} * 20);
		EXPECT_TRUE(created);
		if (!created)
			return samples;
		glirps::BlockRendererHandle renderer = created.renderer;
		glirps::blockRendererConfigureVoice(renderer,
			0,
			glirps::Waveform::sawtooth,
			test_frequency_hz,
			0.5f,
			1.0f,
			test_seed);
		glirps::blockRendererConfigureVoice(renderer, 1, glirps::Waveform::triangle, 331.0f, 0.5f, 0.0f, test_seed);
		for (const std::uint32_t source_index : source_indices)
			set_source(renderer, 0, source_index);
		glirps::blockRendererRender(renderer, glirps::shims::toSpan(samples));
		glirps::blockRendererDestroy(renderer);
		return samples;
	}

	// The first index past the voices, the largest index as a plain number, and
	// the named constant.
	constexpr std::array<std::uint32_t, 3> out_of_range_sources
		= {glirps::max_voices_per_instance, 4294967295u, glirps::no_source_voice};

	void expectOutOfRangeSourceLeavesVoiceUnrouted(SourceSetter set_source)
	{
		const std::vector<float> unrouted = renderRouted(set_source, {});
		// Without this difference, the comparisons below could not detect a
		// routing that is left over.
		ASSERT_NE(renderRouted(set_source, {1}), unrouted);
		for (const std::uint32_t source_index : out_of_range_sources)
		{
			SCOPED_TRACE(source_index);
			EXPECT_EQ(renderRouted(set_source, {source_index}), unrouted);
		}
	}

	void expectOutOfRangeSourceTurnsRoutingOff(SourceSetter set_source)
	{
		const std::vector<float> unrouted = renderRouted(set_source, {});
		ASSERT_NE(renderRouted(set_source, {1}), unrouted);
		for (const std::uint32_t source_index : out_of_range_sources)
		{
			SCOPED_TRACE(source_index);
			EXPECT_EQ(renderRouted(set_source, {1, source_index}), unrouted);
		}
	}
}

// setRingModSource multiplies voice 0's carrier by voice 1's silent modulator
// and still produces non-silent audio.
TEST(BlockRendererModulationTests, RingMod_TwoVoices_ProducesNonSilentAudio)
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
	glirps::blockRendererConfigureVoice(renderer, 1, glirps::Waveform::triangle, 331.0f, 0.5f, 0.0f, test_seed);
	glirps::blockRendererSetRingModSource(renderer, 0, 1);
	glirps::blockRendererSetGate(renderer, 0, true);
	glirps::blockRendererSetGate(renderer, 1, true);

	// ACT
	std::vector<float> samples(static_cast<std::size_t>(glirps::sub_block_frame_count) * 20);
	glirps::blockRendererRender(renderer, glirps::shims::toSpan(samples));

	// ASSERT
	EXPECT_GT(peakOf(samples), 0.0f);

	glirps::blockRendererDestroy(renderer);
}

// setHardSyncSource phase-resets voice 1 from voice 0's overflow and still
// produces non-silent audio.
TEST(BlockRendererModulationTests, HardSync_TwoVoices_ProducesNonSilentAudio)
{
	// ARRANGE
	const glirps::BlockRendererCreateResult created
		= glirps::blockRendererCreate(test_sample_rate_hz, test_oversampling_factor);
	ASSERT_TRUE(created);
	glirps::BlockRendererHandle renderer = created.renderer;
	glirps::blockRendererConfigureVoice(renderer, 0, glirps::Waveform::sawtooth, 110.0f, 0.5f, 0.0f, test_seed);
	glirps::blockRendererConfigureVoice(renderer, 1, glirps::Waveform::sawtooth, 110.0f, 0.5f, 1.0f, test_seed);
	glirps::blockRendererSetHardSyncSource(renderer, 1, 0);
	glirps::blockRendererSetGate(renderer, 0, true);
	glirps::blockRendererSetGate(renderer, 1, true);

	// ACT
	std::vector<float> samples(static_cast<std::size_t>(glirps::sub_block_frame_count) * 20);
	glirps::blockRendererRender(renderer, glirps::shims::toSpan(samples));

	// ASSERT
	EXPECT_GT(peakOf(samples), 0.0f);

	glirps::blockRendererDestroy(renderer);
}

TEST(BlockRendererModulationTests, RingMod_OutOfRangeSource_LeavesVoiceUnrouted)
{
	expectOutOfRangeSourceLeavesVoiceUnrouted(&glirps::blockRendererSetRingModSource);
}

TEST(BlockRendererModulationTests, RingMod_OutOfRangeSource_TurnsRoutingOff)
{
	expectOutOfRangeSourceTurnsRoutingOff(&glirps::blockRendererSetRingModSource);
}

TEST(BlockRendererModulationTests, HardSync_OutOfRangeSource_LeavesVoiceUnrouted)
{
	expectOutOfRangeSourceLeavesVoiceUnrouted(&glirps::blockRendererSetHardSyncSource);
}

TEST(BlockRendererModulationTests, HardSync_OutOfRangeSource_TurnsRoutingOff)
{
	expectOutOfRangeSourceTurnsRoutingOff(&glirps::blockRendererSetHardSyncSource);
}
