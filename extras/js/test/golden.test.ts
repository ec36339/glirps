// That a synth with one bus renders exactly what it did before buses existed.
// The hashes were recorded from the build before the engine had buses. A change
// of them is a change of the sound: do not update them for a feature. The output
// stage came later, so these cases render without it, except the last, which
// was recorded when the stage was added.

import assert from 'node:assert/strict';
import { createHash } from 'node:crypto';
import { describe, test } from 'node:test';

import { createSynth } from './play.js';
import type { OutputStage, SoundProgram } from '../lib/glirps.js';

interface Case {
	readonly name: string;
	/** The sounds that start together, each with its program and seed. */
	readonly sounds: readonly { readonly program: SoundProgram; readonly seed: number; readonly at?: number }[];
	readonly seconds: number;
	/** The output stage; `'none'`, as before the stage existed, unless a case names it. */
	readonly outputStage?: OutputStage;
	readonly sha256: string;
}

const pulse: SoundProgram = { gate: { releaseSubtick: 160 }, voices: [{ waveform: 'pulse', pulseWidth: 0.3 }] };
const chord: SoundProgram = {
	gate: { releaseSubtick: 200 },
	basePitch: { semitone: 40 },
	filter: { modes: ['lowpass'], cutoffHz: 1800, resonanceQ: 4 },
	voices: [
		{ waveform: 'sawtooth' },
		{ waveform: 'triangle', gain: 0.6, tables: { arpeggio: { values: [0, 4, 7], intervalSubticks: 32 } } },
		{ waveform: 'pulse', pulseWidth: 0.2, gain: 0.5 },
	],
};
const noise: SoundProgram = {
	gate: { releaseSubtick: 120 },
	voices: [{ waveform: 'noise' }],
	filter: { modes: ['highpass'], cutoffHz: 3000 },
};
const gritty: SoundProgram = {
	gate: { releaseSubtick: 240 },
	grit: { tickMultiplier: 2, bitDepths: { pitch: 8 } },
	voices: [{ waveform: 'sawtooth', envelope: { attackSeconds: 0.05, releaseSeconds: 0.2 } }],
};

// Print them again with GLIRPS_PRINT_GOLDEN=1.
const cases: readonly Case[] = [
	{
		name: 'one pulse sound',
		sounds: [{ program: pulse, seed: 0 }],
		seconds: 0.6,
		sha256: '876fb00671805b5d262b866b4010907bfc69eaa088e6005c370fd2923f889d8d',
	},
	{
		name: 'a chord with a filter',
		sounds: [{ program: chord, seed: 1 }],
		seconds: 0.8,
		sha256: 'aadb9769e08f4dc08340f5e6e998a055c943bb842ee798e2f311154e85317e33',
	},
	{
		name: 'noise, whose seed matters',
		sounds: [{ program: noise, seed: 7 }],
		seconds: 0.5,
		sha256: '18a33f452c174f7b4d0ad94e4164a7f7c70c7d500c3dac99efb0066db959b53f',
	},
	{
		name: 'a gritty sound with a slow attack',
		sounds: [{ program: gritty, seed: 3 }],
		seconds: 0.9,
		sha256: 'a38b90f62efdf428b7c9aa9b14f62a4c642203f7b7779d9cabbe5a276a56d604',
	},
	{
		name: 'four sounds at once, some scheduled',
		sounds: [
			{ program: pulse, seed: 0 },
			{ program: chord, seed: 1 },
			{ program: noise, seed: 7, at: 0.1 },
			{ program: gritty, seed: 3, at: 0.2 },
		],
		seconds: 1,
		sha256: 'c79d70c1dce3f28b161f76c682868e1c330f0bff584020b859ccb35974e99771',
	},
	{
		name: 'a chord through the c64 output stage',
		sounds: [{ program: chord, seed: 1 }],
		seconds: 0.8,
		outputStage: 'c64',
		sha256: 'a813b9fd376d341649857dc29f8d24fe1a26d6d5534c32d23ed17ca5a29d0aa4',
	},
];

async function render({ sounds, seconds, outputStage = 'none' }: Case): Promise<Float32Array> {
	const { context, synth, warnings } = await createSynth({}, { outputStage });
	const programs = new Map<SoundProgram, Awaited<ReturnType<typeof synth.loadProgram>>>();
	for (const { program, seed, at } of sounds) {
		let loaded = programs.get(program);
		if (!loaded) programs.set(program, (loaded = await synth.loadProgram(program)));
		synth.start(loaded, at === undefined ? { seed } : { seed, at });
	}
	const samples = await context.render(seconds);
	assert.deepEqual(warnings, []);
	synth.close();
	return samples;
}

const hash = (samples: Float32Array) =>
	createHash('sha256').update(new Uint8Array(samples.buffer, samples.byteOffset, samples.byteLength)).digest('hex');

describe('a synth with one bus', () => {
	for (const item of cases) {
		test(`renders ${item.name} as it always did`, async () => {
			const actual = hash(await render(item));
			if (process.env['GLIRPS_PRINT_GOLDEN'] !== undefined) {
				console.log(`GOLDEN ${item.name}: ${actual}`);
				return;
			}
			assert.equal(actual, item.sha256);
		});
	}
});
