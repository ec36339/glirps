// That a synth with one bus renders exactly what it did before buses existed.
// The hashes were recorded from the build before the engine had buses. A change
// of them is a change of the sound: do not update them for a feature. Each case
// renders in both output stages. The stage came later: the hashes of 'none' are
// the ones from before it, and those of 'c64' were recorded when it was added.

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
	/** The hash in each output stage. Those of `'none'` are from before the stage existed. */
	readonly sha256: Readonly<Record<OutputStage, string>>;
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
		sha256: {
			none: '876fb00671805b5d262b866b4010907bfc69eaa088e6005c370fd2923f889d8d',
			c64: '866d8e602b3c8121a186146f9d8d5ff6807d39c21e29eb87fae0b3885eb23ae7',
		},
	},
	{
		name: 'a chord with a filter',
		sounds: [{ program: chord, seed: 1 }],
		seconds: 0.8,
		sha256: {
			none: 'aadb9769e08f4dc08340f5e6e998a055c943bb842ee798e2f311154e85317e33',
			c64: 'a813b9fd376d341649857dc29f8d24fe1a26d6d5534c32d23ed17ca5a29d0aa4',
		},
	},
	{
		name: 'noise, whose seed matters',
		sounds: [{ program: noise, seed: 7 }],
		seconds: 0.5,
		sha256: {
			none: '18a33f452c174f7b4d0ad94e4164a7f7c70c7d500c3dac99efb0066db959b53f',
			c64: '36a341f7977c9708be2c8ca80e44724f258eb6f51b708eaa71171b3d2a4a1295',
		},
	},
	{
		name: 'a gritty sound with a slow attack',
		sounds: [{ program: gritty, seed: 3 }],
		seconds: 0.9,
		sha256: {
			none: 'a38b90f62efdf428b7c9aa9b14f62a4c642203f7b7779d9cabbe5a276a56d604',
			c64: 'd597745f8ace79896be69cd4cf323ad598520c6935066a5269fa02e0b7de67f5',
		},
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
		sha256: {
			none: 'c79d70c1dce3f28b161f76c682868e1c330f0bff584020b859ccb35974e99771',
			c64: '0111e79de38b78e860ef14826175d9dfd7e117950c13fbad9826673d3f06dd29',
		},
	},
];

async function render({ sounds, seconds }: Case, outputStage: OutputStage): Promise<Float32Array> {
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
		for (const outputStage of ['none', 'c64'] as const) {
			test(`renders ${item.name} as it always did, with the output stage ${outputStage}`, async () => {
				const actual = hash(await render(item, outputStage));
				if (process.env['GLIRPS_PRINT_GOLDEN'] !== undefined) {
					console.log(`GOLDEN ${item.name} ${outputStage}: ${actual}`);
					return;
				}
				assert.equal(actual, item.sha256[outputStage]);
			});
		}
	}
});
