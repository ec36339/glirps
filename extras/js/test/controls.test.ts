// Live controls, calls scheduled with `at`, and the engine's statistics.

import assert from 'node:assert/strict';
import { describe, test } from 'node:test';

import { between, createSynth, firstSound, held, peak, play, risingCrossings, rms, timed } from './play.js';
import type { Controls, SoundProgram } from '../lib/glirps.js';

const rate = 48000;
const tone: SoundProgram = { gate: 'held', basePitch: { semitone: 45 }, voices: [{ waveform: 'triangle' }] };
const saw: SoundProgram = { gate: 'held', voices: [{ waveform: 'sawtooth' }] };
const near = (value: number, expected: number, tolerance: number) =>
	assert.ok(Math.abs(value - expected) <= tolerance, `${value} is not ${expected}`);
const frequency = (samples: Float32Array) => risingCrossings(samples) / (samples.length / rate);
/** A base tick and a block of the engine, in seconds. */
const controlDelay = 0.02 + 64 / rate;

/** A synth playing one sound, whose output is taken in spans of time. */
async function playing(program: SoundProgram) {
	const { context, synth, warnings } = await createSynth();
	const loaded = await synth.loadProgram(program);
	const sound = synth.start(loaded);
	/** Renders `seconds` and returns them without the first `skip`. */
	const next = async (seconds = 0.4, skip = 0.1) => (await context.render(seconds)).subarray(skip * rate);
	const close = () => {
		assert.deepEqual(warnings, []);
		synth.close();
	};
	return { context, synth, program: loaded, sound, next, close };
}

describe('live controls', () => {
	test('the pitch, until it is reset', async () => {
		const { sound, next, close } = await playing(tone);
		near(frequency(await next()), 220, 5);
		sound.updateControls({ pitchCents: 1200 });
		near(frequency(await next()), 440, 5);
		sound.updateControls({});
		near(frequency(await next()), 440, 5);
		sound.resetControls(['pitchCents']);
		near(frequency(await next()), 220, 5);
		close();
	});

	test('the cutoff', async () => {
		const { sound, next, close } = await playing(saw);
		const open = rms(await next());
		sound.updateControls({ cutoffHz: 60 });
		assert.ok(rms(await next()) < open * 0.7);
		sound.resetControls();
		near(rms(await next()), open, open * 0.05);
		close();
	});

	test('the gain multiplier, which does not end the sound', async () => {
		const { sound, next, close } = await playing(saw);
		const full = rms(await next());
		sound.updateControls({ gainMultiplier: 0 });
		assert.equal(peak(await next()), 0);
		assert.equal(sound.result, undefined);
		sound.updateControls({ gainMultiplier: 1 });
		near(rms(await next()), full, full * 0.05);
		close();
	});

	test('a reset of some controls keeps the others', async () => {
		const { sound, next, close } = await playing(tone);
		sound.updateControls({ pitchCents: 1200, gainMultiplier: 0 });
		await next();
		sound.resetControls(['gainMultiplier']);
		near(frequency(await next()), 440, 5);
		sound.resetControls([]);
		near(frequency(await next()), 440, 5);
		close();
	});

	test('take effect within a base tick, also with a tick multiplier', async () => {
		for (const tickMultiplier of [1, 16]) {
			const { context, sound, close } = await playing({ ...saw, grit: { tickMultiplier } });
			await context.render(0.1);
			sound.updateControls({ gainMultiplier: 0 });
			const samples = await context.render(0.1);
			assert.equal(peak(samples.subarray(Math.ceil((controlDelay + 64 / rate) * rate))), 0);
			close();
		}
	});

	test('apply from the start of a sound', async () => {
		const started = async (controls: Controls, program = tone) => (await play(program, { controls })).samples;
		near(frequency(between(await started({ pitchCents: 1200 }), 0.1, 0.5)), 440, 5);
		assert.equal(peak(await started({ gainMultiplier: 0 })), 0);
		assert.ok(rms(await started({ cutoffHz: 60 }, saw)) < rms(await started({}, saw)) * 0.7);
		// A flagged value of 0 is one, not an omission.
		assert.notDeepEqual(await started({ pitchCents: 0, gainMultiplier: 0.5 }), await started({}));
	});

	test('reach a sound that waits for a slot', async () => {
		const { context, synth, warnings } = await createSynth();
		const program = await synth.loadProgram(tone);
		// Stopped sounds hold the engine's slots until it renders.
		for (let i = 0; i < 40; ++i) synth.start(program).stop();
		const started = synth.start(program, { controls: { pitchCents: 1200, gainMultiplier: 0 } });
		started.updateControls({ cutoffHz: 20000 });
		started.resetControls(['gainMultiplier']);
		const samples = await context.render(0.5);
		near(frequency(between(samples, 0.1, 0.5)), 440, 5);
		assert.equal(started.result, undefined);
		assert.deepEqual(warnings, []);
		synth.close();
	});

	test('check their arguments, also once the sound has ended', async () => {
		const { context, synth, sound, close } = await playing(tone);
		const check = () => {
			for (const controls of [{ pitchCents: 4801 }, { cutoffHz: 19 }, { gainMultiplier: -1 },
				{ gainMultiplier: NaN }]) {
				assert.throws(() => sound.updateControls(controls), RangeError, JSON.stringify(controls));
			}
			for (const bad of [{ pitch: 1 }, { pitchCents: '1' }, undefined, null]) {
				assert.throws(() => sound.updateControls(bad as never), TypeError);
			}
			assert.throws(() => sound.resetControls(['gain'] as never), TypeError);
			assert.throws(() => sound.resetControls('pitchCents' as never), TypeError);
			assert.throws(() => sound.updateControls({}, { at: -1 }), RangeError);
			assert.throws(() => sound.resetControls([], { when: 1 } as never), TypeError);
			assert.throws(() => sound.setGate(true, { at: NaN }), RangeError);
			assert.throws(() => sound.stop({ at: '1' } as never), TypeError);
			assert.throws(() => synth.setGritScale(1.1), RangeError);
			assert.throws(() => synth.setGritScale('0' as never), TypeError);
		};
		check();
		sound.stop();
		await context.render(0.1);
		check();
		sound.updateControls({ pitchCents: 1 });
		sound.resetControls();
		await context.render(0.1);
		assert.throws(() => synth.start({} as never), TypeError);
		close();
	});

	test('start checks its controls and its time', async () => {
		const { synth, program, close } = await playing(tone);
		assert.throws(() => synth.start(program, { controls: { pitchCents: -4801 } }),
			/options.controls.pitchCents must be from -4800 to 4800/);
		assert.throws(() => synth.start(program, { controls: 1 } as never), TypeError);
		assert.throws(() => synth.start(program, { at: Infinity }), RangeError);
		close();
	});
});

describe('scheduled calls', () => {
	/** The time of the first sound, in seconds. */
	const onset = (samples: Float32Array) => firstSound(samples) / rate;
	/** How far from its time a start or a stop may be: half a block, which is 32 frames. */
	const tolerance = 32.5 / rate;
	/** How long a sound that starts at once takes to be heard. */
	const attack = async () => onset((await play(saw)).samples);

	for (const quantumFrames of [128, 100]) {
		test(`a start and a stop keep their times, with quanta of ${quantumFrames} frames`, async () => {
			const { context, synth, warnings } = await createSynth({ quantumFrames });
			const sound = synth.start(await synth.loadProgram(saw), { at: 0.25 });
			sound.stop({ at: 0.4 });
			const samples = await context.render(0.6);
			near(onset(samples), 0.25 + (await attack()), tolerance);
			assert.ok(peak(between(samples, 0.35, 0.399)) > 0.1);
			assert.equal(peak(between(samples, 0.4 + tolerance, 0.6)), 0);
			assert.deepEqual(sound.result, { reason: 'stopped' });
			assert.equal((await synth.debugStats()).late, 0);
			assert.deepEqual(warnings, []);
			synth.close();
		});
	}

	test('a time of the context, not of the sound', async () => {
		const { context, synth } = await createSynth();
		const program = await synth.loadProgram(saw);
		await context.render(0.5);
		synth.start(program, { at: context.currentTime + 0.2 });
		near(onset(await context.render(0.5)), 0.2 + (await attack()), tolerance);
		synth.close();
	});

	test('the gate and the controls change at their times', async () => {
		const { context, sound, close } = await playing({ ...tone, voices: [{ waveform: 'triangle' }] });
		sound.updateControls({ pitchCents: 1200 }, { at: 0.3 });
		sound.resetControls(['pitchCents'], { at: 0.6 });
		sound.setGate(false, { at: 0.9 });
		const samples = await context.render(1.2);
		near(frequency(between(samples, 0.1, 0.29)), 220, 8);
		near(frequency(between(samples, 0.3 + controlDelay, 0.59)), 440, 8);
		near(frequency(between(samples, 0.6 + controlDelay, 0.89)), 220, 8);
		assert.ok(peak(between(samples, 0.85, 0.89)) > 0.1);
		assert.equal(peak(between(samples, 0.96, 1.2)), 0);
		assert.deepEqual(sound.result, { reason: 'completed' });
		close();
	});

	test('calls run in the order of their times', async () => {
		const { context, sound, close } = await playing(tone);
		// Made in the opposite order.
		sound.updateControls({ pitchCents: -1200 }, { at: 0.5 });
		sound.updateControls({ pitchCents: 1200 }, { at: 0.25 });
		const samples = await context.render(0.8);
		near(frequency(between(samples, 0.3, 0.49)), 440, 8);
		near(frequency(between(samples, 0.55, 0.8)), 110, 8);
		close();
	});

	test('calls on a sound that waits for its start apply at the start', async () => {
		const { context, synth, warnings } = await createSynth();
		const sound = synth.start(await synth.loadProgram(tone), { at: 0.2 });
		sound.updateControls({ pitchCents: 1200 });
		// A call for earlier than the start waits for it too.
		sound.resetControls(['gainMultiplier'], { at: 0.1 });
		const samples = await context.render(0.7);
		assert.equal(peak(between(samples, 0, 0.19)), 0);
		near(frequency(between(samples, 0.3, 0.7)), 440, 8);
		assert.deepEqual(warnings, []);
		synth.close();
	});

	test('a gate closed before a scheduled start ends the sound silently', async () => {
		const { context, synth, warnings } = await createSynth();
		const sound = synth.start(await synth.loadProgram(held()), { at: 0.2 });
		sound.setGate(false);
		assert.equal(peak(await context.render(0.5)), 0);
		assert.deepEqual(sound.result, { reason: 'completed' });
		assert.deepEqual(warnings, []);
		synth.close();
	});

	test('a stop without a time cancels a waiting start and what follows it', async () => {
		const { context, synth, warnings } = await createSynth();
		const program = await synth.loadProgram(held());
		const cancelled = synth.start(program, { at: 0.2 });
		cancelled.setGate(false, { at: 0.3 });
		cancelled.stop({ at: 0.4 });
		cancelled.stop();
		await context.render(0.05);
		assert.deepEqual(cancelled.result, { reason: 'stopped' });
		const all = [synth.start(program, { at: 0.5 }), synth.start(program, { at: 60 })];
		synth.stopAll();
		assert.equal(peak(await context.render(0.8)), 0);
		assert.deepEqual(all.map((sound) => sound.result?.reason), ['stopped', 'stopped']);
		assert.equal((await synth.debugStats()).peak, 0);
		assert.deepEqual(warnings, []);
		synth.close();
	});

	test('a stop without a time cancels the calls of a playing sound', async () => {
		const { context, sound, close } = await playing(saw);
		sound.updateControls({ gainMultiplier: 0 }, { at: 0.3 });
		await context.render(0.1);
		sound.stop();
		await context.render(0.5);
		assert.deepEqual(sound.result, { reason: 'stopped' });
		close();
	});

	test('a past time means now, and counts as late', async () => {
		const { context, synth, warnings } = await createSynth();
		const program = await synth.loadProgram(saw);
		await context.render(0.2);
		const sound = synth.start(program, { at: 0.1 });
		near(onset(await context.render(0.1)), await attack(), tolerance);
		assert.equal((await synth.debugStats()).late, 1);
		sound.stop({ at: 0 });
		await context.render(0.05);
		assert.deepEqual(sound.result, { reason: 'stopped' });
		assert.equal((await synth.debugStats()).late, 1);
		assert.deepEqual(warnings, []);
		synth.close();
	});

	test('a disposed program stays until its waiting sounds have ended', async () => {
		const { context, synth, warnings } = await createSynth();
		const first = await synth.loadProgram(held());
		for (let i = 1; i < 128; ++i) await synth.loadProgram(held());
		const sounds = [synth.start(first, { at: 0.2 }), synth.start(first, { at: 0.4 })];
		first.dispose();
		await assert.rejects(synth.loadProgram(held()), /no free program slot/);
		assert.ok(peak(between(await context.render(0.3), 0.21, 0.3)) > 0.1);
		await assert.rejects(synth.loadProgram(held()), /no free program slot/);
		await context.render(0.2);
		for (const sound of sounds) sound.stop();
		await context.render(0.1);
		await synth.loadProgram(held());
		assert.deepEqual(warnings, []);
		synth.close();
	});

	test('a disposed program whose waiting start is cancelled frees its slot', async () => {
		const { context, synth, warnings } = await createSynth();
		const first = await synth.loadProgram(held());
		for (let i = 1; i < 128; ++i) await synth.loadProgram(held());
		const sound = synth.start(first, { at: 10 });
		first.dispose();
		sound.stop();
		await context.render(0.05);
		await synth.loadProgram(held());
		assert.deepEqual(warnings, []);
		synth.close();
	});

	test('a scheduled sound can be rejected, which drops its calls', async () => {
		const { context, synth, warnings } = await createSynth();
		const program = await synth.loadProgram(held({ gain: 0.1 }));
		const sounds = Array.from({ length: 17 }, () => synth.start(program, { at: 0.1 }));
		sounds[16]?.stop({ at: 0.2 });
		await context.render(0.3);
		assert.equal(sounds[16]?.result?.reason, 'rejected');
		assert.equal((await synth.debugStats()).rejected, 1);
		assert.deepEqual(warnings, []);
		synth.close();
	});

	test('scheduled notes in a row reuse the same program', async () => {
		const { context, synth, warnings } = await createSynth();
		const program = await synth.loadProgram(timed({}, 64));
		const sounds = Array.from({ length: 40 }, (_, i) => synth.start(program, { at: i * 0.1 }));
		program.dispose();
		const samples = await context.render(4.2);
		const first = onset(samples);
		for (let i = 1; i < 40; ++i) {
			// Each after the silence that the one before it left.
			const from = i * 0.1 - 0.01;
			near(from + onset(between(samples, from, from + 0.06)), i * 0.1 + first, tolerance);
		}
		assert.ok(sounds.every((sound) => sound.result?.reason === 'completed'));
		assert.deepEqual(warnings, []);
		synth.close();
	});

	test('close ends the waiting sounds', async () => {
		const { synth } = await createSynth();
		const sound = synth.start(await synth.loadProgram(held()), { at: 5 });
		synth.close();
		assert.equal(sound.result?.reason, 'closed');
		synth.setGritScale(0);
		await assert.rejects(synth.debugStats(), /closed/);
	});
});

describe('debugStats', () => {
	test('counts from one call to the next', async () => {
		const { context, synth, next, close } = await playing(saw);
		const samples = await next(0.2, 0);
		const stats = await synth.debugStats();
		near(stats.peak, peak(samples), 1e-6);
		assert.deepEqual({ ...stats, peak: 0 }, { peak: 0, nonFinite: 0, rejected: 0, late: 0 });
		assert.deepEqual(await synth.debugStats(), { peak: 0, nonFinite: 0, rejected: 0, late: 0 });
		await context.render(0.1);
		assert.ok((await synth.debugStats()).peak > 0.1);
		close();
	});
});
