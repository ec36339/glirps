#include "impl/GritStage.hpp"

#include "glirps/GritProfile.hpp"
#include "glirps/ParameterBlock.hpp"

#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <limits>
#include <numbers>

namespace
{
	// The span of one quantized field's lattice: its floor and the range the
	// bit depth splits into steps.
	struct LatticeSpan
	{
		const char* name;
		float floor;
		float range;
	};

	constexpr std::array<LatticeSpan, 5> lattice_spans{{
		{.name = "cutoff",
			.floor = glirps::impl::detail::sid_cutoff_reference_floor_hz,
			.range = glirps::impl::detail::sid_cutoff_reference_ceiling_hz
				- glirps::impl::detail::sid_cutoff_reference_floor_hz},
		{.name = "resonance",
			.floor = glirps::resonance_q_floor,
			.range = glirps::resonance_q_ceiling - glirps::resonance_q_floor},
		{.name = "gain", .floor = glirps::gain_floor, .range = glirps::gain_authored_ceiling - glirps::gain_floor},
		{.name = "pulse width",
			.floor = glirps::pulse_width_floor,
			.range = glirps::pulse_width_ceiling - glirps::pulse_width_floor},
		{.name = "pitch",
			.floor = glirps::frequency_hz_floor,
			.range = glirps::impl::detail::sid_pitch_reference_range_hz},
	}};

	constexpr std::array<glirps::SteppingMode, 2> stepping_modes{glirps::SteppingMode::truncate,
		glirps::SteppingMode::round};

	// The exact step of a lattice, free of the rounding of the `float` step
	// the grit stage computes.
	double exactStep(const LatticeSpan& span, std::uint32_t bits, float grit_scale)
	{
		const auto levels = static_cast<double>((std::uint64_t{1} << bits) - 1);
		return static_cast<double>(grit_scale) * static_cast<double>(span.range) / levels;
	}

	// The last whole step within the span.
	std::uint64_t topStep(const LatticeSpan& span, double step)
	{
		return static_cast<std::uint64_t>(std::floor((static_cast<double>(span.range) / step) + 1e-6));
	}

	// The `float` nearest to the point `units` steps above the floor.
	float latticeValue(const LatticeSpan& span, double step, double units)
	{
		return static_cast<float>(static_cast<double>(span.floor) + (units * step));
	}

	// Visits every whole step near both ends of a lattice up to `top`, and an
	// even sample of those between.
	template<typename Visitor>
	void forSampledSteps(std::uint64_t top, Visitor visit)
	{
		constexpr std::uint64_t dense = 256;
		const std::uint64_t stride = std::max<std::uint64_t>(1, top / 512);
		for (std::uint64_t k = 0; k <= top; k += (k < dense || k + dense > top) ? 1 : stride)
			visit(k);
	}

	// A block with distinct, non-lattice values on every quantized field, used
	// by the identity-transform and different-output tests.
	glirps::ParameterBlock arbitraryBlock()
	{
		glirps::ParameterBlock block{};
		block.cutoff_hz = 5000.37f;
		block.resonance_q = std::numbers::pi_v<float>;
		block.output_gain = 0.6789f;
		block.voice_count = 1;
		block.voices.at(0).frequency_hz = 261.6256f;
		block.voices.at(0).pulse_width = 0.37123f;
		block.voices.at(0).gain = 0.5555f;
		return block;
	}

	// The reference cutoff bit depth over the SID-reference cutoff range
	// gives a step of ~5.8 Hz. Bucket 1000 spans
	// roughly [5877.1, 5882.9); these two sit mid-bucket, 1 Hz apart, clear
	// of both edges, so they are expected to collapse.
	constexpr float cutoff_mid_bucket_1000_a_hz = 5879.0f;
	constexpr float cutoff_mid_bucket_1000_b_hz = 5880.0f;

	// A 55 Hz base pitch and a +0.2 Hz offset, larger than the
	// SID-reference pitch step (~0.06 Hz).
	constexpr float wobble_base_frequency_hz = 55.0f;
	constexpr float wobble_offset_hz = 0.2f;

	// A 0.05 gain delta: smaller than the 4-bit `output_gain` step (~0.067),
	// larger than the 8-bit per-voice `gain` step (~0.0039).
	constexpr float gain_delta_lower = 0.60f;
	constexpr float gain_delta_higher = 0.65f;
}

// Two cutoff values inside one quantization step at the reference bit depths
// collapse to the same value.
TEST(GritStageTests, ApplyGrit_TwoCutoffsWithinOneStep_CollapseToSameValue)
{
	// ARRANGE
	const glirps::GritProfile profile{};
	glirps::ParameterBlock block_a{};
	block_a.voice_count = 1;
	block_a.cutoff_hz = cutoff_mid_bucket_1000_a_hz;
	glirps::ParameterBlock block_b{};
	block_b.voice_count = 1;
	block_b.cutoff_hz = cutoff_mid_bucket_1000_b_hz;

	// ACT
	glirps::impl::applyGrit(block_a, profile, 1.0f);
	glirps::impl::applyGrit(block_b, profile, 1.0f);

	// ASSERT
	EXPECT_FLOAT_EQ(block_a.cutoff_hz, block_b.cutoff_hz);
}

// Grit scale 0 is the identity transform: every parameter keeps full float
// resolution.
TEST(GritStageTests, ApplyGrit_ScaleZero_IsIdentityTransform)
{
	// ARRANGE
	const glirps::GritProfile profile{};
	glirps::ParameterBlock block = arbitraryBlock();
	const glirps::ParameterBlock original = block;

	// ACT
	glirps::impl::applyGrit(block, profile, 0.0f);

	// ASSERT
	EXPECT_FLOAT_EQ(block.cutoff_hz, original.cutoff_hz);
	EXPECT_FLOAT_EQ(block.resonance_q, original.resonance_q);
	EXPECT_FLOAT_EQ(block.output_gain, original.output_gain);
	EXPECT_FLOAT_EQ(block.voices.at(0).frequency_hz, original.voices.at(0).frequency_hz);
	EXPECT_FLOAT_EQ(block.voices.at(0).pulse_width, original.voices.at(0).pulse_width);
	EXPECT_FLOAT_EQ(block.voices.at(0).gain, original.voices.at(0).gain);
}

// The quantization step size at grit scale 0.5 lies strictly between the
// step sizes at 0 and 1 for each parameter: the scale interpolates the step
// size, so it sweeps rather than jumping at integer bit-depth boundaries.
TEST(GritStageTests, QuantizationStep_ScaleOneHalf_LiesStrictlyBetweenScaleZeroAndOne)
{
	using glirps::impl::detail::quantizationStep;

	// ARRANGE: an arbitrary bit depth and range, standing in for every
	// parameter class: the formula is the same for each.
	constexpr std::uint32_t bits = 11;
	constexpr float range = 100.0f;

	// ACT
	const float step_at_zero = quantizationStep(bits, range, 0.0f);
	const float step_at_half = quantizationStep(bits, range, 0.5f);
	const float step_at_one = quantizationStep(bits, range, 1.0f);

	// ASSERT
	EXPECT_GT(step_at_half, step_at_zero);
	EXPECT_LT(step_at_half, step_at_one);
}

// Pitch quantizes against the SID 6581's actual accumulator-derived
// resolution (~0.06 Hz at the reference 16-bit depth), not the full Nyquist
// band, so a sub-Hz wobble survives at grit scale 1.
// Asserts the exact quantized value `applyGrit` produces, derived
// independently through the same primitives with the SID reference range.
TEST(GritStageTests, ApplyGrit_ReferenceBitDepth_PitchStepMatchesSidResolution)
{
	using glirps::impl::detail::frequency_hz_floor;
	using glirps::impl::detail::quantizationStep;
	using glirps::impl::detail::quantize;
	using glirps::impl::detail::sid_pitch_reference_range_hz;

	// ARRANGE
	const glirps::GritProfile profile{};
	glirps::ParameterBlock lower{};
	lower.voice_count = 1;
	lower.voices.at(0).frequency_hz = wobble_base_frequency_hz;
	glirps::ParameterBlock higher{};
	higher.voice_count = 1;
	higher.voices.at(0).frequency_hz = wobble_base_frequency_hz + wobble_offset_hz;

	const float expected_step = quantizationStep(profile.bit_depths.pitch, sid_pitch_reference_range_hz, 1.0f);
	const float expected_lower_hz
		= quantize(wobble_base_frequency_hz, frequency_hz_floor, expected_step, profile.stepping_mode);
	const float expected_higher_hz = quantize(wobble_base_frequency_hz + wobble_offset_hz,
		frequency_hz_floor,
		expected_step,
		profile.stepping_mode);

	// ACT
	glirps::impl::applyGrit(lower, profile, 1.0f);
	glirps::impl::applyGrit(higher, profile, 1.0f);

	// ASSERT
	EXPECT_FLOAT_EQ(lower.voices.at(0).frequency_hz, expected_lower_hz);
	EXPECT_FLOAT_EQ(higher.voices.at(0).frequency_hz, expected_higher_hz);
	EXPECT_NE(expected_lower_hz, expected_higher_hz);
}

// Per-voice `gain` quantizes at the 8-bit envelope/DAC resolution, distinct
// from `output_gain`'s 4-bit master-volume resolution.
// Asserts exact quantized values for both fields, independently derived
// through the same primitives with each field's own reference bit depth.
TEST(GritStageTests, ApplyGrit_ReferenceBitDepth_VoiceGainFinerThanOutputGain)
{
	using glirps::impl::detail::gain_authored_ceiling;
	using glirps::impl::detail::gain_floor;
	using glirps::impl::detail::quantizationStep;
	using glirps::impl::detail::quantize;
	using glirps::impl::detail::sid_envelope_dac_bits;

	// ARRANGE
	const glirps::GritProfile profile{};
	glirps::ParameterBlock lower{};
	lower.output_gain = gain_delta_lower;
	lower.voice_count = 1;
	lower.voices.at(0).gain = gain_delta_lower;
	glirps::ParameterBlock higher{};
	higher.output_gain = gain_delta_higher;
	higher.voice_count = 1;
	higher.voices.at(0).gain = gain_delta_higher;

	const float expected_output_gain_step
		= quantizationStep(profile.bit_depths.gain, gain_authored_ceiling - gain_floor, 1.0f);
	const float expected_voice_gain_step
		= quantizationStep(sid_envelope_dac_bits, gain_authored_ceiling - gain_floor, 1.0f);
	const float expected_lower_output_gain
		= quantize(gain_delta_lower, gain_floor, expected_output_gain_step, profile.stepping_mode);
	const float expected_higher_output_gain
		= quantize(gain_delta_higher, gain_floor, expected_output_gain_step, profile.stepping_mode);
	const float expected_lower_voice_gain
		= quantize(gain_delta_lower, gain_floor, expected_voice_gain_step, profile.stepping_mode);
	const float expected_higher_voice_gain
		= quantize(gain_delta_higher, gain_floor, expected_voice_gain_step, profile.stepping_mode);

	// ACT
	glirps::impl::applyGrit(lower, profile, 1.0f);
	glirps::impl::applyGrit(higher, profile, 1.0f);

	// ASSERT
	EXPECT_FLOAT_EQ(lower.output_gain, expected_lower_output_gain);
	EXPECT_FLOAT_EQ(higher.output_gain, expected_higher_output_gain);
	EXPECT_FLOAT_EQ(lower.output_gain, higher.output_gain);
	EXPECT_FLOAT_EQ(lower.voices.at(0).gain, expected_lower_voice_gain);
	EXPECT_FLOAT_EQ(higher.voices.at(0).gain, expected_higher_voice_gain);
	EXPECT_NE(expected_lower_voice_gain, expected_higher_voice_gain);
}

// An off-lattice cutoff quantizes to the exact value the grit stage's
// primitives give over the SID-reference cutoff range, at the reference bit
// depth and grit scale 1.
TEST(GritStageTests, ApplyGrit_OffLatticeSidCutoff_QuantizesToExpectedValue)
{
	using glirps::impl::detail::quantizationStep;
	using glirps::impl::detail::quantize;
	using glirps::impl::detail::sid_cutoff_reference_ceiling_hz;
	using glirps::impl::detail::sid_cutoff_reference_floor_hz;

	// ARRANGE
	constexpr float off_lattice_cutoff_hz = 1234.5678f;
	const glirps::GritProfile profile{};
	glirps::ParameterBlock block{};
	block.voice_count = 1;
	block.cutoff_hz = off_lattice_cutoff_hz;
	const float expected_step = quantizationStep(profile.bit_depths.cutoff,
		sid_cutoff_reference_ceiling_hz - sid_cutoff_reference_floor_hz,
		1.0f);
	const float expected_cutoff_hz
		= quantize(off_lattice_cutoff_hz, sid_cutoff_reference_floor_hz, expected_step, profile.stepping_mode);

	// ACT
	glirps::impl::applyGrit(block, profile, 1.0f);

	// ASSERT
	EXPECT_FLOAT_EQ(block.cutoff_hz, expected_cutoff_hz);
	EXPECT_NE(expected_cutoff_hz, off_lattice_cutoff_hz);
}

// A value that lies on a step comes out unchanged, for every field's lattice,
// every allowed bit depth, and partial grit scales.
TEST(GritStageTests, Quantize_ValueOnStep_StaysUnchanged)
{
	for (const LatticeSpan& span : lattice_spans)
		for (std::uint32_t bits = 1; bits <= 24; ++bits)
			for (const float grit_scale : {1.0f, 0.75f, 0.7f, 0.5f, 0.3f, 0.25f, 0.125f, 0.01f})
			{
				// ARRANGE
				const double step = exactStep(span, bits, grit_scale);
				const float float_step = glirps::impl::detail::quantizationStep(bits, span.range, grit_scale);
				const std::uint64_t top = topStep(span, step);

				for (const glirps::SteppingMode mode : stepping_modes)
				{
					std::uint32_t moved = 0;
					forSampledSteps(top,
						[&](std::uint64_t k)
						{
							const float value = latticeValue(span, step, static_cast<double>(k));
							// ACT
							if (glirps::impl::detail::quantize(value, span.floor, float_step, mode) != value)
								++moved;
						});

					// ASSERT
					EXPECT_EQ(moved, 0u) << span.name << ", " << bits << " bits, grit scale " << grit_scale;
				}
			}
}

// A value clearly between two steps still snaps onto one, as the stepping mode
// says. Up to 16 bits, where `float` resolves every lattice well.
TEST(GritStageTests, Quantize_ValueBetweenSteps_SnapsPerSteppingMode)
{
	for (const LatticeSpan& span : lattice_spans)
		for (std::uint32_t bits = 1; bits <= 16; ++bits)
			for (const float grit_scale : {1.0f, 0.7f, 0.25f})
				for (const double fraction : {0.25, 0.75})
					for (const glirps::SteppingMode mode : stepping_modes)
					{
						// ARRANGE
						const double step = exactStep(span, bits, grit_scale);
						const float float_step = glirps::impl::detail::quantizationStep(bits, span.range, grit_scale);
						const double up = mode == glirps::SteppingMode::round && fraction > 0.5 ? 1.0 : 0.0;
						std::uint32_t wrong = 0;

						forSampledSteps(topStep(span, step) - 1,
							[&](std::uint64_t k)
							{
								const float value = latticeValue(span, step, static_cast<double>(k) + fraction);
								const float expected = latticeValue(span, step, static_cast<double>(k) + up);
								const float allowed = 4.0f * std::numeric_limits<float>::epsilon()
									* std::max(std::fabs(value), std::fabs(span.floor));
								// ACT
								const float actual
									= glirps::impl::detail::quantize(value, span.floor, float_step, mode);
								if (std::fabs(actual - expected) > allowed)
									++wrong;
							});

						// ASSERT
						EXPECT_EQ(wrong, 0u) << span.name << ", " << bits << " bits, grit scale " << grit_scale
											 << ", fraction " << fraction;
					}
}

// The full value of each quantized field stays full wherever it lies on a
// step, as at grit scales that divide 1 a whole number of times.
TEST(GritStageTests, ApplyGrit_FullValuesOnStep_StayFull)
{
	for (std::uint32_t bits = 1; bits <= 24; ++bits)
		for (const float grit_scale : {1.0f, 0.5f, 0.25f, 0.125f})
		{
			SCOPED_TRACE(testing::Message() << bits << " bits, grit scale " << grit_scale);
			// ARRANGE
			glirps::GritProfile profile{};
			profile.bit_depths = {.pitch = bits, .pulse_width = bits, .cutoff = bits, .resonance = bits, .gain = bits};
			const float full_pitch_hz = glirps::frequency_hz_floor + glirps::impl::detail::sid_pitch_reference_range_hz;
			glirps::ParameterBlock block{};
			block.cutoff_hz = glirps::impl::detail::sid_cutoff_reference_ceiling_hz;
			block.resonance_q = glirps::resonance_q_ceiling;
			block.output_gain = glirps::gain_authored_ceiling;
			block.voice_count = 1;
			block.voices.at(0).frequency_hz = full_pitch_hz;
			block.voices.at(0).pulse_width = glirps::pulse_width_ceiling;
			block.voices.at(0).gain = glirps::gain_authored_ceiling;

			// ACT
			glirps::impl::applyGrit(block, profile, grit_scale);

			// ASSERT
			EXPECT_EQ(block.cutoff_hz, glirps::impl::detail::sid_cutoff_reference_ceiling_hz);
			EXPECT_EQ(block.resonance_q, glirps::resonance_q_ceiling);
			EXPECT_EQ(block.output_gain, glirps::gain_authored_ceiling);
			EXPECT_EQ(block.voices.at(0).frequency_hz, full_pitch_hz);
			EXPECT_EQ(block.voices.at(0).pulse_width, glirps::pulse_width_ceiling);
			EXPECT_EQ(block.voices.at(0).gain, glirps::gain_authored_ceiling);
		}
}

// With the default profile, output gains of a whole number of fifteenths stay
// as they are.
TEST(GritStageTests, ApplyGrit_DefaultProfileOutputGainFifteenths_StayUnchanged)
{
	for (std::uint32_t k = 0; k <= 15; ++k)
	{
		SCOPED_TRACE(testing::Message() << k << " fifteenths");
		// ARRANGE
		const float output_gain = static_cast<float>(k) / 15.0f;
		glirps::ParameterBlock block{};
		block.output_gain = output_gain;

		// ACT
		glirps::impl::applyGrit(block, glirps::GritProfile{}, 1.0f);

		// ASSERT
		EXPECT_EQ(block.output_gain, output_gain);
	}
}

// Where full gain is not on a step, it snaps like any other value: at 4 bits
// and a grit scale of 0.7, a step is 0.7 / 15, and 21 steps are 0.98.
TEST(GritStageTests, ApplyGrit_FullGainBetweenSteps_SnapsLikeAnyValue)
{
	// ARRANGE
	glirps::ParameterBlock block{};
	block.output_gain = 1.0f;

	// ACT
	glirps::impl::applyGrit(block, glirps::GritProfile{}, 0.7f);

	// ASSERT
	EXPECT_NEAR(block.output_gain, 0.98f, 1e-6f);
}
