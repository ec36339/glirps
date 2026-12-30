#include "Registration.hpp"

#include "impl/Decimator.hpp"
#include "impl/Envelope.hpp"
#include "impl/Oscillator.hpp"
#include "impl/StateVariableFilter.hpp"

#include "glirps/FilterMode.hpp"
#include "glirps/constants.hpp"

#include <benchmark/benchmark.h>

#include <cstdint>
#include <format>

// The DSP parts of the render path on their own, without a profiler: they show
// where the time of a render goes. They use the private headers, so they
// measure the library's own code, and they may need to follow its changes.
namespace glirps::benchmarks
{
	namespace
	{
		constexpr std::uint32_t sample_rate_hz = 48000;
		constexpr std::uint32_t oversampling_factor = 16;
		constexpr std::uint32_t generation_rate_hz = sample_rate_hz * oversampling_factor;

		// One output frame per iteration: `factor` inputs, one decimated
		// output.
		void runDecimator(benchmark::State& state, std::uint32_t factor)
		{
			impl::Decimator decimator(sample_rate_hz, factor);
			float input = 0.0f;
			float output = 0.0f;
			for (auto _ : state)
			{
				for (std::uint32_t i = 0; i < factor; ++i)
				{
					input = input > 1.0f ? -1.0f : input + 0.01f;
					if (const auto decimated = decimator.process(input))
						output = *decimated;
				}
				benchmark::DoNotOptimize(output);
			}
		}

		// One oversampled step of a pulse voice: the oscillator, its waveform,
		// and the envelope.
		void runVoiceStep(benchmark::State& state)
		{
			impl::Oscillator oscillator(sample_rate_hz, oversampling_factor);
			oscillator.setFrequency(440.0f);
			impl::Envelope envelope(generation_rate_hz);
			envelope.setRatesInSeconds(0.01f, 0.05f, 0.08f, 0.6f);
			envelope.setGate(true);
			for (auto _ : state)
			{
				std::uint32_t edges = oscillator.advance();
				float sample = oscillator.pulse() * envelope.advance();
				benchmark::DoNotOptimize(edges);
				benchmark::DoNotOptimize(sample);
			}
		}

		// One oversampled step of the envelope alone.
		void runEnvelopeAdvance(benchmark::State& state)
		{
			impl::Envelope envelope(generation_rate_hz);
			envelope.setRatesInSeconds(0.01f, 0.05f, 0.08f, 0.6f);
			envelope.setGate(true);
			for (auto _ : state)
			{
				float level = envelope.advance();
				benchmark::DoNotOptimize(level);
			}
		}

		// The rate update that each applied block with an envelope makes (S2).
		void runEnvelopeSetRates(benchmark::State& state)
		{
			impl::Envelope envelope(generation_rate_hz);
			envelope.setGate(true);
			float attack = 0.01f;
			for (auto _ : state)
			{
				attack = attack > 0.02f ? 0.01f : attack + 0.00001f;
				envelope.setRatesInSeconds(attack, 0.05f, 0.08f, 0.6f);
				benchmark::ClobberMemory();
			}
		}

		// One oversampled step of the filter, its parameters unchanged, with or
		// without saturation.
		void runFilterProcess(benchmark::State& state, float saturation)
		{
			impl::StateVariableFilter filter(generation_rate_hz);
			filter.setParameters(1200.0f, 4.0f, FilterModeSet{.lowpass = true}, saturation);
			float input = 0.0f;
			for (auto _ : state)
			{
				input = input > 1.0f ? -1.0f : input + 0.01f;
				float output = filter.process(input);
				benchmark::DoNotOptimize(output);
			}
		}

		// A change of the filter's cutoff, as each output frame of a ramp
		// makes (S3).
		void runFilterSetParameters(benchmark::State& state)
		{
			impl::StateVariableFilter filter(generation_rate_hz);
			float cutoff = 1000.0f;
			for (auto _ : state)
			{
				cutoff = cutoff > 2000.0f ? 1000.0f : cutoff + 1.0f;
				filter.setParameters(cutoff, 4.0f, FilterModeSet{.lowpass = true}, 0.0f);
				benchmark::ClobberMemory();
			}
		}
	}

	void registerComponentBenchmarks()
	{
		for (const std::uint32_t factor : {1U, 4U, 16U, 64U})
			benchmark::RegisterBenchmark(std::format("Component/Decimator/output_frame/os:{}", factor),
				[factor](benchmark::State& state) { runDecimator(state, factor); });
		benchmark::RegisterBenchmark("Component/VoiceStep/pulse", runVoiceStep);
		benchmark::RegisterBenchmark("Component/Envelope/advance", runEnvelopeAdvance);
		benchmark::RegisterBenchmark("Component/Envelope/setRatesInSeconds", runEnvelopeSetRates);
		benchmark::RegisterBenchmark("Component/Filter/process",
			[](benchmark::State& state) { runFilterProcess(state, 0.0f); });
		benchmark::RegisterBenchmark("Component/Filter/process/saturated",
			[](benchmark::State& state) { runFilterProcess(state, 0.5f); });
		benchmark::RegisterBenchmark("Component/Filter/setParameters", runFilterSetParameters);
	}
}
