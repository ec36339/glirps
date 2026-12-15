#include "impl/Synth.hpp"

#include "glirps/ControlParams.hpp"
#include "glirps/StartError.hpp"
#include "glirps/constants.hpp"
#include "glirps/frequency.hpp"

#include "SoundProgramTestSupport.hpp"

#include <gmock/gmock.h>
#include <gtest/gtest.h>

#include <cstdint>
#include <optional>
#include <span>
#include <tuple>
#include <vector>

namespace
{
	using glirps::InterpolationMode;
	using glirps::Segment;
	using glirps::TableRestart;
	using glirps::ValueRange;
	using glirps::test_support::makeBoolTable;
	using glirps::test_support::makeSegmentTable;
	using glirps::test_support::TestProgramStorage;

	constexpr std::uint32_t test_sample_rate_hz = 48000;
	constexpr std::uint32_t base_tick = glirps::subticks_per_base_tick;
	constexpr float base_gain = 0.5f;
	constexpr float base_pulse_width = 0.25f;

	// One held triangle voice at C-3 with a distinct base gain.
	glirps::SoundProgram& makeProgram(TestProgramStorage& storage)
	{
		storage.program.base_pitch = glirps::Pitch{.semitone = 36, .cents = 0};
		glirps::VoiceProgram voice;
		voice.waveform = glirps::Waveform::triangle;
		voice.gain = base_gain;
		voice.pulse_width = base_pulse_width;
		glirps::test_support::setVoices(storage, {voice});
		return storage.program;
	}

	glirps::VoiceTables& editVoiceTables(TestProgramStorage& storage) { return storage.voice_storage.front().tables; }

	ValueRange<float> makeFixed(float value) { return ValueRange<float>{.min = value, .max = value}; }

	// A one-segment step table of `values`, one base tick each.
	glirps::Table<float> makeStepTable(TestProgramStorage& storage,
		std::vector<ValueRange<float>> values,
		TableRestart restart,
		std::optional<std::uint32_t> loop_start_subtick = std::nullopt)
	{
		const Segment segment{.value_count = static_cast<std::uint16_t>(values.size()),
			.interval_subticks = base_tick,
			.interpolation_mode = InterpolationMode::step};
		glirps::Table<float> table = makeSegmentTable<float>(storage, {segment}, std::move(values), loop_start_subtick);
		table.enabled = true;
		table.restart = restart;
		return table;
	}

	// The gain table 0.1, 0.2, 0.3, 0.4, holding 0.4.
	glirps::Table<float> makeGainRamp(TestProgramStorage& storage, TableRestart restart)
	{
		return makeStepTable(storage, {makeFixed(0.1f), makeFixed(0.2f), makeFixed(0.3f), makeFixed(0.4f)}, restart);
	}

	// One instance of a program, evaluated one base tick at a time. Reads
	// voice 0 of each block.
	class Driver
	{
	public:
		explicit Driver(const glirps::SoundProgram& program,
			std::uint64_t seed = 0,
			glirps::ControlParams params = {},
			std::uint32_t onset_delay_base_ticks = 0)
			: synth_(1, glirps::max_voices_per_instance)
		{
			synth_.configure(test_sample_rate_hz);
			synth_.setGritScale(0.0f);
			auto handle = synth_.start(program, seed, onset_delay_base_ticks, params);
			EXPECT_TRUE(handle.has_value());
			if (handle)
				handle_ = *handle;
		}

		// Evaluates one base tick and returns its block.
		glirps::ParameterBlock block()
		{
			std::vector<glirps::ParameterBlock> blocks(1);
			EXPECT_EQ(synth_.evaluateTick(handle_, blocks), 1U);
			return blocks.front();
		}

		// Evaluates one base tick and returns voice 0 of its block.
		glirps::VoiceParameters tick() { return block().voices.front(); }

		// The cutoffs of the next `count` base ticks.
		std::vector<float> cutoffs(std::uint32_t count)
		{
			std::vector<float> values;
			values.reserve(count);
			for (std::uint32_t i = 0; i < count; ++i)
				values.push_back(block().cutoff_hz);
			return values;
		}

		// The gains of the next `count` base ticks.
		std::vector<float> gains(std::uint32_t count)
		{
			std::vector<float> values;
			values.reserve(count);
			for (std::uint32_t i = 0; i < count; ++i)
				values.push_back(tick().gain);
			return values;
		}

		void setGate(bool gate_on) { synth_.setGate(handle_, gate_on); }

		void setVoiceGate(bool gate_on, std::uint32_t voice = 0)
		{
			glirps::ControlParams params;
			params.voices.at(voice).flags = glirps::VoiceControlFlag::gate;
			params.voices.at(voice).gate = gate_on;
			synth_.updateControlParams(handle_, params);
		}

	private:
		glirps::impl::Synth synth_;
		glirps::ChipInstanceHandle handle_;
	};

	// The cutoff table 1000, 2000, 3000, 4000 Hz, holding 4000, on a program
	// of `voice_count` voices.
	glirps::SoundProgram&
	makeFilterProgram(TestProgramStorage& storage, TableRestart restart, std::uint32_t voice_count = 1)
	{
		storage.program.base_pitch = glirps::Pitch{.semitone = 36, .cents = 0};
		glirps::test_support::setVoices(storage, std::vector<glirps::VoiceProgram>(voice_count));
		storage.program.filter.tables.cutoff = makeStepTable(storage,
			{makeFixed(1000.0f), makeFixed(2000.0f), makeFixed(3000.0f), makeFixed(4000.0f)},
			restart);
		return storage.program;
	}

	std::optional<glirps::StartError> startError(const glirps::SoundProgram& program)
	{
		glirps::impl::Synth synth(1, glirps::max_voices_per_instance);
		synth.configure(test_sample_rate_hz);
		const auto handle = synth.start(program, 0);
		if (handle)
			return std::nullopt;
		return handle.error();
	}
}

TEST(SynthTableRestartTests, EvaluateTick_InstanceGateReopens_RestartsTable)
{
	// ARRANGE
	TestProgramStorage storage;
	const auto& program = makeProgram(storage);
	editVoiceTables(storage).gain = makeGainRamp(storage, TableRestart::voice_gate_on);
	Driver driver(program);

	// ACT
	const auto first_note = driver.gains(3);
	driver.setGate(false);
	const glirps::VoiceParameters closed = driver.tick();
	driver.setGate(true);
	const glirps::VoiceParameters reopened = driver.tick();
	const auto rest = driver.gains(2);

	// ASSERT: time 0 again in the block whose gate opens.
	EXPECT_THAT(first_note, testing::ElementsAre(0.1f, 0.2f, 0.3f));
	EXPECT_FALSE(closed.gate_on);
	EXPECT_EQ(closed.gain, 0.4f);
	EXPECT_TRUE(reopened.gate_on);
	EXPECT_EQ(reopened.gain, 0.1f);
	EXPECT_THAT(rest, testing::ElementsAre(0.2f, 0.3f));
}

TEST(SynthTableRestartTests, EvaluateTick_WithoutRestart_TableKeepsRunning)
{
	// ARRANGE
	TestProgramStorage storage;
	const auto& program = makeProgram(storage);
	editVoiceTables(storage).gain = makeGainRamp(storage, TableRestart::never);
	Driver driver(program);

	// ACT
	const auto first_note = driver.gains(2);
	driver.setGate(false);
	const auto closed = driver.gains(1);
	driver.setGate(true);
	const auto second_note = driver.gains(2);

	// ASSERT
	EXPECT_THAT(first_note, testing::ElementsAre(0.1f, 0.2f));
	EXPECT_THAT(closed, testing::ElementsAre(0.3f));
	EXPECT_THAT(second_note, testing::ElementsAre(0.4f, 0.4f));
}

TEST(SynthTableRestartTests, EvaluateTick_GateTable_RestartsOtherTablesOnEachNote)
{
	// ARRANGE: notes of two ticks, a tick apart, written once in the gate
	// table, which itself runs on.
	TestProgramStorage storage;
	const auto& program = makeProgram(storage);
	editVoiceTables(storage).gain = makeGainRamp(storage, TableRestart::voice_gate_on);
	editVoiceTables(storage).gate = makeBoolTable(storage, {true, true, false}, 0, 1);
	editVoiceTables(storage).gate.enabled = true;
	Driver driver(program);

	// ACT
	std::vector<float> gains;
	std::vector<bool> gates;
	for (int i = 0; i < 7; ++i)
	{
		const glirps::VoiceParameters voice = driver.tick();
		gains.push_back(voice.gain);
		gates.push_back(voice.gate_on);
	}

	// ASSERT
	EXPECT_THAT(gates, testing::ElementsAre(true, true, false, true, true, false, true));
	EXPECT_THAT(gains, testing::ElementsAre(0.1f, 0.2f, 0.3f, 0.1f, 0.2f, 0.3f, 0.1f));
}

TEST(SynthTableRestartTests, EvaluateTick_LiveVoiceGateReopens_RestartsTable)
{
	// ARRANGE
	TestProgramStorage storage;
	const auto& program = makeProgram(storage);
	editVoiceTables(storage).gain = makeGainRamp(storage, TableRestart::voice_gate_on);
	Driver driver(program);

	// ACT
	const auto first_note = driver.gains(2);
	driver.setVoiceGate(false);
	const auto closed = driver.gains(1);
	driver.setVoiceGate(true);
	const auto second_note = driver.gains(2);

	// ASSERT
	EXPECT_THAT(first_note, testing::ElementsAre(0.1f, 0.2f));
	EXPECT_THAT(closed, testing::ElementsAre(0.3f));
	EXPECT_THAT(second_note, testing::ElementsAre(0.1f, 0.2f));
}

TEST(SynthTableRestartTests, EvaluateTick_GateClosedAtStart_TableRunsFromVoiceStartUntilFirstEdge)
{
	// ARRANGE
	TestProgramStorage storage;
	const auto& program = makeProgram(storage);
	editVoiceTables(storage).gain = makeGainRamp(storage, TableRestart::voice_gate_on);
	glirps::ControlParams params;
	params.voices.front().flags = glirps::VoiceControlFlag::gate;
	params.voices.front().gate = false;
	Driver driver(program, 0, params);

	// ACT
	const auto closed = driver.gains(2);
	driver.setVoiceGate(true);
	const auto note = driver.gains(2);

	// ASSERT
	EXPECT_THAT(closed, testing::ElementsAre(0.1f, 0.2f));
	EXPECT_THAT(note, testing::ElementsAre(0.1f, 0.2f));
}

TEST(SynthTableRestartTests, EvaluateTick_LoopingTable_RestartsAtZeroNotLoopStart)
{
	// ARRANGE: loops 0.2, 0.3 after a first 0.1.
	TestProgramStorage storage;
	const auto& program = makeProgram(storage);
	editVoiceTables(storage).gain = makeStepTable(storage,
		{makeFixed(0.1f), makeFixed(0.2f), makeFixed(0.3f)},
		TableRestart::voice_gate_on,
		base_tick);
	Driver driver(program);

	// ACT
	const auto first_note = driver.gains(4);
	driver.setGate(false);
	std::ignore = driver.gains(1);
	driver.setGate(true);
	const auto second_note = driver.gains(2);

	// ASSERT
	EXPECT_THAT(first_note, testing::ElementsAre(0.1f, 0.2f, 0.3f, 0.2f));
	EXPECT_THAT(second_note, testing::ElementsAre(0.1f, 0.2f));
}

TEST(SynthTableRestartTests, EvaluateTick_RestartingPitchSlide_ResetsAccumulator)
{
	// ARRANGE
	TestProgramStorage storage;
	const auto& program = makeProgram(storage);
	editVoiceTables(storage).pitch_slide = makeStepTable(storage, {makeFixed(10.0f)}, TableRestart::voice_gate_on);
	Driver driver(program);

	// ACT
	const float first = driver.tick().frequency_hz;
	std::ignore = driver.tick();
	driver.setGate(false);
	std::ignore = driver.tick();
	driver.setGate(true);
	const float restarted = driver.tick().frequency_hz;

	// ASSERT
	EXPECT_FLOAT_EQ(first, glirps::frequencyHertz(36, 10.0f));
	EXPECT_FLOAT_EQ(restarted, glirps::frequencyHertz(36, 10.0f));
}

TEST(SynthTableRestartTests, EvaluateTick_NonRestartingPitchSlide_KeepsAccumulating)
{
	// ARRANGE
	TestProgramStorage storage;
	const auto& program = makeProgram(storage);
	editVoiceTables(storage).pitch_slide = makeStepTable(storage, {makeFixed(10.0f)}, TableRestart::never);
	Driver driver(program);

	// ACT
	std::ignore = driver.tick();
	driver.setGate(false);
	std::ignore = driver.tick();
	driver.setGate(true);
	const float reopened = driver.tick().frequency_hz;

	// ASSERT
	EXPECT_FLOAT_EQ(reopened, glirps::frequencyHertz(36, 30.0f));
}

TEST(SynthTableRestartTests, EvaluateTick_RestartingPulseWidthDelta_ResetsToBasePulseWidth)
{
	// ARRANGE
	TestProgramStorage storage;
	const auto& program = makeProgram(storage);
	editVoiceTables(storage).pulse_width_delta
		= makeStepTable(storage, {makeFixed(0.125f)}, TableRestart::voice_gate_on);
	Driver driver(program);

	// ACT
	const float first = driver.tick().pulse_width;
	std::ignore = driver.tick();
	driver.setGate(false);
	std::ignore = driver.tick();
	driver.setGate(true);
	const float restarted = driver.tick().pulse_width;

	// ASSERT
	EXPECT_FLOAT_EQ(first, base_pulse_width + 0.125f);
	EXPECT_FLOAT_EQ(restarted, base_pulse_width + 0.125f);
}

TEST(SynthTableRestartTests, EvaluateTick_RestartingRandomValue_DrawsAnewEachNote)
{
	// ARRANGE: one random value, held.
	TestProgramStorage storage;
	const auto& program = makeProgram(storage);
	editVoiceTables(storage).gain
		= makeStepTable(storage, {ValueRange<float>{.min = 0.0f, .max = 1.0f}}, TableRestart::voice_gate_on);
	Driver driver(program, 1234);

	// ACT
	const auto first_note = driver.gains(2);
	driver.setGate(false);
	const auto closed = driver.gains(1);
	driver.setGate(true);
	const auto second_note = driver.gains(2);

	// ASSERT: one draw per note.
	EXPECT_EQ(first_note.at(0), first_note.at(1));
	EXPECT_EQ(closed.at(0), first_note.at(0));
	EXPECT_EQ(second_note.at(0), second_note.at(1));
	EXPECT_NE(second_note.at(0), first_note.at(0));
}

TEST(SynthTableRestartTests, EvaluateTick_NonRestartingRandomValue_KeepsItsDraw)
{
	// ARRANGE
	TestProgramStorage storage;
	const auto& program = makeProgram(storage);
	editVoiceTables(storage).gain
		= makeStepTable(storage, {ValueRange<float>{.min = 0.0f, .max = 1.0f}}, TableRestart::never);
	Driver driver(program, 1234);

	// ACT
	const auto first_note = driver.gains(1);
	driver.setGate(false);
	std::ignore = driver.gains(1);
	driver.setGate(true);
	const auto second_note = driver.gains(1);

	// ASSERT
	EXPECT_EQ(second_note.at(0), first_note.at(0));
}

TEST(SynthTableRestartTests, EvaluateTick_SameSeed_SameDrawsPerNote)
{
	// ARRANGE
	TestProgramStorage storage;
	const auto& program = makeProgram(storage);
	editVoiceTables(storage).gain
		= makeStepTable(storage, {ValueRange<float>{.min = 0.0f, .max = 1.0f}}, TableRestart::voice_gate_on);
	const auto play = [&program]
	{
		Driver driver(program, 99);
		std::vector<float> gains = driver.gains(1);
		driver.setGate(false);
		std::ignore = driver.gains(1);
		driver.setGate(true);
		gains.push_back(driver.gains(1).front());
		return gains;
	};

	// ACT
	const auto first = play();
	const auto second = play();

	// ASSERT
	EXPECT_EQ(first, second);
}

TEST(SynthTableRestartTests, Start_InvalidRestarts_RejectedAsInvalidProgram)
{
	const auto rejects = [](const auto& edit)
	{
		TestProgramStorage storage;
		const auto& program = makeProgram(storage);
		edit(storage);
		return startError(program) == glirps::StartError::invalid_program;
	};

	// A gate table would restart itself.
	EXPECT_TRUE(rejects(
		[](TestProgramStorage& storage)
		{
			editVoiceTables(storage).gate = makeBoolTable(storage, {true}, 0, 1);
			editVoiceTables(storage).gate.enabled = true;
			editVoiceTables(storage).gate.restart = TableRestart::voice_gate_on;
		}));
	// The instance gate and any voice's gate are for filter tables.
	EXPECT_TRUE(rejects([](TestProgramStorage& storage)
		{ editVoiceTables(storage).gain = makeGainRamp(storage, TableRestart::instance_gate_on); }));
	EXPECT_TRUE(rejects([](TestProgramStorage& storage)
		{ editVoiceTables(storage).gain = makeGainRamp(storage, TableRestart::any_voice_gate_on); }));
	// A filter has no voice gate of its own.
	EXPECT_TRUE(rejects([](TestProgramStorage& storage)
		{ storage.program.filter.tables.cutoff = makeGainRamp(storage, TableRestart::voice_gate_on); }));
	// Not an enumerator.
	EXPECT_TRUE(rejects([](TestProgramStorage& storage)
		{ editVoiceTables(storage).gain = makeGainRamp(storage, static_cast<TableRestart>(9)); }));
	// A disabled table is not checked.
	EXPECT_FALSE(rejects(
		[](TestProgramStorage& storage) { editVoiceTables(storage).gate.restart = TableRestart::voice_gate_on; }));
}

// Filter tables

TEST(SynthTableRestartTests, EvaluateTick_FilterOnInstanceGate_RestartsWhenInstanceGateReopens)
{
	// ARRANGE
	TestProgramStorage storage;
	const auto& program = makeFilterProgram(storage, TableRestart::instance_gate_on);
	Driver driver(program);

	// ACT
	const auto first_note = driver.cutoffs(2);
	driver.setGate(false);
	const auto closed = driver.cutoffs(1);
	driver.setGate(true);
	const auto second_note = driver.cutoffs(2);

	// ASSERT
	EXPECT_THAT(first_note, testing::ElementsAre(1000.0f, 2000.0f));
	EXPECT_THAT(closed, testing::ElementsAre(3000.0f));
	EXPECT_THAT(second_note, testing::ElementsAre(1000.0f, 2000.0f));
}

TEST(SynthTableRestartTests, EvaluateTick_FilterOnInstanceGate_IgnoresVoiceGates)
{
	// ARRANGE
	TestProgramStorage storage;
	const auto& program = makeFilterProgram(storage, TableRestart::instance_gate_on);
	Driver driver(program);

	// ACT
	std::ignore = driver.cutoffs(1);
	driver.setVoiceGate(false);
	std::ignore = driver.cutoffs(1);
	driver.setVoiceGate(true);
	const auto reopened = driver.cutoffs(1);

	// ASSERT
	EXPECT_THAT(reopened, testing::ElementsAre(3000.0f));
}

TEST(SynthTableRestartTests, EvaluateTick_FilterOnAnyVoiceGate_RestartsOnEachVoicesNote)
{
	// ARRANGE: two voices, whose notes start at different times.
	TestProgramStorage storage;
	const auto& program = makeFilterProgram(storage, TableRestart::any_voice_gate_on, 2);
	Driver driver(program);

	// ACT
	const auto start = driver.cutoffs(2);
	driver.setVoiceGate(false, 1);
	const auto closed = driver.cutoffs(1);
	driver.setVoiceGate(true, 1);
	const auto voice_one = driver.cutoffs(2);
	driver.setVoiceGate(false, 0);
	std::ignore = driver.cutoffs(1);
	driver.setVoiceGate(true, 0);
	const auto voice_zero = driver.cutoffs(1);

	// ASSERT
	EXPECT_THAT(start, testing::ElementsAre(1000.0f, 2000.0f));
	EXPECT_THAT(closed, testing::ElementsAre(3000.0f));
	EXPECT_THAT(voice_one, testing::ElementsAre(1000.0f, 2000.0f));
	EXPECT_THAT(voice_zero, testing::ElementsAre(1000.0f));
}

TEST(SynthTableRestartTests, EvaluateTick_FilterWithoutRestart_KeepsRunning)
{
	// ARRANGE
	TestProgramStorage storage;
	const auto& program = makeFilterProgram(storage, TableRestart::never);
	Driver driver(program);

	// ACT
	std::ignore = driver.cutoffs(1);
	driver.setGate(false);
	std::ignore = driver.cutoffs(1);
	driver.setGate(true);
	const auto reopened = driver.cutoffs(1);

	// ASSERT
	EXPECT_THAT(reopened, testing::ElementsAre(3000.0f));
}

TEST(SynthTableRestartTests, EvaluateTick_FilterOnInstanceGateWithOnsetDelay_StartsAtOnset)
{
	// ARRANGE: the onset is the third base tick's first block.
	TestProgramStorage storage;
	const auto& restarting = makeFilterProgram(storage, TableRestart::instance_gate_on);
	Driver delayed(restarting, 0, {}, 3);
	TestProgramStorage plain_storage;
	const auto& plain = makeFilterProgram(plain_storage, TableRestart::never);
	Driver plain_delayed(plain, 0, {}, 3);

	// ACT
	const auto restarted = delayed.cutoffs(4);
	const auto running = plain_delayed.cutoffs(4);

	// ASSERT: a table that does not restart runs from the instance's start.
	EXPECT_THAT(restarted, testing::ElementsAre(1000.0f, 2000.0f, 1000.0f, 2000.0f));
	EXPECT_THAT(running, testing::ElementsAre(1000.0f, 2000.0f, 3000.0f, 4000.0f));
}

TEST(SynthTableRestartTests, Start_ValidFilterRestarts_Accepted)
{
	for (const TableRestart restart :
		{TableRestart::never, TableRestart::instance_gate_on, TableRestart::any_voice_gate_on})
	{
		TestProgramStorage storage;
		const auto& program = makeFilterProgram(storage, restart);
		EXPECT_EQ(startError(program), std::nullopt);
	}
}
