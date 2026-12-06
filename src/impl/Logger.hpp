#pragma once

#include "glirps/Environment.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <format>
#include <initializer_list>
#include <span>
#include <string_view>
#include <utility>

namespace glirps::impl
{
	// Capacity of the stack buffer a message is formatted into, including the
	// zero terminator. A longer message is truncated.
	inline constexpr std::size_t log_buffer_size = 256;

	// Starts the message reported in place of one that cannot be formatted,
	// followed by its format string.
	inline constexpr std::string_view unformatted_log_prefix = "Unformatted log message: ";

	// A copy of the consumer's log callback. Without one, every message is
	// dropped.
	class Logger
	{
	public:
		Logger() noexcept = default;

		// Reports to `callbacks`; a null `log` drops every message.
		explicit Logger(const LogCallbacks& callbacks) noexcept
			: callbacks_(callbacks)
		{
		}

		// Reports whether a message of `severity` would reach the callback.
		[[nodiscard]] bool isEnabled(LogSeverity severity) const noexcept
		{
			return callbacks_.log != nullptr && severity >= callbacks_.min_severity;
		}

		// Formats and reports one message. Returns before formatting when
		// `severity` is disabled. Formats into a stack buffer and allocates nothing.
		// A message that cannot be formatted is reported as
		// `unformatted_log_prefix` followed by its format string. As the format
		// string is checked at compile time, only a width or precision argument
		// out of range can make formatting fail.
		template<typename... Args>
		void log(LogSeverity severity, std::format_string<Args...> format, Args&&... args) const noexcept
		{
			if (!isEnabled(severity))
				return;
			std::array<char, log_buffer_size> buffer{};
			constexpr auto capacity = static_cast<std::ptrdiff_t>(log_buffer_size - 1);
			std::size_t length = 0;
			try
			{
				const auto result = std::format_to_n(buffer.begin(), capacity, format, std::forward<Args>(args)...);
				length = static_cast<std::size_t>(result.out - buffer.begin());
				buffer.at(length) = '\0';
			}
			catch (...)
			{
				length = writeUnformatted(buffer, format.get());
			}
			callbacks_.log(callbacks_.context, severity, buffer.data(), length);
		}

	private:
		// Writes `unformatted_log_prefix` and `format` into `buffer`, truncated
		// and terminated as a formatted message is. Returns the length.
		// NOLINTNEXTLINE(bugprone-exception-escape): `length` stays below the size of `buffer`.
		static std::size_t writeUnformatted(std::array<char, log_buffer_size>& buffer, std::string_view format) noexcept
		{
			std::size_t length = 0;
			for (const std::string_view part : {unformatted_log_prefix, format})
			{
				const std::size_t count = std::min(part.size(), log_buffer_size - 1 - length);
				std::ranges::copy_n(part.begin(),
					static_cast<std::ptrdiff_t>(count),
					std::span(buffer).subspan(length).begin());
				length += count;
			}
			buffer.at(length) = '\0';
			return length;
		}

		LogCallbacks callbacks_;
	};
}
