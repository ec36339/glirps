#include "Registration.hpp"

#include "Scenarios.hpp"

#include <benchmark/benchmark.h>

#include <chrono>
#include <cstdint>
#include <format>
#include <set>
#include <span>
#include <string>
#include <vector>

namespace glirps::benchmarks
{
	namespace
	{
		using Clock = std::chrono::steady_clock;

		struct EngineScenario
		{
			std::string_view program;
			// Instances playing. The synth has room for at least one more.
			std::uint32_t playing = 1;
			SynthSetup setup;
		};

		// One iteration is one sub-block, as glirps-js renders it: first the
		// control side evaluates every base tick that starts in the coming
		// sub-block and applies its blocks, then the render side renders it.
		// The benchmark time is both; the counters split it.
		void runEngine(benchmark::State& state, const EngineScenario& scenario)
		{
			const auto program = makeProgram(scenario.program);
			const SynthOwner owner = makeSynth(scenario.setup);
			SynthHandle synth = owner.get();
			std::vector<ChipInstanceHandle> instances;
			instances.reserve(scenario.playing);
			for (std::uint32_t i = 0; i < scenario.playing; ++i)
				instances.push_back(startInstance(synth, program->program, i + 1));

			std::vector<ParameterBlock> blocks(max_tick_multiplier);
			std::vector<float> output(std::size_t{sub_block_frame_count} * synthGetChannelCount(synth));
			const std::uint64_t sample_rate_hz = scenario.setup.sample_rate_hz;
			std::uint64_t frame = 0;
			std::uint64_t tick = 0;
			Clock::duration control{};
			Clock::duration render{};

			for (auto _ : state)
			{
				const Clock::time_point control_start = Clock::now();
				const std::uint64_t end = frame + sub_block_frame_count;
				while (tick * sample_rate_hz / control_grid_base_rate_hz < end)
				{
					for (const ChipInstanceHandle instance : instances)
					{
						const std::uint32_t written = synthEvaluateTick(synth, instance, shims::toSpan(blocks));
						for (const ParameterBlock& block : std::span(blocks).first(written))
							synthApplyBlock(synth, block);
					}
					++tick;
				}
				const Clock::time_point render_start = Clock::now();
				synthRender(synth, shims::toSpan(output));
				const Clock::time_point render_end = Clock::now();
				benchmark::DoNotOptimize(output.data());
				benchmark::ClobberMemory();
				frame = end;
				control += render_start - control_start;
				render += render_end - render_start;
			}

			const auto iterations = static_cast<double>(state.iterations());
			const double control_ns = std::chrono::duration<double, std::nano>(control).count();
			const double render_ns = std::chrono::duration<double, std::nano>(render).count();
			const double sub_block_ns = 1e9 * sub_block_frame_count / static_cast<double>(sample_rate_hz);
			state.counters["control_ns"] = benchmark::Counter(control_ns, benchmark::Counter::kAvgIterations);
			state.counters["render_ns"] = benchmark::Counter(render_ns, benchmark::Counter::kAvgIterations);
			// The share of real time that one core spends on the synth.
			state.counters["load_pct"] = 100.0 * (control_ns + render_ns) / (iterations * sub_block_ns);
			state.SetItemsProcessed(state.iterations() * sub_block_frame_count);
		}

		[[nodiscard]] std::string nameOf(const EngineScenario& scenario)
		{
			const SynthSetup& setup = scenario.setup;
			return std::format("Engine/{}/playing:{}/slots:{}/rate:{}/os:{}/stage:{}",
				scenario.program,
				scenario.playing,
				setup.instances,
				setup.sample_rate_hz,
				setup.oversampling_factor,
				outputStageName(setup.output_stage));
		}

		[[nodiscard]] std::vector<EngineScenario> engineScenarios()
		{
			std::vector<EngineScenario> scenarios;
			scenarios.reserve(program_names.size() + 10);
			// Every program on its own, in the default setup.
			for (const std::string_view program : program_names)
				scenarios.push_back({.program = program});
			// How the cost grows with the number of instances.
			for (const std::uint32_t playing : {4U, 16U, 64U})
				scenarios.push_back({.program = "four_voices", .playing = playing, .setup = {.instances = playing}});
			// Free slots only: the fixed cost of a render.
			for (const std::uint32_t slots : {1U, 64U})
				scenarios.push_back({.program = "four_voices", .playing = 0, .setup = {.instances = slots}});
			for (const std::uint32_t factor : {1U, 4U, 32U, 64U})
				scenarios.push_back({.program = "four_voices", .setup = {.oversampling_factor = factor}});
			for (const std::uint32_t rate : {44100U, 96000U})
				scenarios.push_back({.program = "four_voices", .setup = {.sample_rate_hz = rate}});
			scenarios.push_back({.program = "four_voices", .setup = {.output_stage = OutputStageMode::none}});
			return scenarios;
		}
	}

	void registerEngineBenchmarks()
	{
		std::set<std::string> names;
		for (const EngineScenario& scenario : engineScenarios())
		{
			const std::string name = nameOf(scenario);
			if (!names.insert(name).second)
				continue;
			benchmark::RegisterBenchmark(name, [scenario](benchmark::State& state) { runEngine(state, scenario); });
		}
	}
}
