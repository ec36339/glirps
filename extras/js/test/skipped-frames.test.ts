// Frames that the browser skips without calling `process`, or gives twice
// (#132). The worklet counts the frames that the engine renders, and moves its
// origin by any difference from the context's frames, so that a synth renders
// after a skip what it would have rendered without one.

import assert from 'node:assert/strict';
import { describe, test } from 'node:test';

import { createSynth, exact, held, peak } from './play.js';
import type { ControlAlignment, DebugStats, EndResult } from '../lib/glirps.js';

const sampleRate = 48000;
const alignments: readonly ControlAlignment[] = ['baseTick', 'tick', 'none'];
const square = held({ waveform: 'pulse', pulseWidth: 0.5 });

/** The index of the last sample that is not silent, or -1. */
function lastSound(samples: Float32Array): number {
	let i = samples.length - 1;
	while (i >= 0 && Math.abs(samples[i] as number) <= 1e-4) --i;
	return i;
}

/** The first frame at which two outputs differ, or -1. */
function firstDifference(a: Float32Array, b: Float32Array): number {
	if (a.length !== b.length) return Math.min(a.length, b.length);
	return a.findIndex((sample, i) => sample !== b[i]);
}

interface Played {
	/** The output from the skip on. */
	readonly samples: Float32Array;
	readonly reasons: readonly (EndResult['reason'] | undefined)[];
	readonly stats: DebugStats;
}

/**
 * Renders 0.1 s, skips `skip` frames, and then plays 40 short held notes from
 * 0.05 s on, each 20 ms long and 30 ms after the one before. Many of them wait
 * for their start at once, so a start that is held too long takes slots that
 * the later notes need. A note shorter than any skip would be silent if its
 * gate change parted from its start. Skips `before` frames before the first
 * render.
 */
async function play(controlAlignment: ControlAlignment, quantumFrames: number, skip: number, before = 0):
	Promise<Played> {
	const { context, synth, warnings } = await createSynth({ sampleRate, quantumFrames },
		{ controlAlignment, ...exact });
	synth.setGritScale(0);
	const program = await synth.loadProgram(square);
	context.skip(before);
	await context.render(0.1);
	context.skip(skip);
	const base = context.currentTime + 0.05;
	const sounds = Array.from({ length: 40 }, (_, i) => {
		const sound = synth.start(program, { at: base + i * 0.03 });
		sound.setGate(false, { at: base + i * 0.03 + 0.02 });
		return sound;
	});
	const samples = await context.render(1.6);
	const stats = await synth.debugStats();
	assert.deepEqual(warnings, []);
	synth.close();
	return { samples, reasons: sounds.map((sound) => sound.result?.reason), stats };
}

describe('frames the browser skips', () => {
	for (const controlAlignment of alignments) {
		// 100 frames is not a whole number of sub-blocks, so a sub-block spans the skip.
		for (const quantumFrames of [128, 100]) {
			describe(`with the alignment ${controlAlignment} and quanta of ${quantumFrames} frames`, () => {
				let reference: Played;
				test('the reference plays every note', async () => {
					reference = await play(controlAlignment, quantumFrames, 0);
					assert.deepEqual(reference.reasons, Array<string>(40).fill('completed'));
					assert.equal(reference.stats.skipped, 0);
					assert.ok(peak(reference.samples) > 0.1);
				});

				// 24000 frames is a whole number of base ticks at 48 kHz, 24333 is not,
				// and -128 gives one quantum twice.
				for (const skip of [24000, 24333, -128]) {
					test(`a skip of ${skip} frames does not change what is heard after it`, async () => {
						const played = await play(controlAlignment, quantumFrames, skip);
						assert.deepEqual(played.reasons, reference.reasons);
						assert.equal(firstDifference(played.samples, reference.samples), -1, 'the first frame that differs');
						assert.equal(played.stats.skipped, skip);
						assert.equal(played.stats.late, 0);
					});
				}

				test('frames skipped before the first render do not count', async () => {
					const played = await play(controlAlignment, quantumFrames, 0, 24000);
					assert.equal(played.stats.skipped, 0);
					assert.equal(firstDifference(played.samples, reference.samples), -1, 'the first frame that differs');
				});
			});
		}
	}

	test('a sound playing across a skip still ends at its time', async () => {
		const off = 1;
		const ends: number[] = [];
		for (const skip of [0, 24000]) {
			const { context, synth, warnings } = await createSynth({ sampleRate }, exact);
			synth.setGritScale(0);
			const sound = synth.start(await synth.loadProgram(square), { at: 0.15 });
			sound.setGate(false, { at: off });
			await context.render(0.3);
			context.skip(skip);
			const from = context.frame;
			const samples = await context.render(1.5);
			assert.deepEqual(warnings, []);
			assert.equal(sound.result?.reason, 'completed');
			ends.push(from + lastSound(samples));
			synth.close();
		}
		// The skip leaves less of the note to hear, but not a later end.
		assert.equal(ends[1], ends[0]);
		assert.ok(Math.abs((ends[0] as number) / sampleRate - off) < 0.03, `ends at ${ends[0]}`);
	});
});
