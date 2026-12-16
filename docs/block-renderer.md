# The Block Renderer

A *block renderer* renders one [chip instance](chip-instance.md)'s worth of voices and nothing else. The [consumer](glossary.md#consumer) drives it directly and receives mono samples. Use it when you already know what every voice should do at every moment, for example to audition a waveform, to render from your own control logic, or to measure the signal path.

To play whole sounds from sound programs, use the synth instead. Both are described in [the overview](INDEX.md#synth-and-block-renderer).

The functions are declared in `glirps_render.hpp`. The optional `glirps_handles.hpp` provides `BlockRendererOwner`, which destroys the handle on scope exit.

## Creating a block renderer

`blockRendererCreate` takes the output sample rate, the oversampling factor, and an optional [environment](INDEX.md#environment-allocation-and-logging). It returns the handle, or a falsy result if an argument is out of range or allocation failed. `blockRendererDestroy` frees the renderer.

`blockRendererReconfigure` changes the sample rate or the oversampling factor later, and so does applying the [parameters](api-conventions.md#parameters-and-queries) of the same name. It discards every voice's frequency, pulse width, envelope settings, and gate, and clears filter and decimator history. Set the envelope, frequency, and pulse width again, then turn the gate on.

Creating, reconfiguring, and destroying can allocate, so a real-time consumer calls them while the audio thread is not rendering.

## Renderer voices

A block renderer always has `max_voices_per_instance` voices, which is 4, numbered from 0. Every `voice_index` argument must be below that. An out-of-range index terminates the program.

The `source_index` argument of `blockRendererSetRingModSource` and `blockRendererSetHardSyncSource` is the exception. A value of `max_voices_per_instance` or above does not terminate the program. It turns that kind of routing off for the voice named by `voice_index`, and leaves its other routing alone. To say so in code, pass `no_source_voice`.

Each voice is one oscillator, one envelope, and one gain, as described in [the chip instance manual](chip-instance.md#voices). All voices share one output gain and one filter, which each voice goes through or [bypasses](chip-instance.md#filter-routing).

## Driving the block renderer

There are two ways to change what the renderer sounds like, and they can be mixed.

**Direct setters** change one thing at a time:

| Function | What it sets |
| --- | --- |
| `blockRendererConfigureVoice` | [Waveform](chip-instance.md#waveform), [frequency](chip-instance.md#frequency), [pulse width](chip-instance.md#pulse-width), [gain](chip-instance.md#gain-and-the-envelope), and [noise seed](chip-instance.md#instance-determinism) of one voice. It also makes the voice take part in rendering |
| `blockRendererSeedVoiceNoise` | The [noise seed](chip-instance.md#instance-determinism) of one voice, leaving everything else alone |
| `blockRendererSetVoiceFrequency` | The [frequency](chip-instance.md#frequency) of one voice, in hertz. Intended for sweeps |
| `blockRendererSetGate` | The gate of one voice. The [envelope](chip-instance.md#gain-and-the-envelope) starts attack on gate on and release on gate off |
| `blockRendererSetVoiceEnvelopeSeconds` | [Attack, decay, and release times](chip-instance.md#gain-and-the-envelope) in seconds, and the sustain level |
| `blockRendererSetVoiceEnvelope` | The same, chosen from a table of presets. See [envelope presets](#envelope-presets) |
| `blockRendererSetRingModSource`, `blockRendererSetHardSyncSource` | [Ring modulation](chip-instance.md#ring-modulation) and [hard sync](chip-instance.md#hard-sync) routing for one voice |
| `blockRendererSetSidRingMod` | Whether ring modulation is [limited as on the reference chip](chip-instance.md#the-sid-ring-modulation), for every voice |
| `blockRendererSetVoiceFilterBypass` | Whether one voice [bypasses the filter](chip-instance.md#filter-routing) |
| `blockRendererSetFilter` | Cutoff, resonance, saturation, and one response of the [filter](chip-instance.md#the-shared-filter) |
| `blockRendererSetFilterCutoff`, `blockRendererSetFilterSaturation` | Only the [cutoff, or only the saturation](chip-instance.md#the-shared-filter) |
| `blockRendererSetOutputGain` | The shared [output gain](chip-instance.md#output-gain-and-level) |

Frequencies are in hertz. [`frequencyHertz`](../include/glirps/frequency.hpp) converts a note and cents to hertz. Ranges are the ones in [parameter blocks](parameter-blocks.md#contents); treat them as preconditions of the setters. As a safeguard, the setters limit a frequency above the higher of half the sample rate and 8000 Hz to that value, and to the sample rate times the oversampling factor if that is lower. A NaN frequency counts as 0.

`blockRendererSetFilter` selects a single response. To sum several responses, apply a [parameter block](parameter-blocks.md), whose filter modes are a set.

**Parameter blocks** set everything a block carries at once:

- `blockRendererApplyBlock` installs a block the way the synth does. See [applying a block](parameter-blocks.md#applying-a-block).
- `blockRendererApplyBaseBlock` snaps every field with no ramp. Use it to establish a starting state, so that the first samples are not a fade from the previous values.

The block's `target` field names a synth instance and is not used here. A block carries no envelope times and no filter saturation, and applying one never changes them. The envelope setters and `blockRendererSetFilterSaturation` set those.

The envelopes of a block renderer behave as those of a sound program with the default `GritProfile`: the release runs at a fixed rate from the current level, and a changed sustain level is reached without a jump, a raised one at the attack rate. The block renderer has no setting for the envelope options of `GritProfile`. See [the envelope](chip-instance.md#gain-and-the-envelope).

## Envelope presets

`blockRendererSetVoiceEnvelope` takes three indices, 0 to 15, for attack, decay, and release. They select from 16 presets: the envelope rates of the reference chip, from Table 2 of the MOS 6581 datasheet.[^6581-datasheet] The attack time is the time to reach 99% of full level, as for `EnvelopeSpec::attack_seconds`. The decay and release times of an index are three times its attack time.

| Index | Attack | Decay and release | Index | Attack | Decay and release |
| --- | --- | --- | --- | --- | --- |
| 0 | 2 ms | 6 ms | 8 | 100 ms | 300 ms |
| 1 | 8 ms | 24 ms | 9 | 250 ms | 750 ms |
| 2 | 16 ms | 48 ms | 10 | 500 ms | 1.5 s |
| 3 | 24 ms | 72 ms | 11 | 800 ms | 2.4 s |
| 4 | 38 ms | 114 ms | 12 | 1 s | 3 s |
| 5 | 56 ms | 168 ms | 13 | 3 s | 9 s |
| 6 | 68 ms | 204 ms | 14 | 5 s | 15 s |
| 7 | 80 ms | 240 ms | 15 | 8 s | 24 s |

The datasheet's times are for a 1 MHz clock. Only the times are the chip's. The shapes are GLIRPS's own: on the chip, decay and release fall at a fixed speed, so a decay to a high sustain level ends sooner than the table says. Here each time is the time to reach the target, whatever the levels.

An index of 16 or more is ignored, and the envelope keeps its previous settings. The attack, decay, and release shapes and the meaning of the sustain level are the ones in [gain and the envelope](chip-instance.md#gain-and-the-envelope).

## Rendering

`blockRendererRender` fills a mono buffer. Its size must be a whole number of [sub-blocks](glossary.md#sub-block), that is a multiple of `sub_block_frame_count`. It allocates nothing, takes no lock, and makes no system call. `blockRendererRenderOne` advances a single sample and returns it, for a caller that changes a parameter every sample.

`blockRendererIsComplete` is true once every voice has finished. Only configured voices count, so a new renderer reports complete. On a new renderer every gate is already on, so configuring a voice starts its attack. After a reset or reconfiguration, gate it on with `blockRendererSetGate`. `blockRendererResetState` deactivates every voice, turns every gate off, clears ring modulation and hard sync, turns the reference chip's ring modulation off, routes every voice through the filter again, and clears signal history. The filter responses and saturation are kept. Set up voices, envelopes, cutoff, resonance, and output gain again before reuse. `blockRendererGetDecimatorGroupDelayInFrames` reports the decimator's group delay in output frames, so that renders at different oversampling factors can be aligned for measurement.

The output passes through the same [output stage](output-stage.md) as the synth's, with one channel and the same parameter, `output_stage`. By default it removes DC and rolls off above 16 kHz. `blockRendererResetState` and a change of the sample rate clear its state. Set it to `OutputStageMode::none` to get the voices' output unchanged.

The output follows the same level convention as the synth: with every gain at 1.0, a voice at full waveform amplitude peaks at the [nominal source level](glossary.md#nominal-source-level). Nothing limits the result.

## Threading and real-time use

A block renderer belongs to one thread at a time. See the [block renderer API reference](https://ec36339.github.io/glirps/group__block_renderer.html) for the threading and real-time rules.

## Renderer determinism

Noise is the only random source. It comes from each voice's seed, so the same calls with the same seeds produce the same samples in one process, as for [the synth](INDEX.md#determinism).

[^6581-datasheet]: MOS Technology, Inc., *6581 Sound Interface Device (SID)*, preliminary data sheet, Commodore Semiconductor Group, Norristown, PA, October 1982 (dated 10/82), 12 pages. Table 2, "Envelope Rates", page 5. A scan is in `6581.zip` in the Commodore chip documentation archive at zimmers.net: <https://www.zimmers.net/anonftp/pub/cbm/documents/chipdata/6581.zip>.
