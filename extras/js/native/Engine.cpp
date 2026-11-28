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
	}

	bool Engine::create(std::uint32_t sample_rate_hz, std::uint32_t oversampling)
	{
		// Above the default factor, configuring can allocate, and a failed
		// allocation ends the program.
		if (synth_ != nullptr || sample_rate_hz < min_sample_rate_hz || sample_rate_hz > max_sample_rate_hz
			|| oversampling < 1 || oversampling > glirps::default_oversampling_factor)
			return false;
		const glirps::CreateResult created
			= glirps::synthCreate(max_instances, max_instances * glirps::max_voices_per_instance);
		if (!created)
			return false;
		synth_ = created.synth;
		sample_rate_hz_ = sample_rate_hz;
		glirps::synthConfigure(synth_, sample_rate_hz, oversampling);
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
			slot.used = false;
		return true;
	}

	int Engine::start(std::uint32_t program_id, std::uint64_t seed)
	{
		if (program_id >= max_programs || !programs_.at(program_id).used || programs_.at(program_id).disposed)
			return result_invalid;
		for (Sound& sound : sounds_)
		{
			if (sound.state != SoundState::free)
				continue;
			sound = Sound{};
			sound.state = SoundState::playing;
			sound.token = next_token_;
			sound.program = program_id;
			sound.seed = seed;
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

	void Engine::render(std::span<float, glirps::sub_block_frame_count> output)
	{
		advanceControl();
		glirps::synthRender(synth_, glirps::shims::Span<float>(output.data(), output.size()));
		for (Sound& sound : sounds_)
			if (sound.state == SoundState::playing && sound.started)
				sound.frames += glirps::sub_block_frame_count;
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
		const glirps::StartResult started
			= glirps::synthStart(synth_, programs_.at(sound.program).data.program, sound.seed);
		if (!started)
		{
			error = started.error;
			return false;
		}
		sound.instance = started.instance;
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
			slot.used = false;
		sound.state = next;
	}

	// Called before each sub-block. Evaluates a base tick of a sound once the
	// tick's first frame has been reached. Tick positions come from the total
	// tick count, so they do not drift at sample rates where a tick is not a
	// whole number of sub-blocks.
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
			if (sound.frames * glirps::control_grid_base_rate_hz < sound.ticks * sample_rate_hz_)
				continue;
			if (glirps::synthIsComplete(synth_, sound.instance))
			{
				finish(sound, SoundState::ended);
				continue;
			}
			// Loaded programs keep the default grit profile, which has one
			// parameter block per base tick.
			std::array<glirps::ParameterBlock, 1> blocks;
			if (glirps::synthEvaluateTick(synth_,
					sound.instance,
					glirps::shims::Span<glirps::ParameterBlock>(blocks.data(), blocks.size()))
				> 0)
				glirps::synthApplyBlock(synth_, blocks.front());
			++sound.ticks;
		}
	}
}
