// Playing sounds in the tests, and measuring what they sound like.

import assert from 'node:assert/strict';

import { FakeContext } from './fake-audio.js';
import { Synth, type CreateOptions, type SoundProgram, type StartOptions, type Voice } from '../lib/glirps.js';

export async function createSynth(options: { sampleRate?: number; quantumFrames?: number } = {},
	create: CreateOptions = {}) {
	const context = new FakeContext(options);
	const synth = await Synth.create(context.asAudioContext(), create);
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
