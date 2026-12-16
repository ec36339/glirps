#pragma once

/// @file
/// The sound description a synth consumes.

#include "EnvelopeSpec.hpp"
#include "FilterMode.hpp"
#include "GritProfile.hpp"
#include "Lfo.hpp"
#include "Table.hpp"
#include "Waveform.hpp"
#include "constants.hpp"

#include <cstdint>

namespace glirps
{
	/// Semitone index of C-3, the default base pitch.
	inline constexpr std::int32_t default_base_semitone = 36;

	/// Base pitch as a note index plus cents. The note index counts semitones
	/// above C-0. Scientific-pitch strings are parsed by the consumer.
	struct Pitch
	{
		/// Semitones above C-0.
		std::int32_t semitone = default_base_semitone;
		/// Offset from `semitone`, in cents.
		std::int32_t cents = 0;
	};

	/// Per-voice tables. A table whose `Table::enabled` is false is ignored, and
	/// its parameter keeps its base value.
	struct VoiceTables
	{
		/// Waveform selection.
		Table<Waveform> waveform;
		/// Semitone offset from the base pitch.
		Table<std::int32_t> arpeggio;
		/// Cents added to a running pitch accumulator once per effective tick.
		Table<float> pitch_slide;
		/// Absolute pitch offset from the base pitch, in fractional semitones.
		Table<float> pitch_offset;
		/// Duty added to a running pulse width once per effective tick.
		Table<float> pulse_width_delta;
		/// Absolute pulse width, replacing the base pulse width. Not enabled
		/// together with `pulse_width_delta`.
		Table<float> pulse_width;
		/// Voice gain, as a linear multiplier.
		Table<float> gain;
		/// Per-voice retrigger gate, ANDed with the gate that `synthSetGate` or
		/// `release_subtick` establishes. If `gate.enabled` is false, the table never
		/// closes the gate.
		Table<bool> gate;
		/// Narrows `pitch_slide`'s runtime clamp.
		AccumulateBounds pitch_slide_bounds;
		/// Narrows `pulse_width_delta`'s runtime clamp.
		AccumulateBounds pulse_width_delta_bounds;
	};

	/// One voice: base parameters, its own envelope, and its tables.
	struct VoiceProgram
	{
		/// Base waveform, used until a `tables.waveform` value replaces it.
		Waveform waveform = Waveform::pulse;
		/// Base duty cycle of a pulse waveform, in
		/// `[pulse_width_floor, pulse_width_ceiling]`.
		// NOLINTNEXTLINE(cppcoreguidelines-avoid-magic-numbers): a default value, named by its member.
		float pulse_width = 0.5f;
		/// Base voice gain, as a linear multiplier.
		float gain = 1.0f;
		/// This voice's own amplitude envelope.
		EnvelopeSpec envelope;
		/// Automation of this voice's parameters over time.
		VoiceTables tables;
		/// Instance time, in subticks, this voice becomes active at. Before
		/// it, the voice's envelope and every `VoiceTables` table hold
		/// inactive. `0` is immediate. Also the time origin of this voice's
		/// tables.
		std::uint32_t start_subtick = 0;
		/// Whether `ring_mod_source` is active.
		bool has_ring_mod_source = false;
		/// Index into this program's `voices`, naming the voice this voice
		/// ring-modulates against. Meaningful only when `has_ring_mod_source`
		/// is true.
		std::uint32_t ring_mod_source = 0;
		/// Whether `hard_sync_source` is active.
		bool has_hard_sync_source = false;
		/// Index into this program's `voices`, naming the voice this voice
		/// hard-syncs to. Meaningful only when `has_hard_sync_source` is
		/// true.
		std::uint32_t hard_sync_source = 0;
		/// Whether this voice bypasses the shared filter. If true, it is added
		/// to the filter's output. If false, it goes through the filter.
		bool bypass_filter = false;
		/// Whether the voice's oscillator restarts at its start phase on every
		/// gate-on edge of the voice, so that every note, and every voice
		/// doubled with it, starts at the same phase. False leaves the phase
		/// running, as on the reference chip. `VoiceControl::start_phase` gives
		/// the start phase, 0 by default.
		bool restart_phase_on_gate = false;
		/// Low-frequency oscillators on this voice's parameters, applied on
		/// top of `tables`.
		VoiceLfos lfos;
		/// Time, in seconds from 0 to `pitch_glide_seconds_ceiling`, over
		/// which a change of this voice's live pitch, `VoiceControl::pitch_cents`,
		/// is reached: in equal steps in cents, one per effective tick. `0`
		/// changes the pitch in one step, at the next effective tick.
		float pitch_glide_seconds = 0.0f;
	};

	/// Per-chip filter tables. `Table::enabled` works as in `VoiceTables`.
	struct FilterTables
	{
		/// Filter cutoff, in hertz.
		Table<float> cutoff;
		/// Filter resonance, as a Q factor.
		Table<float> resonance;
	};

	/// Which pitch filter key tracking follows.
	enum class KeyTrackingSource : std::uint8_t
	{
		/// The sound's base pitch, with its seeded variation and the live
		/// `ControlParams::pitch_cents`.
		base_pitch,
		/// The current pitch of the voice `FilterKeyTracking::voice`: the base
		/// pitch with that voice's arpeggio, slide and offset tables and the live
		/// pitch of the sound and of the voice.
		voice,
	};

	/// Moves the filter cutoff with the pitch, as a player computes it from the
	/// note. Off by default.
	struct FilterKeyTracking
	{
		/// Octaves the cutoff moves per octave of pitch: 1 follows the pitch,
		/// 0.5 moves half as far, and a negative amount darkens as the pitch
		/// rises. 0 is off. Must be finite.
		float amount = 0.0f;
		/// The pitch at which the cutoff is the program's own.
		Pitch reference_pitch;
		/// Which pitch the cutoff follows.
		KeyTrackingSource source = KeyTrackingSource::base_pitch;
		/// Index into the program's `voices`. Meaningful only when `source` is
		/// `KeyTrackingSource::voice`.
		std::uint32_t voice = 0;
	};

	/// The one filter of a chip instance, shared by the voices that do not bypass it.
	/// See `VoiceProgram::bypass_filter`.
	struct FilterProgram
	{
		/// The responses summed into the filter's output.
		FilterModeSet modes;
		/// Base cutoff, used until a `tables.cutoff` value replaces it.
		// NOLINTNEXTLINE(cppcoreguidelines-avoid-magic-numbers): a default value, named by its member.
		float cutoff_hz = 20000.0f;
		/// Base resonance as a Q factor, used until a `tables.resonance` value
		/// replaces it.
		float resonance_q = default_resonance_q;
		/// Drive into the filter's saturating stage, in the range 0 to 1.
		/// Fixed for the instance's life.
		float saturation = 0.0f;
		/// Automation of the filter's parameters over time.
		FilterTables tables;
		/// How the cutoff follows the pitch. Scales the cutoff that
		/// `tables.cutoff` or `cutoff_hz` gives, once per effective tick, before
		/// the grit stage. A live `ControlParams::cutoff_hz` replaces the tracked
		/// cutoff.
		FilterKeyTracking key_tracking;
		/// Low-frequency oscillator on the filter's cutoff, applied on top of
		/// `tables`.
		FilterLfos lfos;
	};

	/// Gate behavior. A one-shot sound sets `has_release_subtick` and
	/// `release_subtick`; a sustained sound leaves `has_release_subtick` false and is gated by the consumer
	/// through `synthSetGate`.
	struct GateProgram
	{
		/// Whether `release_subtick` is active.
		bool has_release_subtick = false;
		/// Instance time, in subticks, at which a one-shot sound releases its
		/// gate: the gate is on for every block whose time is below it.
		/// Meaningful only when `has_release_subtick` is true.
		std::uint32_t release_subtick = 0;
	};

	/// One sound in the form this library consumes. Built by the consumer from
	/// its authored representation. Every pointer member is non-owning: the
	/// consumer allocates and owns the backing storage, and keeps it alive for
	/// at least as long as this `SoundProgram` is in use.
	struct SoundProgram
	{
		/// Quantization, stepping, and effective tick rate.
		GritProfile grit;
		/// Pitch every voice starts from, before tables and variation.
		Pitch base_pitch;
		/// Semitone degrees seeded pitch variation snaps to. If `scale_count` is
		/// zero, the seed does not vary the pitch. Non-owning; sized
		/// `scale_count`.
		const std::int32_t* scale = nullptr;
		/// Number of entries `scale` points to.
		std::uint32_t scale_count = 0;
		/// When and how the sound's gate releases.
		GateProgram gate;
		/// The filter shared by the voices that do not bypass it.
		FilterProgram filter;
		/// Chip-wide output gain, as a linear multiplier.
		float output_gain = 1.0f;
		/// At least one entry and at most `max_voices_per_instance`.
		/// Non-owning; sized `voice_count`.
		const VoiceProgram* voices = nullptr;
		/// Number of entries `voices` points to.
		std::uint32_t voice_count = 0;
		/// Time, in seconds from 0 to `pitch_glide_seconds_ceiling`, over
		/// which a change of the sound's live pitch, `ControlParams::pitch_cents`,
		/// is reached: in equal steps in cents, one per effective tick. `0`
		/// changes the pitch in one step, at the next effective tick. Each
		/// voice's own live pitch glides with `VoiceProgram::pitch_glide_seconds`.
		float pitch_glide_seconds = 0.0f;
	};
}
