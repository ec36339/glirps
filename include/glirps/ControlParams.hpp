#pragma once

/// @file
/// External control flags and parameters for a playing instance.

#include "Array.hpp"
#include "FilterMode.hpp"
#include "Waveform.hpp"
#include "constants.hpp"

#include <cstdint>

namespace glirps
{
	/// The flags that name which fields of a `ControlParams` a call carries.
	struct ControlFlag
	{
		/// `pitch_cents` is applied: added to the instance's assembled pitch.
		inline static constexpr std::uint32_t pitch_cents = 1U << 0;
		/// `cutoff_hz` is applied: overrides the authored filter cutoff.
		inline static constexpr std::uint32_t cutoff_hz = 1U << 1;
		/// `gain_multiplier` is applied: scales the chip output gain.
		inline static constexpr std::uint32_t gain_multiplier = 1U << 2;
		/// `resonance_q` is applied: overrides the authored filter resonance.
		inline static constexpr std::uint32_t resonance_q = 1U << 3;
		/// `filter_modes` is applied: overrides the authored filter modes.
		inline static constexpr std::uint32_t filter_modes = 1U << 4;
	};

	/// The flags that name which fields of a `VoiceControl` a call carries.
	struct VoiceControlFlag
	{
		/// `pitch_cents` is applied: added to this voice's assembled pitch.
		inline static constexpr std::uint32_t pitch_cents = 1U << 0;
		/// `pulse_width` is applied: added to this voice's evaluated pulse
		/// width.
		inline static constexpr std::uint32_t pulse_width = 1U << 1;
		/// `gain_multiplier` is applied: scales this voice's evaluated gain.
		inline static constexpr std::uint32_t gain_multiplier = 1U << 2;
		/// `waveform` is applied: overrides this voice's evaluated waveform.
		inline static constexpr std::uint32_t waveform = 1U << 3;
		/// `bypass_filter` is applied: overrides this voice's filter routing.
		inline static constexpr std::uint32_t bypass_filter = 1U << 4;
		/// `gate` is applied: gates this voice, ANDed with the instance gate
		/// and the voice's `gate` table.
		inline static constexpr std::uint32_t gate = 1U << 5;
		/// `attack_seconds` is applied: replaces this voice's envelope attack
		/// time.
		inline static constexpr std::uint32_t attack_seconds = 1U << 6;
		/// `decay_seconds` is applied: replaces this voice's envelope decay
		/// time.
		inline static constexpr std::uint32_t decay_seconds = 1U << 7;
		/// `sustain_level` is applied: replaces this voice's envelope sustain
		/// level.
		inline static constexpr std::uint32_t sustain_level = 1U << 8;
		/// `release_seconds` is applied: replaces this voice's envelope release
		/// time.
		inline static constexpr std::uint32_t release_seconds = 1U << 9;
		/// `ring_mod` is applied: turns this voice's ring modulation on or off.
		inline static constexpr std::uint32_t ring_mod = 1U << 10;
		/// `hard_sync` is applied: turns this voice's hard sync on or off.
		inline static constexpr std::uint32_t hard_sync = 1U << 11;
	};

	/// External control of one voice, as one entry of `ControlParams::voices`.
	/// Its own `flags` and `reset_flags` work as those of `ControlParams` do.
	/// None of its values restarts a table: the voice's tables keep running,
	/// and the values apply on top of them. Only `gate` can retrigger an
	/// envelope, as any gate edge does: closing it releases the envelope and
	/// opening it again starts a new attack. The envelope fields change the
	/// envelope's rates and sustain level while it keeps its phase and level.
	struct VoiceControl
	{
		/// `VoiceControlFlag` bits naming the fields to apply.
		std::uint32_t flags = 0;
		/// `VoiceControlFlag` bits naming the fields to restore.
		std::uint32_t reset_flags = 0;
		/// Pitch offset in cents added to this voice's assembled pitch, on top
		/// of `ControlParams::pitch_cents`. A reset restores 0.
		float pitch_cents = 0.0f;
		/// Offset added to this voice's evaluated pulse width before the
		/// result is clamped to `[pulse_width_floor, pulse_width_ceiling]`.
		/// A reset restores 0.
		float pulse_width = 0.0f;
		/// Multiplies this voice's evaluated gain; a new value replaces the
		/// previous multiplier. A flagged 1 leaves the level unchanged, 0
		/// silences the voice without releasing its gate. Stacks with
		/// `ControlParams::gain_multiplier`. A reset restores 1.
		float gain_multiplier = 1.0f;
		/// Waveform override, replacing the authored waveform or the current
		/// value of a waveform table until a reset. A flagged value that is not
		/// a `Waveform` enumerator is ignored.
		Waveform waveform = Waveform::pulse;
		/// Filter routing override, replacing the program's
		/// `VoiceProgram::bypass_filter` until a reset: true routes the voice
		/// around the shared filter, false through it.
		bool bypass_filter = false;
		/// Per-voice gate, ANDed with the instance gate and the voice's `gate`
		/// table, so a voice sounds only while all three are open. False
		/// releases the voice's envelope, true lets it gate on again. A
		/// reset restores true, the authored state, in which the instance gate
		/// and the `gate` table decide alone. Closing every voice's gate while
		/// the instance gate stays open leaves a silent instance that holds its
		/// slot until it is released, since an instance completes only after
		/// its instance gate closes.
		bool gate = true;
		/// Turns the voice's ring modulation on or off until a reset, against
		/// the source voice that the program names in
		/// `VoiceProgram::ring_mod_source`. A voice whose program names no
		/// source has none to turn on: true then has no effect. A reset
		/// restores true, the authored state.
		bool ring_mod = true;
		/// Turns the voice's hard sync on or off until a reset, against the
		/// source voice that the program names in
		/// `VoiceProgram::hard_sync_source`. A voice whose program names no
		/// source has none to turn on: true then has no effect. A reset
		/// restores true, the authored state.
		bool hard_sync = true;
		/// Envelope attack time in seconds, replacing the authored
		/// `EnvelopeSpec::attack_seconds` until a reset. Clamped to the range of
		/// an authored value. The envelope keeps its phase and level: a voice in
		/// its attack continues it at the new rate.
		// NOLINTNEXTLINE(cppcoreguidelines-avoid-magic-numbers): a default value, named by its member.
		float attack_seconds = 0.002f;
		/// Envelope decay time in seconds, replacing the authored
		/// `EnvelopeSpec::decay_seconds` until a reset. Clamped to the range of
		/// an authored value.
		// NOLINTNEXTLINE(cppcoreguidelines-avoid-magic-numbers): a default value, named by its member.
		float decay_seconds = 0.006f;
		/// Envelope sustain level, replacing the authored
		/// `EnvelopeSpec::sustain_level` until a reset. Clamped to `[0, 1]`. A
		/// voice in its sustain takes the new level from the next sample. In its
		/// decay, or in its sustain when the level is raised, the level rises to
		/// the new sustain, unless `GritProfile::enable_sid_sustain_no_rise` is
		/// set.
		float sustain_level = 1.0f;
		/// Envelope release time in seconds, replacing the authored
		/// `EnvelopeSpec::release_seconds` until a reset. Clamped to the range of
		/// an authored value.
		// NOLINTNEXTLINE(cppcoreguidelines-avoid-magic-numbers): a default value, named by its member.
		float release_seconds = 0.006f;
	};

	/// The flagged external-control aggregate both `synthStart` and
	/// `synthUpdateControlParams` accept. Trivially copyable and
	/// standard-layout, so it crosses the public boundary by value. A field is
	/// applied only if its flag is set in `flags`; otherwise its current value is
	/// kept (at start, the authored one). A flagged non-finite value is ignored.
	/// `synthUpdateControlParams` restores fields named in `reset_flags` to their
	/// authored state, even if also flagged; `synthStart` ignores `reset_flags`.
	struct ControlParams
	{
		/// `ControlFlag` bits naming the fields to apply.
		std::uint32_t flags = 0;
		/// `ControlFlag` bits naming the fields to restore.
		std::uint32_t reset_flags = 0;
		/// Pitch offset in cents added to the instance's assembled pitch.
		float pitch_cents = 0.0f;
		/// Filter cutoff override in hertz. A flagged zero overrides to the
		/// cutoff floor rather than restoring the authored cutoff.
		float cutoff_hz = 0.0f;
		/// Multiplies the program's `output_gain`; a new value replaces the
		/// previous multiplier. A flagged 1 leaves the level unchanged, 0 silences
		/// it without releasing the gate.
		float gain_multiplier = 1.0f;
		/// Filter resonance override, clamped to
		/// `[resonance_q_floor, resonance_q_ceiling]` like an authored value.
		float resonance_q = default_resonance_q;
		/// Filter modes override. All four false passes the filter's input
		/// through unfiltered, as for authored modes.
		FilterModeSet filter_modes{};
		/// Per-voice control: entry `i` applies to voice `i` of the program.
		/// Entries at or past the program's `voice_count` are ignored.
		shims::Array<VoiceControl, max_voices_per_instance> voices{};
	};
}
