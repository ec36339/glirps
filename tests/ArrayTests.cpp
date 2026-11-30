#include "glirps/Array.hpp"

#include <gtest/gtest.h>

#include <array>
#include <cstddef>
#include <stdexcept>
#include <tuple>
#include <type_traits>
#include <utility>

namespace
{
	constexpr glirps::shims::Array<int, 3> sample{{7, 8, 9}};

	constexpr int sumOf(const glirps::shims::Array<int, 3>& values)
	{
		int total = 0;
		for (const int value : values)
		{
			total += value;
		}
		return total;
	}

	constexpr glirps::shims::Array<int, 3> filledWith(int value)
	{
		glirps::shims::Array<int, 3> values{};
		values.fill(value);
		return values;
	}

	constexpr glirps::shims::Array<int, 3> withMiddleSet(int value)
	{
		glirps::shims::Array<int, 3> values = sample;
		values.at(1) = value;
		values.front() = values.front() + 1;
		values.back() = values.back() + 1;
		return values;
	}
}

// `Array` mirrors the `std::array` members it has. All of it is `constexpr`, so
// the checks below are evaluated at compile time.
static_assert(glirps::shims::Array<float, 5>{}.size() == 5);
static_assert(sample.elements[0] == 7 && sample.elements[1] == 8 && sample.elements[2] == 9);
// `operator[]` is the unit under test here, so the unchecked-access lint is
// disabled for this one line; every other access in this file uses `at()`.
// NOLINTNEXTLINE(cppcoreguidelines-pro-bounds-avoid-unchecked-container-access)
static_assert(sample[1] == 8);
static_assert(sample.at(2) == 9);
static_assert(sample.front() == 7);
static_assert(sample.back() == 9);
static_assert(sample.data() == sample.begin());
static_assert(sample.end() - sample.begin() == 3);
static_assert(sumOf(sample) == 24);
static_assert(filledWith(5).front() == 5 && filledWith(5).at(1) == 5 && filledWith(5).back() == 5);
static_assert(withMiddleSet(30).front() == 8 && withMiddleSet(30).at(1) == 30 && withMiddleSet(30).back() == 10);

// Conversion to and from `std::array` copies every element and is explicit.
static_assert(glirps::shims::Array<int, 3>::fromStdArray(std::array<int, 3>{{3, 2, 1}}).front() == 3);
static_assert(glirps::shims::Array<int, 3>::fromStdArray(std::array<int, 3>{{3, 2, 1}}).back() == 1);
static_assert(static_cast<std::array<int, 3>>(sample).front() == 7);
static_assert(static_cast<std::array<int, 3>>(sample).back() == 9);
static_assert(!std::is_convertible_v<glirps::shims::Array<int, 3>, std::array<int, 3>>);

// The tuple protocol: `get` is found by argument-dependent lookup, also where
// `std::get` is declared too.
namespace
{
	constexpr int sumOfBindings()
	{
		const auto [first, second, third] = sample;
		return first * 100 + second * 10 + third;
	}

	constexpr int sumAfterWriteThroughBinding()
	{
		glirps::shims::Array<int, 3> values = sample;
		auto& [first, second, third] = values;
		second = 1;
		return values.at(0) + values.at(1) + values.at(2);
	}

	constexpr int sumOfSecondValues()
	{
		using std::get;
		return get<1>(sample) + get<1>(std::array<int, 2>{{1, 2}});
	}
}
static_assert(std::tuple_size_v<glirps::shims::Array<int, 3>> == 3);
static_assert(std::is_same_v<std::tuple_element_t<2, glirps::shims::Array<float, 3>>, float>);
static_assert(get<0>(sample) == 7 && get<2>(sample) == 9);
static_assert(sumOfBindings() == 789);
static_assert(sumAfterWriteThroughBinding() == 17);
static_assert(sumOfSecondValues() == 10);
static_assert(std::is_same_v<decltype(get<0>(std::declval<glirps::shims::Array<int, 3>&>())), int&>);
static_assert(std::is_same_v<decltype(get<0>(std::declval<const glirps::shims::Array<int, 3>&>())), const int&>);
static_assert(std::is_same_v<decltype(get<0>(std::declval<glirps::shims::Array<int, 3>&&>())), int&&>);

TEST(ArrayTests, At_IndexNotLessThanSize_ThrowsOutOfRange)
{
	// ARRANGE
	glirps::shims::Array<int, 3> values{{1, 2, 3}};

	// ACT & ASSERT
	EXPECT_THROW(std::ignore = values.at(3), std::out_of_range);
}

TEST(ArrayTests, At_IndexLessThanSize_WritesThroughToElement)
{
	// ARRANGE
	glirps::shims::Array<int, 3> values{{1, 2, 3}};

	// ACT
	values.at(1) = 20;

	// ASSERT
	EXPECT_EQ(values.at(1), 20);
}
