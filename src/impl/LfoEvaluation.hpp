#pragma once

#include "glirps/Lfo.hpp"
#include "impl/ScaledTime.hpp"

#include <cstdint>

// The evaluation of the LFOs of `VoiceLfos` and `FilterLfos`. An LFO is a pure
// function of time and seed, so it keeps no state.
namespace glirps::impl
{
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
	lfoSeed(std::uint64_t instance_table_seed, std::uint32_t voice_index, LfoSlot slot) noexcept;

	// One LFO's output at one time: `value` is its shape's value, from -1
	// to 1, and `depth` its depth after the fade-in, 0 until its delay ends.
	struct LfoSample
	{
		float value = 0.0f;
		float depth = 0.0f;
	};

	// Evaluates `lfo` at scaled time `time` since its time 0. The cycle
	// starts at `Lfo::phase` when the delay ends, and the depth ramps in
	// over the fade-in. Assumes an `lfo` that `start` accepted.
	//
	// `note` counts the restarts of a restarting LFO, and is 0 for any
	// other: it is mixed into the cycle a `random` value is drawn in, so
	// each restart draws anew, as a restarting table does.
	[[nodiscard]] LfoSample evaluateLfo(const Lfo& lfo,
		ScaledTime time,
		std::uint32_t multiplier,
		std::uint64_t seed,
		std::uint64_t note = 0) noexcept;

	// What a voice's LFOs add to its parameters for one effective tick.
	// The defaults change nothing.
	struct VoiceLfoValues
	{
		// Semitones added to the voice's pitch.
		float pitch_semitones = 0.0f;
		// Added to the voice's pulse width before the clamp.
		float pulse_width = 0.0f;
		// Multiplies the voice's gain.
		float gain_factor = 1.0f;
	};

	// Where one voice's LFOs are evaluated: `time` is the voice's scaled
	// table time, and `note_time` the scaled time since its last gate-on
	// edge, which an LFO that restarts on it reads instead, with `note` the
	// number of that edge.
	struct VoiceLfoClock
	{
		ScaledTime time = 0;
		ScaledTime note_time = 0;
		std::uint64_t note = 0;
		std::uint32_t multiplier = 1;
	};

	// Evaluates one voice's LFOs at `clock`.
	[[nodiscard]] VoiceLfoValues evaluateVoiceLfos(const VoiceLfos& lfos,
		const VoiceLfoClock& clock,
		std::uint64_t instance_table_seed,
		std::uint32_t voice_index) noexcept;

	// Returns true when `lfo` is disabled, or has a shape that is an
	// `LfoShape` enumerator, a positive and finite rate, a phase in `[0, 1)`,
	// and a depth in `[depth_floor, depth_ceiling]`. NaN is out of every
	// range.
	[[nodiscard]] bool isValidLfo(const Lfo& lfo, float depth_floor, float depth_ceiling) noexcept;
}
