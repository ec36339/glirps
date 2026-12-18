#pragma once

#include "BusMixer.hpp"
#include "Layout.hpp"

#include <glirps/glirps.hpp>

#include <array>
#include <cstdint>
#include <memory>
#include <span>
#include <vector>

namespace glirps_js
{
	// A sound program and everything it points to. It must not move once read.
	struct ProgramData
	{
		std::array<glirps::VoiceProgram, glirps::max_voices_per_instance> voices{};
		std::array<std::int32_t, program_max_scale_size> scale{};
		// The segments and values of the program's tables.
		std::vector<std::shared_ptr<const void>> tables;
		glirps::SoundProgram program{};
	};

	// Reads the flat array described in `Layout.hpp` into `data`. Returns false
	// if reading it, or converting a value, would not be memory safe. The
	// TypeScript side checks the value ranges.
	[[nodiscard]] bool readProgram(std::span<const double> values, ProgramData& data);

	// Reads the control image described in `Layout.hpp`, which must have
	// exactly `controls_size` values, into the core's controls and the bus
	// mixer's. Returns false if reading it, or converting a value, would not be
	// memory safe. The TypeScript side checks the value ranges.
	[[nodiscard]] bool readControls(std::span<const double> values, glirps::ControlParams& controls, MixControls& mix);
}
