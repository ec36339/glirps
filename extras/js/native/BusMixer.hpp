#pragma once

#include <glirps/glirps.hpp>

#include <cstdint>
#include <vector>

namespace glirps_js
{
	// The most output buses a synth can have.
	inline constexpr std::uint32_t max_buses = 16;

	// Mixes the chip instances of a synth into mono output buses. Each instance
	// is added into the bus that `assign` gave its slot, and the buses are
	// written interleaved by frame: the sample of bus `b` at frame `f` is
	// `output[f * busCount() + b]`.
	//
	// The synth calls it through `callbacks`, which hold a pointer to the mixer,
	// so it must stay where it is while the synth uses it.
	class BusMixer
	{
	public:
		BusMixer() = default;
		BusMixer(const BusMixer&) = delete;
		BusMixer& operator=(const BusMixer&) = delete;
		BusMixer(BusMixer&&) = delete;
		BusMixer& operator=(BusMixer&&) = delete;
		~BusMixer() = default;

		// Sets the number of buses, from 1 to `max_buses`, and the number of
		// instance slots to track. Fails if the number of buses is out of range.
		// Call before the synth uses the mixer, and not again while it does: the
		// synth requires the channel count to stay the same.
		[[nodiscard]] bool configure(std::uint32_t bus_count, std::uint32_t slot_count);

		[[nodiscard]] std::uint32_t busCount() const noexcept { return bus_count_; }

		// Puts the instance in `slot` on `bus`, from 0 to `busCount() - 1`. The
		// choice holds until the slot is given another: a released instance's slot
		// keeps its bus, which is safe because the synth submits only live ones.
		void assign(glirps::ChipSlotIndex slot, std::uint32_t bus);

		// The callbacks to install with `glirps::synthSetMixer`.
		[[nodiscard]] glirps::MixerCallbacks callbacks() noexcept;

	private:
		static std::uint32_t channelCount(void* context) noexcept;
		static void beginBlock(void* context, glirps::shims::Span<float> output, std::uint32_t frame_count) noexcept;
		static void submitInstance(void* context,
			glirps::ChipInstanceHandle instance,
			glirps::shims::Span<const float> mono) noexcept;
		static void endBlock(void* context) noexcept;

		// Constant once the synth uses the mixer, as the channel count must be.
		std::uint32_t bus_count_ = 1;
		// The bus of each instance slot.
		std::vector<std::uint8_t> bus_of_slot_;
		// The block being filled.
		glirps::shims::Span<float> output_;
		std::uint32_t frame_count_ = 0;
	};
}
