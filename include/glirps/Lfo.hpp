#pragma once

/// @file
/// Low-frequency oscillators that modulate a parameter on top of its table or base value.

#include "Table.hpp"

#include <cstdint>

namespace glirps
{
	/// The waveform of an LFO. Each is a value from -1 to 1 over one cycle,
	/// which starts at the LFO's `Lfo::phase`.
	enum class LfoShape : std::uint8_t
	{
		/// Starts at 0, rising.
		sine,
		/// Starts at 0, rises to 1 at a quarter of the cycle, falls to -1 at
		/// three quarters, and rises back to 0.
		triangle,
		/// 1 for the first half of the cycle, -1 for the second.
		square,
		/// Rises from -1 to 1 over the cycle. A negative `Lfo::depth` makes it
		/// fall.
		saw,
		/// Sample and hold: one value per cycle, drawn uniformly from the
		/// instance's seed, so a render is deterministic. A restart draws anew,
		/// as a restarting table does.
		random,
	};

	/// A low-frequency oscillator applied on top of one parameter's table
	/// value, or its base value where it has no table. Sampled once per
	/// effective tick, like the tables, then clamped and quantized like any
	/// parameter value. At a `GritProfile::tick_multiplier` of 1 the control
	/// rate is 50 Hz, so a fast LFO aliases. How it combines with the parameter,
	/// and the unit of `depth`, are fixed by the parameter: see the members of
	/// `VoiceLfos` and `FilterLfos`.
	struct Lfo
	{
		/// Whether the LFO is active. If false, the LFO is ignored and need not
		/// be valid.
		bool enabled = false;
		/// The waveform.
		LfoShape shape = LfoShape::sine;
		/// The rate in hertz, positive and finite.
		float hz = 1.0f;
		/// The amount, in the unit of the parameter. Finite.
		float depth = 0.0f;
		/// Where in its cycle the LFO starts, in `[0, 1)`.
		float phase = 0.0f;
		/// Time, in subticks from the LFO's time 0, before the LFO starts. The
		/// cycle starts at `phase` when the delay ends.
		std::uint32_t delay_subticks = 0;
		/// Time, in subticks after the delay, over which the depth ramps
		/// linearly from 0 to `depth`. 0 starts at full depth.
		std::uint32_t fade_in_subticks = 0;
		/// When the LFO's time goes back to 0, so that its delay, fade-in and
		/// cycle start over, on the same gate-on edges as a table with the same
		/// `TableRestart`, and in the same effective tick. A voice LFO may
		/// restart on `voice_gate_on`, the filter's LFO on `instance_gate_on`
		/// or `any_voice_gate_on`. The first note starts as far in as an LFO
		/// that never restarts.
		TableRestart restart = TableRestart::never;
	};

	/// The LFOs of one voice. Their time 0 is the voice's start, as for its
	/// tables, or its last gate-on edge for an LFO that restarts on it.
	struct VoiceLfos
	{
		/// Vibrato: semitones added to the voice's pitch. `depth` in semitones.
		Lfo pitch_offset;
		/// Pulse width modulation: duty added to the voice's pulse width, before
		/// it is clamped to `[pulse_width_floor, pulse_width_ceiling]`. `depth` as
		/// a duty.
		Lfo pulse_width;
		/// Tremolo: multiplies the voice's gain by `1 - depth * (value + 1) / 2`,
		/// so the gain dips below its current value by up to `depth` and never
		/// rises above it. `depth` in `[0, 1]`.
		Lfo gain;
	};

	/// The LFO of the shared filter. Its time 0 is the instance's start, as for
	/// the filter's tables, or the last gate-on edge it restarts on.
	struct FilterLfos
	{
		/// Filter wobble: multiplies the cutoff by `2^(depth * value)`. `depth`
		/// in octaves. Applied on top of a live cutoff override too.
		Lfo cutoff;
	};
}
