#pragma once

#include "glirps/glirps.hpp"
#include "glirps/glirps_handles.hpp"

#include "cases.hpp"
#include "program_builder.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <format>
#include <limits>
#include <optional>
#include <span>
#include <string>
#include <utility>
#include <variant>
#include <vector>

// How the golden programs are built, rendered, and hashed. Internal: no
// compatibility is promised for anything in `detail`.
namespace glirps::golden::detail
{
	// The render settings of every case. Changing one changes the hashes.
	inline constexpr std::uint32_t sample_rate_hz = 48000;
	inline constexpr std::uint32_t oversampling_factor = 16;
	inline constexpr std::uint32_t frames_per_base_tick = sample_rate_hz / control_grid_base_rate_hz;

	inline constexpr std::uint32_t render_base_ticks = 30;
	inline constexpr std::uint32_t release_base_tick = 20;
	inline constexpr std::uint32_t sub_blocks_per_base_tick = frames_per_base_tick / sub_block_frame_count;
	inline constexpr std::uint32_t frames_per_rendered_tick = sub_blocks_per_base_tick * sub_block_frame_count;

	inline void addFilter(SoundProgram& program, FilterModeSet modes) noexcept
	{
		program.filter.modes = modes;
		program.filter.cutoff_hz = 1200.0f;
		program.filter.resonance_q = 4.0f;
	}

	// A pitch offset table of one segment, whose values are four base ticks
	// apart.
	inline Table<float> makePitchOffsetTable(ProgramStorage& storage, InterpolationMode mode)
	{
		constexpr std::uint16_t interval = 4 * subticks_per_base_tick;
		return makeSegmentTable<float>(storage,
			{Segment{.value_count = 4, .interval_subticks = interval, .interpolation_mode = mode}},
			{{.min = 0.0f, .max = 0.0f},
				{.min = 7.0f, .max = 7.0f},
				{.min = -3.0f, .max = -3.0f},
				{.min = 5.0f, .max = 5.0f}});
	}

	// Sets everything in the program of `golden` that does not depend on its
	// feature, except the voices.
	inline void setBaseProgram(ProgramStorage& storage, const CaseSpec& golden)
	{
		SoundProgram& program = storage.program;
		program.grit.tick_multiplier = golden.tick_multiplier;
		program.grit.enable_sid_adsr_delay_bug = golden.enable_sid_adsr_delay_bug;
		program.grit.release_from_sustain_level = golden.release_from_sustain_level;
		program.base_pitch = Pitch{.semitone = 45, .cents = 7};
		program.gate.has_release_subtick = true;
		program.gate.release_subtick = release_base_tick * subticks_per_base_tick;
		// Seeded pitch variation, so different seeds sound different.
		setScale(storage, {0, 2, 3, 5, 7, 8, 10});
	}

	inline VoiceProgram makeBaseVoice(Waveform waveform) noexcept
	{
		VoiceProgram voice;
		voice.waveform = waveform;
		voice.pulse_width = 0.3f;
		voice.envelope = EnvelopeSpec{.attack_seconds = 0.01f,
			.decay_seconds = 0.05f,
			.sustain_level = 0.6f,
			.release_seconds = 0.08f};
		return voice;
	}

	// Appends `source`, silenced, as a modulation source.
	inline void addModulationSource(ProgramStorage& storage, std::vector<VoiceProgram>& voices, VoiceProgram source)
	{
		source.gain = 0.0f;
		source.tables.arpeggio = makeIntTable(storage, {19});
		source.tables.arpeggio.enabled = true;
		voices.push_back(source);
	}

	// Appends `dry` as a higher pulse voice that goes around the filter.
	inline void addBypassVoice(ProgramStorage& storage, std::vector<VoiceProgram>& voices, VoiceProgram dry)
	{
		dry.waveform = Waveform::pulse;
		dry.bypass_filter = true;
		dry.tables.arpeggio = makeIntTable(storage, {24});
		dry.tables.arpeggio.enabled = true;
		voices.push_back(dry);
	}

	inline void addVoiceTables(ProgramStorage& storage, VoiceTables& tables)
	{
		tables.waveform = makeWaveformTable(storage, {Waveform::pulse, Waveform::sawtooth}, 0, 4);
		tables.waveform.enabled = true;
		tables.arpeggio
			= makeIntTable(storage, {0, 4, 7}, 0, 2, {std::nullopt, ValueRange<std::int32_t>{.min = 2, .max = 5}});
		tables.arpeggio.enabled = true;
		tables.pitch_slide = makeFloatTable(storage, {15.0f});
		tables.pitch_slide.enabled = true;
		tables.pulse_width = makeFloatTable(storage, {0.1f, 0.5f, 0.8f}, 0, 3);
		tables.pulse_width.enabled = true;
		tables.gain = makeFloatTable(storage, {1.0f, 0.4f}, 0, 5);
		tables.gain.enabled = true;
		tables.gate = makeBoolTable(storage, {true, true, true, false}, 0, 2);
		tables.gate.enabled = true;
	}

	inline void addPitchOffsetTable(ProgramStorage& storage, VoiceTables& tables, InterpolationMode mode)
	{
		tables.pitch_offset = makePitchOffsetTable(storage, mode);
		tables.pitch_offset.enabled = true;
	}

	inline void addCutoffTable(ProgramStorage& storage, SoundProgram& program)
	{
		program.filter.tables.cutoff = makeFloatTable(storage, {500.0f, 2000.0f, 6000.0f}, 0, 4);
		program.filter.tables.cutoff.enabled = true;
	}

	inline void addResonanceTable(ProgramStorage& storage, SoundProgram& program)
	{
		program.filter.tables.resonance = makeFloatTable(storage, {0.7f, 12.0f, 3.0f}, 0, 4);
		program.filter.tables.resonance.enabled = true;
	}

	// A delayed vibrato that fades in, pulse width modulation, a tremolo, and
	// a random cutoff through a lowpass filter.
	inline void addLfos(SoundProgram& program, VoiceLfos& lfos)
	{
		lfos.pitch_offset = Lfo{.enabled = true,
			.shape = LfoShape::sine,
			.hz = 5.5f,
			.depth = 0.3f,
			.delay_subticks = subticks_per_base_tick,
			.fade_in_subticks = 2 * subticks_per_base_tick};
		lfos.pulse_width = Lfo{.enabled = true, .shape = LfoShape::triangle, .hz = 2.0f, .depth = 0.2f};
		lfos.gain = Lfo{.enabled = true, .shape = LfoShape::square, .hz = 4.0f, .depth = 0.4f, .phase = 0.5f};
		addFilter(program, {.lowpass = true});
		program.filter.lfos.cutoff = Lfo{.enabled = true, .shape = LfoShape::random, .hz = 8.0f, .depth = 1.5f};
	}

	// Adds `feature` to `program` and `voices`. `voices` holds only
	// `base_voice`, which added voices start from.
	inline void addFeature(ProgramStorage& storage,
		SoundProgram& program,
		std::vector<VoiceProgram>& voices,
		const VoiceProgram& base_voice,
		Feature feature)
	{
		switch (feature)
		{
		case Feature::none:
			break;
		case Feature::ring_modulation:
			addModulationSource(storage, voices, base_voice);
			voices.front().has_ring_mod_source = true;
			voices.front().ring_mod_source = 1;
			break;
		case Feature::hard_sync:
			addModulationSource(storage, voices, base_voice);
			voices.front().has_hard_sync_source = true;
			voices.front().hard_sync_source = 1;
			break;
		case Feature::lowpass:
			addFilter(program, {.lowpass = true});
			break;
		case Feature::bandpass:
			addFilter(program, {.lowpass = false, .bandpass = true});
			break;
		case Feature::highpass:
			addFilter(program, {.lowpass = false, .highpass = true});
			break;
		case Feature::notch:
			addFilter(program, {.lowpass = false, .notch = true});
			break;
		case Feature::saturation:
			addFilter(program, {.lowpass = true});
			program.filter.saturation = 0.5f;
			break;
		case Feature::tables:
			addVoiceTables(storage, voices.front().tables);
			addFilter(program, {.lowpass = true});
			addCutoffTable(storage, program);
			break;
		case Feature::pitch_offset_step:
			addPitchOffsetTable(storage, voices.front().tables, InterpolationMode::step);
			break;
		case Feature::pitch_offset_linear:
			addPitchOffsetTable(storage, voices.front().tables, InterpolationMode::linear);
			break;
		case Feature::pitch_offset_catmull_rom:
			addPitchOffsetTable(storage, voices.front().tables, InterpolationMode::catmull_rom);
			break;
		case Feature::pulse_width_delta:
			voices.front().tables.pulse_width_delta = makeFloatTable(storage, {0.02f});
			voices.front().tables.pulse_width_delta.enabled = true;
			break;
		case Feature::resonance_table:
			addFilter(program, {.lowpass = true});
			addResonanceTable(storage, program);
			break;
		case Feature::gate_retrigger:
			// On for 120 ms, off for 40 ms, with a release slow enough that
			// the gate on finds the chip's counter past the attack's period.
			voices.front().envelope.release_seconds = 2.0f;
			voices.front().tables.gate = makeBoolTable(storage, {true, true, true, false}, 0, 2);
			voices.front().tables.gate.enabled = true;
			break;
		case Feature::filter_routing:
			addFilter(program, {.lowpass = true});
			addBypassVoice(storage, voices, base_voice);
			break;
		case Feature::lfos:
			addLfos(program, voices.front().lfos);
			break;
		}
	}

	// Builds the program of `golden`.
	inline SoundProgram makeProgram(ProgramStorage& storage, const CaseSpec& golden)
	{
		setBaseProgram(storage, golden);
		const VoiceProgram base_voice = makeBaseVoice(golden.waveform);
		std::vector<VoiceProgram> voices{base_voice};
		addFeature(storage, storage.program, voices, base_voice, golden.feature);
		setVoices(storage, std::move(voices));
		return storage.program;
	}

	// Why a rendering stopped: the error of the call that failed.
	using RenderError = std::variant<CreateError, StartError>;

	// Names the failed call and its error value, for a failure message.
	[[nodiscard]] inline std::string describe(const RenderError& error)
	{
		if (const auto* create_error = std::get_if<CreateError>(&error))
			return std::format("synthCreate failed with CreateError {}", std::to_underlying(*create_error));
		return std::format("synthStart failed with StartError {}", std::to_underlying(std::get<StartError>(error)));
	}

	// Renders `golden` for a fixed duration. Blocks of one base tick are spaced
	// evenly over its sub-blocks.
	[[nodiscard]] inline std::expected<std::vector<float>, RenderError> renderCase(const CaseSpec& golden)
	{
		ProgramStorage storage;
		const SoundProgram program = makeProgram(storage, golden);

		const CreateResult created = synthCreate(1, max_voices_per_instance);
		if (!created)
			return std::unexpected(created.error);
		const SynthOwner synth(created.synth);
		synthSetParameter(created.synth, parameters::output_stage, golden.output_stage);
		synthConfigure(created.synth, sample_rate_hz, oversampling_factor);
		synthSetGritScale(created.synth, golden.grit_scale);
		const auto started = synthStart(created.synth, program, golden.seed, golden.onset_delay_base_ticks);
		if (!started)
			return std::unexpected(started.error);

		std::vector<float> samples(std::size_t{render_base_ticks} * frames_per_rendered_tick, 0.0f);
		std::span<float> remaining(samples);
		for (std::uint32_t tick = 0; tick < render_base_ticks; ++tick)
		{
			std::vector<ParameterBlock> blocks(synthGetBlocksPerBaseTick(created.synth, started.instance));
			const std::uint32_t written = synthEvaluateTick(created.synth, started.instance, shims::toSpan(blocks));
			std::uint32_t rendered_sub_blocks = 0;
			std::uint32_t block_index = 0;
			for (const ParameterBlock& block : std::span(blocks).first(written))
			{
				synthApplyBlock(created.synth, block);
				++block_index;
				const std::uint32_t end = sub_blocks_per_base_tick * block_index / written;
				const std::size_t frames = std::size_t{end - rendered_sub_blocks} * sub_block_frame_count;
				rendered_sub_blocks = end;
				if (frames == 0)
					continue;
				synthRender(created.synth, shims::toSpan(remaining.first(frames)));
				remaining = remaining.subspan(frames);
			}
		}
		synthRelease(created.synth, started.instance);
		return samples;
	}

	// FNV-1a 64 over the samples as little-endian 16-bit PCM.
	[[nodiscard]] inline std::uint64_t hashPcm16(std::span<const float> samples) noexcept
	{
		constexpr std::uint64_t offset_basis = 0xcbf29ce484222325ULL;
		constexpr std::uint64_t prime = 0x100000001b3ULL;
		constexpr float pcm_scale = static_cast<float>(std::numeric_limits<std::int16_t>::max());
		constexpr float pcm_min = static_cast<float>(std::numeric_limits<std::int16_t>::min());
		constexpr std::uint32_t bits_per_byte = std::numeric_limits<std::uint8_t>::digits;
		constexpr std::uint32_t byte_mask = std::numeric_limits<std::uint8_t>::max();

		std::uint64_t hash = offset_basis;
		const auto add = [&hash](std::uint32_t byte) { hash = (hash ^ (byte & byte_mask)) * prime; };
		for (const float sample : samples)
		{
			const float scaled = std::clamp(sample * (pcm_scale / full_scale), pcm_min, pcm_scale);
			const auto pcm = static_cast<std::uint16_t>(static_cast<std::int16_t>(std::lround(scaled)));
			add(pcm);
			add(pcm >> bits_per_byte);
		}
		return hash;
	}
}
