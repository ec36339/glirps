#pragma once

#include "Allocator.hpp"
#include "glirps/Parameters.hpp"

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <numbers>
#include <ranges>
#include <span>
#include <vector>

namespace glirps::impl
{
	// The stage after the mixer. In mode `c64` it is modeled on the external filter of the C64
	// board: a one-pole high-pass at about 16 Hz that removes DC, then a
	// one-pole low-pass at about 16 kHz. Each filter has its -3 dB point at
	// that frequency at the output rate. The low-pass is skipped at 32000 Hz
	// and below, where 16 kHz is at or above Nyquist. In mode `none` it
	// passes the output unchanged.
	//
	// Keeps one filter state per interleaved output channel. Only the
	// constructor and `reserve` allocate; everything else is noexcept and fit
	// for the render path.
	class OutputStage
	{
	public:
		// The -3 dB point of the high-pass.
		static constexpr double high_pass_hz = 16.0;
		// The -3 dB point of the low-pass.
		static constexpr double low_pass_hz = 16000.0;
		// The highest output rate at which the low-pass is skipped.
		static constexpr std::uint32_t max_rate_without_low_pass_hz = 32000;
		// State values smaller than this in magnitude become zero, so a decaying
		// state never turns subnormal: WebAssembly has no flush-to-zero mode.
		static constexpr float flush_threshold = 1e-20f;

		// Reserves the state of one channel, so the default mixer never needs
		// an allocation. Throws `std::bad_alloc`.
		explicit OutputStage(const AllocatorRef& allocator)
			: channels_(Allocator<ChannelState>(allocator))
		{
			channels_.reserve(1);
		}

		// Makes room for the state of `channel_count` channels. Throws
		// `std::bad_alloc` (or `std::length_error`) and then leaves the stage
		// unchanged.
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

		// Derives the coefficients for the output rate `sample_rate_hz` and
		// clears the state.
		void configure(std::uint32_t sample_rate_hz) noexcept
		{
			const double rate = static_cast<double>(sample_rate_hz);
			high_pass_ = static_cast<float>(getHighPassCoefficient(high_pass_hz / rate));
			low_pass_enabled_ = sample_rate_hz > max_rate_without_low_pass_hz;
			low_pass_ = low_pass_enabled_ ? static_cast<float>(getLowPassCoefficient(low_pass_hz / rate)) : 0.0f;
			clear();
		}

		// Switches the mode and clears the state.
		void setMode(OutputStageMode mode) noexcept
		{
			mode_ = mode;
			clear();
		}

		// Returns the mode.
		[[nodiscard]] OutputStageMode getMode() const noexcept { return mode_; }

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

		// Filters `samples` in place: whole frames of `frame_channel_count`
		// interleaved channels. A channel without state, which only a mixer
		// that changed its channel count can cause, passes unchanged.
		void process(std::span<float> samples, std::uint32_t frame_channel_count) noexcept
		{
			if (mode_ != OutputStageMode::c64 || frame_channel_count == 0)
				return;
			for (std::size_t offset = 0; offset + frame_channel_count <= samples.size(); offset += frame_channel_count)
			{
				for (auto&& [sample, channel] :
					std::views::zip(samples.subspan(offset, frame_channel_count), channels_))
					sample = processSample(channel, sample);
			}
		}

		// Returns the pole of a one-pole low-pass, y += (1 - p) * (x - y), with
		// its -3 dB point at `normalized_frequency` (cycles per sample, below
		// 0.5). Solves |H|^2 = 1/2: p^2 - 2bp + 1 = 0 with b = 2 - cos(w).
		[[nodiscard]] static double getLowPassCoefficient(double normalized_frequency) noexcept
		{
			const double b = 2.0 - std::cos(2.0 * std::numbers::pi * normalized_frequency);
			return b - std::sqrt((b * b) - 1.0);
		}

		// Returns the coefficient a of a one-pole high-pass,
		// y = a * (y1 + x - x1), with its -3 dB point at `normalized_frequency`
		// (cycles per sample, below about 0.115). Solves |H|^2 = 1/2:
		// (3 - 4c) a^2 + 2ca - 1 = 0 with c = cos(w).
		[[nodiscard]] static double getHighPassCoefficient(double normalized_frequency) noexcept
		{
			const double c = std::cos(2.0 * std::numbers::pi * normalized_frequency);
			// The numbers are those of the quadratic above.
			// NOLINTNEXTLINE(cppcoreguidelines-avoid-magic-numbers,readability-magic-numbers): see above.
			return (c - std::sqrt((1.0 - c) * (3.0 - c))) / ((4.0 * c) - 3.0);
		}

	private:
		// The filter state of one interleaved channel.
		struct ChannelState
		{
			// The previous input of the high-pass.
			float high_pass_input = 0.0f;
			// The previous output of the high-pass.
			float high_pass_output = 0.0f;
			// The previous output of the low-pass.
			float low_pass_output = 0.0f;
		};

		// Returns `value`, or zero when it is below the flush threshold.
		[[nodiscard]] static float flush(float value) noexcept
		{
			return std::fabs(value) < flush_threshold ? 0.0f : value;
		}

		[[nodiscard]] float processSample(ChannelState& channel, float input) const noexcept
		{
			const float high = flush(high_pass_ * ((input - channel.high_pass_input) + channel.high_pass_output));
			channel.high_pass_input = input;
			channel.high_pass_output = high;
			if (!low_pass_enabled_)
				return high;
			const float low = flush(channel.low_pass_output + ((1.0f - low_pass_) * (high - channel.low_pass_output)));
			channel.low_pass_output = low;
			return low;
		}

		std::vector<ChannelState, Allocator<ChannelState>> channels_;
		// The coefficient of the high-pass.
		float high_pass_ = 1.0f;
		// The pole of the low-pass.
		float low_pass_ = 0.0f;
		// Whether the low-pass runs.
		bool low_pass_enabled_ = false;
		// What `process` does.
		OutputStageMode mode_ = OutputStageMode::c64;
	};
}
