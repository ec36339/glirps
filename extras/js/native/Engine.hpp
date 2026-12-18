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

	// Where each sound's base grid lies, and so when it starts and hears
	// calls. Fixed for the life of the engine. The values are those of the
	// wasm interface.
	enum class ControlAlignment : std::uint8_t
	{
		// On the global base grid: every sound ticks with every other one.
		base_tick = 0,
		// On the global grid of the sound's own effective ticks.
		tick = 1,
		// On a base grid of the sound's own, from its first block.
		none = 2,
	};

	// Owns the synth, the loaded programs, and the playing sounds, and drives
	// the sounds' ticks while rendering. Every call, control and render, comes
	// from one thread.
	//
	// Frames are counted from the first rendered frame, where the global base
	// grid at `control_grid_base_rate_hz` starts. Each sound ticks on a base
	// grid of its own, which the alignment places:
	//
	// - `base_tick`: on the global base grid, as the voices of one player.
	//   A call made to several sounds is heard by all of them at once.
	// - `tick`: its base ticks lie on effective ticks of the global grid, for
	//   the sound's tick multiplier, so it stays in phase with every other
	//   sound of that multiplier.
	// - `none`: its base grid starts at its own first block.
	//
	// A sound's onset lands on its first base tick, and its effective ticks
	// subdivide its base ticks. An immediate start, except in `none`, is heard
	// from the coming sub-block instead: its first base tick is evaluated at
	// once and is cut short, to end where the next tick of its grid starts.
	// Its effective ticks keep their places on the grid, so those already
	// past are applied at once, in order. From its second base tick on, it
	// ticks on its grid like any other sound. Live controls and gate changes take effect at
	// its next base tick, and so does a stop, except in `none`, where a stop
	// takes effect at once.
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
		// 1 to `max_buses`, and the output stage `output_stage`. Call once, before
		// anything else.
		[[nodiscard]] bool create(std::uint32_t sample_rate_hz,
			std::uint32_t oversampling,
			std::uint32_t bus_count,
			ControlAlignment alignment,
			glirps::OutputStageMode output_stage);

		// The number of buses `render` writes.
		[[nodiscard]] std::uint32_t busCount() const noexcept { return bus_mixer_.busCount(); }

		// Answers a query about the synth. Before `create` has succeeded, every
		// query fails with `QueryError::not_configured`.
		[[nodiscard]] glirps::QueryF64Result query(glirps::SynthQuery key) const noexcept
		{
			if (synth_ == nullptr)
				return glirps::QueryF64Result{.error = glirps::QueryError::not_configured};
			return glirps::synthQueryF64(synth_, key);
		}

		// Returns the new program's id, or a negative result from `Layout.hpp`.
		[[nodiscard]] int loadProgram(std::span<const double> values);

		// Sounds already playing the program carry on. Its slot is free again
		// once they have ended.
		[[nodiscard]] bool disposeProgram(std::uint32_t id);

		// Returns the new sound's token, or a negative result. The sound is heard
		// on bus `bus`, from 0 to `busCount() - 1`, for as long as it plays,
		// from its first base tick, which is at or after both frame `at` and
		// the coming sub-block. If `immediate`, and the alignment is not
		// `none`, it is heard from the coming sub-block instead, with a short
		// first base tick. `controls` and `mix` apply from the start.
		//
		// It is also sent to bus `send_bus`, scaled by its send gain, unless
		// that is `no_send_bus`. A `send_bus` equal to `bus` is the same as
		// `no_send_bus`.
		[[nodiscard]] int start(std::uint32_t program_id,
			std::uint64_t seed,
			std::uint32_t bus,
			std::uint32_t send_bus,
			std::uint64_t at,
			bool immediate,
			const glirps::ControlParams& controls,
			const MixControls& mix);

		// The frame at which a start of the program asked for frame `at` is
		// heard, if the sound starts at once, or a negative result. That is
		// frame `at` itself for an immediate start, except in `none`.
		[[nodiscard]] std::int64_t startFrame(std::uint32_t program_id, std::uint64_t at, bool immediate) const;

		// The frame at which a call to the sound asked for frame `at` takes
		// effect: a stop if `is_stop`, and otherwise a change to its live
		// controls or gate. Frame `at` itself for a past frame, a sound that
		// has not started, or a token that is not playing. A call made
		// before the coming sub-block takes effect at that frame.
		[[nodiscard]] std::uint64_t callFrame(int token, bool is_stop, std::uint64_t at) const;

		// Sets and restores live controls, as `synthUpdateControlParams` does.
		// The send gain in `mix` changes at the sound's next base tick too, and
		// fades to its new value over that tick's sub-block.
		[[nodiscard]] bool updateControls(int token, const glirps::ControlParams& controls, const MixControls& mix);

		// From 0, no quantization, to 1, each program's grit profile.
		void setGritScale(float scale);

		// Fails unless the sound is playing and its program is held.
		[[nodiscard]] bool setGate(int token, bool on);

		// Cuts the sound off at its next base tick, or at once if it has not
		// been heard yet or the alignment is `none`. Its token is no longer valid, and `takeEnded` does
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

		// Where a sound's base grid lies: see `Sound::grid`.
		struct Grid
		{
			std::uint64_t origin = 0;
			std::uint64_t next_tick = 0;
		};

		struct Sound
		{
			SoundState state = SoundState::free;
			int token = 0;
			std::uint32_t program = 0;
			std::uint32_t bus = 0;
			std::uint32_t send_bus = no_send_bus;
			// The send gain the sound has, or is to have from its next base
			// tick if `send_gain_changed`.
			float send_gain = default_send_gain;
			bool send_gain_changed = false;
			// False while the sound waits for a free instance slot.
			bool started = false;
			std::uint64_t seed = 0;
			// The frame the start was asked for.
			std::uint64_t at = 0;
			// Whether the start was asked to be immediate.
			bool immediate = false;
			// True from an immediate start until its short first base tick is
			// evaluated, in the coming sub-block. False if a tick of the grid
			// falls in that sub-block, as the sound then starts on it.
			bool short_first_tick = false;
			bool gate_on = true;
			// The controls to start with, while the sound waits for a slot.
			glirps::ControlParams waiting_controls;
			glirps::ChipInstanceHandle instance;
			// The sound's base grid, placed when it starts: its effective tick
			// `i` is at frame `grid.origin + i * sample_rate_hz_ / (50 *
			// multiplier)`, rounded down, and `next_tick` is the effective
			// tick that its next base tick starts with.
			Grid grid;
			std::uint32_t multiplier = 1;
			// False until the sound's first base tick. A started sound waits
			// silently for it, so that its onset lands on its base grid.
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

		// A stopped sound that has been heard, which goes on until its next
		// base tick at `frame`, so that stops land on its grid like everything
		// else. Its sound slot is free already.
		struct PendingRelease
		{
			glirps::ChipInstanceHandle instance;
			std::uint32_t program = 0;
			std::uint64_t frame = 0;
		};

		[[nodiscard]] Sound* findPlaying(int token);
		[[nodiscard]] bool tryStart(Sound& sound, glirps::StartError& error);
		void finish(Sound& sound, SoundState next);
		void releaseProgram(std::uint32_t program);
		static void freeProgram(ProgramSlot& slot);
		// The grid of a sound with `multiplier` that starts at or after frame `at`.
		[[nodiscard]] Grid placeGrid(std::uint32_t multiplier, std::uint64_t at) const;
		// The frame of effective tick `tick` on a grid.
		[[nodiscard]] std::uint64_t tickFrame(const Grid& grid, std::uint32_t multiplier, std::uint64_t tick) const;
		void advanceControl();
		void evaluateTick(Sound& sound, bool short_first_tick);
		void applyDue(Sound& sound);

		glirps::SynthHandle synth_ = nullptr;
		std::uint32_t sample_rate_hz_ = 0;
		ControlAlignment alignment_ = ControlAlignment::base_tick;
		// Mixes the instances into the buses. The synth keeps a pointer to it, and
		// the engine lives as long as the module, so it stays where it is.
		BusMixer bus_mixer_;
		std::array<ProgramSlot, max_programs> programs_{};
		std::array<Sound, max_sounds> sounds_{};
		// Each holds a live instance, so there are never more than instances.
		std::array<PendingRelease, max_instances> pending_releases_{};
		std::uint32_t pending_release_count_ = 0;
		// Frames rendered since the first render. Base tick `k` of the global
		// grid is at frame `k * sample_rate_hz_ / 50`, rounded down.
		std::uint64_t frames_ = 0;
		int next_token_ = 1;
	};
}
