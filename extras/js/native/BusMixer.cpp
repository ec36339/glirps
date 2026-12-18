#include "BusMixer.hpp"

#include <algorithm>

namespace glirps_js
{
	bool BusMixer::configure(std::uint32_t bus_count, std::uint32_t slot_count)
	{
		if (bus_count < 1 || bus_count > max_buses)
			return false;
		bus_count_ = bus_count;
		routes_.assign(slot_count, Route{});
		return true;
	}

	void BusMixer::assign(glirps::ChipSlotIndex slot, std::uint32_t bus, std::uint32_t send_bus, float send_gain)
	{
		routes_.at(slot.get())
			= Route{.bus = bus, .send_bus = send_bus, .send_gain = send_gain, .send_target = send_gain};
	}

	void BusMixer::setSendGain(glirps::ChipSlotIndex slot, float send_gain, bool fade)
	{
		Route& route = routes_.at(slot.get());
		route.send_target = send_gain;
		if (!fade)
			route.send_gain = send_gain;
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
	// bus the output is the same, sample for sample. A send adds the instance
	// into its send bus too, scaled: at a steady gain that costs one
	// multiply-add per frame, and a changed gain fades in a straight line from
	// its old value, at the start of the block, to the new one, at its end.
	// The synth's slots are those that `configure` counted, and each index is
	// below the size of the block.
	// NOLINTNEXTLINE(bugprone-exception-escape)
	void BusMixer::submitInstance(void* context,
		glirps::ChipInstanceHandle instance,
		glirps::shims::Span<const float> mono) noexcept
	{
		BusMixer& mixer = *static_cast<BusMixer*>(context);
		const std::uint32_t buses = mixer.bus_count_;
		Route& route = mixer.routes_.at(instance.getSlot().get());
		const std::size_t frames = std::min<std::size_t>(mixer.frame_count_, mono.size());
		for (std::size_t frame = 0; frame < frames; ++frame)
			mixer.output_.at(frame * buses + route.bus) += mono.at(frame);
		if (route.send_bus == no_send_bus)
			return;
		const float start = route.send_gain;
		const float end = route.send_target;
		if (start == end)
		{
			for (std::size_t frame = 0; frame < frames; ++frame)
				mixer.output_.at(frame * buses + route.send_bus) += end * mono.at(frame);
			return;
		}
		// The gain at frame `f` is `start + (f + 1) * step`, so the last frame
		// of the block has the new gain.
		const float step = (end - start) / static_cast<float>(std::max<std::uint32_t>(mixer.frame_count_, 1));
		for (std::size_t frame = 0; frame < frames; ++frame)
		{
			const float gain = start + (static_cast<float>(frame + 1) * step);
			mixer.output_.at(frame * buses + route.send_bus) += gain * mono.at(frame);
		}
		route.send_gain = end;
	}

	void BusMixer::endBlock(void*) noexcept {}
}
