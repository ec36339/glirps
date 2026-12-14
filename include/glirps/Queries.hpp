#pragma once

/// @file
/// Enum-keyed queries of read-only information about a synth: the keys, their
/// typed form, the errors, and the results. The functions are declared in
/// `glirps.hpp`. `docs/api-conventions.md` gives the rules by which keys and
/// value types are added.

#include "Parameters.hpp"

#include <cstdint>

namespace glirps
{
	/// The key of a query. Keys are only appended, and a key keeps its number
	/// and its meaning. A function given a key that it does not know reports
	/// `QueryError::unknown_key`.
	// Keys are appended for good, and a smaller type could not be widened later without breaking the ABI.
	// NOLINTNEXTLINE(performance-enum-size): see above.
	enum class SynthQuery : std::uint32_t
	{
		/// The highest `GritProfile::tick_multiplier` at which no two effective
		/// ticks fall in the same sub-block, at the applied sample rate: an
		/// integer from 1 to `max_tick_multiplier`. Above it, a value can change
		/// at most once per sub-block. It is
		/// `min(max_tick_multiplier, floor(sample_rate_hz / (control_grid_base_rate_hz * sub_block_frame_count)))`:
		/// 13 at 44100 Hz, 15 at 48000 Hz, and `max_tick_multiplier` from
		/// 51200 Hz. Needs an applied sample rate.
		max_collision_free_tick_multiplier,
	};

	/// Why a query failed. Values are only appended; handle values that this
	/// header does not name.
	enum class QueryError : std::uint8_t
	{
		/// The function knows no query with this key.
		unknown_key,
		/// The key's values are not carried by this function's value type.
		type_mismatch,
		/// The value cannot be represented in this function's value type.
		not_representable,
		/// The query needs a setting that has never been applied, such as the
		/// sample rate.
		not_configured,
	};

	/// The outcome of a query as a `double`. Trivially copyable and
	/// standard-layout.
	struct QueryF64Result final
	{
		/// The value. Meaningful only when the result is truthy.
		double value = 0.0;
		/// The reason for failure. Meaningful only when the result is falsy.
		QueryError error{};
		/// Whether `value` holds the answer.
		bool ok = false;

		/// Returns true on success.
		[[nodiscard]] explicit operator bool() const noexcept { return ok; }
	};

	/// The outcome of a query through its typed key. Created only by the inline
	/// templates of the headers, so it is no part of the ABI.
	/// @tparam T The value type of the key.
	template<class T>
	struct QueryResult final
	{
		/// The value. Meaningful only when the result is truthy.
		T value{};
		/// The reason for failure. Meaningful only when the result is falsy.
		QueryError error{};
		/// Whether `value` holds the answer.
		bool ok = false;

		/// Returns true on success.
		[[nodiscard]] explicit operator bool() const noexcept { return ok; }
	};

	/// A query key together with the type of its values. The typed query
	/// takes it, so that the result carries the key's type. The type of an
	/// existing key never changes.
	/// @tparam T The value type of the key.
	template<class T>
	struct QueryKey final
	{
		/// The key.
		SynthQuery id;
	};

	/// The typed query keys.
	namespace queries
	{
		/// @copydoc SynthQuery::max_collision_free_tick_multiplier
		inline constexpr QueryKey<std::uint32_t> max_collision_free_tick_multiplier{
			SynthQuery::max_collision_free_tick_multiplier};
	}

	/// Helpers of the inline templates. No part of the API.
	namespace detail
	{
		/// Turns the result of an `F64` query into the typed result.
		/// @tparam T The value type of the key.
		/// @param result The result of an `F64` query.
		/// @return The same outcome, with the value as a `T`.
		template<F64Value T>
		[[nodiscard]] constexpr QueryResult<T> toTyped(const QueryF64Result& result) noexcept
		{
			if (!result)
				return QueryResult<T>{.error = result.error};
			return QueryResult<T>{.value = fromF64<T>(result.value), .ok = true};
		}
	}
}
