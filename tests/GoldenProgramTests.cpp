#include "SynthApiTestSupport.hpp"
#include "glirps_golden/golden.hpp"

#include <gmock/gmock.h>
#include <gtest/gtest.h>

#include <algorithm>
#include <cstdint>
#include <set>
#include <string>
#include <string_view>
#include <vector>

namespace
{
	// A rendering whose peak is not above this counts as silent.
	constexpr float audible_peak_threshold = 0.01f;
}

TEST(GoldenProgramTests, RenderCaseHash_UnknownName_ReturnsErrorThatNamesIt)
{
	// ACT
	const auto hash = glirps::golden::renderCaseHash("no_such_case");

	// ASSERT
	ASSERT_FALSE(hash.has_value());
	EXPECT_THAT(hash.error(), testing::HasSubstr("no_such_case"));
}

// Guards the golden set itself: a case whose feature has no audible effect, or
// that renders silence, would test nothing. Platform-independent.
TEST(GoldenProgramTests, Render_AllPrograms_AreAudibleAndDistinct)
{
	// ARRANGE
	std::vector<std::string> failed_cases;
	std::vector<std::string_view> silent_cases;
	std::set<std::uint64_t> hashes;

	// ACT
	for (const glirps::golden::detail::CaseSpec& golden : glirps::golden::detail::case_specs)
	{
		const auto samples = glirps::golden::detail::renderCase(golden);
		if (!samples)
		{
			failed_cases.push_back(std::string(golden.name) + ": " + glirps::golden::detail::describe(samples.error()));
			continue;
		}
		if (glirps::test_support::peakOf(*samples) <= audible_peak_threshold)
			silent_cases.push_back(golden.name);
		hashes.insert(glirps::golden::detail::hashPcm16(*samples));
	}

	// ASSERT
	EXPECT_THAT(failed_cases, testing::IsEmpty());
	EXPECT_THAT(silent_cases, testing::IsEmpty());
	EXPECT_EQ(hashes.size(), glirps::golden::detail::case_specs.size());
}

// Guards the rate counter delay case: its retriggers must hit the delay, or it
// would render the same as without it. Platform-independent.
TEST(GoldenProgramTests, Render_EnvelopeRateCounterDelayCase_DiffersWithoutTheDelay)
{
	// ARRANGE
	const auto& specs = glirps::golden::detail::case_specs;
	const auto with_delay
		= std::ranges::find(specs, "envelope_rate_counter_delay", &glirps::golden::detail::CaseSpec::name);
	ASSERT_NE(with_delay, specs.end());
	glirps::golden::detail::CaseSpec without_delay = *with_delay;
	without_delay.envelope_rate_counter_delay = false;

	// ACT
	const auto samples_with_delay = glirps::golden::detail::renderCase(*with_delay);
	const auto samples_without_delay = glirps::golden::detail::renderCase(without_delay);

	// ASSERT
	ASSERT_TRUE(samples_with_delay.has_value());
	ASSERT_TRUE(samples_without_delay.has_value());
	EXPECT_NE(*samples_with_delay, *samples_without_delay);
}
