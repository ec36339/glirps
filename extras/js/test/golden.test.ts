// That a synth with one bus renders exactly what it did before buses existed.
// A change of the hashes is a change of the sound: do not update them for a
// feature. Each case renders in both output stages. The hashes were recorded
// again when the decimator changed how it sums its filter (#143), which changes
// the output very slightly. Before that, the buses and the output stage left
// them unchanged.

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
			none: '54833dbb620ed042daddc25b0b8ecfb98505e32f9c9cf84025f7b516a8a06f9d',
			c64: '62e1ec60dc30b5dfc1b0b27a7b3c10f4aebeaa8641b5270468e07cb22a7e80a4',
		},
	},
	{
		name: 'a chord with a filter',
		sounds: [{ program: chord, seed: 1 }],
		seconds: 0.8,
		sha256: {
			none: '45ae657f6e3ff5d9ec24fa4863825ee880f2de33e0551fa7abfc3e122032b31a',
			c64: '70aacdfba06704eaf30fd049b568bd53071f8bc3dbc9d36c168f80c126f3ad7f',
		},
	},
	{
		name: 'noise, whose seed matters',
		sounds: [{ program: noise, seed: 7 }],
		seconds: 0.5,
		sha256: {
			none: '7dc2fb7af021cbeee47882e00cb0c2ac0701465bc7029e7bf9a89cc56578eaa2',
			c64: '8fb75037ef777476b20d6c486489a7f040f2b6d484a851c83aa71cfa6944325a',
		},
	},
	{
		name: 'a gritty sound with a slow attack',
		sounds: [{ program: gritty, seed: 3 }],
		seconds: 0.9,
		sha256: {
			none: '23cc9ad1b51ecc2aafe63707480c363eafd4dac80278d4c0cc254814fd2d3aea',
			c64: '84753ecef3421055fde891b4d96cecfcbd253e542db0904ef60df6381cd436ee',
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
			none: '24b7e31843bca95a339b1e895aad521c6a3e0d237a048c3241dc4173b0e0e5c0',
			c64: '053173234eadd909e2c0901f3dec311501c3995e65423e5ffac9c4247ae2a707',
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
