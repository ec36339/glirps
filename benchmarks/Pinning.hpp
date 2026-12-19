#pragma once

#include <cstdint>

namespace glirps::benchmarks
{
	// Pins the process to one logical core, so that its timing does not move
	// between cores of different speed, and raises its priority where that
	// needs no special rights: on Windows, not on Linux. Throws
	// `std::runtime_error` if the core cannot be used.
	//
	// The build compiles one implementation, chosen by the API the system has:
	// `SetProcessAffinityMask`, `sched_setaffinity`, or neither, where this
	// always throws.
	void pinToCore(std::uint32_t core);
}
