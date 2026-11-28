#pragma once

#include <glirps/glirps.hpp>

#include <array>
#include <span>

namespace glirps_js
{
	// A sound program and the voices it points to. It must not move once read.
	struct ProgramData
	{
		std::array<glirps::VoiceProgram, glirps::max_voices_per_instance> voices{};
		glirps::SoundProgram program{};
	};

	// Reads the flat array described in `Layout.hpp` into `data`. Returns false
	// if reading it, or converting a value, would not be memory safe. The
	// TypeScript side checks the value ranges.
	[[nodiscard]] bool readProgram(std::span<const double> values, ProgramData& data);
}
