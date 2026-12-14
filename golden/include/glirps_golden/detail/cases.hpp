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
		CaseSpec{.name = "triangle", .waveform = Waveform::triangle, .expected_hash = 0x522309fb5faf2682ULL},
		CaseSpec{.name = "sawtooth", .waveform = Waveform::sawtooth, .expected_hash = 0x091aa1e8b9976421ULL},
		CaseSpec{.name = "pulse", .expected_hash = 0x86d27c12dc89e782ULL},
		CaseSpec{.name = "noise", .waveform = Waveform::noise, .expected_hash = 0xe585aed3ffbd9f76ULL},
		CaseSpec{.name = "ring_modulation",
			.waveform = Waveform::triangle,
			.feature = Feature::ring_modulation,
			.expected_hash = 0x4e4e7aade4c40237ULL},
		CaseSpec{.name = "hard_sync",
			.waveform = Waveform::sawtooth,
			.feature = Feature::hard_sync,
			.expected_hash = 0xa923f0a5cf378bf2ULL},
		CaseSpec{.name = "filter_lowpass",
			.waveform = Waveform::sawtooth,
			.feature = Feature::lowpass,
			.expected_hash = 0x77e22eae922a037bULL},
		CaseSpec{.name = "filter_bandpass",
			.waveform = Waveform::sawtooth,
			.feature = Feature::bandpass,
			.expected_hash = 0x74f9f95dcfa437e7ULL},
		CaseSpec{.name = "filter_highpass",
			.waveform = Waveform::sawtooth,
			.feature = Feature::highpass,
			.expected_hash = 0x3486904911459d94ULL},
		CaseSpec{.name = "filter_notch",
			.waveform = Waveform::sawtooth,
			.feature = Feature::notch,
			.expected_hash = 0xcf505ff405324a81ULL},
		CaseSpec{.name = "tables", .feature = Feature::tables, .expected_hash = 0x0095f04b08ebadc4ULL},
		CaseSpec{.name = "onset_delay", .onset_delay_base_ticks = 5, .expected_hash = 0xc10842fe0bd7768cULL},
		// Seed 1, the default, draws no pitch step; this one draws a different one.
		CaseSpec{.name = "variation_seed", .seed = 2, .expected_hash = 0xd7c058f842a349ecULL},
		CaseSpec{.name = "grit_scale_zero", .grit_scale = 0.0f, .expected_hash = 0x75508c1be7f9e91aULL},
		CaseSpec{.name = "grit_scale_half", .grit_scale = 0.5f, .expected_hash = 0x515bcddf5282ae75ULL},
		CaseSpec{.name = "pitch_offset_step",
			.feature = Feature::pitch_offset_step,
			.expected_hash = 0xf0e82dc768611ebdULL},
		CaseSpec{.name = "pitch_offset_linear",
			.feature = Feature::pitch_offset_linear,
			.expected_hash = 0x8fd3eead7dc4d796ULL},
		CaseSpec{.name = "pitch_offset_catmull_rom",
			.feature = Feature::pitch_offset_catmull_rom,
			.expected_hash = 0x641c3e32d73e9fadULL},
		// As `pitch_offset_linear`, with an effective tick four times as often.
		CaseSpec{.name = "tick_multiplier",
			.feature = Feature::pitch_offset_linear,
			.tick_multiplier = 4,
			.expected_hash = 0xfd2d58bb39a40feaULL},
		CaseSpec{.name = "pulse_width_delta",
			.feature = Feature::pulse_width_delta,
			.expected_hash = 0x3758f0887ff665c8ULL},
		// As `filter_lowpass`, with an automated resonance.
		CaseSpec{.name = "resonance_table",
			.waveform = Waveform::sawtooth,
			.feature = Feature::resonance_table,
			.expected_hash = 0x4ff21c24b3eb9167ULL},
		// As `filter_lowpass`, with a second, higher voice around the filter.
		CaseSpec{.name = "filter_routing",
			.waveform = Waveform::sawtooth,
			.feature = Feature::filter_routing,
			.expected_hash = 0xd0468deae59e3a3cULL},
		// A voice retriggered by its gate table after a slow release, with the
	    // reference chip's ADSR delay bug.
		CaseSpec{.name = "sid_adsr_delay_bug",
			.feature = Feature::gate_retrigger,
			.enable_sid_adsr_delay_bug = true,
			.expected_hash = 0xbde9486e6776a883ULL},
	};
}
