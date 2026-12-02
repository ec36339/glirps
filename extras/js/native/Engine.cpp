#include "Engine.hpp"

#include "Layout.hpp"

#include <algorithm>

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
				voice.flags &= ~change.reset_flags;
			}
		}
	}

	bool Engine::create(std::uint32_t sample_rate_hz, std::uint32_t oversampling, std::uint32_t bus_count)
	{
		// Above the default factor, configuring can allocate, and a failed
		// allocation ends the program.
		if (synth_ != nullptr || sample_rate_hz < min_sample_rate_hz || sample_rate_hz > max_sample_rate_hz
			|| oversampling < 1 || oversampling > glirps::default_oversampling_factor || bus_count < 1
			|| bus_count > max_buses)
			return false;
		const glirps::CreateResult created
			= glirps::synthCreate(max_instances, max_instances * glirps::max_voices_per_instance);
		if (!created)
			return false;
		synth_ = created.synth;
		sample_rate_hz_ = sample_rate_hz;
		bus_count_ = bus_count;
		glirps::synthConfigure(synth_, sample_rate_hz, oversampling);
		// The synth keeps a copy of the callbacks, and the engine lives as long as
		// the module, so `this` stays valid.
		mixer_.context = this;
		mixer_.get_channel_count = &Engine::mixerChannelCount;
		mixer_.begin_block = &Engine::mixerBeginBlock;
		mixer_.submit_instance = &Engine::mixerSubmitInstance;
		mixer_.end_block = &Engine::mixerEndBlock;
		glirps::synthSetMixer(synth_, &mixer_);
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
			|| bus >= bus_count_)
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
		finish(*sound, SoundState::free);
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
		for (Sound& sound : sounds_)
			if (sound.state == SoundState::playing && sound.started)
				sound.frames += glirps::sub_block_frame_count;
	}

	std::uint32_t Engine::mixerChannelCount(void* context) noexcept
	{
		// Reads only what never changes, as the core requires of this callback.
		return static_cast<const Engine*>(context)->bus_count_;
	}

	void Engine::mixerBeginBlock(void* context, glirps::shims::Span<float> output, std::uint32_t frame_count) noexcept
	{
		Engine& engine = *static_cast<Engine*>(context);
		engine.mix_output_ = output;
		engine.mix_frames_ = frame_count;
		std::fill(output.begin(), output.end(), 0.0F);
	}

	void Engine::mixerSubmitInstance(void* context,
		glirps::ChipInstanceHandle instance,
		glirps::shims::Span<const float> mono) noexcept
	{
		Engine& engine = *static_cast<Engine*>(context);
		const std::uint32_t buses = engine.bus_count_;
		const std::uint32_t bus = engine.instance_bus_.at(instance.getSlot().get());
		const std::size_t frames = std::min<std::size_t>(engine.mix_frames_, mono.size());
		for (std::size_t frame = 0; frame < frames; ++frame)
			engine.mix_output_[frame * buses + bus] += mono[frame];
	}

	void Engine::mixerEndBlock(void*) noexcept {}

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
			0,
			sound.waiting_controls);
		if (!started)
		{
			error = started.error;
			return false;
		}
		sound.instance = started.instance;
		instance_bus_.at(started.instance.getSlot().get()) = static_cast<std::uint8_t>(sound.bus);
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
		ProgramSlot& slot = programs_.at(sound.program);
		if (--slot.playing == 0 && slot.disposed)
			freeProgram(slot);
		sound.state = next;
	}

	// For a disposed program that no sound plays.
	void Engine::freeProgram(ProgramSlot& slot)
	{
		slot.used = false;
		slot.data = ProgramData{};
	}

	// Called before each sub-block.
	void Engine::advanceControl()
	{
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
			advanceSound(sound);
		}
	}

	// Applies the block of an effective tick that starts in the coming
	// sub-block, if one does. If several do, the last one wins. The core
	// evaluates a whole base tick at a time, so the next one is evaluated once
	// its first effective tick is due. Positions come from the total tick
	// count, so they do not drift at sample rates where a tick is not a whole
	// number of sub-blocks.
	void Engine::advanceSound(Sound& sound)
	{
		const std::uint64_t sub_block = sound.frames / glirps::sub_block_frame_count;
		glirps::ParameterBlock due;
		bool has_due = false;
		const auto take_due = [&]
		{
			while (sound.next_block < sound.block_count && sound.spans.at(sound.next_block).start <= sub_block)
			{
				due = sound.blocks.at(sound.next_block++);
				has_due = true;
			}
		};

		take_due();
		const bool base_tick_is_due = sound.ticks * sample_rate_hz_
			< (sound.frames + glirps::sub_block_frame_count) * glirps::control_grid_base_rate_hz;
		if (sound.next_block == sound.block_count && base_tick_is_due)
		{
			if (glirps::synthIsComplete(synth_, sound.instance))
			{
				finish(sound, SoundState::ended);
				return;
			}
			sound.block_count = glirps::synthEvaluateTick(synth_,
				sound.instance,
				glirps::shims::Span<glirps::ParameterBlock>(sound.blocks.data(), sound.blocks.size()),
				glirps::shims::Span<glirps::TickSubBlockSpan>(sound.spans.data(), sound.spans.size()));
			sound.next_block = 0;
			++sound.ticks;
			take_due();
		}
		if (has_due)
			glirps::synthApplyBlock(synth_, due);
	}
}
