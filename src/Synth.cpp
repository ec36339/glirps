#include "impl/Synth.hpp"

#include "glirps/frequency.hpp"
#include "impl/BlockRenderer.hpp"
#include "impl/ControlGrid.hpp"
#include "impl/DenormalGuard.hpp"
#include "impl/GritStage.hpp"
#include "impl/OutputStage.hpp"
#include "impl/SumToMonoMixer.hpp"
#include "impl/VariationRng.hpp"

#include <algorithm>
#include <array>
#include <atomic>
#include <cassert>
#include <cmath>
#include <concepts>
#include <cstddef>
#include <iterator>
#include <limits>
#include <numbers>
#include <random>
#include <ranges>
#include <type_traits>
#include <utility>
#include <vector>

namespace glirps::impl
{
	namespace
	{
		constexpr float cutoff_hz_floor = 1.0f;
		// The cutoff ceiling keeps the topology-preserving filter's prewarp
		// finite; it is not an audibility limit.
		constexpr float cutoff_hz_nyquist_margin = 0.49f;

		// The filter saturation range of a sound program that no parameter
		// block carries, so `start` clamps to it itself.
		constexpr float saturation_floor = 0.0f;
		constexpr float saturation_ceiling = 1.0f;

		// Range the summed semitones are clamped to.
		constexpr std::int64_t min_semitone = 0;
		constexpr std::int64_t max_semitone = 119;

		// `tick_multiplier` is bounded to `[1, max_tick_multiplier]` and each
		// `bit_depths` entry to `[min_bit_depth, max_bit_depth]`. `start`
		// checks both so a `SoundProgram` cannot pass a zero multiplier (a silently
		// never-releasing slot and a zero grid denominator) or a bit depth wide
		// enough to make the grit stage's `1 << bits` shift undefined.
		constexpr std::uint32_t min_bit_depth = 1;
		constexpr std::uint32_t max_bit_depth = 24;

		// Decorrelates the variation RNG's seed from the noise register's,
		// which has a salt of its own.
		constexpr std::uint64_t variation_seed_salt = 0x2545f4914f6cdd1dULL;

		// Decorrelates the seed of every random table value draw from both
		// the pitch variation RNG's (`variation_seed_salt`) and the noise
		// LFSR's.
		constexpr std::uint64_t table_random_seed_salt = 0x9e6c63d0676a9ce3ULL;

		// Decorrelates the seed of every random LFO draw from the seeds of the
		// tables, which derive from the same instance table seed.
		constexpr std::uint64_t lfo_random_seed_salt = 0xd1b54a32d192ed03ULL;

		// Cents per semitone, for adding a fractional-semitone
		// `pitch_offset` to the cents an oscillator frequency is built from.
		constexpr float cents_per_semitone = 100.0f;

		// The seeded pitch variation draws one of three outcomes, minus one
		// degree, no change, or plus one degree. `variation_step_bias` recenters the raw draw onto that range.
		constexpr std::uint64_t variation_step_count = 3;
		constexpr std::int32_t variation_step_bias = 1;

		// Clamps `value` to `[floor, ceiling]`, taking NaN to `floor`, which
		// `std::clamp` would return unchanged. Every clamp of a value that can
		// come from a sound program goes through here.
		[[nodiscard]] float clampToRange(float value, float floor, float ceiling) noexcept
		{
			return std::isnan(value) ? floor : std::clamp(value, floor, ceiling);
		}

		// The highest cutoff a block may carry at `sample_rate_hz`. `std::max`
		// keeps it from falling below `cutoff_hz_floor`, which would be an
		// invalid bounds pair for a clamp. The Nyquist frequency needs no
		// equivalent: its own floor, `frequency_hz_floor`, is 0.
		[[nodiscard]] float cutoffCeiling(std::uint32_t sample_rate_hz) noexcept
		{
			return std::max(static_cast<float>(sample_rate_hz) * cutoff_hz_nyquist_margin, cutoff_hz_floor);
		}

		// Half of `sample_rate_hz`, the highest frequency a block may carry.
		[[nodiscard]] float nyquistFrequency(std::uint32_t sample_rate_hz) noexcept
		{
			constexpr float nyquist_fraction = 0.5f;
			return static_cast<float>(sample_rate_hz) * nyquist_fraction;
		}

		// Returns true when `waveform` is a `Waveform` enumerator.
		[[nodiscard]] bool isWaveformEnumerator(Waveform waveform) noexcept
		{
			switch (waveform)
			{
			case Waveform::triangle:
			case Waveform::sawtooth:
			case Waveform::pulse:
			case Waveform::noise:
				return true;
			}
			return false;
		}

		// Returns `waveform`, or `Waveform::pulse` if it is not an enumerator.
		[[nodiscard]] Waveform sanitizeWaveform(Waveform waveform) noexcept
		{
			return isWaveformEnumerator(waveform) ? waveform : Waveform::pulse;
		}

		// The per-instance seeded pitch variation offset in semitones,
		// snapped to the program's `scale` rather than applied as free
		// detuning. Draws one step from the variation RNG and snaps it to a
		// declared `scale` degree, as a delta from the degree at 0 so a
		// step of zero always reproduces the unvaried base pitch.
		// Zero when `scale` is empty: no variation is applied. 64 bits, so the
		// difference of two degrees cannot overflow.
		[[nodiscard]] std::int64_t seededPitchVariationSemitones(std::span<const std::int32_t> scale,
			std::uint64_t instance_seed) noexcept
		{
			if (scale.empty())
				return 0;

			VariationRng variation_rng(instance_seed ^ variation_seed_salt);
			const std::int32_t step
				= static_cast<std::int32_t>(variation_rng.next() % variation_step_count) - variation_step_bias;

			std::size_t zero_index = 0;
			std::size_t index = 0;
			for (const std::int32_t degree : scale)
			{
				if (degree == 0)
				{
					zero_index = index;
					break;
				}
				++index;
			}

			// The index wraps around the ends of `scale`.
			const std::int64_t size = static_cast<std::int64_t>(scale.size());
			const std::int64_t raw_index = static_cast<std::int64_t>(zero_index) + step;
			const auto chosen_index = static_cast<std::size_t>(((raw_index % size) + size) % size);
			return static_cast<std::int64_t>(scale.subspan(chosen_index, 1).front())
				- scale.subspan(zero_index, 1).front();
		}

		// A time scaled by the tick multiplier: subticks times `tick_multiplier`. The
		// block with zero-based index `n` sits at exactly `n * subticks_per_base_tick`
		// in this unit, so comparing a block time against a program time needs no
		// division and is exact for every multiplier, including one that is not a
		// power of two. 64 bits, so no instance lives long enough to overflow it.
		using ScaledTime = std::uint64_t;

		// One table's slot within its voice, or within the filter. Mixed into
		// the seed of every random value the table draws, so two tables
		// holding a random value at the same index draw independently.
		enum class TableSlot : std::uint8_t
		{
			cutoff,
			resonance,
			waveform,
			arpeggio,
			pitch_slide,
			pitch_offset,
			pulse_width_delta,
			pulse_width,
			gain,
			gate,
			count,
		};

		// Returns the seed of every random value drawn by one table of an
		// instance: the filter's tables use `voice_index` 0, and voice `v`'s
		// tables use `v + 1`.
		[[nodiscard]] std::uint64_t
		tableSeed(std::uint64_t instance_table_seed, std::uint32_t voice_index, TableSlot slot) noexcept
		{
			const std::uint64_t table_index
				= (static_cast<std::uint64_t>(voice_index) * static_cast<std::uint64_t>(TableSlot::count))
				+ static_cast<std::uint64_t>(slot);
			return VariationRng(instance_table_seed ^ table_index).next();
		}

		// Returns the seed of one random value's draw: a pure function of the
		// table, the value's index in the table's pool, and the pass of the
		// table it is drawn in. Every block of one pass therefore sees the same
		// draw, including as a Catmull-Rom neighbor, and the next pass draws
		// anew, without storage sized by the program.
		[[nodiscard]] std::uint64_t
		randomValueSeed(std::uint64_t table_seed, std::uint64_t value_index, std::uint64_t pass) noexcept
		{
			const std::uint64_t value_seed = VariationRng(table_seed ^ value_index).next();
			return VariationRng(value_seed ^ pass).next();
		}

		// The parameter an LFO drives. Mixed into the seed of a `random` LFO's
		// draws. Kept apart from `TableSlot`, whose count is part of every
		// table's seed, so that the LFOs change no table's draws.
		enum class LfoSlot : std::uint8_t
		{
			cutoff,
			pitch_offset,
			pulse_width,
			gain,
			count,
		};

		// Returns the seed of every draw of one `random` LFO of an instance: the
		// filter's LFO uses `voice_index` 0, and voice `v`'s LFOs use `v + 1`.
		[[nodiscard]] std::uint64_t
		lfoSeed(std::uint64_t instance_table_seed, std::uint32_t voice_index, LfoSlot slot) noexcept
		{
			const std::uint64_t lfo_index
				= (static_cast<std::uint64_t>(voice_index) * static_cast<std::uint64_t>(LfoSlot::count))
				+ static_cast<std::uint64_t>(slot);
			return VariationRng(instance_table_seed ^ lfo_random_seed_salt ^ lfo_index).next();
		}

		// One LFO's output at one time: `value` is its shape's value, from -1
		// to 1, and `depth` its depth after the fade-in, 0 until its delay ends.
		struct LfoSample
		{
			float value = 0.0f;
			float depth = 0.0f;
		};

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

		// Evaluates `lfo` at scaled time `time` since its time 0. The cycle
		// starts at `Lfo::phase` when the delay ends, and the depth ramps in
		// over the fade-in. Assumes an `lfo` that `start` accepted.
		[[nodiscard]] LfoSample
		evaluateLfo(const Lfo& lfo, ScaledTime time, std::uint32_t multiplier, std::uint64_t seed) noexcept
		{
			const ScaledTime delay = static_cast<ScaledTime>(lfo.delay_subticks) * multiplier;
			if (time < delay)
				return {};
			const ScaledTime running = time - delay;
			// A base tick of `1 / control_grid_base_rate_hz` seconds is
			// `subticks_per_base_tick * multiplier` in scaled time.
			const double scaled_per_second = static_cast<double>(multiplier)
				* static_cast<double>(subticks_per_base_tick) * static_cast<double>(control_grid_base_rate_hz);
			const double cycles = static_cast<double>(lfo.phase)
				+ (static_cast<double>(lfo.hz) * static_cast<double>(running) / scaled_per_second);
			const double whole = std::floor(cycles);
			// Keeps the cycle index representable, whatever the rate; a rate
			// that reaches it has long stopped being low-frequency.
			constexpr double cycle_index_span = 0x1p63;
			const auto cycle = static_cast<std::uint64_t>(std::fmod(whole, cycle_index_span));
			LfoSample sample{.value = lfoShapeValue(lfo.shape, cycles - whole, seed, cycle), .depth = lfo.depth};
			const ScaledTime fade_in = static_cast<ScaledTime>(lfo.fade_in_subticks) * multiplier;
			if (running < fade_in)
				sample.depth *= static_cast<float>(static_cast<double>(running) / static_cast<double>(fade_in));
			return sample;
		}

		// What a voice's LFOs add to its parameters for one effective tick.
		// The defaults change nothing.
		struct VoiceLfoValues
		{
			// Added to the voice's pitch.
			float pitch_cents = 0.0f;
			// Added to the voice's pulse width before the clamp.
			float pulse_width = 0.0f;
			// Multiplies the voice's gain.
			float gain_factor = 1.0f;
		};

		// Evaluates one voice's LFOs at scaled table time `time`.
		[[nodiscard]] VoiceLfoValues evaluateVoiceLfos(const VoiceLfos& lfos,
			ScaledTime time,
			std::uint32_t multiplier,
			std::uint64_t instance_table_seed,
			std::uint32_t voice_index) noexcept
		{
			// Voice `v`'s LFOs seed as voice `v + 1`; the filter's uses 0.
			const auto evaluate = [&](const Lfo& lfo, LfoSlot slot)
			{ return evaluateLfo(lfo, time, multiplier, lfoSeed(instance_table_seed, voice_index + 1, slot)); };
			VoiceLfoValues values;
			if (lfos.pitch_offset.enabled)
			{
				const LfoSample sample = evaluate(lfos.pitch_offset, LfoSlot::pitch_offset);
				values.pitch_cents = sample.depth * sample.value * cents_per_semitone;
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

		// Returns a segment's duration in subticks: a
		// `step` value holds for one interval, so a `step` segment lasts one
		// interval per value; an interpolating segment ends on its last value.
		[[nodiscard]] std::uint64_t segmentDuration(const Segment& segment) noexcept
		{
			const std::uint64_t value_count = segment.value_count;
			const std::uint64_t steps
				= segment.interpolation_mode == InterpolationMode::step ? value_count : value_count - 1;
			return steps * segment.interval_subticks;
		}

		// Returns a table's end in subticks: the end of its last segment.
		// `table.segments` must be non-empty, which `start` guarantees.
		template<typename Row>
		[[nodiscard]] std::uint64_t tableEnd(const Table<Row>& table) noexcept
		{
			const Segment& last = std::span<const Segment>(table.segments, table.segment_count).back();
			return last.start_subtick + segmentDuration(last);
		}

		// Where a table stands at one time: the segment in effect, the pass of
		// the table, and the scaled time since that segment's start, held at
		// the segment's end once it has ended.
		struct TablePosition
		{
			const Segment* segment = nullptr;
			std::uint64_t pass = 0;
			ScaledTime local_time = 0;
		};

		// Locates scaled table time `time` in `table`: a looping table wraps
		// any time at or after its end into `[loop_start_subtick, end)`,
		// counting passes from that loop start; `std::nullopt` is a time
		// before the first segment's start.
		template<typename Row>
		[[nodiscard]] std::optional<TablePosition>
		locate(const Table<Row>& table, ScaledTime time, std::uint32_t multiplier) noexcept
		{
			std::uint64_t pass = 0;
			const ScaledTime end = tableEnd(table) * multiplier;
			if (table.loops && time >= end)
			{
				const ScaledTime loop_start = static_cast<ScaledTime>(table.loop_start_subtick) * multiplier;
				const ScaledTime period = end - loop_start;
				pass = (time - loop_start) / period;
				time = loop_start + ((time - loop_start) % period);
			}
			// Segment starts are strictly ascending, which `start` guarantees,
			// so the segment in effect is the last one starting at or before
			// `time`.
			const std::span<const Segment> segments(table.segments, table.segment_count);
			const auto after = std::ranges::upper_bound(segments,
				time,
				{},
				[multiplier](const Segment& segment)
				{ return static_cast<ScaledTime>(segment.start_subtick) * multiplier; });
			if (after == segments.begin())
				return std::nullopt;
			const Segment& current = *std::prev(after);
			const ScaledTime local_time = time - (static_cast<ScaledTime>(current.start_subtick) * multiplier);
			return TablePosition{.segment = &current,
				.pass = pass,
				.local_time = std::min(local_time, segmentDuration(current) * multiplier)};
		}

		// Resolves one stored table value: a `Waveform` or `bool` as is, an
		// arithmetic `ValueRange` with equal bounds as its fixed value, and any
		// other `ValueRange` as a uniform draw seeded per `randomValueSeed`.
		template<typename Row>
		[[nodiscard]] Row resolveValue(const TableValue<Row>& value,
			std::uint64_t table_seed,
			std::uint64_t value_index,
			std::uint64_t pass) noexcept
		{
			if constexpr (std::is_same_v<TableValue<Row>, Row>)
			{
				return value;
			}
			else
			{
				if (value.min == value.max)
					return value.min;
				VariationRng rng(randomValueSeed(table_seed, value_index, pass));
				if constexpr (std::floating_point<Row>)
				{
					std::uniform_real_distribution<Row> distribution(value.min, value.max);
					return distribution(rng);
				}
				else
				{
					std::uniform_int_distribution<Row> distribution(value.min, value.max);
					return distribution(rng);
				}
			}
		}

		// The uniform Catmull-Rom spline through `p1` and `p2` at fraction
		// `f`, with `p0` and `p3` as the outer neighbors, in its cubic
		// Hermite form: the tangent at each end is half the difference of
		// its two neighbors.
		[[nodiscard]] float catmullRom(float p0, float p1, float p2, float p3, float f) noexcept
		{
			constexpr float half = 0.5f;
			const float start_tangent = half * (p2 - p0);
			const float end_tangent = half * (p3 - p1);
			const float rise = p2 - p1;
			const float cubic = start_tangent + end_tangent - rise - rise;
			const float quadratic = rise - start_tangent - cubic;
			return p1 + (f * (start_tangent + (f * (quadratic + (f * cubic)))));
		}

		// The value at fraction `f` from `p1` to `p2` in equal ratios,
		// `p1 * (p2 / p1)^f`, computed in double. `start` guarantees both are
		// above zero, so the ratio is positive and finite.
		[[nodiscard]] float exponentialStep(float p1, float p2, float f) noexcept
		{
			const double start = p1;
			return static_cast<float>(start * std::pow(static_cast<double>(p2) / start, static_cast<double>(f)));
		}

		// Evaluates `table` at scaled table time `time`.
		// `std::nullopt` before the first segment starts, on every pass,
		// where the parameter takes its base value. A segment never reads
		// another segment's values: a Catmull-Rom neighbor outside the
		// segment repeats the segment's own first or last value. Only a
		// floating-point `Row` interpolates; `start` rejects interpolation on
		// any other table. An interpolated value that is not finite, which
		// only values near the float range can produce, is also
		// `std::nullopt`, so the parameter takes its base value.
		template<typename Row>
		[[nodiscard]] std::optional<Row> evaluateTable(const Table<Row>& table,
			ScaledTime time,
			std::uint32_t multiplier,
			std::uint64_t table_seed) noexcept
		{
			const std::optional<TablePosition> position = locate(table, time, multiplier);
			if (!position)
				return std::nullopt;
			const Segment& segment = *position->segment;
			const auto values = std::span<const TableValue<Row>>(table.values, table.value_count)
									.subspan(segment.first_value, segment.value_count);
			const auto value_at = [&](std::size_t i)
			{
				return resolveValue<Row>(values.subspan(i, 1).front(),
					table_seed,
					static_cast<std::uint64_t>(segment.first_value) + i,
					position->pass);
			};
			const ScaledTime interval = static_cast<ScaledTime>(segment.interval_subticks) * multiplier;
			const std::size_t last = values.size() - 1;
			const auto value_index
				= static_cast<std::size_t>(std::min<ScaledTime>(position->local_time / interval, last));
			if constexpr (!std::floating_point<Row>)
			{
				return value_at(value_index);
			}
			else
			{
				if (segment.interpolation_mode == InterpolationMode::step || value_index == last)
					return value_at(value_index);
				const auto fraction
					= static_cast<float>(static_cast<double>(position->local_time - (value_index * interval))
						/ static_cast<double>(interval));
				const Row p1 = value_at(value_index);
				const Row p2 = value_at(value_index + 1);
				Row value{};
				if (segment.interpolation_mode == InterpolationMode::linear)
				{
					value = p1 + (fraction * (p2 - p1));
				}
				else if (segment.interpolation_mode == InterpolationMode::exponential)
				{
					value = exponentialStep(p1, p2, fraction);
				}
				else
				{
					const Row p0 = value_at(value_index > 0 ? value_index - 1 : 0);
					const Row p3 = value_at(std::min(value_index + 2, last));
					value = catmullRom(p0, p1, p2, p3, fraction);
				}
				if (!std::isfinite(value))
					return std::nullopt;
				return value;
			}
		}

		// Per-voice table and accumulator state: `waveform`, `arpeggio`,
		// `pitch_offset`, `pulse_width` and `gain` replace the previous value,
		// `pitch_slide` and `pulse_width_delta` accumulate, and an absent
		// table leaves its parameter at the base value carried in
		// `*_current` rather than being treated as a table of zeros.
		struct VoiceTableState
		{
			// Whether the voice has become active. Set on its activation
			// block, which also fixes `table_origin`.
			bool active = false;
			// Scaled instance time of this voice's table time 0.
			ScaledTime table_origin = 0;
			Waveform waveform_current = Waveform::pulse;
			std::int32_t arpeggio_offset = 0;
			float pitch_slide_accum_cents = 0.0f;
			float pitch_offset_cents = 0.0f;
			float pulse_width_current = 0.5f;
			float gain_current = 1.0f;
			// The per-voice `gate` table's current value, ANDed with the
			// chip-wide/one-shot-derived gate at the `evaluateTick` call
			// site. Defaults true: an absent `gate` table behaves as
			// always-true, leaving the chip-wide gate as the sole
			// determinant.
			bool gate_on = true;
		};

		// Per-chip filter table state.
		struct FilterTableState
		{
			float cutoff_current = 20000.0f;
			float resonance_current = 0.707f;
		};

		// The interpolation modes a table allows: `step` only, also `linear`
		// and `catmull_rom`, or every mode.
		enum class AllowedInterpolation : std::uint8_t
		{
			step,
			smooth,
			any,
		};

		// Returns true when a value of `segment`, read from `table`'s pool,
		// can be zero or negative, which an exponential segment cannot pass
		// through: a fixed value at or below zero, or a random one whose lower
		// bound is. False for a table that stores no `ValueRange`, which never
		// allows `exponential`. `segment`'s values must lie in the pool.
		template<typename Row>
		[[nodiscard]] bool hasNonPositiveValue(const Table<Row>& table, const Segment& segment) noexcept
		{
			if constexpr (std::is_same_v<TableValue<Row>, Row>)
			{
				return false;
			}
			else
			{
				const auto values = std::span<const ValueRange<Row>>(table.values, table.value_count)
										.subspan(segment.first_value, segment.value_count);
				// `!(min > 0)` is also true for NaN.
				return std::ranges::any_of(values, [](const ValueRange<Row>& value) { return !(value.min > Row{}); });
			}
		}

		// Returns true when `table` is malformed, which `start` rejects with
		// `StartError::invalid_program`: no segment or no value pool; a
		// segment with no value, a zero interval, or values outside the pool;
		// segment starts not strictly ascending or a segment starting before
		// the previous one ends; a `step` segment of several values shorter
		// than one effective tick each, which could never be heard; an
		// interpolation mode `allowed` forbids or out of range; an
		// exponential segment with a value not above zero; a
		// loop start at or past the end; or a `ValueRange` that is non-finite
		// or inverted. The evaluator relies on every one of these to index and
		// divide safely.
		template<typename Row>
		[[nodiscard]] bool
		isInvalidTable(const Table<Row>& table, AllowedInterpolation allowed, std::uint32_t multiplier) noexcept
		{
			if (table.segments == nullptr || table.segment_count == 0 || table.values == nullptr
				|| table.value_count == 0)
				return true;
			bool first = true;
			std::uint64_t previous_start = 0;
			std::uint64_t previous_end = 0;
			for (const Segment& segment : std::span<const Segment>(table.segments, table.segment_count))
			{
				if (segment.value_count == 0 || segment.interval_subticks == 0)
					return true;
				if (static_cast<std::uint64_t>(segment.first_value) + segment.value_count > table.value_count)
					return true;
				if (!first && (segment.start_subtick <= previous_start || segment.start_subtick < previous_end))
					return true;
				switch (segment.interpolation_mode)
				{
				case InterpolationMode::step:
					if (segment.value_count > 1
						&& static_cast<std::uint64_t>(segment.interval_subticks) * multiplier < subticks_per_base_tick)
						return true;
					break;
				case InterpolationMode::linear:
				case InterpolationMode::catmull_rom:
					if (allowed == AllowedInterpolation::step)
						return true;
					break;
				case InterpolationMode::exponential:
					if (allowed != AllowedInterpolation::any || hasNonPositiveValue(table, segment))
						return true;
					break;
				default:
					return true;
				}
				first = false;
				previous_start = segment.start_subtick;
				previous_end = segment.start_subtick + segmentDuration(segment);
			}
			if (table.loops && table.loop_start_subtick >= previous_end)
				return true;
			if constexpr (!std::is_same_v<TableValue<Row>, Row>)
			{
				for (const ValueRange<Row>& value : std::span<const ValueRange<Row>>(table.values, table.value_count))
				{
					// A range wider than the float range makes
					// `std::uniform_real_distribution` undefined, so the width
					// itself must be finite too.
					if constexpr (std::floating_point<Row>)
					{
						if (!std::isfinite(value.min) || !std::isfinite(value.max)
							|| !std::isfinite(value.max - value.min))
							return true;
					}
					if (value.max < value.min)
						return true;
				}
			}
			return false;
		}

		// Returns true when any present table of `program` is malformed per
		// `isInvalidTable`, or a voice holds both a `pulse_width` and a
		// `pulse_width_delta` table, which `start` rejects with
		// `StartError::invalid_program`. Only `gain`, `pitch_offset`,
		// `pulse_width`, `cutoff` and `resonance` may interpolate, and all but
		// `pitch_offset` exponentially: semitones are already a logarithmic
		// unit, and an offset often crosses zero. `waveform`
		// and `gate` values are discrete, `arpeggio` is whole semitones, and
		// an accumulate table adds its value once per effective tick, so an
		// interpolated step would change the accumulated sum rather than
		// smooth it. Assumes a valid `tick_multiplier`, which `start` checks
		// first.
		[[nodiscard]] bool hasInvalidTable(const SoundProgram& program) noexcept
		{
			const std::uint32_t multiplier = program.grit.tick_multiplier;
			const FilterTables& filter = program.filter.tables;
			constexpr auto step = AllowedInterpolation::step;
			constexpr auto smooth = AllowedInterpolation::smooth;
			constexpr auto any = AllowedInterpolation::any;
			if (filter.cutoff.enabled && isInvalidTable(filter.cutoff, any, multiplier))
				return true;
			if (filter.resonance.enabled && isInvalidTable(filter.resonance, any, multiplier))
				return true;
			for (const VoiceProgram& voice : std::span<const VoiceProgram>(program.voices, program.voice_count))
			{
				const VoiceTables& tables = voice.tables;
				if (tables.pulse_width.enabled && tables.pulse_width_delta.enabled)
					return true;
				if ((tables.waveform.enabled && isInvalidTable(tables.waveform, step, multiplier))
					|| (tables.arpeggio.enabled && isInvalidTable(tables.arpeggio, step, multiplier))
					|| (tables.pitch_slide.enabled && isInvalidTable(tables.pitch_slide, step, multiplier))
					|| (tables.pitch_offset.enabled && isInvalidTable(tables.pitch_offset, smooth, multiplier))
					|| (tables.pulse_width_delta.enabled && isInvalidTable(tables.pulse_width_delta, step, multiplier))
					|| (tables.pulse_width.enabled && isInvalidTable(tables.pulse_width, any, multiplier))
					|| (tables.gain.enabled && isInvalidTable(tables.gain, any, multiplier))
					|| (tables.gate.enabled && isInvalidTable(tables.gate, step, multiplier)))
					return true;
			}
			return false;
		}

		// Returns true when an enabled LFO of `program` has a shape that is not
		// an `LfoShape` enumerator, a rate that is not positive and finite, a
		// phase outside `[0, 1)`, or a depth that is not finite, or for the
		// gain outside `[0, 1]`, which `start` rejects with
		// `StartError::invalid_program`.
		[[nodiscard]] bool hasInvalidLfo(const SoundProgram& program) noexcept
		{
			const auto invalid = [](const Lfo& lfo, float depth_floor, float depth_ceiling)
			{
				if (!lfo.enabled)
					return false;
				// NaN fails every comparison, so it is out of range too.
				return std::to_underlying(lfo.shape) > std::to_underlying(LfoShape::random)
					|| !(std::isfinite(lfo.hz) && lfo.hz > 0.0f) || !(lfo.phase >= 0.0f && lfo.phase < 1.0f)
					|| !(lfo.depth >= depth_floor && lfo.depth <= depth_ceiling);
			};
			constexpr float unbounded = std::numeric_limits<float>::max();
			if (invalid(program.filter.lfos.cutoff, -unbounded, unbounded))
				return true;
			for (const VoiceProgram& voice : std::span<const VoiceProgram>(program.voices, program.voice_count))
			{
				if (invalid(voice.lfos.pitch_offset, -unbounded, unbounded)
					|| invalid(voice.lfos.pulse_width, -unbounded, unbounded)
					|| invalid(voice.lfos.gain, gain_floor, gain_authored_ceiling))
					return true;
			}
			return false;
		}

		// Returns true when `program`'s or a voice's `pitch_glide_seconds` is
		// not within `[0, pitch_glide_seconds_ceiling]`, NaN included, which
		// `start` rejects with `StartError::invalid_program`.
		[[nodiscard]] bool hasInvalidPitchGlide(const SoundProgram& program) noexcept
		{
			const auto invalid
				= [](float seconds) { return !(seconds >= 0.0f && seconds <= pitch_glide_seconds_ceiling); };
			return invalid(program.pitch_glide_seconds)
				|| std::ranges::any_of(std::span<const VoiceProgram>(program.voices, program.voice_count),
					[&](const VoiceProgram& voice) { return invalid(voice.pitch_glide_seconds); });
		}

		// Returns true when `program`'s `voices` list is empty, as a null one is,
		// or longer than `max_voices_per_instance`, which `start` rejects with
		// `StartError::invalid_program`, since the count would exceed the
		// per-instance voice slots or leave nothing to render.
		[[nodiscard]] bool hasInvalidVoiceCount(const SoundProgram& program) noexcept
		{
			return program.voices == nullptr || program.voice_count == 0
				|| program.voice_count > max_voices_per_instance;
		}

		// Returns true when a voice's `pitch_slide_bounds`/`pulse_width_delta_bounds`
		// has a non-finite bound, a bound outside the field's own default
		// floor/ceiling, or `max` below `min` when both are present, which
		// `start` rejects with `StartError::invalid_program`. Without this
		// check `clampAccumulate`'s
		// `std::clamp` could see an inverted `[lo, hi]` interval, which is
		// undefined behavior.
		[[nodiscard]] bool hasInvalidAccumulateBounds(const SoundProgram& program) noexcept
		{
			const auto invalid = [](const AccumulateBounds& bounds, float default_floor, float default_ceiling)
			{
				if (bounds.has_min
					&& (!std::isfinite(bounds.min) || bounds.min < default_floor || bounds.min > default_ceiling))
					return true;
				if (bounds.has_max
					&& (!std::isfinite(bounds.max) || bounds.max < default_floor || bounds.max > default_ceiling))
					return true;
				return bounds.has_min && bounds.has_max && bounds.max < bounds.min;
			};
			for (const VoiceProgram& voice : std::span<const VoiceProgram>(program.voices, program.voice_count))
			{
				if (invalid(voice.tables.pitch_slide_bounds,
						-std::numeric_limits<float>::infinity(),
						std::numeric_limits<float>::infinity()))
					return true;
				if (invalid(voice.tables.pulse_width_delta_bounds, pulse_width_floor, pulse_width_ceiling))
					return true;
			}
			return false;
		}

		// Returns true when a voice's `ring_mod_source`/`hard_sync_source`,
		// when present, names a voice index outside `[0, voices.size() - 1]`
		// or its own voice's index, which `start` rejects with
		// `StartError::invalid_program`. Without this check every render would
		// read a voice that does not exist.
		[[nodiscard]] bool hasInvalidRoutingSource(const SoundProgram& program) noexcept
		{
			std::uint32_t i = 0;
			for (const VoiceProgram& voice : std::span<const VoiceProgram>(program.voices, program.voice_count))
			{
				if (voice.has_ring_mod_source
					&& (voice.ring_mod_source >= program.voice_count || voice.ring_mod_source == i))
					return true;
				if (voice.has_hard_sync_source
					&& (voice.hard_sync_source >= program.voice_count || voice.hard_sync_source == i))
					return true;
				++i;
			}
			return false;
		}

		// Returns true when `program`'s filter key tracking has a non-finite
		// `amount`, a `source` that is not an enumerator, or a `voice` source
		// naming a voice the program does not have, which `start` rejects with
		// `StartError::invalid_program`.
		[[nodiscard]] bool hasInvalidKeyTracking(const SoundProgram& program) noexcept
		{
			const FilterKeyTracking& tracking = program.filter.key_tracking;
			if (!std::isfinite(tracking.amount))
				return true;
			switch (tracking.source)
			{
			case KeyTrackingSource::base_pitch:
				return false;
			case KeyTrackingSource::voice:
				return tracking.voice >= program.voice_count;
			default:
				return true;
			}
		}

		// Returns true when `program`'s grit profile declares a
		// `tick_multiplier` outside `[1, max_tick_multiplier]`, which `start`
		// rejects with `StartError::invalid_program`.
		[[nodiscard]] bool hasOutOfRangeTickMultiplier(const SoundProgram& program) noexcept
		{
			return program.grit.tick_multiplier < 1 || program.grit.tick_multiplier > max_tick_multiplier;
		}

		// Returns true when any of `program`'s grit profile bit depths falls
		// outside `[min_bit_depth, max_bit_depth]`, which `start` rejects
		// with `StartError::invalid_program`.
		[[nodiscard]] bool hasOutOfRangeBitDepths(const SoundProgram& program) noexcept
		{
			const BitDepths& depths = program.grit.bit_depths;
			const auto in_range = [](std::uint32_t depth) { return depth >= min_bit_depth && depth <= max_bit_depth; };
			return !in_range(depths.pitch) || !in_range(depths.pulse_width) || !in_range(depths.cutoff)
				|| !in_range(depths.resonance) || !in_range(depths.gain);
		}

		// Writes `block`'s filter and chip-gain fields from the shared
		// filter's tables at scaled instance time `time`, clamped to their
		// stated ranges. The cutoff is scaled by `key_tracking_factor` before
		// its clamp; `filter_state` keeps it unscaled, so the factor never
		// compounds. The filter's tables use instance time directly: the
		// filter is shared, so it has no per-voice `start_subtick` to offset by.
		void advanceFilterAndChipGain(ParameterBlock& block,
			FilterTableState& filter_state,
			const FilterProgram& filter,
			float output_gain,
			float cutoff_ceiling,
			ScaledTime time,
			std::uint32_t multiplier,
			std::uint64_t instance_table_seed,
			float key_tracking_factor) noexcept
		{
			// Before a table's first segment, on any pass, its parameter
			// takes the base value, as for an absent table.
			if (filter.tables.cutoff.enabled)
			{
				filter_state.cutoff_current = evaluateTable(filter.tables.cutoff,
					time,
					multiplier,
					tableSeed(instance_table_seed, 0, TableSlot::cutoff))
												  .value_or(filter.cutoff_hz);
			}
			if (filter.tables.resonance.enabled)
			{
				filter_state.resonance_current = evaluateTable(filter.tables.resonance,
					time,
					multiplier,
					tableSeed(instance_table_seed, 0, TableSlot::resonance))
													 .value_or(filter.resonance_q);
			}
			block.filter_modes = filter.modes;
			block.cutoff_hz
				= clampToRange(filter_state.cutoff_current * key_tracking_factor, cutoff_hz_floor, cutoff_ceiling);
			block.resonance_q = clampToRange(filter_state.resonance_current, resonance_q_floor, resonance_q_ceiling);
			block.output_gain = clampToRange(output_gain, gain_floor, gain_ceiling);
		}

		// Clamps `value` to `bounds`, falling back to `default_floor`/
		// `default_ceiling` on whichever side is absent, so a bound with only
		// `min` or only `max` clamps that side alone.
		[[nodiscard]] float clampAccumulate(float value,
			const AccumulateBounds& bounds,
			float default_floor,
			float default_ceiling) noexcept
		{
			return clampToRange(value,
				bounds.has_min ? bounds.min : default_floor,
				bounds.has_max ? bounds.max : default_ceiling);
		}

		// Where and how one voice's tables are evaluated for one block: its
		// scaled table time, the multiplier the time is scaled by, and the
		// instance's table seed and the voice's index for random values.
		struct VoiceTableClock
		{
			ScaledTime time = 0;
			std::uint32_t multiplier = 1;
			std::uint64_t instance_table_seed = 0;
			std::uint32_t voice_index = 0;
		};

		// Evaluates one voice's tables for one effective tick: an absent table
		// leaves its parameter at its base value, and a table before its first
		// segment, on any pass, sets it to that base value; an accumulate table
		// adds nothing there. `pitch_slide` and
		// `pulse_width_delta` add their value once per effective tick, so their
		// effective rate scales with `tick_multiplier`, and are further clamped
		// by their authored `*_bounds`; `pulse_width_delta`'s `[0, 1]` clamp
		// is `clampAccumulate`'s default when no bound narrows it.
		void
		advanceVoiceTables(VoiceTableState& state, const VoiceProgram& voice, const VoiceTableClock& clock) noexcept
		{
			const VoiceTables& tables = voice.tables;
			const auto evaluate = [&clock](const auto& table, TableSlot slot)
			{
				// Voice `v`'s tables seed as voice `v + 1`; the filter's use 0.
				return evaluateTable(table,
					clock.time,
					clock.multiplier,
					tableSeed(clock.instance_table_seed, clock.voice_index + 1, slot));
			};
			if (tables.waveform.enabled)
				state.waveform_current = evaluate(tables.waveform, TableSlot::waveform).value_or(voice.waveform);
			if (tables.arpeggio.enabled)
				state.arpeggio_offset = evaluate(tables.arpeggio, TableSlot::arpeggio).value_or(0);
			if (tables.pitch_slide.enabled)
			{
				if (const auto value = evaluate(tables.pitch_slide, TableSlot::pitch_slide))
				{
					state.pitch_slide_accum_cents = clampAccumulate(state.pitch_slide_accum_cents + *value,
						tables.pitch_slide_bounds,
						-std::numeric_limits<float>::infinity(),
						std::numeric_limits<float>::infinity());
				}
			}
			if (tables.pitch_offset.enabled)
				state.pitch_offset_cents
					= evaluate(tables.pitch_offset, TableSlot::pitch_offset).value_or(0.0f) * cents_per_semitone;
			if (tables.pulse_width_delta.enabled)
			{
				if (const auto value = evaluate(tables.pulse_width_delta, TableSlot::pulse_width_delta))
				{
					state.pulse_width_current = clampAccumulate(state.pulse_width_current + *value,
						tables.pulse_width_delta_bounds,
						pulse_width_floor,
						pulse_width_ceiling);
				}
			}
			if (tables.pulse_width.enabled)
				state.pulse_width_current
					= evaluate(tables.pulse_width, TableSlot::pulse_width).value_or(voice.pulse_width);
			if (tables.gain.enabled)
				state.gain_current = evaluate(tables.gain, TableSlot::gain).value_or(voice.gain);
			if (tables.gate.enabled)
				state.gate_on = evaluate(tables.gate, TableSlot::gate).value_or(true);
		}

		// Resets `state` to the fresh state a newly-active voice has: every
		// accumulator at its initial value, current values at `voice`'s base
		// parameters, and the gate-table state at its absent-table default
		// (always-true). Used both by `start` for every voice and by
		// `evaluateTick` for a voice deferred by `start_subtick` reaching its
		// activation.
		void resetVoiceTableState(VoiceTableState& state, const VoiceProgram& voice) noexcept
		{
			state = VoiceTableState{};
			state.waveform_current = voice.waveform;
			state.pulse_width_current = voice.pulse_width;
			state.gain_current = voice.gain;
		}

		// Scaled instance time at which an instance onset delay of
		// `onset_delay_base_ticks` has elapsed. The delay
		// stays in base ticks, so onset stays on the base grid, and is
		// 1-indexed: a delay of 0 and a delay of 1 both activate on the first
		// block `evaluateTick` emits, and the only difference between them is
		// where the gate opens: `start`'s base block for 0, the first emitted
		// (grid-positioned) block for 1. A delay of `N` activates on the first
		// block of the Nth base tick.
		[[nodiscard]] constexpr ScaledTime onsetActivationTime(std::uint32_t onset_delay_base_ticks,
			std::uint32_t tick_multiplier) noexcept
		{
			if (onset_delay_base_ticks == 0)
				return 0;
			const ScaledTime blocks_before_onset
				= static_cast<ScaledTime>(onset_delay_base_ticks - 1) * tick_multiplier;
			return blocks_before_onset * subticks_per_base_tick;
		}

		// The semitone a voice plays before cents: the base note plus the seeded
		// variation and the arpeggio offset, summed in 64 bits so a huge value
		// cannot overflow, and clamped to the playable range.
		[[nodiscard]] std::int32_t clampedSemitone(std::int32_t base_semitone,
			std::int64_t pitch_variation_semitones,
			std::int32_t arpeggio_offset) noexcept
		{
			const std::int64_t total_semitones
				= static_cast<std::int64_t>(base_semitone) + pitch_variation_semitones + arpeggio_offset;
			return static_cast<std::int32_t>(std::clamp<std::int64_t>(total_semitones, min_semitone, max_semitone));
		}

		// Assembles one voice's oscillator frequency in hertz from the base
		// pitch, the seeded per-instance variation, the arpeggio offset, and
		// `offset_cents`: the accumulated pitch slide, the `pitch_offset`
		// table, and any external pitch. The arpeggio offset is in semitones
		// from the base pitch, and the variation is already snapped to a
		// `scale` degree. Summed in 64 bits so a huge base note, variation, or
		// `arpeggio` cannot overflow. The result is clamped to Nyquist by the
		// caller.
		[[nodiscard]] float assembleVoiceFrequency(std::int32_t base_semitone,
			std::int64_t pitch_variation_semitones,
			std::int32_t arpeggio_offset,
			std::int32_t base_cents,
			float offset_cents) noexcept
		{
			return frequencyHertz(clampedSemitone(base_semitone, pitch_variation_semitones, arpeggio_offset),
				static_cast<float>(base_cents) + offset_cents);
		}

		// The pitch `assembleVoiceFrequency` turns into hertz for the same
		// arguments, in cents above C-0, for key tracking.
		[[nodiscard]] double assembleVoicePitchCents(std::int32_t base_semitone,
			std::int64_t pitch_variation_semitones,
			std::int32_t arpeggio_offset,
			std::int32_t base_cents,
			float offset_cents) noexcept
		{
			return (static_cast<double>(clampedSemitone(base_semitone, pitch_variation_semitones, arpeggio_offset))
					   * cents_per_semitone)
				+ static_cast<double>(base_cents) + static_cast<double>(offset_cents);
		}

		// The factor key tracking scales the program's cutoff by at a pitch of
		// `pitch_cents` above C-0: `2^(amount * octaves above the reference)`.
		// Exactly 1 for an `amount` of 0, so a program without key tracking
		// keeps its cutoff bit for bit.
		[[nodiscard]] float keyTrackingFactor(const FilterKeyTracking& tracking, double pitch_cents) noexcept
		{
			if (tracking.amount == 0.0f)
				return 1.0f;
			constexpr double cents_per_octave = 1200.0;
			const double reference_cents = (static_cast<double>(tracking.reference_pitch.semitone) * cents_per_semitone)
				+ static_cast<double>(tracking.reference_pitch.cents);
			return static_cast<float>(
				std::exp2(static_cast<double>(tracking.amount) * (pitch_cents - reference_cents) / cents_per_octave));
		}

		// Evaluates one block's gate state: a one-shot program
		// (`has_release_subtick` true) holds the gate on for every block whose
		// time is below `release_subtick`, compared exactly in scaled time; a
		// sustained program takes the consumer's held gate directly.
		[[nodiscard]] bool
		computeGateOn(const GateProgram& gate, ScaledTime block_time, std::uint32_t multiplier, bool gate_held) noexcept
		{
			if (!gate.has_release_subtick)
				return gate_held;
			return block_time < static_cast<ScaledTime>(gate.release_subtick) * multiplier;
		}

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
			float value;
			bool active = false;

			// Applies or resets the value as `change` says, ignoring a
			// non-finite one. Returns whether the override changed.
			bool update(const EnvelopeOverrideChange& change) noexcept
			{
				if ((change.resets & change.flag) != 0)
				{
					active = false;
					return true;
				}
				if ((change.flags & change.flag) != 0 && std::isfinite(change.control))
				{
					value = clampToRange(change.control, change.floor, change.ceiling);
					active = true;
					return true;
				}
				return false;
			}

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
		// A live pitch that glides to each new value in equal steps, one per
		// effective tick, as a C64 player's portamento does once per frame.
		struct PitchGlide
		{
			// The pitch the glide is at, in cents.
			float current = 0.0f;
			// The pitch the glide moves to, and the glide time it was set
			// with. A change of either starts the rest of the glide anew from
			// `current`.
			float target = 0.0f;
			float target_seconds = 0.0f;
			// What each remaining step adds.
			float step = 0.0f;
			std::uint32_t remaining_steps = 0;

			// Starts at `value`, with nothing to glide.
			void reset(float value) noexcept { *this = PitchGlide{.current = value, .target = value}; }

			// Moves one effective tick towards `new_target`, reached over
			// `seconds` at `ticks_per_second`, and returns the pitch. A glide
			// of 0 seconds reaches the target in one step, at once. The last
			// step lands on the target exactly.
			float advance(float new_target, float seconds, float ticks_per_second) noexcept
			{
				if (new_target != target || seconds != target_seconds)
				{
					target = new_target;
					target_seconds = seconds;
					remaining_steps = static_cast<std::uint32_t>(std::max(1L, std::lround(seconds * ticks_per_second)));
					step = (target - current) / static_cast<float>(remaining_steps);
				}
				if (remaining_steps > 0)
				{
					--remaining_steps;
					current = remaining_steps == 0 ? target : current + step;
				}
				return current;
			}
		};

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
			void apply(const VoiceControl& control, bool honour_resets) noexcept
			{
				const std::uint32_t resets = honour_resets ? control.reset_flags : 0;
				if ((resets & VoiceControlFlag::pitch_cents) != 0)
					pitch_cents = 0.0f;
				else if ((control.flags & VoiceControlFlag::pitch_cents) != 0 && std::isfinite(control.pitch_cents))
					pitch_cents = control.pitch_cents;
				if ((resets & VoiceControlFlag::pulse_width) != 0)
					pulse_width_offset = 0.0f;
				else if ((control.flags & VoiceControlFlag::pulse_width) != 0 && std::isfinite(control.pulse_width))
					pulse_width_offset = control.pulse_width;
				if ((resets & VoiceControlFlag::gain_multiplier) != 0)
					gain_multiplier = 1.0f;
				else if ((control.flags & VoiceControlFlag::gain_multiplier) != 0
					&& std::isfinite(control.gain_multiplier))
					gain_multiplier = control.gain_multiplier;
				if ((resets & VoiceControlFlag::waveform) != 0)
					waveform_active = false;
				else if ((control.flags & VoiceControlFlag::waveform) != 0 && isWaveformEnumerator(control.waveform))
				{
					waveform = control.waveform;
					waveform_active = true;
				}
				if ((resets & VoiceControlFlag::bypass_filter) != 0)
					bypass_filter_active = false;
				else if ((control.flags & VoiceControlFlag::bypass_filter) != 0)
				{
					bypass_filter = control.bypass_filter;
					bypass_filter_active = true;
				}
				if ((resets & VoiceControlFlag::gate) != 0)
					gate = true;
				else if ((control.flags & VoiceControlFlag::gate) != 0)
					gate = control.gate;
				if ((resets & VoiceControlFlag::ring_mod) != 0)
					ring_mod = true;
				else if ((control.flags & VoiceControlFlag::ring_mod) != 0)
					ring_mod = control.ring_mod;
				if ((resets & VoiceControlFlag::hard_sync) != 0)
					hard_sync = true;
				else if ((control.flags & VoiceControlFlag::hard_sync) != 0)
					hard_sync = control.hard_sync;
				if ((resets & VoiceControlFlag::pitch_glide_seconds) != 0)
					pitch_glide_active = false;
				else if ((control.flags & VoiceControlFlag::pitch_glide_seconds) != 0
					&& std::isfinite(control.pitch_glide_seconds))
				{
					pitch_glide_seconds = std::clamp(control.pitch_glide_seconds, 0.0f, pitch_glide_seconds_ceiling);
					pitch_glide_active = true;
				}
				const auto changes = [&](std::uint32_t flag, float floor, float ceiling, float value)
				{
					return EnvelopeOverrideChange{.flag = flag,
						.floor = floor,
						.ceiling = ceiling,
						.control = value,
						.flags = control.flags,
						.resets = resets};
				};
				const std::array<bool, 4> changed{attack.update(changes(VoiceControlFlag::attack_seconds,
													  attack_seconds_floor,
													  attack_seconds_ceiling,
													  control.envelope.attack_seconds)),
					decay.update(changes(VoiceControlFlag::decay_seconds,
						fall_seconds_floor,
						fall_seconds_ceiling,
						control.envelope.decay_seconds)),
					sustain.update(changes(VoiceControlFlag::sustain_level,
						sustain_level_floor,
						sustain_level_ceiling,
						control.envelope.sustain_level)),
					release.update(changes(VoiceControlFlag::release_seconds,
						fall_seconds_floor,
						fall_seconds_ceiling,
						control.envelope.release_seconds))};
				if (std::ranges::any_of(changed, [](bool field_changed) { return field_changed; }))
					envelope_dirty = true;
			}

			// The voice's envelope, given its authored one: each field is the
			// override if there is one, and either way clamped to the legal
			// range like an authored value.
			[[nodiscard]] EnvelopeSpec envelopeOr(const EnvelopeSpec& authored) const noexcept
			{
				return EnvelopeSpec{.attack_seconds
					= attack.valueOr(authored.attack_seconds, attack_seconds_floor, attack_seconds_ceiling),
					.decay_seconds = decay.valueOr(authored.decay_seconds, fall_seconds_floor, fall_seconds_ceiling),
					.sustain_level
					= sustain.valueOr(authored.sustain_level, sustain_level_floor, sustain_level_ceiling),
					.release_seconds
					= release.valueOr(authored.release_seconds, fall_seconds_floor, fall_seconds_ceiling)};
			}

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
		};

		// Writes one voice's evaluated parameters into `voice_block` with
		// `lfos` and `external` applied on top, clamping frequency, pulse width
		// and gain to their runtime ranges. `frequency` already includes the
		// LFO's and the external pitch.
		void writeVoiceBlock(VoiceParameters& voice_block,
			const VoiceTableState& state,
			const VoiceLfoValues& lfos,
			const ExternalVoiceControl& external,
			float frequency,
			float nyquist,
			bool gate_on) noexcept
		{
			voice_block.waveform = external.waveformOr(state.waveform_current);
			voice_block.frequency_hz = clampToRange(frequency, frequency_hz_floor, nyquist);
			voice_block.pulse_width
				= clampToRange(state.pulse_width_current + lfos.pulse_width + external.pulse_width_offset,
					pulse_width_floor,
					pulse_width_ceiling);
			voice_block.gain = clampToRange(state.gain_current * lfos.gain_factor * external.gain_multiplier,
				gain_floor,
				gain_ceiling);
			voice_block.gate_on = gate_on;
		}

		// Applied to every emitted block, after the grit stage, and to the base
		// block `start` applies.
		void clampParameterBlock(ParameterBlock& block, float nyquist, float cutoff_ceiling) noexcept
		{
			block.cutoff_hz = clampToRange(block.cutoff_hz, cutoff_hz_floor, cutoff_ceiling);
			block.resonance_q = clampToRange(block.resonance_q, resonance_q_floor, resonance_q_ceiling);
			block.output_gain = clampToRange(block.output_gain, gain_floor, gain_ceiling);
			for (VoiceParameters& voice_block : std::span<VoiceParameters>(block.voices.data(), block.voice_count))
			{
				voice_block.waveform = sanitizeWaveform(voice_block.waveform);
				voice_block.frequency_hz = clampToRange(voice_block.frequency_hz, frequency_hz_floor, nyquist);
				voice_block.pulse_width = clampToRange(voice_block.pulse_width, pulse_width_floor, pulse_width_ceiling);
				voice_block.gain = clampToRange(voice_block.gain, gain_floor, gain_ceiling);
			}
		}
	}

	struct Synth::Impl
	{
		// Control-side-only per-slot state. `render` never reads or writes any
		// of it.
		// Split from render-side state and the shared `SlotState`.
		struct ControlSlotState
		{
			// Non-owning; see `Synth::start`.
			const SoundProgram* program = nullptr;
			std::uint32_t reserved_voices = 0;
			// Blocks emitted so far; sets table timing and one-shot release.
			std::uint64_t blocks_emitted = 0;
			// Base ticks this instance's onset is withheld for so it
			// lands on the base control grid, set by `start` and converted into
			// scaled time by `onsetActivationTime`. Zero for an instance that
			// gated on at `start`.
			std::uint32_t onset_delay_base_ticks = 0;
			// Consumer-held gate state for a sustained program
			// (`gate.has_release_subtick` false), set through `Synth::setGate`.
			// Ignored by a one-shot program.
			bool gate_held = true;
			// Seeded per-instance pitch variation, fixed for the instance's
			// whole life.
			std::int64_t pitch_variation_semitones = 0;
			// Table and accumulator state, owned by the evaluator
			// rather than the chip instance, which owns no table state.
			std::array<VoiceTableState, max_voices_per_instance> voice_table_state;
			FilterTableState filter_table_state;
			// Seed of every random table value this instance draws, derived
			// from `instance_seed` by `start`, so a given seed always reproduces
			// the same sound. Each draw
			// is a pure function of this seed, the table, the value and the
			// pass, so no generator state persists between blocks.
			std::uint64_t table_seed = 0;
			// Authored chip gain times the latest `gain_multiplier`,
			// unclamped. Every block is clamped, `start`'s base block
			// included.
			float chip_output_gain = 1.0f;
			// External per-tick pitch offset in cents, set through `start`
			// or `Synth::updateControlParams` and added to the authored base
			// pitch (base cents plus the accumulated pitch slide) by
			// `evaluateTick`. Zero leaves the authored pitch unchanged.
			float external_pitch_cents = 0.0f;
			// Replaces the program's `SoundProgram::pitch_glide_seconds` while
			// `external_pitch_glide_active` is true.
			float external_pitch_glide_seconds = 0.0f;
			bool external_pitch_glide_active = false;
			// The glides of `external_pitch_cents` and of each voice's
			// `ExternalVoiceControl::pitch_cents`, which `evaluateTick` adds
			// to the pitch. `start` puts them at their targets.
			PitchGlide shared_pitch_glide;
			std::array<PitchGlide, max_voices_per_instance> voice_pitch_glides{};
			// External per-tick filter cutoff override in hertz, set
			// through `start` or `Synth::updateControlParams`. Meaningful
			// only when `external_cutoff_active` is true.
			float external_cutoff_hz = 0.0f;
			// Whether `external_cutoff_hz` replaces the authored cutoff
			// value `evaluateTick` derives. A flagged `cutoff_hz` sets this
			// true, including a flagged zero: the field's "not overridden"
			// state is this flag, not a sentinel on `external_cutoff_hz`.
			bool external_cutoff_active = false;
			// External filter resonance override, set through `start` or
			// `Synth::updateControlParams`. Meaningful only when
			// `external_resonance_active` is true.
			float external_resonance_q = 0.0f;
			bool external_resonance_active = false;
			// External filter modes override, set through `start` or
			// `Synth::updateControlParams`. Meaningful only when
			// `external_filter_modes_active` is true.
			FilterModeSet external_filter_modes;
			bool external_filter_modes_active = false;
			// External control of each voice, set through `start` or
			// `Synth::updateControlParams`.
			std::array<ExternalVoiceControl, max_voices_per_instance> external_voices{};

			// Restores every external control to its authored state. `start`
			// calls it for a reused slot, whose previous instance's controls
			// would otherwise carry over. Requires `program`.
			void resetExternalControls() noexcept
			{
				chip_output_gain = program->output_gain;
				external_pitch_cents = 0.0f;
				external_pitch_glide_seconds = 0.0f;
				external_pitch_glide_active = false;
				external_cutoff_hz = 0.0f;
				external_cutoff_active = false;
				external_resonance_q = 0.0f;
				external_resonance_active = false;
				external_filter_modes = FilterModeSet{};
				external_filter_modes_active = false;
				external_voices = {};
			}

			// Applies `params`'s flagged fields, ignoring a non-finite value
			// rather than storing it. With `honour_resets`, a field named in
			// `reset_flags` is restored instead, even if also flagged; `start`
			// passes false, as a fresh instance is already in its authored
			// state. Requires `program`.
			// Every voice index is below the voice count of `program`, which `start`
			// keeps within `max_voices_per_instance`, so `at()` cannot fail.
			// NOLINTNEXTLINE(bugprone-exception-escape): see above.
			void applyControlParams(const ControlParams& params, bool honour_resets) noexcept
			{
				const std::uint32_t resets = honour_resets ? params.reset_flags : 0;
				if ((resets & ControlFlag::pitch_cents) != 0)
					external_pitch_cents = 0.0f;
				else if ((params.flags & ControlFlag::pitch_cents) != 0 && std::isfinite(params.pitch_cents))
					external_pitch_cents = params.pitch_cents;
				if ((resets & ControlFlag::pitch_glide_seconds) != 0)
					external_pitch_glide_active = false;
				else if ((params.flags & ControlFlag::pitch_glide_seconds) != 0
					&& std::isfinite(params.pitch_glide_seconds))
				{
					external_pitch_glide_seconds
						= std::clamp(params.pitch_glide_seconds, 0.0f, pitch_glide_seconds_ceiling);
					external_pitch_glide_active = true;
				}
				if ((resets & ControlFlag::cutoff_hz) != 0)
				{
					external_cutoff_hz = 0.0f;
					external_cutoff_active = false;
				}
				else if ((params.flags & ControlFlag::cutoff_hz) != 0 && std::isfinite(params.cutoff_hz))
				{
					external_cutoff_hz = params.cutoff_hz;
					external_cutoff_active = true;
				}
				// The gain multiplier folds into the chip output gain rather
				// than compounding on top of the previous value: the authored
				// gain is re-scaled fresh from this call's multiplier. A reset
				// re-reads the authored gain directly, since no separate
				// "current multiplier" is retained to invert.
				if ((resets & ControlFlag::gain_multiplier) != 0)
					chip_output_gain = program->output_gain;
				else if ((params.flags & ControlFlag::gain_multiplier) != 0 && std::isfinite(params.gain_multiplier))
					chip_output_gain = program->output_gain * params.gain_multiplier;
				if ((resets & ControlFlag::resonance_q) != 0)
				{
					external_resonance_q = 0.0f;
					external_resonance_active = false;
				}
				else if ((params.flags & ControlFlag::resonance_q) != 0 && std::isfinite(params.resonance_q))
				{
					external_resonance_q = params.resonance_q;
					external_resonance_active = true;
				}
				if ((resets & ControlFlag::filter_modes) != 0)
				{
					external_filter_modes = FilterModeSet{};
					external_filter_modes_active = false;
				}
				else if ((params.flags & ControlFlag::filter_modes) != 0)
				{
					external_filter_modes = params.filter_modes;
					external_filter_modes_active = true;
				}
				// `start` rejects a program with more voices than
				// `max_voices_per_instance`, so every index here is in range
				// of both arrays. Entries past `voice_count` are ignored.
				std::uint32_t v = 0;
				for (const VoiceControl& voice :
					std::span<const VoiceControl>(params.voices.data(), program->voice_count))
				{
					external_voices.at(v).apply(voice, honour_resets);
					++v;
				}
			}

			// Replaces `block`'s evaluated shared filter values with the
			// active external overrides, before the grit stage and the clamp.
			void applyFilterOverrides(ParameterBlock& block) const noexcept
			{
				if (external_cutoff_active)
					block.cutoff_hz = external_cutoff_hz;
				if (external_resonance_active)
					block.resonance_q = external_resonance_q;
				if (external_filter_modes_active)
					block.filter_modes = external_filter_modes;
			}
		};

		// Render-side state. The control side writes it only in construction
		// and `configure`, with no `render` running, and in `start`, after
		// `render` has retired the slot and before publishing `generation`.
		struct RenderSlotState
		{
			UniquePtr<BlockRenderer> renderer;
			ParameterBlock current_block;
			std::array<float, sub_block_frame_count> staging{};
		};

		// Atomics shared by the control and render sides. `start` reuses a
		// freed slot only once `retired_generation` equals `generation`,
		// proving `render` has let go of it. `configure` also writes
		// `retired_generation`, safe only because `render` is stopped.
		struct SlotState
		{
			// Written by the control side. Odd = claimed, even = free; 0 is
			// never issued, as it marks a null handle.
			std::atomic<std::uint32_t> generation = 0;

			// Written by `render` and `configure`: the free generation last
			// acknowledged.
			std::atomic<std::uint32_t> retired_generation = 0;

			// Written by `render`: the generation that completed. Stays set
			// even if the gate reopens.
			std::atomic<std::uint32_t> completed_generation = 0;

			// Written by `start` and `evaluateTick`, read by `render`: the
			// chip-wide gate before per-voice `gate` tables apply. `render`
			// latches completion only while it is false, since a `gate` table
			// can silence every envelope between retriggers.
			std::atomic<bool> chip_gate_open = true;
			// Written by `start` and `evaluateTick`, read by `render`: whether
			// any emitted block gates a voice on. If none has, `render` does
			// not wait for `gate_opened`.
			std::atomic<bool> gate_emitted = false;
			// Written by `start` and `applyBlock`, read by `render`: whether a
			// gated-on block has reached the renderer. If a gate-on was
			// emitted, `render` waits for this, so a short one-shot is not
			// reclaimed before it sounds.
			std::atomic<bool> gate_opened = false;
		};

		std::uint32_t sample_rate_hz = 0;
		std::uint32_t oversampling_factor = default_oversampling_factor;
		ParameterStage staged_parameters;
		float grit_scale = 1.0f;
		Mixer* mixer = nullptr;
		SumToMonoMixer default_mixer;
		OutputStage output_stage;
		std::vector<ControlSlotState, Allocator<ControlSlotState>> control_slots;
		std::vector<RenderSlotState, Allocator<RenderSlotState>> render_slots;
		std::vector<SlotState, Allocator<SlotState>> slot_states;
		std::uint32_t available_voices = 0;

		explicit Impl(std::uint32_t max_chip_instances, std::uint32_t max_voices, const AllocatorRef& allocator)
			: output_stage(allocator)
			, control_slots(max_chip_instances, Allocator<ControlSlotState>(allocator))
			, render_slots(max_chip_instances, Allocator<RenderSlotState>(allocator))
			, slot_states(max_chip_instances, Allocator<SlotState>(allocator))
			, available_voices(max_voices)
		{
			output_stage.reset(default_mixer.getChannelCount());
			for (RenderSlotState& slot : render_slots)
				slot.renderer = makeUnique<BlockRenderer>(allocator,
					default_render_sample_rate_hz,
					default_oversampling_factor,
					allocator);
		}

		// Returns true when `instance` names a live slot: in range and
		// matching generation. Equality alone implies claimed, since only
		// odd values are ever minted as a handle's generation. Control
		// side.
		// `at()` runs only after the slot is checked against the size.
		// NOLINTNEXTLINE(bugprone-exception-escape): see above.
		[[nodiscard]] bool isLive(ChipInstanceHandle instance) const noexcept
		{
			if (instance.isNull())
				return false;
			if (instance.getSlot().get() >= slot_states.size())
				return false;
			const SlotState& state = slot_states.at(instance.getSlot().get());
			return state.generation.load() == instance.getGeneration();
		}
	};

	Synth::Synth(std::uint32_t max_chip_instances, std::uint32_t max_voices, const AllocatorRef& allocator)
		: impl_(makeUnique<Impl>(allocator, max_chip_instances, max_voices, allocator))
	{
	}

	Synth::~Synth() = default;

	void Synth::configure(std::uint32_t sample_rate_hz) { configure(sample_rate_hz, default_oversampling_factor); }

	void Synth::configure(std::uint32_t sample_rate_hz, std::uint32_t oversampling_factor)
	{
		// Discards every instance. Writing render-owned state here is safe
		// only because the consumer stops `render` first.
		for (std::size_t s = 0; s < impl_->control_slots.size(); ++s)
		{
			Impl::ControlSlotState& control = impl_->control_slots.at(s);
			Impl::SlotState& state = impl_->slot_states.at(s);
			if (state.generation.load() % 2 == 1)
			{
				state.generation.fetch_add(1);
				control.program = nullptr;
				control.voice_table_state = {};
				control.filter_table_state = {};
				impl_->available_voices += control.reserved_voices;
				control.reserved_voices = 0;
			}
			state.retired_generation.store(state.generation.load());
			impl_->render_slots.at(s).renderer->reconfigure(sample_rate_hz, oversampling_factor);
		}
		impl_->output_stage.configure(sample_rate_hz);
		impl_->sample_rate_hz = sample_rate_hz;
		impl_->oversampling_factor = oversampling_factor;
	}

	ParameterSetResult Synth::setParameter(SynthParameter key, double value) noexcept
	{
		return impl_->staged_parameters.set(key, value);
	}

	ParameterF64Result Synth::getParameter(SynthParameter key) const noexcept
	{
		return getParameterF64(ParameterValues{.sample_rate_hz = impl_->sample_rate_hz,
								   .oversampling_factor = impl_->oversampling_factor,
								   .output_stage = impl_->output_stage.getMode()},
			key);
	}

	std::optional<ParameterFailure> Synth::takeParameterFailure() noexcept
	{
		return impl_->staged_parameters.takeFailure();
	}

	void Synth::clearStagedParameters() noexcept { impl_->staged_parameters.clear(); }

	std::expected<void, ParameterFailure> Synth::applyParameters(bool force)
	{
		const ParameterValues applied{.sample_rate_hz = impl_->sample_rate_hz,
			.oversampling_factor = impl_->oversampling_factor,
			.output_stage = impl_->output_stage.getMode()};
		const ParameterValues values = impl_->staged_parameters.over(applied);
		impl_->staged_parameters.clear();
		if (values.sample_rate_hz == 0)
			return std::unexpected(
				ParameterFailure{.error = ParameterError::not_set, .key = SynthParameter::sample_rate_hz});
		// Only the rate and the oversampling factor reconfigure, which discards
		// every instance. The output stage switches without stopping sounds.
		if (force || values.sample_rate_hz != applied.sample_rate_hz
			|| values.oversampling_factor != applied.oversampling_factor)
			configure(values.sample_rate_hz, values.oversampling_factor);
		if (force || values.output_stage != applied.output_stage)
			impl_->output_stage.setMode(values.output_stage);
		return {};
	}

	void Synth::setGritScale(float scale) noexcept
	{
		// `std::clamp` passes NaN through, so a non-finite scale becomes 0.
		impl_->grit_scale = std::isfinite(scale) ? std::clamp(scale, 0.0f, 1.0f) : 0.0f;
	}

	void Synth::reserveOutputStage(std::uint32_t channel_count) { impl_->output_stage.reserve(channel_count); }

	void Synth::setMixer(Mixer& mixer, std::uint32_t channel_count) noexcept
	{
		impl_->mixer = &mixer;
		impl_->output_stage.reset(channel_count);
	}

	// Every slot index is below the size of the slot arrays, which all have
	// one size, and every voice index is below the voice count that the checks
	// at the top accept, so `at()` cannot fail.
	// NOLINTNEXTLINE(bugprone-exception-escape): see above.
	std::expected<ChipInstanceHandle, StartError> Synth::start(const SoundProgram& program,
		std::uint64_t instance_seed,
		std::uint32_t onset_delay_base_ticks,
		ControlParams params) noexcept
	{
		// `hasInvalidTable` checks the effective-tick length of a `step` value
		// against the multiplier, so the multiplier is checked before it.
		if (hasInvalidVoiceCount(program) || hasOutOfRangeTickMultiplier(program) || hasInvalidTable(program)
			|| hasOutOfRangeBitDepths(program) || hasInvalidAccumulateBounds(program)
			|| hasInvalidRoutingSource(program) || hasInvalidKeyTracking(program) || hasInvalidLfo(program)
			|| hasInvalidPitchGlide(program))
			return std::unexpected(StartError::invalid_program);

		// Slots are checked before voices, so `chip_instances_exhausted` wins
		// when both are short.
		std::size_t free_index = impl_->control_slots.size();
		for (std::size_t s = 0; s < impl_->slot_states.size(); ++s)
		{
			const Impl::SlotState& candidate = impl_->slot_states.at(s);
			const std::uint32_t candidate_generation = candidate.generation.load();
			// Free requires generation to be even (no live claim) AND
			// render to have itself acknowledged that release: without the
			// second check, `render` might still be mid-flight on this
			// slot's previous instance.
			if (candidate_generation % 2 == 0 && candidate.retired_generation.load() == candidate_generation)
			{
				free_index = s;
				break;
			}
		}
		if (free_index == impl_->control_slots.size())
			return std::unexpected(StartError::chip_instances_exhausted);

		if (program.voice_count > impl_->available_voices)
			return std::unexpected(StartError::voices_exhausted);

		Impl::ControlSlotState& control = impl_->control_slots.at(free_index);
		Impl::RenderSlotState& render_slot = impl_->render_slots.at(free_index);
		Impl::SlotState& state = impl_->slot_states.at(free_index);

		control.program = &program;
		control.reserved_voices = program.voice_count;
		impl_->available_voices -= control.reserved_voices;
		control.blocks_emitted = 0;
		control.onset_delay_base_ticks = onset_delay_base_ticks;
		control.gate_held = true;
		state.chip_gate_open.store(true);
		state.gate_emitted.store(false);
		state.gate_opened.store(false);
		// A null `scale` is empty whatever `scale_count` says.
		const std::span<const std::int32_t> scale(program.scale, program.scale == nullptr ? 0 : program.scale_count);
		control.pitch_variation_semitones = seededPitchVariationSemitones(scale, instance_seed);
		// Every random table value draw of this instance's whole life is
		// seeded from this, so a given seed always reproduces the same sound.
		control.table_seed = instance_seed ^ table_random_seed_salt;
		// Reset for a reused slot: a stale external control from the previous
		// instance would otherwise shift this fresh instance's pitch or
		// cutoff until `updateControlParams` runs again. `params`'s flagged
		// and finite fields are then applied, before the base block is
		// written, so the first evaluated block already carries them.
		control.resetExternalControls();
		control.applyControlParams(params, false);
		// The pitch given to `start` applies at once: only later changes glide.
		control.shared_pitch_glide.reset(control.external_pitch_cents);
		for (std::uint32_t v = 0; v < max_voices_per_instance; ++v)
			control.voice_pitch_glides.at(v).reset(control.external_voices.at(v).pitch_cents);

		// Resets for slot reuse.
		render_slot.renderer->resetState();
		render_slot.renderer->setSidRingMod(program.grit.enable_sid_ring_mod);

		// The base block tracks the base pitch with the initial live pitch,
		// and for a voice source that voice's initial live pitch too, as its
		// tables have not run yet.
		const FilterKeyTracking& key_tracking = program.filter.key_tracking;
		const float tracked_offset_cents = control.external_pitch_cents
			+ (key_tracking.source == KeyTrackingSource::voice
					? control.external_voices.at(key_tracking.voice).pitch_cents
					: 0.0f);
		ParameterBlock base_block;
		base_block.filter_modes = program.filter.modes;
		base_block.cutoff_hz = program.filter.cutoff_hz
			* keyTrackingFactor(key_tracking,
				assembleVoicePitchCents(program.base_pitch.semitone,
					control.pitch_variation_semitones,
					0,
					program.base_pitch.cents,
					tracked_offset_cents));
		base_block.resonance_q = program.filter.resonance_q;
		// The base block carries the initial external controls too, so a
		// render before the first evaluated block already uses them.
		control.applyFilterOverrides(base_block);
		base_block.output_gain = control.chip_output_gain;
		base_block.voice_count = program.voice_count;
		const std::span<VoiceParameters> base_voices(base_block.voices.data(), program.voice_count);
		std::uint32_t i = 0;
		for (const VoiceProgram& voice : std::span<const VoiceProgram>(program.voices, program.voice_count))
		{
			VoiceParameters& base_voice = base_voices.subspan(i, 1).front();
			const ExternalVoiceControl& external = control.external_voices.at(i);
			base_voice.waveform = external.waveformOr(voice.waveform);
			base_voice.frequency_hz = assembleVoiceFrequency(program.base_pitch.semitone,
				control.pitch_variation_semitones,
				0,
				program.base_pitch.cents,
				control.external_pitch_cents + external.pitch_cents);
			base_voice.pulse_width = voice.pulse_width + external.pulse_width_offset;
			base_voice.gain = voice.gain * external.gain_multiplier;
			base_voice.bypass_filter = external.bypassFilterOr(voice.bypass_filter);
			base_voice.ring_mod_on = external.ring_mod;
			base_voice.hard_sync_on = external.hard_sync;
			// Every voice gates on at start and renders from its program base
			// values until a block replaces them, except a voice whose
			// `start_subtick` is nonzero, which instead holds inactive (gated
			// off) until `evaluateTick` reaches that time, and except an
			// instance started with a nonzero onset delay, whose every voice
			// holds inactive until `evaluateTick` reaches the delayed tick, so
			// onset lands on the base control grid.
			base_voice.gate_on = voice.start_subtick == 0 && onset_delay_base_ticks == 0 && external.gate;
			// The base block does not carry the envelope, so `start` sets it,
			// with the initial external controls applied and the values clamped.
			// The behavior comes first, as the rates depend on it.
			render_slot.renderer->setVoiceEnvelopeBehavior(i, envelopeBehavior(program.grit));
			const EnvelopeSpec envelope = external.envelopeOr(voice.envelope);
			render_slot.renderer->setVoiceEnvelopeSeconds(i,
				envelope.attack_seconds,
				envelope.decay_seconds,
				envelope.release_seconds,
				envelope.sustain_level);
			// Every LFSR is seeded per chip instance, deterministically: every
			// voice of this instance shares `instance_seed`.
			render_slot.renderer->seedVoiceNoise(i, instance_seed);

			// Applies ring-mod/hard-sync routing before the
			// instance's first `evaluateTick`, so every render of the instance,
			// including those from its base values, is routed.
			// `resetState` above already cleared any previous instance's
			// routing, so an absent source here correctly stays unrouted.
			if (voice.has_ring_mod_source)
				render_slot.renderer->setRingModSource(i, voice.ring_mod_source);
			if (voice.has_hard_sync_source)
				render_slot.renderer->setHardSyncSource(i, voice.hard_sync_source);

			// Seed the table evaluator's per-voice state from the program's
			// base values, so an absent table leaves its parameter at that
			// value for the whole sound rather than acting as a table of zeros.
			resetVoiceTableState(control.voice_table_state.at(i), voice);
			++i;
		}
		control.filter_table_state = FilterTableState{};
		control.filter_table_state.cutoff_current = program.filter.cutoff_hz;
		control.filter_table_state.resonance_current = program.filter.resonance_q;

		// Before the first `configure` there is no sample rate, and the
		// renderer runs at its default one.
		const std::uint32_t block_rate_hz
			= impl_->sample_rate_hz != 0 ? impl_->sample_rate_hz : default_render_sample_rate_hz;
		clampParameterBlock(base_block, nyquistFrequency(block_rate_hz), cutoffCeiling(block_rate_hz));

		render_slot.current_block = base_block;
		render_slot.renderer->applyBaseBlock(base_block);
		render_slot.renderer->setFilterSaturation(
			clampToRange(program.filter.saturation, saturation_floor, saturation_ceiling));

		// A base block that gates a voice on both emits and delivers that
		// gate in one step, since `applyBaseBlock` above is the delivery.
		const bool base_block_gates_on
			= std::ranges::any_of(std::span<const VoiceParameters>(base_block.voices.data(), base_block.voice_count),
				[](const VoiceParameters& voice) { return voice.gate_on; });
		state.gate_emitted.store(base_block_gates_on);
		state.gate_opened.store(base_block_gates_on);

		// Everything render-visible for this slot is written above this
		// line; the `generation` publish below is what makes it visible to
		// `render`, which loads it before touching any slot field.
		// Publish LAST: the returned handle uses the POST-increment (odd) value.
		const std::uint32_t new_generation = state.generation.fetch_add(1) + 1;
		return ChipInstanceHandle(static_cast<std::uint32_t>(free_index), new_generation);
	}

	// `isLive` has checked the slot of `instance`, so `at()` cannot fail.
	// NOLINTNEXTLINE(bugprone-exception-escape): see above.
	bool Synth::isComplete(ChipInstanceHandle instance) const noexcept
	{
		if (!impl_->isLive(instance))
			return true;
		return impl_->slot_states.at(instance.getSlot().get()).completed_generation.load() == instance.getGeneration();
	}

	// `isLive` has checked the slot of `instance`, so `at()` cannot fail.
	// NOLINTNEXTLINE(bugprone-exception-escape): see above.
	void Synth::release(ChipInstanceHandle instance) noexcept
	{
		if (!impl_->isLive(instance))
			return;
		Impl::ControlSlotState& control = impl_->control_slots.at(instance.getSlot().get());
		Impl::SlotState& state = impl_->slot_states.at(instance.getSlot().get());

		state.generation.fetch_add(1);  // invalidate the handle (now even)

		control.program = nullptr;  // no reference counting; just clears the pointer
		control.voice_table_state = {};
		control.filter_table_state = {};
		impl_->available_voices += control.reserved_voices;
		control.reserved_voices = 0;

		// Deliberately does NOT touch render_slots[instance.getSlot().get()] and does
		// NOT touch retired_generation. The slot becomes reusable only once
		// render itself observes and publishes retired_generation ==
		// generation, or a subsequent configure unconditionally resyncs
		// it, so `start` never reclaims a slot `render` may still be
		// mid-flight on.
	}

	// `isLive` has checked the slot of `instance`, so `at()` cannot fail.
	// NOLINTNEXTLINE(bugprone-exception-escape): see above.
	void Synth::setGate(ChipInstanceHandle instance, bool gate_on) noexcept
	{
		if (!impl_->isLive(instance))
			return;
		Impl::ControlSlotState& control = impl_->control_slots.at(instance.getSlot().get());
		// No effect on a one-shot instance, whose gate is driven by
		// the block time against `gate.release_subtick` instead.
		if (control.program->gate.has_release_subtick)
			return;
		control.gate_held = gate_on;
	}

	// `isLive` has checked the slot of `instance`, so `at()` cannot fail.
	// NOLINTNEXTLINE(bugprone-exception-escape): see above.
	void Synth::updateControlParams(ChipInstanceHandle instance, ControlParams params) noexcept
	{
		if (!impl_->isLive(instance))
			return;
		impl_->control_slots.at(instance.getSlot().get()).applyControlParams(params, true);
	}

	// `isLive` has checked the slot of `instance`, so `at()` cannot fail.
	// NOLINTNEXTLINE(bugprone-exception-escape): see above.
	std::uint32_t Synth::getBlocksPerBaseTick(ChipInstanceHandle instance) const noexcept
	{
		if (!impl_->isLive(instance))
			return 0;
		return impl_->control_slots.at(instance.getSlot().get()).program->grit.tick_multiplier;
	}

	// `isLive` has checked the slot of `instance`, and every voice index is
	// below the voice count that `start` accepted, so `at()` cannot fail.
	// NOLINTNEXTLINE(bugprone-exception-escape): see above.
	std::uint32_t Synth::evaluateTick(ChipInstanceHandle instance,
		std::span<ParameterBlock> blocks,
		std::span<TickSubBlockSpan> sub_block_spans) noexcept
	{
		if (!impl_->isLive(instance))
			return 0;
		// `sample_rate_hz` is zero until the consumer's first `configure` call
		// (Impl's construction default). `nyquist` and `cutoff_ceiling` derive
		// from it, so no valid parameters can be computed before the sample
		// rate is known, and no blocks are emitted for this call.
		if (impl_->sample_rate_hz == 0)
			return 0;
		Impl::ControlSlotState& slot = impl_->control_slots.at(instance.getSlot().get());
		Impl::SlotState& slot_state = impl_->slot_states.at(instance.getSlot().get());
		const SoundProgram& program = *slot.program;
		const std::uint32_t multiplier = program.grit.tick_multiplier;
		const std::uint32_t count = std::min(multiplier, static_cast<std::uint32_t>(blocks.size()));
		// The rate a live pitch glides at, one step per effective tick.
		const auto ticks_per_second = static_cast<float>(control_grid_base_rate_hz * multiplier);
		const float nyquist = nyquistFrequency(impl_->sample_rate_hz);
		const float cutoff_ceiling = cutoffCeiling(impl_->sample_rate_hz);

		// Every block of this call is evaluated at its own time: block `n`,
		// counting every block emitted for the instance, sits at scaled time
		// `n * subticks_per_base_tick`. `blocks_emitted` advances by
		// `count`, so a short `blocks` span cannot decouple gate timing from
		// table position, and a call whose blocks straddle `release_subtick`
		// gates the early blocks on and the later ones off.
		const std::uint64_t blocks_before = slot.blocks_emitted;
		slot.blocks_emitted += count;

		// Scaled time at which this instance's onset delay elapses. Zero for an instance that gated on at `start`.
		const ScaledTime onset_time = onsetActivationTime(slot.onset_delay_base_ticks, multiplier);

		// Only constructed to fill `sub_block_spans` below; unused work when
		// the caller passes none.
		const ControlGrid grid{.sample_rate_hz = impl_->sample_rate_hz};

		auto sub_block_it = sub_block_spans.begin();
		const auto sub_block_end = sub_block_spans.end();
		bool chip_gate_on = false;
		for (std::uint32_t t = 0; ParameterBlock& block : blocks.first(count))
		{
			block = ParameterBlock{};
			block.target = instance;
			block.voice_count = program.voice_count;

			const ScaledTime block_time = (blocks_before + t) * subticks_per_base_tick;

			// Per-block, not per-voice: computed once here rather than
			// inside the voice loop below, since every voice in a block
			// shares the same chip-wide gate state.
			chip_gate_on = computeGateOn(program.gate, block_time, multiplier, slot.gate_held);
			// The live pitches glide once per effective tick, in every
			// block.
			const float shared_pitch_cents = slot.shared_pitch_glide.advance(slot.external_pitch_cents,
				slot.external_pitch_glide_active ? slot.external_pitch_glide_seconds : program.pitch_glide_seconds,
				ticks_per_second);

			// The pitch key tracking follows in this block: the sound's base
			// pitch with its live pitch, unless the voice loop below replaces
			// it with the tracked voice's pitch.
			const FilterKeyTracking& key_tracking = program.filter.key_tracking;
			double tracked_pitch_cents = assembleVoicePitchCents(program.base_pitch.semitone,
				slot.pitch_variation_semitones,
				0,
				program.base_pitch.cents,
				shared_pitch_cents);

			const std::span<const VoiceProgram> voices(program.voices, program.voice_count);
			const std::span<VoiceParameters> block_voices(block.voices.data(), block.voice_count);
			for (std::uint32_t v = 0; v < block.voice_count; ++v)
			{
				const VoiceProgram& voice = voices.subspan(v, 1).front();
				VoiceTableState& state = slot.voice_table_state.at(v);

				// A voice holds inactive (gated off, no table evaluated)
				// until the later of its own `start_subtick` and the instance
				// onset. Neither is silently
				// dropped. On its first active block its state resets to fresh
				// base values, exactly as `start` establishes for a voice active
				// from the first block, and its table time starts counting from
				// that later time: `start_subtick` is its tables' origin, and an
				// onset delay defers the whole voice, tables included.
				const ScaledTime activation_time
					= std::max(static_cast<ScaledTime>(voice.start_subtick) * multiplier, onset_time);
				const bool voice_active = block_time >= activation_time;
				if (voice_active && !state.active)
				{
					resetVoiceTableState(state, voice);
					state.active = true;
					state.table_origin = activation_time;
				}
				VoiceLfoValues lfo_values;
				if (voice_active)
				{
					advanceVoiceTables(state,
						voice,
						VoiceTableClock{.time = block_time - state.table_origin,
							.multiplier = multiplier,
							.instance_table_seed = slot.table_seed,
							.voice_index = v});
					lfo_values = evaluateVoiceLfos(voice.lfos,
						block_time - state.table_origin,
						multiplier,
						slot.table_seed,
						v);
				}

				const ExternalVoiceControl& external = slot.external_voices.at(v);
				const float voice_pitch_cents = slot.voice_pitch_glides.at(v).advance(external.pitch_cents,
					external.pitch_glide_active ? external.pitch_glide_seconds : voice.pitch_glide_seconds,
					ticks_per_second);
				const float offset_cents = state.pitch_slide_accum_cents + shared_pitch_cents
					+ state.pitch_offset_cents + lfo_values.pitch_cents + voice_pitch_cents;
				const float frequency = assembleVoiceFrequency(program.base_pitch.semitone,
					slot.pitch_variation_semitones,
					state.arpeggio_offset,
					program.base_pitch.cents,
					offset_cents);
				if (key_tracking.source == KeyTrackingSource::voice && key_tracking.voice == v)
				{
					tracked_pitch_cents = assembleVoicePitchCents(program.base_pitch.semitone,
						slot.pitch_variation_semitones,
						state.arpeggio_offset,
						program.base_pitch.cents,
						offset_cents);
				}
				const bool gate_on = voice_active && chip_gate_on && state.gate_on && external.gate;

				VoiceParameters& block_voice = block_voices.subspan(v, 1).front();
				writeVoiceBlock(block_voice, state, lfo_values, external, frequency, nyquist, gate_on);
				block_voice.bypass_filter = external.bypassFilterOr(voice.bypass_filter);
				block_voice.ring_mod_on = external.ring_mod;
				block_voice.hard_sync_on = external.hard_sync;
				// A changed envelope goes out on every block of the call, so a
				// consumer that applies only the last block due in a sub-block
				// still applies it. The renderer keeps it until the next change,
				// and setting the same envelope again changes nothing.
				if (external.envelope_dirty)
				{
					const EnvelopeSpec envelope = external.envelopeOr(voice.envelope);
					block_voice.has_envelope = true;
					block_voice.attack_seconds = envelope.attack_seconds;
					block_voice.decay_seconds = envelope.decay_seconds;
					block_voice.sustain_level = envelope.sustain_level;
					block_voice.release_seconds = envelope.release_seconds;
				}
			}

			// After the voices, so that key tracking follows the pitch of this
			// block rather than the one before.
			advanceFilterAndChipGain(block,
				slot.filter_table_state,
				program.filter,
				slot.chip_output_gain,
				cutoff_ceiling,
				block_time,
				multiplier,
				slot.table_seed,
				keyTrackingFactor(key_tracking, tracked_pitch_cents));
			// External filter overrides replace the authored values for
			// this tick, so a consumer can drive the filter from its own
			// state instead of a time-based table. A flagged zero cutoff is a
			// genuine override, so the active flag rather than a sign check
			// gates each. A live cutoff replaces the tracked one.
			slot.applyFilterOverrides(block);
			// The cutoff LFO applies on top of an override too: the override
			// moves the center it wobbles around.
			if (program.filter.lfos.cutoff.enabled)
			{
				const LfoSample sample = evaluateLfo(program.filter.lfos.cutoff,
					block_time,
					multiplier,
					lfoSeed(slot.table_seed, 0, LfoSlot::cutoff));
				block.cutoff_hz = clampToRange(block.cutoff_hz * std::exp2(sample.depth * sample.value),
					cutoff_hz_floor,
					cutoff_ceiling);
			}

			// Grit stage: quantizes every numeric field to the playing
			// instance's grit profile, scaled by the global grit scale
			// factor. All lo-fi character is applied here, as a pass on the
			// evaluated block, keeping the synthesis engine itself
			// character-neutral.
			applyGrit(block, program.grit, impl_->grit_scale);

			clampParameterBlock(block, nyquist, cutoff_ceiling);

			if (sub_block_it != sub_block_end)
			{
				const std::uint64_t tick_index = blocks_before + t;
				*sub_block_it = TickSubBlockSpan{.start = grid.subBlockForTick(tick_index, multiplier),
					.next_start = grid.subBlockForTick(tick_index + 1, multiplier)};
				++sub_block_it;
			}
			++t;
		}
		if (count > 0)
		{
			// Every voice's changed envelope went out with every block.
			for (ExternalVoiceControl& external : slot.external_voices)
				external.envelope_dirty = false;
			slot_state.chip_gate_open.store(chip_gate_on);
			if (std::ranges::any_of(blocks.first(count),
					[](const ParameterBlock& block)
					{
						return std::ranges::any_of(
							std::span<const VoiceParameters>(block.voices.data(), block.voice_count),
							[](const VoiceParameters& voice) { return voice.gate_on; });
					}))
			{
				slot_state.gate_emitted.store(true);
			}
		}
		return count;
	}

	std::uint32_t Synth::getChannelCount() const noexcept
	{
		const Mixer& mixer = impl_->mixer != nullptr ? *impl_->mixer : impl_->default_mixer;
		return mixer.getChannelCount();
	}

	// `isLive` has checked the slot of `block.target`, so `at()` cannot fail.
	// NOLINTNEXTLINE(bugprone-exception-escape): see above.
	void Synth::applyBlock(const ParameterBlock& block) noexcept
	{
		if (!impl_->isLive(block.target))
			return;
		Impl::RenderSlotState& slot = impl_->render_slots.at(block.target.getSlot().get());
		slot.current_block = block;
		slot.renderer->applyBlock(block);
		if (std::ranges::any_of(std::span<const VoiceParameters>(block.voices.data(), block.voice_count),
				[](const VoiceParameters& voice) { return voice.gate_on; }))
		{
			impl_->slot_states.at(block.target.getSlot().get()).gate_opened.store(true);
		}
	}

	// Every slot index is below the size of the slot arrays, which all have
	// one size, so `at()` cannot fail.
	// NOLINTNEXTLINE(bugprone-exception-escape): see above.
	void Synth::render(std::span<float> output) noexcept
	{
		const DenormalGuard guard;
		// A synth renders only once a sample rate has been applied.
		assert(impl_->sample_rate_hz != 0 && "configure the synth or apply its parameters before rendering");

		Mixer& mixer = impl_->mixer != nullptr ? *impl_->mixer : impl_->default_mixer;
		const std::uint32_t channels = mixer.getChannelCount();
		const std::uint32_t frames = static_cast<std::uint32_t>(output.size()) / channels;
		assert(frames % sub_block_frame_count == 0);

		const std::uint32_t sub_blocks = frames / sub_block_frame_count;
		// The contract documented on `render` is a whole number of sub-blocks.
		// The assert above is compiled out in release builds, so a violated
		// contract must still honor "previous contents are overwritten":
		// the whole sub-blocks are rendered and the trailing partial sub-block
		// is zeroed rather than left holding stale data.
		const std::uint32_t rendered_frames = sub_blocks * sub_block_frame_count;
		if (rendered_frames != frames)
			std::ranges::fill(output.subspan(static_cast<std::size_t>(rendered_frames) * channels), 0.0f);

		for (std::uint32_t sub = 0; sub < sub_blocks; ++sub)
		{
			const std::uint32_t block_start = sub * sub_block_frame_count * channels;
			const std::span<float> block_output
				= output.subspan(block_start, static_cast<std::size_t>(sub_block_frame_count) * channels);
			mixer.beginBlock(block_output, sub_block_frame_count);

			for (std::uint32_t s = 0; s < impl_->render_slots.size(); ++s)
			{
				Impl::SlotState& state = impl_->slot_states.at(s);
				const std::uint32_t generation = state.generation.load();
				if (generation % 2 == 0)
				{
					// Free: relinquish and acknowledge. This is what lets `start`
					// reclaim the slot. It must never touch the renderer below for an
					// even generation.
					if (state.retired_generation.load() != generation)
						state.retired_generation.store(generation);
					continue;
				}
				Impl::RenderSlotState& slot = impl_->render_slots.at(s);
				// Drive one renderer per live instance, applying the
				// instance's block before rendering. `BlockRenderer` is the one
				// renderer offline callers drive too, so the offline result has
				// no second implementation to drift from.
				slot.renderer->applyBlock(slot.current_block);
				slot.renderer->render(slot.staging);
				mixer.submitInstance(ChipInstanceHandle(s, generation), slot.staging);
				if (slot.renderer->isComplete() && !state.chip_gate_open.load()
					&& (state.gate_opened.load() || !state.gate_emitted.load()))
					state.completed_generation.store(generation);
			}

			mixer.endBlock();
			impl_->output_stage.process(block_output, channels);
		}
	}
}
