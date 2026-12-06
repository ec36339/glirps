#pragma once

#include "BusMixer.hpp"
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
	static_assert(max_buses >= max_sounds);

	// Owns the synth, the loaded programs, and the playing sounds, and drives
	// the sounds' ticks while rendering. Every call, control and render, comes
	// from one thread.
	//
	// All sounds tick on one global base grid at `control_grid_base_rate_hz`,
	// which starts at the first rendered frame, as the voices of one player
	// do. A sound's onset lands on a base tick of that grid, and its effective
	// ticks subdivide the same base ticks. Live controls, gate changes, and
	// stops take effect at the next base tick, so a call made to several sounds
	// is heard by all of them at once.
	//
	// A program is named by its id, and a playing sound by its token, which is
	// positive and not reused. The engine lives as long as the wasm module.
	class Engine
	{
	public:
		Engine() = default;
		Engine(const Engine&) = delete;
		Engine& operator=(const Engine&) = delete;
		Engine(Engine&&) = delete;
		Engine& operator=(Engine&&) = delete;
		~Engine() = default;

		// Creates and configures the synth, with `bus_count` mono output buses, from
		// 1 to `max_buses`. Call once, before anything else.
		[[nodiscard]] bool create(std::uint32_t sample_rate_hz, std::uint32_t oversampling, std::uint32_t bus_count);

		// The number of buses `render` writes.
		[[nodiscard]] std::uint32_t busCount() const noexcept { return bus_mixer_.busCount(); }

		// Returns the new program's id, or a negative result from `Layout.hpp`.
		[[nodiscard]] int loadProgram(std::span<const double> values);

		// Sounds already playing the program carry on. Its slot is free again
		// once they have ended.
		[[nodiscard]] bool disposeProgram(std::uint32_t id);

		// Returns the new sound's token, or a negative result. The sound is heard
		// on bus `bus`, from 0 to `busCount() - 1`, for as long as it plays,
		// from the next base tick of the grid. `controls` apply from the start.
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

		// Cuts the sound off at the next base tick, or at once if it has not
		// been heard yet. Its token is no longer valid, and `takeEnded` does
		// not report it.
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
			// False until the sound's first base tick. A started sound waits
			// silently for it, so that its onset lands on the global base grid.
			bool ticking = false;
			// The blocks of the base tick evaluated last, one per effective
			// tick, and the global sub-block each is applied at. Those from
			// `next_block` on are still to be applied.
			std::array<glirps::ParameterBlock, max_blocks_per_tick> blocks{};
			std::array<std::uint64_t, max_blocks_per_tick> block_sub_blocks{};
			std::uint32_t block_count = 0;
			std::uint32_t next_block = 0;
		};

		// A released instance slot is free again only after a render. With
		// twice as many slots as sounds, a replacement can usually start at
		// once.
		static constexpr std::uint32_t max_instances = 2 * max_sounds;

		// A stopped sound that has been heard, which goes on until the next
		// base tick, so that stops land on the grid like everything else. Its
		// sound slot is free already.
		struct PendingRelease
		{
			glirps::ChipInstanceHandle instance;
			std::uint32_t program = 0;
		};

		[[nodiscard]] Sound* findPlaying(int token);
		[[nodiscard]] bool tryStart(Sound& sound, glirps::StartError& error);
		void finish(Sound& sound, SoundState next);
		void releaseProgram(std::uint32_t program);
		static void freeProgram(ProgramSlot& slot);
		void advanceControl();
		void evaluateTick(Sound& sound);
		void applyDue(Sound& sound);

		glirps::SynthHandle synth_ = nullptr;
		std::uint32_t sample_rate_hz_ = 0;
		// Mixes the instances into the buses. The synth keeps a pointer to it, and
		// the engine lives as long as the module, so it stays where it is.
		BusMixer bus_mixer_;
		std::array<ProgramSlot, max_programs> programs_{};
		std::array<Sound, max_sounds> sounds_{};
		// Each holds a live instance, so there are never more than instances.
		std::array<PendingRelease, max_instances> pending_releases_{};
		std::uint32_t pending_release_count_ = 0;
		// The global base grid, shared by every sound: frames rendered since
		// the first render, and base ticks evaluated, which is the index of
		// the next one. Base tick `k` is at frame `k * sample_rate_hz_ / 50`,
		// rounded down.
		std::uint64_t frames_ = 0;
		std::uint64_t base_ticks_ = 0;
		int next_token_ = 1;
	};
}
