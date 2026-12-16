#pragma once

#include "glirps/Waveform.hpp"

#include <algorithm>
#include <cmath>

// Checks of values that can come from a sound program or a live control,
// shared by the control side.
namespace glirps::impl
{
	// Clamps `value` to `[floor, ceiling]`, taking NaN to `floor`, which
	// `std::clamp` would return unchanged. Every clamp of a value that can
	// come from a sound program goes through here.
	[[nodiscard]] inline float clampToRange(float value, float floor, float ceiling) noexcept
	{
		return std::isnan(value) ? floor : std::clamp(value, floor, ceiling);
	}

	// Returns true when `waveform` is a `Waveform` enumerator.
	[[nodiscard]] inline bool isWaveformEnumerator(Waveform waveform) noexcept
	{
		switch (waveform)
		{
		case Waveform::triangle:
		case Waveform::sawtooth:
		case Waveform::pulse:
		case Waveform::noise:
			return true;
		}
		return false;
	}
}
