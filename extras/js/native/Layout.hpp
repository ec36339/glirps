#pragma once

#include <glirps/glirps.hpp>

#include <cstddef>
#include <cstdint>

// What the C++ and the TypeScript sides of the binding agree on.
// `lib/encode.ts` and `lib/protocol.ts` hold the TypeScript side. The two are
// built and shipped together.
namespace glirps_js
{
	// LFO: enabled, shape, rate in hertz, depth, phase, delay in subticks,
	// fade-in in subticks, restart (`glirps::TableRestart`).
	inline constexpr std::uint32_t program_lfo_size = 8;

	// A sound program arrives as a flat array of numbers: the header, the scale
	// degrees, one record per voice, the number of tables, and each table.
	//
	// Header: voice count, base semitone, base cents, release subtick (0 for a
	// held sound), output gain, pitch glide seconds; tick multiplier, stepping mode, and the bit
	// depths of pitch, pulse width, cutoff, resonance, and gain, and the
	// SID ADSR delay bug flag, the SID decay rate flag, the raised sustain
	// mode, the snap sustain changes flag, the release from sustain level flag,
	// and the SID ring modulation flag; filter mode bits, cutoff, resonance,
	// saturation; key tracking amount, reference semitone, reference cents, and
	// tracked voice (-1 for the base pitch); the cutoff LFO; scale degree count.
	inline constexpr std::uint32_t program_header_size = 28 + program_lfo_size;
	inline constexpr std::uint32_t program_max_scale_size = 12;
	// Voice: waveform, pulse width, gain, attack, decay, sustain, release,
	// start subtick, ring mod source and hard sync source (-1 for none),
	// bypass filter, then for the pitch slide and for the pulse width delta: has
	// minimum, minimum, has maximum, maximum; then restart phase on gate; then
	// the LFOs of the pitch offset, the pulse width, and the gain; then pitch
	// glide seconds.
	inline constexpr std::uint32_t program_voice_size = 21 + (3 * program_lfo_size);
	// Table: target, voice (0 for a filter table), loops, loop start subtick,
	// restart (`glirps::TableRestart`), segment count, value count; then per
	// segment: start subtick, value count, interval in subticks, interpolation
	// mode; then per value: minimum, maximum.
	inline constexpr std::uint32_t program_table_header_size = 7;
	inline constexpr std::uint32_t program_segment_size = 4;
	inline constexpr std::uint32_t program_value_size = 2;

	// The live controls of a sound arrive as a flat array of numbers too, the
	// image of a `glirps::ControlParams` followed by that of a `MixControls`.
	// Values the flags do not name are ignored.
	//
	// Shared part: flags, reset flags (`glirps::ControlFlag` bits), pitch in
	// cents, cutoff, gain multiplier, resonance, filter mode bits (as in the
	// program header), pitch glide seconds.
	inline constexpr std::uint32_t controls_shared_size = 8;
	// Then one entry for each of `glirps::max_voices_per_instance` voices:
	// flags, reset flags (`glirps::VoiceControlFlag` bits), pitch in cents,
	// pulse width offset, gain multiplier, waveform, bypass filter, gate, attack
	// seconds, decay seconds, sustain level, release seconds, ring modulation,
	// hard sync, restart phase on gate, start phase, pitch glide seconds.
	inline constexpr std::uint32_t controls_voice_size = 17;
	// Then the table start in subticks, which only a start reads. Then the
	// controls of the bus mixer, the image of a `MixControls`, which the core
	// never sees: flags, reset flags (`MixControlFlag` bits), send gain.
	inline constexpr std::uint32_t controls_tail_size = 4;
	inline constexpr std::size_t controls_size = controls_shared_size
		+ std::size_t{glirps::max_voices_per_instance} * controls_voice_size + controls_tail_size;

	// What a table drives: the tables of `VoiceTables` in their order, then
	// those of `FilterTables`.
	enum class TableTarget : std::uint8_t
	{
		waveform,
		arpeggio,
		pitch_slide,
		pitch_offset,
		pulse_width_delta,
		pulse_width,
		gain,
		gate,
		cutoff,
		resonance,
		count,
	};

	inline constexpr std::uint32_t voice_table_target_count = static_cast<std::uint32_t>(TableTarget::cutoff);
	inline constexpr std::uint32_t filter_table_target_count
		= static_cast<std::uint32_t>(TableTarget::count) - voice_table_target_count;

	// As many as values: `durationsSubticks` in `lib/program.ts` gives each
	// value a segment of its own.
	inline constexpr std::uint32_t max_segments_per_table = 1024;
	inline constexpr std::uint32_t max_values_per_table = 1024;
	inline constexpr std::uint32_t max_tables
		= glirps::max_voices_per_instance * voice_table_target_count + filter_table_target_count;

	// No program is larger than this.
	inline constexpr std::size_t program_max_size = program_header_size + program_max_scale_size
		+ std::size_t{glirps::max_voices_per_instance} * program_voice_size + 1
		+ std::size_t{max_tables}
			* (program_table_header_size + max_segments_per_table * program_segment_size
				+ max_values_per_table * program_value_size);

	// Results of the engine's functions that can fail. Success is never
	// negative.
	inline constexpr int result_invalid = -1;
	inline constexpr int result_full = -2;
	inline constexpr int result_refused = -3;
}
