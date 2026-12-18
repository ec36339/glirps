#include "Engine.hpp"

#include "Layout.hpp"

#include <algorithm>

namespace glirps_js
{
	namespace
	{
		constexpr std::uint32_t min_sample_rate_hz = 8000;
		constexpr std::uint32_t max_sample_rate_hz = 384000;

		constexpr std::uint64_t ceilDiv(std::uint64_t numerator, std::uint64_t denominator)
		{
			return (numerator + denominator - 1) / denominator;
		}

		constexpr std::uint64_t sub_block_frames = glirps::sub_block_frame_count;

		// The first frame at or after `frame` that starts a sub-block.
		constexpr std::uint64_t nextSubBlock(std::uint64_t frame)
		{
			return ceilDiv(frame, sub_block_frames) * sub_block_frames;
		}

		// The send gain after `mix` changes `gain`: a reset, which wins over a
		// flag, returns it to the default.
		float mixedSendGain(float gain, const MixControls& mix)
		{
			if ((mix.reset_flags & MixControlFlag::send_gain) != 0)
				return default_send_gain;
			if ((mix.flags & MixControlFlag::send_gain) != 0)
				return mix.send_gain;
			return gain;
		}

		// Slots run out only until the next render frees the released ones.
		bool isTemporary(glirps::StartError error)
		{
			return error == glirps::StartError::chip_instances_exhausted
				|| error == glirps::StartError::voices_exhausted;
		}

		// Applies `update` to the controls that wait for a sound to start, as
		// `synthUpdateControlParams` applies it to a started sound: flagged
		// values replace the waiting ones, and a reset, which wins over a flag,
		// returns a control to the program's own value. The flags of `waiting`
		// then name the controls that have a value to start with.
		void mergeControls(glirps::ControlParams& waiting, const glirps::ControlParams& update)
		{
			waiting.flags |= update.flags;
			if ((update.flags & glirps::ControlFlag::pitch_cents) != 0)
				waiting.pitch_cents = update.pitch_cents;
			if ((update.flags & glirps::ControlFlag::cutoff_hz) != 0)
				waiting.cutoff_hz = update.cutoff_hz;
			if ((update.flags & glirps::ControlFlag::gain_multiplier) != 0)
				waiting.gain_multiplier = update.gain_multiplier;
			if ((update.flags & glirps::ControlFlag::resonance_q) != 0)
				waiting.resonance_q = update.resonance_q;
			if ((update.flags & glirps::ControlFlag::filter_modes) != 0)
				waiting.filter_modes = update.filter_modes;
			waiting.flags &= ~update.reset_flags;

			for (std::size_t i = 0; i < waiting.voices.size(); ++i)
			{
				glirps::VoiceControl& voice = waiting.voices.at(i);
				const glirps::VoiceControl& change = update.voices.at(i);
				voice.flags |= change.flags;
				if ((change.flags & glirps::VoiceControlFlag::pitch_cents) != 0)
					voice.pitch_cents = change.pitch_cents;
				if ((change.flags & glirps::VoiceControlFlag::pulse_width) != 0)
					voice.pulse_width = change.pulse_width;
				if ((change.flags & glirps::VoiceControlFlag::gain_multiplier) != 0)
					voice.gain_multiplier = change.gain_multiplier;
				if ((change.flags & glirps::VoiceControlFlag::waveform) != 0)
					voice.waveform = change.waveform;
				if ((change.flags & glirps::VoiceControlFlag::bypass_filter) != 0)
					voice.bypass_filter = change.bypass_filter;
				if ((change.flags & glirps::VoiceControlFlag::gate) != 0)
					voice.gate = change.gate;
				if ((change.flags & glirps::VoiceControlFlag::attack_seconds) != 0)
					voice.envelope.attack_seconds = change.envelope.attack_seconds;
				if ((change.flags & glirps::VoiceControlFlag::decay_seconds) != 0)
					voice.envelope.decay_seconds = change.envelope.decay_seconds;
				if ((change.flags & glirps::VoiceControlFlag::sustain_level) != 0)
					voice.envelope.sustain_level = change.envelope.sustain_level;
				if ((change.flags & glirps::VoiceControlFlag::release_seconds) != 0)
					voice.envelope.release_seconds = change.envelope.release_seconds;
				if ((change.flags & glirps::VoiceControlFlag::ring_mod) != 0)
					voice.ring_mod = change.ring_mod;
				if ((change.flags & glirps::VoiceControlFlag::hard_sync) != 0)
					voice.hard_sync = change.hard_sync;
				voice.flags &= ~change.reset_flags;
			}
		}
	}

	bool Engine::create(std::uint32_t sample_rate_hz,
		std::uint32_t oversampling,
		std::uint32_t bus_count,
		ControlAlignment alignment,
		glirps::OutputStageMode output_stage)
	{
		// Above the default factor, configuring can allocate, and a failed
		// allocation ends the program.
		if (synth_ != nullptr || sample_rate_hz < min_sample_rate_hz || sample_rate_hz > max_sample_rate_hz
			|| oversampling < 1 || oversampling > glirps::default_oversampling_factor
			|| alignment > ControlAlignment::none || !bus_mixer_.configure(bus_count, max_instances))
			return false;
		const glirps::CreateResult created
			= glirps::synthCreate(max_instances, max_instances * glirps::max_voices_per_instance);
		if (!created)
			return false;
		synth_ = created.synth;
		sample_rate_hz_ = sample_rate_hz;
		alignment_ = alignment;
		// `synthConfigure` applies the staged value. `gjs_create` has checked it.
		glirps::synthSetParameter(synth_, glirps::parameters::output_stage, output_stage);
		glirps::synthConfigure(synth_, sample_rate_hz, oversampling);
		// The synth keeps a copy of the callbacks.
		const glirps::MixerCallbacks callbacks = bus_mixer_.callbacks();
		if (!glirps::synthSetMixer(synth_, &callbacks))
		{
			glirps::synthDestroy(synth_);
			synth_ = nullptr;
			return false;
		}
		return true;
	}

	int Engine::loadProgram(std::span<const double> values)
	{
		if (synth_ == nullptr)
			return result_invalid;
		for (std::uint32_t id = 0; id < max_programs; ++id)
		{
			ProgramSlot& slot = programs_.at(id);
			if (slot.used)
				continue;
			// Slots never move, so the program may point into its slot.
			if (!readProgram(values, slot.data))
				return result_invalid;
			slot.used = true;
			slot.disposed = false;
			slot.playing = 0;
			return static_cast<int>(id);
		}
		return result_full;
	}

	bool Engine::disposeProgram(std::uint32_t id)
	{
		if (id >= max_programs || !programs_.at(id).used || programs_.at(id).disposed)
			return false;
		ProgramSlot& slot = programs_.at(id);
		slot.disposed = true;
		if (slot.playing == 0)
			freeProgram(slot);
		return true;
	}

	int Engine::start(std::uint32_t program_id,
		std::uint64_t seed,
		std::uint32_t bus,
		std::uint32_t send_bus,
		std::uint64_t at,
		bool immediate,
		const glirps::ControlParams& controls,
		const MixControls& mix)
	{
		if (program_id >= max_programs || !programs_.at(program_id).used || programs_.at(program_id).disposed
			|| bus >= bus_mixer_.busCount() || (send_bus != no_send_bus && send_bus >= bus_mixer_.busCount()))
			return result_invalid;
		for (Sound& sound : sounds_)
		{
			if (sound.state != SoundState::free)
				continue;
			sound = Sound{};
			sound.state = SoundState::playing;
			sound.token = next_token_;
			sound.program = program_id;
			sound.bus = bus;
			// A send to the sound's own bus is no send.
			sound.send_bus = send_bus == bus ? no_send_bus : send_bus;
			sound.send_gain = mixedSendGain(default_send_gain, mix);
			sound.seed = seed;
			sound.at = at;
			sound.immediate = immediate;
			sound.waiting_controls = controls;
			glirps::StartError error{};
			if (!tryStart(sound, error) && !isTemporary(error))
			{
				sound = Sound{};
				return result_refused;
			}
			++programs_.at(program_id).playing;
			return next_token_++;
		}
		return result_full;
	}

	std::int64_t Engine::startFrame(std::uint32_t program_id, std::uint64_t at, bool immediate) const
	{
		if (program_id >= max_programs || !programs_.at(program_id).used)
			return result_invalid;
		if (immediate && alignment_ != ControlAlignment::none)
			return static_cast<std::int64_t>(at);
		const std::uint32_t multiplier = programs_.at(program_id).data.program.grit.tick_multiplier;
		const Grid grid = placeGrid(multiplier, at);
		return static_cast<std::int64_t>(tickFrame(grid, multiplier, grid.next_tick));
	}

	std::uint64_t Engine::callFrame(int token, bool is_stop, std::uint64_t at) const
	{
		const Sound* sound = nullptr;
		for (const Sound& candidate : sounds_)
			if (candidate.state == SoundState::playing && candidate.token == token)
				sound = &candidate;
		if (sound == nullptr || !sound->started || at <= frames_)
			return at;
		if (is_stop && (alignment_ == ControlAlignment::none || !sound->ticking))
			return nextSubBlock(at);
		// The first of the sound's base ticks at or after `at`. Those before
		// `next_tick` have been evaluated already.
		const std::uint64_t multiplier = sound->multiplier;
		const Grid& grid = sound->grid;
		std::uint64_t tick = grid.next_tick;
		if (at > grid.origin)
		{
			const std::uint64_t first
				= ceilDiv((at - grid.origin) * glirps::control_grid_base_rate_hz * multiplier, sample_rate_hz_);
			if (first > tick)
				tick += ceilDiv(first - tick, multiplier) * multiplier;
		}
		return tickFrame(grid, sound->multiplier, tick);
	}

	bool Engine::setGate(int token, bool on)
	{
		Sound* sound = findPlaying(token);
		if (sound == nullptr || programs_.at(sound->program).data.program.gate.has_release_subtick)
			return false;
		sound->gate_on = on;
		if (sound->started)
			glirps::synthSetGate(synth_, sound->instance, on);
		return true;
	}

	bool Engine::updateControls(int token, const glirps::ControlParams& controls, const MixControls& mix)
	{
		Sound* sound = findPlaying(token);
		if (sound == nullptr)
			return false;
		// Kept in the sound until its next base tick, or until its start, which
		// takes it as it is.
		const float send_gain = mixedSendGain(sound->send_gain, mix);
		if (send_gain != sound->send_gain)
		{
			sound->send_gain = send_gain;
			sound->send_gain_changed = sound->started;
		}
		if (sound->started)
		{
			glirps::synthUpdateControlParams(synth_, sound->instance, controls);
			return true;
		}
		// Kept until the start, which has nothing to restore.
		mergeControls(sound->waiting_controls, controls);
		return true;
	}

	void Engine::setGritScale(float scale)
	{
		if (synth_ != nullptr)
			glirps::synthSetGritScale(synth_, scale);
	}

	bool Engine::stop(int token)
	{
		Sound* sound = findPlaying(token);
		if (sound == nullptr)
			return false;
		if (!sound->ticking || alignment_ == ControlAlignment::none)
		{
			// Nothing of it has been heard, or it need not wait for a tick,
			// so it can go at once.
			finish(*sound, SoundState::free);
			return true;
		}
		// Room is certain: each pending release holds a live instance.
		pending_releases_.at(pending_release_count_++) = PendingRelease{.instance = sound->instance,
			.program = sound->program,
			.frame = tickFrame(sound->grid, sound->multiplier, sound->grid.next_tick)};
		sound->state = SoundState::free;
		return true;
	}

	int Engine::takeEnded()
	{
		for (Sound& sound : sounds_)
		{
			if (sound.state == SoundState::ended)
			{
				sound.state = SoundState::free;
				return sound.token;
			}
		}
		return 0;
	}

	void Engine::render(std::span<float> output)
	{
		advanceControl();
		glirps::synthRender(synth_, glirps::shims::Span<float>(output.data(), output.size()));
		frames_ += glirps::sub_block_frame_count;
	}

	Engine::Sound* Engine::findPlaying(int token)
	{
		for (Sound& sound : sounds_)
			if (sound.state == SoundState::playing && sound.token == token)
				return &sound;
		return nullptr;
	}

	bool Engine::tryStart(Sound& sound, glirps::StartError& error)
	{
		// A sound that waited for a slot starts on its grid from now on. The
		// core takes the blocks per base tick from the program's tick
		// multiplier, and refuses a program whose multiplier is out of range.
		const glirps::SoundProgram& program = programs_.at(sound.program).data.program;
		const std::uint32_t multiplier = std::max<std::uint32_t>(program.grit.tick_multiplier, 1);
		const Grid grid = placeGrid(multiplier, std::max(sound.at, frames_));
		// An immediate start is cut short only if no tick of its grid falls in
		// the coming sub-block. Otherwise it starts on that tick, as any other.
		const bool short_first_tick = sound.immediate && alignment_ != ControlAlignment::none
			&& tickFrame(grid, multiplier, grid.next_tick) >= frames_ + sub_block_frames;
		// With an `onset_delay_base_ticks` of 1, the voices gate on the
		// sound's first block, not at once, as the sound waits silently for
		// its first base tick. With 0, they gate on in the base block, as the
		// short first base tick is evaluated in the coming sub-block.
		const glirps::StartResult started
			= glirps::synthStart(synth_, program, sound.seed, short_first_tick ? 0 : 1, sound.waiting_controls);
		if (!started)
		{
			error = started.error;
			return false;
		}
		sound.instance = started.instance;
		sound.multiplier = glirps::synthGetBlocksPerBaseTick(synth_, sound.instance);
		sound.grid = grid;
		sound.short_first_tick = short_first_tick;
		bus_mixer_.assign(started.instance.getSlot(), sound.bus, sound.send_bus, sound.send_gain);
		sound.started = true;
		if (!sound.gate_on)
			glirps::synthSetGate(synth_, sound.instance, false);
		return true;
	}

	// Releases the instance, which ends the borrow of its program.
	void Engine::finish(Sound& sound, SoundState next)
	{
		if (sound.started)
			glirps::synthRelease(synth_, sound.instance);
		releaseProgram(sound.program);
		sound.state = next;
	}

	void Engine::releaseProgram(std::uint32_t program)
	{
		ProgramSlot& slot = programs_.at(program);
		if (--slot.playing == 0 && slot.disposed)
			freeProgram(slot);
	}

	// For a disposed program that no sound plays.
	void Engine::freeProgram(ProgramSlot& slot)
	{
		slot.used = false;
		slot.data = ProgramData{};
	}

	Engine::Grid Engine::placeGrid(std::uint32_t multiplier, std::uint64_t at) const
	{
		const std::uint64_t rate = sample_rate_hz_;
		const std::uint64_t base_rate = glirps::control_grid_base_rate_hz;
		switch (alignment_)
		{
		case ControlAlignment::base_tick:
			// The first base tick `k` at or after `at`, as effective tick `k * multiplier`.
			return Grid{.origin = 0, .next_tick = ceilDiv(at * base_rate, rate) * multiplier};
		case ControlAlignment::tick:
			return Grid{.origin = 0, .next_tick = ceilDiv(at * base_rate * multiplier, rate)};
		case ControlAlignment::none:
			break;
		}
		return Grid{.origin = nextSubBlock(at), .next_tick = 0};
	}

	std::uint64_t Engine::tickFrame(const Grid& grid, std::uint32_t multiplier, std::uint64_t tick) const
	{
		// From the tick's index, so positions do not drift at sample rates
		// where a tick is not a whole number of frames.
		return grid.origin
			+ (tick * sample_rate_hz_ / (static_cast<std::uint64_t>(glirps::control_grid_base_rate_hz) * multiplier));
	}

	// Called before each sub-block. First, the stopped sounds whose base tick
	// starts in the coming sub-block are released. Then each sound whose next
	// base tick starts in it evaluates that tick, a waiting sound included,
	// which is how onsets land on the grid. So does an immediate sound that
	// has just started, with its short first base tick. Then each sound applies the blocks
	// of the effective ticks that start in the coming sub-block, in order.
	void Engine::advanceControl()
	{
		const std::uint64_t end = frames_ + sub_block_frames;
		std::uint32_t kept = 0;
		for (std::uint32_t i = 0; i < pending_release_count_; ++i)
		{
			const PendingRelease pending = pending_releases_.at(i);
			if (pending.frame < end)
			{
				glirps::synthRelease(synth_, pending.instance);
				releaseProgram(pending.program);
			}
			else
			{
				pending_releases_.at(kept++) = pending;
			}
		}
		pending_release_count_ = kept;
		for (Sound& sound : sounds_)
		{
			if (sound.state != SoundState::playing)
				continue;
			if (!sound.started)
			{
				glirps::StartError error{};
				if (!tryStart(sound, error))
					continue;
			}
			const bool short_first_tick = sound.short_first_tick;
			if (short_first_tick || tickFrame(sound.grid, sound.multiplier, sound.grid.next_tick) < end)
			{
				sound.short_first_tick = false;
				evaluateTick(sound, short_first_tick);
				if (sound.state != SoundState::playing)
					continue;
			}
			applyDue(sound);
		}
	}

	// Evaluates the sound's next base tick, and places each of its effective
	// ticks on its grid. The blocks of the previous base tick all started
	// before this one, so none is left.
	//
	// A short first base tick is the one in progress on the sound's grid,
	// which ends where `next_tick` starts: its effective ticks are those just
	// before `next_tick`. The ones already past, before the grid's start
	// included, are due at once, so `applyDue` applies them in the coming
	// sub-block, in order. `next_tick` stays, so that the sound's next base
	// tick is evaluated there, on the grid.
	void Engine::evaluateTick(Sound& sound, bool short_first_tick)
	{
		if (glirps::synthIsComplete(synth_, sound.instance))
		{
			finish(sound, SoundState::ended);
			return;
		}
		if (sound.send_gain_changed)
		{
			// Before the first base tick nothing has been heard, so there is
			// nothing to fade from.
			bus_mixer_.setSendGain(sound.instance.getSlot(), sound.send_gain, sound.ticking);
			sound.send_gain_changed = false;
		}
		sound.block_count = glirps::synthEvaluateTick(synth_,
			sound.instance,
			glirps::shims::Span<glirps::ParameterBlock>(sound.blocks.data(), sound.blocks.size()));
		sound.next_block = 0;
		sound.ticking = true;
		const std::uint64_t first_tick
			= short_first_tick ? sound.grid.next_tick : sound.grid.next_tick + sound.multiplier;
		for (std::uint32_t i = 0; i < sound.block_count; ++i)
		{
			// Effective tick `first_tick - multiplier + i`, or 0 for a tick
			// before the grid's start.
			const std::uint64_t ahead = sound.multiplier - i;
			const std::uint64_t frame
				= first_tick >= ahead ? tickFrame(sound.grid, sound.multiplier, first_tick - ahead) : 0;
			sound.block_sub_blocks.at(i) = frame / sub_block_frames;
		}
		if (!short_first_tick)
			sound.grid.next_tick += sound.multiplier;
	}

	// Applies every block due by this sub-block, in order (#88). Effective ticks
	// shorter than a sub-block put several blocks in one, and none may be
	// skipped: a gate pulse or a table value can last one block. A changed
	// envelope is on every block of its base tick (#99), so it would survive a
	// skip, and is applied several times here. This relies on the core, which
	// tests in `test/alignment.test.ts` guard:
	// - `synthApplyBlock` passes each block to the chip at once, envelopes
	//   included, so an earlier block's envelope change is not lost.
	// - Setting the envelope a voice already has changes nothing, so applying
	//   the same envelope on several blocks in a row is harmless. The core's
	//   `SynthEnvelopeSubBlockTests` guard this.
	// - Gates are edge-triggered: off then on with no frames between restarts
	//   the attack, and any block with a gate on counts as opening it, so the
	//   sound can still be reported as ended.
	// - Each value starts a ramp to its target over the next sub-block, so
	//   values end as the last block sets them.
	void Engine::applyDue(Sound& sound)
	{
		const std::uint64_t sub_block = frames_ / sub_block_frames;
		while (sound.next_block < sound.block_count && sound.block_sub_blocks.at(sound.next_block) <= sub_block)
			glirps::synthApplyBlock(synth_, sound.blocks.at(sound.next_block++));
	}
}
