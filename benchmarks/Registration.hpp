#pragma once

// Registers the benchmarks with Google Benchmark, which runs them from `main`.
namespace glirps::benchmarks
{
	// The engine loop: control and render, one sub-block per iteration.
	void registerEngineBenchmarks();

	// The control side entry points, one call per iteration.
	void registerControlBenchmarks();

	// The DSP parts of the render path, through the private headers.
	void registerComponentBenchmarks();
}
