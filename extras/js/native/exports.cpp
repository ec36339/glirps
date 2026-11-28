// The functions the wasm module exports. `lib/glirps-engine.d.mts` declares
// them for TypeScript.

#include "Engine.hpp"
#include "Layout.hpp"

#include <emscripten/emscripten.h>

#include <array>
#include <cstdint>

namespace
{
	glirps_js::Engine engine;
	// JavaScript writes a program here before loading it.
	std::array<double, glirps_js::program_max_size> scratch{};
	std::array<float, glirps::sub_block_frame_count> output{};
}

extern "C"
{
	EMSCRIPTEN_KEEPALIVE int gjs_create(std::uint32_t sample_rate_hz, std::uint32_t oversampling)
	{
		return engine.create(sample_rate_hz, oversampling) ? 0 : glirps_js::result_invalid;
	}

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

	// `flags` and `reset_flags` are `glirps::ControlFlag` bits.
	EMSCRIPTEN_KEEPALIVE int gjs_start(std::uint32_t program_id,
		std::uint32_t seed_low,
		std::uint32_t seed_high,
		std::uint32_t flags,
		float pitch_cents,
		float cutoff_hz,
		float gain_multiplier)
	{
		return engine.start(program_id,
			(static_cast<std::uint64_t>(seed_high) << 32U) | seed_low,
			glirps::ControlParams{.flags = flags,
				.pitch_cents = pitch_cents,
				.cutoff_hz = cutoff_hz,
				.gain_multiplier = gain_multiplier});
	}

	EMSCRIPTEN_KEEPALIVE int gjs_update_controls(int token,
		std::uint32_t flags,
		std::uint32_t reset_flags,
		float pitch_cents,
		float cutoff_hz,
		float gain_multiplier)
	{
		return engine.updateControls(token,
				   glirps::ControlParams{.flags = flags,
					   .reset_flags = reset_flags,
					   .pitch_cents = pitch_cents,
					   .cutoff_hz = cutoff_hz,
					   .gain_multiplier = gain_multiplier})
			? 0
			: glirps_js::result_invalid;
	}

	EMSCRIPTEN_KEEPALIVE void gjs_set_grit_scale(float scale) { engine.setGritScale(scale); }

	EMSCRIPTEN_KEEPALIVE int gjs_set_gate(int token, int on)
	{
		return engine.setGate(token, on != 0) ? 0 : glirps_js::result_invalid;
	}

	EMSCRIPTEN_KEEPALIVE int gjs_stop(int token) { return engine.stop(token) ? 0 : glirps_js::result_invalid; }

	EMSCRIPTEN_KEEPALIVE int gjs_take_ended() { return engine.takeEnded(); }

	// Renders one sub-block and returns the samples.
	EMSCRIPTEN_KEEPALIVE const float* gjs_render()
	{
		engine.render(output);
		return output.data();
	}
}
