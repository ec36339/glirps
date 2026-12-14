// Playing sounds in the tests, and measuring what they sound like.

import assert from 'node:assert/strict';

import { FakeContext } from './fake-audio.js';
import {
	Synth,
	type ControlAlignment,
	type CreateOptions,
	type SoundProgram,
	type StartOptions,
	type Voice,
} from '../lib/glirps.js';

export async function createSynth(options: { sampleRate?: number; quantumFrames?: number } = {},
	create: CreateOptions = {}) {
	const context = new FakeContext(options);
	// The tests measure the engine's timing and levels sample by sample, so the
	// output stage is off unless a test asks for it.
	const synth = await Synth.create(context.asAudioContext(), { outputStage: 'none', ...create });
	const warnings: string[] = [];
	synth.onError = (message) => warnings.push(message);
	return { context, synth, warnings };
}

export const timed = (voice: Voice = {}, releaseSubtick = 160): SoundProgram =>
	({ gate: { releaseSubtick }, voices: [voice] });
export const held = (voice: Voice = {}): SoundProgram => ({ gate: 'held', voices: [voice] });

export interface PlayOptions {
	readonly seconds?: number;
	readonly seed?: number | bigint;
	readonly sampleRate?: number;
	readonly quantumFrames?: number;
	readonly gritScale?: number;
	readonly controls?: StartOptions['controls'];
}

/** Plays one sound on a new synth and returns the first `seconds` of it. */
export async function play(program: SoundProgram, options: PlayOptions = {}) {
	const { seconds = 0.5, seed = 0, gritScale, controls = {} } = options;
	const { context, synth, warnings } = await createSynth(options);
	if (gritScale !== undefined) synth.setGritScale(gritScale);
	const sound = synth.start(await synth.loadProgram(program), { seed, controls });
	const samples = await context.render(seconds);
	assert.deepEqual(warnings, []);
	assert.notEqual(sound.result?.reason, 'rejected', String(sound.result?.message));
	synth.close();
	return { samples, sound };
}

export const peak = (samples: Float32Array) => samples.reduce((most, sample) => Math.max(most, Math.abs(sample)), 0);
export const rms = (samples: Float32Array) => Math.sqrt(samples.reduce((sum, s) => sum + s * s, 0) / samples.length);
export const between = (samples: Float32Array, from: number, to: number, rate = 48000) =>
	samples.subarray(Math.round(from * rate), Math.round(to * rate));
export const risingCrossings = (samples: Float32Array) =>
	samples.reduce((count, s, i) => count + (i > 0 && s > 0 && (samples[i - 1] as number) <= 0 ? 1 : 0), 0);
/** The first sample that is not silent, or -1. */
export const firstSound = (samples: Float32Array) => samples.findIndex((sample) => Math.abs(sample) > 1e-4);

// The engine's grid, as the tests expect it.

export const blockFrames = 64;
export const blockOf = (frame: number) => Math.floor(frame / blockFrames);
/** The first frame at or after `frame` that starts a block of the engine. */
export const nextBlock = (frame: number) => Math.ceil(frame / blockFrames) * blockFrames;

/**
 * The frames of a sound's effective ticks, as the engine places them, for a
 * sound started for frame `at` (a whole number) of a synth that rendered first
 * at time 0. Tick `i` is the sound's `i`th effective tick, from 0.
 */
export function effectiveTicks(alignment: ControlAlignment, sampleRate: number, multiplier: number, at: number) {
	const frame = (tick: number) => Math.floor((tick * sampleRate) / (50 * multiplier));
	switch (alignment) {
		case 'baseTick': {
			const first = Math.ceil((at * 50) / sampleRate) * multiplier;
			return (i: number) => frame(first + i);
		}
		case 'tick': {
			const first = Math.ceil((at * 50 * multiplier) / sampleRate);
			return (i: number) => frame(first + i);
		}
		case 'none': {
			const origin = nextBlock(at);
			return (i: number) => origin + frame(i);
		}
	}
}

/** The same for the sound's base ticks: tick `k` is its `k`th base tick, from 0. */
export function baseTicks(alignment: ControlAlignment, sampleRate: number, multiplier: number, at: number) {
	const ticks = effectiveTicks(alignment, sampleRate, multiplier, at);
	return (k: number) => ticks(k * multiplier);
}
