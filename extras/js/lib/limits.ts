// The numeric ranges and the defaults of the API.

import type { BitDepths, Envelope, Filter, GritProfile, KeyTracking, Pitch, Voice } from './program.js';

/** Both ends are included. */
export interface ValueRange {
	/** The lowest value in the range. */
	readonly min: number;
	/** The highest value in the range. */
	readonly max: number;
}

/**
 * The number of subticks in a base tick of 20 ms. Sound program times are in
 * subticks, so `2 * subticksPerBaseTick` is two base ticks.
 */
export const subticksPerBaseTick = 16;

/** The names in `limits`. */
export type LimitName =
	| 'voices' | 'semitone' | 'cents' | 'outputGain' | 'tickMultiplier' | 'bitDepth'
	| 'pulseWidth' | 'voiceGain' | 'attackSeconds' | 'decaySeconds' | 'sustainLevel'
	| 'releaseSeconds' | 'cutoffHz' | 'resonanceQ' | 'saturation' | 'keyTrackingAmount' | 'lfoHz'
	| 'lfoCutoffOctaves' | 'pitchGlideSeconds'
	| 'arpeggio' | 'pitchOffset' | 'pitchSlide' | 'pulseWidthDelta'
	| 'subtick' | 'releaseSubtick' | 'intervalSubticks' | 'segmentsPerTable' | 'valuesPerTable'
	| 'tick' | 'releaseTick' | 'intervalTicks'
	| 'scaleDegree' | 'scaleLength'
	| 'oversampling' | 'buses' | 'pitchCentsControl' | 'pulseWidthOffset' | 'gainMultiplier' | 'gritScale'
	| 'startPhase' | 'sendGain';

function frozen<T extends object>(object: T): T {
	for (const value of Object.values(object)) {
		if (value !== null && typeof value === 'object') frozen(value as object);
	}
	return Object.freeze(object);
}

type DeprecatedLimitName = 'tick' | 'releaseTick' | 'intervalTicks';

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
 * - `resonanceQ`: also the values of a resonance table, and the live resonance.
 * - `arpeggio`, `pitchOffset`, `pitchSlide`, and `pulseWidthDelta`: the values
 *   of the table of the same name.
 * - `pitchOffset`, `pulseWidthDelta`, and `voiceGain`: also the depth of the
 *   pitch, pulse width, and gain LFOs.
 * - `lfoHz` and `lfoCutoffOctaves`: the rate of an LFO, and the depth of the
 *   cutoff LFO.
 * - `pitchGlideSeconds`: of the sound and of a voice, in the program and as a
 *   live control.
 * - `subtick`: the time of a voice, a segment, or a loop, and the delay and
 *   fade-in of an LFO.
 * - `valuesPerTable`: counted over all segments of a table.
 * - `scaleLength`: the number of degrees in `scale`.
 * - `buses`: the number of output buses of a synth, and so one more than the
 *   highest `bus` of a sound.
 * - `pitchCentsControl`, `pulseWidthOffset`, `gainMultiplier`, and
 *   `gritScale`: the live pitch, pulse width, and gain controls, of the sound
 *   and of each of its voices, and the grit scale.
 * - `sendGain`: the level of a sound on its `StartOptions.sendBus`.
 *
 * `tick`, `releaseTick`, and `intervalTicks` are the same ranges in base ticks,
 * for the deprecated fields named in ticks.
 */
export const limits: Readonly<Record<Exclude<LimitName, DeprecatedLimitName>, ValueRange>> & {
	/** @deprecated Use `subtick`, in subticks. Removed in 1.0. */
	readonly tick: ValueRange;
	/** @deprecated Use `releaseSubtick`, in subticks. Removed in 1.0. */
	readonly releaseTick: ValueRange;
	/** @deprecated Use `intervalSubticks`, in subticks. Removed in 1.0. */
	readonly intervalTicks: ValueRange;
} = frozen({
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
	keyTrackingAmount: range(-2, 2),
	lfoHz: range(0.05, 20),
	lfoCutoffOctaves: range(-10, 10),
	pitchGlideSeconds: range(0, 10),
	arpeggio: range(-120, 120),
	pitchOffset: range(-120, 120),
	pitchSlide: range(-4800, 4800),
	pulseWidthDelta: range(-1, 1),
	subtick: range(0, 480000),
	releaseSubtick: range(1, 480000),
	intervalSubticks: range(1, 65535),
	tick: range(0, 30000),
	releaseTick: range(1 / 16, 30000),
	intervalTicks: range(1 / 16, 4095.9375),
	segmentsPerTable: range(1, 256),
	valuesPerTable: range(1, 1024),
	scaleDegree: range(0, 11),
	scaleLength: range(0, 12),
	oversampling: range(1, 16),
	buses: range(1, 16),
	pitchCentsControl: range(-4800, 4800),
	pulseWidthOffset: range(-1, 1),
	gainMultiplier: range(0, 4),
	gritScale: range(0, 1),
	startPhase: range(0, 1),
	sendGain: range(0, 1),
});

type VoiceDefaults = Required<Pick<Voice, 'waveform' | 'pulseWidth' | 'gain' | 'startSubtick' | 'startTick'
	| 'bypassFilter' | 'restartPhaseOnGate' | 'pitchGlideSeconds'>>;

/** See `defaults.voice` for why `startSubtick` is not enumerable. */
const voiceDefaults = Object.defineProperty(
	{ waveform: 'pulse' as const, pulseWidth: 0.5, gain: 1, startTick: 0, bypassFilter: false,
		restartPhaseOnGate: false, pitchGlideSeconds: 0 },
	'startSubtick', { value: 0, enumerable: false }) as VoiceDefaults;

/**
 * Defaults of optional program fields. Those of `formatVersion`, `scale`, and
 * the fields of tables are not included.
 */
export const defaults: {
	/** The defaults of `SoundProgram.basePitch`. */
	readonly basePitch: Required<Pitch>;
	/**
	 * The defaults of `SoundProgram.grit`, with every one of its `bitDepths`.
	 * The deprecated `enableSidSustainNoRise` is not included, so that a grit
	 * profile spread from these defaults is valid.
	 */
	readonly grit: Required<Omit<GritProfile, 'bitDepths' | 'enableSidSustainNoRise'>>
		& { readonly bitDepths: Required<BitDepths> };
	/** The defaults of `SoundProgram.filter`, apart from its tables, its key tracking, and its LFOs. */
	readonly filter: Required<Omit<Filter, 'tables' | 'keyTracking' | 'lfos'>>;
	/** The defaults of `Filter.keyTracking`, with those of its reference pitch. */
	readonly keyTracking: Required<Omit<KeyTracking, 'referencePitch'>> & { readonly referencePitch: Required<Pitch> };
	/** The default of `SoundProgram.outputGain`. */
	readonly outputGain: number;
	/** The default of `SoundProgram.pitchGlideSeconds`. */
	readonly pitchGlideSeconds: number;
	/**
	 * The defaults of a voice's fields, apart from its envelope.
	 *
	 * `startSubtick` is not enumerable until 1.0, when `startTick` is removed,
	 * so that a voice spread from these defaults has its start time under one
	 * name only, as before.
	 */
	readonly voice: VoiceDefaults;
	/** The defaults of `Voice.envelope`. */
	readonly envelope: Required<Envelope>;
} = frozen({
	basePitch: { semitone: 36, cents: 0 },
	grit: {
		tickMultiplier: 1,
		steppingMode: 'truncate' as const,
		bitDepths: { pitch: 16, pulseWidth: 12, cutoff: 11, resonance: 4, gain: 4 },
		enableSidAdsrDelayBug: false,
		enableSidDecayRate: false,
		raisedSustain: 'rise' as const,
		snapSustainChanges: false,
		releaseFromSustainLevel: false,
		enableSidRingMod: false,
	},
	filter: { modes: ['lowpass' as const], cutoffHz: 20000, resonanceQ: 0.707, saturation: 0 },
	keyTracking: { amount: 0, referencePitch: { semitone: 36, cents: 0 }, source: 'basePitch' as const },
	outputGain: 1,
	pitchGlideSeconds: 0,
	voice: voiceDefaults,
	envelope: { attackSeconds: 0.002, decaySeconds: 0.006, sustainLevel: 1, releaseSeconds: 0.006 },
});
