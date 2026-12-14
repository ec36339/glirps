#pragma once

/// @file
/// Enum-keyed parameters of a synth and of a block renderer: the keys, their
/// typed form, the errors, and the results of setting, getting, and applying
/// them. The functions are declared in `glirps.hpp` and `glirps_render.hpp`.
/// `docs/api-conventions.md` gives the rules by which keys and value types are
/// added.

#include <cstdint>
#include <type_traits>
#include <utility>

namespace glirps
{
	/// The key of a parameter. Keys are only appended, and a key keeps its
	/// number and its meaning. A synth and a block renderer share the keys. A
	/// function given a key that the object does not have reports
	/// `ParameterError::unknown_key`.
	// Keys are appended for good, and a smaller type could not be widened later without breaking the ABI.
	// NOLINTNEXTLINE(performance-enum-size): see above.
	enum class SynthParameter : std::uint32_t
	{
		/// The output sample rate, in hertz: an integer from
		/// `min_sample_rate_hz` to `max_sample_rate_hz`. A synth has no
		/// default; a block renderer starts with the rate it was created with.
		sample_rate_hz,
		/// The internal oversampling factor: an integer from 1 to
		/// `max_oversampling_factor`. Oscillators, envelopes, and filter run at
		/// this multiple of the sample rate, so CPU cost grows with it. The
		/// default is `default_oversampling_factor`; a block renderer starts with
		/// the factor it was created with.
		oversampling_factor,
		/// The stage after the mixer, an `OutputStageMode`. The default is
		/// `OutputStageMode::c64`. Applying a change of this key alone keeps
		/// sounds playing; it clears the state of the stage's filters.
		output_stage,
	};

	/// What the output stage does to the mixer's output, the last step of
	/// rendering. Values are only appended.
	enum class OutputStageMode : std::uint8_t
	{
		/// Filters every channel as the output of the C64 board does: a
		/// one-pole high-pass at 16 Hz, which removes DC, then a one-pole
		/// low-pass at 16 kHz. Each has its -3 dB point at that frequency. At
		/// sample rates of 32000 Hz and below the low-pass is left out, as
		/// 16 kHz is at or above the Nyquist frequency.
		c64,
		/// Passes the output unchanged, with any DC offset of the voices.
		none,
	};

	/// Why setting, getting, or applying a parameter failed. Values are only
	/// appended; handle values that this header does not name.
	enum class ParameterError : std::uint8_t
	{
		/// The object has no parameter with this key.
		unknown_key,
		/// The key's values are not carried by this function's value type.
		type_mismatch,
		/// The key takes integers, and the value has a fractional part.
		not_integral,
		/// The value is outside the key's range. NaN and infinities are outside
		/// every range.
		out_of_range,
		/// The applied value cannot be represented in this function's value type.
		not_representable,
		/// A parameter without a default has never been set.
		not_set,
		/// Applying needed memory that could not be allocated.
		allocation_failure,
	};

	/// The outcome of setting a parameter. On failure nothing was staged, and the
	/// error is also kept until the next apply, which reports it. Trivially
	/// copyable and standard-layout.
	struct ParameterSetResult final
	{
		/// The reason for failure. Meaningful only when the result is falsy.
		ParameterError error{};
		/// Whether the value was staged.
		bool ok = false;

		/// Returns true on success.
		[[nodiscard]] explicit operator bool() const noexcept { return ok; }
	};

	/// The outcome of applying the staged parameters. On failure nothing was
	/// applied, except after `ParameterError::allocation_failure`, after which
	/// the object must be configured again before it is used. Trivially
	/// copyable and standard-layout.
	struct ParameterApplyResult final
	{
		/// The reason for failure: the first error of a set since the last apply,
		/// or an error of the apply itself. Meaningful only when the result is
		/// falsy.
		ParameterError error{};
		/// The parameter that `error` concerns. Meaningful only when the result
		/// is falsy.
		SynthParameter key{};
		/// Whether the staged values were applied.
		bool ok = false;

		/// Returns true on success.
		[[nodiscard]] explicit operator bool() const noexcept { return ok; }
	};

	/// The outcome of getting a parameter as a `double`. Trivially copyable and
	/// standard-layout.
	struct ParameterF64Result final
	{
		/// The applied value. Meaningful only when the result is truthy.
		double value = 0.0;
		/// The reason for failure. Meaningful only when the result is falsy.
		ParameterError error{};
		/// Whether `value` holds the applied value.
		bool ok = false;

		/// Returns true on success.
		[[nodiscard]] explicit operator bool() const noexcept { return ok; }
	};

	/// The outcome of getting a parameter through its typed key. Created only by
	/// the inline templates of the headers, so it is no part of the ABI.
	/// @tparam T The value type of the key.
	template<class T>
	struct ParameterResult final
	{
		/// The applied value. Meaningful only when the result is truthy.
		T value{};
		/// The reason for failure. Meaningful only when the result is falsy.
		ParameterError error{};
		/// Whether `value` holds the applied value.
		bool ok = false;

		/// Returns true on success.
		[[nodiscard]] explicit operator bool() const noexcept { return ok; }
	};

	/// A parameter key together with the type of its values. The typed setters
	/// and getters take it, so that a value of the wrong type does not compile.
	/// The type of an existing key never changes.
	/// @tparam T The value type of the key.
	template<class T>
	struct ParameterKey final
	{
		/// The key.
		SynthParameter id;
	};

	/// The typed parameter keys.
	namespace parameters
	{
		/// @copydoc SynthParameter::sample_rate_hz
		inline constexpr ParameterKey<std::uint32_t> sample_rate_hz{SynthParameter::sample_rate_hz};
		/// @copydoc SynthParameter::oversampling_factor
		inline constexpr ParameterKey<std::uint32_t> oversampling_factor{SynthParameter::oversampling_factor};
		/// @copydoc SynthParameter::output_stage
		inline constexpr ParameterKey<OutputStageMode> output_stage{SynthParameter::output_stage};
	}

	/// Helpers of the inline templates. No part of the API.
	namespace detail
	{
		/// True when a `From` converts to a `To` without narrowing.
		/// @tparam From The type of the value given.
		/// @tparam To The value type of the key.
		template<class From, class To>
		concept ConvertsWithoutNarrowing = requires(From&& from) { To{std::forward<From>(from)}; };

		/// True for the value types that the `F64` functions carry.
		/// @tparam T The value type of a key.
		template<class T>
		concept F64Value = std::is_arithmetic_v<T> || std::is_enum_v<T>;

		/// Converts a value to the `double` that the `F64` functions take.
		/// @tparam T The value type of the key.
		/// @param value The value.
		/// @return The value as a `double`; enums give their underlying value.
		template<F64Value T>
		[[nodiscard]] constexpr double toF64(T value) noexcept
		{
			if constexpr (std::is_enum_v<T>)
				return static_cast<double>(static_cast<std::underlying_type_t<T>>(value));
			else
				return static_cast<double>(value);
		}

		/// Converts a value that an `F64` getter returned back to its key's type.
		/// The library returns only values that the key's type represents.
		/// @tparam T The value type of the key.
		/// @param value The value an `F64` getter returned.
		/// @return The value as a `T`.
		template<F64Value T>
		[[nodiscard]] constexpr T fromF64(double value) noexcept
		{
			if constexpr (std::is_enum_v<T>)
				return static_cast<T>(static_cast<std::underlying_type_t<T>>(value));
			else
				return static_cast<T>(value);
		}

		/// Turns the result of an `F64` getter into the typed result.
		/// @tparam T The value type of the key.
		/// @param result The result of an `F64` getter.
		/// @return The same outcome, with the value as a `T`.
		template<F64Value T>
		[[nodiscard]] constexpr ParameterResult<T> toTyped(const ParameterF64Result& result) noexcept
		{
			if (!result)
				return ParameterResult<T>{.error = result.error};
			return ParameterResult<T>{.value = fromF64<T>(result.value), .ok = true};
		}
	}
}
