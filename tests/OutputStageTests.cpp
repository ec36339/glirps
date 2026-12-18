#include "impl/OutputStage.hpp"

#include "glirps/parameters.hpp"
#include "impl/Allocator.hpp"

#include <gtest/gtest.h>

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <numbers>
#include <span>
#include <vector>

// Unit tests of the output stage after the mixer.

using glirps::impl::OutputStage;

namespace
{
	constexpr std::uint32_t sample_rate_hz = 48000;

	// A stage with `channel_count` channels, configured for `rate_hz`.
	OutputStage makeStage(std::uint32_t channel_count, std::uint32_t rate_hz = sample_rate_hz)
	{
		OutputStage stage{glirps::impl::AllocatorRef()};
		stage.reserve(channel_count);
		stage.reset(channel_count);
		stage.configure(rate_hz);
		return stage;
	}

	// One second of a unit sine at `frequency_hz`.
	std::vector<float> makeSine(double frequency_hz, std::uint32_t rate_hz)
	{
		std::vector<float> samples(rate_hz);
		for (std::size_t i = 0; i < samples.size(); ++i)
			samples.at(i) = static_cast<float>(std::sin(
				2.0 * std::numbers::pi * frequency_hz * static_cast<double>(i) / static_cast<double>(rate_hz)));
		return samples;
	}

	// The gain of a mono stage for a sine at `frequency_hz`: the RMS of the
	// second of two seconds of output, so the filters have settled, over the
	// RMS of a unit sine. One second holds a whole number of periods for the
	// frequencies used here.
	double measureGain(double frequency_hz, std::uint32_t rate_hz = sample_rate_hz)
	{
		OutputStage stage = makeStage(1, rate_hz);
		std::vector<float> settle = makeSine(frequency_hz, rate_hz);
		stage.process(settle, 1);
		std::vector<float> measured = makeSine(frequency_hz, rate_hz);
		stage.process(measured, 1);
		double sum = 0.0;
		for (const float sample : measured)
			sum += static_cast<double>(sample) * static_cast<double>(sample);
		return std::sqrt(sum / static_cast<double>(measured.size())) * std::numbers::sqrt2;
	}
}

TEST(OutputStageTests, Process_ConstantInput_DecaysToZero)
{
	OutputStage stage = makeStage(1);
	std::vector<float> samples(sample_rate_hz, 1.0f);

	stage.process(samples, 1);

	EXPECT_LT(std::fabs(samples.back()), 1e-6f);
}

TEST(OutputStageTests, Process_HighPassCorner_IsMinus3Db)
{
	EXPECT_NEAR(measureGain(OutputStage::high_pass_hz), std::numbers::sqrt2 / 2.0, 0.005);
}

TEST(OutputStageTests, Process_LowPassCorner_IsMinus3Db)
{
	EXPECT_NEAR(measureGain(OutputStage::low_pass_hz), std::numbers::sqrt2 / 2.0, 0.005);
}

TEST(OutputStageTests, Process_Passband_KeepsLevel) { EXPECT_NEAR(measureGain(1000.0), 1.0, 0.01); }

TEST(OutputStageTests, Process_At32000Hz_SkipsLowPass) { EXPECT_NEAR(measureGain(15000.0, 32000), 1.0, 0.005); }

TEST(OutputStageTests, Process_ModeNone_PassesUnchanged)
{
	OutputStage stage = makeStage(1);
	stage.setMode(glirps::OutputStageMode::none);
	const std::vector<float> input = makeSine(1000.0, sample_rate_hz);
	std::vector<float> samples = input;

	stage.process(samples, 1);

	EXPECT_EQ(samples, input);
}

TEST(OutputStageTests, Process_Channels_AreIndependent)
{
	OutputStage stage = makeStage(2);
	std::vector<float> samples(256);
	for (std::size_t i = 0; i < samples.size(); i += 2)
		samples.at(i) = 1.0f;

	stage.process(samples, 2);

	for (std::size_t i = 1; i < samples.size(); i += 2)
		EXPECT_EQ(samples.at(i), 0.0f);
	EXPECT_GT(samples.at(0), 0.5f);
}

TEST(OutputStageTests, Clear_AfterInput_ForgetsState)
{
	OutputStage stage = makeStage(1);
	std::vector<float> loud(64, 1.0f);
	stage.process(loud, 1);
	std::vector<float> silence(64, 0.0f);

	stage.clear();
	stage.process(silence, 1);

	for (const float sample : silence)
		EXPECT_EQ(sample, 0.0f);
}

TEST(OutputStageTests, Process_LongSilenceAfterImpulse_FlushesToExactZero)
{
	OutputStage stage = makeStage(1);
	std::vector<float> samples(10 * static_cast<std::size_t>(sample_rate_hz), 0.0f);
	samples.front() = 1.0f;

	stage.process(samples, 1);

	EXPECT_EQ(samples.back(), 0.0f);
	for (const float sample : samples)
		EXPECT_TRUE(sample == 0.0f || std::fabs(sample) >= glirps::impl::flush_threshold);
}
