# Changelog

All notable changes to GLIRPS, newest first. The section of a version is the text of its release on GitHub, which the release workflow copies from here.

While a version is in development, its changes collect under [Unreleased]. The pull request that sets the version gives the section its number and date, and puts it in final form.

## [Unreleased]

### New features

- **Reproducible JavaScript package** ([#157](https://github.com/ec36339/glirps/issues/157)): builds of the same commit, with the same tools, now give the same zip file byte for byte, so a release can be checked by building it again, as [`extras/js`](extras/js/README.md#reproducing-a-release) describes. The files in it have the time of the commit, and CI builds the package twice and compares the two.
- **Provenance of the JavaScript package** ([#155](https://github.com/ec36339/glirps/issues/155)): the zip files of releases and development builds have a signed attestation of the workflow, commit and run that built them, which `gh attestation verify` checks. [`extras/js`](extras/js/README.md#checking-a-package) describes how.

### Behavior changes

- **Filter saturation** ([#160](https://github.com/ec36339/glirps/issues/160)): the filter saturates with an approximation of the hyperbolic tangent instead of the math library's, which makes a one-voice sound with saturation render in about 23% less time, or about 31% less in glirps-js. The function differs by at most 1e-4, so the change is expected to be inaudible. Sounds without saturation do not change.

## [0.3.1] - 2026-12-20

### Highlights

This is a bugfix release of 0.3.0 "Bitcrush". The decimator, which takes most of the render time, was slow from the start: it is now about 27 times as fast at the default oversampling of 16, and a chip instance renders about 5 to 9 times as fast. The tests, which failed to compile and could crash on Windows, now build and pass there, and CI runs them on Windows. The release also adds benchmarks, and profiling the renderer led to the speedup.

The changes to the output are expected to be inaudible: they are at most about −120 dBFS, but the golden hashes change.

### Getting GLIRPS

For the browser, `glirps-js-0.3.1.zip`, attached to this release, holds what a web page needs; see its `README.md` or [`extras/js`](https://github.com/ec36339/glirps/blob/v0.3.1/extras/js/README.md). The TypeScript API may still change, and no compatibility is promised.

The C++ library is used from source, as before: with `FetchContent` and `GIT_TAG v0.3.1`, or as an installed package. `find_package(glirps 0.3 …)` finds this release. There are no API or ABI changes from 0.3.0.

To learn it, see the [tutorial](https://github.com/ec36339/glirps/blob/v0.3.1/docs/tutorial.md), and the [online API reference and guides](https://ec36339.github.io/glirps/), which follow the `develop` branch.

### New features

- **Benchmarks** ([#21](https://github.com/ec36339/glirps/issues/21), [#147](https://github.com/ec36339/glirps/issues/147)): the executable `glirps_benchmarks` (Google Benchmark) measures the engine as glirps-js runs it, the control side, and the decimator, a voice, the envelope and the filter on their own. `extras/js/test/benchmark.ts` times the real worklet of glirps-js in Node. `GLIRPS_BUILD_BENCHMARKS` is on by default when GLIRPS is the top-level project, on Windows and Linux. [`docs/benchmarks.md`](https://github.com/ec36339/glirps/blob/v0.3.1/docs/benchmarks.md) describes how to measure and profile.
- **Instruction counts in CI** ([#21](https://github.com/ec36339/glirps/issues/21)): a job counts the instructions of a set of benchmarks with Cachegrind, for the pull request and for its target branch, and fails the pull request if a count grows by more than 2%, unless it has the label `performance-accepted`.

### Behavior changes

- **Output of the decimator** ([#143](https://github.com/ec36339/glirps/issues/143)): the decimator sums its filter in a different order, which makes it much faster (see below). The output changes by at most about 1e-6, or −120 dBFS, which is far below the resolution of 16-bit audio. A few samples in a thousand round to a different 16-bit value, so the golden hashes change.

### Fixes

- **Tests on Windows** ([#138](https://github.com/ec36339/glirps/issues/138)): the tests failed to compile with clang-cl, as the UCRT deprecates `getenv`, which they used to read `GLIRPS_TEST_OUTPUT_STAGE`, and warnings are errors. The tests now take the command-line option `--output-stage=c64|none` instead of the environment variable. The library itself was not affected.
- **Failed allocations in Windows debug builds** ([#140](https://github.com/ec36339/glirps/issues/140)): with custom `AllocatorCallbacks`, `synthCreate` and `blockRendererCreate` could terminate the program when an allocation failed. They now return `allocation_failure`. Release builds were not affected.
- **Render performance** ([#143](https://github.com/ec36339/glirps/issues/143)): the decimator, which took most of the render time, is about 27 times as fast at the default oversampling of 16. It used an integer division for every tap of its filter, and it now uses the symmetry of the filter and several separate sums. A chip instance renders about 5 to 9 times as fast: at 48000 Hz with oversampling 16, one instance takes about 1.4 to 2.4% of a core instead of 12 to 13%, measured on a Ryzen 7 7445HS.

## [0.3.0] "Bitcrush" - 2026-12-18

### Highlights

This release is about sound design, optionally sounding more like a C64, and performance improvements and bug fixes in glirps-js.

- **LFOs, pitch glide and restarts**: voices and the filter have low-frequency oscillators, for vibrato, PWM, tremolo and filter sweeps. A change of a live pitch can glide. Tables and LFOs can restart on every note of a held sound, so a pluck, a drum hit or a delayed vibrato is written once.
- **Better curves**: exponential interpolation makes fades even in decibels and sweeps even in octaves. Filter key tracking keeps a patch from darkening as it goes up. In glirps-js, a step segment can give each value its own duration.
- **Closer to the C64**: the output is filtered as on the C64 board. Envelopes release, and follow changes of the sustain level, as on the reference chip. New grit settings reproduce its decay rate and its ring modulation.
- **Sends in glirps-js**: a sound can also be sent to a second bus, for a dry/wet split or an effect bus.

Existing sounds change. The new output stage and the new envelope release change the rendered output. `OutputStageMode::none` (glirps-js `outputStage: 'none'`) gives the previous output stage, and the grit settings `release_from_sustain_level` and `snap_sustain_changes` the previous release and the previous changes of a live sustain level. In C++, many structs change their layout and some members are replaced, so rebuild everything that uses GLIRPS and see the breaking changes below. In glirps-js, programs of earlier format versions still load; the new features need format version 4.

### Getting GLIRPS

For the browser, `glirps-js-0.3.0.zip`, attached to this release, holds what a web page needs; see its `README.md` or [`extras/js`](extras/js/README.md). The TypeScript API may still change, and no compatibility is promised.

The C++ library is used from source, as before: with `FetchContent` and `GIT_TAG v0.3.0`, or as an installed package. Ask for version 0.3: an installed package accepts only the same minor version, so `find_package(glirps 0.2 …)` does not find this release.

To learn the C++ library, see the [tutorial](docs/tutorial.md), and the [online API reference and guides](https://ec36339.github.io/glirps/), which follow the `develop` branch.

### Breaking changes

- **Output stage** ([#76](https://github.com/ec36339/glirps/issues/76)): the synth and the block renderer now filter their output as the C64 board does, which removes DC, so the rendered output and the golden hashes change. Set the new parameter `output_stage` to `OutputStageMode::none` (glirps-js `outputStage: 'none'`) for the previous output. See [docs/output-stage.md](docs/output-stage.md).
- **Envelope release at a fixed rate** ([#74](https://github.com/ec36339/glirps/issues/74)): `release_seconds` is now the time from full level to silence (0.001), and a gate off in any phase releases from the current level at that rate, as on the reference chip. Before, it was the time from the sustain level, so a voice with a sustain level of 0 was cut off at once when its gate closed during its decay, and a sustain level just above 0.001 made the release take far longer than `release_seconds`. The release of a voice with a sustain level below 1 gets shorter, by a factor of log(1000 · sustain) / log(1000), and a voice with a sustain level of 0 now fades out. Voices with a sustain level of 1 are unchanged. The rendered output and the golden hashes change. The new grit setting `GritProfile::release_from_sustain_level` (glirps-js `grit.releaseFromSustainLevel`) restores the previous release exactly; the new golden case `release_from_sustain_level` checks it.
- **Sustain changes without a jump** ([#75](https://github.com/ec36339/glirps/issues/75)): a live sustain level (`VoiceControl::envelope`) no longer makes the level jump. A lowered one is reached by decaying to it: from 1 to 0.25, the level comes within 1% of it after `decay_seconds`. A raised one is treated as the new grit setting `GritProfile::raised_sustain` (glirps-js `grit.raisedSustain`) says: `RaisedSustain::rise`, the default, rises to it at the attack rate; `hold` keeps the level until the next gate on; `sid_fall` falls to silence, as on the reference chip. The new grit setting `GritProfile::snap_sustain_changes` (glirps-js `grit.snapSustainChanges`) restores the jumps exactly.

#### C++

- **Enum sizes** ([#66](https://github.com/ec36339/glirps/issues/66)): `Waveform`, `FilterMode`, `SteppingMode` and `StartError` are one byte, as the other enums already were. This changes the layout of the structs that hold them, so rebuild everything that uses GLIRPS. Their values are unchanged.
- **`[[nodiscard]]` on `Handle`** ([#66](https://github.com/ec36339/glirps/issues/66)): ignoring the result of `get`, `require` or `getDeleter` gives a warning, which fails a build with `-Werror`. To check a handle without using it, use `assert(handle)`.
- **`VoiceControl::envelope`** ([#66](https://github.com/ec36339/glirps/issues/66)): the four envelope members of `VoiceControl` are replaced by one `EnvelopeSpec envelope`, so the defaults are set in one place. Write `control.envelope.sustain_level` for `control.sustain_level`. The flags keep their names, such as `VoiceControlFlag::sustain_level`. `EnvelopeSpec` moves to its own header, `EnvelopeSpec.hpp`, which `SoundProgram.hpp` and `ControlParams.hpp` include.
- **`Table::enabled`** ([#66](https://github.com/ec36339/glirps/issues/66)): a table says itself whether it is active. The `has_` flags of `VoiceTables` and `FilterTables` are gone: write `tables.gain.enabled = true` for `tables.has_gain = true`. `VoiceTables` shrinks from 416 to 352 bytes on 64-bit systems, as it no longer pads a flag before every table. Set `enabled` after assigning a whole table, or inside its initializer, as in `tables.gain = {.segments = …, .enabled = true}`: assigning a table without it disables it again. Positional initialization of `Table` breaks, as `enabled` comes before `loops`.
- **Pitch glide in `SoundProgram`, `VoiceProgram`, `ControlParams` and `VoiceControl`** ([#80](https://github.com/ec36339/glirps/issues/80)): the new members `pitch_glide_seconds` change the layout of these structs. `SoundProgram` and `VoiceProgram` have them last; in `ControlParams` and `VoiceControl` they follow `pitch_cents`, so positional initialization of the controls breaks. Rebuild everything that uses GLIRPS. `ControlParams` grows by 20 bytes, to 244 with the controls of [#77](https://github.com/ec36339/glirps/issues/77).
- **LFOs in `VoiceProgram` and `FilterProgram`** ([#73](https://github.com/ec36339/glirps/issues/73), [#114](https://github.com/ec36339/glirps/issues/114)): the new last members `VoiceProgram::lfos` and `FilterProgram::lfos` change the layout of both structs and of `SoundProgram`, so rebuild everything that uses GLIRPS. Programs that do not set them sound as before.
- **`synthSetMixer` returns a result** ([#76](https://github.com/ec36339/glirps/issues/76)): it returns a `[[nodiscard]] SetMixerResult` and fails with `SetMixerError::incomplete_callbacks` for a partly filled `MixerCallbacks`, `invalid_channel_count` when `get_channel_count` returns 0, or `allocation_failure`. On failure the previous mixer stays installed. Before, a partly filled struct failed a debug assertion and installed the default mixer, and a channel count of 0 divided by zero in `synthRender`. Installing the default mixer cannot fail.
- **`Table::restart`** ([#71](https://github.com/ec36339/glirps/issues/71)): `Table` has a new last member, so its size and that of `VoiceTables`, `FilterTables` and `SoundProgram` change. Rebuild everything that uses GLIRPS. A table that leaves it at `TableRestart::never` behaves as before.
- **Phase control fields** ([#77](https://github.com/ec36339/glirps/issues/77)): `VoiceProgram`, `VoiceControl`, `ControlParams` and `VoiceParameters`, and so `ParameterBlock`, have new last members, which changes their sizes. Rebuild everything that uses GLIRPS. Their defaults behave as before.
- **`enable_sid_sustain_no_rise` replaced** ([#75](https://github.com/ec36339/glirps/issues/75)): `GritProfile::enable_sid_sustain_no_rise` is replaced by `raised_sustain`. Write `raised_sustain = RaisedSustain::sid_fall`, and to keep such a sound exactly as it was, also `snap_sustain_changes = true`. The layout of `GritProfile` changes, so rebuild everything that uses GLIRPS.
- **`synthConfigure` and `blockRendererReconfigure` may throw** ([#66](https://github.com/ec36339/glirps/issues/66)): they are no longer `noexcept`. When an oversampling factor above the one the synth or renderer was created with needs memory that cannot be allocated, they throw `std::bad_alloc` instead of terminating the program. The synth or renderer may then only be configured again or destroyed.

#### glirps-js

- **`grit.enableSidSustainNoRise` deprecated** ([#75](https://github.com/ec36339/glirps/issues/75)): it is replaced by `grit.raisedSustain`, but still read: `true` is `raisedSustain: 'sidFall'`. A program may not have both ([#113](https://github.com/ec36339/glirps/issues/113) considers removing it in 1.0). `defaults.grit` no longer includes it.

### New features

- **LFOs** ([#73](https://github.com/ec36339/glirps/issues/73)): a voice can have a low-frequency oscillator on its pitch (vibrato), pulse width (PWM), and gain (tremolo), and the filter one on its cutoff, in the new `VoiceProgram::lfos` and `FilterProgram::lfos` (`Voice.lfos` and `Filter.lfos` in glirps-js). Each applies on top of the parameter's table or base value, with the shapes sine, triangle, square, saw, and seeded random, a rate in hertz, a start phase, and a delay and fade-in. See [docs/sound-program.md](docs/sound-program.md#lfos).
- **LFO restart** ([#114](https://github.com/ec36339/glirps/issues/114)): `Lfo::restart` (glirps-js `restart`) restarts an LFO's delay, fade-in, and cycle on gate-on edges, as `Table::restart` does for a table: on the voice's gate for a voice LFO (`voice_gate_on`, glirps-js `'gateOn'`), and on the instance gate or any voice's gate for the cutoff LFO (`instance_gate_on` or `any_voice_gate_on`). An LFO restarts in the same block as a table of its target, and a `random` LFO draws anew on each restart. A delayed vibrato then fades in on every note, and a PWM sweep starts from the same phase. The default, `never`, keeps an LFO running from its voice's start.
- **Pitch glide** ([#80](https://github.com/ec36339/glirps/issues/80)): a change of a live pitch can glide instead of stepping at the next base tick. `SoundProgram::pitch_glide_seconds` and `VoiceProgram::pitch_glide_seconds` (`pitchGlideSeconds` in glirps-js) set how long a change of `ControlParams::pitch_cents` and of `VoiceControl::pitch_cents` takes, in equal steps, one per effective tick. The live controls `pitch_glide_seconds` (`ControlFlag` and `VoiceControlFlag`) replace them. 0, the default, keeps the step. See [docs/chip-instance.md](docs/chip-instance.md#pitch-glide).
- **Table restart on gate on** ([#71](https://github.com/ec36339/glirps/issues/71)): a voice table with `restart = TableRestart::voice_gate_on` goes back to time 0 on every gate-on edge of its voice, so a drum hit, a pluck or a delayed vibrato written once plays again on every note of a held sound. The edge is that of the gate the envelope sees: the instance gate, the voice's `gate` table and its live gate together. A restart draws random values anew and starts `pitch_slide` and `pulse_width_delta` again from their base values. See [gate-on edges](docs/sound-program.md#gate-on-edges).
- **Filter table restart on gate on** ([#81](https://github.com/ec36339/glirps/issues/81)): a filter table restarts on every gate-on edge of the instance gate with `TableRestart::instance_gate_on`, or of any voice's gate with `any_voice_gate_on`, for a filter sweep on every note of a held sound.
- **Oscillator phase control** ([#77](https://github.com/ec36339/glirps/issues/77)): `VoiceProgram::restart_phase_on_gate`, and the live `VoiceControl::restart_phase_on_gate`, restart a voice's oscillator at its start phase on every gate-on edge, so that every note starts alike. `VoiceControl::start_phase` sets the start phase, and `ControlParams::table_start_subticks` starts an instance's tables part-way in; `synthStart` reads both, `synthUpdateControlParams` ignores them. The blocks carry the restart in the new `VoiceParameters::restart_phase_on_gate` and `start_phase`, which a block the consumer builds leaves off. See [oscillator phase](docs/chip-instance.md#oscillator-phase).
- **Filter key tracking** ([#78](https://github.com/ec36339/glirps/issues/78)): `FilterProgram::key_tracking` moves the cutoff with the pitch, so a patch no longer darkens as it goes up, and a one-shot's cutoff sweep moves with its note. `amount` is octaves of cutoff per octave of pitch, `reference_pitch` the pitch, semitone and cents, at which the cutoff is the authored one, and `source` the pitch followed: the sound's base pitch with its variation and live pitch (the default), or one voice's current pitch, with its arpeggio, slide and offset tables. The tracked cutoff is computed once per effective tick, after the cutoff table and before the grit stage. A live `cutoff_hz` replaces it, as before. The default amount, 0, leaves the cutoff exactly as before. `FilterProgram` grows by the new member, so rebuild everything that uses GLIRPS.
- **Exponential interpolation** ([#70](https://github.com/ec36339/glirps/issues/70)): a table segment can use `InterpolationMode::exponential`, which moves between two values in equal ratios, `v[k] * (v[k + 1] / v[k])^f`. A cutoff sweep then falls evenly in octaves and a gain fade evenly in decibels, without sampling the curve into many values. It is allowed on the `gain`, `pulse_width`, `cutoff` and `resonance` tables. Every value of an exponential segment must be above zero, including the lower bound of a random value, or `synthStart` fails with `StartError::invalid_program`. A fade to silence ends on a small value, such as `0.001` (-60 dB). The new enumerator comes last, so the values of the others are unchanged. Code that switches over `InterpolationMode` needs a branch for it.
- **SID decay rate** ([#75](https://github.com/ec36339/glirps/issues/75)): the grit setting `GritProfile::enable_sid_decay_rate` (glirps-js `grit.enableSidDecayRate`) makes every decay run at a fixed rate, as on the reference chip: `decay_seconds` is then the time from full level to silence, and a decay stops at the sustain level, so a decay to a high sustain level ends early.
- **SID ring modulation** ([#79](https://github.com/ec36339/glirps/issues/79)): the grit setting `enable_sid_ring_mod` (`grit.enableSidRingMod`) makes ring modulation work as on the reference chip. A triangle carrier has its sign flipped while its source's oscillator is in the second half of its cycle, whatever the source's waveform. A carrier of any other waveform is not modulated. It is off by default, which keeps the multiply. A block renderer sets it with the new `blockRendererSetSidRingMod`. See [docs/chip-instance.md](docs/chip-instance.md#the-sid-ring-modulation).

#### C++

- **Parameters** ([#109](https://github.com/ec36339/glirps/issues/109)): synth and block renderer settings are set, applied, and read back by key, with `synthSetParameter`, `synthApplyParameters` and `synthGetParameter` and their block renderer twins. The first keys are the sample rate and the oversampling factor. New settings become keys, so `synthConfigure` and `blockRendererReconfigure` keep their signatures.
- **`output_stage` parameter** ([#76](https://github.com/ec36339/glirps/issues/76)): selects the output stage of a synth or a block renderer, `OutputStageMode::c64` (the default) or `none`, through the key `glirps::parameters::output_stage`. Applying a change of it alone keeps sounds playing.
- **Queries** ([#102](https://github.com/ec36339/glirps/issues/102)): `synthQuery` returns read-only information about a synth by key, with `synthQueryF64` as its untyped form. The first key, `glirps::queries::max_collision_free_tick_multiplier`, is the highest tick multiplier at which no two effective ticks fall in the same sub-block at the synth's sample rate: 13 at 44.1 kHz, 15 at 48 kHz, 16 from 51.2 kHz. Before a sample rate is applied it fails with `QueryError::not_configured`.
- **`max_tick_multiplier`** ([#102](https://github.com/ec36339/glirps/issues/102)): the highest tick multiplier a sound program may have, 16, is a public constant in `constants.hpp`.
- **API conventions** ([#109](https://github.com/ec36339/glirps/issues/109)): [docs/api-conventions.md](docs/api-conventions.md) states how the API is shaped and the rules by which it grows without breaking consumers.

#### glirps-js

- **glirps-js table restart** ([#71](https://github.com/ec36339/glirps/issues/71), [#81](https://github.com/ec36339/glirps/issues/81)): a voice table takes `restart: 'gateOn'`, and a filter table `'instanceGateOn'` or `'anyVoiceGateOn'`, new in program format version 4.
- **glirps-js phase control** ([#77](https://github.com/ec36339/glirps/issues/77)): `Voice.restartPhaseOnGate`, new in program format version 4, the live control `voices[i].restartPhaseOnGate`, and the start options `startPhases` and `tableStartSubticks`.
- **glirps-js filter key tracking** ([#78](https://github.com/ec36339/glirps/issues/78)): `Filter.keyTracking` takes `amount` (-2 to 2), `referencePitch`, and `source`, `'basePitch'` or `{ voice }`. `defaults.keyTracking` and `limits.keyTrackingAmount` give its defaults and range.
- **glirps-js exponential interpolation** ([#70](https://github.com/ec36339/glirps/issues/70)): a segment takes `mode: 'exponential'` on the tables `pulseWidth`, `gain`, `cutoff` and `resonance`, and `interpolationModes` lists it. A value of 0 or below in such a segment fails validation with `must be above 0 in an exponential segment`.
- **glirps-js per-value durations** ([#72](https://github.com/ec36339/glirps/issues/72)): a `'step'` segment can give each value its own duration with `durationsSubticks`, in place of `intervalSubticks`, so a melody, a rhythm on the `gate` table, or an accent on some steps needs one value for each change rather than one for each shortest step. The segment ends after the sum of its durations. In a segment of several values, each must last an effective tick, as `intervalSubticks` must. Such a segment is sent to the engine as one segment for each value, so a table can reach the engine with up to 1024 segments, one for each value; a program still has at most 256 segments in a table. The C++ library has no such field and needs none: one segment for each value gives the same sound there, without the limit of 256, and at no extra cost. The [glirps-js README](extras/js/README.md#the-api) explains why.
- **glirps-js sends** ([#89](https://github.com/ec36339/glirps/issues/89)): a sound can also be heard on a second bus, for a dry/wet split, a parallel effect bus, or a sound panned to two places. The start option `sendBus` names the bus, and the live control `sendGain`, 0 to 1 and 1 by default, scales the sound there; `limits.sendGain` gives its range. The sound on its own bus does not change, and a `sendBus` equal to `bus` is the same as none. See [Sends](extras/js/README.md#sends).
- **glirps-js output stage** ([#76](https://github.com/ec36339/glirps/issues/76)): `Synth.create` takes `outputStage`, `'c64'` (the default) or `'none'`, and `Synth.outputStage` reports it. The default output of glirps-js changes with it; `'none'` gives the previous output.
- **glirps-js `Synth.info`** ([#102](https://github.com/ec36339/glirps/issues/102)): read-only information about a synth, read once when it is created. `info.maxCollisionFreeTickMultiplier` is the highest tick multiplier at which a value can change with every tick at the context's sample rate.
- **glirps-js format version 4** ([#70](https://github.com/ec36339/glirps/issues/70), [#71](https://github.com/ec36339/glirps/issues/71), [#72](https://github.com/ec36339/glirps/issues/72), [#73](https://github.com/ec36339/glirps/issues/73), [#74](https://github.com/ec36339/glirps/issues/74), [#75](https://github.com/ec36339/glirps/issues/75), [#77](https://github.com/ec36339/glirps/issues/77), [#78](https://github.com/ec36339/glirps/issues/78), [#79](https://github.com/ec36339/glirps/issues/79), [#80](https://github.com/ec36339/glirps/issues/80), [#81](https://github.com/ec36339/glirps/issues/81), [#114](https://github.com/ec36339/glirps/issues/114)): `formatVersion` may be 4, which adds LFOs with their `restart`, `pitchGlideSeconds`, the `restart` of tables, `Voice.restartPhaseOnGate`, `filter.keyTracking`, the interpolation mode `'exponential'`, `durationsSubticks`, `grit.enableSidDecayRate`, `grit.enableSidRingMod`, `grit.raisedSustain`, `grit.snapSustainChanges` and `grit.releaseFromSustainLevel`. A program of any version is still read the same way, so older programs still load. `raisedSustainModes` lists the values of `grit.raisedSustain`.
- **Development builds of glirps-js** ([#124](https://github.com/ec36339/glirps/issues/124)): the JavaScript package of the latest merge to `develop` is published as a pre-release.

### Behavior changes

- **Range checks** ([#109](https://github.com/ec36339/glirps/issues/109)): the sample rate must be from 8000 to 384000 Hz and the oversampling factor from 1 to 64 (`min_sample_rate_hz`, `max_sample_rate_hz`, `max_oversampling_factor`). `blockRendererCreate` fails with the new `BlockRendererCreateError::invalid_arguments` for other values. `synthConfigure` and `blockRendererReconfigure` log an error and change nothing. Before, these values were used unchecked.
- **`synthConfigure` and `blockRendererReconfigure` apply staged parameters** ([#109](https://github.com/ec36339/glirps/issues/109)): they also apply the values staged with the new parameter functions; their own arguments take the place of staged values of the same keys.
- **`synthRender` before configuring** ([#109](https://github.com/ec36339/glirps/issues/109)): a debug build asserts that a sample rate has been applied.
- **Result structs** ([#66](https://github.com/ec36339/glirps/issues/66)): the members of `CreateResult`, `StartResult` and `BlockRendererCreateResult` are value-initialized, so a default-initialized result holds a null handle and the first error enumerator instead of indeterminate values. They stay trivially copyable aggregates.

### Fixes

- **Strict warnings** ([#66](https://github.com/ec36339/glirps/issues/66)): the public headers, and the library sources that `FetchContent` builds with the flags of the consumer, compile without warnings under `-Wall -Wextra`, so a consumer can build with `-Werror`. Before, `glirps_handles.hpp` warned about unused parameters in release builds, and the sources about missing designated initializers.
- **glirps-js timing after skipped frames** ([#132](https://github.com/ec36339/glirps/issues/132)): if the browser advanced the audio context without having the synth render those frames, as it may around a dropout, every later start was heard late by the frames skipped, for the life of the synth, while gate changes, live controls and stops were still made at their time. A short held note could then be silent yet end as `'completed'`, longer notes were cut short, and sounds held their slots so long that others were `'rejected'`. The worklet now keeps the engine's frames on the context's, so a skip no longer changes what is heard after it. The synth's grid of base ticks moves by the frames skipped. The new `skipped` of `debugStats` counts them.
- **glirps-js with an output that has no channels** ([#133](https://github.com/ec36339/glirps/issues/133)): if the browser gave bus 0 no channels, as the Web Audio API allows for an output that is not connected, the synth rendered nothing: the other buses were silent too, and the engine fell behind the context. It now renders all the same and writes every output that has channels.
- **Performance of glirps-js** ([#129](https://github.com/ec36339/glirps/issues/129)): fixes a major performance issue. A sound that runs through the filter, as every sound does by default, used about eight times its normal CPU for as long as it stayed silent but alive, such as a held note after its envelope had decayed. The filter states decayed into denormal numbers, which WebAssembly cannot flush to zero; they are now set to zero below 1e-20. The output with the `c64` stage does not change, and with `'none'` by less than 1e-20.

## [0.2.1] - 2026-12-08

### Highlights

This release fixes a major timing bug in glirps-js ([#87](https://github.com/ec36339/glirps/issues/87)). Each sound counted its 20 ms ticks from its own start, and it started at the block of 64 samples nearest its start time. Sounds started at different times therefore ticked at different moments. A live control sent to several sounds reached each of them at a different time, and at 44.1 kHz a sound could start off the 20 ms grid. Now all sounds of a synth tick together on one grid of base ticks at 50 Hz. The C++ library is not affected: there, the application decides when each sound starts, and the onset delay lets it start sounds on the grid.

The fix changes timing and can break music written for earlier versions. A start or a stop now waits for the next base tick, up to 20 ms. Cues less than 20 ms apart can fall on the same tick. Intervals that are not multiples of 20 ms come out uneven: cues 30 ms apart alternate between 20 and 40 ms. Sounds that respond to input can also start up to 20 ms later.

Two new options give you control over this. The synth option `controlAlignment` decides where sounds land on the grid:

- `'baseTick'`, the default, updates all sounds together once per 50 Hz frame, like a C64 music player.
- `'none'` is the workaround for music written for earlier versions. A sound starts and stops in the first block of 64 samples at or after its time, at most 1.5 ms later, so it plays almost as before.
- `'tick'` lies in between: a sound starts on the next effective tick of its tick multiplier.

The start option `immediate` starts one sound in the block that holds its start time instead of on the next tick. This can make it up to 20 ms sooner. The sound then rejoins the grid. It suits sounds that must respond at once, such as some sound effects or a live instrument:

```ts
document.addEventListener('keydown', () => synth.start(lead, { immediate: true }));
```

Testing the new grid uncovered two older bugs ([#88](https://github.com/ec36339/glirps/issues/88), [#99](https://github.com/ec36339/glirps/issues/99)). At high tick multipliers, live envelope changes and short gate pulses could be lost. On the new grid, which ones were lost depended on when a sound started, so this release fixes both. Now none are lost, whenever a sound starts.

GLIRPS was built for sound effects, not music, but it can play music, and these changes make that easier. Experimentation is encouraged.

### Getting GLIRPS

For the browser, `glirps-js-0.2.1.zip`, attached to this release, holds what a web page needs; see its `README.md` or [`extras/js`](https://github.com/ec36339/glirps/blob/v0.2.1/extras/js/README.md). The TypeScript API may still change, and no compatibility is promised.

The C++ library is used from source, as before: with `FetchContent` and `GIT_TAG v0.2.1`, or as an installed package. `find_package(glirps 0.2 …)` finds this release. There are no API or ABI changes from 0.2.0, but see the behavior changes in parameter blocks and log messages below.

To learn it, see the [tutorial](https://github.com/ec36339/glirps/blob/v0.2.1/docs/tutorial.md), and the [online API reference and guides](https://ec36339.github.io/glirps/), which follow the `develop` branch.

### New features

- **Control alignment** ([#100](https://github.com/ec36339/glirps/issues/100)): `CreateOptions.controlAlignment` chooses where each sound's ticks lie: `'baseTick'` (the default: one global grid for all sounds), `'tick'` (each sound on the global grid of its own tick multiplier) or `'none'` (sounds start and stop in the first block of 64 samples at or after their time, and tick from their own start). `Synth.controlAlignment` reports it. See the README's "Timing" for when to use each.
- **Immediate starts** ([#98](https://github.com/ec36339/glirps/issues/98)): `StartOptions.immediate` starts a sound in the block of 64 samples that holds its start time instead of on its first tick, up to 20 ms earlier, 10 ms on average. Its first base tick is cut short, and from then on it ticks on the grid like any other sound. It is meant for single sounds where latency is noticeable, such as a live instrument or a game's sound effects. It has no effect with `'none'`.

### Behavior changes

- **Start and stop times in the browser** ([#87](https://github.com/ec36339/glirps/issues/87)): with the default alignment, a start or a stop takes effect on the first base tick of the synth's grid at or after its time, so it can be heard up to 20 ms later than before. Use `controlAlignment: 'none'` to start and stop sounds almost as in 0.2.0, or `immediate` for single starts.
- **Live controls and gate changes in the browser** ([#87](https://github.com/ec36339/glirps/issues/87)): as before, a sound hears them on its next base tick, up to 20 ms later. With the default alignment, that is now a tick of the shared grid, so all sounds hear a change at the same time. With `'tick'` and `'none'`, each sound hears it on its own base tick; with `'none'`, as in 0.2.0.
- **Stops in the browser** ([#87](https://github.com/ec36339/glirps/issues/87)): with the default alignment, a stop of a sound that has been heard takes effect on the first base tick at or after its time. Its sound slot is free at once. With `'none'`, a stop takes effect at once, as in 0.2.0.
- **Live envelope changes in parameter blocks** ([#99](https://github.com/ec36339/glirps/issues/99)): `synthEvaluateTick` now sets `VoiceParameters::has_envelope` on every block of the base tick after a live envelope change, not on the first block only. Setting the envelope a voice already has changes nothing, so consumers that apply every block see no difference. Consumers that apply only the last block due in a sub-block no longer lose the change. Golden hashes are unchanged.
- **High tick multipliers in the browser** ([#88](https://github.com/ec36339/glirps/issues/88)): above `floor(sampleRate / 3200)` (13 at 44.1 kHz, 15 at 48 kHz), every block due in a block of 64 samples is applied in order. A value still changes at most once per block, but no envelope change or gate pulse is lost.
- **Log messages** ([#65](https://github.com/ec36339/glirps/issues/65)): a log message that cannot be formatted is reported with a fixed prefix and its format string.

### Known issues

- With sustain 0, releasing a note cuts it off. The release should run at a fixed rate from the current level ([#74](https://github.com/ec36339/glirps/issues/74)).
- Changing the sustain level live jumps to the new level instead of moving to it ([#75](https://github.com/ec36339/glirps/issues/75)).
- Under the default grit profile, live gain moves in 4-bit steps; the docs do not say so yet ([#90](https://github.com/ec36339/glirps/issues/90)).
- The browser API does not yet say when the synth first rendered, so a caller cannot align their own 20 ms grid with the synth's.

## [0.2.0] "ADSR" - 2026-12-06

### Highlights

- **Live controls**: a playing sound can change voice by voice, without restarting: each voice's pitch, pulse width, gain, waveform, filter routing, gate, envelope, ring modulation and hard sync, and the shared filter's resonance and modes.
- **Bus Routing and Panning in the Browser**: a synth can have up to 16 mono output buses, and each sound starts on one of them. Each bus is a Web Audio node, so sounds can be panned, processed apart, or placed in 3D space with the browser's own components, such as `PannerNode`.
- **More accurate sound**: envelopes, noise and output level are more precise, fixing all five known issues of 0.1.1. Voices can bypass the filter, and new optional settings reproduce more of the reference chip's quirks.

### Getting GLIRPS

For the browser, `glirps-js-0.2.0.zip`, attached to this release, holds what a web page needs; see its `README.md` or [`extras/js`](https://github.com/ec36339/glirps/blob/v0.2.0/extras/js/README.md). The TypeScript API may still change, and no compatibility is promised.

The C++ library is used from source, as before: with `FetchContent` and `GIT_TAG v0.2.0`, or as an installed package. Ask for version 0.2: an installed package accepts only the same minor version, so `find_package(glirps 0.1 …)` does not find this release.

To learn it, see the [tutorial](https://github.com/ec36339/glirps/blob/v0.2.0/docs/tutorial.md), and the [online API reference and guides](https://ec36339.github.io/glirps/), which follow the `develop` branch.

### Breaking changes

- **C++ binary interface:** `ControlParams` grows from 20 to 204 bytes, and `VoiceProgram` and `VoiceParameters` gain members. Rebuild everything that uses GLIRPS. The new members come last and have defaults, so designated initializers still compile; structured bindings of these structs do not ([#41](https://github.com/ec36339/glirps/issues/41), [#60](https://github.com/ec36339/glirps/issues/60), [#68](https://github.com/ec36339/glirps/issues/68)).
- **TypeScript types:** `Gate` and `Loop` now accept the time under either name, so reading `gate.releaseTick` or `loop.fromTick` gives `number | undefined`. Read the new names, or check for both ([#59](https://github.com/ec36339/glirps/issues/59)).

### New features

- **Per-voice filter routing** ([#41](https://github.com/ec36339/glirps/issues/41)): `VoiceProgram::bypass_filter` (TypeScript `Voice.bypassFilter`) sends a voice around the shared filter, so a filtered bass can play under an unfiltered lead within one sound.
- **Live per-voice controls** ([#60](https://github.com/ec36339/glirps/issues/60), [#62](https://github.com/ec36339/glirps/issues/62), [#68](https://github.com/ec36339/glirps/issues/68)): `ControlParams::voices` (TypeScript `Controls.voices`) holds a `VoiceControl` per voice: pitch and pulse width offsets, a gain multiplier, a waveform, filter routing, a per-voice gate, attack, decay, sustain and release, and ring modulation and hard sync on or off. Each resets to the authored value on its own. The shared filter also gets live `resonance_q` and `filter_modes`. In TypeScript, see `resetVoiceControls` and the README's "Live controls".
- **Output buses in the browser** ([#64](https://github.com/ec36339/glirps/issues/64)): `CreateOptions.buses` (1 to 16) gives a synth several mono outputs, and `StartOptions.bus` picks one per sound. Each `Synth.bus(i)` is a `GainNode` to connect anywhere, for example to a `StereoPannerNode`. `synth.output` is bus 0, so existing code is unchanged.
- **SID ADSR delay bug** ([#61](https://github.com/ec36339/glirps/issues/61)): the grit setting `enable_sid_adsr_delay_bug` (`grit.enableSidAdsrDelayBug`) reproduces the reference chip's ADSR delay bug, where a gate change can hold a voice's level for up to about 33 ms. Off by default.
- **SID sustain without a rise** ([#68](https://github.com/ec36339/glirps/issues/68)): the grit setting `enable_sid_sustain_no_rise` (`grit.enableSidSustainNoRise`) makes a live raised sustain behave as on the chip: the level keeps falling until the next gate cycle. Off by default.
- **Golden render checks** ([#55](https://github.com/ec36339/glirps/issues/55)): set `GLIRPS_BUILD_GOLDEN` and link `glirps::golden` to check that a build with your own compiler settings renders the golden cases as CI does. See [Golden render checks](https://github.com/ec36339/glirps/blob/v0.2.0/docs/golden-checks.md).
- **Times in whole subticks** ([#59](https://github.com/ec36339/glirps/issues/59)): TypeScript sound programs can give times in whole subticks, as in C++: `gate.releaseSubtick`, `startSubtick`, `intervalSubticks`, and `loop.fromSubtick`. To convert, multiply by 16, or write `n * subticksPerBaseTick`.
- A [TypeScript API reference](https://ec36339.github.io/glirps/) is published ([#47](https://github.com/ec36339/glirps/issues/47)).

TypeScript sound programs that use the new grit settings are format version 2 (`enableSidAdsrDelayBug`) or 3 (`enableSidSustainNoRise`). Older programs still load.

### Behavior changes

Rendered output changes, so recorded hashes of your own renders may no longer match:

- **Output level** ([#53](https://github.com/ec36339/glirps/issues/53), fixes [#36](https://github.com/ec36339/glirps/issues/36)): a value on a grit step stays on it. With the default grit profile, full output gain is no longer one step low, so most sounds are about 0.63 dB louder.
- **Envelope precision** ([#53](https://github.com/ec36339/glirps/issues/53), fixes [#24](https://github.com/ec36339/glirps/issues/24)): attack, decay and release follow their curves over the documented durations, and long decays and releases no longer stall. Output differs slightly; a release can end one tick later.
- **Noise seed** ([#57](https://github.com/ec36339/glirps/issues/57), fixes [#25](https://github.com/ec36339/glirps/issues/25)): noise depends on the whole 64-bit seed, so noise changes for every seed. Seeds such as 0 and 1 no longer give identical noise.
- **Noise at high pitch** ([#57](https://github.com/ec36339/glirps/issues/57), fixes [#15](https://github.com/ec36339/glirps/issues/15)): the noise register shifts once for every clock edge. Noise changes above a 32nd of the sample rate times the oversampling factor: in the browser's default 4x at 48 kHz, above 6000 Hz. At the C++ default of 16x, nothing the synth plays changes.
- **Envelope rate presets** ([#61](https://github.com/ec36339/glirps/issues/61), fixes [#16](https://github.com/ec36339/glirps/issues/16)): `blockRendererSetVoiceEnvelope` rate indices 1 to 14 now give the reference chip's datasheet durations. For example, index 1's attack goes from 3.48 ms to 8 ms, and index 8's from 167 ms to 100 ms. Sound programs are not affected.
- **Out-of-range routing sources** ([#56](https://github.com/ec36339/glirps/issues/56)): `blockRendererSetRingModSource` and `blockRendererSetHardSyncSource` turn the routing off for a source index past the last voice, instead of terminating the program later. The new constant `no_source_voice` names "no source".
- **Initial controls** ([#60](https://github.com/ec36339/glirps/issues/60)): `synthStart` applies its initial controls, including `pitch_cents` and `cutoff_hz`, from the very first block.

### Deprecations

- In TypeScript, the times in base ticks (`releaseTick`, `startTick`, `intervalTicks`, `fromTick`) and the limits `tick`, `releaseTick` and `intervalTicks` still work, but are deprecated and will be removed in 1.0. A time given under both names is rejected ([#59](https://github.com/ec36339/glirps/issues/59)).

### Known issues

- With sustain 0, releasing a note cuts it off. The release should run at a fixed rate from the current level ([#74](https://github.com/ec36339/glirps/issues/74)).
- Changing the sustain level live jumps to the new level instead of moving to it ([#75](https://github.com/ec36339/glirps/issues/75)).
- In the browser, sounds do not share one control grid ([#87](https://github.com/ec36339/glirps/issues/87)), and at high tick multipliers a tick can be lost ([#88](https://github.com/ec36339/glirps/issues/88)).
- Under the default grit profile, live gain moves in 4-bit steps; the docs do not say so yet ([#90](https://github.com/ec36339/glirps/issues/90)).

## [0.1.1] - 2026-11-29

### Highlights

GLIRPS now runs in the browser, with a TypeScript API and a ready-to-use package. The synth handles problem values more safely, including very low sustain levels that could keep a release from completing. A new tutorial and an online API reference make GLIRPS easier to learn.

### Getting GLIRPS

For the browser, `glirps-js-0.1.1.zip`, attached to this release, holds what a web page needs; see its `README.md` or [`extras/js`](https://github.com/ec36339/glirps/blob/v0.1.1/extras/js/README.md). The TypeScript API may still change, and no compatibility is promised.

The C++ library is used from source, as before: with `FetchContent` and `GIT_TAG v0.1.1`, or as an installed package. The code of its public headers is unchanged since 0.1.0.

To learn it, see the [tutorial](https://github.com/ec36339/glirps/blob/v0.1.1/docs/tutorial.md), and the [online API reference and guides](https://ec36339.github.io/glirps/), which follow the `develop` branch.

### Behavior changes

- **Low sustain levels** ([#23](https://github.com/ec36339/glirps/issues/23)): a sustain level of 0.001 (-60 dB) or less now counts as 0. This fixes releases that got louder or never completed at such levels. A held note at such a level now decays to silence, and a note released during the attack or the decay is cut off. This applies to the synth and the block renderer.
- **Out-of-range sound program values** in the synth ([#38](https://github.com/ec36339/glirps/issues/38)):
  - Envelope times, sustain levels, and saturation outside their ranges now sound as the nearest end of the range, also where the output was bounded before. For example, a release of 30 s becomes 24 s.
  - The base pitch and cutoff of a starting sound now have the same limits as later. NaN becomes the lower end of a range, and an unknown waveform becomes pulse.
  - A null `voices` list with a voice count is rejected with `StartError::invalid_program`. A null `scale` with a count counts as empty.
  - Pitch variation can no longer overflow an integer.

  Direct block renderer calls and `synthApplyBlock` are not changed by this. Clamped values can still give output far above full scale.

### Known issues

- Long envelope decay and release times can be inaccurate or never finish, also within the documented ranges ([#24](https://github.com/ec36339/glirps/issues/24)).
- With the default grit profile, full output gain is one step low, about 0.6 dB ([#36](https://github.com/ec36339/glirps/issues/36)).
- Noise uses only 23 bits of the seed, so different seeds, such as 0 and 1, can give identical noise ([#25](https://github.com/ec36339/glirps/issues/25)).
- At high pitch and an oversampling factor below the default, noise can shift less often than it should ([#15](https://github.com/ec36339/glirps/issues/15)).
- Most of the envelope rate presets, used by the block renderer's rate index inputs, differ from the reference chip's timings ([#16](https://github.com/ec36339/glirps/issues/16)).

[Unreleased]: https://github.com/ec36339/glirps/compare/v0.3.1...HEAD
[0.3.1]: https://github.com/ec36339/glirps/compare/v0.3.0...v0.3.1
[0.3.0]: https://github.com/ec36339/glirps/compare/v0.2.1...v0.3.0
[0.2.1]: https://github.com/ec36339/glirps/compare/v0.2.0...v0.2.1
[0.2.0]: https://github.com/ec36339/glirps/compare/v0.1.1...v0.2.0
[0.1.1]: https://github.com/ec36339/glirps/compare/v0.1.0...v0.1.1
