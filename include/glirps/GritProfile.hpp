#pragma once

/// @file
/// Quantization and stepping parameters of the grit stage.

#include <cstdint>

namespace glirps
{
	/// How a value is mapped onto its quantization step.
	enum class SteppingMode : std::uint8_t
	{
		/// Drops the low bits. Reference-hardware behavior.
		truncate,
		/// Snaps to the nearest step rather than the one below.
		round,
	};

	/// How an envelope treats a sustain level that a live control
	/// (`VoiceControl::envelope`) raises above the level of a voice that
	/// decays or sustains. See `GritProfile::raised_sustain`.
	enum class RaisedSustain : std::uint8_t
	{
		/// The level rises to the new sustain at the attack rate. The default.
		rise,
		/// The level stays where it is. The raised sustain applies from the
		/// next gate on.
		hold,
		/// As on the reference chip: the new level is never matched. The level
		/// keeps falling to silence at the decay rate and stays there until the
		/// next gate on.
		sid_fall,
	};

	/// Default quantization resolutions, in bits: the MOS 6581 register widths
	/// the reference grit profile models. This one is the pitch resolution.
	inline constexpr std::uint32_t reference_pitch_bits = 16;
	/// Default pulse width resolution, in bits.
	inline constexpr std::uint32_t reference_pulse_width_bits = 12;
	/// Default filter cutoff resolution, in bits.
	inline constexpr std::uint32_t reference_cutoff_bits = 11;
	/// Default filter resonance resolution, in bits.
	inline constexpr std::uint32_t reference_resonance_bits = 4;
	/// Default output gain resolution, in bits.
	inline constexpr std::uint32_t reference_gain_bits = 4;

	/// Quantization resolution in bits, one entry per parameter class.
	struct BitDepths
	{
		/// Resolution of a voice's frequency.
		std::uint32_t pitch = reference_pitch_bits;
		/// Resolution of a voice's pulse width.
		std::uint32_t pulse_width = reference_pulse_width_bits;
		/// Resolution of the shared filter's cutoff.
		std::uint32_t cutoff = reference_cutoff_bits;
		/// Resolution of the shared filter's resonance.
		std::uint32_t resonance = reference_resonance_bits;
		/// Resolution of the chip-wide output gain.
		std::uint32_t gain = reference_gain_bits;
	};

	/// The quantization and stepping parameter set applied at each effective
	/// tick. `tick_multiplier` sets the result of `synthGetBlocksPerBaseTick`;
	/// `stepping_mode` and `bit_depths` drive the quantization of every
	/// evaluated parameter.
	struct GritProfile
	{
		/// Effective ticks per base tick, from 1 to `max_tick_multiplier`.
		std::uint32_t tick_multiplier = 1;
		/// How each quantized value is mapped onto its step.
		SteppingMode stepping_mode = SteppingMode::truncate;
		/// The quantization resolution of each parameter class.
		BitDepths bit_depths;
		/// Whether the envelopes simulate the reference chip's ADSR delay bug.
		/// This is a bug of the chip, not of GLIRPS, and it is off by default.
		/// The chip's 15-bit rate counter is never reset. When a voice's gate
		/// turns on or off with the counter already past the new phase's rate
		/// period, the counter runs on until it wraps, and the envelope holds its
		/// level for up to about 33 ms. A typical case is a new note after a slow
		/// release. The periods are derived from the envelope times. The grit
		/// scale does not affect this setting. False leaves the envelopes
		/// unchanged.
		bool enable_sid_adsr_delay_bug = false;
		/// Whether every decay runs at a fixed rate, as on the reference chip.
		/// The decay time is then the time from full level to silence, and a
		/// decay stops when it reaches the sustain level, so a decay to a high
		/// sustain level ends early. False, the default, makes the decay time
		/// the time from the peak to the sustain level, whatever that level is.
		/// The grit scale does not affect this setting.
		bool enable_sid_decay_rate = false;
		/// How a sustain level that a live control raises above a voice's level
		/// is treated, while it decays or sustains. `RaisedSustain::rise` by
		/// default. The grit scale does not affect this setting.
		RaisedSustain raised_sustain = RaisedSustain::rise;
		/// Whether a live change of the sustain level takes effect at once.
		/// True restores the behavior of GLIRPS 0.2: the level jumps to a
		/// lowered sustain, and under `RaisedSustain::rise` to a raised one.
		/// With `RaisedSustain::sid_fall`, it reproduces the former
		/// `enable_sid_sustain_no_rise`. False, the default, lets the level
		/// decay to a lowered sustain, and treats a raised one as
		/// `raised_sustain` says. The grit scale does not affect this setting.
		bool snap_sustain_changes = false;
		/// Whether the release time is measured from the sustain level. True
		/// restores the behavior of GLIRPS 0.2: the release rate depends on the
		/// sustain level, and a voice with a sustain level of 0 (or at most
		/// 0.001) is cut off at once when its gate closes. False, the default,
		/// makes the release time the time from full level to silence, and a
		/// gate off in any phase releases from the current level at that rate,
		/// as on the reference chip. The grit scale does not affect this
		/// setting.
		bool release_from_sustain_level = false;
		/// Whether ring modulation is limited as on the reference chip. The
		/// chip's ring modulation replaces the top bit of a triangle with the
		/// exclusive or of the top bits of the voice's and the source's
		/// oscillators. True does the same: a triangle carrier has its sign
		/// flipped while the source's oscillator is in the second half of its
		/// cycle, whatever the source's waveform, and a carrier of any other
		/// waveform is not modulated. False, the default, multiplies the
		/// carrier by the source's output. The grit scale does not affect this
		/// setting.
		bool enable_sid_ring_mod = false;
	};
}
