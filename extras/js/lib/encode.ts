// The flat form of a sound program that the engine reads; `native/Layout.hpp`
// describes it.

import type { CheckedBounds, CheckedProgram, CheckedTable, CheckedVoice } from './validate.js';

function encodeBounds({ min, max }: CheckedBounds): number[] {
	return [Number(min !== undefined), min ?? 0, Number(max !== undefined), max ?? 0];
}

function encodeVoice(voice: CheckedVoice): number[] {
	return [
		voice.waveform, voice.pulseWidth, voice.gain,
		voice.attackSeconds, voice.decaySeconds, voice.sustainLevel, voice.releaseSeconds,
		voice.startSubtick, voice.ringModSource, voice.hardSyncSource, Number(voice.bypassFilter),
		...encodeBounds(voice.pitchSlideBounds), ...encodeBounds(voice.pulseWidthDeltaBounds),
	];
}

function encodeTable(table: CheckedTable): number[] {
	return [
		table.target, table.voice, Number(table.loops), table.loopStartSubtick,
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
		grit.tickMultiplier, grit.steppingMode,
		grit.pitchBits, grit.pulseWidthBits, grit.cutoffBits, grit.resonanceBits, grit.gainBits,
		Number(grit.envelopeRateCounterDelay),
		filter.modes, filter.cutoffHz, filter.resonanceQ, filter.saturation,
		program.scale.length, ...program.scale,
		...program.voices.flatMap(encodeVoice),
		program.tables.length, ...program.tables.flatMap(encodeTable),
	]);
}
