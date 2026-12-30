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
		saturation,
		tables,
		pitch_offset_step,
		pitch_offset_linear,
		pitch_offset_catmull_rom,
		pulse_width_delta,
		resonance_table,
		filter_routing,
		gate_retrigger,
		lfos,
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
		bool release_from_sustain_level = false;
		// The output stage of the synth. Each case exists in both modes, the
		// one without the stage under the name with `_output_stage_none`, so a
		// change of the stage cannot hide a change of the voices.
		OutputStageMode output_stage = OutputStageMode::c64;
		std::uint64_t expected_hash = 0;
	};

	inline constexpr std::array case_specs = {
		CaseSpec{.name = "triangle", .waveform = Waveform::triangle, .expected_hash = 0x2859269dfeb9a99fULL},
		CaseSpec{.name = "sawtooth", .waveform = Waveform::sawtooth, .expected_hash = 0x350e6efa67dfae6bULL},
		CaseSpec{.name = "pulse", .expected_hash = 0x3cfee6ae843fc60cULL},
		CaseSpec{.name = "noise", .waveform = Waveform::noise, .expected_hash = 0xe484b0999dccf0dbULL},
		CaseSpec{.name = "ring_modulation",
			.waveform = Waveform::triangle,
			.feature = Feature::ring_modulation,
			.expected_hash = 0x80e947c434b526f2ULL},
		CaseSpec{.name = "hard_sync",
			.waveform = Waveform::sawtooth,
			.feature = Feature::hard_sync,
			.expected_hash = 0xc0ac9acd47449de9ULL},
		CaseSpec{.name = "filter_lowpass",
			.waveform = Waveform::sawtooth,
			.feature = Feature::lowpass,
			.expected_hash = 0xb6980cdfc1e2ded5ULL},
		CaseSpec{.name = "filter_bandpass",
			.waveform = Waveform::sawtooth,
			.feature = Feature::bandpass,
			.expected_hash = 0x3c68a673134c3d9aULL},
		CaseSpec{.name = "filter_highpass",
			.waveform = Waveform::sawtooth,
			.feature = Feature::highpass,
			.expected_hash = 0xfc15d1b6dfc3aa7eULL},
		CaseSpec{.name = "filter_notch",
			.waveform = Waveform::sawtooth,
			.feature = Feature::notch,
			.expected_hash = 0xbf16827bdce274fcULL},
		// As `filter_lowpass`, with saturation in the filter.
		CaseSpec{.name = "filter_saturation",
			.waveform = Waveform::sawtooth,
			.feature = Feature::saturation,
			.expected_hash = 0xeb41ed80687a2d47ULL},
		CaseSpec{.name = "tables", .feature = Feature::tables, .expected_hash = 0x8569fbb474df199dULL},
		CaseSpec{.name = "onset_delay", .onset_delay_base_ticks = 5, .expected_hash = 0x9a30e99e8d0781b1ULL},
		// Seed 1, the default, draws no pitch step; this one draws a different one.
		CaseSpec{.name = "variation_seed", .seed = 2, .expected_hash = 0x9e233415883c924bULL},
		CaseSpec{.name = "grit_scale_zero", .grit_scale = 0.0f, .expected_hash = 0x4819f25713ec6345ULL},
		CaseSpec{.name = "grit_scale_half", .grit_scale = 0.5f, .expected_hash = 0xec353cb78a53144dULL},
		CaseSpec{.name = "pitch_offset_step",
			.feature = Feature::pitch_offset_step,
			.expected_hash = 0x1417190ff7961455ULL},
		CaseSpec{.name = "pitch_offset_linear",
			.feature = Feature::pitch_offset_linear,
			.expected_hash = 0x9dc8dfacebb993aeULL},
		CaseSpec{.name = "pitch_offset_catmull_rom",
			.feature = Feature::pitch_offset_catmull_rom,
			.expected_hash = 0x2c17c063d405bc40ULL},
		// As `pitch_offset_linear`, with an effective tick four times as often.
		CaseSpec{.name = "tick_multiplier",
			.feature = Feature::pitch_offset_linear,
			.tick_multiplier = 4,
			.expected_hash = 0x618459d0ca3556dbULL},
		CaseSpec{.name = "pulse_width_delta",
			.feature = Feature::pulse_width_delta,
			.expected_hash = 0xc1dc68c1c767e08dULL},
		// As `filter_lowpass`, with an automated resonance.
		CaseSpec{.name = "resonance_table",
			.waveform = Waveform::sawtooth,
			.feature = Feature::resonance_table,
			.expected_hash = 0xee194f21d94f63c7ULL},
		// As `filter_lowpass`, with a second, higher voice around the filter.
		CaseSpec{.name = "filter_routing",
			.waveform = Waveform::sawtooth,
			.feature = Feature::filter_routing,
			.expected_hash = 0xe9cd79e0acffeea4ULL},
		// A voice retriggered by its gate table after a slow release, with the
	    // reference chip's ADSR delay bug.
		CaseSpec{.name = "sid_adsr_delay_bug",
			.feature = Feature::gate_retrigger,
			.enable_sid_adsr_delay_bug = true,
			.expected_hash = 0xf594cf30c6536c3bULL},
		// As `pulse`, with the release measured from the sustain level, as
	    // before GLIRPS 0.3. Its hash is that of `pulse` then.
		CaseSpec{.name = "release_from_sustain_level",
			.release_from_sustain_level = true,
			.expected_hash = 0x85a75ab72e076fbdULL},
		// An LFO on each of the four targets, one of them random.
		CaseSpec{.name = "lfos", .feature = Feature::lfos, .expected_hash = 0xe4d24b341954e8acULL},
		// The cases above without the output stage, so that a change of the
	    // stage cannot hide a change of the voices.
		CaseSpec{.name = "triangle_output_stage_none",
			.waveform = Waveform::triangle,
			.output_stage = OutputStageMode::none,
			.expected_hash = 0xee45bdcb1412ecb4ULL},
		CaseSpec{.name = "sawtooth_output_stage_none",
			.waveform = Waveform::sawtooth,
			.output_stage = OutputStageMode::none,
			.expected_hash = 0xc2ea992a4a8813c7ULL},
		CaseSpec{.name = "pulse_output_stage_none",
			.output_stage = OutputStageMode::none,
			.expected_hash = 0x8180beceaa0094ddULL},
		CaseSpec{.name = "noise_output_stage_none",
			.waveform = Waveform::noise,
			.output_stage = OutputStageMode::none,
			.expected_hash = 0x8b7155e1cc168823ULL},
		CaseSpec{.name = "ring_modulation_output_stage_none",
			.waveform = Waveform::triangle,
			.feature = Feature::ring_modulation,
			.output_stage = OutputStageMode::none,
			.expected_hash = 0xed374beec6ff238dULL},
		CaseSpec{.name = "hard_sync_output_stage_none",
			.waveform = Waveform::sawtooth,
			.feature = Feature::hard_sync,
			.output_stage = OutputStageMode::none,
			.expected_hash = 0xa9d20d7ecc9fd49fULL},
		CaseSpec{.name = "filter_lowpass_output_stage_none",
			.waveform = Waveform::sawtooth,
			.feature = Feature::lowpass,
			.output_stage = OutputStageMode::none,
			.expected_hash = 0xf73ede3d5d520c13ULL},
		CaseSpec{.name = "filter_bandpass_output_stage_none",
			.waveform = Waveform::sawtooth,
			.feature = Feature::bandpass,
			.output_stage = OutputStageMode::none,
			.expected_hash = 0xd2c4387a2c2baa5eULL},
		CaseSpec{.name = "filter_highpass_output_stage_none",
			.waveform = Waveform::sawtooth,
			.feature = Feature::highpass,
			.output_stage = OutputStageMode::none,
			.expected_hash = 0xe9566fb17119afbbULL},
		CaseSpec{.name = "filter_notch_output_stage_none",
			.waveform = Waveform::sawtooth,
			.feature = Feature::notch,
			.output_stage = OutputStageMode::none,
			.expected_hash = 0x8ffa1c6a22dcdd5cULL},
		CaseSpec{.name = "filter_saturation_output_stage_none",
			.waveform = Waveform::sawtooth,
			.feature = Feature::saturation,
			.output_stage = OutputStageMode::none,
			.expected_hash = 0x34a8d35409a91715ULL},
		CaseSpec{.name = "tables_output_stage_none",
			.feature = Feature::tables,
			.output_stage = OutputStageMode::none,
			.expected_hash = 0xaf7728f62ab4151aULL},
		CaseSpec{.name = "onset_delay_output_stage_none",
			.onset_delay_base_ticks = 5,
			.output_stage = OutputStageMode::none,
			.expected_hash = 0x9f26eed913952a37ULL},
		CaseSpec{.name = "variation_seed_output_stage_none",
			.seed = 2,
			.output_stage = OutputStageMode::none,
			.expected_hash = 0xba16932164cf24ebULL},
		CaseSpec{.name = "grit_scale_zero_output_stage_none",
			.grit_scale = 0.0f,
			.output_stage = OutputStageMode::none,
			.expected_hash = 0xb92ff21aa6de0e31ULL},
		CaseSpec{.name = "grit_scale_half_output_stage_none",
			.grit_scale = 0.5f,
			.output_stage = OutputStageMode::none,
			.expected_hash = 0x7aaf3ff10683fe21ULL},
		CaseSpec{.name = "pitch_offset_step_output_stage_none",
			.feature = Feature::pitch_offset_step,
			.output_stage = OutputStageMode::none,
			.expected_hash = 0x69ab20d3d2642896ULL},
		CaseSpec{.name = "pitch_offset_linear_output_stage_none",
			.feature = Feature::pitch_offset_linear,
			.output_stage = OutputStageMode::none,
			.expected_hash = 0xba41f8380069fe6fULL},
		CaseSpec{.name = "pitch_offset_catmull_rom_output_stage_none",
			.feature = Feature::pitch_offset_catmull_rom,
			.output_stage = OutputStageMode::none,
			.expected_hash = 0xcf3133ee827f78e5ULL},
		CaseSpec{.name = "tick_multiplier_output_stage_none",
			.feature = Feature::pitch_offset_linear,
			.tick_multiplier = 4,
			.output_stage = OutputStageMode::none,
			.expected_hash = 0x5e1a758b02d8d4e3ULL},
		CaseSpec{.name = "pulse_width_delta_output_stage_none",
			.feature = Feature::pulse_width_delta,
			.output_stage = OutputStageMode::none,
			.expected_hash = 0x5c1f8b0a21cbe508ULL},
		CaseSpec{.name = "resonance_table_output_stage_none",
			.waveform = Waveform::sawtooth,
			.feature = Feature::resonance_table,
			.output_stage = OutputStageMode::none,
			.expected_hash = 0x97ad925a0b91a75fULL},
		CaseSpec{.name = "filter_routing_output_stage_none",
			.waveform = Waveform::sawtooth,
			.feature = Feature::filter_routing,
			.output_stage = OutputStageMode::none,
			.expected_hash = 0xa2d720ede11d179fULL},
		CaseSpec{.name = "sid_adsr_delay_bug_output_stage_none",
			.feature = Feature::gate_retrigger,
			.enable_sid_adsr_delay_bug = true,
			.output_stage = OutputStageMode::none,
			.expected_hash = 0xd316f3979d07d526ULL},
		CaseSpec{.name = "release_from_sustain_level_output_stage_none",
			.release_from_sustain_level = true,
			.output_stage = OutputStageMode::none,
			.expected_hash = 0x204f2bedfa59a1dbULL},
		CaseSpec{.name = "lfos_output_stage_none",
			.feature = Feature::lfos,
			.output_stage = OutputStageMode::none,
			.expected_hash = 0x355cb895fce9c32aULL},
	};
}
