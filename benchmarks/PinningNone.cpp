#include "Pinning.hpp"

#include <cstdint>
#include <stdexcept>

namespace glirps::benchmarks
{
	void pinToCore(std::uint32_t /*core*/)
	{
		throw std::runtime_error("pinning to a core is not supported on this system");
	}
}
