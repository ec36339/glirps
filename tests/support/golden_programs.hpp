#pragma once

#include "glirps/glirps.hpp"

#include <array>
#include <cstdint>
#include <expected>
#include <ostream>
#include <span>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

// The golden programs: fixed sound programs that together cover the features of
// the synth, and how they are rendered and hashed.
namespace glirps::test_support
{
	// Which feature a case adds to the base program.
	enum class Feature
	{
		none,
		ring_modulation,
		hard_sync,
		lowpass,
		bandpass,
		highpass,
		notch,
		tables,
		pitch_offset_step,
		pitch_offset_linear,
		pitch_offset_catmull_rom,
		pulse_width_delta,
		resonance_table,
		filter_routing,
	};

	struct GoldenCase
	{
		std::string_view name;
		Waveform waveform = Waveform::pulse;
		Feature feature = Feature::none;
		float grit_scale = 1.0f;
		std::uint64_t seed = 1;
		std::uint32_t onset_delay_base_ticks = 0;
		std::uint32_t tick_multiplier = 1;
		std::uint64_t expected_hash = 0;
	};

	inline void PrintTo(const GoldenCase& golden, std::ostream* stream) { *stream << golden.name; }

	inline constexpr std::array golden_cases = {
		GoldenCase{.name = "triangle", .waveform = Waveform::triangle, .expected_hash = 0x19c72dcd2097a34fULL},
		GoldenCase{.name = "sawtooth", .waveform = Waveform::sawtooth, .expected_hash = 0x1f6281b48b0b3ac1ULL},
		GoldenCase{.name = "pulse", .expected_hash = 0x1d755cf5d7abbf46ULL},
		GoldenCase{.name = "noise", .waveform = Waveform::noise, .expected_hash = 0xe67fa395e33eda7dULL},
		GoldenCase{.name = "ring_modulation",
			.waveform = Waveform::triangle,
			.feature = Feature::ring_modulation,
			.expected_hash = 0x012f2d88d391a761ULL},
		GoldenCase{.name = "hard_sync",
			.waveform = Waveform::sawtooth,
			.feature = Feature::hard_sync,
			.expected_hash = 0x2f1ddbe0e358cdd2ULL},
		GoldenCase{.name = "filter_lowpass",
			.waveform = Waveform::sawtooth,
			.feature = Feature::lowpass,
			.expected_hash = 0xbca99e93e17e804dULL},
		GoldenCase{.name = "filter_bandpass",
			.waveform = Waveform::sawtooth,
			.feature = Feature::bandpass,
			.expected_hash = 0x5b6ed6d22e041a45ULL},
		GoldenCase{.name = "filter_highpass",
			.waveform = Waveform::sawtooth,
			.feature = Feature::highpass,
			.expected_hash = 0xc4b4f577ddf90278ULL},
		GoldenCase{.name = "filter_notch",
			.waveform = Waveform::sawtooth,
			.feature = Feature::notch,
			.expected_hash = 0x6f28452a2addb505ULL},
		GoldenCase{.name = "tables", .feature = Feature::tables, .expected_hash = 0x382767a31ae0d425ULL},
		GoldenCase{.name = "onset_delay", .onset_delay_base_ticks = 5, .expected_hash = 0xc1109ace630fc0b8ULL},
		// Seed 1, the default, draws no pitch step; this one draws a different one.
		GoldenCase{.name = "variation_seed", .seed = 2, .expected_hash = 0xc4b0fa2ec35f16d3ULL},
		GoldenCase{.name = "grit_scale_zero", .grit_scale = 0.0f, .expected_hash = 0xef119eabf2dff12eULL},
		GoldenCase{.name = "grit_scale_half", .grit_scale = 0.5f, .expected_hash = 0xe6adedcc57db8d81ULL},
		GoldenCase{.name = "pitch_offset_step",
			.feature = Feature::pitch_offset_step,
			.expected_hash = 0x8ee173e02f0dc93cULL},
		GoldenCase{.name = "pitch_offset_linear",
			.feature = Feature::pitch_offset_linear,
			.expected_hash = 0x37fe57350fd74d36ULL},
		GoldenCase{.name = "pitch_offset_catmull_rom",
			.feature = Feature::pitch_offset_catmull_rom,
			.expected_hash = 0x532e2c24ca19e353ULL},
		// As `pitch_offset_linear`, with an effective tick four times as often.
		GoldenCase{.name = "tick_multiplier",
			.feature = Feature::pitch_offset_linear,
			.tick_multiplier = 4,
			.expected_hash = 0xac84a0505f8b11feULL},
		GoldenCase{.name = "pulse_width_delta",
			.feature = Feature::pulse_width_delta,
			.expected_hash = 0x3359dbe127a6fb76ULL},
		// As `filter_lowpass`, with an automated resonance.
		GoldenCase{.name = "resonance_table",
			.waveform = Waveform::sawtooth,
			.feature = Feature::resonance_table,
			.expected_hash = 0x90a2414f450e3683ULL},
		// As `filter_lowpass`, with a second, higher voice around the filter.
		GoldenCase{.name = "filter_routing",
			.waveform = Waveform::sawtooth,
			.feature = Feature::filter_routing,
			.expected_hash = 0xcc93358db39a613eULL},
	};

	// Why a rendering stopped: the error of the call that failed.
	using RenderError = std::variant<CreateError, StartError>;

	// Names the failed call and its error value, for a failure message.
	[[nodiscard]] std::string describe(const RenderError& error);

	// Renders `golden` for a fixed duration. Blocks of one base tick are spaced
	// evenly over its sub-blocks.
	[[nodiscard]] std::expected<std::vector<float>, RenderError> renderGoldenCase(const GoldenCase& golden);

	// FNV-1a 64 over the samples as little-endian 16-bit PCM.
	[[nodiscard]] std::uint64_t hashPcm16(std::span<const float> samples) noexcept;
}
