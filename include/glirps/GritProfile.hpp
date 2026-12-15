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
		/// Whether a raised sustain level behaves as on the reference chip.
		/// When a live control (`VoiceControl::sustain_level`) raises a
		/// voice's sustain above its current level while it decays or
		/// sustains, the chip's envelope never matches the new level: it keeps
		/// falling to silence at the decay rate and stays there until the next
		/// gate on. True does the same. False, the default, lets the level
		/// rise to the new sustain. The grit scale does not affect this
		/// setting.
		bool enable_sid_sustain_no_rise = false;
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
