#include "glirps/glirps.hpp"
#include "glirps/glirps_handles.hpp"

#include "support/SynthApiTestSupport.hpp"

#include <gtest/gtest.h>

#include <cstdint>
#include <type_traits>

// Tests of the enum-keyed queries of a synth.

namespace gq = glirps::queries;
using glirps::QueryError;
using glirps::SynthQuery;
using glirps::test_support::test_oversampling_factor;

namespace
{
	// A typed query returns the key's type.
	static_assert(
		std::is_same_v<decltype(glirps::synthQuery(glirps::SynthHandle{}, gq::max_collision_free_tick_multiplier)),
			glirps::QueryResult<std::uint32_t>>);

	glirps::SynthOwner makeSynth()
	{
		const glirps::CreateResult created = glirps::synthCreate(1, 4);
		EXPECT_TRUE(created);
		return glirps::SynthOwner(created.synth);
	}

	// The answer of the typed query at `sample_rate_hz`, or 0 on failure.
	std::uint32_t maxCollisionFreeAt(std::uint32_t sample_rate_hz)
	{
		const glirps::SynthOwner synth = makeSynth();
		glirps::synthConfigure(synth.get(), sample_rate_hz, test_oversampling_factor);
		const glirps::QueryResult<std::uint32_t> limit
			= glirps::synthQuery(synth.get(), gq::max_collision_free_tick_multiplier);
		EXPECT_TRUE(limit);
		return limit ? limit.value : 0;
	}
}

TEST(QueryTests, MaxCollisionFreeTickMultiplier_AtCommonRates_FollowsSubBlocks)
{
	EXPECT_EQ(maxCollisionFreeAt(44100), 13u);
	EXPECT_EQ(maxCollisionFreeAt(48000), 15u);
	EXPECT_EQ(maxCollisionFreeAt(51199), 15u);
	EXPECT_EQ(maxCollisionFreeAt(51200), glirps::max_tick_multiplier);
	EXPECT_EQ(maxCollisionFreeAt(96000), glirps::max_tick_multiplier);
}

TEST(QueryTests, MaxCollisionFreeTickMultiplier_AtLowestRate_IsAtLeastOne)
{
	EXPECT_EQ(maxCollisionFreeAt(glirps::min_sample_rate_hz), 2u);
	EXPECT_GE(maxCollisionFreeAt(glirps::min_sample_rate_hz), 1u);
}

TEST(QueryTests, MaxCollisionFreeTickMultiplier_AfterParameterApply_FollowsNewRate)
{
	const glirps::SynthOwner synth = makeSynth();
	glirps::synthConfigure(synth.get(), 44100, test_oversampling_factor);

	glirps::synthSetParameter(synth.get(), glirps::parameters::sample_rate_hz, 48000u);
	ASSERT_TRUE(glirps::synthApplyParameters(synth.get()));

	const auto limit = glirps::synthQuery(synth.get(), gq::max_collision_free_tick_multiplier);
	ASSERT_TRUE(limit);
	EXPECT_EQ(limit.value, 15u);
}

TEST(QueryTests, MaxCollisionFreeTickMultiplier_BeforeConfigure_IsNotConfigured)
{
	const glirps::SynthOwner synth = makeSynth();

	const auto limit = glirps::synthQuery(synth.get(), gq::max_collision_free_tick_multiplier);

	EXPECT_FALSE(limit);
	EXPECT_EQ(limit.error, QueryError::not_configured);
}

TEST(QueryTests, RawFunction_CarriesDouble)
{
	const glirps::SynthOwner synth = makeSynth();
	glirps::synthConfigure(synth.get(), 48000, test_oversampling_factor);

	const glirps::QueryF64Result limit
		= glirps::synthQueryF64(synth.get(), SynthQuery::max_collision_free_tick_multiplier);

	ASSERT_TRUE(limit);
	EXPECT_EQ(limit.value, 15.0);
}

TEST(QueryTests, RawFunction_UnknownKey_ReportsUnknownKey)
{
	const glirps::SynthOwner synth = makeSynth();
	glirps::synthConfigure(synth.get(), 48000, test_oversampling_factor);

	const glirps::QueryF64Result result = glirps::synthQueryF64(synth.get(), static_cast<SynthQuery>(999));

	EXPECT_FALSE(result);
	EXPECT_EQ(result.error, QueryError::unknown_key);
}
