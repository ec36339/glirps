#pragma once

#include "glirps/parameters.hpp"

// The options of the test executables, which `TestMain.cpp` reads from the
// command line before any test runs.
namespace glirps::test_support
{
	// The output stage of a synth whose test names none: `c64`, the default, or
	// `none` with the command-line option `--output-stage=none`. CTest runs the
	// tests that use it in both modes.
	[[nodiscard]] OutputStageMode getTestOutputStage() noexcept;
}
