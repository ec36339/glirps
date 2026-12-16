# The Sound Program

A *sound program* is one sound in the form the library consumes. It is a plain aggregate with no behavior: base pitch, a voice list with per-voice envelopes and waveforms, a filter, a grit profile, a gate, and the tables of timed segments that make each parameter move.

The *consumer*, meaning whatever program embeds the library, builds one from whatever authored representation it uses.
A sound program is the input to starting a [chip instance](chip-instance.md). From then on the instance is driven by [parameter blocks](parameter-blocks.md), which the library evaluates from the program one effective tick at a time.

Its types are plain aggregates in namespace `glirps`, with no constructor, invariant, or method. Their declarations and defaults are in the public headers and the API reference. This page says what their fields mean.

## Field semantics

The ranges below are what the library accepts. A consumer's authored format may narrow any of them, and usually does, but may not widen one.

### Time

Every time in a sound program, except the envelope times in seconds, is in *subticks*: one subtick is `1 / subticks_per_base_tick`, that is 1/16, of a base tick.

- **Instance time.** The parameter block with zero-based index `n`, counting every block emitted for the instance from the first, sits at instance time `n * 16 / tick_multiplier` subticks. Comparisons against program times are exact integer arithmetic, so a multiplier that is not a power of two is evaluated at its exact fractional time.
- **Table time.** A `VoiceTables` table's time 0 is the later of its voice's `start_subtick` and the [onset](#time) set by the onset delay. The voice activates at the first block at or after that time. A `FilterTables` table runs on instance time directly. A table whose `restart` is not `never` goes back to time 0 on each [gate-on edge](#gate-on-edges) it restarts on.
- **Independence from the tick rate.** Table timing does not depend on `tick_multiplier`, which sets only how often tables are sampled. The exception is the accumulate tables, `pitch_slide` and `pulse_width_delta`, which add their current value once per effective tick.
- **Onset delay.** The onset delay given when an instance starts is not part of the program and stays in base ticks, so onset lands on the base grid. It counts from 1: a delay of 0 gates the voices at start, and a delay of N ≥ 1 gates them on the first block of the Nth base tick. A voice with both an onset delay and a `start_subtick` activates at the later of the two.

### `SoundProgram`

| Field | Unit | Range | Meaning |
| --- | --- | --- | --- |
| `grit` | `GritProfile` | see below | Quantization applied to every emitted parameter block |
| `base_pitch` | `Pitch` | see below | Pitch every `arpeggio` offset, `pitch_offset` value, and `pitch_slide` accumulation is relative to |
| `scale` | semitone degrees | each `[0, 11]`, ascending, at most 12 entries | Degrees for [seeded pitch variation](chip-instance.md#frequency). Empty (`scale_count` 0) applies none |
| `gate` | `GateProgram` | see below | Gate behavior |
| `filter` | `FilterProgram` | see below | The filter shared by the voices that do not bypass it |
| `output_gain` | linear multiplier | `[0, 1]` | Base shared output gain, relative to `nominal_source_level_db` |
| `voices` | list | 1 to `max_voices_per_instance` entries | The voices this sound plays |
| `pitch_glide_seconds` | seconds | `[0, 10]` (`pitch_glide_seconds_ceiling`) | How long a change of the live `ControlParams::pitch_cents` takes. See [pitch glide](chip-instance.md#pitch-glide) |

In these tables, a list field is a non-owning pointer plus its count (`scale` and `scale_count`, `voices` and `voice_count`), and "empty" means the count is 0. An optional field is a value plus a `has_` presence flag, and "absent" means that flag is false. A table is present when its `enabled` member is true.

### `Pitch`

| Field | Unit | Range | Meaning |
| --- | --- | --- | --- |
| `semitone` | semitones above C-0 | `[0, 119]` | C-0 through B-9. A-4 is 57 and sounds at 440 Hz |
| `cents` | cents | `[-1200, 1200]` | Offset from `semitone`, one octave either way |

### `GritProfile`

| Field | Unit | Range | Meaning |
| --- | --- | --- | --- |
| `tick_multiplier` | count | `[1, 16]` | Effective tick rate is `control_grid_base_rate_hz * tick_multiplier`, and also the number of parameter blocks one base tick emits |
| `stepping_mode` | none | `SteppingMode::truncate` or `round` | How a value is mapped onto its quantization step. `truncate` drops the low bits, as the reference hardware does. `round` snaps to the nearest step |
| `bit_depths.pitch` | bits | `[1, 24]` | Quantization resolution of the derived frequency |
| `bit_depths.pulse_width` | bits | `[1, 24]` | Quantization resolution of `pulse_width` |
| `bit_depths.cutoff` | bits | `[1, 24]` | Quantization resolution of `cutoff_hz` |
| `bit_depths.resonance` | bits | `[1, 24]` | Quantization resolution of `resonance_q` |
| `bit_depths.gain` | bits | `[1, 24]` | Resolution of `SoundProgram::output_gain` only. See [the grit lattice](parameter-blocks.md#the-grit-lattice) |
| `enable_sid_adsr_delay_bug` | none | `false` or `true` | Whether the envelopes simulate the reference chip's ADSR delay bug. Default `false`. See [below](#the-sid-envelope-rate-counter-delay-bug) |
| `enable_sid_decay_rate` | none | `false` or `true` | Whether every decay runs at a fixed rate, as on the reference chip. Default `false`. See [below](#the-sid-decay-rate) |
| `raised_sustain` | none | `RaisedSustain::rise`, `hold` or `sid_fall` | How a sustain level that a live control raises above a voice's level is treated. Default `rise`. See [below](#live-sustain-changes) |
| `snap_sustain_changes` | none | `false` or `true` | Whether a live change of the sustain level takes effect at once, as before GLIRPS 0.3. Default `false`. See [below](#live-sustain-changes) |
| `release_from_sustain_level` | none | `false` or `true` | Whether the release time is measured from the sustain level, as before GLIRPS 0.3. Default `false`. See [below](#the-release-rate) |
| `enable_sid_ring_mod` | none | `false` or `true` | Whether ring modulation works as on the reference chip: on a triangle carrier only, as a sign flip by the source's oscillator. Default `false`, a multiply by the source's output. See [the SID ring modulation](chip-instance.md#the-sid-ring-modulation) |

#### The SID envelope rate counter delay bug

This setting simulates a bug in the reference chip, known as the ADSR delay bug. It is an optional feature of GLIRPS and is off by default: unless `enable_sid_adsr_delay_bug` is set, the envelopes do not have the bug.

On the reference chip, a 15-bit rate counter, never reset, times each envelope step. When a gate turns on or off and the counter is already past the new phase's rate period, the counter runs on until it wraps before the envelope moves: the level holds for up to about 33 ms. A typical case is a new note shortly after a gate off with a slow release.

With `enable_sid_adsr_delay_bug` set, each voice's envelope models that counter at the 1 MHz clock of the MOS 6581 datasheet.[^6581-datasheet] A phase's rate period, in clock cycles, is its time in microseconds divided by 256, with decay and release taken at a third of their time, as in the datasheet's table. The decay starts without a delay, since the counter has just restarted with the attack's last step. A voice that has not sounded yet starts with the counter at zero. The grit scale does not affect this setting.

The model follows the reSID emulator's description of the chip, in its `envelope.cc`.

#### The SID decay rate

On the reference chip, the decay steps at a fixed rate and stops when the level equals the sustain level. The datasheet's decay time is the time from full level to zero, so a decay to a high sustain level ends early.

By default, GLIRPS measures `decay_seconds` from the peak to the sustain level instead, whatever that level is. With `enable_sid_decay_rate`, every decay runs as on the chip: `decay_seconds` is the time from full level to 0.001 of it, and the decay stops at the sustain level. A decay to 0.5 then takes about a tenth of `decay_seconds`. The grit scale does not affect this setting.

#### Live sustain changes

These settings matter only when [a live control](chip-instance.md#per-voice-control) changes the sustain level in `VoiceControl::envelope`, since a program's sustain level never changes. The [envelope](chip-instance.md#gain-and-the-envelope) describes each case.

By default, a change never makes the level jump. A lowered sustain is reached by decaying to it. A sustain raised above the level of a voice that decays or sustains is treated as `raised_sustain` says:

| `raised_sustain` | The level |
| --- | --- |
| `RaisedSustain::rise` (default) | rises to the new sustain at the attack rate |
| `RaisedSustain::hold` | stays where it is; the raised sustain applies from the next gate on |
| `RaisedSustain::sid_fall` | falls to silence in the decay time and stays there until the next gate on, as on the reference chip |

On the chip, the envelope stops falling when its level equals the sustain level. A sustain raised above the level of a voice that decays or sustains is never equalled: the level keeps falling at the decay rate until it reaches silence, and stays there until the next gate on.[^reSID-sustain] `sid_fall` does the same, in the time of the decay. The voice stays gated on, so it does not count as finished. A sustain that is later put at or below the level ends the fall.

`snap_sustain_changes` restores the behavior of GLIRPS 0.2, for sounds written for it: the level jumps to a lowered sustain, and under `rise` to a raised one. Together with `sid_fall`, it reproduces the former setting `enable_sid_sustain_no_rise`. The grit scale affects none of these settings.

#### The release rate

The release runs at a fixed rate, as on the reference chip: `release_seconds` is the time from full level to 0.001 of it, and a gate off in any phase releases from the current level at that rate. A voice with a sustain level of 0 whose gate closes during its decay fades out from where it is.

`release_from_sustain_level` restores the behavior of GLIRPS 0.2, for sounds written for it: `release_seconds` is the time from the sustain level to 0.001, and a voice with a [silent sustain level](chip-instance.md#silent-sustain-levels) is cut off at once when its gate closes. The two agree for a sustain level of 1. The grit scale does not affect this setting.

### `VoiceProgram`

| Field | Unit | Range | Meaning |
| --- | --- | --- | --- |
| `waveform` | none | one enumerator, see [waveform](chip-instance.md#waveform) | Base waveform, used on any tick no `tables.waveform` value replaces |
| `pulse_width` | normalized duty | `[0, 1]` | Base duty cycle, where 0.5 is square. Read only under `Waveform::pulse` |
| `gain` | linear multiplier | `[0, 1]` | Base mix gain, applied after this voice's envelope |
| `envelope` | `EnvelopeSpec` | see below | This voice's own envelope generator |
| `tables` | `VoiceTables` | see below | Automation of this voice |
| `lfos` | `VoiceLfos` | see [LFOs](#lfos) | Low-frequency oscillators on this voice's pitch, pulse width, and gain, on top of its tables |
| `start_subtick` | subticks of instance time | `>= 0` | Time this voice becomes active at, and the time origin of its tables. `0` is immediate |
| `ring_mod_source` | voice index | absent (`has_ring_mod_source` false), or `[0, voice_count - 1]` excluding its own index | Voice this voice ring-modulates against |
| `hard_sync_source` | voice index | absent (`has_hard_sync_source` false), or `[0, voice_count - 1]` excluding its own index | Voice this voice hard-syncs to |
| `bypass_filter` | boolean | none | `false` (the default): the voice goes through the shared filter. `true`: it bypasses it. See [filter routing](chip-instance.md#filter-routing) |
| `restart_phase_on_gate` | boolean | none | `false` (the default): the oscillator's phase runs on across notes. `true`: it restarts at the voice's start phase on every [gate-on edge](#gate-on-edges) of the voice. See [oscillator phase](chip-instance.md#oscillator-phase) |
| `pitch_glide_seconds` | seconds | `[0, 10]` (`pitch_glide_seconds_ceiling`) | How long a change of this voice's live `VoiceControl::pitch_cents` takes. See [pitch glide](chip-instance.md#pitch-glide) |

### `EnvelopeSpec`

| Field | Unit | Range | Meaning |
| --- | --- | --- | --- |
| `attack_seconds` | seconds | `[0.002, 8.0]` | Attack time |
| `decay_seconds` | seconds | `[0.006, 24.0]` | Decay time |
| `sustain_level` | linear | `[0, 1]` | Sustain level |
| `release_seconds` | seconds | `[0.006, 24.0]` | Release time |

A `sustain_level` of 0.001 or less [counts as 0](chip-instance.md#silent-sustain-levels).

See [gain and the envelope](chip-instance.md#gain-and-the-envelope).

### `FilterProgram`

| Field | Unit | Range | Meaning |
| --- | --- | --- | --- |
| `modes` | none | any combination of the four `FilterModeSet` members: `lowpass` (on by default), `bandpass`, `highpass`, `notch` | Responses of the shared filter, summed. All four false passes the input through |
| `cutoff_hz` | hertz | `[20, 20000]` | Base cutoff |
| `resonance_q` | dimensionless Q | `[0.5, 20]` | Base resonance |
| `saturation` | normalized | `[0, 1]` | Amount of [filter saturation](chip-instance.md#the-shared-filter) |
| `tables` | `FilterTables` | see below | Automation of the shared filter. Its time origin is instance time 0 |
| `key_tracking` | `FilterKeyTracking` | see below | How the cutoff follows the pitch. Off by default |
| `lfos` | `FilterLfos` | see [LFOs](#lfos) | A low-frequency oscillator on the cutoff, on top of its table and key tracking. Its time origin is instance time 0 |

### `FilterKeyTracking`

Key tracking moves the cutoff with the pitch, as a player computes the cutoff from the note. It is off by default.

| Field | Unit | Range | Meaning |
| --- | --- | --- | --- |
| `amount` | octaves of cutoff per octave of pitch | finite. `[-2, 2]` in glirps-js | 1 follows the pitch, 0.5 moves half as far, a negative amount darkens as the pitch rises. 0 is off |
| `reference_pitch` | `Pitch` | as `SoundProgram::base_pitch` | The pitch at which the cutoff is the program's own. Default C-3 |
| `source` | `KeyTrackingSource` | `base_pitch` or `voice` | Which pitch the cutoff follows |
| `voice` | index into `voices` | `[0, voice_count - 1]`; meaningful only when `source` is `voice` | The voice whose pitch the cutoff follows |

Once per effective tick, after the cutoff table and before the [grit stage](#gritprofile), the cutoff becomes `cutoff * 2^(amount * (pitch - reference) / 1200)`, with both pitches in cents. `cutoff` is the `FilterTables::cutoff` value, or `cutoff_hz` without one, and the result is clamped and quantized like any cutoff. The pitch is:

- **`base_pitch`:** `SoundProgram::base_pitch` with the seed's [pitch variation](chip-instance.md#frequency) and the live `ControlParams::pitch_cents`.
- **`voice`:** the pitch that voice plays in the same tick: the base pitch with its variation, the voice's `arpeggio`, `pitch_slide` and `pitch_offset` tables, and the live pitch of the sound and of the voice. Before the voice starts, its tables have not run, so its base pitch with the live pitch.

A live `ControlParams::cutoff_hz` replaces the tracked cutoff, as it replaces an untracked one.

### `GateProgram`

| Field | Unit | Range | Meaning |
| --- | --- | --- | --- |
| `release_subtick` | subticks of instance time | absent (`has_release_subtick` false), or `>= 1` | Present: the gate is on for every block whose time is below this value, then releases. Absent: the gate is held by the consumer |

`release_subtick` is not the length of the sound. It is when the release begins; how long the sound continues after that depends on the [envelopes](chip-instance.md#gain-and-the-envelope) of its voices.

### `Table<Row>`

| Field | Unit | Range | Meaning |
| --- | --- | --- | --- |
| `segments`, `segment_count` | see `Segment` | non-empty, strictly ascending `start_subtick`, each starting at or after the previous segment's end | The timed segments of this table |
| `values`, `value_count` | see `TableValue<Row>` | non-empty | Pool every segment indexes into |
| `enabled` | boolean | none | `false` (the default): the table is ignored and need not be valid, and its parameter keeps its base value. `true`: the table drives its parameter |
| `loops` | boolean | none | `false`: the last value holds once the last segment ends. `true`: evaluation wraps to `loop_start_subtick` |
| `loop_start_subtick` | subticks of table time | below the table end; meaningful only when `loops` is true | Where evaluation wraps to |
| `restart` | `TableRestart` | `never` or `voice_gate_on` for a voice table, only `never` for `VoiceTables::gate`, and `never`, `instance_gate_on` or `any_voice_gate_on` for a filter table | When table time goes back to 0. See [gate-on edges](#gate-on-edges) |

### `Segment`

| Field | Unit | Range | Meaning |
| --- | --- | --- | --- |
| `start_subtick` | subticks of table time | `>= 0` | Time of the segment's first value |
| `first_value` | index into `Table::values` | `first_value + Segment::value_count <= Table::value_count` | First value of this segment |
| `value_count` | count | `[1, 65535]` | Number of values |
| `interval_subticks` | subticks | `[1, 65535]`. A `step` segment with more than one value holds each value for at least one effective tick: `interval_subticks * tick_multiplier >= subticks_per_base_tick` | Time between consecutive values |
| `interpolation_mode` | none | one enumerator allowed by [Table values](#table-values) | How the segment moves between values |

A segment's *duration* is `value_count * interval_subticks` for `step` and `(value_count - 1) * interval_subticks` for `linear`, `catmull_rom` and `exponential`, so a one-value segment of any mode sets a value without moving it. Its *end* is `start_subtick` plus its duration. The *table end* is the end of the last segment.

`ValueRange<Row>` holds `min` and `max` in the row's own unit, both finite, with `max >= min`. Equal bounds are a fixed value. Unequal bounds are a uniform draw, inclusive of both for an integral `Row`; for a floating-point `Row` the standard's uniform real distribution draws from `[min, max)`, so `max` itself is not guaranteed reachable.

`AccumulateBounds` holds `min` and `max` in the bounded table's row unit, each meaningful only when its `has_min` or `has_max` flag is true. A side whose flag is false stays at the field's own default bound.

### Table values

| Table | Value unit | Interpolation | Applied as |
| --- | --- | --- | --- |
| `VoiceTables::waveform` | `Waveform` | `step` | Replaces `VoiceProgram::waveform` |
| `VoiceTables::arpeggio` | semitones, any `std::int32_t` | `step` | Offset from `SoundProgram::base_pitch`, replacing the previous value's offset |
| `VoiceTables::pitch_slide` | cents per effective tick, any finite float | `step` | **Accumulates**: the current value is added once per effective tick, clamped by `pitch_slide_bounds` where authored |
| `VoiceTables::pitch_offset` | semitones, fractional, any finite float | `step`, `linear`, `catmull_rom` | Offset from `SoundProgram::base_pitch`, added to the arpeggio offset and the slide accumulator |
| `VoiceTables::pulse_width_delta` | duty per effective tick, any finite float | `step` | **Accumulates** once per effective tick, then clamps to `[0, 1]`, further narrowed by `pulse_width_delta_bounds` where authored |
| `VoiceTables::pulse_width` | normalized duty `[0, 1]` | any | Replaces `VoiceProgram::pulse_width`. Not allowed together with `pulse_width_delta` |
| `VoiceTables::gain` | linear multiplier `[0, 1]` | any | Replaces `VoiceProgram::gain` |
| `VoiceTables::gate` | boolean | `step` | ANDed with the instance gate. It can narrow the window that gate leaves open, never widen it |
| `FilterTables::cutoff` | hertz `[20, 20000]` | any | Replaces `FilterProgram::cutoff_hz` |
| `FilterTables::resonance` | dimensionless Q `[0.5, 20]` | any | Replaces `FilterProgram::resonance_q` |

`waveform` and `gate` values are stored as plain values and are never random. Every other table stores `ValueRange` values.

### Table evaluation

A table is evaluated at table time `t`, per [Time](#time), by these rules:

1. An **absent table** leaves its parameter at the base value for the whole sound. It is not equivalent to a table of zeros.
2. **Before the first segment starts**, on any pass, a present table also leaves its parameter at the base value. An accumulate table (`pitch_slide`, `pulse_width_delta`) adds nothing there instead, so on a later pass its accumulated value is kept, not reset.
3. **Inside a segment**, with `u = (t - start_subtick) / interval_subticks`, `k = floor(u)`, and `f = u - k`, where `v[i]` is the segment's value `i`, counting from 0:
   1. `step` yields value `k`.
   2. `linear` yields `v[k] + f * (v[k + 1] - v[k])`.
   3. `catmull_rom` yields the uniform Catmull-Rom spline through `v[k - 1]`, `v[k]`, `v[k + 1]`, and `v[k + 2]`. A neighbor outside the segment repeats the segment's own first or last value. Segments never read each other's values.
   4. `exponential` yields `v[k] * (v[k + 1] / v[k])^f`: equal ratios in equal times, a straight line in octaves for a cutoff and in decibels for a gain. Its midpoint is the geometric mean of `v[k]` and `v[k + 1]`. Every value of the segment is above zero, so the curve cannot reach zero: a fade to silence ends on a small value, such as `0.001` (-60 dB).
4. **Between segments**, from a segment's end until the next segment starts, the segment's last value holds.
5. **After the table end**, a table with `loops` false holds its last value. A table with `loops` true evaluates `t` at `loop_start_subtick + (t - loop_start_subtick) mod (end - loop_start_subtick)`. A loop start inside a segment is allowed, and the value may jump at the wrap.
6. A **pass** is one traversal of the table from its start, or after a wrap from `loop_start_subtick`, to its end. A **random value** is drawn once per pass: at the first block it contributes to in that pass. Every later block of the same pass that uses it, including as a Catmull-Rom neighbor, sees the same draw. Each new pass of a looping table redraws.
7. An interpolated value passes through the **same clamps** as a stepped one, so Catmull-Rom overshoot needs no further clamp. An interpolated value that is not finite gives the parameter its base value for that block.
8. Tables are **evaluated independently** and may differ in segment layout, length, and loop point. Nothing aligns them.
9. Table length **does not govern how long a sound lasts**. `GateProgram` does, and there is no sound-level loop or length concept.

### Gate-on edges

A *gate-on edge* is a block whose gate is open while it was closed in the block before. A table with a `restart` other than `never` goes back to table time 0 on each edge of the gate it names, and is evaluated at time 0 in the block of the edge itself.

- **A voice's gate** is open while the voice is active, the instance gate is open (held through `synthSetGate`, or before `release_subtick`), the voice's `gate` table is true, and its live `VoiceControl::gate` is true. It is the gate its envelope sees. A voice that becomes active with its gate open has an edge on its first block, where a restart changes nothing. The `gate` table is part of this gate, so it cannot restart itself; it is evaluated before the voice's other tables.
- **The instance gate**, for a filter table with `instance_gate_on`, is open while the instance gate is open and the onset has passed. An instance with no onset delay has its first edge on its first block, one with an onset delay at the onset. Voice gates do not restart such a table.
- **Any voice's gate**, for a filter table with `any_voice_gate_on`, has an edge in every block in which at least one voice's gate has one, whether or not that voice goes through the filter. Several voices' edges in one block restart the table once.
- **No edge without a closed block.** A gate that stays open, such as a legato note, gives no edge.
- **Before the first edge**, a restarting table runs from its usual time 0, as one that does not restart.
- **LFOs** restart on the same edges, with the same `TableRestart`. See [LFOs](#lfos).
- **A restart** goes to time 0, not to `loop_start_subtick`. It begins a new pass, so the table's random values draw anew, and the draws of each note are still a function of the seed. A restarting accumulate table (`pitch_slide`, `pulse_width_delta`) also starts again from its base value: 0 cents, or the voice's `pulse_width`. An accumulate table that does not restart keeps its accumulated value.
- **Applying only some blocks.** A consumer that applies only the last block due in a sub-block can skip a gate that is closed for only one effective tick. The tables then restart, but the envelope sees no edge.

### LFOs

An `Lfo` modulates one parameter on top of its table's value, or of its base value where the parameter has no table. A voice has at most one on each of its pitch, pulse width, and gain (`VoiceLfos`), and the filter one on its cutoff (`FilterLfos`). An `Lfo` with `enabled` false is ignored.

| Field | Unit | Range | Meaning |
| --- | --- | --- | --- |
| `shape` | none | one `LfoShape` enumerator | The waveform. See below |
| `hz` | hertz | positive and finite | The rate |
| `depth` | the target's, see below | finite; `[0, 1]` for the gain | The amount |
| `phase` | fraction of a cycle | `[0, 1)` | Where the cycle starts |
| `delay_subticks` | subticks of the LFO's time | `>= 0` | Time before the LFO starts. Its cycle starts at `phase` when the delay ends |
| `fade_in_subticks` | subticks | `>= 0` | Time after the delay over which the depth ramps linearly from 0 to `depth`. `0` starts at full depth |
| `restart` | `TableRestart` | `never` or `voice_gate_on` for a voice LFO; `never`, `instance_gate_on` or `any_voice_gate_on` for the filter's | When the LFO's time goes back to 0. See below |

A voice's LFOs count from the voice's start, as its tables do; the filter's from instance time 0, as the filter's tables do. Both start as far in as the tables when the instance starts with a table start offset.

An LFO whose `restart` is not `never` goes back to time 0 on each [gate-on edge](#gate-on-edges) it names, exactly as a table of the same target with that `restart`, and in the same block: its delay, fade-in, and cycle start over. Before the first edge it runs as one that does not restart. A `random` LFO draws anew on each restart, as a restarting table does, and the draws of each note are still a function of the seed.

Each shape is a value `s` from -1 to 1 over one cycle:

| `LfoShape` | Value |
| --- | --- |
| `sine` | Starts at 0 and rises |
| `triangle` | Starts at 0, is 1 at a quarter of the cycle and -1 at three quarters |
| `square` | 1 for the first half of the cycle, -1 for the second |
| `saw` | Rises from -1 to 1. A negative `depth` makes it fall |
| `random` | Sample and hold: one value per cycle, drawn uniformly from the instance's seed. Its draws do not change those of random table values |

How the LFO combines with its target, and the unit of `depth`, are fixed per target:

| Target | Combines | `depth` |
| --- | --- | --- |
| `VoiceLfos::pitch_offset` (vibrato) | `depth * s` semitones added to the pitch | semitones |
| `VoiceLfos::pulse_width` (PWM) | `depth * s` added to the pulse width, which is then clamped to `[0, 1]`. A `pulse_width_delta` table does not add the LFO up | duty |
| `VoiceLfos::gain` (tremolo) | The gain multiplied by `1 - depth * (s + 1) / 2`: it dips below its value by up to `depth` and never rises above it | `[0, 1]` |
| `FilterLfos::cutoff` (filter wobble) | The cutoff multiplied by `2^(depth * s)`. It applies on top of a live cutoff override too | octaves |

An LFO is sampled once per [effective tick](glossary.md#effective-tick), like a table, and its result is clamped and quantized like any parameter value. There is no audio-rate modulation. At a `tick_multiplier` of 1 the control rate is 50 Hz, so a fast LFO aliases. The phase comes from the time since the delay ended, so a rate that is not a whole number of ticks per cycle does not drift.

## What a sound program does not carry

| Value | Why it is elsewhere |
| --- | --- |
| A seed | Given per chip instance when it starts, so two instances of one program can differ |
| An onset or scheduling decision | When a sound starts is the consumer's, and never a property of the sound |
| The grit scale | A property of the synth, not of any one program |
| A sample rate | Given to `synthConfigure` |
| A frequency in hertz | Derived per tick; see [frequency](chip-instance.md#frequency) |
| A position or a bus | The chip instance is the unit of placement and routing, behind [the mixer stage](mixer.md) |

## Validation and preconditions

`synthStart` fails with `StartError::invalid_program` for:

1. `voices` empty, or longer than `max_voices_per_instance`.
2. A present `Table` with:
   - no segments or no values;
   - a segment with no values, a zero `interval_subticks`, or values outside `values`;
   - segment starts not strictly ascending, or a segment starting before the previous one ends;
   - an `interpolation_mode` that is not an enumerator;
   - `loops` true with `loop_start_subtick` at or after the table end.
3. A `linear`, `catmull_rom` or `exponential` segment on a table that does not allow that mode, per [Table values](#table-values).
4. An `exponential` segment with a value at or below zero: a fixed value, or the `min` of a random one. Values of the table's other segments are not affected.
5. A `step` segment of more than one value whose `interval_subticks * tick_multiplier` is below `subticks_per_base_tick`, since a value shorter than one effective tick could never be heard.
6. A `ValueRange` with a non-finite bound, with `min` above `max`, or whose width `max - min` is not finite.
7. A voice holding both a `pulse_width` and a `pulse_width_delta` table.
8. `grit.tick_multiplier` outside `[1, 16]`.
9. A `grit.bit_depths` entry outside `[1, 24]`.
10. A `ring_mod_source` or `hard_sync_source` outside `[0, voice_count - 1]`, or equal to its own voice's index.
11. A `pitch_slide_bounds` or `pulse_width_delta_bounds` with a non-finite bound, with a bound outside the field's own default range (`[0, 1]` for `pulse_width_delta_bounds`), or with `max` below `min` when both are present.
12. A `filter.key_tracking` with a non-finite `amount`, a `source` that is not an enumerator, or a `voice` source outside `[0, voice_count - 1]`.
13. A table whose `restart` its place does not allow, or that is not an enumerator. See `Table<Row>`.
14. An enabled `Lfo` with a `shape` that is not an enumerator, an `hz` that is not positive and finite, a `phase` outside `[0, 1)`, a `depth` that is not finite, a gain `depth` outside `[0, 1]`, or a `restart` its target does not allow, or that is not an enumerator.
15. A `pitch_glide_seconds` of the sound or of a voice outside `[0, pitch_glide_seconds_ceiling]`, NaN included.

**Every other range in the tables above is a precondition, not a check.** The library does not validate them, because a consumer's loader validates its authored content once already, and repeating that work on every start would duplicate it. A value outside a stated range still produces a defined result rather than undefined behavior: the emitted parameter block is clamped regardless of what the program held. A consumer that skips validation gets a wrong sound, never a crash.

## Lifetime

A sound program is **not copied** when an instance starts. The instance holds a pointer to it. Keep the program, and every array it points to, alive and unchanged until `synthRelease` for that instance, `synthConfigure`, or `synthDestroy`.

Replacing or reloading the source a program was built from has no effect on an instance already running against it. The next start picks up the new program; the running one finishes on the old one.

[^reSID-sustain]: In the reSID emulator's `envelope.h`, the decay/sustain state decrements the envelope counter whenever `envelope_counter != sustain_level[sustain]`, and the counter then stays at zero.
[^6581-datasheet]: MOS Technology, Inc., *6581 Sound Interface Device (SID)*, preliminary data sheet, Commodore Semiconductor Group, Norristown, PA, October 1982 (dated 10/82), 12 pages. Table 2, "Envelope Rates", page 5. A scan is in `6581.zip` in the Commodore chip documentation archive at zimmers.net: <https://www.zimmers.net/anonftp/pub/cbm/documents/chipdata/6581.zip>.
