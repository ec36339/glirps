#include "Pinning.hpp"

#include <cstdint>
#include <stdexcept>
#include <string>

#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

namespace glirps::benchmarks
{
	void pinToCore(std::uint32_t core)
	{
		// An affinity mask has one bit per core of a processor group.
		constexpr std::uint32_t max_cores = sizeof(DWORD_PTR) * 8;
		if (core >= max_cores)
			throw std::runtime_error("core " + std::to_string(core) + " is beyond the affinity mask");
		if (SetProcessAffinityMask(GetCurrentProcess(), DWORD_PTR{1} << core) == 0)
			throw std::runtime_error("cannot pin the process to core " + std::to_string(core));
		if (SetPriorityClass(GetCurrentProcess(), HIGH_PRIORITY_CLASS) == 0)
			throw std::runtime_error("cannot raise the priority of the process");
	}
}
