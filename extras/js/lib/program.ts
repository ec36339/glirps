// Sound programs, as the JavaScript API takes them. The C++ documentation of
// `SoundProgram` describes how a synth plays one.

/** Every `Waveform`. */
export const waveforms = ['triangle', 'sawtooth', 'pulse', 'noise'] as const;
/** The waveform of a voice's oscillator. */
export type Waveform = (typeof waveforms)[number];

/** Every `FilterMode`. */
export const filterModes = ['lowpass', 'bandpass', 'highpass', 'notch'] as const;
/** One response of the filter. */
export type FilterMode = (typeof filterModes)[number];

/** Every `InterpolationMode`. */
export const interpolationModes = ['step', 'linear', 'catmullRom', 'exponential'] as const;
/**
 * How a table segment gets from one value to the next.
 *
 * `'exponential'` moves in equal ratios, a straight line in octaves for a
 * cutoff and in decibels for a gain. It is allowed on the tables `pulseWidth`,
 * `gain`, `cutoff`, and `resonance`, and every value of such a segment must be
 * above 0, including both ends of a random one. For a fade to silence, end on a
 * small value such as 0.001 (-60 dB).
 */
export type InterpolationMode = (typeof interpolationModes)[number];

/** Every `TableRestart`. */
export const tableRestarts = ['never', 'gateOn', 'instanceGateOn', 'anyVoiceGateOn'] as const;
/**
 * When a table's time goes back to 0. New in format version 4.
 *
 * - `'never'`: the table runs on, as before.
 * - `'gateOn'`: on every gate-on edge of the table's voice. For voice tables,
 *   apart from `gate`.
 * - `'instanceGateOn'`: on every gate-on edge of the sound's gate. For filter
 *   tables.
 * - `'anyVoiceGateOn'`: on every gate-on edge of any voice. For filter tables.
 */
export type TableRestart = (typeof tableRestarts)[number];

/** Every `LfoShape`. */
export const lfoShapes = ['sine', 'triangle', 'square', 'saw', 'random'] as const;
/**
 * The waveform of an LFO, from -1 to 1 over a cycle that starts at
 * `Lfo.phase`: `'sine'` starts at 0 and rises; `'triangle'` starts at 0, peaks
 * at a quarter of the cycle, and is lowest at three quarters; `'square'` is 1
 * for the first half and -1 for the second; `'saw'` rises from -1 to 1, or
 * falls with a negative depth; `'random'` holds one value for each cycle,
 * drawn from the sound's seed.
 */
export type LfoShape = (typeof lfoShapes)[number];

/** Every `SteppingMode`. */
export const steppingModes = ['truncate', 'round'] as const;
/** How the grit stage maps a value onto its steps. */
export type SteppingMode = (typeof steppingModes)[number];

/** Every `RaisedSustain`. */
export const raisedSustainModes = ['rise', 'hold', 'sidFall'] as const;
/**
 * How a voice treats a sustain level that `VoiceControls.sustainLevel` raises
 * above its level while it decays or sustains. `'rise'`: the level rises to it
 * at the attack rate. `'hold'`: the level stays where it is, and the raised
 * sustain applies from the next gate on. `'sidFall'`: as on the reference chip,
 * the level never meets it, but keeps falling to silence at the decay rate and
 * stays there until the next gate on.
 */
export type RaisedSustain = (typeof raisedSustainModes)[number];

/**
 * A sound. Every numeric range includes both ends.
 *
 * Fields named `...Subtick` or `...Subticks` are whole subticks, 1/16 of a
 * base tick of 20 ms, as in the C++ library. `subticksPerBaseTick` is 16.
 *
 * Each of them can also be given under its deprecated name in base ticks,
 * `...Tick` or `...Ticks`, as a multiple of 1/16, but not under both names.
 * The deprecated names are removed in 1.0.
 */
export interface SoundProgram {
	/**
	 * The version of this format, 1 to 4. Missing means 1. Version 2 adds
	 * `grit.enableSidAdsrDelayBug`, version 3 `grit.enableSidSustainNoRise`, and
	 * version 4 `grit.enableSidDecayRate`, `grit.raisedSustain`,
	 * `grit.snapSustainChanges`, `grit.releaseFromSustainLevel`,
	 * `grit.enableSidRingMod`, the interpolation mode `'exponential'`,
	 * `filter.keyTracking`, the `restart` of tables, `Segment.durationsSubticks`,
	 * `Voice.restartPhaseOnGate`, `Voice.lfos`, `Filter.lfos`, and the
	 * `pitchGlideSeconds` of the sound and of a voice. A program of any version
	 * is read the same way.
	 */
	readonly formatVersion?: 1 | 2 | 3 | 4;
	/** The pitch every voice starts from. */
	readonly basePitch?: Pitch;
	/**
	 * Degrees for the seeded variation of the pitch: up to 12 integers from 0
	 * to 11, in ascending order. Seeds need not reach all of them. Without
	 * them, the seed does not vary the pitch.
	 */
	readonly scale?: readonly number[];
	/** When the sound's gate closes. */
	readonly gate: Gate;
	/** How coarsely and how often the parameters are updated. */
	readonly grit?: GritProfile;
	/** The filter that the voices share. A voice can bypass it, see `Voice.bypassFilter`. */
	readonly filter?: Filter;
	/** The level of the whole sound, 0 to 1. Default 1. */
	readonly outputGain?: number;
	/**
	 * How long a change of the live `Controls.pitchCents` takes, 0 to 10
	 * seconds: the pitch moves to the new value in equal steps, one per
	 * effective tick. 0 changes it in one step. Default 0. New in format
	 * version 4.
	 */
	readonly pitchGlideSeconds?: number;
	/** 1 to 4 voices. */
	readonly voices: readonly Voice[];
}

/** A note index plus cents. */
export interface Pitch {
	/** Semitones above C-0, an integer from 0 to 119. Default 36 (C-3). */
	readonly semitone?: number;
	/** An integer from -1200 to 1200. Default 0. */
	readonly cents?: number;
}

/**
 * `'held'`: the gate stays on until `setGate(false)`.
 *
 * `releaseSubtick`: the gate closes at this time, counted from the start of the
 * sound, an integer from 1 to 480000.
 */
export type Gate =
	| 'held'
	| { readonly releaseSubtick: number; readonly releaseTick?: never }
	| {
		/**
		 * @deprecated Use `releaseSubtick`, in subticks: 16 times this value.
		 * Removed in 1.0.
		 */
		readonly releaseTick: number;
		readonly releaseSubtick?: never;
	};

/**
 * The lo-fi character of a sound: how coarsely its parameters are quantized,
 * and how often they are updated. `Synth.setGritScale` scales the
 * quantization.
 */
export interface GritProfile {
	/**
	 * How many times in each base tick of 20 ms the tables are evaluated and
	 * the parameters computed, an integer from 1 to 16. Default 1.
	 *
	 * See `Synth.info.maxCollisionFreeTickMultiplier` for the highest at which
	 * every update has a block of its own.
	 */
	readonly tickMultiplier?: number;
	/** Default `'truncate'`. */
	readonly steppingMode?: SteppingMode;
	/** The resolution of each parameter. */
	readonly bitDepths?: BitDepths;
	/**
	 * Whether the envelopes simulate the reference chip's ADSR delay bug: a
	 * gate on or off can hold a voice's level for up to about 33 ms, typically
	 * a new note after a slow release. The grit scale does not affect it. New
	 * in format version 2. Default false.
	 */
	readonly enableSidAdsrDelayBug?: boolean;
	/**
	 * Whether every decay runs at a fixed rate, as on the reference chip. The
	 * decay time is then the time from full level to silence, and a decay stops
	 * at the sustain level, so a decay to a high sustain level ends early. If
	 * false, the decay time is the time from the peak to the sustain level,
	 * whatever that level is. The grit scale does not affect it. New in format
	 * version 4. Default false.
	 */
	readonly enableSidDecayRate?: boolean;
	/**
	 * How a voice treats a sustain level that `VoiceControls.sustainLevel`
	 * raises above its level while it decays or sustains. The grit scale does
	 * not affect it. New in format version 4. Default `'rise'`.
	 */
	readonly raisedSustain?: RaisedSustain;
	/**
	 * Whether a live change of the sustain level takes effect at once, as before
	 * format version 4: the level jumps to a lowered sustain, and with
	 * `raisedSustain: 'rise'` to a raised one. If false, the level decays to a
	 * lowered sustain, and treats a raised one as `raisedSustain` says. The grit
	 * scale does not affect it. New in format version 4. Default false.
	 */
	readonly snapSustainChanges?: boolean;
	/**
	 * Whether the release time is measured from the sustain level, as before
	 * format version 4: a voice with a sustain level of 0 is then cut off at
	 * once when its gate closes. If false, the release time is the time from
	 * full level to silence, and a gate off in any phase releases from the
	 * current level at that rate, as on the reference chip. The grit scale does
	 * not affect it. New in format version 4. Default false.
	 */
	readonly releaseFromSustainLevel?: boolean;
	/**
	 * Deprecated: `true` is `raisedSustain: 'sidFall'`, and `false` is
	 * `raisedSustain: 'rise'`. A program cannot have both. New in format
	 * version 3; to be removed in 1.0.
	 */
	readonly enableSidSustainNoRise?: boolean;
	/**
	 * Whether ring modulation works as on the reference chip. If true, a
	 * triangle carrier has its sign flipped while the oscillator of its
	 * `Voice.ringModSource` is in the second half of its cycle, whatever that
	 * voice's waveform, and a carrier of any other waveform is not modulated.
	 * If false, the carrier is multiplied by the source's output. The grit
	 * scale does not affect it. New in format version 4. Default false.
	 */
	readonly enableSidRingMod?: boolean;
}

/** Quantization resolutions in bits, integers from 1 to 24. */
export interface BitDepths {
	/** A voice's frequency. Default 16. */
	readonly pitch?: number;
	/** A voice's pulse width. Default 12. */
	readonly pulseWidth?: number;
	/** The filter's cutoff. Default 11. */
	readonly cutoff?: number;
	/** The filter's resonance. Default 4. */
	readonly resonance?: number;
	/** `outputGain` only, not the gain of a voice. Default 4. */
	readonly gain?: number;
}

/** One oscillator with its own envelope and gain. */
export interface Voice {
	/** Default `'pulse'`. */
	readonly waveform?: Waveform;
	/** The duty cycle of the pulse waveform, 0 to 1. Default 0.5. */
	readonly pulseWidth?: number;
	/** 0 to 1. Default 1. */
	readonly gain?: number;
	/** The voice's amplitude envelope. */
	readonly envelope?: Envelope;
	/** Changes the voice's parameters over time. */
	readonly tables?: VoiceTables;
	/** Low-frequency oscillators on the voice's parameters, on top of its tables. New in format version 4. */
	readonly lfos?: VoiceLfos;
	/**
	 * When the voice starts, counted from the start of the sound, an integer
	 * from 0 to 480000. Its tables count from this time. Default 0.
	 */
	readonly startSubtick?: number;
	/**
	 * @deprecated Use `startSubtick`, in subticks: 16 times this value. Removed
	 * in 1.0.
	 */
	readonly startTick?: number;
	/** Ring modulation: the index of another voice. */
	readonly ringModSource?: number;
	/** Hard sync: the index of another voice. */
	readonly hardSyncSource?: number;
	/**
	 * Whether the voice bypasses the filter. If true, it is added to the
	 * filter's output. Default false.
	 */
	readonly bypassFilter?: boolean;
	/**
	 * Whether the voice's oscillator starts again at its start phase each time
	 * the voice's gate opens, so that every note, and every voice doubled with
	 * it, starts alike. The start phase is 0 unless `StartOptions.startPhases`
	 * gives one. Default false: the phase runs on, as on the reference chip. New
	 * in format version 4.
	 */
	readonly restartPhaseOnGate?: boolean;
	/**
	 * How long a change of the voice's live `VoiceControls.pitchCents` takes, 0
	 * to 10 seconds, as `SoundProgram.pitchGlideSeconds` does for the sound's.
	 * Default 0. New in format version 4.
	 */
	readonly pitchGlideSeconds?: number;
}

/** An amplitude envelope. */
export interface Envelope {
	/** The time to rise to 99% of full level, 0.002 to 8. Default 0.002. */
	readonly attackSeconds?: number;
	/**
	 * The time to fall to within 1% of the sustain level, 0.006 to 24. With a
	 * sustain level that counts as 0, the time to fall to 0.001 of full level
	 * (-60 dB). Default 0.006.
	 */
	readonly decaySeconds?: number;
	/**
	 * The level held while the gate stays on, 0 to 1. A level of 0.001 (-60 dB)
	 * or less is silent and counts as 0. Default 1.
	 */
	readonly sustainLevel?: number;
	/**
	 * How fast the level falls after the gate closes: the time from the sustain
	 * level to silence, 0.006 to 24. From a higher level, it takes longer. With
	 * a sustain level that counts as 0, the release is immediate. Default 0.006.
	 */
	readonly releaseSeconds?: number;
}

/** The filter that the voices of a sound share, except those that bypass it. */
export interface Filter {
	/** The responses added to the output. Empty: unfiltered. Default `['lowpass']`. */
	readonly modes?: readonly FilterMode[];
	/** 20 to 20000. Default 20000. */
	readonly cutoffHz?: number;
	/** The resonance as a Q factor, 0.5 to 20. Default 0.707. */
	readonly resonanceQ?: number;
	/** The drive into the filter's saturation, 0 to 1. Default 0. */
	readonly saturation?: number;
	/** Changes the filter's parameters over time. */
	readonly tables?: FilterTables;
	/** Moves the cutoff with the pitch. New in format version 4. Default: off. */
	readonly keyTracking?: KeyTracking;
	/** A low-frequency oscillator on the cutoff, on top of its table. New in format version 4. */
	readonly lfos?: FilterLfos;
}

/**
 * Moves the filter's cutoff with the pitch, once per effective tick and before
 * the grit stage. It scales the cutoff that `Filter.cutoffHz` or the cutoff
 * table gives. The live `Controls.cutoffHz` replaces the tracked cutoff.
 */
export interface KeyTracking {
	/**
	 * Octaves the cutoff moves per octave of pitch, -2 to 2: 1 follows the
	 * pitch, 0.5 moves half as far, and a negative amount darkens as the pitch
	 * rises. Default 0, which is off.
	 */
	readonly amount?: number;
	/** The pitch at which the cutoff is the authored one. Default C-3: semitone 36, cents 0. */
	readonly referencePitch?: Pitch;
	/**
	 * The pitch the cutoff follows. Default `'basePitch'`.
	 *
	 * - `'basePitch'`: the sound's base pitch, with the variation of its seed and
	 *   its live `Controls.pitchCents`.
	 * - `{ voice }`: the current pitch of the voice with this index, with its
	 *   `arpeggio`, `pitchSlide`, and `pitchOffset` tables and the live pitch of
	 *   the sound and of the voice.
	 */
	readonly source?: 'basePitch' | { readonly voice: number };
}

/**
 * A low-frequency oscillator. It is applied on top of its parameter's table,
 * or of the base value where there is no table, once per effective tick, and
 * then clamped and quantized like the parameter. At a tick multiplier of 1
 * that is 50 times a second, so a fast LFO aliases. How it combines with the
 * parameter, and the unit of `depth`, depend on the parameter: see `VoiceLfos`
 * and `FilterLfos`.
 */
export interface Lfo {
	/** Default `'sine'`. */
	readonly shape?: LfoShape;
	/** The rate in hertz, 0.05 to 20. */
	readonly hz: number;
	/** The amount, in the unit and range of the parameter. */
	readonly depth: number;
	/** Where in its cycle the LFO starts, from 0 up to but not including 1. Default 0. */
	readonly phase?: number;
	/**
	 * How long the LFO waits before it starts, an integer from 0 to 480000.
	 * The cycle starts at `phase` when the wait ends. Default 0.
	 */
	readonly delaySubticks?: number;
	/**
	 * How long the depth then takes to rise from 0 to `depth`, an integer from 0
	 * to 480000. Default 0, full depth at once.
	 */
	readonly fadeInSubticks?: number;
	/**
	 * When the LFO's time goes back to 0, so that its wait, its fade-in, and its
	 * cycle start over: on the same gate-on edges as a table of its parameter
	 * with this `restart`, and in the same tick. A voice's LFO takes `'never'` or
	 * `'gateOn'`, the filter's `'never'`, `'instanceGateOn'`, or
	 * `'anyVoiceGateOn'`. A `'random'` LFO draws anew on each restart. The first
	 * note starts where an LFO that never restarts would. Default `'never'`.
	 */
	readonly restart?: TableRestart;
}

/**
 * The LFOs of a voice. They count from the start of the voice, as its tables
 * do, or from its last gate on for an LFO that restarts on it.
 */
export interface VoiceLfos {
	/** Vibrato: semitones added to the pitch. `depth` from -120 to 120 semitones. */
	readonly pitchOffset?: Lfo;
	/** Pulse width modulation: added to the pulse width, which then stays within 0 to 1. `depth` from -1 to 1. */
	readonly pulseWidth?: Lfo;
	/**
	 * Tremolo: the gain dips below its value by up to `depth`, and never rises
	 * above it. `depth` from 0 to 1.
	 */
	readonly gain?: Lfo;
}

/**
 * The LFO of the filter. It counts from the start of the sound, as the filter's
 * tables do, or from the last gate on it restarts on.
 */
export interface FilterLfos {
	/**
	 * Filter wobble: multiplies the cutoff by 2 to the power of `depth` times
	 * the LFO's value. `depth` in octaves, from -10 to 10. It also moves a live
	 * `Controls.cutoffHz`.
	 */
	readonly cutoff?: Lfo;
}

/**
 * A random value: drawn uniformly from the sound's seed, once for each pass of
 * its table.
 */
export type RandomRange = readonly [min: number, max: number];

/** A number in a table: fixed or random. */
export type NumberValue = number | RandomRange;

/** A run of values at a regular interval, or held for durations of their own. */
export interface Segment<V, M extends InterpolationMode = InterpolationMode> {
	/** When the first value starts, in table time, an integer from 0 to 480000. Default 0. */
	readonly startSubtick?: number;
	/**
	 * @deprecated Use `startSubtick`, in subticks: 16 times this value. Removed
	 * in 1.0.
	 */
	readonly startTick?: number;
	/** 1 to 1024 values, and no more than that in the whole table. */
	readonly values: readonly V[];
	/**
	 * The time between values, an integer from 1 to 65535. Default 16, one base
	 * tick. In a segment of several values with the mode `'step'`, each value
	 * must last at least one effective tick, which is `16 / tickMultiplier`
	 * subticks.
	 */
	readonly intervalSubticks?: number;
	/**
	 * @deprecated Use `intervalSubticks`, in subticks: 16 times this value.
	 * Removed in 1.0.
	 */
	readonly intervalTicks?: number;
	/**
	 * How long each value holds, one integer from 1 to 65535 for each value, in
	 * place of `intervalSubticks`. Only in a segment with the mode `'step'`. In a
	 * segment of several values, each must last at least one effective tick, as
	 * `intervalSubticks` must. The segment ends after the sum of its durations.
	 */
	readonly durationsSubticks?: readonly number[];
	/** Default `'step'`. */
	readonly mode?: M;
}

/**
 * Values over time: either one segment written directly, or a list of 1 to 256
 * segments that follow each other without overlapping.
 *
 * - One segment is written with the fields of `Segment`: `startSubtick`,
 *   `values`, `intervalSubticks` or `durationsSubticks`, and `mode`.
 * - A list of segments is written as `segments`, without those fields.
 * - `loop` repeats the table: `true` from table time 0, which repeats any time
 *   before the first segment too, and `{ fromSubtick }` from that time, which
 *   must be before the table's end.
 *
 * Before the first segment starts, the parameter keeps its base value, and an
 * accumulating table adds nothing. After the last one ends, its last value
 * stays, unless the table loops.
 *
 * `restart` sends the table's time back to 0 on a gate-on edge: a gate that
 * opens in one effective tick after being closed in the one before. Before the
 * first such edge, the table runs as without it. A restart goes to time 0, not
 * to the loop's start, draws random values anew, and starts an accumulating
 * table again from its base value.
 */
export type Table<V, M extends InterpolationMode = InterpolationMode> = (
	| (Segment<V, M> & { readonly segments?: never })
	| {
		readonly segments: readonly Segment<V, M>[];
		readonly startSubtick?: never;
		readonly startTick?: never;
		readonly values?: never;
		readonly intervalSubticks?: never;
		readonly intervalTicks?: never;
		readonly durationsSubticks?: never;
		readonly mode?: never;
	}
) & {
	/**
	 * Repeats the table: from table time 0, or from `fromSubtick`, an integer
	 * from 0 to 480000, which must be before the table's end.
	 */
	readonly loop?: boolean | Loop;
	/**
	 * When the table's time goes back to 0. Default `'never'`. Which values a
	 * table may take depends on where it is; see `TableRestart`.
	 */
	readonly restart?: TableRestart;
};

/** Where a table repeats from. */
export type Loop =
	| { readonly fromSubtick: number; readonly fromTick?: never }
	| {
		/**
		 * @deprecated Use `fromSubtick`, in subticks: 16 times this value.
		 * Removed in 1.0.
		 */
		readonly fromTick: number;
		readonly fromSubtick?: never;
	};

/** The tables of one voice. A table replaces a base value or changes it over time. */
export interface VoiceTables {
	/** Replaces the voice's waveform. */
	readonly waveform?: Table<Waveform, 'step'>;
	/** Whole semitones added to the base pitch, -120 to 120. */
	readonly arpeggio?: Table<NumberValue, 'step'>;
	/** Cents added to the pitch once per effective tick, adding up, -4800 to 4800. */
	readonly pitchSlide?: Table<NumberValue, 'step'>;
	/** Limits the cents that `pitchSlide` adds up to. */
	readonly pitchSlideBounds?: Bounds;
	/** Semitones added to the base pitch, -120 to 120. */
	readonly pitchOffset?: Table<NumberValue>;
	/**
	 * Added to the pulse width once per effective tick, adding up, -1 to 1. Not
	 * together with `pulseWidth`.
	 */
	readonly pulseWidthDelta?: Table<NumberValue, 'step'>;
	/** Limits the pulse width that `pulseWidthDelta` leads to, within 0 to 1. */
	readonly pulseWidthDeltaBounds?: Bounds;
	/** Replaces the pulse width, 0 to 1. */
	readonly pulseWidth?: Table<NumberValue>;
	/** Replaces the voice's gain, 0 to 1. */
	readonly gain?: Table<NumberValue>;
	/**
	 * While false, the voice's gate is closed even if the sound's gate is open.
	 * As part of the gate whose edge restarts the other tables, it never
	 * restarts itself: its `restart` can only be `'never'`.
	 */
	readonly gate?: Table<boolean, 'step'>;
}

/** The tables of the filter, which count from the start of the sound unless they restart. */
export interface FilterTables {
	/** Replaces the cutoff, 20 to 20000 Hz. */
	readonly cutoff?: Table<NumberValue>;
	/** Replaces the resonance, 0.5 to 20. */
	readonly resonance?: Table<NumberValue>;
}

/** The limits of a value that adds up. Each is optional. */
export interface Bounds {
	/** The lowest value. */
	readonly min?: number;
	/** The highest value. */
	readonly max?: number;
}

/** One thing that is wrong with a sound program. */
export interface ValidationError {
	/** For example `voices[0].envelope.attackSeconds`. Empty for the program itself. */
	readonly path: string;
	/** For example `must be from 0.002 to 8`. */
	readonly message: string;
}

/** A sound program was rejected. */
export class ProgramError extends Error {
	/** What is wrong with the program. Some errors can hide others. */
	readonly errors: readonly ValidationError[];

	constructor(errors: readonly ValidationError[]) {
		super(`invalid sound program: ${errors.map(({ path, message }) => `${path || 'program'} ${message}`).join('; ')}`);
		this.name = 'ProgramError';
		this.errors = errors;
	}
}
