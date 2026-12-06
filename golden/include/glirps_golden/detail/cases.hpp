#pragma once

#include "glirps/glirps.hpp"

#include <array>
#include <cstdint>
#include <string_view>

// The golden programs: fixed sound programs that together cover the features of
// the synth. Internal: no compatibility is promised for anything in `detail`.
namespace glirps::golden::detail
{
	// Which feature a case adds to the base program.
	enum class Feature : std::uint8_t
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
		gate_retrigger,
	};

	struct CaseSpec
	{
		std::string_view name;
		Waveform waveform = Waveform::pulse;
		Feature feature = Feature::none;
		float grit_scale = 1.0f;
		std::uint64_t seed = 1;
		std::uint32_t onset_delay_base_ticks = 0;
		std::uint32_t tick_multiplier = 1;
		bool enable_sid_adsr_delay_bug = false;
		std::uint64_t expected_hash = 0;
	};

	inline constexpr std::array case_specs = {
		CaseSpec{.name = "triangle", .waveform = Waveform::triangle, .expected_hash = 0xff281a03cb65e087ULL},
		CaseSpec{.name = "sawtooth", .waveform = Waveform::sawtooth, .expected_hash = 0x14bf96be5529e347ULL},
		CaseSpec{.name = "pulse", .expected_hash = 0x1f3b1c5e1d4f8255ULL},
		CaseSpec{.name = "noise", .waveform = Waveform::noise, .expected_hash = 0x528e73e8cbcdd998ULL},
		CaseSpec{.name = "ring_modulation",
			.waveform = Waveform::triangle,
			.feature = Feature::ring_modulation,
			.expected_hash = 0x0154ac8176656c47ULL},
		CaseSpec{.name = "hard_sync",
			.waveform = Waveform::sawtooth,
			.feature = Feature::hard_sync,
			.expected_hash = 0x7a9cb2b9c892edd8ULL},
		CaseSpec{.name = "filter_lowpass",
			.waveform = Waveform::sawtooth,
			.feature = Feature::lowpass,
			.expected_hash = 0xcb2c325fbad0abf5ULL},
		CaseSpec{.name = "filter_bandpass",
			.waveform = Waveform::sawtooth,
			.feature = Feature::bandpass,
			.expected_hash = 0xe5ec34f48facf4deULL},
		CaseSpec{.name = "filter_highpass",
			.waveform = Waveform::sawtooth,
			.feature = Feature::highpass,
			.expected_hash = 0xb0ba90fedd1544feULL},
		CaseSpec{.name = "filter_notch",
			.waveform = Waveform::sawtooth,
			.feature = Feature::notch,
			.expected_hash = 0x50f15e0bbdae77d8ULL},
		CaseSpec{.name = "tables", .feature = Feature::tables, .expected_hash = 0xf979f995f203661cULL},
		CaseSpec{.name = "onset_delay", .onset_delay_base_ticks = 5, .expected_hash = 0x8d02fdc722eed1a3ULL},
		// Seed 1, the default, draws no pitch step; this one draws a different one.
		CaseSpec{.name = "variation_seed", .seed = 2, .expected_hash = 0xbc9c6b4cc19e0ea7ULL},
		CaseSpec{.name = "grit_scale_zero", .grit_scale = 0.0f, .expected_hash = 0xa29c469a88105da6ULL},
		CaseSpec{.name = "grit_scale_half", .grit_scale = 0.5f, .expected_hash = 0x25a8711928d4506fULL},
		CaseSpec{.name = "pitch_offset_step",
			.feature = Feature::pitch_offset_step,
			.expected_hash = 0x6ca1574b5d048902ULL},
		CaseSpec{.name = "pitch_offset_linear",
			.feature = Feature::pitch_offset_linear,
			.expected_hash = 0x11e45936ca5246a7ULL},
		CaseSpec{.name = "pitch_offset_catmull_rom",
			.feature = Feature::pitch_offset_catmull_rom,
			.expected_hash = 0x51b87a8605786204ULL},
		// As `pitch_offset_linear`, with an effective tick four times as often.
		CaseSpec{.name = "tick_multiplier",
			.feature = Feature::pitch_offset_linear,
			.tick_multiplier = 4,
			.expected_hash = 0x28611ffc1b167f9bULL},
		CaseSpec{.name = "pulse_width_delta",
			.feature = Feature::pulse_width_delta,
			.expected_hash = 0xeaf012a96672d763ULL},
		// As `filter_lowpass`, with an automated resonance.
		CaseSpec{.name = "resonance_table",
			.waveform = Waveform::sawtooth,
			.feature = Feature::resonance_table,
			.expected_hash = 0x25159fa347591b20ULL},
		// As `filter_lowpass`, with a second, higher voice around the filter.
		CaseSpec{.name = "filter_routing",
			.waveform = Waveform::sawtooth,
			.feature = Feature::filter_routing,
			.expected_hash = 0x211e0772c214e5e9ULL},
		// A voice retriggered by its gate table after a slow release, with the
		// reference chip's ADSR delay bug.
		CaseSpec{.name = "sid_adsr_delay_bug",
			.feature = Feature::gate_retrigger,
			.enable_sid_adsr_delay_bug = true,
			.expected_hash = 0xea17c16be756f259ULL},
	};
}
