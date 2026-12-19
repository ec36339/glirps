#include "Pinning.hpp"

#include <cstdint>
#include <stdexcept>
#include <string>

#include <sched.h>

namespace glirps::benchmarks
{
	void pinToCore(std::uint32_t core)
	{
		if (core >= CPU_SETSIZE)
			throw std::runtime_error("core " + std::to_string(core) + " is beyond the CPU set");
		cpu_set_t set;
		CPU_ZERO(&set);
		CPU_SET(core, &set);
		// Threads started later inherit the affinity of this one.
		if (sched_setaffinity(0, sizeof(set), &set) != 0)
			throw std::runtime_error("cannot pin the process to core " + std::to_string(core));
	}
}
