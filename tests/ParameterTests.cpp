#include "glirps/glirps.hpp"
#include "glirps/glirps_handles.hpp"
#include "glirps/glirps_render.hpp"

#include "support/EnvironmentTestSupport.hpp"
#include "support/SynthApiTestSupport.hpp"

#include <gtest/gtest.h>

#include <cmath>
#include <cstdint>
#include <limits>
#include <new>
#include <string>
#include <type_traits>
#include <vector>

// Tests of the enum-keyed parameters of a synth and of a block renderer.

namespace gp = glirps::parameters;
using glirps::ParameterError;
using glirps::SynthParameter;
using glirps::test_support::makeSustainedProgram;
using glirps::test_support::test_oversampling_factor;
using glirps::test_support::test_sample_rate_hz;

namespace
{
	// True when the typed setter accepts a value of type `V` for a key of type `K`.
	template<class K, class V>
	concept CanSet
		= requires(glirps::SynthHandle synth, K key, V value) { glirps::synthSetParameter(synth, key, value); };

	// Typed keys reject values of another type and values that would narrow.
	static_assert(CanSet<glirps::ParameterKey<std::uint32_t>, std::uint32_t>);
	static_assert(CanSet<glirps::ParameterKey<std::uint32_t>, std::uint16_t>);
	static_assert(!CanSet<glirps::ParameterKey<std::uint32_t>, double>);
	static_assert(!CanSet<glirps::ParameterKey<std::uint32_t>, int>);
	static_assert(!CanSet<glirps::ParameterKey<std::uint32_t>, std::uint64_t>);

	// A typed getter returns the key's type.
	static_assert(std::is_same_v<decltype(glirps::synthGetParameter(glirps::SynthHandle{}, gp::sample_rate_hz)),
		glirps::ParameterResult<std::uint32_t>>);

	// Collects every message of a log callback.
	struct LogRecorder
	{
		std::vector<std::pair<glirps::LogSeverity, std::string>> messages;

		// A failed allocation of the test's own record ends the test run, which is fine for a test.
		// NOLINTNEXTLINE(bugprone-exception-escape): see above.
		static void log(void* context, glirps::LogSeverity severity, const char* message, std::size_t length) noexcept
		{
			static_cast<LogRecorder*>(context)->messages.emplace_back(severity, std::string(message, length));
		}

		[[nodiscard]] glirps::Environment makeEnvironment() noexcept
		{
			return glirps::Environment{.logger = glirps::LogCallbacks{.context = this, .log = &LogRecorder::log}};
		}

		[[nodiscard]] bool has(glirps::LogSeverity severity) const
		{
			for (const auto& [message_severity, text] : messages)
				if (message_severity == severity)
					return true;
			return false;
		}
	};

	glirps::SynthOwner makeSynth(const glirps::Environment* environment = nullptr)
	{
		const glirps::CreateResult created = glirps::synthCreate(1, 4, environment);
		EXPECT_TRUE(created);
		return glirps::SynthOwner(created.synth);
	}

	glirps::BlockRendererOwner makeRenderer(const glirps::Environment* environment = nullptr)
	{
		const glirps::BlockRendererCreateResult created
			= glirps::blockRendererCreate(test_sample_rate_hz, test_oversampling_factor, environment);
		EXPECT_TRUE(created);
		return glirps::BlockRendererOwner(created.renderer);
	}

	std::uint32_t appliedRate(glirps::SynthHandle synth)
	{
		return glirps::synthGetParameter(synth, gp::sample_rate_hz).value;
	}
}

// ---------------------------------------------------------------------------
// Synth: getting and applying
// ---------------------------------------------------------------------------

TEST(ParameterTests, NewSynth_SampleRateNotSet_OversamplingDefault)
{
	const glirps::SynthOwner synth = makeSynth();

	const glirps::ParameterResult<std::uint32_t> rate = glirps::synthGetParameter(synth.get(), gp::sample_rate_hz);
	const glirps::ParameterResult<std::uint32_t> oversampling
		= glirps::synthGetParameter(synth.get(), gp::oversampling_factor);

	EXPECT_FALSE(rate);
	EXPECT_EQ(rate.error, ParameterError::not_set);
	ASSERT_TRUE(oversampling);
	EXPECT_EQ(oversampling.value, glirps::default_oversampling_factor);
}

TEST(ParameterTests, Apply_NoSampleRateEverSet_FailsNotSet)
{
	const glirps::SynthOwner synth = makeSynth();
	glirps::synthSetParameter(synth.get(), gp::oversampling_factor, 4U);

	const glirps::ParameterApplyResult applied = glirps::synthApplyParameters(synth.get());

	EXPECT_FALSE(applied);
	EXPECT_EQ(applied.error, ParameterError::not_set);
	EXPECT_EQ(applied.key, SynthParameter::sample_rate_hz);
	EXPECT_EQ(glirps::synthGetParameter(synth.get(), gp::oversampling_factor).value,
		glirps::default_oversampling_factor);
}

TEST(ParameterTests, SetThenApply_GetReturnsAppliedNotStaged)
{
	const glirps::SynthOwner synth = makeSynth();
	ASSERT_TRUE(glirps::synthSetParameter(synth.get(), gp::sample_rate_hz, 44100U));
	ASSERT_TRUE(glirps::synthSetParameter(synth.get(), gp::oversampling_factor, 8U));

	EXPECT_FALSE(glirps::synthGetParameter(synth.get(), gp::sample_rate_hz));
	ASSERT_TRUE(glirps::synthApplyParameters(synth.get()));

	EXPECT_EQ(appliedRate(synth.get()), 44100U);
	EXPECT_EQ(glirps::synthGetParameter(synth.get(), gp::oversampling_factor).value, 8U);
	ASSERT_TRUE(glirps::synthSetParameter(synth.get(), gp::sample_rate_hz, 48000U));
	EXPECT_EQ(appliedRate(synth.get()), 44100U);
}

TEST(ParameterTests, Apply_NothingStaged_Succeeds)
{
	const glirps::SynthOwner synth = makeSynth();
	glirps::synthConfigure(synth.get(), test_sample_rate_hz, test_oversampling_factor);

	EXPECT_TRUE(glirps::synthApplyParameters(synth.get()));
	EXPECT_EQ(appliedRate(synth.get()), test_sample_rate_hz);
}

TEST(ParameterTests, RawFunctions_SetGetApply_CarryDoubles)
{
	const glirps::SynthOwner synth = makeSynth();

	ASSERT_TRUE(glirps::synthSetParameterF64(synth.get(), SynthParameter::sample_rate_hz, 32000.0));
	ASSERT_TRUE(glirps::synthApplyParameters(synth.get()));
	const glirps::ParameterF64Result rate = glirps::synthGetParameterF64(synth.get(), SynthParameter::sample_rate_hz);

	ASSERT_TRUE(rate);
	EXPECT_EQ(rate.value, 32000.0);
}

// ---------------------------------------------------------------------------
// Synth: checks and kept errors
// ---------------------------------------------------------------------------

TEST(ParameterTests, Set_InvalidValues_ReportTheirErrors)
{
	const glirps::SynthOwner synth = makeSynth();
	const auto set
		= [&](SynthParameter key, double value) { return glirps::synthSetParameterF64(synth.get(), key, value).error; };
	const double nan = std::numeric_limits<double>::quiet_NaN();
	const double infinity = std::numeric_limits<double>::infinity();

	EXPECT_EQ(set(static_cast<SynthParameter>(999), 1.0), ParameterError::unknown_key);
	EXPECT_EQ(set(SynthParameter::sample_rate_hz, glirps::min_sample_rate_hz - 1.0), ParameterError::out_of_range);
	EXPECT_EQ(set(SynthParameter::sample_rate_hz, glirps::max_sample_rate_hz + 1.0), ParameterError::out_of_range);
	EXPECT_EQ(set(SynthParameter::sample_rate_hz, nan), ParameterError::out_of_range);
	EXPECT_EQ(set(SynthParameter::sample_rate_hz, infinity), ParameterError::out_of_range);
	EXPECT_EQ(set(SynthParameter::sample_rate_hz, 44100.5), ParameterError::not_integral);
	EXPECT_EQ(set(SynthParameter::oversampling_factor, 0.0), ParameterError::out_of_range);
	EXPECT_EQ(set(SynthParameter::oversampling_factor, glirps::max_oversampling_factor + 1.0),
		ParameterError::out_of_range);
	EXPECT_TRUE(glirps::synthSetParameterF64(synth.get(), SynthParameter::oversampling_factor, 64.0));
	EXPECT_EQ(glirps::synthGetParameterF64(synth.get(), static_cast<SynthParameter>(999)).error,
		ParameterError::unknown_key);
}

TEST(ParameterTests, Apply_AfterFailedSets_ReportsFirstErrorAndAppliesNothing)
{
	const glirps::SynthOwner synth = makeSynth();
	glirps::synthConfigure(synth.get(), test_sample_rate_hz, test_oversampling_factor);

	glirps::synthSetParameter(synth.get(), gp::sample_rate_hz, 44100U);
	glirps::synthSetParameter(synth.get(), gp::oversampling_factor, 0U);
	glirps::synthSetParameterF64(synth.get(), SynthParameter::sample_rate_hz, 1.5);
	const glirps::ParameterApplyResult applied = glirps::synthApplyParameters(synth.get());

	EXPECT_FALSE(applied);
	EXPECT_EQ(applied.error, ParameterError::out_of_range);
	EXPECT_EQ(applied.key, SynthParameter::oversampling_factor);
	EXPECT_EQ(appliedRate(synth.get()), test_sample_rate_hz);
}

TEST(ParameterTests, Apply_AfterReportedError_StartsClean)
{
	const glirps::SynthOwner synth = makeSynth();
	glirps::synthConfigure(synth.get(), test_sample_rate_hz, test_oversampling_factor);
	glirps::synthSetParameter(synth.get(), gp::sample_rate_hz, 44100U);
	glirps::synthSetParameter(synth.get(), gp::oversampling_factor, 0U);
	ASSERT_FALSE(glirps::synthApplyParameters(synth.get()));

	EXPECT_TRUE(glirps::synthApplyParameters(synth.get()));
	EXPECT_EQ(appliedRate(synth.get()), test_sample_rate_hz);
}

// ---------------------------------------------------------------------------
// Synth: instances
// ---------------------------------------------------------------------------

TEST(ParameterTests, Apply_UnchangedValues_KeepsInstancesPlaying)
{
	glirps::test_support::TestProgramStorage storage;
	const glirps::SoundProgram program = makeSustainedProgram(storage);
	const glirps::SynthOwner synth = makeSynth();
	glirps::synthConfigure(synth.get(), test_sample_rate_hz, test_oversampling_factor);
	const glirps::StartResult started = glirps::synthStart(synth.get(), program, 0);
	ASSERT_TRUE(started);

	glirps::synthSetParameter(synth.get(), gp::sample_rate_hz, test_sample_rate_hz);
	ASSERT_TRUE(glirps::synthApplyParameters(synth.get()));

	EXPECT_FALSE(glirps::synthIsComplete(synth.get(), started.instance));
}

TEST(ParameterTests, Apply_ChangedSampleRate_InvalidatesInstances)
{
	glirps::test_support::TestProgramStorage storage;
	const glirps::SoundProgram program = makeSustainedProgram(storage);
	const glirps::SynthOwner synth = makeSynth();
	glirps::synthConfigure(synth.get(), test_sample_rate_hz, test_oversampling_factor);
	const glirps::StartResult started = glirps::synthStart(synth.get(), program, 0);
	ASSERT_TRUE(started);

	glirps::synthSetParameter(synth.get(), gp::sample_rate_hz, 44100U);
	ASSERT_TRUE(glirps::synthApplyParameters(synth.get()));

	EXPECT_TRUE(glirps::synthIsComplete(synth.get(), started.instance));
}

TEST(ParameterTests, Configure_UnchangedValues_StillInvalidatesInstances)
{
	glirps::test_support::TestProgramStorage storage;
	const glirps::SoundProgram program = makeSustainedProgram(storage);
	const glirps::SynthOwner synth = makeSynth();
	glirps::synthConfigure(synth.get(), test_sample_rate_hz, test_oversampling_factor);
	const glirps::StartResult started = glirps::synthStart(synth.get(), program, 0);
	ASSERT_TRUE(started);

	glirps::synthConfigure(synth.get(), test_sample_rate_hz, test_oversampling_factor);

	EXPECT_TRUE(glirps::synthIsComplete(synth.get(), started.instance));
}

// ---------------------------------------------------------------------------
// Synth: `synthConfigure`, the frozen shorthand
// ---------------------------------------------------------------------------

TEST(ParameterTests, Configure_ArgumentsOverrideStagedValues)
{
	const glirps::SynthOwner synth = makeSynth();
	glirps::synthSetParameter(synth.get(), gp::sample_rate_hz, 44100U);

	glirps::synthConfigure(synth.get(), test_sample_rate_hz, test_oversampling_factor);

	EXPECT_EQ(appliedRate(synth.get()), test_sample_rate_hz);
	EXPECT_TRUE(glirps::synthApplyParameters(synth.get()));
	EXPECT_EQ(appliedRate(synth.get()), test_sample_rate_hz);
}

TEST(ParameterTests, Configure_KeptSetError_LogsWarningDiscardsAndApplies)
{
	LogRecorder recorder;
	const glirps::Environment environment = recorder.makeEnvironment();
	const glirps::SynthOwner synth = makeSynth(&environment);
	glirps::synthSetParameter(synth.get(), gp::oversampling_factor, 0U);

	glirps::synthConfigure(synth.get(), test_sample_rate_hz, 8);

	EXPECT_TRUE(recorder.has(glirps::LogSeverity::warning));
	EXPECT_EQ(appliedRate(synth.get()), test_sample_rate_hz);
	EXPECT_EQ(glirps::synthGetParameter(synth.get(), gp::oversampling_factor).value, 8U);
	EXPECT_TRUE(glirps::synthApplyParameters(synth.get()));
}

TEST(ParameterTests, Configure_ArgumentOutOfRange_LogsErrorAndAppliesNothing)
{
	LogRecorder recorder;
	const glirps::Environment environment = recorder.makeEnvironment();
	const glirps::SynthOwner synth = makeSynth(&environment);
	glirps::synthConfigure(synth.get(), test_sample_rate_hz, test_oversampling_factor);
	glirps::synthSetParameter(synth.get(), gp::oversampling_factor, 4U);

	glirps::synthConfigure(synth.get(), 0, test_oversampling_factor);

	EXPECT_TRUE(recorder.has(glirps::LogSeverity::error));
	EXPECT_EQ(appliedRate(synth.get()), test_sample_rate_hz);
	ASSERT_TRUE(glirps::synthApplyParameters(synth.get()));
	EXPECT_EQ(glirps::synthGetParameter(synth.get(), gp::oversampling_factor).value, test_oversampling_factor);
}

TEST(ParameterTests, Apply_AllocationFails_ReportsItAndCanBeConfiguredAgain)
{
	glirps::test_support::TrackingAllocator allocator;
	const glirps::Environment environment = allocator.makeEnvironment();
	{
		const glirps::SynthOwner synth = makeSynth(&environment);
		glirps::synthSetParameter(synth.get(), gp::sample_rate_hz, test_sample_rate_hz);
		glirps::synthSetParameter(synth.get(), gp::oversampling_factor, glirps::max_oversampling_factor);
		allocator.fail_at = allocator.attempt_count;

		const glirps::ParameterApplyResult applied = glirps::synthApplyParameters(synth.get());

		EXPECT_FALSE(applied);
		EXPECT_EQ(applied.error, ParameterError::allocation_failure);
		EXPECT_EQ(applied.key, SynthParameter::oversampling_factor);
		allocator.fail_at = glirps::test_support::no_failure;
		glirps::synthConfigure(synth.get(), test_sample_rate_hz, glirps::max_oversampling_factor);
		EXPECT_EQ(glirps::synthGetParameter(synth.get(), gp::oversampling_factor).value,
			glirps::max_oversampling_factor);
	}
	EXPECT_EQ(allocator.getLiveCount(), 0U);
}

// ---------------------------------------------------------------------------
// Block renderer
// ---------------------------------------------------------------------------

TEST(ParameterTests, BlockRendererCreate_ArgumentsOutOfRange_FailInvalidArguments)
{
	EXPECT_EQ(glirps::blockRendererCreate(0, test_oversampling_factor).error,
		glirps::BlockRendererCreateError::invalid_arguments);
	EXPECT_EQ(glirps::blockRendererCreate(test_sample_rate_hz, 0).error,
		glirps::BlockRendererCreateError::invalid_arguments);
	EXPECT_EQ(glirps::blockRendererCreate(test_sample_rate_hz, glirps::max_oversampling_factor + 1).error,
		glirps::BlockRendererCreateError::invalid_arguments);
	EXPECT_FALSE(glirps::blockRendererCreate(glirps::max_sample_rate_hz + 1, test_oversampling_factor));
}

TEST(ParameterTests, BlockRenderer_GetAfterCreate_ReturnsCreateValues)
{
	const glirps::BlockRendererOwner renderer = makeRenderer();

	EXPECT_EQ(glirps::blockRendererGetParameter(renderer.get(), gp::sample_rate_hz).value, test_sample_rate_hz);
	EXPECT_EQ(glirps::blockRendererGetParameter(renderer.get(), gp::oversampling_factor).value,
		test_oversampling_factor);
}

TEST(ParameterTests, BlockRenderer_SetThenApply_GetReturnsApplied)
{
	const glirps::BlockRendererOwner renderer = makeRenderer();
	ASSERT_TRUE(glirps::blockRendererSetParameter(renderer.get(), gp::sample_rate_hz, 44100U));

	EXPECT_EQ(glirps::blockRendererGetParameter(renderer.get(), gp::sample_rate_hz).value, test_sample_rate_hz);
	ASSERT_TRUE(glirps::blockRendererApplyParameters(renderer.get()));
	EXPECT_EQ(glirps::blockRendererGetParameter(renderer.get(), gp::sample_rate_hz).value, 44100U);
}

TEST(ParameterTests, BlockRenderer_ApplyAfterFailedSet_ReportsErrorAndAppliesNothing)
{
	const glirps::BlockRendererOwner renderer = makeRenderer();
	glirps::blockRendererSetParameter(renderer.get(), gp::sample_rate_hz, 44100U);
	glirps::blockRendererSetParameterF64(renderer.get(), SynthParameter::oversampling_factor, 2.5);

	const glirps::ParameterApplyResult applied = glirps::blockRendererApplyParameters(renderer.get());

	EXPECT_FALSE(applied);
	EXPECT_EQ(applied.error, ParameterError::not_integral);
	EXPECT_EQ(applied.key, SynthParameter::oversampling_factor);
	EXPECT_EQ(glirps::blockRendererGetParameter(renderer.get(), gp::sample_rate_hz).value, test_sample_rate_hz);
}

TEST(ParameterTests, BlockRendererReconfigure_ArgumentOutOfRange_LogsErrorAndAppliesNothing)
{
	LogRecorder recorder;
	const glirps::Environment environment = recorder.makeEnvironment();
	const glirps::BlockRendererOwner renderer = makeRenderer(&environment);

	glirps::blockRendererReconfigure(renderer.get(), test_sample_rate_hz, 0);

	EXPECT_TRUE(recorder.has(glirps::LogSeverity::error));
	EXPECT_EQ(glirps::blockRendererGetParameter(renderer.get(), gp::oversampling_factor).value,
		test_oversampling_factor);
}

TEST(ParameterTests, BlockRendererApply_AllocationFails_ReportsItAndCanBeReconfiguredAgain)
{
	glirps::test_support::TrackingAllocator allocator;
	const glirps::Environment environment = allocator.makeEnvironment();
	{
		const glirps::BlockRendererOwner renderer = makeRenderer(&environment);
		glirps::blockRendererSetParameter(renderer.get(), gp::oversampling_factor, glirps::max_oversampling_factor);
		allocator.fail_at = allocator.attempt_count;

		const glirps::ParameterApplyResult applied = glirps::blockRendererApplyParameters(renderer.get());

		EXPECT_FALSE(applied);
		EXPECT_EQ(applied.error, ParameterError::allocation_failure);
		allocator.fail_at = glirps::test_support::no_failure;
		EXPECT_NO_THROW(
			glirps::blockRendererReconfigure(renderer.get(), test_sample_rate_hz, glirps::max_oversampling_factor));
	}
	EXPECT_EQ(allocator.getLiveCount(), 0U);
}

// ---------------------------------------------------------------------------
// The output stage
// ---------------------------------------------------------------------------

TEST(ParameterTests, NewSynth_OutputStage_DefaultsToC64)
{
	const glirps::SynthOwner synth = makeSynth();

	const glirps::ParameterResult<glirps::OutputStageMode> mode
		= glirps::synthGetParameter(synth.get(), gp::output_stage);

	ASSERT_TRUE(mode);
	EXPECT_EQ(mode.value, glirps::OutputStageMode::c64);
}

TEST(ParameterTests, Apply_ChangedOutputStage_KeepsInstancesPlaying)
{
	glirps::test_support::TestProgramStorage storage;
	const glirps::SoundProgram program = makeSustainedProgram(storage);
	const glirps::SynthOwner synth = makeSynth();
	glirps::synthConfigure(synth.get(), test_sample_rate_hz, test_oversampling_factor);
	const glirps::StartResult started = glirps::synthStart(synth.get(), program, 0);
	ASSERT_TRUE(started);

	glirps::synthSetParameter(synth.get(), gp::output_stage, glirps::OutputStageMode::none);
	ASSERT_TRUE(glirps::synthApplyParameters(synth.get()));

	EXPECT_FALSE(glirps::synthIsComplete(synth.get(), started.instance));
	EXPECT_EQ(glirps::synthGetParameter(synth.get(), gp::output_stage).value, glirps::OutputStageMode::none);
}

TEST(ParameterTests, Configure_StagedOutputStage_IsApplied)
{
	const glirps::SynthOwner synth = makeSynth();
	glirps::synthSetParameter(synth.get(), gp::output_stage, glirps::OutputStageMode::none);

	glirps::synthConfigure(synth.get(), test_sample_rate_hz, test_oversampling_factor);

	EXPECT_EQ(glirps::synthGetParameter(synth.get(), gp::output_stage).value, glirps::OutputStageMode::none);
}

TEST(ParameterTests, OutputStage_RawValues_CheckedAsEnumerators)
{
	const glirps::SynthOwner synth = makeSynth();

	EXPECT_EQ(glirps::synthSetParameterF64(synth.get(), SynthParameter::output_stage, 2.0).error,
		ParameterError::out_of_range);
	EXPECT_EQ(glirps::synthSetParameterF64(synth.get(), SynthParameter::output_stage, 0.5).error,
		ParameterError::not_integral);
	EXPECT_TRUE(glirps::synthSetParameterF64(synth.get(), SynthParameter::output_stage, 1.0));
	// Discards the kept error and applies the staged value.
	glirps::synthConfigure(synth.get(), test_sample_rate_hz, test_oversampling_factor);

	const glirps::ParameterF64Result mode = glirps::synthGetParameterF64(synth.get(), SynthParameter::output_stage);
	ASSERT_TRUE(mode);
	EXPECT_EQ(mode.value, 1.0);
}

TEST(ParameterTests, OutputStage_ModeNone_ChangesTheRender)
{
	glirps::test_support::TestProgramStorage storage;
	const glirps::SoundProgram program = makeSustainedProgram(storage);
	const glirps::SynthOwner filtered = makeSynth();
	const glirps::SynthOwner unfiltered = makeSynth();
	glirps::synthSetParameter(unfiltered.get(), gp::output_stage, glirps::OutputStageMode::none);
	std::vector<float> filtered_output(4 * static_cast<std::size_t>(glirps::sub_block_frame_count));
	std::vector<float> unfiltered_output(filtered_output.size());
	for (const glirps::SynthOwner* owner : {&filtered, &unfiltered})
	{
		glirps::synthConfigure(owner->get(), test_sample_rate_hz, test_oversampling_factor);
		ASSERT_TRUE(glirps::synthStart(owner->get(), program, 0));
	}

	glirps::synthRender(filtered.get(), glirps::shims::toSpan(filtered_output));
	glirps::synthRender(unfiltered.get(), glirps::shims::toSpan(unfiltered_output));

	EXPECT_NE(filtered_output, unfiltered_output);
}

TEST(ParameterTests, BlockRenderer_OutputStage_SetApplyGet)
{
	const glirps::BlockRendererOwner renderer = makeRenderer();
	EXPECT_EQ(glirps::blockRendererGetParameter(renderer.get(), gp::output_stage).value, glirps::OutputStageMode::c64);

	glirps::blockRendererSetParameter(renderer.get(), gp::output_stage, glirps::OutputStageMode::none);
	ASSERT_TRUE(glirps::blockRendererApplyParameters(renderer.get()));

	EXPECT_EQ(glirps::blockRendererGetParameter(renderer.get(), gp::output_stage).value, glirps::OutputStageMode::none);
	EXPECT_EQ(glirps::blockRendererGetParameter(renderer.get(), gp::sample_rate_hz).value, test_sample_rate_hz);
}
