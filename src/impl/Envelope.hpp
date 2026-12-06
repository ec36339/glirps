#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>

namespace glirps::impl
{
	// The sixteen attack durations of the reference chip, exposed as named
	// presets: Table 2, "Envelope Rates", on page 5 of MOS Technology's
	// "6581 Sound Interface Device (SID)" preliminary data sheet, dated
	// October 1982, copied as printed. Decay and release are exactly three
	// times the attack entry of the same index, as in the datasheet's
	// decay/release column.
	//
	// The datasheet gives the times for a nominal 1.0 MHz clock. A PAL machine
	// (0.985 MHz) is about 1.5% slower and an NTSC one (1.023 MHz) about 2.2%
	// faster. Measurements of real chips, as used by the reSID emulator, are
	// within about 2% of the table, except index 0, which takes about 2.3 ms.
	//
	// Only the times match the chip, not the shapes. The chip's decay and
	// release step at a fixed speed, so a decay to a high sustain level ends
	// early. Here every duration is the time to reach its target, as
	// `EnvelopeSpec` describes, whatever the levels.
	inline constexpr float envelope_rate_multiplier = 3.0f;
	inline constexpr float attack_0 = 0.002f;
	inline constexpr float attack_1 = 0.008f;
	inline constexpr float attack_2 = 0.016f;
	inline constexpr float attack_3 = 0.024f;
	inline constexpr float attack_4 = 0.038f;
	inline constexpr float attack_5 = 0.056f;
	inline constexpr float attack_6 = 0.068f;
	inline constexpr float attack_7 = 0.080f;
	inline constexpr float attack_8 = 0.100f;
	inline constexpr float attack_9 = 0.250f;
	inline constexpr float attack_10 = 0.500f;
	inline constexpr float attack_11 = 0.800f;
	inline constexpr float attack_12 = 1.0f;
	inline constexpr float attack_13 = 3.0f;
	inline constexpr float attack_14 = 5.0f;
	inline constexpr float attack_15 = 8.0f;

	inline constexpr float decay_0 = envelope_rate_multiplier * attack_0;
	inline constexpr float decay_1 = envelope_rate_multiplier * attack_1;
	inline constexpr float decay_2 = envelope_rate_multiplier * attack_2;
	inline constexpr float decay_3 = envelope_rate_multiplier * attack_3;
	inline constexpr float decay_4 = envelope_rate_multiplier * attack_4;
	inline constexpr float decay_5 = envelope_rate_multiplier * attack_5;
	inline constexpr float decay_6 = envelope_rate_multiplier * attack_6;
	inline constexpr float decay_7 = envelope_rate_multiplier * attack_7;
	inline constexpr float decay_8 = envelope_rate_multiplier * attack_8;
	inline constexpr float decay_9 = envelope_rate_multiplier * attack_9;
	inline constexpr float decay_10 = envelope_rate_multiplier * attack_10;
	inline constexpr float decay_11 = envelope_rate_multiplier * attack_11;
	inline constexpr float decay_12 = envelope_rate_multiplier * attack_12;
	inline constexpr float decay_13 = envelope_rate_multiplier * attack_13;
	inline constexpr float decay_14 = envelope_rate_multiplier * attack_14;
	inline constexpr float decay_15 = envelope_rate_multiplier * attack_15;

	inline constexpr float release_0 = envelope_rate_multiplier * attack_0;
	inline constexpr float release_1 = envelope_rate_multiplier * attack_1;
	inline constexpr float release_2 = envelope_rate_multiplier * attack_2;
	inline constexpr float release_3 = envelope_rate_multiplier * attack_3;
	inline constexpr float release_4 = envelope_rate_multiplier * attack_4;
	inline constexpr float release_5 = envelope_rate_multiplier * attack_5;
	inline constexpr float release_6 = envelope_rate_multiplier * attack_6;
	inline constexpr float release_7 = envelope_rate_multiplier * attack_7;
	inline constexpr float release_8 = envelope_rate_multiplier * attack_8;
	inline constexpr float release_9 = envelope_rate_multiplier * attack_9;
	inline constexpr float release_10 = envelope_rate_multiplier * attack_10;
	inline constexpr float release_11 = envelope_rate_multiplier * attack_11;
	inline constexpr float release_12 = envelope_rate_multiplier * attack_12;
	inline constexpr float release_13 = envelope_rate_multiplier * attack_13;
	inline constexpr float release_14 = envelope_rate_multiplier * attack_14;
	inline constexpr float release_15 = envelope_rate_multiplier * attack_15;

	// One rate preset: attack, decay, and release durations in seconds.
	struct EnvelopeRateEntry
	{
		// Time from gate on to peak level.
		float attack_seconds;
		// Time from peak level to the sustain level.
		float decay_seconds;
		// Time from gate off to silence.
		float release_seconds;
	};

	// Number of rate presets, one per value of the reference hardware's
	// 4-bit rate register.
	inline constexpr std::size_t envelope_rate_preset_count = 16;

	// The rate presets, index-ordered so a rate index selects one.
	inline constexpr std::array<EnvelopeRateEntry, envelope_rate_preset_count> envelope_rate_presets = {{
		{.attack_seconds = attack_0, .decay_seconds = decay_0, .release_seconds = release_0},
		{.attack_seconds = attack_1, .decay_seconds = decay_1, .release_seconds = release_1},
		{.attack_seconds = attack_2, .decay_seconds = decay_2, .release_seconds = release_2},
		{.attack_seconds = attack_3, .decay_seconds = decay_3, .release_seconds = release_3},
		{.attack_seconds = attack_4, .decay_seconds = decay_4, .release_seconds = release_4},
		{.attack_seconds = attack_5, .decay_seconds = decay_5, .release_seconds = release_5},
		{.attack_seconds = attack_6, .decay_seconds = decay_6, .release_seconds = release_6},
		{.attack_seconds = attack_7, .decay_seconds = decay_7, .release_seconds = release_7},
		{.attack_seconds = attack_8, .decay_seconds = decay_8, .release_seconds = release_8},
		{.attack_seconds = attack_9, .decay_seconds = decay_9, .release_seconds = release_9},
		{.attack_seconds = attack_10, .decay_seconds = decay_10, .release_seconds = release_10},
		{.attack_seconds = attack_11, .decay_seconds = decay_11, .release_seconds = release_11},
		{.attack_seconds = attack_12, .decay_seconds = decay_12, .release_seconds = release_12},
		{.attack_seconds = attack_13, .decay_seconds = decay_13, .release_seconds = release_13},
		{.attack_seconds = attack_14, .decay_seconds = decay_14, .release_seconds = release_14},
		{.attack_seconds = attack_15, .decay_seconds = decay_15, .release_seconds = release_15},
	}};

	// The crossing levels the segment durations are defined against: the
	// attack peak, the decay's proximity to the sustain level as a fraction
	// of it, and the release silence threshold.
	inline constexpr float attack_crossing_level = 0.99f;
	inline constexpr float decay_proximity = 0.01f;
	// In `double`, so that the decay ends where its coefficient puts the crossing.
	inline constexpr double decay_hold_ratio = 1.0 + static_cast<double>(decay_proximity);
	inline constexpr float release_silence_level = 0.001f;

	// The reference chip's rate counter, for the optional rate counter delay.
	// The clock is the datasheet's nominal one, as for the rate presets. A
	// rate period in clock cycles is an attack time times the clock, divided
	// by 256, as the datasheet's table was derived. Decay and release use the
	// period of a third of their time, since their table entries are three
	// times the attack's for the same period.
	inline constexpr double reference_clock_hz = 1.0e6;
	inline constexpr double rate_period_divisor = 256.0;
	// The counter has 15 bits: it wraps to zero after 32767.
	inline constexpr double rate_counter_wrap = 32768.0;
	inline constexpr double max_rate_period = rate_counter_wrap - 1.0;

	// ADSR envelope generator with linear attack, exponential decay and
	// release, and sustain as a level rather than a rate. Gate on starts
	// attack; gate off starts release from the current level.
	//
	// The level and its rates are `double`, and only the output is `float`. A
	// long segment changes the level by less per sample than `float` can
	// resolve, which would distort its duration or stall it.
	//
	// With the rate counter delay on, the envelope also models the reference
	// chip's rate counter, which is never reset when the gate or the rates
	// change. When a phase starts, or its rate changes, with the counter
	// already past the new period, the chip's counter runs on until it wraps
	// before the envelope moves again: up to about 33 ms with the level held.
	// With the delay off, nothing of this runs and the output is unchanged.
	class Envelope
	{
	public:
		Envelope() noexcept = default;

		// Constructs an envelope advancing at `sample_rate_hz`.
		explicit Envelope(std::uint32_t sample_rate_hz) noexcept
			: sample_rate_hz_(sample_rate_hz)
			, cycles_per_sample_(sample_rate_hz == 0 ? 0.0 : reference_clock_hz / static_cast<double>(sample_rate_hz))
		{
		}

		// Selects the attack, decay, and release rates by preset index and the
		// sustain level. Returns whether every index is in range.
		// NOLINTNEXTLINE(bugprone-exception-escape): the indices are checked first.
		bool setRates(std::uint32_t attack_index,
			std::uint32_t decay_index,
			std::uint32_t release_index,
			float sustain_level) noexcept
		{
			if (attack_index >= envelope_rate_presets.size() || decay_index >= envelope_rate_presets.size()
				|| release_index >= envelope_rate_presets.size())
				return false;
			setRatesInSeconds(envelope_rate_presets.at(attack_index).attack_seconds,
				envelope_rate_presets.at(decay_index).decay_seconds,
				envelope_rate_presets.at(release_index).release_seconds,
				sustain_level);
			return true;
		}

		// Selects the attack, decay, and release rates from durations in
		// seconds and the sustain level, converted once rather than per
		// sample. The preset path uses this with the presets' durations.
		void setRatesInSeconds(float attack_seconds,
			float decay_seconds,
			float release_seconds,
			float sustain_level) noexcept
		{
			sustain_level = audibleSustainLevel(sustain_level);
			// Linear attack reaching `attack_crossing_level` at
			// `attack_seconds`, so the attack duration matches it directly.
			attack_increment_ = attackIncrement(attack_seconds, sample_rate_hz_);
			decay_coefficient_ = decayCoefficient(decay_seconds, sustain_level, sample_rate_hz_);
			release_coefficient_
				= sustain_level <= 0.0f ? 0.0 : releaseCoefficient(release_seconds, sustain_level, sample_rate_hz_);
			sustain_level_ = sustain_level;
			if (sustain_no_rise_)
			{
				// The fall to silence at the decay time, which is the zero-sustain decay.
				fall_coefficient_ = decayCoefficient(decay_seconds, 0.0f, sample_rate_hz_);
				// A sustain raised above the level, in decay or sustain, is never
				// matched on the chip: the level keeps falling. One at or below it
				// ends such a fall, as the chip's counter then meets the level.
				if (phase_ == Phase::decay || phase_ == Phase::sustain)
				{
					falling_ = static_cast<double>(sustain_level_) > level_;
					if (falling_)
						phase_ = Phase::decay;
				}
			}

			attack_period_ = ratePeriod(attack_seconds);
			decay_period_ = ratePeriod(decay_seconds / envelope_rate_multiplier);
			release_period_ = ratePeriod(release_seconds / envelope_rate_multiplier);
			// A rate change during a phase can delay it, as on the chip.
			if (phase_ != Phase::idle)
				compareRateCounter();
		}

		// Turns the sustain no-rise behavior on or off. On, a sustain level
		// raised above the level of a decaying or sustaining envelope does not
		// lift it: the level keeps falling to silence at the decay rate and
		// stays there until the next gate on, as the reference chip's does.
		// Takes effect from the next rate change.
		void setSustainNoRise(bool enabled) noexcept
		{
			sustain_no_rise_ = enabled;
			falling_ = false;
		}

		// Turns the rate counter delay on or off, with the counter at zero.
		void setRateCounterDelay(bool enabled) noexcept
		{
			rate_counter_delay_ = enabled;
			rate_counter_ = 0.0;
			rate_counter_wrapping_ = false;
		}

		// Gate on starts attack; gate off starts release from the current
		// level. Edge-triggered: a repeated gate value has no effect, so a
		// voice that never gated on stays idle rather than releasing, per
		// `isComplete`'s own note.
		void setGate(bool gate_on) noexcept
		{
			if (gate_on_ == gate_on)
				return;
			gate_on_ = gate_on;
			falling_ = false;
			if (gate_on_)
				phase_ = Phase::attack;
			else
				phase_ = Phase::release;
			compareRateCounter();
		}

		// Resets for slot reuse. Turns the rate counter delay off.
		void reset() noexcept
		{
			gate_on_ = false;
			phase_ = Phase::idle;
			level_ = 0.0;
			sustain_level_ = 1.0f;
			sustain_no_rise_ = false;
			falling_ = false;
			setRateCounterDelay(false);
		}

		// Advances one sample and returns the current envelope level.
		float advance() noexcept
		{
			if (rate_counter_delay_ && phase_ != Phase::idle && advanceRateCounter())
				return static_cast<float>(level_);
			switch (phase_)
			{
			case Phase::idle:
				// Silent and stationary until the first gate-on. Without
				// this the attack segment would run on an ungated voice,
				// sounding before a voice deferred by `start_subtick` is due,
				// or before an instance onset deferred to the control grid is
				// due.
				break;
			case Phase::attack:
				level_ += attack_increment_;
				if (level_ >= 1.0)
				{
					level_ = 1.0;
					phase_ = Phase::decay;
					// The chip's counter has just restarted with the step that
					// reached the peak, so the decay starts without a delay.
					rate_counter_ = 0.0;
				}
				break;
			case Phase::decay:
				if (falling_)
				{
					// Past a raised sustain level, which the level never meets:
					// down to silence, where it stays.
					level_ *= fall_coefficient_;
					if (level_ < release_silence_level)
						level_ = 0.0;
					break;
				}
				level_ = sustain_level_ + (level_ - sustain_level_) * decay_coefficient_;
				if (sustain_level_ <= 0.0f && level_ < release_silence_level)
				{
					// A zero sustain decays toward silence; snap once the
					// tail is inaudible so the envelope terminates instead of
					// approaching zero asymptotically.
					level_ = 0.0;
					phase_ = Phase::sustain;
				}
				else if (level_ <= sustain_level_ * decay_hold_ratio)
				{
					level_ = sustain_level_;
					phase_ = Phase::sustain;
				}
				break;
			case Phase::sustain:
				level_ = sustain_level_;
				break;
			case Phase::release:
				level_ *= release_coefficient_;
				if (level_ < release_silence_level)
					level_ = 0.0;
				break;
			}
			return static_cast<float>(level_);
		}

		// True when idle or when release has reached silence. Idle counts
		// because a voice never gated on gets no falling edge to start
		// release, so its instance would otherwise never complete.
		[[nodiscard]] bool isComplete() const noexcept
		{
			if (phase_ == Phase::idle)
			{
				return true;
			}
			return phase_ == Phase::release && level_ == 0.0;
		}

	private:
		enum class Phase : std::uint8_t
		{
			// Before the first gate-on: silent, stationary, and producing no
			// segment. Distinct from `attack` at level zero, which is a
			// running attack that has only just started.
			idle,
			attack,
			decay,
			sustain,
			release,
		};

		// A sustain level at or below the release silence level is silent, so
		// it counts as 0. A release rate computed from such a level would hold
		// or raise the level instead of lowering it.
		static float audibleSustainLevel(float sustain_level) noexcept
		{
			return sustain_level <= release_silence_level ? 0.0f : sustain_level;
		}

		// The length of a segment in samples.
		static double spanSamples(float duration_seconds, std::uint32_t sample_rate_hz) noexcept
		{
			return static_cast<double>(duration_seconds) * static_cast<double>(sample_rate_hz);
		}

		// Per-sample increment of the linear attack.
		static double attackIncrement(float attack_seconds, std::uint32_t sample_rate_hz) noexcept
		{
			return static_cast<double>(attack_crossing_level) / spanSamples(attack_seconds, sample_rate_hz);
		}

		// Exponential per-sample coefficient for the decay segment. Reaches
		// within `decay_proximity` of a positive sustain level in
		// `duration_seconds`. At or below a
		// sustain of zero the coefficient instead falls to the release silence
		// level, because `segmentCoefficient`'s ratio is `proximity * sustain /
		// (1 - sustain)` and that is identically zero at a sustain of zero,
		// which would collapse the whole decay to one sample.
		static double
		decayCoefficient(float duration_seconds, float sustain_level, std::uint32_t sample_rate_hz) noexcept
		{
			if (sustain_level >= 1.0f)
				return 0.0;
			if (sustain_level <= 0.0f)
			{
				// Fall from full level to the release silence level over the
				// decay duration, which is the same shape as a release from a
				// full sustain.
				return releaseCoefficient(duration_seconds, 1.0f, sample_rate_hz);
			}
			return segmentCoefficient(duration_seconds, sustain_level, decay_proximity, sample_rate_hz);
		}

		// Exponential per-sample coefficient for a segment that reaches within
		// `proximity` of its target level (as a fraction of the target) in
		// `duration_seconds`. Decay approaches the sustain level, so the
		// crossing is measured at `(1 + proximity) * sustain`.
		static double segmentCoefficient(float duration_seconds,
			float sustain_level,
			float proximity,
			std::uint32_t sample_rate_hz) noexcept
		{
			// (level - sustain) after the segment is `proximity * sustain`, so
			// the per-sample factor is the span root of that ratio, with the
			// starting level taken as full scale (1.0).
			const auto sustain = static_cast<double>(sustain_level);
			const double ratio = static_cast<double>(proximity) * sustain / (1.0 - sustain);
			return std::pow(ratio, 1.0 / spanSamples(duration_seconds, sample_rate_hz));
		}

		// Exponential per-sample coefficient that reaches
		// `release_silence_level` (absolute) in `duration_seconds` from the
		// sustain level.
		static double
		releaseCoefficient(float duration_seconds, float sustain_level, std::uint32_t sample_rate_hz) noexcept
		{
			return std::pow(static_cast<double>(release_silence_level) / static_cast<double>(sustain_level),
				1.0 / spanSamples(duration_seconds, sample_rate_hz));
		}

		// The rate period of a segment `seconds` long, in clock cycles, kept
		// within the counter's range.
		static double ratePeriod(float seconds) noexcept
		{
			const double period = static_cast<double>(seconds) * reference_clock_hz / rate_period_divisor;
			// Also catches NaN.
			if (!(period >= 1.0))
				return 1.0;
			return std::min(period, max_rate_period);
		}

		// The rate period of the current phase. Sustain keeps the decay's, as
		// the chip's counter does.
		[[nodiscard]] double currentRatePeriod() const noexcept
		{
			switch (phase_)
			{
			case Phase::attack:
				return attack_period_;
			case Phase::decay:
			case Phase::sustain:
				return decay_period_;
			case Phase::idle:
			case Phase::release:
				break;
			}
			return release_period_;
		}

		// Compares the counter with the current phase's period, as the chip
		// does when a phase starts or its rate changes. Past the period, the
		// counter has to wrap first. Below it, a running wrap ends, since the
		// counter now reaches the period before it wraps.
		void compareRateCounter() noexcept
		{
			if (rate_counter_delay_)
				rate_counter_wrapping_ = rate_counter_ > currentRatePeriod();
		}

		// Advances the counter one sample. Returns whether it is still
		// wrapping, which holds the level. Otherwise the counter's position
		// within the current period is kept, so that a later change of phase
		// finds it where the chip's would be.
		bool advanceRateCounter() noexcept
		{
			rate_counter_ += cycles_per_sample_;
			if (rate_counter_wrapping_)
			{
				if (rate_counter_ < rate_counter_wrap)
					return true;
				rate_counter_ -= rate_counter_wrap;
				rate_counter_wrapping_ = false;
			}
			rate_counter_ = std::fmod(rate_counter_, currentRatePeriod());
			return false;
		}

		std::uint32_t sample_rate_hz_ = 0;
		double cycles_per_sample_ = 0.0;
		bool gate_on_ = false;
		Phase phase_ = Phase::idle;
		double level_ = 0.0;
		double attack_increment_ = 0.0;
		double decay_coefficient_ = 0.0;
		double release_coefficient_ = 0.0;
		float sustain_level_ = 1.0f;

		// The sustain no-rise behavior. `falling_` is true while the level falls
		// past a raised sustain level, within the decay phase.
		bool sustain_no_rise_ = false;
		bool falling_ = false;
		double fall_coefficient_ = 0.0;

		// The rate counter delay. Unused while it is off.
		bool rate_counter_delay_ = false;
		bool rate_counter_wrapping_ = false;
		double rate_counter_ = 0.0;
		double attack_period_ = 1.0;
		double decay_period_ = 1.0;
		double release_period_ = 1.0;
	};
}
