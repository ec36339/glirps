#include "glirps_golden/golden.hpp"

#include <gtest/gtest.h>

#include <cstdint>
#include <format>
#include <ostream>
#include <string>

// Golden hash tests: each program is rendered through the public API, converted
// to 16-bit PCM, and hashed. A changed hash means changed sound output.
// Updating a stored hash is a deliberate change.
namespace glirps::golden
{
	// GoogleTest finds this by the type's namespace.
	static void PrintTo(const Case& golden, std::ostream* stream) { *stream << golden.name(); }
}

namespace
{
	std::string toHex(std::uint64_t value) { return std::format("0x{:016x}", value); }

	class GoldenHashTests : public testing::TestWithParam<glirps::golden::Case>
	{
	};
}

TEST_P(GoldenHashTests, Render_GoldenProgram_MatchesStoredHash)
{
	if (!glirps::golden::hashes_comparable)
		GTEST_SKIP() << "Golden hashes are checked with Clang and libc++ on x86-64 Linux only.";

	// ARRANGE
	const glirps::golden::Case& golden = GetParam();

	// ACT
	const auto actual = glirps::golden::renderCaseHash(golden.name());

	// ASSERT
	ASSERT_TRUE(actual.has_value()) << actual.error();
	EXPECT_EQ(*actual, golden.expectedHash()) << "Actual hash of " << golden.name() << ": " << toHex(*actual);
}

INSTANTIATE_TEST_SUITE_P(Programs,
	GoldenHashTests,
	testing::ValuesIn(glirps::golden::cases()),
	[](const testing::TestParamInfo<glirps::golden::Case>& info) { return std::string(info.param.name()); });
