#pragma once

#include <cstdint>

namespace glirps::benchmarks
{
	// Pins the process to one logical core, so that its timing does not move
	// between cores of different speed, and raises its priority where that
	// needs no special rights: on Windows, not on Linux. Throws
	// `std::runtime_error` if the core cannot be used.
	//
	// The build compiles one implementation, for Windows or for Linux.
	void pinToCore(std::uint32_t core);
}
