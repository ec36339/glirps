#pragma once

/// @file
/// Per-effective-tick parameter blocks and their value ranges.

#include "Array.hpp"
#include "ChipInstanceHandle.hpp"
#include "FilterMode.hpp"
#include "Waveform.hpp"
#include "constants.hpp"

#include <cstdint>

namespace glirps
{
	// Legal ranges of `ParameterBlock` fields.

	/// Lowest legal oscillator frequency.
	inline constexpr float frequency_hz_floor = 0.0f;
	/// Lowest legal gain.
	inline constexpr float gain_floor = 0.0f;
	/// Upper end of the authored gain range (unity gain).
	inline constexpr float gain_authored_ceiling = 1.0f;
	/// Highest gain a runtime clamp lets through.
	inline constexpr float gain_ceiling = 1000.0f;
	/// Lowest legal pulse width.
	inline constexpr float pulse_width_floor = 0.0f;
	/// Highest legal pulse width.
	inline constexpr float pulse_width_ceiling = 1.0f;
	/// Lowest legal filter resonance Q.
	inline constexpr float resonance_q_floor = 0.5f;
	/// Highest legal filter resonance Q.
	inline constexpr float resonance_q_ceiling = 20.0f;
	/// Shortest legal envelope attack time, in seconds.
	inline constexpr float attack_seconds_floor = 0.002f;
	/// Longest legal envelope attack time, in seconds.
	inline constexpr float attack_seconds_ceiling = 8.0f;
	/// Shortest legal envelope decay or release time, in seconds.
	inline constexpr float fall_seconds_floor = 0.006f;
	/// Longest legal envelope decay or release time, in seconds.
	inline constexpr float fall_seconds_ceiling = 24.0f;
	/// Lowest legal envelope sustain level.
	inline constexpr float sustain_level_floor = 0.0f;
	/// Highest legal envelope sustain level.
	inline constexpr float sustain_level_ceiling = 1.0f;

	/// One voice's evaluated parameters for one effective tick.
	struct VoiceParameters
	{
		/// Waveform this voice renders for this tick.
		Waveform waveform = Waveform::pulse;
		/// Oscillator frequency, from `frequency_hz_floor` up to Nyquist.
		float frequency_hz = 0.0f;
		/// Duty cycle of a pulse waveform, in `[pulse_width_floor, pulse_width_ceiling]`. Read only under
		/// `Waveform::pulse`, but always carries a value in range.
		// NOLINTNEXTLINE(cppcoreguidelines-avoid-magic-numbers): a default value, named by its member.
		float pulse_width = 0.5f;
		/// Voice gain, in `[0, gain_ceiling]`; authored values do not exceed
		/// `gain_authored_ceiling`.
		float gain = 1.0f;
		/// Whether this voice's envelope is gated on for this tick.
		bool gate_on = false;
		/// Whether this voice bypasses the shared filter on this tick.
		bool bypass_filter = false;
		/// Whether the voice is ring-modulated on this tick, against the source
		/// voice the block renderer has for it. False turns the modulation off
		/// without losing the source, true turns it on again. A voice without a
		/// source is not modulated either way. A block the consumer builds starts
		/// out true, so that a voice with a source is modulated, as before.
		bool ring_mod_on = true;
		/// Whether the voice is hard-synced on this tick, against the source
		/// voice the block renderer has for it. As for `ring_mod_on`.
		bool hard_sync_on = true;
		/// Whether this block replaces the voice's envelope times and sustain
		/// level. False leaves the envelope as it is, and the four fields
		/// below are then ignored. @ref synthEvaluateTick sets it on every
		/// block of the base tick after a live envelope control changes, so a
		/// consumer that applies only some of those blocks still applies the
		/// change, and an envelope costs nothing on the blocks of other base
		/// ticks. Setting the envelope a voice already has changes nothing. A
		/// block the consumer builds starts out false.
		bool has_envelope = false;
		/// Envelope attack time in seconds, within `[attack_seconds_floor,
		/// attack_seconds_ceiling]`. Read only under `has_envelope`.
		float attack_seconds = attack_seconds_floor;
		/// Envelope decay time in seconds, within `[fall_seconds_floor,
		/// fall_seconds_ceiling]`. Read only under `has_envelope`.
		float decay_seconds = fall_seconds_floor;
		/// Envelope sustain level, within `[sustain_level_floor,
		/// sustain_level_ceiling]`. Read only under `has_envelope`.
		float sustain_level = sustain_level_ceiling;
		/// Envelope release time in seconds, within `[fall_seconds_floor,
		/// fall_seconds_ceiling]`. Read only under `has_envelope`.
		float release_seconds = fall_seconds_floor;
		/// Whether the voice's oscillator restarts at `start_phase` when this
		/// block opens the voice's gate after it was closed. A block the
		/// consumer builds starts out false, which leaves the phase running.
		bool restart_phase_on_gate = false;
		/// The phase, as a fraction of a cycle in `[0, 1]`, that a restart sets.
		/// Read only under `restart_phase_on_gate`.
		float start_phase = 0.0f;
	};

	/// The evaluated and quantized parameters of one chip instance at one
	/// effective tick. Produced by @ref synthEvaluateTick, consumed by @ref synthApplyBlock,
	/// @ref blockRendererApplyBlock, and @ref blockRendererApplyBaseBlock. Trivially copyable, so a consumer may
	/// carry it across a thread boundary by value with no allocation.
	struct ParameterBlock
	{
		/// The chip instance this block targets.
		ChipInstanceHandle target;
		/// Shared filter responses for this tick, summed. All four false passes
		/// the input through unfiltered. A voice whose
		/// `VoiceParameters::bypass_filter` is true bypasses the filter whatever
		/// is selected here.
		FilterModeSet filter_modes;
		/// Shared filter cutoff in hertz. @ref synthEvaluateTick clamps it to 1 Hz up to
		/// just under half the sample rate.
		// NOLINTNEXTLINE(cppcoreguidelines-avoid-magic-numbers): a default value, named by its member.
		float cutoff_hz = 20000.0f;
		/// Shared filter resonance, in `[resonance_q_floor, resonance_q_ceiling]`.
		float resonance_q = default_resonance_q;
		/// Chip-wide output gain, in `[0, gain_ceiling]`; authored values do not
		/// exceed `gain_authored_ceiling`.
		float output_gain = 1.0f;
		/// Entries in `[0, voice_count)` of `voices` are meaningful.
		std::uint32_t voice_count = 0;
		/// Per-voice parameters for this tick.
		shims::Array<VoiceParameters, max_voices_per_instance> voices;
	};

	/// The time span of one block, as indices of sub-blocks
	/// (`sub_block_frame_count` frames each) counted from the instance's first
	/// block. Reported by @ref synthEvaluateTick.
	///
	/// When an effective tick is shorter than a sub-block, two blocks can share
	/// a sub-block: they have the same `start`. A consumer that renders in
	/// sub-blocks may then apply only the last block due in each one, whose
	/// values win there, or every block due, in order. Either way no live
	/// envelope change is lost, since every block of the base tick that carries
	/// one carries it. Applying only the last block still skips what lasts no
	/// longer than the skipped block, such as a table value or a gate pulse one
	/// effective tick long.
	struct TickSubBlockSpan
	{
		/// Sub-block containing this tick's own start.
		std::uint64_t start = 0;
		/// Sub-block containing the next tick's start, which is this tick's natural
		/// end.
		std::uint64_t next_start = 0;
	};
}
