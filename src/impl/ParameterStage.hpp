#pragma once

#include "glirps/constants.hpp"
#include "glirps/parameters.hpp"

#include <cmath>
#include <cstdint>
#include <expected>
#include <optional>
#include <utility>

namespace glirps::impl
{
	// The applied value of every parameter that a synth and a block renderer
	// share. A sample rate of zero means none has been applied.
	struct ParameterValues
	{
		std::uint32_t sample_rate_hz = 0;
		std::uint32_t oversampling_factor = default_oversampling_factor;
		OutputStageMode output_stage = OutputStageMode::c64;

		friend bool operator==(const ParameterValues&, const ParameterValues&) = default;
	};

	// An error of a set, kept until the next apply, with the key it concerns.
	struct ParameterFailure
	{
		ParameterError error{};
		SynthParameter key{};
	};

	// Checks `value` for `key` and returns it as the key's integer. Shared by
	// the stage and by the creation of a block renderer.
	[[nodiscard]] inline std::expected<std::uint32_t, ParameterError> checkParameter(SynthParameter key,
		double value) noexcept
	{
		double min = 0.0;
		double max = 0.0;
		switch (key)
		{
		case SynthParameter::sample_rate_hz:
			min = min_sample_rate_hz;
			max = max_sample_rate_hz;
			break;
		case SynthParameter::oversampling_factor:
			min = 1.0;
			max = max_oversampling_factor;
			break;
		case SynthParameter::output_stage:
			min = 0.0;
			max = static_cast<double>(std::to_underlying(OutputStageMode::none));
			break;
		default:
			return std::unexpected(ParameterError::unknown_key);
		}
		// NaN fails both comparisons, so it is out of range too.
		if (!(value >= min && value <= max))
			return std::unexpected(ParameterError::out_of_range);
		if (std::trunc(value) != value)
			return std::unexpected(ParameterError::not_integral);
		return static_cast<std::uint32_t>(value);
	}

	// The staged parameters of one object and the first error of a set since the
	// last apply. Fixed size: setting and applying allocate nothing here.
	// Control side.
	class ParameterStage
	{
	public:
		// Checks and stages `value`. A failure stages nothing and is kept, unless
		// an earlier one is kept already.
		ParameterSetResult set(SynthParameter key, double value) noexcept
		{
			const std::expected<std::uint32_t, ParameterError> checked = checkParameter(key, value);
			if (!checked)
			{
				if (!failure_)
					failure_ = ParameterFailure{.error = checked.error(), .key = key};
				return ParameterSetResult{.error = checked.error()};
			}
			switch (key)
			{
			case SynthParameter::sample_rate_hz:
				sample_rate_hz_ = *checked;
				break;
			case SynthParameter::oversampling_factor:
				oversampling_factor_ = *checked;
				break;
			case SynthParameter::output_stage:
				output_stage_ = static_cast<OutputStageMode>(*checked);
				break;
			}
			return ParameterSetResult{.ok = true};
		}

		// Returns the kept error of a set, if any, and forgets it.
		[[nodiscard]] std::optional<ParameterFailure> takeFailure() noexcept
		{
			const std::optional<ParameterFailure> failure = failure_;
			failure_.reset();
			return failure;
		}

		// Returns `applied` with every staged value put in.
		[[nodiscard]] ParameterValues over(ParameterValues applied) const noexcept
		{
			if (sample_rate_hz_)
				applied.sample_rate_hz = *sample_rate_hz_;
			if (oversampling_factor_)
				applied.oversampling_factor = *oversampling_factor_;
			if (output_stage_)
				applied.output_stage = *output_stage_;
			return applied;
		}

		// Forgets every staged value and the kept error.
		void clear() noexcept { *this = ParameterStage{}; }

	private:
		std::optional<std::uint32_t> sample_rate_hz_;
		std::optional<std::uint32_t> oversampling_factor_;
		std::optional<OutputStageMode> output_stage_;
		std::optional<ParameterFailure> failure_;
	};

	// Returns the applied value of `key` as a `double`.
	[[nodiscard]] inline ParameterF64Result getParameterF64(const ParameterValues& applied, SynthParameter key) noexcept
	{
		switch (key)
		{
		case SynthParameter::sample_rate_hz:
			if (applied.sample_rate_hz == 0)
				return ParameterF64Result{.error = ParameterError::not_set};
			return ParameterF64Result{.value = static_cast<double>(applied.sample_rate_hz), .ok = true};
		case SynthParameter::oversampling_factor:
			return ParameterF64Result{.value = static_cast<double>(applied.oversampling_factor), .ok = true};
		case SynthParameter::output_stage:
			return ParameterF64Result{.value = static_cast<double>(std::to_underlying(applied.output_stage)),
				.ok = true};
		default:
			return ParameterF64Result{.error = ParameterError::unknown_key};
		}
	}
}
