#include "impl/PitchGlide.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>

namespace glirps::impl
{
	float PitchGlide::advance(float new_target, float seconds, float ticks_per_second) noexcept
	{
		if (new_target != target || seconds != target_seconds)
		{
			target = new_target;
			target_seconds = seconds;
			remaining_steps = static_cast<std::uint32_t>(std::max(1L, std::lround(seconds * ticks_per_second)));
			step = (target - current) / static_cast<float>(remaining_steps);
		}
		if (remaining_steps > 0)
		{
			--remaining_steps;
			current = remaining_steps == 0 ? target : current + step;
		}
		return current;
	}
}
