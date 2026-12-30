#pragma once

#include "glirps/glirps.hpp"
#include "glirps/glirps_handles.hpp"

#include "glirps_golden/detail/program_builder.hpp"
#include "glirps_golden/detail/render.hpp"

#include <array>
#include <cstdint>
#include <memory>
#include <stdexcept>
#include <string>
#include <string_view>
#include <tuple>
#include <utility>
#include <vector>

// The sound programs and synth setups that the benchmarks share. The programs
// come from the golden checks, so they cover the same features, but they are
// sustained: they hold their gate, so an instance never finishes while it is
// measured.
namespace glirps::benchmarks
{
	namespace golden = glirps::golden::detail;

	inline constexpr std::uint32_t default_sample_rate_hz = 48000;
	inline constexpr std::uint32_t default_oversampling_factor = 16;

	// A program and the storage its tables and voices point into. Not
	// movable, so the pointers stay valid.
	struct ProgramHolder
	{
		golden::ProgramStorage storage;
		SoundProgram program;
	};

	// The programs, by name. `four_voices` is built here; every other one is
	// the golden case of the same feature.
	inline constexpr std::array program_names = {
		std::string_view("pulse"),
		std::string_view("noise"),
		std::string_view("ring_modulation"),
		std::string_view("hard_sync"),
		std::string_view("lowpass"),
		std::string_view("saturation"),
		std::string_view("tables"),
		std::string_view("lfos"),
		std::string_view("filter_routing"),
		std::string_view("four_voices"),
	};

	// Four voices of different waveforms through a lowpass filter whose
	// cutoff follows a table and an LFO, with voice tables on the first: a
	// heavy but ordinary program.
	inline void buildFourVoices(ProgramHolder& holder)
	{
		golden::setBaseProgram(holder.storage, golden::CaseSpec{.name = "four_voices"});
		SoundProgram& program = holder.storage.program;
		std::vector<VoiceProgram> voices{golden::makeBaseVoice(Waveform::pulse),
			golden::makeBaseVoice(Waveform::sawtooth),
			golden::makeBaseVoice(Waveform::triangle),
			golden::makeBaseVoice(Waveform::noise)};
		golden::addVoiceTables(holder.storage, voices.front().tables);
		golden::addLfos(program, voices.at(1).lfos);
		golden::addCutoffTable(holder.storage, program);
		golden::setVoices(holder.storage, std::move(voices));
	}

	[[nodiscard]] inline golden::CaseSpec caseFor(std::string_view name)
	{
		using golden::Feature;
		if (name == "pulse")
			return {.name = name};
		if (name == "noise")
			return {.name = name, .waveform = Waveform::noise};
		if (name == "ring_modulation")
			return {.name = name, .waveform = Waveform::triangle, .feature = Feature::ring_modulation};
		if (name == "hard_sync")
			return {.name = name, .waveform = Waveform::sawtooth, .feature = Feature::hard_sync};
		if (name == "lowpass")
			return {.name = name, .waveform = Waveform::sawtooth, .feature = Feature::lowpass};
		if (name == "saturation")
			return {.name = name, .waveform = Waveform::sawtooth, .feature = Feature::saturation};
		if (name == "tables")
			return {.name = name, .waveform = Waveform::sawtooth, .feature = Feature::tables};
		if (name == "lfos")
			return {.name = name, .waveform = Waveform::sawtooth, .feature = Feature::lfos};
		if (name == "filter_routing")
			return {.name = name, .waveform = Waveform::sawtooth, .feature = Feature::filter_routing};
		throw std::invalid_argument("unknown benchmark program: " + std::string(name));
	}

	// Builds the sustained program called `name`.
	[[nodiscard]] inline std::unique_ptr<ProgramHolder> makeProgram(std::string_view name)
	{
		auto holder = std::make_unique<ProgramHolder>();
		if (name == "four_voices")
			buildFourVoices(*holder);
		else
			std::ignore = golden::makeProgram(holder->storage, caseFor(name));
		// Hold the gate: the instance sustains until it is released.
		holder->storage.program.gate.has_release_subtick = false;
		holder->program = holder->storage.program;
		return holder;
	}

	// How a synth is set up for a benchmark.
	struct SynthSetup
	{
		std::uint32_t instances = 1;
		std::uint32_t sample_rate_hz = default_sample_rate_hz;
		std::uint32_t oversampling_factor = default_oversampling_factor;
		OutputStageMode output_stage = OutputStageMode::c64;
	};

	// Creates and configures a synth with room for `setup.instances` instances
	// of four voices each.
	[[nodiscard]] inline SynthOwner makeSynth(const SynthSetup& setup)
	{
		const CreateResult created = synthCreate(setup.instances, setup.instances * max_voices_per_instance);
		if (!created)
			throw std::runtime_error("synthCreate failed");
		SynthOwner synth(created.synth);
		synthSetParameter(created.synth, parameters::output_stage, setup.output_stage);
		synthConfigure(created.synth, setup.sample_rate_hz, setup.oversampling_factor);
		return synth;
	}

	// Starts an instance of `program`, with a seed of its own.
	[[nodiscard]] inline ChipInstanceHandle
	startInstance(SynthHandle synth, const SoundProgram& program, std::uint64_t seed)
	{
		const StartResult started = synthStart(synth, program, seed);
		if (!started)
			throw std::runtime_error("synthStart failed");
		return started.instance;
	}

	[[nodiscard]] inline std::string_view outputStageName(OutputStageMode mode) noexcept
	{
		return mode == OutputStageMode::none ? "none" : "c64";
	}
}
