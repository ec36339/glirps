#pragma once

#include "ProgramReader.hpp"

#include <glirps/glirps.hpp>

#include <array>
#include <cstdint>
#include <span>

namespace glirps_js
{
	inline constexpr std::uint32_t max_programs = 128;
	inline constexpr std::uint32_t max_sounds = 16;
	// Every sound can have a bus of its own.
	inline constexpr std::uint32_t max_buses = max_sounds;

	// Owns the synth, the loaded programs, and the playing sounds, and drives
	// each sound's ticks while rendering. Every call, control and render, comes
	// from one thread.
	//
	// A program is named by its id, and a playing sound by its token, which is
	// positive and not reused. The engine lives as long as the wasm module.
	class Engine
	{
	public:
		Engine() = default;
		Engine(const Engine&) = delete;
		Engine& operator=(const Engine&) = delete;

		// Creates and configures the synth, with `bus_count` mono output buses, from
		// 1 to `max_buses`. Call once, before anything else.
		[[nodiscard]] bool create(std::uint32_t sample_rate_hz, std::uint32_t oversampling, std::uint32_t bus_count);

		// The number of buses `render` writes.
		[[nodiscard]] std::uint32_t busCount() const { return bus_count_; }

		// Returns the new program's id, or a negative result from `Layout.hpp`.
		[[nodiscard]] int loadProgram(std::span<const double> values);

		// Sounds already playing the program carry on. Its slot is free again
		// once they have ended.
		[[nodiscard]] bool disposeProgram(std::uint32_t id);

		// Returns the new sound's token, or a negative result. The sound is heard
		// on bus `bus`, from 0 to `busCount() - 1`, for as long as it plays.
		// `controls` apply from the start.
		[[nodiscard]] int start(std::uint32_t program_id,
			std::uint64_t seed,
			std::uint32_t bus,
			const glirps::ControlParams& controls);

		// Sets and restores live controls, as `synthUpdateControlParams` does.
		[[nodiscard]] bool updateControls(int token, const glirps::ControlParams& controls);

		// From 0, no quantization, to 1, each program's grit profile.
		void setGritScale(float scale);

		// Fails unless the sound is playing and its program is held.
		[[nodiscard]] bool setGate(int token, bool on);

		// Cuts the sound off at once. `takeEnded` does not report it.
		[[nodiscard]] bool stop(int token);

		// Returns the token of a sound that completed, once for each, or 0.
		[[nodiscard]] int takeEnded();

		// Renders one sub-block, interleaved: the sample of bus `b` at frame `f` is
		// `output[f * busCount() + b]`. The sounds of a bus are summed.
		void render(std::span<float> output);

	private:
		struct ProgramSlot
		{
			bool used = false;
			bool disposed = false;
			std::uint32_t playing = 0;
			ProgramData data;
		};

		// The largest `GritProfile::tick_multiplier` the core accepts.
		static constexpr std::uint32_t max_blocks_per_tick = 16;

		enum class SoundState : std::uint8_t
		{
			free,
			playing,
			// Completed and released, waiting for `takeEnded`.
			ended,
		};

		struct Sound
		{
			SoundState state = SoundState::free;
			int token = 0;
			std::uint32_t program = 0;
			std::uint32_t bus = 0;
			// False while the sound waits for a free instance slot.
			bool started = false;
			std::uint64_t seed = 0;
			bool gate_on = true;
			// The controls to start with, while the sound waits for a slot.
			glirps::ControlParams waiting_controls;
			glirps::ChipInstanceHandle instance;
			// Frames rendered and base ticks evaluated since the sound started.
			std::uint64_t frames = 0;
			std::uint64_t ticks = 0;
			// The blocks of the base tick evaluated last, one per effective
			// tick. Those from `next_block` on are still to be applied.
			std::array<glirps::ParameterBlock, max_blocks_per_tick> blocks{};
			std::array<glirps::TickSubBlockSpan, max_blocks_per_tick> spans{};
			std::uint32_t block_count = 0;
			std::uint32_t next_block = 0;
		};

		// A released instance slot is free again only after a render. With
		// twice as many slots as sounds, a replacement can usually start at
		// once.
		static constexpr std::uint32_t max_instances = 2 * max_sounds;

		// The mixer that the synth calls: it adds each instance into the channel
		// of its sound's bus.
		static std::uint32_t mixerChannelCount(void* context) noexcept;
		static void mixerBeginBlock(void* context, glirps::shims::Span<float> output, std::uint32_t frame_count) noexcept;
		static void mixerSubmitInstance(void* context,
			glirps::ChipInstanceHandle instance,
			glirps::shims::Span<const float> mono) noexcept;
		static void mixerEndBlock(void* context) noexcept;

		[[nodiscard]] Sound* findPlaying(int token);
		[[nodiscard]] bool tryStart(Sound& sound, glirps::StartError& error);
		void finish(Sound& sound, SoundState next);
		static void freeProgram(ProgramSlot& slot);
		void advanceControl();
		void advanceSound(Sound& sound);

		glirps::SynthHandle synth_ = nullptr;
		std::uint32_t sample_rate_hz_ = 0;
		// Constant once the synth exists, as the mixer's channel count must be.
		std::uint32_t bus_count_ = 1;
		// The bus of the sound that holds each instance slot. A released
		// instance's entry stays until its slot is reused.
		std::array<std::uint8_t, max_instances> instance_bus_{};
		// The block that the mixer is filling.
		glirps::shims::Span<float> mix_output_;
		std::uint32_t mix_frames_ = 0;
		glirps::MixerCallbacks mixer_{};
		std::array<ProgramSlot, max_programs> programs_{};
		std::array<Sound, max_sounds> sounds_{};
		int next_token_ = 1;
	};
}
