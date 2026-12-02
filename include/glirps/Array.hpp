#pragma once

/// @file
/// Fixed-size array type used at the library boundary.

#include <algorithm>
#include <array>
#include <cassert>
#include <cstddef>
#include <stdexcept>
#include <utility>

namespace glirps::shims
{
	/// @defgroup shims C++ Shims
	/// Layout-guaranteed stand-ins for standard library types, and the RAII
	/// `Handle` wrapper.

	/// A fixed-size array of `N` `T` values, an aggregate over `T[N]` so brace
	/// initialization works as for `std::array`. Stands in for `std::array`:
	/// the layout is exactly `T[N]`, which the standard does not guarantee for
	/// `std::array`. It offers a subset of `std::array`'s interface; the
	/// members it has match `std::array` in name and semantics. Standard-layout
	/// and trivially copyable when `T` is.
	///
	/// It supports the tuple protocol, as `std::array` does, so structured
	/// bindings such as `auto [x, y, z] = array;` name its values. `get<I>` is
	/// found by argument-dependent lookup: call `get<I>(array)` without a
	/// namespace, after `using std::get;` in code that also handles standard
	/// types. `std::get<I>` does not accept an `Array`.
	/// @ingroup shims
	template<typename T, std::size_t N>
	struct Array
	{
		static_assert(N > 0, "Array requires at least one element.");

		// NOLINTBEGIN(cppcoreguidelines-avoid-c-arrays, modernize-avoid-c-arrays,
		// cppcoreguidelines-pro-bounds-array-to-pointer-decay, cppcoreguidelines-pro-bounds-pointer-arithmetic,
		// cppcoreguidelines-pro-bounds-constant-array-index): `Array` is the raw `T[N]` that stands in for
		// `std::array`, so its members index, decay, and step through that array on purpose. Indexed access
		// checks its index with `assert` or `at()`.

		/// The stored values.
		T elements[N];

		/// @param source The values to copy.
		/// @return An `Array` holding a copy of each value of `source`.
		[[nodiscard]] static constexpr Array fromStdArray(const std::array<T, N>& source)
		{
			Array result{};
			std::copy(source.begin(), source.end(), result.elements);
			return result;
		}

		/// @return A `std::array` holding a copy of each value.
		[[nodiscard]] constexpr explicit operator std::array<T, N>() const
		{
			std::array<T, N> result{};
			std::copy(elements, elements + N, result.begin());
			return result;
		}

		/// @return Pointer to the first value.
		[[nodiscard]] constexpr T* data() noexcept { return elements; }

		/// @return Pointer to the first value.
		[[nodiscard]] constexpr const T* data() const noexcept { return elements; }

		/// @return The number of values, `N`.
		[[nodiscard]] constexpr std::size_t size() const noexcept { return N; }

		/// Returns the value at `index`. `index` must be less than `N`; debug
		/// builds assert it.
		/// @param index Position of the value.
		/// @return Reference to the value at `index`.
		[[nodiscard]] constexpr T& operator[](std::size_t index) noexcept
		{
			assert(index < N);
			return elements[index];
		}

		/// Returns the value at `index`. `index` must be less than `N`; debug
		/// builds assert it.
		/// @param index Position of the value.
		/// @return Reference to the value at `index`.
		[[nodiscard]] constexpr const T& operator[](std::size_t index) const noexcept
		{
			assert(index < N);
			return elements[index];
		}

		/// Returns the value at `index`, throwing `std::out_of_range` when
		/// `index` is not less than `N`. Not usable from `noexcept` code.
		/// @param index Position of the value.
		/// @return Reference to the value at `index`.
		[[nodiscard]] constexpr T& at(std::size_t index)
		{
			if (index >= N)
			{
				throw std::out_of_range("Array::at: index out of range");
			}
			return elements[index];
		}

		/// Returns the value at `index`, throwing `std::out_of_range` when
		/// `index` is not less than `N`. Not usable from `noexcept` code.
		/// @param index Position of the value.
		/// @return Reference to the value at `index`.
		[[nodiscard]] constexpr const T& at(std::size_t index) const
		{
			if (index >= N)
			{
				throw std::out_of_range("Array::at: index out of range");
			}
			return elements[index];
		}

		/// @return Reference to the first value.
		[[nodiscard]] constexpr T& front() noexcept { return elements[0]; }

		/// @return Reference to the first value.
		[[nodiscard]] constexpr const T& front() const noexcept { return elements[0]; }

		/// @return Reference to the last value.
		[[nodiscard]] constexpr T& back() noexcept { return elements[N - 1]; }

		/// @return Reference to the last value.
		[[nodiscard]] constexpr const T& back() const noexcept { return elements[N - 1]; }

		/// @return Pointer to the first value.
		[[nodiscard]] constexpr T* begin() noexcept { return elements; }

		/// @return Pointer to the first value.
		[[nodiscard]] constexpr const T* begin() const noexcept { return elements; }

		/// @return Pointer one past the last value.
		[[nodiscard]] constexpr T* end() noexcept { return elements + N; }

		/// @return Pointer one past the last value.
		[[nodiscard]] constexpr const T* end() const noexcept { return elements + N; }

		/// Assigns `value` to every element.
		/// @param value The value to store in each element.
		constexpr void fill(const T& value) { std::fill(elements, elements + N, value); }

		// NOLINTEND(cppcoreguidelines-avoid-c-arrays, modernize-avoid-c-arrays,
		// cppcoreguidelines-pro-bounds-array-to-pointer-decay, cppcoreguidelines-pro-bounds-pointer-arithmetic,
		// cppcoreguidelines-pro-bounds-constant-array-index)
	};

	/// @tparam I Position of the value, checked at compile time.
	/// @param array The array to read.
	/// @return Reference to the value at `I`.
	/// @relates Array
	/// @ingroup shims
	template<std::size_t I, typename T, std::size_t N>
	[[nodiscard]] constexpr T& get(Array<T, N>& array) noexcept
	{
		static_assert(I < N, "Array index out of range.");
		return array.elements[I];
	}

	/// @tparam I Position of the value, checked at compile time.
	/// @param array The array to read.
	/// @return Reference to the value at `I`.
	/// @relates Array
	/// @ingroup shims
	template<std::size_t I, typename T, std::size_t N>
	[[nodiscard]] constexpr const T& get(const Array<T, N>& array) noexcept
	{
		static_assert(I < N, "Array index out of range.");
		return array.elements[I];
	}

	/// @tparam I Position of the value, checked at compile time.
	/// @param array The temporary array to take the value from.
	/// @return Rvalue reference to the value at `I`.
	/// @relates Array
	/// @ingroup shims
	template<std::size_t I, typename T, std::size_t N>
	[[nodiscard]] constexpr T&& get(Array<T, N>&& array) noexcept
	{
		static_assert(I < N, "Array index out of range.");
		return std::move(array).elements[I];
	}
}

/// @cond
// The rest of the tuple protocol.
template<typename T, std::size_t N>
struct std::tuple_size<glirps::shims::Array<T, N>> : std::integral_constant<std::size_t, N>
{
};

template<std::size_t I, typename T, std::size_t N>
struct std::tuple_element<I, glirps::shims::Array<T, N>>
{
	static_assert(I < N, "Array index out of range.");
	using type = T;
};
/// @endcond
