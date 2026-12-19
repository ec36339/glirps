#include "Pinning.hpp"
#include "Registration.hpp"

#include "glirps/constants.hpp"

#include <benchmark/benchmark.h>

#include <charconv>
#include <cstddef>
#include <cstdint>
#include <exception>
#include <iostream>
#include <memory>
#include <optional>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

namespace
{
	constexpr std::string_view pin_core_flag = "--pin_core=";

	// Takes `--pin_core=<n>` out of `arguments`, which Google Benchmark
	// parses after it, and returns its value.
	std::optional<std::uint32_t> takePinCore(std::vector<char*>& arguments)
	{
		std::optional<std::uint32_t> core;
		std::erase_if(arguments,
			[&core](const char* argument)
			{
				const std::string_view text(argument);
				if (!text.starts_with(pin_core_flag))
					return false;
				const std::string_view value = text.substr(pin_core_flag.size());
				std::uint32_t parsed = 0;
				const char* const first = std::to_address(value.begin());
				const char* const last = std::to_address(value.end());
				const auto [end, error] = std::from_chars(first, last, parsed);
				if (error != std::errc{} || end != last)
					throw std::invalid_argument("--pin_core needs a core number");
				core = parsed;
				return true;
			});
		return core;
	}
}

int main(int argc, char** argv)
{
	try
	{
		const std::span<char*> given(argv, static_cast<std::size_t>(argc));
		std::vector<char*> arguments(given.begin(), given.end());
		if (const std::optional<std::uint32_t> core = takePinCore(arguments))
		{
			glirps::benchmarks::pinToCore(*core);
			benchmark::AddCustomContext("pinned_core", std::to_string(*core));
		}

		glirps::benchmarks::registerEngineBenchmarks();
		glirps::benchmarks::registerControlBenchmarks();
		glirps::benchmarks::registerComponentBenchmarks();
		// What the results depend on beyond what Google Benchmark records.
#if defined(__clang__)
		benchmark::AddCustomContext("compiler", std::string("clang ") + __clang_version__);
#elif defined(_MSC_VER)
		benchmark::AddCustomContext("compiler", "msvc " + std::to_string(_MSC_FULL_VER));
#elif defined(__GNUC__)
		benchmark::AddCustomContext("compiler", std::string("gcc ") + __VERSION__);
#else
		benchmark::AddCustomContext("compiler", "unknown");
#endif
		benchmark::AddCustomContext("sub_block_frame_count", std::to_string(glirps::sub_block_frame_count));

		int count = static_cast<int>(arguments.size());
		benchmark::Initialize(&count, arguments.data());
		if (benchmark::ReportUnrecognizedArguments(count, arguments.data()))
			return 1;
		benchmark::RunSpecifiedBenchmarks();
		benchmark::Shutdown();
		return 0;
	}
	catch (const std::exception& error)
	{
		std::cerr << "glirps_benchmarks: " << error.what() << '\n';
		return 1;
	}
}
