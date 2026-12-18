// The functions the wasm module exports. `lib/glirps-engine.d.mts` declares
// them for TypeScript.

#include "Engine.hpp"
#include "Layout.hpp"
#include "ProgramReader.hpp"

#include <emscripten/emscripten.h>

#include <algorithm>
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

namespace
{
	// A frame from JavaScript. Negative, and anything that is not a number, is
	// 0, and a frame is at most the largest safe integer.
	std::uint64_t toFrame(double frame)
	{
		constexpr double max_frame = 9007199254740991.0;
		if (!(frame > 0))
			return 0;
		return static_cast<std::uint64_t>(std::min(frame, max_frame));
	}
}

extern "C"
{
	// `bus_count` mono output buses, from 1 to `max_buses`. `alignment` is a
	// value of `glirps_js::ControlAlignment`, and `output_stage` one of
	// `glirps::OutputStageMode`.
	EMSCRIPTEN_KEEPALIVE int gjs_create(std::uint32_t sample_rate_hz,
		std::uint32_t oversampling,
		std::uint32_t bus_count,
		std::uint32_t alignment,
		std::uint32_t output_stage)
	{
		constexpr auto alignments = static_cast<std::uint32_t>(glirps_js::ControlAlignment::none) + 1;
		constexpr auto output_stages = static_cast<std::uint32_t>(glirps::OutputStageMode::none) + 1;
		if (alignment >= alignments || output_stage >= output_stages)
			return glirps_js::result_invalid;
		return engine.create(sample_rate_hz,
				   oversampling,
				   bus_count,
				   static_cast<glirps_js::ControlAlignment>(alignment),
				   static_cast<glirps::OutputStageMode>(output_stage))
			? 0
			: glirps_js::result_invalid;
	}

	EMSCRIPTEN_KEEPALIVE std::uint32_t gjs_bus_count() { return engine.busCount(); }

	// The answer to the query `key`, a value of `glirps::SynthQuery`, or -1 if
	// it failed. Every query so far answers with a value of 0 or more.
	EMSCRIPTEN_KEEPALIVE double gjs_query(std::uint32_t key)
	{
		const glirps::QueryF64Result result = engine.query(static_cast<glirps::SynthQuery>(key));
		return result ? result.value : -1.0;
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

	EMSCRIPTEN_KEEPALIVE double* gjs_control_scratch() { return control_scratch.data(); }

	// `controls` is the image of the live controls that apply from the start,
	// in the layout of `Layout.hpp`: the control scratch buffer, or any other
	// array of `controls_size` numbers.
	// The sound is heard on bus `bus`, from 0 to `gjs_bus_count() - 1`, and is
	// sent to bus `send_bus` too, unless that is -1 or `bus`. It is heard from
	// its first base tick at or after frame `at`, counted from the first
	// rendered frame. Frames are whole numbers in doubles, which hold them
	// exactly for far longer than a context runs. If `immediate` is not 0,
	// the start is immediate: see `Engine::start`.
	EMSCRIPTEN_KEEPALIVE int gjs_start(std::uint32_t program_id,
		std::uint32_t seed_low,
		std::uint32_t seed_high,
		std::uint32_t bus,
		std::int32_t send_bus,
		double at,
		int immediate,
		const double* controls)
	{
		glirps::ControlParams params;
		glirps_js::MixControls mix;
		if (!glirps_js::readControls(std::span<const double>(controls, glirps_js::controls_size), params, mix))
			return glirps_js::result_invalid;
		constexpr std::uint32_t seed_low_bits = 32;
		const std::uint64_t seed = (static_cast<std::uint64_t>(seed_high) << seed_low_bits) | seed_low;
		const std::uint32_t send = send_bus < 0 ? glirps_js::no_send_bus : static_cast<std::uint32_t>(send_bus);
		return engine.start(program_id, seed, bus, send, toFrame(at), immediate != 0, params, mix);
	}

	// The frame at which a start of the program asked for frame `at` is heard,
	// immediate if `immediate` is not 0, or a negative result.
	EMSCRIPTEN_KEEPALIVE double gjs_start_frame(std::uint32_t program_id, double at, int immediate)
	{
		return static_cast<double>(engine.startFrame(program_id, toFrame(at), immediate != 0));
	}

	// The frame at which a call to the sound asked for frame `at` takes effect:
	// a stop if `is_stop` is not 0, and otherwise a change to its live controls
	// or gate.
	EMSCRIPTEN_KEEPALIVE double gjs_call_frame(int token, int is_stop, double at)
	{
		return static_cast<double>(engine.callFrame(token, is_stop != 0, toFrame(at)));
	}

	// `controls` is as for `gjs_start`; its reset flags restore controls.
	EMSCRIPTEN_KEEPALIVE int gjs_update_controls(int token, const double* controls)
	{
		glirps::ControlParams params;
		glirps_js::MixControls mix;
		if (!glirps_js::readControls(std::span<const double>(controls, glirps_js::controls_size), params, mix))
			return glirps_js::result_invalid;
		return engine.updateControls(token, params, mix) ? 0 : glirps_js::result_invalid;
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
