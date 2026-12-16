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
		CaseSpec{.name = "triangle", .waveform = Waveform::triangle, .expected_hash = 0xee4b93ed87214105ULL},
		CaseSpec{.name = "sawtooth", .waveform = Waveform::sawtooth, .expected_hash = 0xa3f5cb75671cec44ULL},
		CaseSpec{.name = "pulse", .expected_hash = 0x76bbb6b4568448feULL},
		CaseSpec{.name = "noise", .waveform = Waveform::noise, .expected_hash = 0x1c82fa815cf3bf31ULL},
		CaseSpec{.name = "ring_modulation",
			.waveform = Waveform::triangle,
			.feature = Feature::ring_modulation,
			.expected_hash = 0x1650e1e4bd9f3e01ULL},
		CaseSpec{.name = "hard_sync",
			.waveform = Waveform::sawtooth,
			.feature = Feature::hard_sync,
			.expected_hash = 0x8cbb7ffca63c8d45ULL},
		CaseSpec{.name = "filter_lowpass",
			.waveform = Waveform::sawtooth,
			.feature = Feature::lowpass,
			.expected_hash = 0xb0d289fd3e7288b3ULL},
		CaseSpec{.name = "filter_bandpass",
			.waveform = Waveform::sawtooth,
			.feature = Feature::bandpass,
			.expected_hash = 0xb84ce4845278013aULL},
		CaseSpec{.name = "filter_highpass",
			.waveform = Waveform::sawtooth,
			.feature = Feature::highpass,
			.expected_hash = 0x28f64a8027833334ULL},
		CaseSpec{.name = "filter_notch",
			.waveform = Waveform::sawtooth,
			.feature = Feature::notch,
			.expected_hash = 0x11f4eac62cbe6d59ULL},
		CaseSpec{.name = "tables", .feature = Feature::tables, .expected_hash = 0xd37b65a8c2001e97ULL},
		CaseSpec{.name = "onset_delay", .onset_delay_base_ticks = 5, .expected_hash = 0x19df89484f155a64ULL},
		// Seed 1, the default, draws no pitch step; this one draws a different one.
		CaseSpec{.name = "variation_seed", .seed = 2, .expected_hash = 0xc26b3c9fe24c06eaULL},
		CaseSpec{.name = "grit_scale_zero", .grit_scale = 0.0f, .expected_hash = 0x2d9edf23454a0ac1ULL},
		CaseSpec{.name = "grit_scale_half", .grit_scale = 0.5f, .expected_hash = 0x96648058a603946dULL},
		CaseSpec{.name = "pitch_offset_step",
			.feature = Feature::pitch_offset_step,
			.expected_hash = 0x1a4272c8c5ca12ddULL},
		CaseSpec{.name = "pitch_offset_linear",
			.feature = Feature::pitch_offset_linear,
			.expected_hash = 0x3631eef88fe2662eULL},
		CaseSpec{.name = "pitch_offset_catmull_rom",
			.feature = Feature::pitch_offset_catmull_rom,
			.expected_hash = 0x05f9907fab55c715ULL},
		// As `pitch_offset_linear`, with an effective tick four times as often.
		CaseSpec{.name = "tick_multiplier",
			.feature = Feature::pitch_offset_linear,
			.tick_multiplier = 4,
			.expected_hash = 0x9996f1a01dcee572ULL},
		CaseSpec{.name = "pulse_width_delta",
			.feature = Feature::pulse_width_delta,
			.expected_hash = 0x59123051f2291d09ULL},
		// As `filter_lowpass`, with an automated resonance.
		CaseSpec{.name = "resonance_table",
			.waveform = Waveform::sawtooth,
			.feature = Feature::resonance_table,
			.expected_hash = 0x822bbb12f347de1fULL},
		// As `filter_lowpass`, with a second, higher voice around the filter.
		CaseSpec{.name = "filter_routing",
			.waveform = Waveform::sawtooth,
			.feature = Feature::filter_routing,
			.expected_hash = 0x625e3c9886821056ULL},
		// A voice retriggered by its gate table after a slow release, with the
	    // reference chip's ADSR delay bug.
		CaseSpec{.name = "sid_adsr_delay_bug",
			.feature = Feature::gate_retrigger,
			.enable_sid_adsr_delay_bug = true,
			.expected_hash = 0x6b7190e9eebb66edULL},
		// As `pulse`, with the release measured from the sustain level, as
	    // before GLIRPS 0.3. Its hash is that of `pulse` then.
		CaseSpec{.name = "release_from_sustain_level",
			.release_from_sustain_level = true,
			.expected_hash = 0x86d27c12dc89e782ULL},
		// An LFO on each of the four targets, one of them random.
		CaseSpec{.name = "lfos", .feature = Feature::lfos, .expected_hash = 0x16b8fbf2119148ceULL},
		// The cases above without the output stage, so that a change of the
	    // stage cannot hide a change of the voices.
		CaseSpec{.name = "triangle_output_stage_none",
			.waveform = Waveform::triangle,
			.output_stage = OutputStageMode::none,
			.expected_hash = 0xaba8d97252211250ULL},
		CaseSpec{.name = "sawtooth_output_stage_none",
			.waveform = Waveform::sawtooth,
			.output_stage = OutputStageMode::none,
			.expected_hash = 0x48d6467d8063af58ULL},
		CaseSpec{.name = "pulse_output_stage_none",
			.output_stage = OutputStageMode::none,
			.expected_hash = 0xdd84fb405126fd18ULL},
		CaseSpec{.name = "noise_output_stage_none",
			.waveform = Waveform::noise,
			.output_stage = OutputStageMode::none,
			.expected_hash = 0xb490cbac5de3d1d3ULL},
		CaseSpec{.name = "ring_modulation_output_stage_none",
			.waveform = Waveform::triangle,
			.feature = Feature::ring_modulation,
			.output_stage = OutputStageMode::none,
			.expected_hash = 0xa29cc3806eef87f9ULL},
		CaseSpec{.name = "hard_sync_output_stage_none",
			.waveform = Waveform::sawtooth,
			.feature = Feature::hard_sync,
			.output_stage = OutputStageMode::none,
			.expected_hash = 0xdb3bc305b388159eULL},
		CaseSpec{.name = "filter_lowpass_output_stage_none",
			.waveform = Waveform::sawtooth,
			.feature = Feature::lowpass,
			.output_stage = OutputStageMode::none,
			.expected_hash = 0xb159101ba730e23bULL},
		CaseSpec{.name = "filter_bandpass_output_stage_none",
			.waveform = Waveform::sawtooth,
			.feature = Feature::bandpass,
			.output_stage = OutputStageMode::none,
			.expected_hash = 0xb16224702856327aULL},
		CaseSpec{.name = "filter_highpass_output_stage_none",
			.waveform = Waveform::sawtooth,
			.feature = Feature::highpass,
			.output_stage = OutputStageMode::none,
			.expected_hash = 0x49de3b4ce1274092ULL},
		CaseSpec{.name = "filter_notch_output_stage_none",
			.waveform = Waveform::sawtooth,
			.feature = Feature::notch,
			.output_stage = OutputStageMode::none,
			.expected_hash = 0x6dd0bcc6d315f420ULL},
		CaseSpec{.name = "tables_output_stage_none",
			.feature = Feature::tables,
			.output_stage = OutputStageMode::none,
			.expected_hash = 0x886a889f060b45cbULL},
		CaseSpec{.name = "onset_delay_output_stage_none",
			.onset_delay_base_ticks = 5,
			.output_stage = OutputStageMode::none,
			.expected_hash = 0xe8344b4f02848adeULL},
		CaseSpec{.name = "variation_seed_output_stage_none",
			.seed = 2,
			.output_stage = OutputStageMode::none,
			.expected_hash = 0xe72de8b174db96d7ULL},
		CaseSpec{.name = "grit_scale_zero_output_stage_none",
			.grit_scale = 0.0f,
			.output_stage = OutputStageMode::none,
			.expected_hash = 0xcd548213c74888b7ULL},
		CaseSpec{.name = "grit_scale_half_output_stage_none",
			.grit_scale = 0.5f,
			.output_stage = OutputStageMode::none,
			.expected_hash = 0x09a188b8c2837397ULL},
		CaseSpec{.name = "pitch_offset_step_output_stage_none",
			.feature = Feature::pitch_offset_step,
			.output_stage = OutputStageMode::none,
			.expected_hash = 0x09306ab721bfc5e7ULL},
		CaseSpec{.name = "pitch_offset_linear_output_stage_none",
			.feature = Feature::pitch_offset_linear,
			.output_stage = OutputStageMode::none,
			.expected_hash = 0x6258c193a8ba0ee0ULL},
		CaseSpec{.name = "pitch_offset_catmull_rom_output_stage_none",
			.feature = Feature::pitch_offset_catmull_rom,
			.output_stage = OutputStageMode::none,
			.expected_hash = 0xb0f8ac776958188cULL},
		CaseSpec{.name = "tick_multiplier_output_stage_none",
			.feature = Feature::pitch_offset_linear,
			.tick_multiplier = 4,
			.output_stage = OutputStageMode::none,
			.expected_hash = 0x1d8be216e4ae84aeULL},
		CaseSpec{.name = "pulse_width_delta_output_stage_none",
			.feature = Feature::pulse_width_delta,
			.output_stage = OutputStageMode::none,
			.expected_hash = 0xb776083ac2c066e0ULL},
		CaseSpec{.name = "resonance_table_output_stage_none",
			.waveform = Waveform::sawtooth,
			.feature = Feature::resonance_table,
			.output_stage = OutputStageMode::none,
			.expected_hash = 0xd7f91d036a576efeULL},
		CaseSpec{.name = "filter_routing_output_stage_none",
			.waveform = Waveform::sawtooth,
			.feature = Feature::filter_routing,
			.output_stage = OutputStageMode::none,
			.expected_hash = 0xb74793c0305f1c8dULL},
		CaseSpec{.name = "sid_adsr_delay_bug_output_stage_none",
			.feature = Feature::gate_retrigger,
			.enable_sid_adsr_delay_bug = true,
			.output_stage = OutputStageMode::none,
			.expected_hash = 0x84e4d11709623487ULL},
		CaseSpec{.name = "release_from_sustain_level_output_stage_none",
			.release_from_sustain_level = true,
			.output_stage = OutputStageMode::none,
			.expected_hash = 0x1f3b1c5e1d4f8255ULL},
		CaseSpec{.name = "lfos_output_stage_none",
			.feature = Feature::lfos,
			.output_stage = OutputStageMode::none,
			.expected_hash = 0xba21a805921cac1fULL},
	};
}
