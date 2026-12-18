# Chip Instance Manual

A *chip instance* is one playing sound. It is a small fixed group of voices with one filter and one output gain between them, named after the hardware it models, where the filter and master volume are per chip rather than per voice.

One sound effect playing is one chip instance. Playing the same effect three times at once is three instances, each with its own oscillator phases, envelope levels, filter state, and seed. Polyphony never comes from adding voices to an instance: the voice count is fixed for the instance's lifetime, taken from the sound it plays, and is at most four.

Every parameter named here is a field of a [sound program](sound-program.md), which is where its unit and range are stated.

## Structure

```
chip instance
├── each voice: oscillator (optional hard sync) ──► waveform ──► optional ring mod ──► envelope ──► voice gain
│        │
│        ▼   two sums: the filtered voices, and the voices that bypass the filter
├── shared filter, fed by the first sum: lowpass + bandpass + highpass + notch,
│                  summed over the selected set, with optional soft saturation
│        │
│        ▼   filter output + second sum
└── shared output gain ──► mono samples
```

## What an instance owns

An instance owns only its **sounding state**:

- Per voice: oscillator phase, noise state, envelope phase and level, and the current value of its gain.
- Shared: filter state and the current values of cutoff, resonance, and output gain.

It owns no table position and no tick rate. Those live on the [control side](glossary.md#control-side), which is why a chip instance can be rendered on a different thread from the one that decides what it plays. What reaches it is a stream of [parameter blocks](parameter-blocks.md), each carrying a complete set of values for one instant.

## Lifetime states

| State | What is true | What ends it |
| --- | --- | --- |
| **Started** | A pool slot is reserved, the program is attached, and a handle identifies the instance. Voices with no onset delay or `start_subtick` are gated on and render from their base values | The first effective tick |
| **Sounding** | Voices are gated on. Tables are evaluated, parameter blocks arrive, the envelopes run attack, decay, and sustain | The gate closing |
| **Releasing** | The gate has closed, every envelope is in release. Tables keep running and blocks keep arriving; a release is not a freeze | Every envelope reaching zero |
| **Complete** | Every active voice's envelope has finished. The instance produces silence and is ready to be reclaimed | The consumer releasing the slot |
| **Released** | The slot is back in the [instance pool](glossary.md#instance-pool), and `synthStart` can reuse it after the next `synthRender`. The handle that named this instance is now expired and is recognized as such rather than naming whatever occupies the slot next | Nothing |

An onset delay or `VoiceProgram::start_subtick` keeps a voice inactive: its gate is off and its tables are not evaluated. `synthRelease` is allowed in any state.

The *instance gate* is the one set by `GateProgram::release_subtick` or `synthSetGate`. `synthSetGate` has no effect on a one-shot instance, and an instance gate applies to every voice. Each voice also has a [per-voice gate](#per-voice-control), which `ControlParams` sets live. A voice sounds while its `gate` table, the instance gate, and its per-voice gate are all open.

Two details govern when **Complete** is reached:

1. A voice that never gated on counts as finished. Without that, a voice held inactive past its instance's release time would keep the instance alive forever.
2. `synthRender` marks an instance complete only after the instance gate has closed and every voice has finished. If a block with a gated-on voice was emitted, one must also have been applied. An instance that never gates a voice on completes without sounding.

A sound whose `GateProgram::release_subtick` is absent never reaches **Complete** on its own. Whatever triggered it must close the gate.

Completion follows the instance gate, not the voice gates. If the controls close every voice's per-voice gate while the instance gate stays open, every envelope releases and the instance falls silent, but it does not complete: it holds its slot until the instance gate closes or the consumer releases it.

Completion is reported for the whole instance. A voice that finishes ahead of the others does not return its voice slot to the pool: all of an instance's voice slots, like its instance slot, are freed together when the consumer releases it.

Starting a sound can fail when the pools are exhausted. The library never steals a slot from a running instance and never queues the request, so a consumer that has no slot or voice to spare simply drops the trigger.

## Voices

A voice is one oscillator, one envelope, and one gain. Four parameters describe what it emits, and all four can change every effective tick.

### Waveform

| Waveform | Character |
| --- | --- |
| `Waveform::triangle` | Odd harmonics falling as the square of their order. The softest of the four, and the usual carrier for ring modulation |
| `Waveform::sawtooth` | All harmonics falling as their order. The brightest tonal shape, and the best test signal for a filter sweep |
| `Waveform::pulse` | Rectangular, with harmonic content set by the pulse width |
| `Waveform::noise` | Pseudo-random, clocked by the voice's oscillator |

Waveform changes are immediate steps with no smoothing.

The noise register is clocked by the voice's own oscillator phase, so noise is pitched. Raising the pitch shifts the register faster and the noise gets brighter; lowering it gives a coarse rumble. The register shifts 16 times per oscillator cycle at every [oversampling factor](block-renderer.md). Where it shifts more than once between two generated samples, the output skips the values in between.

### Frequency

Frequency is the one value no sound program holds. It is assembled every tick from these contributions:

1. `SoundProgram::base_pitch`, as a note index plus cents.
2. Seeded pitch variation, when `SoundProgram::scale` is non-empty. The seed picks the reference entry or a neighbor, wrapping at the list ends. The offset is that entry minus the reference, in semitones. The reference is the entry 0, or the first entry if there is none.
3. The current `VoiceTables::arpeggio` value, in semitones.
4. The current `VoiceTables::pitch_offset` value, in fractional semitones.
5. The accumulated `VoiceTables::pitch_slide`, in cents.
6. The external `pitch_cents` of the instance, in cents, when the consumer supplies it (see [External per-tick control](#external-per-tick-control)).
7. The external `pitch_cents` of the voice, in cents, when the consumer supplies it (see [External per-tick control](#external-per-tick-control)).

The sum of the base note, variation, and arpeggio is clamped to the `Pitch::semitone` range before the cent offsets are added. The result is clamped to the range from zero to half the sample rate.

A voice at **zero frequency holds its phase and stops clocking its noise register**, but its envelope and gate are unaffected.

Pitch steps are never smoothed. An interpolated `pitch_offset` table is sampled once per effective tick, so its glide is heard as a fine staircase at the effective tick rate.

### Pulse width

Read only under `Waveform::pulse`, and ignored otherwise, though it always carries a value in range. It starts at `VoiceProgram::pulse_width` and is either replaced by a `VoiceTables::pulse_width` table or moved by an accumulating `VoiceTables::pulse_width_delta` table, never both.

- `0.5` is a square wave, hollow, odd harmonics only.
- Moving away from `0.5` in either direction thins the sound and adds even harmonics.
- `0.0` and `1.0` give a constant output, which is inaudible by itself. Sweeping a pulse width across the full range clicks at both ends.

### Gain and the envelope

A voice's level is its envelope multiplied by its gain. The envelope is the primary control; gain is for balancing voices against each other.

The envelope has the following phases:

- **`idle`:** silent and stationary, before the first gate on. Distinct from an attack that has only just started.
- **`attack`:** a **linear** rise to full level, after a gate on.
- **`decay`:** an **exponential** fall from full level to the sustain level.
- **`sustain`:** the level held at the sustain level for as long as the gate is on.
- **`rise`:** a **linear** rise to a sustain level that a [live change](#live-envelope-changes) raised.
- **`release`:** an **exponential** fall to zero, after a gate off.

#### Envelope timing

- `EnvelopeSpec::attack_seconds` is the time to reach 99% of full level, from silence. An attack from a higher level is shorter.
- `EnvelopeSpec::decay_seconds` is the time to come within 1% of `EnvelopeSpec::sustain_level`, or, with a [silent sustain level](#silent-sustain-levels), to reach 0.001 of full level. With `GritProfile::enable_sid_decay_rate`, the decay runs at a fixed rate instead: see [the SID decay rate](sound-program.md#the-sid-decay-rate).
- `EnvelopeSpec::release_seconds` is the time to fall from full level to 0.001 of it (-60 dB), where the voice counts as silent. A gate off in any phase releases from the current level at that rate, so from a lower level the release is shorter: from 0.5, about nine tenths of it. `GritProfile::release_from_sustain_level` measures it from the sustain level instead: see [the release rate](sound-program.md#the-release-rate).
- A rise runs at the attack rate.

#### Live envelope changes

The envelope's times and sustain level can change while it runs. A change keeps the phase and the level, and [`ControlParams`](#per-voice-control) makes it. A phase that has begun goes on at its new rate from where it is. By default, a change of the sustain level never makes the level jump:

- Lowered below the level, in the decay, sustain, or rise phase, the level decays to the new sustain, along the decay curve computed for it. From 1 to 0.25, it comes within 1% of it after `decay_seconds`.
- Raised, but still below the level, during the decay: the decay goes on and stops at the new level, as on the reference chip.
- Raised above the level, in the decay or the sustain phase: the level rises to the new sustain at the attack rate. With a short attack this is nearly a jump, but a ramped one. `GritProfile::raised_sustain` can instead hold the level or let it fall as on the reference chip.
- In the attack and the release, a changed sustain level has no effect until the decay.

`GritProfile::raised_sustain` and `GritProfile::snap_sustain_changes` are described in [live sustain changes](sound-program.md#live-sustain-changes).

The gate is **edge-triggered**: repeating the same gate value does nothing. Closing a gate that never opened leaves the voice idle rather than starting a release from silence.

Voice gain, cutoff, resonance, and output gain changes [ramp over one sub-block](parameter-blocks.md#applying-a-block).

#### Silent sustain levels

A sustain level of 0.001 or less, including 0, is silent. Every such level **counts as 0**:

- The decay falls to silence.
- A held note stays silent after the decay.
- Releasing the note during the attack or the decay releases it from its level then, as from any other sustain level.
- With `GritProfile::release_from_sustain_level`, releasing the note cuts it off, even during the attack or the decay, as before GLIRPS 0.3.

### Oscillator phase

Every voice's oscillator starts at its *start phase* when the instance starts, 0 unless `VoiceControl::start_phase` passed to `synthStart` gives another, as a fraction of a cycle from 0 to 1. The gate never touches the phase, as on the reference chip, so the notes of a sustained sound start wherever the phase has run to.

A voice whose `VoiceProgram::restart_phase_on_gate` is true restarts its phase at its start phase on every gate-on edge: the block that opens the voice's gate after it was closed, the same edge on which its envelope starts a new attack. Every note then starts alike, and voices doubled at one pitch start in step. The voice's `restart_phase_on_gate` [control](#per-voice-control) switches it while the sound plays. A restart is a jump in the waveform, which can click, as a hard restart on the reference chip does. It does not reset the noise register.

## Ring modulation

A voice whose `VoiceProgram::ring_mod_source` is set has its own output sample multiplied, every sample, by the **raw oscillator output** of the source voice. The source's envelope, its gain, and its own ring modulation are not part of that product.

The source voice can be set to gain 0.0 so it is silent in the mix while still modulating.

The sound depends on both waveforms and both frequencies:

| Ratio | Result |
| --- | --- |
| Unison, two triangles | An octave up |
| Simple, such as 2:1 or 3:2 | Sidebands stay near the harmonic series, so the result is still pitched, hollower than the carrier |
| Detuned by tens of cents | The difference tone drops to a few hertz and the result beats slowly |
| Inharmonic | Sum and difference tones sit off the harmonic series: bells, clangs, and metal |
| Triangle modulator below about 20 Hz | Tremolo at twice the modulator's rate |
| Noise modulator | The carrier's amplitude is scrambled per sample: pitched material turned into grit |

The modulation can be turned off and on again while the sound plays, with the voice's `ring_mod` [control](#per-voice-control). Off, the voice sounds as one without a source. The source stays named, so on brings the modulation back.

### The SID ring modulation

The multiply goes beyond the reference chip. With `GritProfile::enable_sid_ring_mod`, which is off by default, ring modulation works as on the chip instead. The chip's ring modulation replaces the top bit of a triangle with the exclusive or of the top bits of the voice's and the source's oscillators. So:

- A triangle carrier has its sign flipped while the source's oscillator is in the second half of its cycle. Only the source's oscillator phase counts: its waveform, its envelope and its gain do not. The result is the carrier multiplied by a square wave at the source's frequency.
- A carrier of any other waveform is not modulated, as on the chip.

The `ring_mod` control turns this modulation off and on, as it does the multiply. The grit scale does not affect the setting. A [block renderer](block-renderer.md) sets it with `blockRendererSetSidRingMod`.

## Hard sync

A voice whose `VoiceProgram::hard_sync_source` is set has its phase **reset every time the source oscillator completes a cycle**. The perceived pitch becomes the source's, while the timbre is set by the synced voice's own frequency.

Sweeping the synced voice's frequency upward while the source holds a fixed pitch is the classic result: a sweeping, tearing timbre at a constant pitch. As with ring modulation, the source is usually set to gain 0.0 so only the synced voice is heard.

The sync can be turned off and on again while the sound plays, with the voice's `hard_sync` [control](#per-voice-control). Off, the voice's phase runs free, and it goes on from the phase it has when the sync comes back.

## The shared filter

An instance has one filter. It sits after the voices are summed and before the output gain. Every voice goes through it unless the program [routes the voice around it](#filter-routing).

It is a state variable filter with four responses: lowpass, bandpass, highpass, and notch. The selected set is **summed**, not switched:

| Selection | Effect |
| --- | --- |
| One response | The ordinary case |
| Several | Their sum |
| None | The input passes through unfiltered |

Three parameters drive it:

- **Cutoff**, `FilterProgram::cutoff_hz` and the `FilterTables::cutoff` values that replace it.
- **Resonance**, `FilterProgram::resonance_q` and the `FilterTables::resonance` values that replace it. Self-oscillation is approached at the top of its range. High Q on a noise source turns noise into a pitch.
- **Saturation**, `FilterProgram::saturation`, soft saturation in the feedback path. **Fixed for the instance's whole life**: no parameter block carries it, so it cannot be automated by a table.

[Key tracking](sound-program.md#filterkeytracking) moves the cutoff with the pitch, where the program sets it. The cutoff is then clamped at run time to just under half the sample rate.

### Filter routing

By default, every voice goes through the filter. This is also so on a new or reset [block renderer](block-renderer.md). In a sound program, a voice bypasses the filter if its `VoiceProgram::bypass_filter` is true. The default is false. The voices that go through are summed and filtered together. The ones that bypass it are summed and added to the filter's output, ahead of the output gain. A filtered bass can so play under an unfiltered lead within one sound.

- Routing changes what reaches the output, not what the voice does. A voice that bypasses the filter still serves as a [ring modulation](#ring-modulation) or [hard sync](#hard-sync) source, and the other way round.
- With no filter response selected, every voice passes unfiltered, and routing makes no difference to the output.
- The filter's cutoff, resonance, saturation, and modes affect only the voices that go through it. If every voice bypasses it, they have no audible effect.
- A program cannot automate routing: it has no table, and every block of an instance carries the program's value unless the consumer [overrides it](#per-voice-control). Changing a block's value takes effect [immediately](parameter-blocks.md#applying-a-block), with no smoothing, so switching a sounding voice can click.

## Output gain and level

The shared output gain is applied last, after the filter.

**-12 dBFS** is the nominal peak of one voice at full amplitude, with every gain at 1.0 and no filter boost. Voices add without normalization and the filter can boost, so an instance can peak higher. `SoundProgram::output_gain` and every `VoiceProgram::gain` is a linear multiplier relative to that nominal, not a fraction of full scale.

Further level management belongs downstream in [the mixer stage](mixer.md).

## External per-tick control

An instance can be driven from game state rather than from its own tables. Pass `ControlParams` to `synthStart` for initial values, or to `synthUpdateControlParams` to change them. Either appears in the blocks from the next `synthEvaluateTick`. A `ControlFlag` bit in the struct's `flags` names which fields the call carries; an unflagged field keeps the instance's current value. A non-finite flagged value is ignored rather than stored.

These fields of the whole instance can be driven this way:

- **`pitch_cents`** is added to the instance's assembled pitch between the accumulated pitch slide and the grit stage, shifting every voice of the instance. This lets a charge level, for example, drive a rising or falling sweep without a table. A change [glides](#pitch-glide) over the sound's glide time.
- **`pitch_glide_seconds`** replaces the program's `SoundProgram::pitch_glide_seconds` until a reset, clamped to `[0, pitch_glide_seconds_ceiling]`.
- **`cutoff_hz`** overrides the shared filter's authored cutoff.
- **`resonance_q`** overrides the shared filter's authored resonance, clamped to its range like an authored value.
- **`filter_modes`** overrides the shared filter's authored responses. All four false passes the filtered voices through unfiltered, as for authored modes.
- **`gain_multiplier`** scales the shared output gain, letting a held cue follow a continuous gameplay quantity such as engine throttle. A flagged 1 leaves the level unchanged, 0 silences the instance without releasing its gate. The product is clamped to the block's gain range, which extends above 1.

  The product then passes through the [grit stage](parameter-blocks.md#the-grit-lattice) like an authored output gain, quantized to `GritProfile::bit_depths.gain`. Those bits model the 4-bit master volume register of the reference chip, and a volume fade on the chip steps the same way, so a fade written with `gain_multiplier` steps audibly although the control looks continuous. With the default profile, 4 bits truncated, the gain moves in 15 steps of 1/15 from 0 to 1: 0.97 plays as 0.933, and 0.05 as 0. For a smooth fade:

  - raise `GritProfile::bit_depths.gain`;
  - lower the grit scale with `synthSetGritScale`, to 0 for no quantization at all; or
  - fade each voice instead, with its `gain_multiplier`, which quantizes to the 8 bits of the chip's envelope, 255 steps, or with its `envelope.sustain_level`, which the envelope follows without steps.

An override replaces the authored value, or the current value of its table. The table keeps running underneath, so a reset returns to wherever the table has got to.

The `cutoff_hz` override applies after key tracking, so it also replaces a tracked cutoff. A flagged zero is a genuine override that clamps to the 1 Hz floor, not a signal to restore the authored value.

Each value persists until it is overwritten or reset, or the instance expires. `synthUpdateControlParams` applies to sustained and one-shot instances alike, and has no effect on an expired handle. No control restarts a table, and only a voice's `gate` can retrigger an envelope.

`synthUpdateControlParams`'s `reset_flags` names fields to instead restore to their authored state: `pitch_cents` to 0 (gliding there), `pitch_glide_seconds` to the program's, `cutoff_hz`, `resonance_q` and `filter_modes` to the shared filter's authored or table values (clearing the override), and `gain_multiplier` to 1. A field named in both `flags` and `reset_flags` in the same call resets; the `flags` value for that field is ignored. `synthStart` does not read `reset_flags`, since a freshly started instance already begins at the authored state it would restore. The values passed to `synthStart` also apply to the base block it renders from until the first evaluated block arrives.

### Per-voice control

`ControlParams::voices` holds one `VoiceControl` per voice: entry `i` applies to voice `i` of the program, and entries at or past its `voice_count` are ignored. Each entry has its own `flags` and `reset_flags`, with `VoiceControlFlag` bits, which work as those of the instance do.

Continuous values apply on top of the voice's evaluated value, so its tables and accumulators keep running underneath:

- **`pitch_cents`** is added to the voice's assembled pitch, on top of the instance's `pitch_cents`. Two voices of one sound can so be detuned or spread into an interval at run time. A change [glides](#pitch-glide) over the voice's glide time, which **`pitch_glide_seconds`** replaces until a reset.
- **`pulse_width`** is added to the voice's evaluated pulse width before the result is clamped. It never enters the `pulse_width_delta` accumulator, so a reset returns the accumulator's own value.
- **`gain_multiplier`** scales the voice's evaluated gain, including a `gain` table's value. A new value replaces the previous one, 1 leaves the level unchanged, and 0 silences the voice without releasing its gate. It stacks with the instance's `gain_multiplier`, which scales the output gain instead.

Discrete values override until reset:

- **`waveform`** replaces the authored waveform, or the current value of a `waveform` table. A value that is not a `Waveform` enumerator is ignored.
- **`bypass_filter`** replaces the voice's [filter routing](#filter-routing) either way. Switching a sounding voice can click.

The voice's gate is a control too:

- **`gate`** is ANDed with the instance gate and the voice's `gate` table, the same rule the instance gate follows. Where a voice has no `gate` table, it acts like the gate bit of the reference chip. False releases the voice's envelope, and true gates it on again with a new attack, as any gate edge does. It works on sustained and one-shot instances alike, and `synthStart` can start a voice with its gate closed. Opening it never makes a voice sound that the instance gate or the `gate` table holds closed. Closing every voice's gate while the instance gate stays open leaves a silent instance that holds its slot, as [described above](#lifetime-states).

The envelope can be changed live, without a retrigger:

- **`envelope`** is an `EnvelopeSpec`. Its members `attack_seconds`, `decay_seconds`, `sustain_level` and `release_seconds` each have their own flag, and replace the voice's authored values until a reset. They are clamped to the same ranges as authored ones, and a non-finite value is ignored. The envelope keeps its phase and level, so a voice in its attack goes on at the new rate. Raising the sustain level is explained in [gain and the envelope](#gain-and-the-envelope). A voice's envelope is changed from the first block after the call. Every block of that base tick carries all four values, see [parameter blocks](parameter-blocks.md).

The routing can be switched live, without a retrigger:

- **`ring_mod`** and **`hard_sync`** turn the voice's [ring modulation](#ring-modulation) and [hard sync](#hard-sync) on or off, against the source voice that the program names in `VoiceProgram::ring_mod_source` and `hard_sync_source`. A voice whose program names no source has nothing to turn on, so true has no effect. The sources themselves cannot be changed, only switched. A switch takes effect at once, with no smoothing, so it can click.

The [phase restart](#oscillator-phase) can be switched too:

- **`restart_phase_on_gate`** replaces `VoiceProgram::restart_phase_on_gate` until a reset.

Two values are read only by `synthStart`, and `synthUpdateControlParams` ignores them and cannot reset them:

- **`start_phase`** of a voice, its [start phase](#oscillator-phase).
- **`table_start_subticks`** of the instance, under `ControlFlag::table_start_subticks`, starts all its tables that far in, as if the sound had been playing that long: to stagger several instances of one program for a chorus or a flanger, for example. A restarting table keeps the offset for its first note only. Accumulate tables start from their base values all the same, and the start times of the voices, the release of the gate and the onset are not moved.

A reset restores `pitch_cents` and `pulse_width` to 0, `gain_multiplier` to 1, `gate`, `ring_mod` and `hard_sync` to true, and `waveform`, `bypass_filter`, `restart_phase_on_gate`, `pitch_glide_seconds` and the four envelope values to the program's values. Like the instance's values, all of them pass through the grit stage and the clamps.

### Pitch glide

Live controls take effect at the next base tick, so a pitch written from outside steps every 20 ms. A glide time smooths it the way a C64 player's portamento does, in software once per frame: a change of a live pitch is reached over the glide time, in equal steps in cents, one per [effective tick](glossary.md#effective-tick). A higher `tick_multiplier` therefore takes more, smaller steps over the same time. The last step lands on the new value exactly.

- The sound's `ControlParams::pitch_cents` glides over `SoundProgram::pitch_glide_seconds`, and each voice's `VoiceControl::pitch_cents` over its `VoiceProgram::pitch_glide_seconds`. The two glide apart and add up. The live `pitch_glide_seconds` controls replace either glide time until a reset.
- A glide time of 0, the default, changes the pitch in one step, as without a glide.
- The pitch given to `synthStart` applies at once. A reset of `pitch_cents` glides back to 0.
- A new value during a glide glides on from the pitch it has reached, and so does a new glide time: the rest of the glide takes the new time.
- The glide changes only the live pitch, not the pitch of tables or [LFOs](sound-program.md#lfos).

## Instance determinism

Everything random in an instance comes from the seed it was started with:

- The noise shift register's initial state.
- The [seeded pitch variation](#frequency).
- Every random table value, drawn once per pass through its table and redrawn on each new pass of a looping table, rather than once at the start.

Instances differ by seed only in these places. See [determinism](INDEX.md#determinism).
