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
	};

	/// External control of one voice, as one entry of `ControlParams::voices`.
	/// Its own `flags` and `reset_flags` work as those of `ControlParams` do.
	/// None of its values retriggers an envelope or restarts a table: the
	/// voice's tables keep running, and the values apply on top of them.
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
