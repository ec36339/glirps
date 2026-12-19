#include "TestMain.hpp"

#include "glirps/parameters.hpp"

#include <gmock/gmock.h>
#include <gtest/gtest.h>

#include <cstddef>
#include <cstdlib>
#include <iostream>
#include <optional>
#include <span>
#include <string_view>

// The `main` of the test executables, in place of GoogleTest's: it also reads
// the options that `TestMain.hpp` declares. Reading them from the command line
// rather than from the environment keeps `getenv` out of the tests, which the
// UCRT deprecates.
namespace
{
	constexpr std::string_view output_stage_option = "--output-stage=";

	// Set by `main` before any test runs, and only read after that. Backed by a
	// function-local static so the value stays mutable without a
	// namespace-scope non-const global.
	glirps::OutputStageMode& testOutputStage() noexcept
	{
		static glirps::OutputStageMode mode = glirps::OutputStageMode::c64;
		return mode;
	}

	std::optional<glirps::OutputStageMode> parseOutputStage(std::string_view value) noexcept
	{
		if (value == "c64")
			return glirps::OutputStageMode::c64;
		if (value == "none")
			return glirps::OutputStageMode::none;
		return std::nullopt;
	}
}

namespace glirps::test_support
{
	OutputStageMode getTestOutputStage() noexcept { return testOutputStage(); }
}

int main(int argc, char** argv)
{
	// Removes the options of GoogleTest and GoogleMock from the arguments.
	testing::InitGoogleMock(&argc, argv);
	// The arguments after the program name, if any.
	for (const char* const argument : std::span(argv, static_cast<std::size_t>(argc)).subspan(1))
	{
		const std::string_view text(argument);
		if (!text.starts_with(output_stage_option))
		{
			std::cerr << "Unknown argument: " << text
					  << ". The tests take the options of GoogleTest and --output-stage=c64|none.\n";
			return EXIT_FAILURE;
		}
		std::string_view value = text;
		value.remove_prefix(output_stage_option.size());
		const std::optional<glirps::OutputStageMode> mode = parseOutputStage(value);
		if (!mode)
		{
			std::cerr << "Unknown output stage: " << value << ". Use --output-stage=c64 or --output-stage=none.\n";
			return EXIT_FAILURE;
		}
		testOutputStage() = *mode;
	}
	return RUN_ALL_TESTS();
}
