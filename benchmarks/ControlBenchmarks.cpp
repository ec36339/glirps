#include "Registration.hpp"

#include "Scenarios.hpp"

#include <benchmark/benchmark.h>

#include <cstdint>
#include <format>
#include <span>
#include <string_view>
#include <tuple>
#include <vector>

// The control side entry points, one call per iteration, on a synth in the
// default setup. In glirps-js they run on the audio thread, before each
// sub-block, so their cost adds to the render's.
namespace glirps::benchmarks
{
	namespace
	{
		// Evaluates one base tick of one instance. The instance is not
		// rendered, which the evaluation does not need.
		void runEvaluateTick(benchmark::State& state, std::string_view program_name)
		{
			const auto program = makeProgram(program_name);
			const SynthOwner owner = makeSynth({});
			SynthHandle synth = owner.get();
			const ChipInstanceHandle instance = startInstance(synth, program->program, 1);
			std::vector<ParameterBlock> blocks(max_tick_multiplier);
			for (auto _ : state)
			{
				std::uint32_t written = synthEvaluateTick(synth, instance, shims::toSpan(blocks));
				benchmark::DoNotOptimize(written);
				benchmark::DoNotOptimize(blocks.data());
				benchmark::ClobberMemory();
			}
		}

		// Applies the same block again and again.
		void runApplyBlock(benchmark::State& state, std::string_view program_name)
		{
			const auto program = makeProgram(program_name);
			const SynthOwner owner = makeSynth({});
			SynthHandle synth = owner.get();
			const ChipInstanceHandle instance = startInstance(synth, program->program, 1);
			std::vector<ParameterBlock> blocks(max_tick_multiplier);
			// Past the onset, so the block is an ordinary one.
			for (int i = 0; i < 4; ++i)
				std::ignore = synthEvaluateTick(synth, instance, shims::toSpan(blocks));
			const ParameterBlock block = blocks.front();
			for (auto _ : state)
			{
				synthApplyBlock(synth, block);
				benchmark::ClobberMemory();
			}
		}

		// Starts an instance and releases it. A released slot is free again
		// only after a render acknowledges it, so when the pool is used up,
		// the timing pauses for a render.
		void runStartRelease(benchmark::State& state, std::string_view program_name)
		{
			constexpr std::uint32_t slots = 256;
			const auto program = makeProgram(program_name);
			const SynthOwner owner = makeSynth({.instances = slots});
			SynthHandle synth = owner.get();
			std::vector<float> output(std::size_t{sub_block_frame_count} * synthGetChannelCount(synth));
			std::uint64_t seed = 1;
			for (auto _ : state)
			{
				StartResult started = synthStart(synth, program->program, seed++);
				if (!started)
				{
					state.PauseTiming();
					synthRender(synth, shims::toSpan(output));
					state.ResumeTiming();
					started = synthStart(synth, program->program, seed++);
					if (!started)
					{
						state.SkipWithError("synthStart failed after a render");
						break;
					}
				}
				synthRelease(synth, started.instance);
			}
		}

		// Changes the pitch and the cutoff of a playing instance.
		void runUpdateControlParams(benchmark::State& state)
		{
			const auto program = makeProgram("four_voices");
			const SynthOwner owner = makeSynth({});
			SynthHandle synth = owner.get();
			const ChipInstanceHandle instance = startInstance(synth, program->program, 1);
			float cents = 0.0f;
			for (auto _ : state)
			{
				cents = cents >= 100.0f ? 0.0f : cents + 1.0f;
				synthUpdateControlParams(synth,
					instance,
					ControlParams{.flags = ControlFlag::pitch_cents | ControlFlag::cutoff_hz,
						.pitch_cents = cents,
						.cutoff_hz = 1000.0f + cents});
				benchmark::ClobberMemory();
			}
		}
	}

	void registerControlBenchmarks()
	{
		for (const std::string_view program : program_names)
		{
			benchmark::RegisterBenchmark(std::format("EvaluateTick/{}", program),
				[program](benchmark::State& state) { runEvaluateTick(state, program); });
			benchmark::RegisterBenchmark(std::format("ApplyBlock/{}", program),
				[program](benchmark::State& state) { runApplyBlock(state, program); });
		}
		for (const std::string_view program : {std::string_view("pulse"), std::string_view("four_voices")})
			benchmark::RegisterBenchmark(std::format("StartRelease/{}", program),
				[program](benchmark::State& state) { runStartRelease(state, program); });
		benchmark::RegisterBenchmark("UpdateControlParams/four_voices", runUpdateControlParams);
	}
}
