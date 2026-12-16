#include "impl/LfoEvaluation.hpp"

#include "glirps/constants.hpp"
#include "impl/VariationRng.hpp"

#include <cmath>
#include <cstdint>
#include <numbers>
#include <utility>

namespace glirps::impl
{
	namespace
	{
		// Decorrelates the seed of every random LFO draw from the seeds of the
		// tables, which derive from the same instance table seed.
		constexpr std::uint64_t lfo_random_seed_salt = 0xd1b54a32d192ed03ULL;

		// Returns the value of `shape` at `fraction`, in `[0, 1)`, of a cycle.
		// `random` is drawn from `seed` and `cycle`, the index of the cycle, so
		// a cycle holds one value and the next draws anew without any state.
		[[nodiscard]] float
		lfoShapeValue(LfoShape shape, double fraction, std::uint64_t seed, std::uint64_t cycle) noexcept
		{
			// The triangle's corners, as fractions of a cycle.
			constexpr double triangle_peak = 0.25;
			constexpr double triangle_trough = 0.75;
			constexpr double triangle_slope = 4.0;
			constexpr double half_cycle = 0.5;
			// The mantissa bits of a `double` draw from 53 random bits.
			constexpr std::uint32_t draw_shift = 11;
			constexpr double draw_scale = 0x1p-53;
			// The width of `[-1, 1]`, which a value in `[0, 1)` is stretched to.
			constexpr double bipolar_span = 2.0;
			constexpr double full_turn = 2.0 * std::numbers::pi;
			switch (shape)
			{
			case LfoShape::sine:
				return static_cast<float>(std::sin(full_turn * fraction));
			case LfoShape::triangle:
				if (fraction < triangle_peak)
					return static_cast<float>(triangle_slope * fraction);
				if (fraction < triangle_trough)
					return static_cast<float>(triangle_slope * (half_cycle - fraction));
				return static_cast<float>((triangle_slope * fraction) - triangle_slope);
			case LfoShape::square:
				return fraction < half_cycle ? 1.0f : -1.0f;
			case LfoShape::saw:
				return static_cast<float>((bipolar_span * fraction) - 1.0);
			case LfoShape::random:
			{
				const std::uint64_t draw = VariationRng(seed ^ cycle).next();
				return static_cast<float>((bipolar_span * static_cast<double>(draw >> draw_shift) * draw_scale) - 1.0);
			}
			}
			return 0.0f;
		}
	}

	std::uint64_t lfoSeed(std::uint64_t instance_table_seed, std::uint32_t voice_index, LfoSlot slot) noexcept
	{
		const std::uint64_t lfo_index
			= (static_cast<std::uint64_t>(voice_index) * static_cast<std::uint64_t>(LfoSlot::count))
			+ static_cast<std::uint64_t>(slot);
		return VariationRng(instance_table_seed ^ lfo_random_seed_salt ^ lfo_index).next();
	}

	LfoSample evaluateLfo(const Lfo& lfo,
		ScaledTime time,
		std::uint32_t multiplier,
		std::uint64_t seed,
		std::uint64_t note) noexcept
	{
		const ScaledTime delay = static_cast<ScaledTime>(lfo.delay_subticks) * multiplier;
		if (time < delay)
			return {};
		const ScaledTime running = time - delay;
		// A base tick of `1 / control_grid_base_rate_hz` seconds is
		// `subticks_per_base_tick * multiplier` in scaled time.
		const double scaled_per_second = static_cast<double>(multiplier) * static_cast<double>(subticks_per_base_tick)
			* static_cast<double>(control_grid_base_rate_hz);
		const double cycles = static_cast<double>(lfo.phase)
			+ (static_cast<double>(lfo.hz) * static_cast<double>(running) / scaled_per_second);
		const double whole = std::floor(cycles);
		// Keeps the cycle index representable, whatever the rate; a rate
		// that reaches it has long stopped being low-frequency.
		constexpr double cycle_index_span = 0x1p63;
		// No LFO runs 2^32 cycles in one note, so the cycles of two notes
		// never collide.
		constexpr std::uint32_t note_cycle_shift = 32;
		const auto cycle = static_cast<std::uint64_t>(std::fmod(whole, cycle_index_span)) ^ (note << note_cycle_shift);
		LfoSample sample{.value = lfoShapeValue(lfo.shape, cycles - whole, seed, cycle), .depth = lfo.depth};
		const ScaledTime fade_in = static_cast<ScaledTime>(lfo.fade_in_subticks) * multiplier;
		if (running < fade_in)
			sample.depth *= static_cast<float>(static_cast<double>(running) / static_cast<double>(fade_in));
		return sample;
	}

	VoiceLfoValues evaluateVoiceLfos(const VoiceLfos& lfos,
		const VoiceLfoClock& clock,
		std::uint64_t instance_table_seed,
		std::uint32_t voice_index) noexcept
	{
		const auto evaluate = [&](const Lfo& lfo, LfoSlot slot)
		{
			const bool restarts = lfo.restart == TableRestart::voice_gate_on;
			// Voice `v`'s LFOs seed as voice `v + 1`; the filter's uses 0.
			return evaluateLfo(lfo,
				restarts ? clock.note_time : clock.time,
				clock.multiplier,
				lfoSeed(instance_table_seed, voice_index + 1, slot),
				restarts ? clock.note : 0);
		};
		VoiceLfoValues values;
		if (lfos.pitch_offset.enabled)
		{
			const LfoSample sample = evaluate(lfos.pitch_offset, LfoSlot::pitch_offset);
			values.pitch_semitones = sample.depth * sample.value;
		}
		if (lfos.pulse_width.enabled)
		{
			const LfoSample sample = evaluate(lfos.pulse_width, LfoSlot::pulse_width);
			values.pulse_width = sample.depth * sample.value;
		}
		if (lfos.gain.enabled)
		{
			// Maps the LFO's value from `[-1, 1]` onto `[0, 1]`.
			constexpr float unipolar_scale = 0.5f;
			const LfoSample sample = evaluate(lfos.gain, LfoSlot::gain);
			values.gain_factor = 1.0f - (sample.depth * (sample.value + 1.0f) * unipolar_scale);
		}
		return values;
	}

	bool isValidLfo(const Lfo& lfo, float depth_floor, float depth_ceiling) noexcept
	{
		if (!lfo.enabled)
			return true;
		// NaN fails every comparison, so it is out of range too.
		return std::to_underlying(lfo.shape) <= std::to_underlying(LfoShape::random)
			&& (std::isfinite(lfo.hz) && lfo.hz > 0.0f) && (lfo.phase >= 0.0f && lfo.phase < 1.0f)
			&& (lfo.depth >= depth_floor && lfo.depth <= depth_ceiling);
	}
}
