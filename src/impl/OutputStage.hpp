#pragma once

#include "Allocator.hpp"

#include <cstddef>
#include <cstdint>
#include <vector>

namespace glirps::impl
{
	// The stage after the mixer: one filter state per interleaved output
	// channel. Only `reserve` allocates; everything else is noexcept and
	// fit for the render path.
	class OutputStage
	{
	public:
		// Reserves the state of one channel, so the default mixer never needs
		// an allocation. Throws `std::bad_alloc`.
		explicit OutputStage(const AllocatorRef& allocator)
			: channels_(Allocator<ChannelState>(allocator))
		{
			channels_.reserve(1);
		}

		// Makes room for the state of `channel_count` channels without
		// changing the current state's meaning. Throws `std::bad_alloc` (or
		// `std::length_error`) and then leaves the stage unchanged.
		void reserve(std::uint32_t channel_count) { channels_.reserve(channel_count); }

		// Sets the stage to `channel_count` channels with cleared state.
		// `reserve(channel_count)` must have succeeded before, so this does not
		// allocate. Within the reserved capacity `resize` neither allocates nor
		// throws.
		// NOLINTNEXTLINE(bugprone-exception-escape): see above.
		void reset(std::uint32_t channel_count) noexcept
		{
			channels_.resize(channel_count);
			clear();
		}

		// Clears the state of every channel, keeping the channel count.
		void clear() noexcept
		{
			for (ChannelState& channel : channels_)
				channel = ChannelState{};
		}

		// Returns the channel count of the state.
		[[nodiscard]] std::uint32_t getChannelCount() const noexcept
		{
			return static_cast<std::uint32_t>(channels_.size());
		}

	private:
		// The filter state of one interleaved channel.
		struct ChannelState
		{
		};

		std::vector<ChannelState, Allocator<ChannelState>> channels_;
	};
}
