#include "BusMixer.hpp"

#include <algorithm>

namespace glirps_js
{
	bool BusMixer::configure(std::uint32_t bus_count, std::uint32_t slot_count)
	{
		if (bus_count < 1 || bus_count > max_buses)
			return false;
		bus_count_ = bus_count;
		bus_of_slot_.assign(slot_count, 0);
		return true;
	}

	void BusMixer::assign(glirps::ChipSlotIndex slot, std::uint32_t bus)
	{
		bus_of_slot_.at(slot.get()) = static_cast<std::uint8_t>(bus);
	}

	glirps::MixerCallbacks BusMixer::callbacks() noexcept
	{
		glirps::MixerCallbacks callbacks;
		callbacks.context = this;
		callbacks.get_channel_count = &BusMixer::channelCount;
		callbacks.begin_block = &BusMixer::beginBlock;
		callbacks.submit_instance = &BusMixer::submitInstance;
		callbacks.end_block = &BusMixer::endBlock;
		return callbacks;
	}

	std::uint32_t BusMixer::channelCount(void* context) noexcept
	{
		// Reads only what never changes, as the core requires of this callback.
		return static_cast<const BusMixer*>(context)->bus_count_;
	}

	void BusMixer::beginBlock(void* context, glirps::shims::Span<float> output, std::uint32_t frame_count) noexcept
	{
		BusMixer& mixer = *static_cast<BusMixer*>(context);
		mixer.output_ = output;
		mixer.frame_count_ = frame_count;
		std::ranges::fill(output, 0.0F);
	}

	// Adds in the order and layout of the core's default mono mixer, so with one
	// bus the output is the same, sample for sample.
	// The synth's slots are those that `configure` counted, and each index is
	// below the size of the block.
	// NOLINTNEXTLINE(bugprone-exception-escape)
	void BusMixer::submitInstance(void* context,
		glirps::ChipInstanceHandle instance,
		glirps::shims::Span<const float> mono) noexcept
	{
		BusMixer& mixer = *static_cast<BusMixer*>(context);
		const std::uint32_t buses = mixer.bus_count_;
		const std::uint32_t bus = mixer.bus_of_slot_.at(instance.getSlot().get());
		const std::size_t frames = std::min<std::size_t>(mixer.frame_count_, mono.size());
		for (std::size_t frame = 0; frame < frames; ++frame)
			mixer.output_.at(frame * buses + bus) += mono.at(frame);
	}

	void BusMixer::endBlock(void*) noexcept {}
}
