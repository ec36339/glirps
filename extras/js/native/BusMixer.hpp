#pragma once

#include <glirps/glirps.hpp>

#include <cstdint>
#include <vector>

namespace glirps_js
{
	// The most output buses a synth can have.
	inline constexpr std::uint32_t max_buses = 16;

	// The bus of an instance that sends to no second bus.
	inline constexpr std::uint32_t no_send_bus = 0xFFFF'FFFFU;

	// The send gain of a sound that names none, and that a reset restores.
	inline constexpr float default_send_gain = 1.0F;

	// The bits of `MixControls::flags` and `MixControls::reset_flags`.
	struct MixControlFlag
	{
		inline static constexpr std::uint32_t send_gain = 1U << 0;
	};

	// The live controls of a sound that the bus mixer reads, and the core never
	// sees, as `glirps::ControlParams` holds the core's. A value counts only if
	// its bit is in `flags`, and a reset wins over a flag.
	struct MixControls
	{
		std::uint32_t flags = 0;
		std::uint32_t reset_flags = 0;
		float send_gain = default_send_gain;
	};

	// Mixes the chip instances of a synth into mono output buses. Each instance
	// is added into the bus that `assign` gave its slot, and, scaled by its send
	// gain, into its send bus if it has one. The buses are written interleaved
	// by frame: the sample of bus `b` at frame `f` is `output[f * busCount() +
	// b]`.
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

		// Puts the instance in `slot` on `bus`, from 0 to `busCount() - 1`, and
		// sends it to `send_bus` at `send_gain`, from 0 to 1. `send_bus` is
		// another bus, or `no_send_bus` for none. The choice holds until the slot
		// is given another: a released instance's slot keeps its buses, which is
		// safe because the synth submits only live ones.
		void assign(glirps::ChipSlotIndex slot, std::uint32_t bus, std::uint32_t send_bus, float send_gain);

		// Changes the send gain of the instance in `slot`, from 0 to 1. If
		// `fade`, the gain goes there linearly over the next block, which
		// avoids a click; otherwise it is there at once.
		void setSendGain(glirps::ChipSlotIndex slot, float send_gain, bool fade);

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
		// How each instance slot is routed.
		struct Route
		{
			std::uint32_t bus = 0;
			std::uint32_t send_bus = no_send_bus;
			// The send gain at the start of the next block, and at its end.
			float send_gain = default_send_gain;
			float send_target = default_send_gain;
		};
		std::vector<Route> routes_;
		// The block being filled.
		glirps::shims::Span<float> output_;
		std::uint32_t frame_count_ = 0;
	};
}
