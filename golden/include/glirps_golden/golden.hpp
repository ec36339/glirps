#pragma once

// The golden render checks: renders fixed sound programs and hashes the output,
// so that a build of GLIRPS can be compared with the hashes that its CI uses.
// Needs C++23. See `docs/golden-checks.md`.

#include "detail/cases.hpp"
#include "detail/render.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <format>
#include <span>
#include <string>
#include <string_view>
#include <utility>

// Defines `_LIBCPP_VERSION` with libc++, whatever was included before.
#include <version>

namespace glirps::golden
{
	// Whether the stored hashes can be compared with this build. They come from
	// Clang with libc++ on x86-64 Linux. It does not promise that they match.
#if defined(__linux__) && defined(__x86_64__) && defined(__clang__) && defined(_LIBCPP_VERSION)
	inline constexpr bool hashes_comparable = true;
#else
	inline constexpr bool hashes_comparable = false;
#endif

	// One golden case. Read it through its member functions only. Constructing
	// one is not supported.
	class Case
	{
	public:
		constexpr explicit Case(const detail::CaseSpec& spec) noexcept
			: spec_(&spec)
		{
		}

		[[nodiscard]] constexpr std::string_view name() const noexcept { return spec_->name; }

		// The hash that CI expects from `renderCaseHash`.
		[[nodiscard]] constexpr std::uint64_t expectedHash() const noexcept { return spec_->expected_hash; }

	private:
		const detail::CaseSpec* spec_;
	};

	namespace detail
	{
		template<std::size_t... Indices>
		[[nodiscard]] constexpr auto makeCases(std::index_sequence<Indices...> /*indices*/) noexcept
		{
			return std::array{Case(std::get<Indices>(case_specs))...};
		}

		inline constexpr auto all_cases = makeCases(std::make_index_sequence<case_specs.size()>{});
	}

	// All cases.
	[[nodiscard]] constexpr std::span<const Case> cases() noexcept { return detail::all_cases; }

	// Renders the case called `name` and returns the hash of its output, or a
	// message that says why there is none.
	[[nodiscard]] inline std::expected<std::uint64_t, std::string> renderCaseHash(std::string_view name)
	{
		for (const detail::CaseSpec& spec : detail::case_specs)
		{
			if (spec.name != name)
				continue;
			const auto samples = detail::renderCase(spec);
			if (!samples)
				return std::unexpected(detail::describe(samples.error()));
			return detail::hashPcm16(*samples);
		}
		return std::unexpected(std::format("No golden case is called '{}'", name));
	}
}
