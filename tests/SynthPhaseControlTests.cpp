#include "impl/Synth.hpp"

#include "glirps/ControlParams.hpp"
#include "glirps/constants.hpp"

#include "SoundProgramTestSupport.hpp"

#include <gmock/gmock.h>
#include <gtest/gtest.h>

#include <cstdint>
#include <optional>
#include <tuple>
#include <vector>

namespace
{
	using glirps::ControlFlag;
	using glirps::InterpolationMode;
	using glirps::Segment;
	using glirps::TableRestart;
	using glirps::ValueRange;
	using glirps::VoiceControlFlag;
	using glirps::test_support::makeSegmentTable;
	using glirps::test_support::TestProgramStorage;

	constexpr std::uint32_t test_sample_rate_hz = 48000;
	constexpr std::uint32_t base_tick = glirps::subticks_per_base_tick;

	// A program of `voice_count` held voices.
	glirps::SoundProgram& makeProgram(TestProgramStorage& storage, std::uint32_t voice_count = 1)
	{
		storage.program.base_pitch = glirps::Pitch{.semitone = 36, .cents = 0};
		glirps::test_support::setVoices(storage, std::vector<glirps::VoiceProgram>(voice_count));
		return storage.program;
	}

	// The step table 0.1, 0.2, 0.3, 0.4, one base tick each, holding 0.4, all
	// times `scale`.
	glirps::Table<float>
	makeRamp(TestProgramStorage& storage, TableRestart restart = TableRestart::never, float scale = 1.0f)
	{
		std::vector<ValueRange<float>> values;
		for (const float value : {0.1f, 0.2f, 0.3f, 0.4f})
			values.push_back(ValueRange<float>{.min = value * scale, .max = value * scale});
		glirps::Table<float> table = makeSegmentTable<float>(storage,
			{Segment{.value_count = 4, .interval_subticks = base_tick, .interpolation_mode = InterpolationMode::step}},
			std::move(values));
		table.enabled = true;
		table.restart = restart;
		return table;
	}

	// One instance, evaluated one base tick at a time.
	class Driver
	{
	public:
		explicit Driver(const glirps::SoundProgram& program, glirps::ControlParams params = {})
			: synth_(1, glirps::max_voices_per_instance)
		{
			synth_.configure(test_sample_rate_hz);
			synth_.setGritScale(0.0f);
			auto handle = synth_.start(program, 0, 0, params);
			EXPECT_TRUE(handle.has_value());
			if (handle)
				handle_ = *handle;
		}

		glirps::ParameterBlock block()
		{
			std::vector<glirps::ParameterBlock> blocks(1);
			EXPECT_EQ(synth_.evaluateTick(handle_, blocks), 1U);
			return blocks.front();
		}

		std::vector<float> gains(std::uint32_t count, std::uint32_t voice = 0)
		{
			std::vector<float> values;
			values.reserve(count);
			for (std::uint32_t i = 0; i < count; ++i)
				values.push_back(block().voices.at(voice).gain);
			return values;
		}

		std::vector<float> cutoffs(std::uint32_t count)
		{
			std::vector<float> values;
			values.reserve(count);
			for (std::uint32_t i = 0; i < count; ++i)
				values.push_back(block().cutoff_hz);
			return values;
		}

		void setGate(bool gate_on) { synth_.setGate(handle_, gate_on); }

		void update(const glirps::ControlParams& params) { synth_.updateControlParams(handle_, params); }

	private:
		glirps::impl::Synth synth_;
		glirps::ChipInstanceHandle handle_;
	};

	// Start controls giving voice `voice` the start phase `phase`.
	glirps::ControlParams startPhase(float phase, std::uint32_t voice = 0)
	{
		glirps::ControlParams params;
		params.voices.at(voice).flags = VoiceControlFlag::start_phase;
		params.voices.at(voice).start_phase = phase;
		return params;
	}

	// Start controls starting the tables `subticks` in.
	glirps::ControlParams tableStart(std::uint32_t subticks)
	{
		glirps::ControlParams params;
		params.flags = ControlFlag::table_start_subticks;
		params.table_start_subticks = subticks;
		return params;
	}
}

// Phase restart

TEST(SynthPhaseControlTests, EvaluateTick_Defaults_LeavePhaseRunning)
{
	// ARRANGE
	TestProgramStorage storage;
	Driver driver(makeProgram(storage));

	// ACT
	const glirps::VoiceParameters voice = driver.block().voices.front();

	// ASSERT
	EXPECT_FALSE(voice.restart_phase_on_gate);
	EXPECT_EQ(voice.start_phase, 0.0f);
}

TEST(SynthPhaseControlTests, EvaluateTick_ProgramRestartAndStartPhase_CarriedByEveryBlock)
{
	// ARRANGE
	TestProgramStorage storage;
	auto& program = makeProgram(storage, 2);
	storage.voice_storage.at(1).restart_phase_on_gate = true;
	Driver driver(program, startPhase(0.25f, 1));

	// ACT
	const glirps::ParameterBlock first = driver.block();
	const glirps::ParameterBlock second = driver.block();

	// ASSERT
	for (const glirps::ParameterBlock& block : {first, second})
	{
		EXPECT_FALSE(block.voices.at(0).restart_phase_on_gate);
		EXPECT_EQ(block.voices.at(0).start_phase, 0.0f);
		EXPECT_TRUE(block.voices.at(1).restart_phase_on_gate);
		EXPECT_EQ(block.voices.at(1).start_phase, 0.25f);
	}
}

TEST(SynthPhaseControlTests, EvaluateTick_StartPhaseOutOfRange_Clamped)
{
	// ARRANGE
	TestProgramStorage storage;
	auto& program = makeProgram(storage, 2);
	glirps::ControlParams params = startPhase(-1.0f, 0);
	params.voices.at(1).flags = VoiceControlFlag::start_phase;
	params.voices.at(1).start_phase = 3.0f;
	Driver driver(program, params);

	// ACT
	const glirps::ParameterBlock block = driver.block();

	// ASSERT
	EXPECT_EQ(block.voices.at(0).start_phase, 0.0f);
	EXPECT_EQ(block.voices.at(1).start_phase, 1.0f);
}

TEST(SynthPhaseControlTests, UpdateControlParams_RestartPhaseOnGate_OverridesUntilReset)
{
	// ARRANGE
	TestProgramStorage storage;
	auto& program = makeProgram(storage);
	storage.voice_storage.front().restart_phase_on_gate = true;
	Driver driver(program);
	glirps::ControlParams off;
	off.voices.front().flags = VoiceControlFlag::restart_phase_on_gate;
	off.voices.front().restart_phase_on_gate = false;
	glirps::ControlParams reset;
	reset.voices.front().reset_flags = VoiceControlFlag::restart_phase_on_gate;

	// ACT
	const bool authored = driver.block().voices.front().restart_phase_on_gate;
	driver.update(off);
	const bool overridden = driver.block().voices.front().restart_phase_on_gate;
	driver.update(reset);
	const bool restored = driver.block().voices.front().restart_phase_on_gate;

	// ASSERT
	EXPECT_TRUE(authored);
	EXPECT_FALSE(overridden);
	EXPECT_TRUE(restored);
}

TEST(SynthPhaseControlTests, UpdateControlParams_StartOnlyControls_Ignored)
{
	// ARRANGE
	TestProgramStorage storage;
	auto& program = makeProgram(storage);
	storage.voice_storage.front().tables.gain = makeRamp(storage);
	Driver driver(program, startPhase(0.5f));
	glirps::ControlParams params = startPhase(0.75f);
	params.flags = ControlFlag::table_start_subticks;
	params.table_start_subticks = 2 * base_tick;
	params.voices.front().reset_flags = VoiceControlFlag::start_phase;
	params.reset_flags = ControlFlag::table_start_subticks;

	// ACT
	std::ignore = driver.block();
	driver.update(params);
	const glirps::VoiceParameters voice = driver.block().voices.front();

	// ASSERT
	EXPECT_EQ(voice.start_phase, 0.5f);
	EXPECT_EQ(voice.gain, 0.2f);
}

// Table start offset

TEST(SynthPhaseControlTests, EvaluateTick_TableStartSubticks_StartsTablesPartWayIn)
{
	// ARRANGE
	TestProgramStorage storage;
	auto& program = makeProgram(storage);
	storage.voice_storage.front().tables.gain = makeRamp(storage);
	program.filter.tables.cutoff = makeRamp(storage, TableRestart::never, 10000.0f);
	Driver driver(program, tableStart(2 * base_tick));

	// ACT
	const glirps::ParameterBlock first = driver.block();
	const glirps::ParameterBlock second = driver.block();

	// ASSERT
	EXPECT_EQ(first.voices.front().gain, 0.3f);
	EXPECT_EQ(second.voices.front().gain, 0.4f);
	EXPECT_EQ(first.cutoff_hz, 3000.0f);
}

TEST(SynthPhaseControlTests, EvaluateTick_TableStartSubticksWithoutFlag_Ignored)
{
	// ARRANGE
	TestProgramStorage storage;
	auto& program = makeProgram(storage);
	storage.voice_storage.front().tables.gain = makeRamp(storage);
	glirps::ControlParams params;
	params.table_start_subticks = 2 * base_tick;
	Driver driver(program, params);

	// ACT
	const auto gains = driver.gains(1);

	// ASSERT
	EXPECT_THAT(gains, testing::ElementsAre(0.1f));
}

TEST(SynthPhaseControlTests, EvaluateTick_TableStartSubticksAndVoiceStart_VoiceStartsOnTime)
{
	// ARRANGE: the voice starts at its own time, with its tables offset.
	TestProgramStorage storage;
	auto& program = makeProgram(storage);
	storage.voice_storage.front().start_subtick = 2 * base_tick;
	storage.voice_storage.front().tables.gain = makeRamp(storage);
	Driver driver(program, tableStart(base_tick));

	// ACT
	std::vector<bool> gates;
	std::vector<float> gains;
	for (int i = 0; i < 4; ++i)
	{
		const glirps::VoiceParameters voice = driver.block().voices.front();
		gates.push_back(voice.gate_on);
		gains.push_back(voice.gain);
	}

	// ASSERT
	EXPECT_THAT(gates, testing::ElementsAre(false, false, true, true));
	EXPECT_THAT(std::vector<float>(gains.begin() + 2, gains.end()), testing::ElementsAre(0.2f, 0.3f));
}

TEST(SynthPhaseControlTests, EvaluateTick_TableStartSubticks_RestartingTableKeepsOffsetForFirstNoteOnly)
{
	// ARRANGE
	TestProgramStorage storage;
	auto& program = makeProgram(storage);
	storage.voice_storage.front().tables.gain = makeRamp(storage, TableRestart::voice_gate_on);
	program.filter.tables.cutoff = makeRamp(storage, TableRestart::instance_gate_on, 10000.0f);
	Driver driver(program, tableStart(base_tick));

	// ACT
	const float first_cutoff = driver.block().cutoff_hz;
	const auto first_note = driver.gains(1);
	driver.setGate(false);
	std::ignore = driver.gains(1);
	driver.setGate(true);
	const glirps::ParameterBlock second_note = driver.block();

	// ASSERT
	EXPECT_EQ(first_cutoff, 2000.0f);
	EXPECT_THAT(first_note, testing::ElementsAre(0.3f));
	EXPECT_EQ(second_note.voices.front().gain, 0.1f);
	EXPECT_EQ(second_note.cutoff_hz, 1000.0f);
}
