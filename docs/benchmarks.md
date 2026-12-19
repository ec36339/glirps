# Benchmarks

The benchmarks measure the cost of rendering and of the control side, so that a change can be compared with the code before it. They are for development of GLIRPS, not for consumers. `GLIRPS_BUILD_BENCHMARKS` is on by default when GLIRPS is the top-level project and off otherwise; setting it off turns them off anywhere. They are not built with Emscripten. Pinning to a core uses `SetProcessAffinityMask` or `sched_setaffinity`, whichever the system has; where it has neither, the benchmarks still build and run, and only `--pin_core` fails.

## What they measure

The executable `glirps_benchmarks` uses [Google Benchmark](https://github.com/google/benchmark). Its benchmarks come in three groups.

**Engine.** One iteration is one sub-block of 64 frames, as glirps-js runs it: the control side first evaluates every base tick that starts in the coming sub-block and applies its blocks, then the synth renders the sub-block. The benchmark time is both. The counters split it:

- `render_ns`: the time in `synthRender`, per sub-block.
- `control_ns`: the time in `synthEvaluateTick` and `synthApplyBlock`, per sub-block. It includes one clock read, about 20 ns on Windows, which is also its value when nothing plays.
- `load_pct`: the share of real time that one core spends on both, at the scenario's sample rate. 100 means one core cannot keep up.

The name gives the scenario: `Engine/<program>/playing:<instances>/slots:<pool size>/rate:<Hz>/os:<oversampling factor>/stage:<output stage>`. Every program runs once in the default setup (48000 Hz, oversampling 16, the C64 output stage). `four_voices` also runs with more instances, with no instance at all, and at other oversampling factors, sample rates and output stages.

**Control.** One call of a control side entry point per iteration: `EvaluateTick`, `ApplyBlock`, `StartRelease` and `UpdateControlParams`. In glirps-js these run on the audio thread, so their cost adds to the render's.

**Component.** The DSP parts of the render path on their own, through the private headers: the decimator per output frame, one oversampled step of a voice, the envelope and the filter. They show where the render time goes without a profiler. They follow the internal interfaces, so a change of those may need to change them too.

The programs are the golden cases of [the golden checks](golden-checks.md), made sustained, so that no instance finishes while it is measured, and `four_voices`: four voices of different waveforms through a lowpass filter, with tables and LFOs.

## Building

Benchmarks are meaningful only in a Release build:

```sh
cmake --preset release
cmake --build out/build/release --target glirps_benchmarks
```

On Linux, use the `linux-release` preset and `out/build/linux-release`.

## Running

Timing varies with the CPU's clock, other load and the core that runs it. To get results that can be compared:

- Run on AC power, with no other heavy work on the machine, and with the same power plan each time. Wait a minute after a build: a warm CPU ran every benchmark 3 to 5% slower.
- Pin the benchmark to one core and raise its priority. Use the same core each time, and a fast one: on many CPUs a few cores boost higher than the others. On a Ryzen 7 7445HS, logical cores 0, 1, 8 and 9 ran the decimator 27% faster than the other eight. To find the fast cores, run one short benchmark on each, as below, and compare.
- Run each benchmark several times and compare the medians. The coefficient of variation (`_cv`) shows how stable a result is: above a few percent, it is noise rather than a difference.
- Compare only results from the same machine, compiler and flags. A number from one machine says little about another.

The command line, with five repetitions of at least half a second each, and JSON output. `--pin_core=<n>` is a flag of `glirps_benchmarks`, not of Google Benchmark: it pins the process to logical core `n` and, on Windows, raises its priority. On Linux a higher priority needs root, so it stays. On Windows:

```sh
out/build/release/benchmarks/glirps_benchmarks --pin_core=8 \
	--benchmark_repetitions=5 --benchmark_min_time=0.5s --benchmark_report_aggregates_only=true \
	--benchmark_out_format=json --benchmark_out=out/bench/before.json
```

On Linux, the same from `out/build/linux-release`.

`--benchmark_filter=<regex>` selects benchmarks, such as `Engine|Component`. To find the fast cores, run `--benchmark_filter=Decimator/output_frame/os:16 --benchmark_repetitions=3` with each core in turn.

[`benchmarks/run.sh`](https://github.com/ec36339/glirps/blob/develop/benchmarks/run.sh) is an optional shortcut for the same run, in bash on Linux and in Git Bash on Windows. It also removes `host_name` and `executable` from the JSON, as below, and adds the commit, the CPU and the power plan or CPU governor: `benchmarks/run.sh -c 8 out/bench/before.json`. Run it without arguments for its options.

To compare two runs, use `compare.py` from the Google Benchmark sources, which needs Python with `numpy` and `scipy`:

```sh
python out/build/release/_deps/benchmark-src/tools/compare.py benchmarks out/bench/before.json out/bench/after.json
```

## Comparing a change

The repository keeps no results: a number from one machine, or from one day, is no reference for another. To measure a change, run the benchmarks before and after it, on the same machine, in the same session, and compare the two runs.

In the pull request, give a summary: the machine, the compiler, the benchmarks that changed, and by how much. Do not attach the JSON unless someone needs it. If you do, remove `host_name` and `executable` from its `context` first, as `run.sh` does: they name the machine and its folders.

## Before you change the render path

A faster render must render the same output. Run the tests in a Debug build, so that assertions are active, and check that the golden hashes are unchanged. The stored hashes come from Clang with libc++ on x86-64 Linux, so other builds cannot compare them; see [the golden checks](golden-checks.md).
