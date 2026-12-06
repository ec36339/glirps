#include "Engine.hpp"

#include "Layout.hpp"

namespace glirps_js
{
	namespace
	{
		constexpr std::uint32_t min_sample_rate_hz = 8000;
		constexpr std::uint32_t max_sample_rate_hz = 384000;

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
					voice.attack_seconds = change.attack_seconds;
				if ((change.flags & glirps::VoiceControlFlag::decay_seconds) != 0)
					voice.decay_seconds = change.decay_seconds;
				if ((change.flags & glirps::VoiceControlFlag::sustain_level) != 0)
					voice.sustain_level = change.sustain_level;
				if ((change.flags & glirps::VoiceControlFlag::release_seconds) != 0)
					voice.release_seconds = change.release_seconds;
				if ((change.flags & glirps::VoiceControlFlag::ring_mod) != 0)
					voice.ring_mod = change.ring_mod;
				if ((change.flags & glirps::VoiceControlFlag::hard_sync) != 0)
					voice.hard_sync = change.hard_sync;
				voice.flags &= ~change.reset_flags;
			}
		}
	}

	bool Engine::create(std::uint32_t sample_rate_hz, std::uint32_t oversampling, std::uint32_t bus_count)
	{
		// Above the default factor, configuring can allocate, and a failed
		// allocation ends the program.
		if (synth_ != nullptr || sample_rate_hz < min_sample_rate_hz || sample_rate_hz > max_sample_rate_hz
			|| oversampling < 1 || oversampling > glirps::default_oversampling_factor
			|| !bus_mixer_.configure(bus_count, max_instances))
			return false;
		const glirps::CreateResult created
			= glirps::synthCreate(max_instances, max_instances * glirps::max_voices_per_instance);
		if (!created)
			return false;
		synth_ = created.synth;
		sample_rate_hz_ = sample_rate_hz;
		glirps::synthConfigure(synth_, sample_rate_hz, oversampling);
		// The synth keeps a copy of the callbacks.
		const glirps::MixerCallbacks callbacks = bus_mixer_.callbacks();
		glirps::synthSetMixer(synth_, &callbacks);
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
		const glirps::ControlParams& controls)
	{
		if (program_id >= max_programs || !programs_.at(program_id).used || programs_.at(program_id).disposed
			|| bus >= bus_mixer_.busCount())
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
			sound.seed = seed;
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

	bool Engine::updateControls(int token, const glirps::ControlParams& controls)
	{
		Sound* sound = findPlaying(token);
		if (sound == nullptr)
			return false;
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
		if (!sound->ticking)
		{
			// Nothing of it has been heard, so it can go at once.
			finish(*sound, SoundState::free);
			return true;
		}
		// Room is certain: each pending release holds a live instance.
		pending_releases_.at(pending_release_count_++) = PendingRelease{sound->instance, sound->program};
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
		const glirps::StartResult started = glirps::synthStart(synth_,
			programs_.at(sound.program).data.program,
			sound.seed,
			// The voices gate on the sound's first block, not at once, as the
			// sound waits silently for its first base tick.
			1,
			sound.waiting_controls);
		if (!started)
		{
			error = started.error;
			return false;
		}
		sound.instance = started.instance;
		bus_mixer_.assign(started.instance.getSlot(), sound.bus);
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

	// Called before each sub-block. When a base tick of the global grid
	// starts in the coming sub-block, every sound evaluates it, a waiting
	// sound included, which is how onsets land on the grid. Then each sound
	// applies the block of an effective tick that starts in the coming
	// sub-block, if one does. If several do, the last one wins.
	void Engine::advanceControl()
	{
		// Positions come from the total tick count, so they do not drift at
		// sample rates where a tick is not a whole number of sub-blocks.
		const bool base_tick_is_due = base_ticks_ * sample_rate_hz_
			< (frames_ + glirps::sub_block_frame_count) * glirps::control_grid_base_rate_hz;
		if (base_tick_is_due)
		{
			for (std::uint32_t i = 0; i < pending_release_count_; ++i)
			{
				const PendingRelease& pending = pending_releases_.at(i);
				glirps::synthRelease(synth_, pending.instance);
				releaseProgram(pending.program);
			}
			pending_release_count_ = 0;
		}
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
			if (base_tick_is_due)
			{
				evaluateTick(sound);
				if (sound.state != SoundState::playing)
					continue;
			}
			applyDue(sound);
		}
		if (base_tick_is_due)
			++base_ticks_;
	}

	// Evaluates base tick `base_ticks_` for the sound, and places each of its
	// effective ticks on the global grid. The blocks of the previous base tick
	// all started before this one, so none is left.
	void Engine::evaluateTick(Sound& sound)
	{
		if (glirps::synthIsComplete(synth_, sound.instance))
		{
			finish(sound, SoundState::ended);
			return;
		}
		sound.block_count = glirps::synthEvaluateTick(synth_,
			sound.instance,
			glirps::shims::Span<glirps::ParameterBlock>(sound.blocks.data(), sound.blocks.size()));
		sound.next_block = 0;
		sound.ticking = true;
		const std::uint64_t multiplier = sound.block_count;
		for (std::uint32_t i = 0; i < sound.block_count; ++i)
		{
			const std::uint64_t effective_tick = (base_ticks_ * multiplier) + i;
			const std::uint64_t frame = effective_tick * sample_rate_hz_
				/ (static_cast<std::uint64_t>(glirps::control_grid_base_rate_hz) * multiplier);
			sound.block_sub_blocks.at(i) = frame / glirps::sub_block_frame_count;
		}
	}

	void Engine::applyDue(Sound& sound)
	{
		const std::uint64_t sub_block = frames_ / glirps::sub_block_frame_count;
		const glirps::ParameterBlock* due = nullptr;
		while (sound.next_block < sound.block_count && sound.block_sub_blocks.at(sound.next_block) <= sub_block)
			due = &sound.blocks.at(sound.next_block++);
		if (due != nullptr)
			glirps::synthApplyBlock(synth_, *due);
	}
}
