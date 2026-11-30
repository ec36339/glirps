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
		GoldenCase{.name = "triangle", .waveform = Waveform::triangle, .expected_hash = 0xff281a03cb65e087ULL},
		GoldenCase{.name = "sawtooth", .waveform = Waveform::sawtooth, .expected_hash = 0x14bf96be5529e347ULL},
		GoldenCase{.name = "pulse", .expected_hash = 0x1f3b1c5e1d4f8255ULL},
		GoldenCase{.name = "noise", .waveform = Waveform::noise, .expected_hash = 0x18217ee32f583de2ULL},
		GoldenCase{.name = "ring_modulation",
			.waveform = Waveform::triangle,
			.feature = Feature::ring_modulation,
			.expected_hash = 0x0154ac8176656c47ULL},
		GoldenCase{.name = "hard_sync",
			.waveform = Waveform::sawtooth,
			.feature = Feature::hard_sync,
			.expected_hash = 0x7a9cb2b9c892edd8ULL},
		GoldenCase{.name = "filter_lowpass",
			.waveform = Waveform::sawtooth,
			.feature = Feature::lowpass,
			.expected_hash = 0xcb2c325fbad0abf5ULL},
		GoldenCase{.name = "filter_bandpass",
			.waveform = Waveform::sawtooth,
			.feature = Feature::bandpass,
			.expected_hash = 0xe5ec34f48facf4deULL},
		GoldenCase{.name = "filter_highpass",
			.waveform = Waveform::sawtooth,
			.feature = Feature::highpass,
			.expected_hash = 0xb0ba90fedd1544feULL},
		GoldenCase{.name = "filter_notch",
			.waveform = Waveform::sawtooth,
			.feature = Feature::notch,
			.expected_hash = 0x50f15e0bbdae77d8ULL},
		GoldenCase{.name = "tables", .feature = Feature::tables, .expected_hash = 0xf979f995f203661cULL},
		GoldenCase{.name = "onset_delay", .onset_delay_base_ticks = 5, .expected_hash = 0x8d02fdc722eed1a3ULL},
		// Seed 1, the default, draws no pitch step; this one draws a different one.
		GoldenCase{.name = "variation_seed", .seed = 2, .expected_hash = 0xbc9c6b4cc19e0ea7ULL},
		GoldenCase{.name = "grit_scale_zero", .grit_scale = 0.0f, .expected_hash = 0xa29c469a88105da6ULL},
		GoldenCase{.name = "grit_scale_half", .grit_scale = 0.5f, .expected_hash = 0x25a8711928d4506fULL},
		GoldenCase{.name = "pitch_offset_step",
			.feature = Feature::pitch_offset_step,
			.expected_hash = 0x6ca1574b5d048902ULL},
		GoldenCase{.name = "pitch_offset_linear",
			.feature = Feature::pitch_offset_linear,
			.expected_hash = 0x11e45936ca5246a7ULL},
		GoldenCase{.name = "pitch_offset_catmull_rom",
			.feature = Feature::pitch_offset_catmull_rom,
			.expected_hash = 0x51b87a8605786204ULL},
		// As `pitch_offset_linear`, with an effective tick four times as often.
		GoldenCase{.name = "tick_multiplier",
			.feature = Feature::pitch_offset_linear,
			.tick_multiplier = 4,
			.expected_hash = 0x28611ffc1b167f9bULL},
		GoldenCase{.name = "pulse_width_delta",
			.feature = Feature::pulse_width_delta,
			.expected_hash = 0xeaf012a96672d763ULL},
		// As `filter_lowpass`, with an automated resonance.
		GoldenCase{.name = "resonance_table",
			.waveform = Waveform::sawtooth,
			.feature = Feature::resonance_table,
			.expected_hash = 0x25159fa347591b20ULL},
		// As `filter_lowpass`, with a second, higher voice around the filter.
		GoldenCase{.name = "filter_routing",
			.waveform = Waveform::sawtooth,
			.feature = Feature::filter_routing,
			.expected_hash = 0x211e0772c214e5e9ULL},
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
