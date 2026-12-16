#pragma once

/// @file
/// Library-wide constants.

#include <cstdint>

namespace glirps
{
	/// Nominal full scale of the float sample path. The path may exceed this
	/// internally; only the consumer's output stage constrains the range.
	inline constexpr float full_scale = 1.0f;

	/// Nominal peak level of one unfiltered voice at full waveform amplitude with
	/// every gain at 1.0. Gains are linear multipliers relative to this level.
	inline constexpr float nominal_source_level_db = -12.0f;

	/// Default filter resonance Q: the Butterworth response, maximally flat
	/// in the passband with no resonant peak.
	inline constexpr float default_resonance_q = 0.707f;

	/// Decibel amplitude scale factor: level_dbfs = decibel_amplitude_scale *
	/// log10(linear).
	inline constexpr float decibel_amplitude_scale = 20.0f;

	/// Base ticks per second.
	inline constexpr std::uint32_t control_grid_base_rate_hz = 50;

	/// Subticks per base tick. The subtick is the unit of the times
	/// in a `SoundProgram`, except the envelope times, which are in seconds.
	/// With a power-of-two `tick_multiplier` up to this value, every effective
	/// tick lands on a whole subtick.
	inline constexpr std::uint32_t subticks_per_base_tick = 16;

	/// Highest `GritProfile::tick_multiplier` a sound program may have.
	inline constexpr std::uint32_t max_tick_multiplier = 16;

	/// Longest pitch glide, in seconds: the highest `pitch_glide_seconds` of a
	/// sound program and of a live control.
	inline constexpr float pitch_glide_seconds_ceiling = 10.0f;

	/// Render granularity. A parameter smoothing ramp completes in exactly one
	/// sub-block.
	inline constexpr std::uint32_t sub_block_frame_count = 64;

	/// Default oversampling factor.
	inline constexpr std::uint32_t default_oversampling_factor = 16U;

	/// Highest oversampling factor a synth or a block renderer accepts.
	inline constexpr std::uint32_t max_oversampling_factor = 64U;

	/// Lowest output sample rate a synth or a block renderer accepts, in hertz.
	inline constexpr std::uint32_t min_sample_rate_hz = 8000U;

	/// Highest output sample rate a synth or a block renderer accepts, in hertz.
	inline constexpr std::uint32_t max_sample_rate_hz = 384000U;

	/// Upper bound on the voices one chip instance may hold.
	inline constexpr std::uint32_t max_voices_per_instance = 4;

	/// Source index that stands for no source: it turns off ring modulation or hard sync in
	/// @ref blockRendererSetRingModSource and @ref blockRendererSetHardSyncSource.
	inline constexpr std::uint32_t no_source_voice = 0xFFFFFFFFu;
}
