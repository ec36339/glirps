#pragma once

#include "glirps/ControlParams.hpp"
#include "glirps/EnvelopeSpec.hpp"
#include "glirps/ParameterBlock.hpp"
#include "glirps/Waveform.hpp"
#include "impl/ValueChecks.hpp"

#include <cstdint>

namespace glirps::impl
{
	// What an envelope override needs to apply a flagged value or a reset.
	struct EnvelopeOverrideChange
	{
		std::uint32_t flag;
		float floor;
		float ceiling;
		float control;
		std::uint32_t flags;
		std::uint32_t resets;
	};

	// An override of one authored envelope value, which replaces it while
	// `active` is true. The value is clamped on storing.
	struct EnvelopeOverride
	{
		float value = 0.0f;
		bool active = false;

		// Applies or resets the value as `change` says, ignoring a
		// non-finite one. Returns whether the override changed.
		bool update(const EnvelopeOverrideChange& change) noexcept;

		// The value, given the authored one, clamped to the legal range
		// like an authored value.
		[[nodiscard]] float valueOr(float authored, float floor, float ceiling) const noexcept
		{
			return active ? value : clampToRange(authored, floor, ceiling);
		}
	};

	// One voice's external control, set through `start` or
	// `Synth::updateControlParams` from a `VoiceControl`. Each value
	// applies on top of the voice's evaluated value and is never written
	// into its `VoiceTableState`, so its tables and accumulators run on
	// unchanged, and a reset returns their current values.
	struct ExternalVoiceControl
	{
		// Added to the voice's assembled pitch, through the voice's glide.
		float pitch_cents = 0.0f;
		// Replaces the program's `VoiceProgram::pitch_glide_seconds` while
		// `pitch_glide_active` is true.
		float pitch_glide_seconds = 0.0f;
		bool pitch_glide_active = false;
		// Added to the voice's evaluated pulse width before the clamp.
		float pulse_width_offset = 0.0f;
		// Multiplies the voice's evaluated gain.
		float gain_multiplier = 1.0f;
		// Replaces the voice's evaluated waveform while
		// `waveform_active` is true.
		Waveform waveform = Waveform::pulse;
		bool waveform_active = false;
		// Replaces the program's `bypass_filter` for the voice while
		// `bypass_filter_active` is true.
		bool bypass_filter = false;
		bool bypass_filter_active = false;
		// ANDed with the voice's other gates. True is the authored state:
		// the instance gate and the `gate` table decide alone.
		bool gate = true;
		// Whether the voice's ring modulation and hard sync, which the
		// program's sources set, are on. True is the authored state.
		bool ring_mod = true;
		bool hard_sync = true;
		// Replaces the program's `restart_phase_on_gate` for the voice
		// while `restart_phase_on_gate_active` is true.
		bool restart_phase_on_gate = false;
		bool restart_phase_on_gate_active = false;
		// The oscillator phase at the start and at every restart. Set by
		// `start` only.
		float start_phase = 0.0f;
		// Replace the voice's authored envelope times and sustain level.
		EnvelopeOverride attack{.value = attack_seconds_floor};
		EnvelopeOverride decay{.value = fall_seconds_floor};
		EnvelopeOverride sustain{.value = sustain_level_ceiling};
		EnvelopeOverride release{.value = fall_seconds_floor};
		// Whether an envelope field was applied or reset since the last
		// `evaluateTick` that emitted a block, which has the renderer take
		// the voice's envelope again.
		bool envelope_dirty = false;

		// Applies `control`'s flagged fields, ignoring a non-finite value.
		// With `honour_resets`, a field named in `reset_flags` is restored
		// instead, even if also flagged.
		void apply(const VoiceControl& control, bool honour_resets) noexcept;

		// The voice's envelope, given its authored one: each field is the
		// override if there is one, and either way clamped to the legal
		// range like an authored value.
		[[nodiscard]] EnvelopeSpec envelopeOr(const EnvelopeSpec& authored) const noexcept;

		// The voice's waveform, given its evaluated one.
		[[nodiscard]] Waveform waveformOr(Waveform evaluated) const noexcept
		{
			return waveform_active ? waveform : evaluated;
		}

		// The voice's filter routing, given its authored one.
		[[nodiscard]] bool bypassFilterOr(bool authored) const noexcept
		{
			return bypass_filter_active ? bypass_filter : authored;
		}

		// Writes the voice's phase restart, given its authored one, into
		// `voice_block`.
		void writePhaseRestart(VoiceParameters& voice_block, bool authored) const noexcept
		{
			voice_block.restart_phase_on_gate = restart_phase_on_gate_active ? restart_phase_on_gate : authored;
			voice_block.start_phase = start_phase;
		}
	};
}
