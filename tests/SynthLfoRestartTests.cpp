#include "impl/Synth.hpp"

#include "glirps/ControlParams.hpp"
#include "glirps/Lfo.hpp"
#include "glirps/StartError.hpp"
#include "glirps/constants.hpp"
#include "glirps/frequency.hpp"

#include "SoundProgramTestSupport.hpp"

#include <gtest/gtest.h>

#include <cmath>
#include <cstdint>
#include <functional>
#include <optional>
#include <tuple>
#include <vector>

// The `Lfo::restart` of the voice and filter LFOs, read from the parameter
// blocks that `evaluateTick` emits, with the grit scale at 0 so nothing is
// quantized.
namespace
{
	using glirps::Lfo;
	using glirps::LfoShape;
	using glirps::TableRestart;
	using glirps::test_support::TestProgramStorage;

	constexpr std::uint32_t test_sample_rate_hz = 48000;
	constexpr std::uint32_t base_tick = glirps::subticks_per_base_tick;
	// At 12.5 Hz a cycle is four base ticks, so a rising saw of depth 1 reads
	// -1, -0.5, 0 and 0.5 on the ticks of a cycle.
	constexpr float quarter_cycle_hz = 12.5f;
	constexpr std::int32_t base_semitone = 36;
	constexpr float base_cutoff_hz = 1000.0f;
	constexpr float cents_tolerance = 0.01f;
	constexpr float hz_tolerance = 0.01f;

	// The saw of depth 1 semitone, in cents, on the ticks of a cycle.
	std::vector<float> sawCents() { return {-100.0f, -50.0f, 0.0f, 50.0f}; }

	// One sustained triangle voice at C-3, or `voice_count` of them, with a
	// lowpass filter at the base cutoff.
	glirps::SoundProgram& makeProgram(TestProgramStorage& storage, std::uint32_t voice_count = 1)
	{
		storage.program.base_pitch = glirps::Pitch{.semitone = base_semitone, .cents = 0};
		storage.program.filter.cutoff_hz = base_cutoff_hz;
		glirps::VoiceProgram voice;
		voice.waveform = glirps::Waveform::triangle;
		glirps::test_support::setVoices(storage, std::vector<glirps::VoiceProgram>(voice_count, voice));
		return storage.program;
	}

	glirps::VoiceProgram& editVoice(TestProgramStorage& storage) { return storage.voice_storage.front(); }

	// An enabled LFO at `quarter_cycle_hz`.
	Lfo makeLfo(LfoShape shape, float depth, TableRestart restart)
	{
		return Lfo{.enabled = true, .shape = shape, .hz = quarter_cycle_hz, .depth = depth, .restart = restart};
	}

	// One instance of a program, evaluated one base tick at a time.
	class Driver
	{
	public:
		explicit Driver(const glirps::SoundProgram& program, std::uint64_t seed = 0, glirps::ControlParams params = {})
			: synth_(1, glirps::max_voices_per_instance)
		{
			synth_.configure(test_sample_rate_hz);
			synth_.setGritScale(0.0f);
			auto handle = synth_.start(program, seed, 0, params);
			EXPECT_TRUE(handle.has_value());
			if (handle)
				handle_ = *handle;
		}

		// Voice 0's pitch in cents from the base pitch over the next `count`
		// base ticks.
		std::vector<float> cents(std::uint32_t count)
		{
			const float base_hz = glirps::frequencyHertz(base_semitone, 0.0f);
			return read(count,
				[base_hz](const glirps::ParameterBlock& block)
				{ return 1200.0f * std::log2(block.voices.front().frequency_hz / base_hz); });
		}

		// The cutoffs of the next `count` base ticks.
		std::vector<float> cutoffs(std::uint32_t count)
		{
			return read(count, [](const glirps::ParameterBlock& block) { return block.cutoff_hz; });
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
		std::vector<float> read(std::uint32_t count, const std::function<float(const glirps::ParameterBlock&)>& field)
		{
			std::vector<float> values;
			std::vector<glirps::ParameterBlock> blocks(1);
			for (std::uint32_t i = 0; i < count; ++i)
			{
				EXPECT_EQ(synth_.evaluateTick(handle_, blocks), 1U);
				values.push_back(field(blocks.front()));
			}
			return values;
		}

		glirps::impl::Synth synth_;
		glirps::ChipInstanceHandle handle_;
	};

	void expectNear(const std::vector<float>& actual, const std::vector<float>& expected, float within)
	{
		ASSERT_EQ(actual.size(), expected.size());
		for (std::size_t i = 0; i < actual.size(); ++i)
			EXPECT_NEAR(actual.at(i), expected.at(i), within) << "at block " << i;
	}

	// The cutoffs of a saw of depth 1 octave around the base cutoff, on the
	// ticks of a cycle.
	std::vector<float> sawCutoffs()
	{
		std::vector<float> cutoffs;
		cutoffs.reserve(4);
		for (const float cents : sawCents())
			cutoffs.push_back(base_cutoff_hz * std::exp2(cents / 100.0f));
		return cutoffs;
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

// Voice LFOs

TEST(SynthLfoRestartTests, EvaluateTick_InstanceGateReopens_RestartsVoiceLfo)
{
	// ARRANGE
	TestProgramStorage storage;
	const auto& program = makeProgram(storage);
	editVoice(storage).lfos.pitch_offset = makeLfo(LfoShape::saw, 1.0f, TableRestart::voice_gate_on);
	Driver driver(program);

	// ACT
	const auto first_note = driver.cents(2);
	driver.setGate(false);
	const auto closed = driver.cents(1);
	driver.setGate(true);
	const auto second_note = driver.cents(4);

	// ASSERT: time 0 again in the block whose gate opens.
	expectNear(first_note, {-100.0f, -50.0f}, cents_tolerance);
	expectNear(closed, {0.0f}, cents_tolerance);
	expectNear(second_note, sawCents(), cents_tolerance);
}

TEST(SynthLfoRestartTests, EvaluateTick_WithoutRestart_VoiceLfoKeepsRunning)
{
	// ARRANGE
	TestProgramStorage storage;
	const auto& program = makeProgram(storage);
	editVoice(storage).lfos.pitch_offset = makeLfo(LfoShape::saw, 1.0f, TableRestart::never);
	Driver driver(program);

	// ACT
	const auto first_note = driver.cents(2);
	driver.setGate(false);
	const auto closed = driver.cents(1);
	driver.setGate(true);
	const auto second_note = driver.cents(2);

	// ASSERT
	expectNear(first_note, {-100.0f, -50.0f}, cents_tolerance);
	expectNear(closed, {0.0f}, cents_tolerance);
	expectNear(second_note, {50.0f, -100.0f}, cents_tolerance);
}

TEST(SynthLfoRestartTests, EvaluateTick_GateTable_RestartsVoiceLfoOnEachNote)
{
	// ARRANGE: notes of two ticks, a tick apart, written once in the gate
	// table, which itself runs on.
	TestProgramStorage storage;
	const auto& program = makeProgram(storage);
	editVoice(storage).lfos.pitch_offset = makeLfo(LfoShape::saw, 1.0f, TableRestart::voice_gate_on);
	editVoice(storage).tables.gate = glirps::test_support::makeBoolTable(storage, {true, true, false}, 0, 1);
	editVoice(storage).tables.gate.enabled = true;
	Driver driver(program);

	// ACT
	const auto cents = driver.cents(7);

	// ASSERT
	expectNear(cents, {-100.0f, -50.0f, 0.0f, -100.0f, -50.0f, 0.0f, -100.0f}, cents_tolerance);
}

TEST(SynthLfoRestartTests, EvaluateTick_LiveVoiceGateReopens_RestartsVoiceLfo)
{
	// ARRANGE
	TestProgramStorage storage;
	const auto& program = makeProgram(storage);
	editVoice(storage).lfos.pitch_offset = makeLfo(LfoShape::saw, 1.0f, TableRestart::voice_gate_on);
	Driver driver(program);

	// ACT
	const auto first_note = driver.cents(3);
	driver.setVoiceGate(false);
	const auto closed = driver.cents(1);
	driver.setVoiceGate(true);
	const auto second_note = driver.cents(2);

	// ASSERT
	expectNear(first_note, {-100.0f, -50.0f, 0.0f}, cents_tolerance);
	expectNear(closed, {50.0f}, cents_tolerance);
	expectNear(second_note, {-100.0f, -50.0f}, cents_tolerance);
}

TEST(SynthLfoRestartTests, EvaluateTick_GateClosedAtStart_VoiceLfoRunsFromVoiceStartUntilFirstEdge)
{
	// ARRANGE
	TestProgramStorage storage;
	const auto& program = makeProgram(storage);
	editVoice(storage).lfos.pitch_offset = makeLfo(LfoShape::saw, 1.0f, TableRestart::voice_gate_on);
	glirps::ControlParams params;
	params.voices.front().flags = glirps::VoiceControlFlag::gate;
	params.voices.front().gate = false;
	Driver driver(program, 0, params);

	// ACT
	const auto closed = driver.cents(3);
	driver.setVoiceGate(true);
	const auto note = driver.cents(2);

	// ASSERT
	expectNear(closed, {-100.0f, -50.0f, 0.0f}, cents_tolerance);
	expectNear(note, {-100.0f, -50.0f}, cents_tolerance);
}

TEST(SynthLfoRestartTests, EvaluateTick_Restart_StartsDelayAndFadeInOver)
{
	// ARRANGE: a square of depth 1 semitone, two ticks of delay, then four of
	// fade-in.
	TestProgramStorage storage;
	const auto& program = makeProgram(storage);
	Lfo lfo = makeLfo(LfoShape::square, 1.0f, TableRestart::voice_gate_on);
	lfo.delay_subticks = 2 * base_tick;
	lfo.fade_in_subticks = 4 * base_tick;
	editVoice(storage).lfos.pitch_offset = lfo;
	Driver driver(program);
	const std::vector<float> note = {0.0f, 0.0f, 0.0f, 25.0f, -50.0f, -75.0f, 100.0f, 100.0f};

	// ACT
	const auto first_note = driver.cents(8);
	driver.setGate(false);
	std::ignore = driver.cents(1);
	driver.setGate(true);
	const auto second_note = driver.cents(8);

	// ASSERT
	expectNear(first_note, note, cents_tolerance);
	expectNear(second_note, note, cents_tolerance);
}

// An LFO and a table of the same target that restart on the same edge do
// so in the same tick.
TEST(SynthLfoRestartTests, EvaluateTick_LfoAndTableOfOneTarget_RestartInTheSameTick)
{
	// ARRANGE: a pitch offset table of 0, 1, 2 and 3 semitones, holding 3.
	TestProgramStorage storage;
	const auto& program = makeProgram(storage);
	editVoice(storage).tables.pitch_offset
		= glirps::test_support::makeFloatTable(storage, {0.0f, 1.0f, 2.0f, 3.0f}, 0, 1);
	editVoice(storage).tables.pitch_offset.enabled = true;
	editVoice(storage).tables.pitch_offset.restart = TableRestart::voice_gate_on;
	editVoice(storage).lfos.pitch_offset = makeLfo(LfoShape::saw, 1.0f, TableRestart::voice_gate_on);
	Driver driver(program);
	const std::vector<float> note = {-100.0f, 50.0f, 200.0f};

	// ACT
	const auto first_note = driver.cents(3);
	driver.setVoiceGate(false);
	std::ignore = driver.cents(1);
	driver.setVoiceGate(true);
	const auto second_note = driver.cents(3);

	// ASSERT
	expectNear(first_note, note, cents_tolerance);
	expectNear(second_note, note, cents_tolerance);
}

// Random

// A restarting random LFO draws anew on each note, as a restarting table
// does, while one that never restarts holds its value through the cycle.
TEST(SynthLfoRestartTests, EvaluateTick_RestartingRandomLfo_DrawsAnewEachNote)
{
	const auto play = [](TableRestart restart)
	{
		TestProgramStorage storage;
		const auto& program = makeProgram(storage);
		editVoice(storage).lfos.pitch_offset = makeLfo(LfoShape::random, 1.0f, restart);
		Driver driver(program, 1234);
		std::vector<float> cents = driver.cents(2);
		driver.setGate(false);
		std::ignore = driver.cents(1);
		driver.setGate(true);
		const std::vector<float> second_note = driver.cents(1);
		cents.push_back(second_note.front());
		return cents;
	};

	// ACT
	const auto restarting = play(TableRestart::voice_gate_on);
	const auto again = play(TableRestart::voice_gate_on);
	const auto running = play(TableRestart::never);

	// ASSERT: the second note is the fourth tick, still in the first cycle.
	EXPECT_EQ(restarting.at(0), restarting.at(1));
	EXPECT_NE(restarting.at(2), restarting.at(0));
	EXPECT_EQ(restarting, again);
	EXPECT_EQ(running.at(2), running.at(0));
}

// The filter LFO

TEST(SynthLfoRestartTests, EvaluateTick_CutoffLfoOnInstanceGate_RestartsWhenInstanceGateReopens)
{
	// ARRANGE
	TestProgramStorage storage;
	auto& program = makeProgram(storage);
	program.filter.lfos.cutoff = makeLfo(LfoShape::saw, 1.0f, TableRestart::instance_gate_on);
	Driver driver(program);

	// ACT
	const auto first_note = driver.cutoffs(2);
	driver.setGate(false);
	const auto closed = driver.cutoffs(1);
	driver.setVoiceGate(false);
	driver.setVoiceGate(true);
	const auto voice_note = driver.cutoffs(1);
	driver.setGate(true);
	const auto second_note = driver.cutoffs(4);

	// ASSERT: a voice's gate does not restart it, and the voice gate edge
	// above falls while the instance gate is closed.
	const std::vector<float> saw = sawCutoffs();
	expectNear(first_note, {saw.at(0), saw.at(1)}, hz_tolerance);
	expectNear(closed, {saw.at(2)}, hz_tolerance);
	expectNear(voice_note, {saw.at(3)}, hz_tolerance);
	expectNear(second_note, saw, hz_tolerance);
}

TEST(SynthLfoRestartTests, EvaluateTick_CutoffLfoOnAnyVoiceGate_RestartsOnEachVoicesNote)
{
	// ARRANGE: two voices, whose notes start at different times.
	TestProgramStorage storage;
	auto& program = makeProgram(storage, 2);
	program.filter.lfos.cutoff = makeLfo(LfoShape::saw, 1.0f, TableRestart::any_voice_gate_on);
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
	const std::vector<float> saw = sawCutoffs();
	expectNear(start, {saw.at(0), saw.at(1)}, hz_tolerance);
	expectNear(closed, {saw.at(2)}, hz_tolerance);
	expectNear(voice_one, {saw.at(0), saw.at(1)}, hz_tolerance);
	expectNear(voice_zero, {saw.at(0)}, hz_tolerance);
}

TEST(SynthLfoRestartTests, EvaluateTick_CutoffLfoWithoutRestart_KeepsRunning)
{
	// ARRANGE
	TestProgramStorage storage;
	auto& program = makeProgram(storage);
	program.filter.lfos.cutoff = makeLfo(LfoShape::saw, 1.0f, TableRestart::never);
	Driver driver(program);

	// ACT
	const auto first_note = driver.cutoffs(2);
	driver.setGate(false);
	std::ignore = driver.cutoffs(1);
	driver.setGate(true);
	const auto second_note = driver.cutoffs(2);

	// ASSERT
	const std::vector<float> saw = sawCutoffs();
	expectNear(first_note, {saw.at(0), saw.at(1)}, hz_tolerance);
	expectNear(second_note, {saw.at(3), saw.at(0)}, hz_tolerance);
}

// The table start offset

// The LFOs start as far in as the tables, the filter's as well as a voice's,
// and a restarting one only for its first note.
TEST(SynthLfoRestartTests, EvaluateTick_TableStartOffset_StartsEveryLfoThatFarIn)
{
	// ARRANGE: start the tables two ticks in.
	TestProgramStorage storage;
	auto& program = makeProgram(storage);
	editVoice(storage).lfos.pitch_offset = makeLfo(LfoShape::saw, 1.0f, TableRestart::voice_gate_on);
	program.filter.lfos.cutoff = makeLfo(LfoShape::saw, 1.0f, TableRestart::never);
	glirps::ControlParams params;
	params.flags = glirps::ControlFlag::table_start_subticks;
	params.table_start_subticks = 2 * base_tick;
	Driver driver(program, 0, params);

	// ACT
	const auto first_cutoffs = driver.cutoffs(2);
	driver.setGate(false);
	std::ignore = driver.cents(1);
	driver.setGate(true);
	const auto second_note = driver.cents(2);

	// ASSERT
	const std::vector<float> saw = sawCutoffs();
	expectNear(first_cutoffs, {saw.at(2), saw.at(3)}, hz_tolerance);
	expectNear(second_note, {-100.0f, -50.0f}, cents_tolerance);
}

TEST(SynthLfoRestartTests, EvaluateTick_TableStartOffset_StartsFirstNoteOfVoiceLfoThatFarIn)
{
	// ARRANGE
	TestProgramStorage storage;
	const auto& program = makeProgram(storage);
	editVoice(storage).lfos.pitch_offset = makeLfo(LfoShape::saw, 1.0f, TableRestart::voice_gate_on);
	glirps::ControlParams params;
	params.flags = glirps::ControlFlag::table_start_subticks;
	params.table_start_subticks = 2 * base_tick;
	Driver driver(program, 0, params);

	// ACT
	const auto first_note = driver.cents(2);

	// ASSERT
	expectNear(first_note, {0.0f, 50.0f}, cents_tolerance);
}

// Validation

// A voice LFO restarts only on its voice's gate, and the filter's only on
// the instance gate or any voice's gate, as the tables of those targets do.
TEST(SynthLfoRestartTests, Start_RestartWithoutAGateOfItsTarget_RejectedAsInvalidProgram)
{
	const auto error = [](const std::function<void(TestProgramStorage&)>& edit)
	{
		TestProgramStorage storage;
		const auto& program = makeProgram(storage);
		edit(storage);
		return startError(program);
	};
	const auto voice_lfo = [](TableRestart restart)
	{
		return [restart](TestProgramStorage& storage)
		{ editVoice(storage).lfos.gain = makeLfo(LfoShape::sine, 0.5f, restart); };
	};
	const auto cutoff_lfo = [](TableRestart restart)
	{
		return [restart](TestProgramStorage& storage)
		{ storage.program.filter.lfos.cutoff = makeLfo(LfoShape::sine, 1.0f, restart); };
	};
	const auto invalid = glirps::StartError::invalid_program;

	EXPECT_EQ(error(voice_lfo(TableRestart::voice_gate_on)), std::nullopt);
	EXPECT_EQ(error(voice_lfo(TableRestart::instance_gate_on)), invalid);
	EXPECT_EQ(error(voice_lfo(TableRestart::any_voice_gate_on)), invalid);
	EXPECT_EQ(error(voice_lfo(static_cast<TableRestart>(4))), invalid);
	EXPECT_EQ(error(cutoff_lfo(TableRestart::instance_gate_on)), std::nullopt);
	EXPECT_EQ(error(cutoff_lfo(TableRestart::any_voice_gate_on)), std::nullopt);
	EXPECT_EQ(error(cutoff_lfo(TableRestart::voice_gate_on)), invalid);
	EXPECT_EQ(error(cutoff_lfo(static_cast<TableRestart>(4))), invalid);
}

// A disabled LFO is ignored, its restart included.
TEST(SynthLfoRestartTests, Start_DisabledLfoWithAnyRestart_Accepted)
{
	// ARRANGE
	TestProgramStorage storage;
	auto& program = makeProgram(storage);
	editVoice(storage).lfos.gain.restart = TableRestart::instance_gate_on;
	program.filter.lfos.cutoff.restart = TableRestart::voice_gate_on;

	// ACT / ASSERT
	EXPECT_EQ(startError(program), std::nullopt);
}
