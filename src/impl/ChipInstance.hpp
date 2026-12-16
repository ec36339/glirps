#pragma once

#include "Allocator.hpp"
#include "BlockRenderer.hpp"
#include "Decimator.hpp"
#include "Envelope.hpp"
#include "LfsrNoise.hpp"
#include "Oscillator.hpp"
#include "StateVariableFilter.hpp"
#include "glirps/Waveform.hpp"
#include "glirps/constants.hpp"

#include <array>
#include <cmath>
#include <cstdint>

namespace glirps::impl
{
	// Defined in the test target.
	struct ChipInstanceTestAccess;

	// Base of the exponent converting a decibel target to a linear factor:
	// linear = dbfs_to_linear_base^(dbfs / decibel_amplitude_scale), the
	// inverse of level_dbfs = decibel_amplitude_scale * log10(linear).
	inline constexpr float dbfs_to_linear_base = 10.0f;

	// Default shared filter parameters: full-bandwidth cutoff and the
	// Butterworth Q.
	inline constexpr float default_filter_cutoff_hz = 20000.0f;
	inline constexpr float default_filter_resonance_q = 0.707f;

	// How ring modulation combines a voice with its source. See
	// `GritProfile::enable_sid_ring_mod`.
	enum class RingModModel : std::uint8_t
	{
		// The voice's output times the source's output.
		multiply,
		// As on the reference chip.
		sid,
	};

	// One voice of a chip instance: oscillator, its pitched noise register,
	// and its envelope, plus the parameters that shape the render.
	struct ChipVoice
	{
		Oscillator oscillator;
		LfsrNoise noise;
		Envelope envelope;
		Waveform waveform = Waveform::triangle;
		float pulse_width = 0.5f;
		// `gain_current` is what the render path reads, stepped toward
		// `gain_target` by `gain_increment` each output sample.
		float gain_target = 1.0f;
		float gain_current = 1.0f;
		float gain_increment = 0.0f;
		bool active = false;
		bool bypass_filter = false;
		// The gate the last `gateVoice` or `setGate` gave, to find gate-on
		// edges.
		bool gate_on = false;
		std::uint32_t ring_mod_source = invalid_voice;
		std::uint32_t hard_sync_source = invalid_voice;
		// Whether the routing to those sources is on. Off keeps the source, so
		// that on can bring the routing back.
		bool ring_mod_enabled = true;
		bool hard_sync_enabled = true;

		static constexpr std::uint32_t invalid_voice = no_source_voice;
	};

	// A chip instance: up to `max_voices_per_instance` voices, one shared
	// filter that each voice goes through or around, and one shared output
	// gain. The voice count is fixed at construction.
	// Voices generate at `sample_rate_hz * oversampling_factor` and are
	// decimated back to the output rate.
	class ChipInstance
	{
	public:
		// Constructs a chip instance with `voice_count` voices, one shared
		// filter, and one shared output gain. Voices generate at
		// `sample_rate_hz * oversampling_factor` and are seeded from `seed`. The
		// decimator buffers allocate through `allocator`, so a failed
		// allocation throws `std::bad_alloc`.
		ChipInstance(std::uint32_t sample_rate_hz,
			std::uint32_t voice_count,
			std::uint64_t seed,
			std::uint32_t oversampling_factor = default_oversampling_factor,
			const AllocatorRef& allocator = AllocatorRef())
			: sample_rate_hz_(sample_rate_hz)
			, voice_count_(voice_count)
			, oversampling_factor_(oversampling_factor)
			, nominal_level_linear_(std::pow(dbfs_to_linear_base, nominal_source_level_db / decibel_amplitude_scale))
			, filter_(sample_rate_hz * oversampling_factor)
			, decimator_(sample_rate_hz, oversampling_factor, allocator)
		{
			for (std::uint32_t i = 0; i < max_voices_per_instance; ++i)
			{
				voices_.at(i).oscillator = Oscillator(sample_rate_hz, oversampling_factor);
				voices_.at(i).noise = LfsrNoise(seed);
				voices_.at(i).envelope = Envelope(sample_rate_hz * oversampling_factor);
				voices_.at(i).envelope.setRates(0, 0, 0, 1.0f);
				voices_.at(i).envelope.setGate(true);
			}
		}

		// Recomputes every rate-dependent constant for `sample_rate_hz` and
		// `oversampling_factor`. This also resets render state (oscillator
		// phase, envelope level, gate), so it is not safe to call on a slot
		// whose render state must survive the call. A failed allocation throws
		// `std::bad_alloc`, and leaves the instance to be reconfigured again
		// before it is used.
		void reconfigure(std::uint32_t sample_rate_hz, std::uint32_t oversampling_factor)
		{
			sample_rate_hz_ = sample_rate_hz;
			oversampling_factor_ = oversampling_factor;
			const std::uint32_t generation_rate_hz = sample_rate_hz * oversampling_factor;
			filter_ = StateVariableFilter(generation_rate_hz);
			decimator_.reconfigure(sample_rate_hz, oversampling_factor);
			for (ChipVoice& voice : voices_)
			{
				voice.oscillator = Oscillator(sample_rate_hz, oversampling_factor);
				voice.envelope = Envelope(generation_rate_hz);
			}
		}

		// NOLINTBEGIN(bugprone-exception-escape): a voice index out of range is a
		// bug of the caller, and `at()` ends the program for it (rule 5 of
		// CODING_RULES.md). `isComplete` counts below `voice_count_`, which is at
		// most the size of `voices_`.

		// Configures one voice's base parameters and seeds its noise register.
		// Snaps gain directly with no ramp: this is direct configuration,
		// not a block-driven transition.
		void setVoice(std::uint32_t voice_index,
			Waveform waveform,
			float frequency_hz,
			float pulse_width,
			float gain,
			std::uint64_t seed) noexcept
		{
			ChipVoice& voice = voices_.at(voice_index);
			voice.waveform = waveform;
			voice.oscillator.setFrequency(frequency_hz);
			voice.oscillator.setPulseWidth(pulse_width);
			voice.pulse_width = pulse_width;
			voice.gain_current = voice.gain_target = gain;
			voice.gain_increment = 0.0f;
			voice.noise = LfsrNoise(seed);
			voice.active = true;
		}

		// Reseeds one voice's noise register from `seed`, leaving every
		// other voice field untouched.
		void seedVoiceNoise(std::uint32_t voice_index, std::uint64_t seed) noexcept
		{
			voices_.at(voice_index).noise = LfsrNoise(seed);
		}

		// Selects one voice's envelope rate indices and sustain level.
		void setVoiceEnvelope(std::uint32_t voice_index,
			std::uint32_t attack_index,
			std::uint32_t decay_index,
			std::uint32_t release_index,
			float sustain_level) noexcept
		{
			voices_.at(voice_index).envelope.setRates(attack_index, decay_index, release_index, sustain_level);
		}

		// Selects one voice's envelope from durations in seconds and a sustain
		// level. Converted to per-sample rates once here.
		void setVoiceEnvelopeSeconds(std::uint32_t voice_index,
			float attack_seconds,
			float decay_seconds,
			float release_seconds,
			float sustain_level) noexcept
		{
			voices_.at(voice_index)
				.envelope.setRatesInSeconds(attack_seconds, decay_seconds, release_seconds, sustain_level);
		}

		// Selects one voice's envelope behavior. Takes effect from the next
		// envelope rate change.
		void setVoiceEnvelopeBehavior(std::uint32_t voice_index, const EnvelopeBehavior& behavior) noexcept
		{
			voices_.at(voice_index).envelope.setBehavior(behavior);
		}

		// Sets one voice's oscillator frequency (used for sweeps).
		void setVoiceFrequency(std::uint32_t voice_index, float frequency_hz) noexcept
		{
			voices_.at(voice_index).oscillator.setFrequency(frequency_hz);
		}

		// Applies one voice's parameters from a parameter block, without
		// reseeding its noise register. The seed is fixed at `start`, so the
		// instance stays deterministic.
		void setVoiceParameters(std::uint32_t voice_index,
			Waveform waveform,
			float frequency_hz,
			float pulse_width,
			float gain) noexcept
		{
			ChipVoice& voice = voices_.at(voice_index);
			voice.waveform = waveform;
			voice.oscillator.setFrequency(frequency_hz);
			voice.oscillator.setPulseWidth(pulse_width);
			voice.pulse_width = pulse_width;
			voice.gain_target = gain;
			voice.gain_increment = (voice.gain_target - voice.gain_current) / static_cast<float>(sub_block_frame_count);
			voice.active = true;
		}

		// Snaps one voice's parameters directly to the given values with no
		// ramp on gain. Waveform, frequency, and pulse width are never
		// ramped, so this differs from `setVoiceParameters` only in the gain
		// path.
		void resetVoiceParameters(std::uint32_t voice_index,
			Waveform waveform,
			float frequency_hz,
			float pulse_width,
			float gain) noexcept
		{
			ChipVoice& voice = voices_.at(voice_index);
			voice.waveform = waveform;
			voice.oscillator.setFrequency(frequency_hz);
			voice.oscillator.setPulseWidth(pulse_width);
			voice.pulse_width = pulse_width;
			voice.gain_current = voice.gain_target = gain;
			voice.gain_increment = 0.0f;
			voice.active = true;
		}

		// Returns true once every active voice's envelope has finished.
		[[nodiscard]] bool isComplete() const noexcept
		{
			for (std::uint32_t i = 0; i < voice_count_; ++i)
			{
				if (voices_.at(i).active && !voices_.at(i).envelope.isComplete())
					return false;
			}
			return true;
		}

		// Gates one voice's envelope on or off.
		void setGate(std::uint32_t voice_index, bool gate_on) noexcept
		{
			ChipVoice& voice = voices_.at(voice_index);
			voice.envelope.setGate(gate_on);
			voice.gate_on = gate_on;
		}

		// Gates one voice's envelope on or off, as `setGate`, and on a gate-on
		// edge, with `restart_phase`, first sets its oscillator's phase to
		// `start_phase`, so the note starts at it.
		void gateVoice(std::uint32_t voice_index, bool gate_on, bool restart_phase, float start_phase) noexcept
		{
			ChipVoice& voice = voices_.at(voice_index);
			if (gate_on && !voice.gate_on && restart_phase)
				voice.oscillator.setPhase(start_phase);
			setGate(voice_index, gate_on);
		}

		// Sets one voice's oscillator phase, as a fraction of a cycle.
		void setVoicePhase(std::uint32_t voice_index, float cycles) noexcept
		{
			voices_.at(voice_index).oscillator.setPhase(cycles);
		}

		// Enables ring modulation on `voice_index`: its output for its selected
		// waveform is multiplied by the `source_index` voice's output for that
		// voice's own selected waveform. An out-of-range `source_index` turns
		// ring modulation off.
		void setRingModSource(std::uint32_t voice_index, std::uint32_t source_index) noexcept
		{
			voices_.at(voice_index).ring_mod_source = validSourceOrNone(source_index);
		}

		// Enables hard sync on `voice_index`: its oscillator phase is reset by
		// the `source_index` voice's oscillator overflow. An out-of-range
		// `source_index` turns hard sync off.
		void setHardSyncSource(std::uint32_t voice_index, std::uint32_t source_index) noexcept
		{
			voices_.at(voice_index).hard_sync_source = validSourceOrNone(source_index);
		}

		// Turns one voice's ring modulation and hard sync on or off, leaving the
		// sources as they are. A voice without a source is unaffected.
		void setVoiceRouting(std::uint32_t voice_index, bool ring_mod_on, bool hard_sync_on) noexcept
		{
			ChipVoice& voice = voices_.at(voice_index);
			voice.ring_mod_enabled = ring_mod_on;
			voice.hard_sync_enabled = hard_sync_on;
		}

		// Turns the reference chip's ring modulation on or off for every voice.
		// See `GritProfile::enable_sid_ring_mod`. `resetState` turns it off.
		void setSidRingMod(bool enabled) noexcept { sid_ring_mod_ = enabled; }

		// Returns whether the reference chip's ring modulation is on.
		[[nodiscard]] bool isSidRingModOn() const noexcept { return sid_ring_mod_; }

		// Routes one voice through the shared filter or around it.
		void setVoiceFilterBypass(std::uint32_t voice_index, bool bypass_filter) noexcept
		{
			voices_.at(voice_index).bypass_filter = bypass_filter;
		}

		// NOLINTEND(bugprone-exception-escape)

		// Configures the shared filter. Snaps cutoff and resonance directly
		// with no ramp: this is direct configuration, for a caller that steps
		// every sample itself and does not want the block-driven ramp. `advance`
		// passes the current values to the filter every sample, so no
		// recompute is needed here.
		void setFilter(float cutoff_hz, float resonance_q, FilterModeSet modes, float saturation) noexcept
		{
			cutoff_current_ = cutoff_target_ = cutoff_hz;
			resonance_current_ = resonance_target_ = resonance_q;
			cutoff_increment_ = 0.0f;
			resonance_increment_ = 0.0f;
			modes_ = modes;
			saturation_ = saturation;
		}

		// Updates only the shared filter cutoff (used for sweeps), with no
		// ramp.
		void setFilterCutoff(float cutoff_hz) noexcept
		{
			cutoff_current_ = cutoff_target_ = cutoff_hz;
			cutoff_increment_ = 0.0f;
		}

		// Sets the shared output gain, with no ramp.
		void setOutputGain(float gain) noexcept
		{
			output_gain_current_ = output_gain_target_ = gain;
			output_gain_increment_ = 0.0f;
		}

		// Sets the shared filter's cutoff, resonance, and modes from a
		// parameter block: cutoff and resonance ramp to their targets over one
		// sub-block.
		// Saturation is not a per-tick field of `ParameterBlock` and is
		// untouched here; `setFilterSaturation` is the instance-lifetime entry
		// point for it.
		void applyFilterBlock(float cutoff_hz, float resonance_q, FilterModeSet modes) noexcept
		{
			modes_ = modes;
			cutoff_target_ = cutoff_hz;
			cutoff_increment_ = (cutoff_target_ - cutoff_current_) / static_cast<float>(sub_block_frame_count);
			resonance_target_ = resonance_q;
			resonance_increment_ = (resonance_target_ - resonance_current_) / static_cast<float>(sub_block_frame_count);
		}

		// Snaps the shared filter's cutoff, resonance, and modes directly with
		// no ramp.
		void resetFilterBlock(float cutoff_hz, float resonance_q, FilterModeSet modes) noexcept
		{
			modes_ = modes;
			cutoff_current_ = cutoff_target_ = cutoff_hz;
			resonance_current_ = resonance_target_ = resonance_q;
			cutoff_increment_ = 0.0f;
			resonance_increment_ = 0.0f;
		}

		// Sets the shared filter's saturation. Fixed for the instance's whole
		// life: `ParameterBlock` carries no per-tick saturation field, so this
		// is set once from the program at `start` rather than per block.
		void setFilterSaturation(float saturation) noexcept { saturation_ = saturation; }

		// Sets the shared output gain from a parameter block, ramping to
		// `gain` over one sub-block.
		void applyOutputGain(float gain) noexcept
		{
			output_gain_target_ = gain;
			output_gain_increment_
				= (output_gain_target_ - output_gain_current_) / static_cast<float>(sub_block_frame_count);
		}

		// Snaps the shared output gain directly to `gain` with no ramp.
		void resetOutputGain(float gain) noexcept
		{
			output_gain_current_ = output_gain_target_ = gain;
			output_gain_increment_ = 0.0f;
		}

		// Returns the voice count fixed at construction.
		[[nodiscard]] std::uint32_t getVoiceCount() const noexcept { return voice_count_; }

		// The decimator's group delay in output frames, so renders at different
		// oversampling factors can be aligned.
		[[nodiscard]] std::uint32_t getDecimatorGroupDelayInFrames() const noexcept
		{
			return decimator_.getGroupDelayInFrames();
		}

		// Advances one output sample with the ring modulation that
		// `setSidRingMod` selects. A caller that renders many samples selects it
		// once with `advanceWith` instead.
		float advance() noexcept
		{
			return sid_ring_mod_ ? advanceWith<RingModModel::sid>() : advanceWith<RingModModel::multiply>();
		}

		// Advances one output sample: steps the cutoff, resonance, output gain,
		// and per-voice gain ramps once, then runs `oversampling_factor`
		// internal steps through the voices and filter, then takes the
		// decimated sample. Cutoff and resonance step once per output sample
		// rather than per oversampled sub-step, so a ramp completes over
		// `sub_block_frame_count` output samples regardless of the
		// oversampling factor. `Model` is the ring modulation, which the
		// caller passes as `setSidRingMod` selects, so the choice is made once
		// per rendered block rather than per sample.
		template<RingModModel Model>
		// NOLINTNEXTLINE(bugprone-exception-escape): every index is below `voice_count_`.
		float advanceWith() noexcept
		{
			stepRamp(cutoff_current_, cutoff_target_, cutoff_increment_);
			stepRamp(resonance_current_, resonance_target_, resonance_increment_);
			stepRamp(output_gain_current_, output_gain_target_, output_gain_increment_);
			for (std::uint32_t i = 0; i < voice_count_; ++i)
			{
				ChipVoice& voice = voices_.at(i);
				stepRamp(voice.gain_current, voice.gain_target, voice.gain_increment);
			}
			filter_.setParameters(cutoff_current_, resonance_current_, modes_, saturation_);
			// With no response selected the filter passes its input through, so
			// every voice then goes into one sum: two sums would round
			// differently.
			const bool bypass_possible = hasFilterResponse(modes_);

			float output = 0.0f;
			for (std::uint32_t sub = 0; sub < oversampling_factor_; ++sub)
			{
				// Advance every active oscillator first, so hard sync reads the
				// source's overflow before any synced voice resets.
				for (std::uint32_t i = 0; i < voice_count_; ++i)
				{
					ChipVoice& voice = voices_.at(i);
					if (!voice.active)
						continue;
					for (std::uint32_t edges = voice.oscillator.advance(); edges > 0; --edges)
						voice.noise.shift();
				}
				for (std::uint32_t i = 0; i < voice_count_; ++i)
				{
					ChipVoice& voice = voices_.at(i);
					if (!voice.active || !voice.hard_sync_enabled || voice.hard_sync_source == ChipVoice::invalid_voice)
						continue;
					if (voices_.at(voice.hard_sync_source).oscillator.didOverflow())
						voice.oscillator.resetPhase();
				}

				float filter_input = 0.0f;
				float bypass_sum = 0.0f;
				for (std::uint32_t i = 0; i < voice_count_; ++i)
				{
					ChipVoice& voice = voices_.at(i);
					if (!voice.active)
						continue;
					float sample = oscillatorOutput(voice);
					if (voice.ring_mod_enabled && voice.ring_mod_source != ChipVoice::invalid_voice)
					{
						const ChipVoice& source = voices_.at(voice.ring_mod_source);
						if constexpr (Model == RingModModel::sid)
							sample = sidRingModulated(voice, sample, source);
						else
							sample *= oscillatorOutput(source);
					}
					const float envelope_level = voice.envelope.advance();
					float& sum = bypass_possible && voice.bypass_filter ? bypass_sum : filter_input;
					sum += sample * envelope_level * voice.gain_current;
				}

				const float mixed = filter_.process(filter_input) + bypass_sum;
				const auto decimated = decimator_.process(mixed);
				if (decimated.has_value())
					output = *decimated;
			}
			return output * nominal_level_linear_ * output_gain_current_;
		}

		// Resets for slot reuse.
		void resetState() noexcept
		{
			filter_.reset();
			decimator_.reset();
			// A square wave, as on a new instance.
			constexpr float reset_pulse_width = 0.5f;
			for (ChipVoice& voice : voices_)
			{
				voice.oscillator.reset();
				voice.envelope.reset();
				voice.waveform = Waveform::triangle;
				voice.pulse_width = reset_pulse_width;
				voice.gain_target = 1.0f;
				voice.gain_current = 1.0f;
				voice.gain_increment = 0.0f;
				voice.active = false;
				voice.bypass_filter = false;
				voice.gate_on = false;
				voice.ring_mod_source = ChipVoice::invalid_voice;
				voice.hard_sync_source = ChipVoice::invalid_voice;
				voice.ring_mod_enabled = true;
				voice.hard_sync_enabled = true;
			}
			sid_ring_mod_ = false;
			cutoff_target_ = default_filter_cutoff_hz;
			cutoff_current_ = default_filter_cutoff_hz;
			cutoff_increment_ = 0.0f;
			resonance_target_ = default_filter_resonance_q;
			resonance_current_ = default_filter_resonance_q;
			resonance_increment_ = 0.0f;
			output_gain_target_ = 1.0f;
			output_gain_current_ = 1.0f;
			output_gain_increment_ = 0.0f;
		}

	private:
		friend struct ChipInstanceTestAccess;

		// Steps `current` toward `target` by `increment` and clamps it at the
		// target, so a ramp completes rather than overshooting and climbing
		// past the value the block asked for. A direct `BlockRenderer` caller
		// rendering more than one sub-block after a single `applyBlock` is
		// what would otherwise overshoot.
		static void stepRamp(float& current, float target, float increment) noexcept
		{
			current += increment;
			if (increment > 0.0f)
				current = std::min(current, target);
			else if (increment < 0.0f)
				current = std::max(current, target);
		}

		// `source_index` if it names a voice, otherwise `invalid_voice`.
		// `advance` uses a stored source as an index without checking it.
		static std::uint32_t validSourceOrNone(std::uint32_t source_index) noexcept
		{
			return source_index < max_voices_per_instance ? source_index : ChipVoice::invalid_voice;
		}

		// The reference chip's ring modulation of `sample`, the output of
		// `carrier`: a triangle's sign flips while `source`'s oscillator is in
		// the second half of its cycle, which is the exclusive or of the two top
		// bits on the chip. The output of any other waveform is returned as it
		// is.
		static float sidRingModulated(const ChipVoice& carrier, float sample, const ChipVoice& source) noexcept
		{
			if (carrier.waveform == Waveform::triangle && source.oscillator.isInSecondHalf())
				return -sample;
			return sample;
		}

		// The voice's oscillator output for its configured waveform, or the
		// noise sample when the waveform is noise.
		static float oscillatorOutput(const ChipVoice& voice) noexcept
		{
			switch (voice.waveform)
			{
			case Waveform::triangle:
				return voice.oscillator.triangle();
			case Waveform::sawtooth:
				return voice.oscillator.sawtooth();
			case Waveform::pulse:
				return voice.oscillator.pulse();
			case Waveform::noise:
				return voice.noise.sample();
			}
			return 0.0f;
		}

		std::uint32_t sample_rate_hz_;
		std::uint32_t voice_count_;
		std::uint32_t oversampling_factor_;
		// Linear factor realizing `nominal_source_level_db` at the chip output:
		// a full-amplitude render at unity gains peaks at that level, the
		// reference every authored gain value is relative to. Computed from the
		// constant at construction.
		float nominal_level_linear_;
		StateVariableFilter filter_;
		Decimator decimator_;
		// `advance` steps `*_current` toward `*_target` by `*_increment` once
		// per output sample.
		float cutoff_target_ = default_filter_cutoff_hz;
		float cutoff_current_ = default_filter_cutoff_hz;
		float cutoff_increment_ = 0.0f;
		float resonance_target_ = default_filter_resonance_q;
		float resonance_current_ = default_filter_resonance_q;
		float resonance_increment_ = 0.0f;
		// Default: no response selected, so the filter passes the input
		// through unfiltered until a caller configures one.
		FilterModeSet modes_{.lowpass = false, .bandpass = false, .highpass = false, .notch = false};
		float saturation_ = 0.0f;
		float output_gain_target_ = 1.0f;
		float output_gain_current_ = 1.0f;
		float output_gain_increment_ = 0.0f;
		std::array<ChipVoice, max_voices_per_instance> voices_;
		bool sid_ring_mod_ = false;
	};
}
