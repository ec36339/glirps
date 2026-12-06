// The functions the wasm module exports. `lib/glirps-engine.d.mts` declares
// them for TypeScript.

#include "Engine.hpp"
#include "Layout.hpp"
#include "ProgramReader.hpp"

#include <emscripten/emscripten.h>

#include <array>
#include <cstdint>
#include <span>

// NOLINTBEGIN(cppcoreguidelines-avoid-non-const-global-variables): the state of the
// wasm module, which lives as long as the module. JavaScript reaches it only through
// the exported functions, and the buffers through the pointers that they return.
namespace
{
	glirps_js::Engine engine;
	// JavaScript writes a program here before loading it.
	std::array<double, glirps_js::program_max_size> scratch{};
	// JavaScript writes the control image of a call here.
	std::array<double, glirps_js::controls_size> control_scratch{};
	// One sub-block, interleaved, with room for the most buses.
	std::array<float, glirps::sub_block_frame_count * glirps_js::max_buses> output{};
}
// NOLINTEND(cppcoreguidelines-avoid-non-const-global-variables)

extern "C"
{
	// `bus_count` mono output buses, from 1 to `max_buses`.
	EMSCRIPTEN_KEEPALIVE int
	gjs_create(std::uint32_t sample_rate_hz, std::uint32_t oversampling, std::uint32_t bus_count)
	{
		return engine.create(sample_rate_hz, oversampling, bus_count) ? 0 : glirps_js::result_invalid;
	}

	EMSCRIPTEN_KEEPALIVE std::uint32_t gjs_bus_count() { return engine.busCount(); }

	EMSCRIPTEN_KEEPALIVE double* gjs_scratch() { return scratch.data(); }

	// Loads the program in the first `count` values of the scratch buffer.
	EMSCRIPTEN_KEEPALIVE int gjs_load_program(std::uint32_t count)
	{
		if (count > scratch.size())
			return glirps_js::result_invalid;
		return engine.loadProgram(std::span<const double>(scratch.data(), count));
	}

	EMSCRIPTEN_KEEPALIVE int gjs_dispose_program(std::uint32_t id)
	{
		return engine.disposeProgram(id) ? 0 : glirps_js::result_invalid;
	}

	EMSCRIPTEN_KEEPALIVE double* gjs_control_scratch() { return control_scratch.data(); }

	// `controls` is the image of the live controls that apply from the start,
	// in the layout of `Layout.hpp`: the control scratch buffer, or any other
	// array of `controls_size` numbers.
	// The sound is heard on bus `bus`, from 0 to `gjs_bus_count() - 1`.
	EMSCRIPTEN_KEEPALIVE int gjs_start(std::uint32_t program_id,
		std::uint32_t seed_low,
		std::uint32_t seed_high,
		std::uint32_t bus,
		const double* controls)
	{
		glirps::ControlParams params;
		if (!glirps_js::readControls(std::span<const double>(controls, glirps_js::controls_size), params))
			return glirps_js::result_invalid;
		constexpr std::uint32_t seed_low_bits = 32;
		const std::uint64_t seed = (static_cast<std::uint64_t>(seed_high) << seed_low_bits) | seed_low;
		return engine.start(program_id, seed, bus, params);
	}

	// `controls` is as for `gjs_start`; its reset flags restore controls.
	EMSCRIPTEN_KEEPALIVE int gjs_update_controls(int token, const double* controls)
	{
		glirps::ControlParams params;
		if (!glirps_js::readControls(std::span<const double>(controls, glirps_js::controls_size), params))
			return glirps_js::result_invalid;
		return engine.updateControls(token, params) ? 0 : glirps_js::result_invalid;
	}

	EMSCRIPTEN_KEEPALIVE void gjs_set_grit_scale(float scale) { engine.setGritScale(scale); }

	EMSCRIPTEN_KEEPALIVE int gjs_set_gate(int token, int on)
	{
		return engine.setGate(token, on != 0) ? 0 : glirps_js::result_invalid;
	}

	EMSCRIPTEN_KEEPALIVE int gjs_stop(int token) { return engine.stop(token) ? 0 : glirps_js::result_invalid; }

	EMSCRIPTEN_KEEPALIVE int gjs_take_ended() { return engine.takeEnded(); }

	// Renders one sub-block and returns the samples: `sub_block_frame_count *
	// gjs_bus_count()` floats, interleaved by frame.
	EMSCRIPTEN_KEEPALIVE const float* gjs_render()
	{
		engine.render(std::span<float>(output.data(), glirps::sub_block_frame_count * engine.busCount()));
		return output.data();
	}
}
