#pragma once

#include "glirps/constants.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>

namespace glirps::impl
{
	// One oscillator cycle in phase units, matching the 6581's phase
	// accumulator width.
	inline constexpr std::uint32_t oscillator_phase_span = 1u << 24;

	// The accumulator bit whose rising edge clocks the noise register, as on
	// the 6581.
	inline constexpr std::uint32_t noise_clock_bit_mask = 1u << 19;
	inline constexpr std::uint32_t noise_clock_period = noise_clock_bit_mask << 1;

	// A frequency is limited to half the sample rate, but never to less than
	// this, which lies above the reference chip's highest oscillator
	// frequency.
	inline constexpr float min_frequency_limit_hz = 8000.0f;
	inline constexpr float nyquist_per_sample_rate = 0.5f;

	// Initial pulse width (square wave).
	inline constexpr float default_pulse_width = 0.5f;

	// Waveform formulas over the normalized phase t in [0, 1).
	inline constexpr float triangle_slope = 4.0f;
	inline constexpr float triangle_center = 0.5f;
	inline constexpr float sawtooth_slope = 2.0f;

	// Phase-accumulator oscillator producing triangle, sawtooth, and
	// variable-width pulse. Advancing the phase is separate from reading the
	// waveform, so the caller drives the phase at the generation rate and reads
	// the selected waveform. `advance`'s return value reports the noise clock
	// edges, keeping the oscillator and the noise register decoupled types
	// that a voice combines.
	class Oscillator
	{
	public:
		Oscillator() noexcept = default;

		// Generates at `sample_rate_hz * oversampling_factor`, so the caller
		// advances `oversampling_factor` times per output sample and the
		// decimator brings the result back to the output rate.
		explicit Oscillator(std::uint32_t sample_rate_hz,
			std::uint32_t oversampling_factor = default_oversampling_factor) noexcept
			: generation_rate_hz_(sample_rate_hz * oversampling_factor)
			, frequency_limit_hz_(std::min(
				  std::max(static_cast<float>(sample_rate_hz) * nyquist_per_sample_rate, min_frequency_limit_hz),
				  static_cast<float>(generation_rate_hz_)))
		{
		}

		// Sets the oscillator frequency. A frequency of zero holds the phase,
		// so `advance` never reports a clock edge and the noise register is not
		// clocked. A frequency above the higher of half the sample rate and
		// `min_frequency_limit_hz` is limited to it, and to the generation
		// rate if that is lower, so the phase moves at most one cycle per step.
		// NaN counts as zero.
		void setFrequency(float frequency_hz) noexcept
		{
			if (std::isnan(frequency_hz) || frequency_hz <= 0.0f)
			{
				phase_increment_ = 0;
				return;
			}
			phase_increment_ = static_cast<std::uint32_t>(std::lround(std::min(frequency_hz, frequency_limit_hz_)
				/ static_cast<float>(generation_rate_hz_) * static_cast<float>(oscillator_phase_span)));
		}

		// Sets the pulse width (duty cycle) used by the pulse waveform.
		void setPulseWidth(float duty) noexcept { pulse_width_ = duty; }

		// Advances the phase by one sample and returns how often accumulator
		// bit 19 rose from 0 to 1 on the way, including between the phases
		// before and after the step. Each rise is one clock edge of the noise
		// register. With a held phase this returns 0.
		[[nodiscard]] std::uint32_t advance() noexcept
		{
			const std::uint32_t previous = phase_;
			const std::uint32_t next = phase_ + phase_increment_;
			overflowed_ = next >= oscillator_phase_span;
			phase_ = next & (oscillator_phase_span - 1);
			// Bit 19 rises half a period of the bit past each multiple of that
			// period, so offsetting by half a period turns the rises into
			// multiples. `next` has not wrapped.
			return (next + noise_clock_bit_mask) / noise_clock_period
				- (previous + noise_clock_bit_mask) / noise_clock_period;
		}

		// Returns whether the most recent `advance` wrapped the accumulator,
		// which is the overflow another voice's hard sync is driven by.
		[[nodiscard]] bool didOverflow() const noexcept { return overflowed_; }

		// Returns whether the phase is in the second half of the cycle: the top
		// bit of the accumulator, which the reference chip's ring modulation
		// reads from its source.
		[[nodiscard]] bool isInSecondHalf() const noexcept { return phase_ >= oscillator_phase_span / 2; }

		// Resets the phase to zero, which is what hard sync does to a voice
		// whose sync source overflowed.
		void resetPhase() noexcept { phase_ = 0; }

		// Sets the phase to `cycles`, a fraction of a cycle clamped to
		// `[0, 1]`, where 1 wraps to 0. NaN counts as zero.
		void setPhase(float cycles) noexcept
		{
			const float clamped = std::isnan(cycles) ? 0.0f : std::clamp(cycles, 0.0f, 1.0f);
			phase_ = static_cast<std::uint32_t>(std::lround(clamped * static_cast<float>(oscillator_phase_span)))
				& (oscillator_phase_span - 1);
		}

		// Resets for slot reuse.
		void reset() noexcept
		{
			phase_ = 0;
			phase_increment_ = 0;
			overflowed_ = false;
			pulse_width_ = default_pulse_width;
		}

		// Bipolar triangle, -1.0 at phase 0 rising to +1.0 at mid-cycle.
		[[nodiscard]] float triangle() const noexcept
		{
			const float t = static_cast<float>(phase_) / static_cast<float>(oscillator_phase_span);
			return 1.0f - triangle_slope * std::fabs(t - triangle_center);
		}

		// Bipolar rising sawtooth, -1.0 at phase 0 approaching +1.0 at wrap.
		[[nodiscard]] float sawtooth() const noexcept
		{
			const float t = static_cast<float>(phase_) / static_cast<float>(oscillator_phase_span);
			return sawtooth_slope * t - 1.0f;
		}

		// Bipolar variable-width pulse, +1.0 for the high fraction of the cycle.
		[[nodiscard]] float pulse() const noexcept
		{
			const float t = static_cast<float>(phase_) / static_cast<float>(oscillator_phase_span);
			return t < pulse_width_ ? 1.0f : -1.0f;
		}

	private:
		std::uint32_t generation_rate_hz_ = 0;
		float frequency_limit_hz_ = 0.0f;
		std::uint32_t phase_ = 0;
		std::uint32_t phase_increment_ = 0;
		bool overflowed_ = false;
		float pulse_width_ = default_pulse_width;
	};
}
