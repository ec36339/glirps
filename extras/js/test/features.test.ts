// That the fields of a program, the grit stage, and the seed reach the engine.

import assert from 'node:assert/strict';
import { describe, test } from 'node:test';

import { between, createSynth, exact, held, peak, play, risingCrossings, rms, type PlayOptions } from './play.js';
import {
	filterModes,
	interpolationModes,
	lfoShapes,
	limits,
	type Filter,
	type GritProfile,
	type InterpolationMode,
	type KeyTracking,
	type NumberValue,
	type SoundProgram,
	type Table,
	type Voice,
	type VoiceLfos,
	type VoiceTables,
} from '../lib/glirps.js';

const render = async (program: SoundProgram, options?: PlayOptions) => (await play(program, options)).samples;
const tabled = (tables: VoiceTables, voice: Voice = {}) => held({ ...voice, tables });
/** A triangle, whose cycles can be counted. */
const triangle = (tables: VoiceTables = {}, grit: GritProfile = {}): SoundProgram =>
	({ gate: 'held', grit, basePitch: { semitone: 45 }, voices: [{ waveform: 'triangle', tables }] });
/** Cycles per second in the given window. */
const frequency = (samples: Float32Array, from: number, to: number, rate = 48000) =>
	risingCrossings(between(samples, from, to, rate)) / (to - from);
const near = (value: number, expected: number, tolerance: number) =>
	assert.ok(Math.abs(value - expected) <= tolerance, `${value} is not ${expected}`);
const filtered = (filter: Filter): SoundProgram => ({ gate: 'held', filter, voices: [{ waveform: 'sawtooth' }] });
/**
 * Whether two sounds are alike once their start has passed. A table's value
 * ramps in from the base value over the first block, so a table and a base
 * value differ at the start.
 */
function alike(actual: Float32Array, expected: Float32Array): void {
	const difference = between(actual, 0.1, 0.5)
		.reduce((most, sample, i) => Math.max(most, Math.abs(sample - (expected[i + 4800] as number))), 0);
	assert.ok(difference < 1e-5, `they differ by up to ${difference}`);
}

describe('voice tables', () => {
	test('a waveform table replaces the waveform', async () => {
		assert.deepEqual(await render(tabled({ waveform: { values: ['sawtooth'] } })),
			await render(held({ waveform: 'sawtooth' })));
	});

	test('an arpeggio table adds semitones, in steps', async () => {
		const samples = await render(triangle({ arpeggio: { values: [0, 12], intervalSubticks: 400 } }),
			{ seconds: 1 });
		near(frequency(samples, 0.1, 0.5), 220, 5);
		near(frequency(samples, 0.52, 0.92), 440, 5);
	});

	test('a pitch offset table adds fractional semitones', async () => {
		assert.deepEqual(await render(triangle({ pitchOffset: { values: [12] } })),
			await render({ ...triangle(), basePitch: { semitone: 57 } }));
		assert.deepEqual(await render(triangle({ pitchOffset: { values: [0.5] } })),
			await render({ ...triangle(), basePitch: { semitone: 45, cents: 50 } }));
	});

	test('a pitch slide adds up, within its bounds', async () => {
		// An octave in 25 ticks.
		const pitchSlide = { values: [48] };
		const free = await render(triangle({ pitchSlide }), { seconds: 1.1 });
		near(frequency(free, 0.9, 1.1), 220 * 2 ** (48 * 50 / 1200), 40);
		const bounded = await render(triangle({ pitchSlide, pitchSlideBounds: { max: 1200 } }), { seconds: 1.1 });
		near(frequency(bounded, 0.7, 1.1), 440, 5);
		const lower = await render(triangle({ pitchSlide: { values: [-48] }, pitchSlideBounds: { min: -1200 } }),
			{ seconds: 1.1 });
		near(frequency(lower, 0.7, 1.1), 110, 5);
	});

	test('a pulse width table replaces the pulse width', async () => {
		assert.deepEqual(await render(tabled({ pulseWidth: { values: [0.125] } })),
			await render(held({ pulseWidth: 0.125 })));
	});

	test('a pulse width delta adds up, within its bounds', async () => {
		const from = (min?: number, max?: number) => tabled({
			pulseWidthDelta: { values: [min === undefined ? 0.1 : -0.1] },
			pulseWidthDeltaBounds: min === undefined ? { max: max as number } : { min },
		});
		// Once the bound is reached, the pulse sounds like one of that width.
		for (const [program, width] of [[from(undefined, 0.875), 0.875], [from(0.125), 0.125]] as const) {
			const samples = await render(program);
			const fixed = await render(held({ pulseWidth: width }));
			near(rms(between(samples, 0.3, 0.5)), rms(between(fixed, 0.3, 0.5)), 0.003);
			const share = (s: Float32Array) => s.filter((x) => x > 0).length / s.length;
			near(share(between(samples, 0.3, 0.5)), share(between(fixed, 0.3, 0.5)), 0.03);
		}
		assert.notDeepEqual(await render(tabled({ pulseWidthDelta: { values: [0.01] } })), await render(held()));
	});

	test('a gain table replaces the gain', async () => {
		alike(await render(tabled({ gain: { values: [0.25] } })), await render(held({ gain: 0.25 })));
	});

	test('a gate table closes the gate of its voice', async () => {
		// Checks that the voice falls silent.
		const samples = await render(tabled({ gate: { values: [true, false, true], intervalSubticks: 160 } }), exact);
		assert.ok(peak(between(samples, 0.05, 0.19)) > 0.1);
		assert.equal(peak(between(samples, 0.25, 0.39)), 0);
		assert.ok(peak(between(samples, 0.43, 0.5)) > 0.1);
	});

	test('a table starts, loops, and holds its last value', async () => {
		// Checks that the voice falls silent.
		const gain = (table: Table<NumberValue>) => render(tabled({ gain: table }), { seconds: 1, ...exact });
		// Before it starts, the voice keeps its own gain.
		const later = await gain({ startSubtick: 400, values: [0] });
		assert.ok(peak(between(later, 0.1, 0.49)) > 0.1);
		assert.equal(peak(between(later, 0.55, 1)), 0);
		const once = await gain({ values: [1, 0], intervalSubticks: 160 });
		assert.equal(peak(between(once, 0.45, 1)), 0);
		const looped = await gain({ values: [1, 0], intervalSubticks: 160, loop: true });
		assert.ok(peak(between(looped, 0.42, 0.58)) > 0.1);
		assert.equal(peak(between(looped, 0.65, 0.79)), 0);
		const tail = await gain({ values: [1, 0, 1], intervalSubticks: 160, loop: { fromSubtick: 160 } });
		// From 0.2 s: silent and sounding in turn, in tenths of a second.
		assert.ok(peak(between(tail, 0.42, 0.58)) > 0.1);
		assert.equal(peak(between(tail, 0.65, 0.79)), 0);
	});

	test('a table restarts on each gate on of its voice', async () => {
		// Checks that the voice falls silent. Notes of 0.2 s, 0.2 s apart, each
		// loud for its first 0.1 s if the gain table restarts.
		const notes = (restart: 'never' | 'gateOn') => render(tabled({
			gate: { values: [true, false], intervalSubticks: 160, loop: true },
			gain: { values: [1, 0], intervalSubticks: 80, restart },
		}), { seconds: 1, ...exact });
		const restarted = await notes('gateOn');
		assert.ok(peak(between(restarted, 0.02, 0.08)) > 0.1);
		assert.equal(peak(between(restarted, 0.15, 0.19)), 0);
		assert.ok(peak(between(restarted, 0.42, 0.48)) > 0.1);
		assert.ok(peak(between(restarted, 0.82, 0.88)) > 0.1);
		const running = await notes('never');
		assert.equal(peak(between(running, 0.42, 0.48)), 0);
	});

	test('segments follow each other', async () => {
		// Checks that the voice falls silent.
		const samples = await render(tabled({
			gain: {
				segments: [{ values: [0] }, { startSubtick: 160, values: [1] }, { startSubtick: 240, values: [0] }],
			},
		}), exact);
		assert.equal(peak(between(samples, 0.05, 0.19)), 0);
		assert.ok(peak(between(samples, 0.23, 0.29)) > 0.1);
		assert.equal(peak(between(samples, 0.35, 0.5)), 0);
	});

	test('durations play as one segment for each value', async () => {
		// Random values, so that their draws are compared too, and a loop that
		// starts inside the second duration.
		const values: NumberValue[] = [[0.1, 0.4], 1, [0.5, 0.9], 0.2];
		const durations = [48, 16, 80, 32];
		const loop = { fromSubtick: 80 };
		const written = await render(tabled({
			gain: { startSubtick: 32, values, durationsSubticks: durations, loop },
		}), { seed: 7 });
		let start = 32;
		const segments = values.map((value, i) => {
			const segment = { startSubtick: start, values: [value], intervalSubticks: durations[i] as number };
			start += durations[i] as number;
			return segment;
		});
		assert.deepEqual(await render(tabled({ gain: { segments, loop } }), { seed: 7 }), written);
		// Without durations, the values change at another time.
		assert.notDeepEqual(await render(tabled({ gain: { startSubtick: 32, values, intervalSubticks: 48, loop } }),
			{ seed: 7 }), written);
	});

	test('each interpolation mode sounds different', async () => {
		const renders: Float32Array[] = [];
		for (const mode of interpolationModes) {
			// Above 0, as `'exponential'` requires.
			renders.push(await render(tabled({ gain: { values: [0.01, 0.25, 1, 0.25], intervalSubticks: 80, mode } })));
		}
		for (const [i, samples] of renders.entries()) {
			for (const other of renders.slice(i + 1)) assert.notDeepEqual(samples, other, String(interpolationModes[i]));
		}
	});

	test('tables of the second and later voices reach their own voice', async () => {
		for (let index = 1; index < 4; ++index) {
			const voices: Voice[] = Array.from({ length: 4 }, (_, i) =>
				({ gain: i === index ? 1 : 0, ...(i === index ? { tables: { gain: { values: [0] } } } : {}) }));
			assert.ok(peak(between(await render({ gate: 'held', voices }), 0.1, 0.5)) < 1e-5, `voice ${index}`);
		}
	});

	test('a voice starts at its start time, and its tables with it', async () => {
		// Checks that the voice falls silent.
		const samples = await render(
			held({ startSubtick: 160, tables: { gain: { values: [1, 0], intervalSubticks: 80 } } }), exact);
		assert.equal(peak(between(samples, 0, 0.19)), 0);
		assert.ok(peak(between(samples, 0.22, 0.29)) > 0.1);
		assert.equal(peak(between(samples, 0.35, 0.5)), 0);
	});

	test('ring modulation and hard sync', async () => {
		const pair = (extra: Voice): SoundProgram => ({
			gate: 'held', basePitch: { semitone: 45 },
			voices: [
				{ waveform: 'triangle', ...extra },
				{ waveform: 'triangle', gain: 0, tables: { arpeggio: { values: [7] } } },
			],
		});
		const plain = await render(pair({}));
		const ring = await render(pair({ ringModSource: 1 }));
		const sync = await render(pair({ hardSyncSource: 1 }));
		assert.notDeepEqual(ring, plain);
		assert.notDeepEqual(sync, plain);
		assert.notDeepEqual(sync, ring);
	});
});

describe('LFOs', () => {
	const withLfos = (lfos: VoiceLfos, voice: Voice = {}): SoundProgram =>
		({ gate: 'held', basePitch: { semitone: 45 }, voices: [{ waveform: 'triangle', ...voice, lfos }] });

	test('a pitch LFO moves the pitch', async () => {
		// From 220 Hz, up an octave for a quarter of a second, then down an octave.
		const samples = await render(withLfos({ pitchOffset: { shape: 'square', hz: 2, depth: 12 } }));
		near(frequency(samples, 0.05, 0.2), 440, 15);
		near(frequency(samples, 0.3, 0.45), 110, 15);
	});

	test('a pitch LFO waits for its delay', async () => {
		const plain = await render(withLfos({}));
		const delayed = await render(withLfos({ pitchOffset: { shape: 'square', hz: 2, depth: 12, delaySubticks: 160 } }));
		assert.deepEqual(between(delayed, 0, 0.19), between(plain, 0, 0.19));
		assert.notDeepEqual(between(delayed, 0.21, 0.4), between(plain, 0.21, 0.4));
	});

	test('the pulse width, gain, and cutoff LFOs change the sound', async () => {
		const pulse: Voice = { waveform: 'pulse', pulseWidth: 0.3 };
		assert.notDeepEqual(await render(withLfos({ pulseWidth: { hz: 3, depth: 0.2 } }, pulse)),
			await render(withLfos({}, pulse)));
		const plain = await render(withLfos({}));
		const tremolo = await render(withLfos({ gain: { hz: 3, depth: 0.8 } }));
		assert.notDeepEqual(tremolo, plain);
		// The gain only ever dips.
		assert.ok(peak(tremolo) <= peak(plain) + 1e-6);
		const wobble = (lfos?: object): SoundProgram => ({
			...filtered({ modes: ['lowpass'], cutoffHz: 1000, ...(lfos === undefined ? {} : { lfos }) }),
		});
		assert.notDeepEqual(await render(wobble({ cutoff: { shape: 'triangle', hz: 3, depth: 2 } })),
			await render(wobble()));
	});

	test('an LFO restarts on each gate on of its voice', async () => {
		// Notes of 0.2 s, one every 0.3 s. A square of 2 Hz is an octave up for
		// the first 0.25 s of each note if it restarts; if not, the second note
		// plays in its octave down.
		const notes = (restart: 'never' | 'gateOn') => render(withLfos(
			{ pitchOffset: { shape: 'square', hz: 2, depth: 12, restart } },
			{ tables: { gate: { values: [true, true, false], intervalSubticks: 80, loop: true } } }));
		const restarted = await notes('gateOn');
		near(frequency(restarted, 0.02, 0.18), 440, 15);
		near(frequency(restarted, 0.32, 0.48), 440, 15);
		const running = await notes('never');
		near(frequency(running, 0.32, 0.48), 110, 15);
	});

	test('a random LFO is drawn from the seed', async () => {
		const program = withLfos({ pitchOffset: { shape: 'random', hz: 10, depth: 2 } });
		const first = await render(program, { seed: 3 });
		assert.deepEqual(await render(program, { seed: 3 }), first);
		assert.notDeepEqual(await render(program, { seed: 4 }), first);
	});
});

describe('the filter', () => {
	const level = async (filter: Filter) => rms(between(await render(filtered(filter)), 0.1, 0.5));

	test('the cutoff', async () => {
		assert.ok((await level({ cutoffHz: 60 })) < (await level({ cutoffHz: 20000 })) * 0.7);
	});

	test('each mode, and none', async () => {
		const renders = [await render(filtered({ modes: [], cutoffHz: 500 }))];
		for (const mode of filterModes) renders.push(await render(filtered({ modes: [mode], cutoffHz: 500 })));
		renders.push(await render(filtered({ modes: ['lowpass', 'highpass', 'bandpass'], cutoffHz: 500 })));
		for (const [i, samples] of renders.entries()) {
			assert.ok(rms(samples) > 0.005, String(i));
			for (const other of renders.slice(i + 1)) assert.notDeepEqual(samples, other, String(i));
		}
		// Without a mode, the cutoff does not matter.
		assert.deepEqual(renders[0], await render(filtered({ modes: [], cutoffHz: 20 })));
	});

	test('key tracking moves the cutoff with the pitch', async () => {
		// A sawtooth two octaves above the default reference, through a low cutoff.
		const tracked = (keyTracking?: KeyTracking): SoundProgram => ({ gate: 'held', basePitch: { semitone: 60 },
			filter: { cutoffHz: 200, ...(keyTracking && { keyTracking }) }, voices: [{ waveform: 'sawtooth' }] });
		const off = await render(tracked());
		const window = (samples: Float32Array) => rms(between(samples, 0.1, 0.5));
		assert.deepEqual(await render(tracked({ amount: 0 })), off);
		// Up two octaves, from 200 to 800 Hz, lets more through.
		assert.ok(window(await render(tracked({ amount: 1 }))) > window(off) * 1.2);
		assert.ok(window(await render(tracked({ amount: -1 }))) < window(off));
		// At the reference pitch, nothing moves.
		assert.deepEqual(await render(tracked({ amount: 1, referencePitch: { semitone: 60 } })), off);
	});

	test('key tracking follows the base pitch or one voice', async () => {
		// Voice 1 is silent, and its arpeggio leaps two octaves and back.
		const tracked = (source: NonNullable<KeyTracking['source']>): SoundProgram => ({
			gate: 'held', basePitch: { semitone: 48 },
			filter: { cutoffHz: 300, keyTracking: { amount: 1, referencePitch: { semitone: 48 }, source } },
			voices: [
				{ waveform: 'sawtooth' },
				{ gain: 0, tables: { arpeggio: { values: [0, 24], intervalSubticks: 80, loop: true } } },
			],
		});
		const base = await render(tracked('basePitch'));
		// Voice 0 plays the base pitch.
		assert.deepEqual(await render(tracked({ voice: 0 })), base);
		assert.notDeepEqual(await render(tracked({ voice: 1 })), base);
	});

	test('a voice can bypass it', async () => {
		const filter: Filter = { cutoffHz: 60 };
		const routed = (bypassFilter: boolean, modes?: Filter['modes']): SoundProgram =>
			({ gate: 'held', filter: { ...filter, ...(modes && { modes }) },
				voices: [{ waveform: 'sawtooth', bypassFilter }] });
		const through = await render(routed(false));
		const around = await render(routed(true));
		assert.notDeepEqual(around, through);
		assert.deepEqual(around, await render(routed(false, [])));
		// One voice through the filter and one around it.
		const both = await render({ gate: 'held', filter, voices: [
			{ waveform: 'sawtooth', gain: 0.5 }, { waveform: 'sawtooth', gain: 0.5, bypassFilter: true },
		] });
		assert.notDeepEqual(both, through);
		assert.notDeepEqual(both, around);
	});

	test('the resonance and the saturation', async () => {
		const base: Filter = { cutoffHz: 500 };
		const plain = await render(filtered(base));
		assert.notDeepEqual(await render(filtered({ ...base, resonanceQ: 8 })), plain);
		assert.notDeepEqual(await render(filtered({ ...base, saturation: 1 })), plain);
	});

	test('its tables replace the cutoff and the resonance', async () => {
		alike(await render(filtered({ tables: { cutoff: { values: [500] } } })),
			await render(filtered({ cutoffHz: 500 })));
		alike(await render(filtered({ cutoffHz: 500, tables: { resonance: { values: [8] } } })),
			await render(filtered({ cutoffHz: 500, resonanceQ: 8 })));
	});
});

describe('grit', () => {
	const level = async (outputGain: number, grit: GritProfile = {}, gritScale = 1) =>
		rms(between((await play({ ...held(), grit, outputGain }, { gritScale })).samples, 0.1, 0.5));

	test('a grit scale of 0 leaves the output gain as it is, and 1 quantizes it', async () => {
		near((await level(0.5, {}, 0)) / (await level(0.25, {}, 0)), 2, 0.001);
		// 4 bits are 15 steps, so these are 7 and 3 of them.
		near((await level(0.5)) / (await level(0.25)), 7 / 3, 0.001);
	});

	test('the grit scale can change while a sound plays', async () => {
		const { context, synth, warnings } = await createSynth();
		synth.start(await synth.loadProgram({ ...held(), outputGain: 0.25 }));
		const coarse = rms(between(await context.render(0.4), 0.1, 0.4));
		synth.setGritScale(0);
		const fine = rms(between(await context.render(0.4), 0.1, 0.4));
		// 0.25 is 3.75 of the 15 steps, so the grit stage makes it 3.
		near(fine / coarse, 1.25, 0.03);
		assert.deepEqual(warnings, []);
		synth.close();
	});

	test('the stepping mode and the gain bits', async () => {
		const oneBit: GritProfile = { bitDepths: { gain: 1 } };
		assert.ok((await level(0.9, oneBit)) < 1e-5);
		const rounded: GritProfile = { ...oneBit, steppingMode: 'round' };
		near((await level(0.9, rounded)) / (await level(1, rounded)), 1, 0.001);
		const fine: GritProfile = { bitDepths: { gain: 24 } };
		near((await level(0.5, fine)) / (await level(0.25, fine)), 2, 0.001);
	});

	test('the SID ADSR delay bug holds a new note after a slow release', async () => {
		// The gate closes at 0.2 s and opens again at 0.4 s. The release is not
		// a whole number of its periods long, so the chip's counter is past the
		// attack's short period when the gate opens.
		const program = (grit: GritProfile = {}): SoundProgram => ({
			...tabled({ gate: { values: [true, false, true], intervalSubticks: 160 } },
				{ envelope: { attackSeconds: 0.05, sustainLevel: 0.3, releaseSeconds: 2 } }),
			grit,
		});
		const usual = await render(program());
		assert.deepEqual(await render(program({ enableSidAdsrDelayBug: false })), usual);
		const delayed = await render(program({ enableSidAdsrDelayBug: true }));
		// Until the new note, nothing differs.
		assert.deepEqual(between(delayed, 0, 0.39), between(usual, 0, 0.39));
		// Then the level holds, while it rises without the delay.
		assert.ok(peak(between(delayed, 0.41, 0.42)) < peak(between(usual, 0.41, 0.42)) / 2);
	});

	test('the SID ring modulation leaves only a triangle carrier modulated', async () => {
		const pair = (waveform: NonNullable<Voice['waveform']>, ringModSource?: number, grit: GritProfile = {}): SoundProgram => ({
			gate: 'held', grit, basePitch: { semitone: 45 },
			voices: [
				{ waveform, ...(ringModSource === undefined ? {} : { ringModSource }) },
				{ waveform: 'sawtooth', gain: 0, tables: { arpeggio: { values: [7] } } },
			],
		});
		const sid: GritProfile = { enableSidRingMod: true };
		assert.deepEqual(await render(pair('triangle', 1, { enableSidRingMod: false })), await render(pair('triangle', 1)));
		const triangleSid = await render(pair('triangle', 1, sid));
		assert.notDeepEqual(triangleSid, await render(pair('triangle', 1)));
		assert.notDeepEqual(triangleSid, await render(pair('triangle', undefined, sid)));
		assert.deepEqual(await render(pair('sawtooth', 1, sid)), await render(pair('sawtooth', undefined, sid)));
	});

	test('the pitch, pulse width, cutoff, and resonance bits', async () => {
		const program: SoundProgram = {
			gate: 'held', basePitch: { semitone: 45 },
			filter: { cutoffHz: 2000, resonanceQ: 6.1 },
			voices: [{ pulseWidth: 0.3 }],
		};
		const usual = await render(program);
		for (const name of ['pitch', 'pulseWidth', 'cutoff', 'resonance'] as const) {
			const coarse = await render({ ...program, grit: { bitDepths: { [name]: 2 } } });
			assert.notDeepEqual(coarse, usual, name);
			// With a grit scale of 0, the bits do not matter.
			assert.deepEqual(await render({ ...program, grit: { bitDepths: { [name]: 2 } } }, { gritScale: 0 }),
				await render(program, { gritScale: 0 }), name);
		}
	});
});

describe('the tick multiplier', () => {
	/** The level in each quarter of the base ticks from the fifth on. */
	async function quarterLevels(tickMultiplier: number, sampleRate: number) {
		const gain: Table<NumberValue> = { values: [0, 1], intervalSubticks: 320, mode: 'linear' };
		const program: SoundProgram = {
			gate: 'held', grit: { tickMultiplier }, basePitch: { semitone: 96 },
			voices: [{ tables: { gain } }],
		};
		const samples = await render(program, { sampleRate, gritScale: 0 });
		return Array.from({ length: 4 }, (_, quarter) =>
			// The second half of each quarter, past the ramp to the new level.
			rms(between(samples, 0.1025 + quarter * 0.005, 0.105 + quarter * 0.005, sampleRate)));
	}

	for (const sampleRate of [44100, 48000, 96000]) {
		test(`updates parameters within a base tick at ${sampleRate} Hz`, async () => {
			const once = await quarterLevels(1, sampleRate);
			const often = await quarterLevels(4, sampleRate);
			for (let i = 1; i < 4; ++i) {
				near((once[i] as number) / (once[0] as number), 1, 0.03);
				assert.ok((often[i] as number) > (often[i - 1] as number) * 1.03, `${often}`);
			}
		});
	}

	test('keeps the times of tables and of the gate', async () => {
		for (const tickMultiplier of [1, 3, 16]) {
			const program: SoundProgram = {
				...triangle({ arpeggio: { values: [0, 12], intervalSubticks: 400 } }, { tickMultiplier }),
				gate: { releaseSubtick: 640 },
			};
			// Checks that the sound falls silent.
			const samples = await render(program, { sampleRate: 44100, seconds: 1, ...exact });
			near(frequency(samples, 0.1, 0.49, 44100), 220, 5);
			near(frequency(samples, 0.52, 0.78, 44100), 440, 8);
			assert.ok(peak(between(samples, 0.78, 0.79, 44100)) > 0.1, `released early at ${tickMultiplier}`);
			assert.equal(peak(between(samples, 0.84, 1, 44100)), 0, `released late at ${tickMultiplier}`);
		}
	});

	test('adds a slide once per effective tick', async () => {
		const slid = async (tickMultiplier: number) => frequency(await render(
			triangle({ pitchSlide: { values: [3] }, pitchSlideBounds: { max: 2400 } }, { tickMultiplier }),
			{ seconds: 1.1 }), 0.95, 1.05);
		// A second adds 3 cents 50 times, or 200 times.
		near(await slid(1), 220 * 2 ** (150 / 1200), 20);
		near(await slid(4), 220 * 2 ** (600 / 1200), 20);
	});

	test('lets a short step be heard', async () => {
		// The voice sounds in every other quarter of a base tick.
		const program = tabled(
			{ gain: { values: [1, 0], intervalSubticks: 4, loop: true } }, { waveform: 'noise' });
		// Measures the quiet quarters, which the output stage's tail fills.
		const samples = await render({ ...program, grit: { tickMultiplier: 4 } }, exact);
		for (let tick = 5; tick < 10; ++tick) {
			const at = tick * 0.02;
			assert.ok(rms(between(samples, at + 0.0025, at + 0.005)) > 0.01);
			assert.ok(rms(between(samples, at + 0.0075, at + 0.01)) < 0.001);
		}
	});

	test('works where effective ticks are shorter than the blocks of the engine', async () => {
		const program: SoundProgram = {
			gate: { releaseSubtick: 320 }, grit: { tickMultiplier: 16 },
			voices: [{ tables: { gain: { values: [1, 0.5], intervalSubticks: 1, loop: true } } }],
		};
		// Checks that the sound falls silent.
		const { samples, sound } = await play(program, { sampleRate: 8000, seconds: 0.8, ...exact });
		assert.ok(peak(between(samples, 0, 0.39, 8000)) > 0.05);
		assert.equal(peak(between(samples, 0.5, 0.8, 8000)), 0);
		assert.deepEqual(sound.result, { reason: 'completed' });
	});

	test('info gives the highest multiplier without two ticks in a block', async () => {
		const cases: readonly (readonly [number, number])[] = [[8000, 2], [44100, 13], [48000, 15], [51200, 16], [96000, 16]];
		for (const [sampleRate, expected] of cases) {
			const { synth } = await createSynth({ sampleRate });
			assert.deepEqual(synth.info, { maxCollisionFreeTickMultiplier: expected }, `at ${sampleRate} Hz`);
			assert.ok(Object.isFrozen(synth.info));
			synth.close();
		}
	});
});

describe('random values and the seed', () => {
	/** A pitch that the seed varies by one degree of the scale, if at all. */
	const scaled: SoundProgram = { ...triangle(), scale: [0, 4, 7] };

	test('a scale lets the seed vary the pitch between its degrees', async () => {
		const pitches = new Set<number>();
		for (let seed = 0; seed < 12; ++seed) {
			pitches.add(Math.round(frequency(await render(scaled, { seed }), 0.1, 0.5) / 10) * 10);
		}
		assert.equal(pitches.size, 3, `${[...pitches]}`);
		// Without one, every seed gives the same sound.
		assert.deepEqual(await render(triangle(), { seed: 1 }), await render(triangle(), { seed: 2 }));
	});

	const random = tabled({ gain: { values: [[0.1, 1]] } });

	test('a random value is drawn from the seed', async () => {
		assert.deepEqual(await render(random, { seed: 5 }), await render(random, { seed: 5n }));
		assert.notDeepEqual(await render(random, { seed: 5 }), await render(random, { seed: 6 }));
	});

	test('both halves of a 64-bit seed count', async () => {
		for (const seed of [(1n << 32n) | 5n, (1n << 63n) | 5n]) {
			assert.notDeepEqual(await render(random, { seed }), await render(random, { seed: 5 }));
		}
		assert.notDeepEqual(await render(random, { seed: 2 ** 40 }), await render(random, { seed: 2 ** 41 }));
	});
});

/** A small repeatable generator for building programs. */
function generator(seed: number) {
	let state = seed;
	const next = () => (state = (Math.imul(state, 1664525) + 1013904223) >>> 0) / 2 ** 32;
	const integer = (min: number, max: number) => min + Math.floor(next() * (max - min + 1));
	return {
		next,
		integer,
		pick: <T>(list: readonly T[]): T => list[integer(0, list.length - 1)] as T,
		/** A value within a range, often one of its ends. */
		within: ({ min, max }: { min: number; max: number }) => {
			const choice = next();
			return choice < 0.2 ? min : choice < 0.4 ? max : min + next() * (max - min);
		},
	};
}

describe('what the checks accept, the engine plays', () => {
	test('random programs', async () => {
		const { integer, pick, next, within } = generator(1);
		const { context, synth, warnings } = await createSynth();

		/** `exponential` also allows the mode `'exponential'`, which takes only values above 0. */
		function table<V>(value: () => V, interpolates: boolean, tickMultiplier: number, exponential = false):
			Table<V> {
			const modes = interpolationModes.filter((mode) => exponential || mode !== 'exponential');
			const positive = (v: V): V => {
				const above = (n: number) => Math.max(n, 0.001);
				return (typeof v === 'number' ? above(v) : Array.isArray(v) ? v.map(above) : v) as V;
			};
			let start = next() < 0.5 ? 0 : integer(0, 40);
			let end = start;
			const segments = Array.from({ length: integer(1, 3) }, () => {
				const mode = interpolates ? pick(modes) : 'step';
				const values = Array.from({ length: integer(1, 4) }, () =>
					(mode === 'exponential' ? positive(value()) : value()));
				// Often the shortest that is allowed.
				const least = mode === 'step' && values.length > 1 ? Math.ceil(16 / tickMultiplier) : 1;
				const time = () => (next() < 0.5 ? least : integer(least, least + 40));
				const interval = time();
				// Sometimes a duration for each value instead.
				const durations = mode === 'step' && next() < 0.3 ? values.map(time) : undefined;
				const segment = durations
					? { startSubtick: start, values, durationsSubticks: durations, mode }
					: { startSubtick: start, values, intervalSubticks: interval, mode };
				end = start + (durations ? durations.reduce((sum, duration) => sum + duration, 0)
					: (mode === 'step' ? values.length : values.length - 1) * interval);
				// The next one starts at the end, or later, but after this one.
				start = Math.max(end, start + 1) + (next() < 0.5 ? 0 : integer(1, 30));
				return segment;
			});
			// `end` is now the end of the last segment.
			const lastLoopSubtick = end - 1;
			const loop = lastLoopSubtick < 0 || next() < 0.5 ? false
				: { fromSubtick: next() < 0.5 ? lastLoopSubtick : integer(0, lastLoopSubtick) };
			return { segments, loop } as Table<V>;
		}

		for (let i = 0; i < 300; ++i) {
			const tickMultiplier = integer(1, 16);
			const numberValue = (range: { min: number; max: number }, whole = false) => (): NumberValue => {
				const one = () => (whole ? Math.round(within(range)) : within(range));
				const [a, b] = [one(), one()];
				return next() < 0.7 ? a : [Math.min(a, b), Math.max(a, b)];
			};
			const voiceCount = integer(1, 4);
			const voices = Array.from({ length: voiceCount }, (_, index): Voice => {
				const maybe = <T>(make: () => T): T | undefined => (next() < 0.3 ? make() : undefined);
				const stepped = <V>(value: () => V) => table(value, false, tickMultiplier) as Table<V, 'step'>;
				const smooth = (value: () => NumberValue, exponential = true) =>
					table(value, true, tickMultiplier, exponential);
				const widths = pick(['width', 'delta', 'none'] as const);
				const tables = {
					waveform: maybe(() => stepped(() => pick(['triangle', 'sawtooth', 'pulse', 'noise'] as const))),
					arpeggio: maybe(() => stepped(numberValue(limits.arpeggio, true))),
					pitchSlide: maybe(() => stepped(numberValue(limits.pitchSlide))),
					pitchOffset: maybe(() => smooth(numberValue(limits.pitchOffset), false)),
					pulseWidthDelta: widths === 'delta' ? stepped(numberValue(limits.pulseWidthDelta)) : undefined,
					pulseWidth: widths === 'width' ? smooth(numberValue(limits.pulseWidth)) : undefined,
					gain: maybe(() => smooth(numberValue(limits.voiceGain))),
					gate: maybe(() => stepped(() => next() < 0.5)),
				};
				const lfo = (depth: { min: number; max: number }) => ({
					shape: pick(lfoShapes),
					hz: within(limits.lfoHz),
					depth: within(depth),
					phase: next() < 0.5 ? 0 : next(),
					delaySubticks: next() < 0.7 ? 0 : integer(0, 80),
					fadeInSubticks: next() < 0.7 ? 0 : integer(0, 80),
				});
				const lfos = {
					pitchOffset: maybe(() => lfo(limits.pitchOffset)),
					pulseWidth: maybe(() => lfo(limits.pulseWidthDelta)),
					gain: maybe(() => lfo(limits.voiceGain)),
				};
				const source = () => (index + integer(1, voiceCount - 1)) % voiceCount;
				return JSON.parse(JSON.stringify({
					pulseWidth: within(limits.pulseWidth),
					gain: within(limits.voiceGain),
					envelope: {
						attackSeconds: within(limits.attackSeconds),
						decaySeconds: within(limits.decaySeconds),
						sustainLevel: within(limits.sustainLevel),
						releaseSeconds: within(limits.releaseSeconds),
					},
					startSubtick: next() < 0.7 ? 0 : integer(0, 80),
					ringModSource: voiceCount > 1 ? maybe(source) : undefined,
					hardSyncSource: voiceCount > 1 ? maybe(source) : undefined,
					bypassFilter: maybe(() => next() < 0.5),
					lfos,
					tables: {
						...tables,
						pitchSlideBounds: tables.pitchSlide && maybe(() => ({ min: -(within(limits.pitchSlide) ** 2),
							max: within(limits.pitchSlide) ** 2 })),
						pulseWidthDeltaBounds: tables.pulseWidthDelta && maybe(() => ({ min: 0, max: next() })),
					},
				})) as Voice;
			});
			const program: SoundProgram = {
				gate: next() < 0.5 ? 'held' : { releaseSubtick: integer(1, 200) },
				basePitch: { semitone: integer(0, 119), cents: integer(-1200, 1200) },
				scale: next() < 0.5 ? [] : [0, 3, 5, 11].slice(integer(0, 3)),
				outputGain: within(limits.outputGain),
				grit: {
					tickMultiplier,
					steppingMode: pick(['truncate', 'round'] as const),
					bitDepths: { pitch: integer(1, 24), pulseWidth: integer(1, 24), cutoff: integer(1, 24),
						resonance: integer(1, 24), gain: integer(1, 24) },
				},
				filter: {
					modes: filterModes.filter(() => next() < 0.4),
					cutoffHz: within(limits.cutoffHz),
					resonanceQ: within(limits.resonanceQ),
					saturation: within(limits.saturation),
					...(next() < 0.3 && { keyTracking: {
						amount: within(limits.keyTrackingAmount),
						referencePitch: { semitone: integer(0, 119), cents: integer(-1200, 1200) },
						source: next() < 0.5 ? 'basePitch' as const : { voice: integer(0, voiceCount - 1) },
					} }),
					tables: JSON.parse(JSON.stringify({
						cutoff: next() < 0.3 ? table(numberValue(limits.cutoffHz), true, tickMultiplier, true) : undefined,
						resonance: next() < 0.3
							? table(numberValue(limits.resonanceQ), true, tickMultiplier, true) : undefined,
					})),
					lfos: JSON.parse(JSON.stringify({
						cutoff: next() < 0.3 ? {
							shape: pick(lfoShapes),
							hz: within(limits.lfoHz),
							depth: within(limits.lfoCutoffOctaves),
							phase: next() < 0.5 ? 0 : next(),
						} : undefined,
					})),
				},
				voices,
			};
			const loaded = await synth.loadProgram(program);
			const sound = synth.start(loaded, { seed: i });
			loaded.dispose();
			const samples = await context.render(0.1);
			assert.notEqual(sound.result?.reason, 'rejected', `program ${i}: ${JSON.stringify(program)}`);
			assert.ok(samples.every(Number.isFinite), `program ${i}`);
			sound.stop();
		}
		await context.render(0.1);
		assert.equal((await synth.debugStats()).rejected, 0);
		assert.deepEqual(warnings, []);
		synth.close();
	});

	test('the largest program', async () => {
		const count = limits.segmentsPerTable.max;
		const segmented = <V, M extends InterpolationMode>(value: V, mode: M): Table<V, M> => ({
			// 256 segments with 1024 values. A step segment gives each value a
			// duration, so the engine gets a segment for each of them: 1024.
			segments: Array.from({ length: count }, (_, i) => ({
				startSubtick: 1600 * i, values: [value, value, value, value], mode,
				...(mode === 'step' ? { durationsSubticks: [16, 32, 48, 64] } : {}),
			})),
			loop: true,
		});
		const full = <V>(value: V) => segmented(value, 'step');
		const ramps = (value: NumberValue) => segmented(value, 'linear');
		const tables: VoiceTables = {
			waveform: full('pulse' as const),
			arpeggio: full<NumberValue>([-1, 1]),
			pitchSlide: full<NumberValue>([-1, 1]),
			pitchSlideBounds: { min: -10, max: 10 },
			pitchOffset: ramps([-1, 1]),
			pulseWidth: ramps([0.2, 0.8]),
			gain: ramps([0.5, 1]),
			gate: full(true),
		};
		const program: SoundProgram = {
			gate: 'held',
			scale: Array.from({ length: 12 }, (_, i) => i),
			filter: {
				tables: { cutoff: full<NumberValue>([100, 900]), resonance: full<NumberValue>([1, 2]) },
				lfos: { cutoff: { hz: 1, depth: 1 } },
			},
			voices: Array.from({ length: 4 }, () => ({
				gain: 0.25,
				tables,
				lfos: { pitchOffset: { hz: 5, depth: 0.5 }, pulseWidth: { hz: 2, depth: 0.1 }, gain: { hz: 3, depth: 0.5 } },
			})),
		};
		const { context, synth, warnings } = await createSynth();
		// Several at once make the engine's memory grow.
		const loaded = [];
		for (let i = 0; i < 128; ++i) loaded.push(await synth.loadProgram(program));
		const [last] = loaded.slice(-1);
		assert.ok(last);
		const sound = synth.start(last);
		assert.ok(peak(await context.render(0.2)) > 0.05);
		assert.equal(sound.result, undefined);
		assert.deepEqual(warnings, []);
		synth.close();
	});
});
