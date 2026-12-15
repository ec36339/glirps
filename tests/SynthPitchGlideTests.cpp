#include "impl/Synth.hpp"

#include "glirps/ControlParams.hpp"
#include "glirps/constants.hpp"
#include "glirps/frequency.hpp"

#include "SoundProgramTestSupport.hpp"

#include <gtest/gtest.h>

#include <cmath>
#include <cstdint>
#include <limits>
#include <span>
#include <vector>

// The glide of the live pitch controls, `SoundProgram::pitch_glide_seconds`
// and `VoiceProgram::pitch_glide_seconds`, read from the pitch of voice 0 in
// the parameter blocks that `evaluateTick` emits, with the grit scale at 0.
namespace
{
	using glirps::test_support::TestProgramStorage;

	constexpr std::uint32_t test_sample_rate_hz = 48000;
	constexpr std::int32_t base_semitone = 36;
	constexpr float cents_tolerance = 0.01f;

	// One sustained triangle voice at C-3, with the given glide times and tick
	// multiplier.
	const glirps::SoundProgram& makeProgram(TestProgramStorage& storage,
		float sound_glide_seconds,
		float voice_glide_seconds = 0.0f,
		std::uint32_t tick_multiplier = 1)
	{
		storage.program.base_pitch = glirps::Pitch{.semitone = base_semitone, .cents = 0};
		storage.program.grit.tick_multiplier = tick_multiplier;
		storage.program.pitch_glide_seconds = sound_glide_seconds;
		glirps::VoiceProgram voice;
		voice.waveform = glirps::Waveform::triangle;
		voice.pitch_glide_seconds = voice_glide_seconds;
		glirps::test_support::setVoices(storage, {voice});
		return storage.program;
	}

	// Voice 0's pitch in cents from the base pitch.
	float readCents(const glirps::ParameterBlock& block)
	{
		const float base_hz = glirps::frequencyHertz(base_semitone, 0.0f);
		return 1200.0f * std::log2(block.voices.front().frequency_hz / base_hz);
	}

	// The sound's live pitch, as a control.
	glirps::ControlParams soundPitch(float cents)
	{
		glirps::ControlParams params;
		params.flags = glirps::ControlFlag::pitch_cents;
		params.pitch_cents = cents;
		return params;
	}

	// Voice 0's live pitch, as a control.
	glirps::ControlParams voicePitch(float cents)
	{
		glirps::ControlParams params;
		params.voices.at(0).flags = glirps::VoiceControlFlag::pitch_cents;
		params.voices.at(0).pitch_cents = cents;
		return params;
	}

	// The sound's glide time, as a control.
	glirps::ControlParams soundGlide(float seconds)
	{
		glirps::ControlParams params;
		params.flags = glirps::ControlFlag::pitch_glide_seconds;
		params.pitch_glide_seconds = seconds;
		return params;
	}

	// A started sound whose blocks can be read a base tick at a time.
	class Sound
	{
	public:
		explicit Sound(const glirps::SoundProgram& program, const glirps::ControlParams& start_params = {})
			: synth_(1, glirps::max_voices_per_instance)
			, blocks_(program.grit.tick_multiplier)
		{
			synth_.configure(test_sample_rate_hz);
			synth_.setGritScale(0.0f);
			const auto handle = synth_.start(program, 0, 0, start_params);
			started_ = handle.has_value();
			handle_ = handle.value_or(glirps::ChipInstanceHandle{});
		}

		[[nodiscard]] bool started() const { return started_; }

		void update(const glirps::ControlParams& params) { synth_.updateControlParams(handle_, params); }

		// Voice 0's pitch in every block of the next `base_ticks` base ticks.
		std::vector<float> cents(std::uint32_t base_ticks)
		{
			std::vector<float> values;
			for (std::uint32_t tick = 0; tick < base_ticks; ++tick)
			{
				const std::uint32_t count = synth_.evaluateTick(handle_, blocks_);
				for (const glirps::ParameterBlock& block : std::span(blocks_).first(count))
					values.push_back(readCents(block));
			}
			return values;
		}

	private:
		glirps::impl::Synth synth_;
		std::vector<glirps::ParameterBlock> blocks_;
		glirps::ChipInstanceHandle handle_;
		bool started_ = false;
	};

	void expectNear(const std::vector<float>& actual, const std::vector<float>& expected)
	{
		ASSERT_EQ(actual.size(), expected.size());
		for (std::size_t i = 0; i < actual.size(); ++i)
			EXPECT_NEAR(actual.at(i), expected.at(i), cents_tolerance) << "at block " << i;
	}

	// Whether `start` accepts `program`.
	bool starts(const glirps::SoundProgram& program)
	{
		glirps::impl::Synth synth(1, glirps::max_voices_per_instance);
		synth.configure(test_sample_rate_hz);
		return synth.start(program, 0).has_value();
	}
}

// Without a glide time, a live pitch changes in one step, at the next tick,
// as before.
TEST(SynthPitchGlideTests, EvaluateTick_NoGlide_StepsAtTheNextTick)
{
	// ARRANGE
	TestProgramStorage storage;
	Sound sound(makeProgram(storage, 0.0f));
	ASSERT_TRUE(sound.started());
	static_cast<void>(sound.cents(1));

	// ACT
	sound.update(soundPitch(1200.0f));
	const std::vector<float> cents = sound.cents(2);

	// ASSERT
	expectNear(cents, {1200.0f, 1200.0f});
}

// A glide of 0.1 s at 50 ticks a second takes five equal steps, and the last
// one lands on the target.
TEST(SynthPitchGlideTests, EvaluateTick_SoundGlide_ReachesTheTargetInEqualSteps)
{
	// ARRANGE
	TestProgramStorage storage;
	Sound sound(makeProgram(storage, 0.1f));
	static_cast<void>(sound.cents(1));

	// ACT
	sound.update(soundPitch(1200.0f));
	const std::vector<float> cents = sound.cents(7);

	// ASSERT
	expectNear(cents, {240.0f, 480.0f, 720.0f, 960.0f, 1200.0f, 1200.0f, 1200.0f});
}

// The glide steps once per effective tick, so a higher tick multiplier takes
// more, smaller steps over the same time.
TEST(SynthPitchGlideTests, EvaluateTick_TickMultiplier_StepsEveryEffectiveTick)
{
	// ARRANGE
	TestProgramStorage storage;
	Sound sound(makeProgram(storage, 0.02f, 0.0f, 4));
	static_cast<void>(sound.cents(1));

	// ACT
	sound.update(soundPitch(400.0f));
	const std::vector<float> cents = sound.cents(2);

	// ASSERT
	expectNear(cents, {100.0f, 200.0f, 300.0f, 400.0f, 400.0f, 400.0f, 400.0f, 400.0f});
}

// The pitch given to `start` applies at once; only later changes glide.
TEST(SynthPitchGlideTests, EvaluateTick_PitchAtStart_AppliesAtOnce)
{
	// ARRANGE
	TestProgramStorage storage;
	glirps::ControlParams start_params = soundPitch(500.0f);
	start_params.voices.at(0).flags = glirps::VoiceControlFlag::pitch_cents;
	start_params.voices.at(0).pitch_cents = 200.0f;

	// ACT
	Sound sound(makeProgram(storage, 0.1f, 0.1f), start_params);
	const std::vector<float> cents = sound.cents(2);

	// ASSERT
	expectNear(cents, {700.0f, 700.0f});
}

// A reset of the live pitch glides back to 0.
TEST(SynthPitchGlideTests, EvaluateTick_PitchReset_GlidesBack)
{
	// ARRANGE
	TestProgramStorage storage;
	Sound sound(makeProgram(storage, 0.04f));
	sound.update(soundPitch(1000.0f));
	static_cast<void>(sound.cents(3));
	glirps::ControlParams reset;
	reset.reset_flags = glirps::ControlFlag::pitch_cents;

	// ACT
	sound.update(reset);
	const std::vector<float> cents = sound.cents(3);

	// ASSERT
	expectNear(cents, {500.0f, 0.0f, 0.0f});
}

// A new target during a glide glides from where the pitch is.
TEST(SynthPitchGlideTests, EvaluateTick_NewTargetDuringAGlide_StartsFromTheCurrentPitch)
{
	// ARRANGE
	TestProgramStorage storage;
	Sound sound(makeProgram(storage, 0.1f));
	sound.update(soundPitch(1000.0f));
	static_cast<void>(sound.cents(2));

	// ACT: from 400 cents to -100 in five steps.
	sound.update(soundPitch(-100.0f));
	const std::vector<float> cents = sound.cents(5);

	// ASSERT
	expectNear(cents, {300.0f, 200.0f, 100.0f, 0.0f, -100.0f});
}

// A new glide time during a glide takes the rest of it from the current pitch.
TEST(SynthPitchGlideTests, EvaluateTick_GlideTimeChangedDuringAGlide_TakesTheRestFromHere)
{
	// ARRANGE
	TestProgramStorage storage;
	Sound sound(makeProgram(storage, 0.2f));
	sound.update(soundPitch(1000.0f));
	static_cast<void>(sound.cents(5));

	// ACT: from 500 cents, the rest in two steps.
	sound.update(soundGlide(0.04f));
	const std::vector<float> cents = sound.cents(3);

	// ASSERT
	expectNear(cents, {750.0f, 1000.0f, 1000.0f});
}

// A live glide time replaces the program's until a reset.
TEST(SynthPitchGlideTests, EvaluateTick_GlideTimeControl_ReplacesTheProgramsUntilAReset)
{
	// ARRANGE
	TestProgramStorage storage;
	Sound sound(makeProgram(storage, 0.0f));
	sound.update(soundGlide(0.04f));

	// ACT
	sound.update(soundPitch(400.0f));
	const std::vector<float> glided = sound.cents(2);
	glirps::ControlParams reset;
	reset.reset_flags = glirps::ControlFlag::pitch_glide_seconds;
	sound.update(reset);
	sound.update(soundPitch(0.0f));
	const std::vector<float> stepped = sound.cents(1);

	// ASSERT
	expectNear(glided, {200.0f, 400.0f});
	expectNear(stepped, {0.0f});
}

// A live glide time is clamped to the longest glide, and a non-finite one is
// ignored.
TEST(SynthPitchGlideTests, EvaluateTick_GlideTimeControlOutOfRange_IsClampedOrIgnored)
{
	// ARRANGE
	TestProgramStorage storage;
	Sound sound(makeProgram(storage, 0.0f));

	// ACT: 1000 cents over 10 seconds is 2 cents a tick.
	sound.update(soundGlide(100.0f));
	sound.update(soundGlide(std::numeric_limits<float>::quiet_NaN()));
	sound.update(soundPitch(1000.0f));
	const std::vector<float> cents = sound.cents(2);

	// ASSERT
	expectNear(cents, {2.0f, 4.0f});
}

// The voice's live pitch glides with the voice's glide time, apart from the
// sound's, and the two add up.
TEST(SynthPitchGlideTests, EvaluateTick_VoiceGlide_GlidesApartFromTheSounds)
{
	// ARRANGE
	TestProgramStorage storage;
	Sound sound(makeProgram(storage, 0.0f, 0.04f));
	glirps::ControlParams both = voicePitch(200.0f);
	both.flags = glirps::ControlFlag::pitch_cents;
	both.pitch_cents = 1000.0f;

	// ACT
	sound.update(both);
	const std::vector<float> cents = sound.cents(3);

	// ASSERT
	expectNear(cents, {1100.0f, 1200.0f, 1200.0f});
}

// A live glide time for one voice replaces that voice's glide time.
TEST(SynthPitchGlideTests, EvaluateTick_VoiceGlideTimeControl_ReplacesTheVoices)
{
	// ARRANGE
	TestProgramStorage storage;
	Sound sound(makeProgram(storage, 0.0f, 0.0f));
	glirps::ControlParams glide;
	glide.voices.at(0).flags = glirps::VoiceControlFlag::pitch_glide_seconds;
	glide.voices.at(0).pitch_glide_seconds = 0.04f;
	sound.update(glide);

	// ACT
	sound.update(voicePitch(-400.0f));
	const std::vector<float> cents = sound.cents(2);

	// ASSERT
	expectNear(cents, {-200.0f, -400.0f});
}

// `start` rejects a glide time of the sound or of a voice outside
// `[0, pitch_glide_seconds_ceiling]`.
TEST(SynthPitchGlideTests, Start_GlideTimeOutOfRange_IsRejected)
{
	for (const float seconds : {-0.01f, 10.5f, std::numeric_limits<float>::quiet_NaN()})
	{
		SCOPED_TRACE(seconds);
		TestProgramStorage sound_storage;
		EXPECT_FALSE(starts(makeProgram(sound_storage, seconds)));
		TestProgramStorage voice_storage;
		EXPECT_FALSE(starts(makeProgram(voice_storage, 0.0f, seconds)));
	}
	TestProgramStorage longest;
	EXPECT_TRUE(starts(makeProgram(longest, glirps::pitch_glide_seconds_ceiling, glirps::pitch_glide_seconds_ceiling)));
}
