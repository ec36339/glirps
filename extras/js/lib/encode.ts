// The flat form of a sound program that the engine reads; `native/Layout.hpp`
// describes it.

import type { CheckedBounds, CheckedLfo, CheckedProgram, CheckedTable, CheckedVoice } from './validate.js';

function encodeBounds({ min, max }: CheckedBounds): number[] {
	return [Number(min !== undefined), min ?? 0, Number(max !== undefined), max ?? 0];
}

function encodeLfo(lfo: CheckedLfo): number[] {
	return [Number(lfo.enabled), lfo.shape, lfo.hz, lfo.depth, lfo.phase, lfo.delaySubticks, lfo.fadeInSubticks,
		lfo.restart];
}

function encodeVoice(voice: CheckedVoice): number[] {
	return [
		voice.waveform, voice.pulseWidth, voice.gain,
		voice.attackSeconds, voice.decaySeconds, voice.sustainLevel, voice.releaseSeconds,
		voice.startSubtick, voice.ringModSource, voice.hardSyncSource, Number(voice.bypassFilter),
		...encodeBounds(voice.pitchSlideBounds), ...encodeBounds(voice.pulseWidthDeltaBounds),
		Number(voice.restartPhaseOnGate),
		...encodeLfo(voice.pitchOffsetLfo), ...encodeLfo(voice.pulseWidthLfo), ...encodeLfo(voice.gainLfo),
		voice.pitchGlideSeconds,
	];
}

function encodeTable(table: CheckedTable): number[] {
	return [
		table.target, table.voice, Number(table.loops), table.loopStartSubtick, table.restart,
		table.segments.length, table.values.length,
		...table.segments.flatMap((segment) =>
			[segment.startSubtick, segment.valueCount, segment.intervalSubticks, segment.mode]),
		...table.values.flat(),
	];
}

/** @internal */
export function encodeProgram(program: CheckedProgram): Float64Array {
	const { grit, filter } = program;
	return Float64Array.from([
		program.voices.length, program.semitone, program.cents, program.releaseSubtick, program.outputGain,
		program.pitchGlideSeconds,
		grit.tickMultiplier, grit.steppingMode,
		grit.pitchBits, grit.pulseWidthBits, grit.cutoffBits, grit.resonanceBits, grit.gainBits,
		Number(grit.enableSidAdsrDelayBug), Number(grit.enableSidDecayRate), grit.raisedSustain,
		Number(grit.snapSustainChanges), Number(grit.releaseFromSustainLevel),
		Number(grit.enableSidRingMod),
		filter.modes, filter.cutoffHz, filter.resonanceQ, filter.saturation,
		filter.keyTracking.amount, filter.keyTracking.referenceSemitone, filter.keyTracking.referenceCents,
		filter.keyTracking.voice, ...encodeLfo(filter.cutoffLfo),
		program.scale.length, ...program.scale,
		...program.voices.flatMap(encodeVoice),
		program.tables.length, ...program.tables.flatMap(encodeTable),
	]);
}

/** One voice's live controls, checked. A value counts only if its bit is in `flags`. @internal */
export interface CheckedVoiceControls {
	readonly flags: number;
	readonly resetFlags: number;
	readonly pitchCents: number;
	readonly pulseWidth: number;
	readonly gainMultiplier: number;
	readonly waveform: number;
	readonly bypassFilter: boolean;
	readonly gate: boolean;
	readonly attackSeconds: number;
	readonly decaySeconds: number;
	readonly sustainLevel: number;
	readonly releaseSeconds: number;
	readonly ringMod: boolean;
	readonly hardSync: boolean;
	readonly restartPhaseOnGate: boolean;
	/** Read only when the sound starts. */
	readonly startPhase: number;
	readonly pitchGlideSeconds: number;
}

/** A sound's live controls, checked. A value counts only if its bit is in `flags`. @internal */
export interface CheckedControls {
	readonly flags: number;
	readonly resetFlags: number;
	readonly pitchCents: number;
	readonly cutoffHz: number;
	readonly gainMultiplier: number;
	readonly resonanceQ: number;
	readonly filterModes: number;
	readonly pitchGlideSeconds: number;
	/** At most one entry for each voice; a missing one changes nothing. */
	readonly voices: readonly (CheckedVoiceControls | undefined)[];
	/** Read only when the sound starts. */
	readonly tableStartSubticks: number;
	/** The flags of the controls that the engine's bus mixer reads. */
	readonly mixFlags: number;
	readonly mixResetFlags: number;
	readonly sendGain: number;
}

/** The number of voices that the controls address, as in `Layout.hpp`. */
const controlVoiceCount = 4;

/** @internal */
export function encodeControls(controls: CheckedControls): Float64Array {
	const voices = Array.from({ length: controlVoiceCount }, (_, i) => controls.voices[i]);
	return Float64Array.from([
		controls.flags, controls.resetFlags, controls.pitchCents, controls.cutoffHz, controls.gainMultiplier,
		controls.resonanceQ, controls.filterModes, controls.pitchGlideSeconds,
		...voices.flatMap((voice) => voice === undefined
			? [0, 0, 0, 0, 1, 0, 0, 1, 0, 0, 0, 0, 1, 1, 0, 0, 0]
			: [voice.flags, voice.resetFlags, voice.pitchCents, voice.pulseWidth, voice.gainMultiplier,
				voice.waveform, Number(voice.bypassFilter), Number(voice.gate),
				voice.attackSeconds, voice.decaySeconds, voice.sustainLevel, voice.releaseSeconds,
				Number(voice.ringMod), Number(voice.hardSync), Number(voice.restartPhaseOnGate), voice.startPhase,
				voice.pitchGlideSeconds]),
		controls.tableStartSubticks,
		controls.mixFlags, controls.mixResetFlags, controls.sendGain,
	]);
}
