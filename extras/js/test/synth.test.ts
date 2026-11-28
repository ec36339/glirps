// The public API against the real worklet script and wasm, in Node.

import assert from 'node:assert/strict';
import { readFile } from 'node:fs/promises';
import { describe, test } from 'node:test';

import { FakeContext, settle } from './fake-audio.js';
import {
	ProgramError,
	Synth,
	SynthError,
	waveforms,
	type SoundProgram,
	type SynthErrorCode,
	type Voice,
} from '../lib/glirps.js';

const wasmUrl = new URL('../lib/glirps-engine.wasm', import.meta.url);

async function createSynth(options: { sampleRate?: number; quantumFrames?: number } = {}) {
	const context = new FakeContext(options);
	const synth = await Synth.create(context.asAudioContext());
	const warnings: string[] = [];
	synth.onError = (message) => warnings.push(message);
	return { context, synth, warnings };
}

const timed = (voice: Voice = {}, releaseTick = 10): SoundProgram => ({ gate: { releaseTick }, voices: [voice] });
const held = (voice: Voice = {}): SoundProgram => ({ gate: 'held', voices: [voice] });

interface PlayOptions {
	readonly seconds?: number;
	readonly seed?: number | bigint;
	readonly sampleRate?: number;
	readonly quantumFrames?: number;
}

/** Plays one sound on a new synth and returns the first `seconds` of it. */
async function play(program: SoundProgram, options: PlayOptions = {}) {
	const { seconds = 0.5, seed = 0 } = options;
	const { context, synth, warnings } = await createSynth(options);
	const sound = synth.start(await synth.loadProgram(program), { seed });
	const samples = await context.render(seconds);
	assert.deepEqual(warnings, []);
	synth.close();
	return { samples, sound };
}

const peak = (samples: Float32Array) => samples.reduce((most, sample) => Math.max(most, Math.abs(sample)), 0);
const rms = (samples: Float32Array) => Math.sqrt(samples.reduce((sum, s) => sum + s * s, 0) / samples.length);
const between = (samples: Float32Array, from: number, to: number, rate = 48000) =>
	samples.subarray(Math.round(from * rate), Math.round(to * rate));
const risingCrossings = (samples: Float32Array) =>
	samples.reduce((count, s, i) => count + (i > 0 && s > 0 && (samples[i - 1] as number) <= 0 ? 1 : 0), 0);

async function rejectsWith(creation: Promise<unknown>, code: SynthErrorCode) {
	await assert.rejects(creation, (error) => error instanceof SynthError && error.code === code);
}

describe('Synth.create', () => {
	test('starts a synth with a master gain of 0.5', async () => {
		const { synth } = await createSynth();
		assert.equal(synth.output.gain.value, 0.5);
		synth.close();
	});

	test('takes the wasm as a copy of a buffer, or from a URL', async () => {
		const buffer = new Uint8Array(await readFile(wasmUrl)).buffer;
		const context = new FakeContext().asAudioContext();
		const creation = Synth.create(context, { wasm: buffer });
		new Uint8Array(buffer, 0, 4).fill(0);
		(await creation).close();
		assert.ok(buffer.byteLength > 0, 'the buffer was taken over');
		(await Synth.create(context, { wasm: wasmUrl, oversampling: 16 })).close();
	});

	test('rejects invalid options with a TypeError or a RangeError', async () => {
		const context = new FakeContext().asAudioContext();
		for (const oversampling of [0, 17, 1.5, NaN]) {
			await assert.rejects(Synth.create(context, { oversampling }), RangeError);
		}
		const invalid = [{ oversampling: '4' }, { wasm: 'glirps.wasm' }, { quality: 1 }, null];
		for (const options of invalid) {
			await assert.rejects(Synth.create(context, options as never), TypeError);
		}
	});

	test('reports a wasm file that cannot be fetched', async () => {
		const context = new FakeContext().asAudioContext();
		await rejectsWith(Synth.create(context, { wasm: new URL('./missing.wasm', import.meta.url) }), 'wasmLoad');
	});

	test('reports a wasm file that does not belong to the JavaScript', async () => {
		const context = new FakeContext().asAudioContext();
		const changed = new Uint8Array(await readFile(wasmUrl));
		changed[changed.length - 1] = (changed[changed.length - 1] as number) ^ 1;
		await rejectsWith(Synth.create(context, { wasm: changed.buffer }), 'wasmMismatch');
		await rejectsWith(Synth.create(context, { wasm: new ArrayBuffer(0) }), 'wasmMismatch');
	});

	test('reports a worklet that cannot be loaded, with its cause', async () => {
		const context = new FakeContext();
		context.moduleError = new Error('blocked');
		await assert.rejects(Synth.create(context.asAudioContext()),
			(error) => error instanceof SynthError && error.code === 'workletLoad'
				&& error.cause === context.moduleError);
	});

	test('reports an engine that cannot start, and cleans up', async () => {
		const context = new FakeContext({ sampleRate: 4000 });
		await rejectsWith(Synth.create(context.asAudioContext()), 'engineStart');
		assert.equal(context.nodes.at(-1)?.connected, false);
	});
});

describe('sounds', () => {
	test('a timed sound plays, ends by itself, and says so', async () => {
		const { context, synth, warnings } = await createSynth();
		const sound = synth.start(await synth.loadProgram(timed()));
		assert.equal(sound.result, undefined);
		const samples = await context.render(0.5);
		assert.ok(peak(between(samples, 0, 0.19)) > 0.1, 'silent while the gate is on');
		assert.equal(peak(between(samples, 0.3, 0.5)), 0, 'not silent after the release');
		assert.deepEqual(await sound.done, { reason: 'completed' });
		assert.equal(sound.result, await sound.done);
		sound.stop();
		await context.render(0.05);
		assert.deepEqual(sound.result, { reason: 'completed' });
		assert.deepEqual(warnings, []);
		synth.close();
	});

	for (const sampleRate of [44100, 48000, 96000]) {
		test(`the gate keeps its time at ${sampleRate} Hz`, async () => {
			// 50 ticks are one second.
			const { samples } = await play(timed({}, 50), { sampleRate, seconds: 1.2 });
			assert.ok(peak(between(samples, 0.97, 0.99, sampleRate)) > 0.1);
			assert.equal(peak(between(samples, 1.05, 1.2, sampleRate)), 0);
		});
	}

	test('a held sound plays until its gate closes', async () => {
		const { context, synth, warnings } = await createSynth();
		const program = await synth.loadProgram(held({ envelope: { releaseSeconds: 0.05 } }));
		assert.equal(program.held, true);
		const sound = synth.start(program);
		assert.ok(peak(await context.render(2)) > 0.1);
		assert.equal(sound.result, undefined);
		sound.setGate(false);
		const tail = await context.render(0.3);
		assert.equal(peak(between(tail, 0.2, 0.3)), 0);
		assert.deepEqual(sound.result, { reason: 'completed' });
		// Valid calls on an ended sound do nothing.
		sound.setGate(true);
		assert.equal(peak(await context.render(0.1)), 0);
		assert.deepEqual(warnings, []);
		synth.close();
	});

	test('a held sound can close and open its gate before it ends', async () => {
		const { context, synth } = await createSynth();
		const sound = synth.start(await synth.loadProgram(held({ envelope: { releaseSeconds: 1 } })));
		await context.render(0.2);
		sound.setGate(false);
		await context.render(0.1);
		sound.setGate(true);
		const samples = await context.render(1.5);
		assert.ok(peak(between(samples, 1.2, 1.5)) > 0.1);
		assert.equal(sound.result, undefined);
		synth.close();
	});

	test('a gate closed before the first render ends the sound silently', async () => {
		const { context, synth, warnings } = await createSynth();
		const sound = synth.start(await synth.loadProgram(held()));
		sound.setGate(false);
		assert.equal(peak(await context.render(0.2)), 0);
		assert.deepEqual(sound.result, { reason: 'completed' });
		assert.deepEqual(warnings, []);
		synth.close();
	});

	test('setGate needs a held program and a boolean', async () => {
		const { context, synth } = await createSynth();
		const oneShot = synth.start(await synth.loadProgram(timed()));
		assert.throws(() => oneShot.setGate(false), /held/);
		await context.render(0.5);
		assert.throws(() => oneShot.setGate(false), /held/);
		const sustained = synth.start(await synth.loadProgram(held()));
		assert.throws(() => sustained.setGate(0 as never), TypeError);
		synth.close();
	});

	test('stop and stopAll cut sounds off', async () => {
		const { context, synth, warnings } = await createSynth();
		const program = await synth.loadProgram(held());
		const [first, second, third] = [synth.start(program), synth.start(program), synth.start(program)];
		await context.render(0.1);
		first.stop();
		first.stop();
		await context.render(0.1);
		assert.deepEqual(first.result, { reason: 'stopped' });
		assert.equal(second.result, undefined);
		synth.stopAll();
		assert.equal(peak(await context.render(0.1)), 0);
		assert.deepEqual([second.result, third.result], [{ reason: 'stopped' }, { reason: 'stopped' }]);
		assert.deepEqual(warnings, []);
		synth.close();
	});

	test('the seventeenth sound is rejected', async () => {
		const { context, synth } = await createSynth();
		const program = await synth.loadProgram(held({ gain: 0.1 }));
		const sounds = Array.from({ length: 17 }, () => synth.start(program));
		await context.render(0.1);
		assert.deepEqual(sounds.map((sound) => sound.result?.reason), [...Array(16).fill(undefined), 'rejected']);
		assert.equal(sounds[16]?.result?.message, 'too many sounds are playing');
		synth.close();
	});

	test('rapid replacement never runs out of slots', async () => {
		const { context, synth, warnings } = await createSynth();
		const program = await synth.loadProgram(held());
		// Many times the engine's instance slots, which are free again only
		// after a render.
		const sounds = Array.from({ length: 100 }, () => {
			const sound = synth.start(program);
			sound.stop();
			return sound;
		});
		const kept = synth.start(program);
		assert.ok(peak(await context.render(0.2)) > 0.1);
		assert.ok(sounds.every((sound) => sound.result?.reason === 'stopped'));
		assert.equal(kept.result, undefined);
		assert.deepEqual(warnings, []);
		synth.close();
	});

	test('a gate change reaches a sound that waits for a slot', async () => {
		const { context, synth, warnings } = await createSynth();
		const program = await synth.loadProgram(held());
		for (let i = 0; i < 40; ++i) synth.start(program).stop();
		const waiting = synth.start(program);
		waiting.setGate(false);
		await context.render(0.2);
		assert.deepEqual(waiting.result, { reason: 'completed' });
		assert.deepEqual(warnings, []);
		synth.close();
	});

	test('does not depend on the size of the render quantum', async () => {
		const program = timed({ waveform: 'noise' });
		const { samples: usual } = await play(program, { seed: 7 });
		for (const quantumFrames of [1, 100, 480]) {
			const { samples } = await play(program, { seed: 7, quantumFrames });
			assert.deepEqual(samples.subarray(0, 24000), usual.subarray(0, 24000), `${quantumFrames} frames`);
		}
	});
});

describe('what reaches the engine', () => {
	test('the base pitch', async () => {
		// One second of a triangle, once its start has passed.
		const cycles = async (semitone: number, cents = 0) => {
			const program: SoundProgram = {
				gate: 'held', basePitch: { semitone, cents }, voices: [{ waveform: 'triangle' }],
			};
			return risingCrossings(between((await play(program, { seconds: 1.1 })).samples, 0.1, 1.1));
		};
		const a3 = await cycles(45);
		const a4 = await cycles(57);
		assert.ok(Math.abs(a3 - 220) <= 2, `A-3 has ${a3} cycles a second`);
		assert.ok(Math.abs(a4 - 440) <= 2, `A-4 has ${a4} cycles a second`);
		assert.ok(Math.abs((await cycles(45, 1200)) - a4) <= 2);
	});

	test('each waveform', async () => {
		const renders: Float32Array[] = [];
		for (const waveform of waveforms) renders.push((await play(held({ waveform }))).samples);
		for (const [i, samples] of renders.entries()) {
			assert.ok(rms(samples) > 0.01, waveforms[i]);
			for (const other of renders.slice(i + 1)) assert.notDeepEqual(samples, other);
		}
	});

	/** The fraction of samples above zero, which follows a pulse's width. */
	const highShare = (samples: Float32Array) => samples.filter((s) => s > 0).length / samples.length;

	test('the pulse width', async () => {
		const narrow = highShare((await play(held({ pulseWidth: 0.125 }))).samples);
		const wide = highShare((await play(held({ pulseWidth: 0.875 }))).samples);
		assert.ok(Math.abs(wide - narrow) > 0.5, `${narrow} and ${wide}`);
	});

	test('the voice gain and the output gain', async () => {
		const level = async (program: SoundProgram) => rms((await play(program)).samples);
		const full = await level(held());
		assert.ok(Math.abs((await level(held({ gain: 0.25 }))) / full - 0.25) < 0.02);
		assert.equal(await level(held({ gain: 0 })), 0);
		// The default grit profile quantizes the output gain coarsely.
		const quiet = (await level({ ...held(), outputGain: 0.5 })) / full;
		assert.ok(quiet > 0.4 && quiet < 0.6, `${quiet}`);
		assert.equal(await level({ ...held(), outputGain: 0 }), 0);
	});

	test('a second, third, and fourth voice', async () => {
		let previous = 0;
		for (let count = 1; count <= 4; ++count) {
			const voices: Voice[] = Array.from({ length: count }, () => ({ gain: 0.25 }));
			const level = rms((await play({ gate: 'held', voices })).samples);
			assert.ok(level > previous * 1.2, `${count} voices: ${level} after ${previous}`);
			previous = level;
		}
	});

	test('the attack time', async () => {
		const { samples } = await play(held({ envelope: { attackSeconds: 0.4 } }));
		const early = peak(between(samples, 0.05, 0.1));
		const late = peak(between(samples, 0.4, 0.5));
		assert.ok(early < late * 0.35, `${early} and ${late}`);
	});

	test('the decay time and the sustain level', async () => {
		const envelope = { decaySeconds: 0.2, sustainLevel: 0.25 };
		const { samples } = await play(held({ envelope }));
		const sustained = rms(between(samples, 0.35, 0.5));
		const full = rms(between((await play(held())).samples, 0.35, 0.5));
		assert.ok(Math.abs(sustained / full - 0.25) < 0.03, `${sustained / full}`);
		const slow = await play(held({ envelope: { ...envelope, decaySeconds: 0.4 } }));
		assert.ok(rms(between(slow.samples, 0.05, 0.15)) > rms(between(samples, 0.05, 0.15)) * 1.2);
	});

	test('the release time', async () => {
		const { samples } = await play(timed({ envelope: { releaseSeconds: 0.5 } }), { seconds: 1 });
		assert.ok(peak(between(samples, 0.3, 0.4)) > 0.005, 'released too fast');
		assert.equal(peak(between(samples, 0.8, 1)), 0);
	});

	test('the seed', async () => {
		const noise = async (seed: number | bigint) => (await play(held({ waveform: 'noise' }), { seed })).samples;
		assert.deepEqual(await noise(5), await noise(5n));
		assert.notDeepEqual(await noise(5), await noise(6));
	});

	// Noise uses only part of a seed (#25), so the sound cannot show that both
	// halves arrive.
	test('both halves of a 64-bit seed', async () => {
		const { context, synth, warnings } = await createSynth();
		const program = await synth.loadProgram(held());
		const port = context.nodes.at(-1)?.port;
		assert.ok(port);
		const seeds: unknown[] = [];
		const post = port.postMessage;
		port.postMessage = (message, transfer) => {
			const { type, seedLow, seedHigh } = message as Record<string, unknown>;
			if (type === 'start') seeds.push([seedLow, seedHigh]);
			post(message, transfer);
		};
		for (const seed of [(7n << 32n) | 5n, (1n << 64n) - 1n, Number.MAX_SAFE_INTEGER]) {
			synth.start(program, { seed }).stop();
		}
		await context.render(0.05);
		assert.deepEqual(seeds, [[5, 7], [0xffffffff, 0xffffffff], [0xffffffff, 0x1fffff]]);
		assert.deepEqual(warnings, []);
		synth.close();
	});
});

describe('programs', () => {
	test('an invalid program rejects with a ProgramError', async () => {
		const { synth } = await createSynth();
		await assert.rejects(synth.loadProgram({ gate: 'held', voices: [] }),
			(error) => error instanceof ProgramError && error.errors[0]?.path === 'voices');
		synth.close();
	});

	test('128 programs fit, and disposing frees a slot', async () => {
		const { synth, warnings } = await createSynth();
		const programs = [];
		for (let i = 0; i < 128; ++i) programs.push(await synth.loadProgram(held()));
		await assert.rejects(synth.loadProgram(held()), /no free program slot/);
		const [first] = programs;
		assert.ok(first);
		first.dispose();
		first.dispose();
		assert.equal(first.disposed, true);
		await synth.loadProgram(timed());
		assert.deepEqual(warnings, []);
		synth.close();
	});

	test('a disposed program keeps playing, and holds its slot until then', async () => {
		const { context, synth, warnings } = await createSynth();
		const first = await synth.loadProgram(held());
		for (let i = 1; i < 128; ++i) await synth.loadProgram(held());
		const sound = synth.start(first);
		first.dispose();
		assert.ok(peak(await context.render(0.1)) > 0.1);
		await assert.rejects(synth.loadProgram(held()), /no free program slot/);
		assert.throws(() => synth.start(first), /disposed/);
		sound.stop();
		await context.render(0.1);
		await synth.loadProgram(held());
		assert.deepEqual(warnings, []);
		synth.close();
	});

	test('start rejects invalid arguments', async () => {
		const { synth } = await createSynth();
		const program = await synth.loadProgram(held());
		const other = await createSynth();
		const foreign = await other.synth.loadProgram(held());
		for (const bad of [foreign, { held: true, disposed: false, dispose() {} }, undefined]) {
			assert.throws(() => synth.start(bad as never), TypeError);
		}
		for (const seed of [-1, 1.5, 2 ** 53, NaN, -1n, 1n << 64n]) {
			assert.throws(() => synth.start(program, { seed }), RangeError, String(seed));
		}
		assert.throws(() => synth.start(program, { seed: '1' as never }), TypeError);
		assert.throws(() => synth.start(program, { at: 1 } as never), /options.at is not a supported option/);
		other.synth.close();
		synth.close();
	});
});

describe('closing and failing', () => {
	test('close ends every sound, and later calls fail or do nothing', async () => {
		const { context, synth } = await createSynth();
		const program = await synth.loadProgram(held());
		const sound = synth.start(program);
		await context.render(0.1);
		const pending = synth.loadProgram(held());
		synth.close();
		synth.close();
		assert.equal(sound.result?.reason, 'closed');
		await assert.rejects(pending, /closed/);
		await assert.rejects(synth.loadProgram(held()), /closed/);
		assert.throws(() => synth.start(program), /closed/);
		synth.stopAll();
		sound.stop();
		sound.setGate(false);
		program.dispose();
		await settle();
		const node = context.nodes.at(-1);
		assert.equal(node?.connected, false);
		assert.equal(node?.processor.process([], [[new Float32Array(128)]]), false);
	});

	test('a failed audio processor fails every sound and reports it', async () => {
		const { context, synth, warnings } = await createSynth();
		const program = await synth.loadProgram(held());
		const sound = synth.start(program);
		context.nodes.at(-1)?.onprocessorerror?.();
		assert.deepEqual(await sound.done, { reason: 'failed', message: 'the audio processor stopped' });
		assert.deepEqual(warnings, ['the audio processor stopped']);
		assert.throws(() => synth.start(program), /failed/);
	});
});
