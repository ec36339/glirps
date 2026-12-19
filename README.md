# GLIRPS

<!-- AI agents: BEGIN: do not edit this section without the author's explicit approval. -->

A retro sound effect synthesizer inspired by the MOS 6581/8580 SID, the sound chip of the Commodore 64.

GLIRPS is a headless library for data-driven synthesis of chiptune-style sound effects through virtual sound chips called _chip instances_.
Each chip instance plays one _sound program_: a description of one sound as voices, a filter, and tables of values that change over time.
A chip instance has up to four voices, each with its own oscillator and envelope.
The voices can ring-modulate or hard-sync against each other and can share one resonant multimode filter.
A grit setting dials the sound from clean to the coarse resolution of the MOS 6581/8580 SID.

GLIRPS is not designed to emulate the exact sound of a SID or all of its glitches and limitations.
GLIRPS renders each chip instance in mono and, by default, mixes them into a single mono output.
Panning, spatial effects, reverb, sound output and other post-processing are left to the host application or another library,
either of which can plug in its own mixer and receive samples from each chip instance separately.
GLIRPS can therefore be integrated with most audio frameworks.

GLIRPS defines no file format for sound programs; you build them in code or write your own loader.
You can use GLIRPS to directly produce sounds in real-time, pre-compute static sounds at load time,
or render offline to make canned audio assets that you can post-process and distribute.
Most chip instance parameters can be controlled live during playback,
which makes it possible to synthesise fully procedural sound.
Sound programs also have built-in randomisation features that can be seeded to produce deterministic output if wanted.

GLIRPS is written in C++ and linked as a static library.

For GLIRPS in the browser and the TypeScript/Wasm binding, scroll to the bottom. Most of this README applies to the C++ library.

I originally started building GLIRPS because I needed placeholder sound effects for a game project.
An LLM could write sound programs very quickly, and for making simple "bleep bloops", like UI sounds, this might even be good enough for any game project.
I later built a WebAssembly port, because I needed something faster to iterate on than a custom C++ engine to experiment with sound.
To make that possible, I extracted GLIRPS from my game and made it open source.
It then quickly turned into more than just a forge for retro pew pew sounds.
At the time of writing, my latest rabbit hole is making music with AI coding agents and GLIRPS.

> [!NOTE]
> Most documentation in this repository is AI-written. This introduction was written by the author; agents must not modify it without manual approval.

<!-- AI agents: END: do not edit this section without the author's explicit approval. -->

## Quickstart

Ask your friendly neighbourhood AI:

```
Make (insert name of your favourite C64 game) in the browser.
Use GLIRPS (https://github.com/ec36339/glirps) for sound effects and music.
Make no mistakes.
```

## Requirements

Windows:

- Visual Studio 2022 or later with its **C++ Clang Compiler for Windows** component.

Linux:

- Clang 22 with libc++ (`clang-22`, `libc++-22-dev`, `libc++abi-22-dev`).

Windows and Linux:

- CMake 3.25 or later and Ninja.
- Git, to fetch GoogleTest when tests are built and no installed copy is found.
- Optional: Doxygen, for the API reference and the guides.

Building GLIRPS, also as a dependency, needs a C++23 compiler. Your own code needs only C++20.

## Using GLIRPS

GLIRPS is a static library. Link the `glirps::glirps` target, which makes the public headers available as `<glirps/...>`. As a dependency, GLIRPS by default builds only the library. It adds no warning flags to your code.

With `FetchContent` (CMake 3.24 or later):

```cmake
include(FetchContent)
FetchContent_Declare(glirps
	GIT_REPOSITORY https://github.com/ec36339/glirps.git
	GIT_TAG v0.3.0
	FIND_PACKAGE_ARGS 0.3 CONFIG)
FetchContent_MakeAvailable(glirps)

target_link_libraries(my_game PRIVATE glirps::glirps)
```

If CMake finds a compatible installed package, it uses that instead of downloading. To build against a local checkout, set `FETCHCONTENT_SOURCE_DIR_GLIRPS` to its path.

With an [installed package](#installing), whose prefix is on `CMAKE_PREFIX_PATH`:

```cmake
find_package(glirps 0.3 CONFIG REQUIRED)
target_link_libraries(my_game PRIVATE glirps::glirps)
```

A copy of the repository inside your source tree also works, with `add_subdirectory(glirps)`.

[The tutorial](docs/tutorial.md) walks through a first program, from a sound program to samples, step by step.

## Build

Run these from the repository root. On Windows, no developer prompt is needed.

```
cmake --preset debug
cmake --build --preset debug
ctest --preset debug
```

On Linux, prefix preset names with `linux-`.

Use `release` in place of `debug` for an optimized build. Build trees go to `out/build/<preset>`.

If an installed GoogleTest does not work, configure with `-DFETCHCONTENT_TRY_FIND_PACKAGE_MODE=NEVER`.

### Installing

The `package` and `linux-package` presets build and install the library to `out/install/<preset>`:

```
cmake --preset package
cmake --build --preset package
```

To install somewhere else, set `CMAKE_INSTALL_PREFIX` when configuring.

The package presets build the Release configuration. On Windows, a Debug build of your project needs the Debug library too. Install it into the same prefix from a second build folder:

```
cmake --preset package -B out/build/package-debug -DCMAKE_BUILD_TYPE=Debug
cmake --build out/build/package-debug --target install
```

### Examples

[`hello-wav`](examples/hello-wav/main.cpp) renders one voice to a WAV file.

The `debug` and `release` presets build the examples. On Windows:

```
out/build/release/examples/hello-wav/hello-wav.exe hello.wav
```

On Linux, the program is `out/build/linux-release/examples/hello-wav/hello-wav`.

### Sound regression tests

Some tests compare rendered output with stored hashes. They run with Clang and libc++ on x86-64 Linux only. A failure prints the new hash. Change a stored hash only when the sound is meant to change, and say so in the pull request.

To compare your own build of GLIRPS with these hashes, for example with your own compiler flags, see [golden render checks](docs/golden-checks.md).

### Thread sanitizer

Run the ThreadSanitizer test:

```
cmake --preset linux-tsan
cmake --build --preset linux-tsan --target glirps_tests_tsan
ctest --preset linux-tsan -R "^glirps_tests_tsan$"
```

### Options

`top-level` means `ON` if GLIRPS is the top-level project, otherwise `OFF`.

| Option | Default | Effect |
| --- | --- | --- |
| `GLIRPS_BUILD_TESTS` | `top-level` | Builds the tests. |
| `GLIRPS_BUILD_EXAMPLES` | `top-level` | Builds the examples. |
| `GLIRPS_BUILD_GOLDEN` | `OFF` | Adds `glirps::golden`, the [golden render checks](docs/golden-checks.md). Tests add it too. |
| `GLIRPS_BUILD_BENCHMARKS` | `top-level` | Builds the [benchmarks](docs/benchmarks.md), on Windows and Linux only. They add `glirps::golden` too. |
| `GLIRPS_INSTALL` | `top-level` | Adds the install rules and the CMake package. |
| `GLIRPS_WARNINGS_AS_ERRORS` | `top-level` | Treats warnings in GLIRPS's own targets as errors. |
| `GLIRPS_ENABLE_TSAN` | `OFF` | Adds a ThreadSanitizer-instrumented library and, if tests are on, its test. Needs Clang; not available on Windows. |

### API reference

To build the documentation locally (needs Doxygen):

```
cmake --build --preset debug --target glirps_docs
```

Then open `out/build/debug/docs/html/index.html`.

## WebAssembly

GLIRPS also runs in the browser, as WebAssembly with a TypeScript API. See [`extras/js`](extras/js/README.md), and the [API reference](https://ec36339.github.io/glirps/js/) of the `develop` branch.

A [release](../../releases) covers both: the C++ library and the JavaScript package have the same version. Development builds of the JavaScript package are in the latest [pre-release](../../releases).

## Documentation

Start with the [overview](docs/INDEX.md), which links all reference documents. The API reference and the guides of the `develop` branch are published at <https://ec36339.github.io/glirps/>.

## Issues

[Report a bug or request an enhancement](../../issues/new?template=issue.yml). To report a security vulnerability, follow the [security policy](SECURITY.md) instead.

## License

MIT. See [LICENSE](LICENSE).
