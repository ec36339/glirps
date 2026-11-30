// The numeric ranges and the defaults of the API.

import type { BitDepths, Envelope, Filter, GritProfile, Pitch, Voice } from './program.js';

/** Both ends are included. */
export interface ValueRange {
	/** The lowest value in the range. */
	readonly min: number;
	/** The highest value in the range. */
	readonly max: number;
}

/** The names in `limits`. */
export type LimitName =
	| 'voices' | 'semitone' | 'cents' | 'outputGain' | 'tickMultiplier' | 'bitDepth'
	| 'pulseWidth' | 'voiceGain' | 'attackSeconds' | 'decaySeconds' | 'sustainLevel'
	| 'releaseSeconds' | 'cutoffHz' | 'resonanceQ' | 'saturation'
	| 'arpeggio' | 'pitchOffset' | 'pitchSlide' | 'pulseWidthDelta'
	| 'tick' | 'releaseTick' | 'intervalTicks' | 'segmentsPerTable' | 'valuesPerTable'
	| 'scaleDegree' | 'scaleLength'
	| 'oversampling' | 'pitchCentsControl' | 'gainMultiplier' | 'gritScale';

function frozen<T extends object>(object: T): T {
	for (const value of Object.values(object)) {
		if (value !== null && typeof value === 'object') frozen(value as object);
	}
	return Object.freeze(object);
}

const range = (min: number, max: number): ValueRange => ({ min, max });

/**
 * Every numeric range, for validation and for the controls of editors. Where a
 * name does not say what a range is for:
 *
 * - `voices`: the number of voices.
 * - `bitDepth`: each of the `BitDepths`.
 * - `pulseWidth`: also the values of a pulse width table, and the bounds of its
 *   delta.
 * - `voiceGain`: also the values of a gain table.
 * - `cutoffHz`: also the values of a cutoff table, and the live cutoff.
 * - `resonanceQ`: also the values of a resonance table.
 * - `arpeggio`, `pitchOffset`, `pitchSlide`, and `pulseWidthDelta`: the values
 *   of the table of the same name.
 * - `tick`: the time of a voice, a segment, or a loop.
 * - `valuesPerTable`: counted over all segments of a table.
 * - `scaleLength`: the number of degrees in `scale`.
 * - `pitchCentsControl`, `gainMultiplier`, and `gritScale`: the live pitch and
 *   gain controls, and the grit scale.
 */
export const limits: Readonly<Record<LimitName, ValueRange>> = frozen({
	voices: range(1, 4),
	semitone: range(0, 119),
	cents: range(-1200, 1200),
	outputGain: range(0, 1),
	tickMultiplier: range(1, 16),
	bitDepth: range(1, 24),
	pulseWidth: range(0, 1),
	voiceGain: range(0, 1),
	attackSeconds: range(0.002, 8),
	decaySeconds: range(0.006, 24),
	sustainLevel: range(0, 1),
	releaseSeconds: range(0.006, 24),
	cutoffHz: range(20, 20000),
	resonanceQ: range(0.5, 20),
	saturation: range(0, 1),
	arpeggio: range(-120, 120),
	pitchOffset: range(-120, 120),
	pitchSlide: range(-4800, 4800),
	pulseWidthDelta: range(-1, 1),
	tick: range(0, 30000),
	releaseTick: range(1 / 16, 30000),
	intervalTicks: range(1 / 16, 4095.9375),
	segmentsPerTable: range(1, 256),
	valuesPerTable: range(1, 1024),
	scaleDegree: range(0, 11),
	scaleLength: range(0, 12),
	oversampling: range(1, 16),
	pitchCentsControl: range(-4800, 4800),
	gainMultiplier: range(0, 4),
	gritScale: range(0, 1),
});

/**
 * Defaults of optional program fields. Those of `formatVersion`, `scale`, and
 * the fields of tables are not included.
 */
export const defaults: {
	/** The defaults of `SoundProgram.basePitch`. */
	readonly basePitch: Required<Pitch>;
	/** The defaults of `SoundProgram.grit`, with every one of its `bitDepths`. */
	readonly grit: Required<Omit<GritProfile, 'bitDepths'>> & { readonly bitDepths: Required<BitDepths> };
	/** The defaults of `SoundProgram.filter`, apart from its tables. */
	readonly filter: Required<Omit<Filter, 'tables'>>;
	/** The default of `SoundProgram.outputGain`. */
	readonly outputGain: number;
	/** The defaults of a voice's fields, apart from its envelope. */
	readonly voice: Required<Pick<Voice, 'waveform' | 'pulseWidth' | 'gain' | 'startTick' | 'bypassFilter'>>;
	/** The defaults of `Voice.envelope`. */
	readonly envelope: Required<Envelope>;
} = frozen({
	basePitch: { semitone: 36, cents: 0 },
	grit: {
		tickMultiplier: 1,
		steppingMode: 'truncate' as const,
		bitDepths: { pitch: 16, pulseWidth: 12, cutoff: 11, resonance: 4, gain: 4 },
	},
	filter: { modes: ['lowpass' as const], cutoffHz: 20000, resonanceQ: 0.707, saturation: 0 },
	outputGain: 1,
	voice: { waveform: 'pulse' as const, pulseWidth: 0.5, gain: 1, startTick: 0, bypassFilter: false },
	envelope: { attackSeconds: 0.002, decaySeconds: 0.006, sustainLevel: 1, releaseSeconds: 0.006 },
});
