// Live controls, calls scheduled with `at`, and the engine's statistics.

import assert from 'node:assert/strict';
import { describe, test } from 'node:test';

import {
	between,
	createSynth,
	exact,
	firstSound,
	held,
	peak,
	play,
	risingCrossings,
	rms,
	testOutputStage,
	timed,
} from './play.js';
import {
	raisedSustainModes,
	type Controls,
	type CreateOptions,
	type OutputStage,
	type SoundProgram,
	type StartOptions,
} from '../lib/glirps.js';

const rate = 48000;
const tone: SoundProgram = { gate: 'held', basePitch: { semitone: 45 }, voices: [{ waveform: 'triangle' }] };
const saw: SoundProgram = { gate: 'held', voices: [{ waveform: 'sawtooth' }] };
const silent = (samples: Float32Array) => peak(samples) < 1e-6;
const near = (value: number, expected: number, tolerance: number) =>
	assert.ok(Math.abs(value - expected) <= tolerance, `${value} is not ${expected}`);
const frequency = (samples: Float32Array) => risingCrossings(samples) / (samples.length / rate);
/** A base tick and a block of the engine, in seconds. */
const controlDelay = 0.02 + 64 / rate;

/** A synth playing one sound, whose output is taken in spans of time. */
async function playing(program: SoundProgram, create: CreateOptions = {}) {
	const { context, synth, warnings } = await createSynth({}, create);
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

	test('the pitch glides over the glide time, which a control can replace', async () => {
		const { sound, next, close } = await playing({ ...tone, pitchGlideSeconds: 0.4 });
		near(frequency(await next()), 220, 5);
		sound.updateControls({ pitchCents: 1200 });
		// Half way through the glide, then past its end.
		const gliding = frequency(await next(0.2, 0));
		assert.ok(gliding > 260 && gliding < 400, `${gliding} Hz`);
		near(frequency(await next(0.5, 0.3)), 440, 5);
		sound.updateControls({ pitchGlideSeconds: 0, pitchCents: 0 });
		near(frequency(await next(0.2, 0.05)), 220, 5);
		close();
	});

	test('the pitch of one voice glides over its own glide time', async () => {
		const { sound, next, close } = await playing(tone);
		sound.updateControls({ voices: [{ pitchGlideSeconds: 0.4, pitchCents: 1200 }] });
		const gliding = frequency(await next(0.2, 0));
		assert.ok(gliding > 260 && gliding < 400, `${gliding} Hz`);
		near(frequency(await next(0.5, 0.3)), 440, 5);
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
		// Checks that the sound falls silent.
		const { sound, next, close } = await playing(saw, exact);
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
			// Checks that the sound falls silent.
			const { context, sound, close } = await playing({ ...saw, grit: { tickMultiplier } }, exact);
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

describe('per-voice controls', () => {
	const pulse: SoundProgram = { gate: 'held', basePitch: { semitone: 45 }, voices: [{ waveform: 'pulse' }] };
	const duo: SoundProgram = {
		gate: 'held', basePitch: { semitone: 45 }, voices: [{ waveform: 'triangle' }, { waveform: 'triangle' }],
	};
	const mean = (samples: Float32Array) => samples.reduce((sum, sample) => sum + sample, 0) / samples.length;

	test('the pitch of one voice, until it is reset', async () => {
		const { sound, next, close } = await playing(duo);
		sound.updateControls({ voices: [{ gainMultiplier: 0 }, undefined] });
		near(frequency(await next()), 220, 5);
		sound.updateControls({ voices: [undefined, { pitchCents: 1200 }] });
		// Voice 0 is silent, so voice 1 is the only one heard.
		near(frequency(await next()), 440, 5);
		sound.updateControls({ voices: [{ gainMultiplier: 1 }, { gainMultiplier: 0 }] });
		near(frequency(await next()), 220, 5);
		sound.updateControls({ voices: [{ pitchCents: 1200 }] });
		near(frequency(await next()), 440, 5);
		sound.resetVoiceControls(0, ['pitchCents']);
		near(frequency(await next()), 220, 5);
		close();
	});

	test('the pulse width of one voice, until it is reset', async () => {
		// Measures the pulse width by the DC offset, which the output stage removes.
		const { sound, next, close } = await playing(pulse, exact);
		near(mean(await next()), 0, 0.01);
		sound.updateControls({ voices: [{ pulseWidth: 0.4 }] });
		assert.ok(mean(await next()) > 0.15);
		sound.updateControls({ voices: [{ pulseWidth: -0.4 }] });
		assert.ok(mean(await next()) < -0.15);
		sound.resetVoiceControls(0, ['pulseWidth']);
		near(mean(await next()), 0, 0.01);
		close();
	});

	test('the gain of one voice, which does not end the sound', async () => {
		const { sound, next, close } = await playing(duo);
		sound.updateControls({ voices: [{ gainMultiplier: 0 }, { gainMultiplier: 0 }] });
		assert.ok(silent(await next()));
		assert.equal(sound.result, undefined);
		// One of the two voices is back, which is what a single voice sounds like.
		const single = rms((await play(tone, { seconds: 0.4 })).samples.subarray(0.1 * rate));
		sound.resetVoiceControls(0, ['gainMultiplier']);
		near(rms(await next()), single, single * 0.05);
		close();
	});

	test('the waveform of one voice, until it is reset', async () => {
		const { sound, next, close } = await playing(tone);
		near(frequency(await next()), 220, 5);
		sound.updateControls({ voices: [{ waveform: 'noise' }] });
		assert.ok(frequency(await next()) > 500);
		sound.updateControls({ voices: [{ waveform: 'sawtooth' }] });
		near(frequency(await next()), 220, 5);
		sound.resetVoiceControls(0, ['waveform']);
		near(frequency(await next()), 220, 5);
		close();
	});

	test('the routing of one voice around the shared filter', async () => {
		const { sound, next, close } = await playing(saw);
		const open = rms(await next());
		sound.updateControls({ cutoffHz: 60 });
		assert.ok(rms(await next()) < open * 0.2);
		sound.updateControls({ voices: [{ bypassFilter: true }] });
		near(rms(await next()), open, open * 0.05);
		sound.updateControls({ voices: [{ bypassFilter: false }] });
		assert.ok(rms(await next()) < open * 0.2);
		sound.updateControls({ voices: [{ bypassFilter: true }] });
		await next();
		sound.resetVoiceControls(0, ['bypassFilter']);
		assert.ok(rms(await next()) < open * 0.2);
		close();
	});

	test('the gate of one voice, until it is reset', async () => {
		const { sound, next, close } = await playing(duo);
		const both = rms(await next());
		const single = rms((await play(tone, { seconds: 0.4 })).samples.subarray(0.1 * rate));
		sound.updateControls({ voices: [undefined, { gate: false }] });
		near(rms(await next()), single, single * 0.05);
		assert.equal(sound.result, undefined);
		// Opening it starts a new attack.
		sound.updateControls({ voices: [undefined, { gate: true }] });
		near(rms(await next()), both, both * 0.05);
		sound.updateControls({ voices: [{ gate: false }, { gate: false }] });
		assert.ok(silent(await next()));
		// The voices' own gates close the sound's gate no more than they hold it open.
		assert.equal(sound.result, undefined);
		sound.resetVoiceControls(0, ['gate']);
		near(rms(await next()), single, single * 0.05);
		sound.resetControls(['voices']);
		near(rms(await next()), both, both * 0.05);
		close();
	});

	test('the gate of a voice on a timed sound, which still ends at its release time', async () => {
		const timedTone: SoundProgram = { ...timed({ waveform: 'triangle' }, 640), basePitch: { semitone: 45 } };
		// Checks that the sound falls silent.
		const { sound, next, close } = await playing(timedTone, exact);
		await next(0.1, 0);
		sound.updateControls({ voices: [{ gate: false }] });
		assert.ok(silent(await next(0.2, 0.1)));
		sound.updateControls({ voices: [{ gate: true }] });
		assert.ok(peak(await next(0.1, 0.05)) > 0.1);
		// After its release time, an open voice gate does not hold the sound open.
		await next(1, 0);
		assert.equal(sound.result?.reason, 'completed');
		close();
	});

	test('a reset of one voice keeps the others, and a reset of all voices does not', async () => {
		const { sound, next, close } = await playing(duo);
		const single = rms((await play(tone, { seconds: 0.4 })).samples.subarray(0.1 * rate));
		sound.updateControls({ voices: [{ gainMultiplier: 0 }, { gainMultiplier: 0 }] });
		assert.ok(silent(await next()));
		sound.resetVoiceControls(1);
		near(rms(await next()), single, single * 0.05);
		sound.resetVoiceControls(0, []);
		near(rms(await next()), single, single * 0.05);
		sound.updateControls({ voices: [{ gainMultiplier: 0 }, { gainMultiplier: 0 }] });
		assert.ok(silent(await next()));
		sound.resetControls(['pitchCents']);
		assert.ok(silent(await next()));
		sound.resetControls(['voices']);
		assert.ok(peak(await next()) > 0.1);
		close();
	});

	test('do not restart the envelope', async () => {
		// A slow attack: a retrigger would start the rise again, and be much quieter.
		const slow: SoundProgram = { gate: 'held', voices: [{ waveform: 'triangle', envelope: { attackSeconds: 1 } }] };
		const changed = await playing(slow);
		const reference = await playing({ ...slow, voices: [{ ...slow.voices[0], waveform: 'sawtooth' }] });
		await changed.next(0.6, 0);
		await reference.next(0.6, 0);
		changed.sound.updateControls({ voices: [{ waveform: 'sawtooth' }] });
		const after = rms(await changed.next(0.3, 0.1));
		near(after, rms(await reference.next(0.3, 0.1)), after * 0.1);
		changed.sound.updateControls({ voices: [{ bypassFilter: true }] });
		assert.ok(rms(await changed.next(0.3, 0.1)) > after * 0.9);
		changed.close();
		reference.close();
	});
});

describe('ring modulation and hard sync controls', () => {
	/** A sawtooth that may be ring-modulated or synced to a silent voice an octave above it. */
	const routed = (routing: object): SoundProgram => ({
		gate: 'held', basePitch: { semitone: 45 },
		voices: [{ waveform: 'sawtooth', ...routing }, { waveform: 'triangle', gain: 0 }],
	});
	const octaveUp = { voices: [undefined, { pitchCents: 1200 }] };

	test('the ring modulation of one voice, until it is reset', async () => {
		const plain = await playing(routed({}));
		plain.sound.updateControls(octaveUp);
		const open = rms(await plain.next());
		plain.close();
		const { sound, next, close } = await playing(routed({ ringModSource: 1 }));
		sound.updateControls(octaveUp);
		const modulated = rms(await next());
		assert.ok(Math.abs(modulated - open) > open * 0.1, 'modulated');
		sound.updateControls({ voices: [{ ringMod: false }] });
		near(rms(await next()), open, open * 0.02);
		sound.updateControls({ voices: [{ ringMod: true }] });
		near(rms(await next()), modulated, modulated * 0.02);
		sound.updateControls({ voices: [{ ringMod: false }] });
		await next();
		sound.resetVoiceControls(0, ['ringMod']);
		near(rms(await next()), modulated, modulated * 0.02);
		close();
	});

	test('the hard sync of one voice, until it is reset', async () => {
		const { sound, next, close } = await playing(routed({ hardSyncSource: 1 }));
		// A ratio of 3: the sawtooth restarts a third of the way through its rise, which changes its level.
		sound.updateControls({ voices: [undefined, { pitchCents: 1900 }] });
		const synced = rms(await next());
		sound.updateControls({ voices: [{ hardSync: false }] });
		const free = rms(await next());
		assert.ok(Math.abs(synced - free) > free * 0.1, 'sync changes the level');
		sound.updateControls({ voices: [{ hardSync: true }] });
		near(rms(await next()), synced, synced * 0.05);
		sound.updateControls({ voices: [{ hardSync: false }] });
		near(rms(await next()), free, free * 0.05);
		sound.resetVoiceControls(0, ['hardSync']);
		near(rms(await next()), synced, synced * 0.05);
		close();
	});

	test('a voice with no source has nothing to turn on', async () => {
		const plain = await playing(routed({}));
		const forced = await playing(routed({}));
		forced.sound.updateControls({ voices: [{ ringMod: true, hardSync: true }] });
		assert.deepEqual(await forced.next(), await plain.next());
		plain.close();
		forced.close();
	});
});

describe('envelope controls', () => {
	const envelope = (changes: object = {}, grit: object = {}): SoundProgram =>
		({ ...held({ waveform: 'sawtooth', envelope: { sustainLevel: 0.8, ...changes } }), grit });

	test('the sustain level, which does not restart the envelope', async () => {
		const { sound, next, close } = await playing(envelope());
		const full = rms(await next());
		sound.updateControls({ voices: [{ sustainLevel: 0.2 }] });
		near(rms(await next()), full * 0.25, full * 0.02);
		assert.equal(sound.result, undefined);
		sound.resetVoiceControls(0, ['sustainLevel']);
		near(rms(await next()), full, full * 0.02);
		close();
	});

	test('the release time, which applies to the next release', async () => {
		const short = await playing(envelope());
		const long = await playing(envelope());
		await short.next(0.2, 0);
		await long.next(0.2, 0);
		long.sound.updateControls({ voices: [{ releaseSeconds: 20 }] });
		await long.next(0.1, 0);
		short.sound.setGate(false);
		long.sound.setGate(false);
		assert.ok(silent(await short.next(0.3, 0.2)));
		assert.ok(rms(await long.next(0.3, 0.2)) > 0.1);
		short.close();
		long.close();
	});

	test('the attack time, which goes on from the level that the envelope has reached', async () => {
		const slow = envelope({ attackSeconds: 1 });
		const changed = await playing(slow);
		const reference = await playing(slow);
		await changed.next(0.2, 0);
		await reference.next(0.2, 0);
		changed.sound.updateControls({ voices: [{ attackSeconds: 8 }] });
		const after = rms(await changed.next(0.2, 0));
		const unchanged = rms(await reference.next(0.2, 0));
		assert.ok(after > unchanged * 0.1, 'no restart');
		assert.ok(after < unchanged * 0.85, 'slower');
		changed.close();
		reference.close();
	});

	test('the decay time, from the next gate on', async () => {
		const quick = await playing(envelope({ sustainLevel: 0.2 }));
		const slow = await playing(envelope({ sustainLevel: 0.2 }));
		slow.sound.updateControls({ voices: [{ decaySeconds: 20 }] });
		for (const { sound, next } of [quick, slow]) {
			await next(0.2, 0);
			sound.updateControls({ voices: [{ gate: false }] });
			await next(0.2, 0);
			sound.updateControls({ voices: [{ gate: true }] });
		}
		const decayed = rms(await quick.next(0.1, 0.05));
		assert.ok(rms(await slow.next(0.1, 0.05)) > decayed * 2);
		quick.close();
		slow.close();
	});

	test('a raised sustain level lifts the level, holds it, or lets it fall as on the chip', async () => {
		const decaying = { attackSeconds: 0.002, decaySeconds: 0.02, sustainLevel: 0.3 };
		for (const raisedSustain of raisedSustainModes) {
			const { sound, next, close } = await playing(envelope(decaying, { raisedSustain }));
			const before = rms(await next(0.3, 0.2));
			sound.updateControls({ voices: [{ sustainLevel: 0.9 }] });
			const after = rms(await next(0.4, 0.3));
			if (raisedSustain === 'sidFall') assert.ok(silent(await next(0.1, 0)), 'silent');
			else if (raisedSustain === 'hold') near(after, before, before * 0.1);
			else near(after, before * 3, before * 0.1);
			sound.updateControls({ voices: [{ gate: false }] });
			await next(0.1, 0);
			sound.updateControls({ voices: [{ gate: true }] });
			// Whatever it did, a new gate on sounds at the raised level.
			near(rms(await next(0.3, 0.2)), before * 3, before * 0.1);
			close();
		}
	});

	test('attack, decay, sustain and release together, on a sound that plays', async () => {
		const slow = envelope({ attackSeconds: 1, decaySeconds: 1, releaseSeconds: 1 });
		const { sound, next, close } = await playing(slow);
		await next(0.2, 0);
		sound.updateControls({ voices: [{ attackSeconds: 0.002, decaySeconds: 0.02, sustainLevel: 0.4,
			releaseSeconds: 0.01 }] });
		const settled = rms(await next(0.6, 0.4));
		const full = rms(between((await play(envelope())).samples, 0.1, 0.5));
		near(settled, full * 0.5, full * 0.05);
		sound.setGate(false);
		await next(0.1, 0);
		assert.ok(silent(await next(0.2, 0.1)), 'the new release time');
		close();
	});

	test('keep the controls of a sound that has yet to start', async () => {
		const full = rms(between((await play(envelope())).samples, 0.1, 0.5));
		const { context, synth, sound, warnings } = await (async () => {
			const created = await createSynth();
			const loaded = await created.synth.loadProgram(envelope());
			for (let i = 0; i < 40; ++i) created.synth.start(loaded).stop();
			const waiting = created.synth.start(loaded, { controls: { voices: [{ sustainLevel: 0.4 }] } });
			waiting.updateControls({ voices: [{ attackSeconds: 0.01, releaseSeconds: 0.5 }] });
			return { ...created, sound: waiting };
		})();
		const samples = await context.render(0.5);
		near(rms(between(samples, 0.1, 0.5)), full * 0.5, full * 0.03);
		assert.equal(sound.result, undefined);
		assert.deepEqual(warnings, []);
		synth.close();
	});
});

describe('filter controls', () => {
	test('the resonance, until it is reset', async () => {
		// A cutoff at the second harmonic.
		const { sound, next, close } = await playing({ ...saw, basePitch: { semitone: 45 } });
		sound.updateControls({ cutoffHz: 440 });
		const plain = rms(await next());
		sound.updateControls({ resonanceQ: 20 });
		assert.ok(rms(await next()) > plain * 3);
		sound.resetControls(['resonanceQ']);
		near(rms(await next()), plain, plain * 0.1);
		close();
	});

	test('the modes, until they are reset', async () => {
		const { sound, next, close } = await playing(saw);
		const open = rms(await next());
		sound.updateControls({ cutoffHz: 5000, filterModes: ['highpass'] });
		assert.ok(rms(await next()) < open * 0.3);
		// No mode passes the sound through the filter unfiltered, whatever the cutoff.
		sound.updateControls({ cutoffHz: 60, filterModes: [] });
		near(rms(await next()), open, open * 0.05);
		sound.resetControls(['filterModes']);
		assert.ok(rms(await next()) < open * 0.2);
		sound.resetControls(['cutoffHz']);
		near(rms(await next()), open, open * 0.05);
		close();
	});

	test('all controls, with the resonance and the modes', async () => {
		const { sound, next, close } = await playing(saw);
		const open = rms(await next());
		sound.updateControls({ cutoffHz: 60, resonanceQ: 10, filterModes: ['bandpass'],
			voices: [{ pitchCents: 1200 }] });
		await next();
		sound.resetControls();
		const samples = await next();
		near(rms(samples), open, open * 0.05);
		near(frequency(samples), 130, 3);
		close();
	});
});

describe('controls for a sound that has yet to start', () => {
	/** Sounds that stopped hold the engine's slots until it renders. */
	async function waiting(program: SoundProgram, controls: Controls) {
		const { context, synth, warnings } = await createSynth();
		const loaded = await synth.loadProgram(program);
		for (let i = 0; i < 40; ++i) synth.start(loaded).stop();
		const sound = synth.start(loaded, { controls });
		return { context, synth, warnings, sound };
	}

	test('keep the controls of the voices, and apply them at the start', async () => {
		const { context, synth, sound, warnings } = await waiting(tone,
			{ voices: [{ pitchCents: 1200, waveform: 'noise' }] });
		sound.updateControls({ voices: [{ gainMultiplier: 0.5, bypassFilter: true }] });
		sound.resetVoiceControls(0, ['waveform']);
		const samples = await context.render(0.5);
		near(frequency(between(samples, 0.1, 0.5)), 440, 5);
		assert.equal(sound.result, undefined);
		assert.deepEqual(warnings, []);
		synth.close();
	});

	test('keep the resonance and the modes', async () => {
		const open = rms(between((await play(saw)).samples, 0.1, 0.5));
		const { context, synth, sound, warnings } = await waiting(saw,
			{ cutoffHz: 5000, filterModes: ['highpass'], resonanceQ: 20 });
		sound.updateControls({ resonanceQ: 0.5 });
		const filtered = rms(between(await context.render(0.5), 0.1, 0.5));
		assert.ok(filtered < open * 0.3);
		sound.resetControls(['filterModes']);
		await context.render(0.1);
		assert.ok(rms(between(await context.render(0.3), 0, 0.3)) > open * 0.5);
		assert.deepEqual(warnings, []);
		synth.close();
	});

	test('let a reset win over a value of the same call, and restore the earlier ones', async () => {
		const { context, synth, sound, warnings } = await waiting(tone,
			{ pitchCents: 1200, voices: [{ pitchCents: 1200 }, undefined, undefined, { pitchCents: 100 }] });
		sound.updateControls({ voices: [{ pitchCents: 600 }] });
		sound.resetControls(['pitchCents', 'voices']);
		const samples = await context.render(0.5);
		near(frequency(between(samples, 0.1, 0.5)), 220, 5);
		assert.deepEqual(warnings, []);
		synth.close();
	});
});

describe('phase and table start controls', () => {
	/** A sawtooth whose cycles do not fit a whole number of times into a base tick. */
	const saw46 = (restartPhaseOnGate?: boolean): SoundProgram => ({
		gate: 'held', basePitch: { semitone: 46 },
		voices: [{ waveform: 'sawtooth', ...(restartPhaseOnGate === undefined ? {} : { restartPhaseOnGate }) }],
	});
	/** Two notes of `program`, on its voice's gate: the first 0.1 s of each, from its first sound. */
	async function twoNotes(program: SoundProgram, start: StartOptions = {}, live?: Controls) {
		const { context, synth, warnings } = await createSynth({}, exact);
		const sound = synth.start(await synth.loadProgram(program), start);
		const first = await context.render(0.3);
		if (live) sound.updateControls(live);
		// Closing the sound's own gate would end it.
		sound.updateControls({ voices: [{ gate: false }] });
		await context.render(0.3);
		sound.updateControls({ voices: [{ gate: true }] });
		const second = await context.render(0.3);
		assert.deepEqual(warnings, []);
		synth.close();
		const note = (samples: Float32Array) => samples.subarray(firstSound(samples), firstSound(samples) + 0.1 * rate);
		return [note(first), note(second)] as const;
	}
	const difference = (a: Float32Array, b: Float32Array) =>
		a.reduce((most, sample, i) => Math.max(most, Math.abs(sample - (b[i] as number))), 0);
	/**
	 * Two notes that start at the same phase still differ a little: the
	 * envelope's rate counter and the filter's state do not restart.
	 */
	const alike = (a: Float32Array, b: Float32Array, what: string) =>
		assert.ok(difference(a, b) < 2e-3, `${what}: they differ by ${difference(a, b)}`);
	const unlike = (a: Float32Array, b: Float32Array, what: string) =>
		assert.ok(difference(a, b) > 0.05, `${what}: they differ by only ${difference(a, b)}`);

	test('a voice that restarts its phase starts every note alike', async () => {
		const [first, second] = await twoNotes(saw46(true));
		alike(first, second, 'the notes');
		const [free, freeSecond] = await twoNotes(saw46(false));
		unlike(free, freeSecond, 'without the restart, the phase runs on');
	});

	test('the restart of the phase, as a live control', async () => {
		const [first, second] = await twoNotes(saw46(), {}, { voices: [{ restartPhaseOnGate: true }] });
		alike(first, second, 'the notes');
	});

	test('the start phase of a voice', async () => {
		const [zero, zeroSecond] = await twoNotes(saw46(true));
		const [half, halfSecond] = await twoNotes(saw46(true), { startPhases: [0.5] });
		unlike(zero, half, 'the start phase changes the sound');
		alike(half, halfSecond, 'a restart goes to the start phase');
		unlike(zeroSecond, halfSecond, 'a restart goes to the start phase');
		const [whole] = await twoNotes(saw46(true), { startPhases: [1] });
		assert.deepEqual(whole, zero);
	});

	test('a sound that starts part-way into its tables', async () => {
		const gain = held({ tables: { gain: { values: [1, 0], intervalSubticks: 160 } } });
		const late = await play(gain, { seconds: 0.4, outputStage: 'none', tableStartSubticks: 160 });
		// The gain ramps in from the voice's own over the first block.
		assert.equal(peak(between(late.samples, 0.01, 0.4)), 0);
		const early = await play(gain, { seconds: 0.4, outputStage: 'none', tableStartSubticks: 80 });
		assert.ok(peak(between(early.samples, 0.03, 0.08)) > 0.1);
		assert.equal(peak(between(early.samples, 0.15, 0.4)), 0);
	});

	test('are checked', async () => {
		const { synth, program, sound, close } = await playing(tone);
		for (const options of [
			{ startPhases: [1.5] }, { startPhases: [-0.1] }, { startPhases: [NaN] }, { startPhases: [0, 0, 0, 0, 0] },
			{ tableStartSubticks: -1 }, { tableStartSubticks: 0.5 }, { tableStartSubticks: 480001 },
		]) {
			assert.throws(() => synth.start(program, options), RangeError, JSON.stringify(options));
		}
		for (const options of [{ startPhases: 0.5 }, { startPhases: ['0'] }, { tableStartSubticks: '1' }]) {
			assert.throws(() => synth.start(program, options as never), TypeError, JSON.stringify(options));
		}
		assert.throws(() => sound.updateControls({ voices: [{ restartPhaseOnGate: 1 as never }] }),
			/controls.voices\[0\].restartPhaseOnGate must be a boolean/);
		assert.throws(() => sound.updateControls({ voices: [{ startPhase: 0 }] } as never), TypeError);
		synth.start(program, { startPhases: [undefined, 0.5], tableStartSubticks: 16 });
		close();
	});
});

describe('the arguments of the per-voice and filter controls', () => {
	test('are checked, also once the sound has ended', async () => {
		const { context, sound, close } = await playing(tone);
		const check = () => {
			for (const controls of [
				{ resonanceQ: 0.4 }, { resonanceQ: 21 }, { resonanceQ: NaN },
				{ filterModes: ['lowpass', 'lowpass'] }, { filterModes: ['band'] }, { filterModes: [undefined] },
				{ voices: [{}, {}, {}, {}, {}] },
				{ voices: [{ pitchCents: 4801 }] }, { voices: [undefined, { pulseWidth: 1.1 }] },
				{ voices: [{ gainMultiplier: -1 }] }, { voices: [{ gainMultiplier: NaN }] },
				{ voices: [{ attackSeconds: 0.001 }] }, { voices: [{ decaySeconds: 25 }] },
				{ voices: [{ sustainLevel: 1.1 }] }, { voices: [{ releaseSeconds: NaN }] },
				{ voices: [{ waveform: 'sine' }] },
			]) {
				assert.throws(() => sound.updateControls(controls as never), RangeError, JSON.stringify(controls));
			}
			for (const controls of [
				{ filterModes: 'lowpass' }, { voices: {} }, { voices: [null] }, { voices: [1] },
				{ voices: [{ pitch: 1 }] }, { voices: [{ pitchCents: '1' }] }, { voices: [{ bypassFilter: 1 }] }, { voices: [{ gate: 1 }] }, { voices: [{ ringMod: 1 }] }, { voices: [{ hardSync: 'on' }] },
				{ voices: [{ attackSeconds: '1' }] }, { voices: [{ sustainLevel: null }] },
				{ resonanceQ: '1' },
			]) {
				assert.throws(() => sound.updateControls(controls as never), TypeError, JSON.stringify(controls));
			}
			assert.throws(() => sound.updateControls({ voices: [{ pitchCents: 5000 }] }),
				/controls.voices\[0\].pitchCents must be from -4800 to 4800/);
			for (const voice of [-1, 4, 0.5, NaN]) {
				assert.throws(() => sound.resetVoiceControls(voice), RangeError, String(voice));
			}
			for (const bad of ['0', undefined, null]) {
				assert.throws(() => sound.resetVoiceControls(bad as never), TypeError, String(bad));
			}
			assert.throws(() => sound.resetVoiceControls(0, ['pitch'] as never), TypeError);
			assert.throws(() => sound.resetVoiceControls(0, 'pitchCents' as never), TypeError);
			assert.throws(() => sound.resetVoiceControls(0, [], { at: -1 }), RangeError);
			assert.throws(() => sound.resetControls(['voice'] as never), TypeError);
		};
		check();
		sound.stop();
		await context.render(0.1);
		check();
		sound.updateControls({ voices: [{ pitchCents: 1 }], resonanceQ: 1 });
		sound.resetVoiceControls(0);
		await context.render(0.1);
		close();
	});

	test('are checked when a sound starts', async () => {
		const { synth, program, close } = await playing(tone);
		assert.throws(() => synth.start(program, { controls: { voices: [{ pulseWidth: 2 }] } }),
			/options.controls.voices\[0\].pulseWidth must be from -1 to 1/);
		assert.throws(() => synth.start(program, { controls: { filterModes: ['x' as never] } }), RangeError);
		assert.throws(() => synth.start(program, { controls: { voices: 1 as never } }), TypeError);
		close();
	});

	test('may name a voice that the program does not have', async () => {
		const { sound, next, close } = await playing(tone);
		sound.updateControls({ voices: [undefined, { gainMultiplier: 0 }, undefined, { waveform: 'noise' }] });
		near(frequency(await next()), 220, 5);
		close();
	});
});

describe('the latency of a control', () => {
	// The longest time, in samples, from a call to the first sample that differs
	// from the same sound without the call, over every position of the call
	// within a base tick that the harness can produce. The numbers are exact:
	// the harness renders offline, so nothing here depends on time.
	//
	// LATENCY BUDGET. `budget` is above the delays measured when it was set,
	// with 128-frame quanta at 48 kHz: at most 900 samples (18.8 ms) for a
	// shared control, and 928 (19.3 ms) for a control of a voice. It is one base
	// tick, the delay that the README promises. A failure means that a control
	// now takes longer to be heard. Do not raise the budget to make the test
	// pass: raising it takes a developer decision.
	const budget = 960;
	/** How much later than a shared control a control of a voice may be heard: a block of the engine. */
	const voiceExtra = 64;
	const baseTickFrames = rate / 50;
	/** The smallest difference that counts: a thousandth of full scale. */
	const audible = 1e-3;

	/**
	 * What each call made at a position of the base tick is followed by, for a
	 * sound that is called with `silence` and with `restore` after it, or is left
	 * alone.
	 */
	async function followers(tickMultiplier: number, calls?: { silence: Controls; restore: Controls }) {
		const { context, synth, warnings } = await createSynth();
		const sound = synth.start(await synth.loadProgram({ ...saw, grit: { tickMultiplier } }));
		await context.render(0.2);
		const quantum = context.quantumFrames;
		/** Half a quantum, which renders exactly one. */
		const oneQuantum = quantum / 2 / rate;
		const rendered: Float32Array[] = [];
		// The sound started at frame 0, so its base ticks are at multiples of
		// `baseTickFrames`. Quanta of 128 frames reach every multiple of 64 within a tick.
		for (let position = 0; position < baseTickFrames; position += quantum / 2) {
			while (context.frame % baseTickFrames !== position) await context.render(oneQuantum);
			if (calls) sound.updateControls(calls.silence);
			rendered.push(await context.render(0.1));
			if (calls) sound.updateControls(calls.restore);
			await context.render(0.1);
		}
		assert.deepEqual(warnings, []);
		synth.close();
		return rendered;
	}

	/** The delay of each position, in samples. */
	async function delays(tickMultiplier: number, silence: Controls, restore: Controls) {
		const unchanged = await followers(tickMultiplier);
		const changed = await followers(tickMultiplier, { silence, restore });
		return changed.map((samples, i) =>
			samples.findIndex((sample, j) => Math.abs(sample - (unchanged[i] as Float32Array)[j]!) > audible));
	}

	for (const tickMultiplier of [1, 16]) {
		test(`of a shared and of a per-voice control, with a tick multiplier of ${tickMultiplier}`, async () => {
			const shared = await delays(tickMultiplier, { gainMultiplier: 0 }, { gainMultiplier: 1 });
			const perVoice = await delays(tickMultiplier,
				{ voices: [{ gainMultiplier: 0 }] }, { voices: [{ gainMultiplier: 1 }] });
			for (const [name, measured] of [['shared', shared], ['per-voice', perVoice]] as const) {
				assert.ok(Math.min(...measured) >= 0, `a ${name} call changed nothing`);
				const slowest = Math.max(...measured);
				assert.ok(slowest <= budget, `${slowest} samples of a ${name} control is over the budget of ${budget}`);
			}
			shared.forEach((delay, i) => {
				const extra = (perVoice[i] as number) - delay;
				assert.ok(Math.abs(extra) <= voiceExtra, `a voice's control is ${extra} samples off at position ${i}`);
			});
		});
	}
});

describe('scheduled calls', () => {
	/** The time of the first sound, in seconds. */
	const onset = (samples: Float32Array) => firstSound(samples) / rate;
	/** How far from its base tick a start may be heard: half a block, which is 32 frames. */
	const tolerance = 32.5 / rate;
	/** The first base tick at or after `seconds`, for a synth that rendered first at time 0. */
	const nextTick = (seconds: number) => Math.ceil(seconds * 50 - 1e-9) / 50;
	/** How long a sound that starts at once takes to be heard. */
	const attack = async (outputStage: OutputStage = testOutputStage) =>
		onset((await play(saw, { outputStage })).samples);

	for (const quantumFrames of [128, 100]) {
		test(`a start and a stop land on the next base tick, with quanta of ${quantumFrames} frames`, async () => {
			// Checks that the sound falls silent.
			const { context, synth, warnings } = await createSynth({ quantumFrames }, exact);
			// Between two base ticks, so it starts at the next one, 0.26.
			const sound = synth.start(await synth.loadProgram(saw), { at: 0.25 });
			// On a base tick.
			sound.stop({ at: 0.4 });
			const samples = await context.render(0.6);
			near(onset(samples), nextTick(0.25) + (await attack(exact.outputStage)), tolerance);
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
		const start = context.currentTime;
		synth.start(program, { at: start + 0.2 });
		near(onset(await context.render(0.5)), nextTick(start + 0.2) - start + (await attack()), tolerance);
		synth.close();
	});

	test('the gate and the controls change at their times', async () => {
		// Checks that the sound falls silent.
		const { context, sound, close } = await playing({ ...tone, voices: [{ waveform: 'triangle' }] }, exact);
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
		// Finds where each note begins after the one before falls silent.
		const { context, synth, warnings } = await createSynth({}, exact);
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
		assert.deepEqual({ ...stats, peak: 0 }, { peak: 0, nonFinite: 0, rejected: 0, late: 0, skipped: 0 });
		assert.deepEqual(await synth.debugStats(), { peak: 0, nonFinite: 0, rejected: 0, late: 0, skipped: 0 });
		await context.render(0.1);
		assert.ok((await synth.debugStats()).peak > 0.1);
		close();
	});
});

describe('one control grid for all sounds', () => {
	/** The index of the last sample that is not silent. */
	const lastSound = (samples: Float32Array) => {
		let i = samples.length - 1;
		while (i >= 0 && Math.abs(samples[i] as number) <= 1e-6) --i;
		return i;
	};
	const blockOf = (frame: number) => Math.floor(frame / 64);

	/**
	 * Starts a sound at once on bus 0 and one at `secondAt` on bus 1, silences
	 * both with one call at `at`, and returns the frame at which each was last
	 * heard.
	 */
	async function silenceTwo(sampleRate: number, secondAt: number, at: number) {
		// Finds where each sound falls silent.
		const { context, synth, warnings } = await createSynth({ sampleRate }, { buses: 2, ...exact });
		const program = await synth.loadProgram(saw);
		const sounds = [synth.start(program), synth.start(program, { bus: 1, at: secondAt })];
		await context.render(at - 0.05);
		for (const sound of sounds) sound.updateControls({ gainMultiplier: 0 }, { at });
		const [first, second] = await context.renderBuses(0.3) as [Float32Array, Float32Array];
		const offset = context.frame - first.length;
		assert.deepEqual(warnings, []);
		synth.close();
		return { first: offset + lastSound(first), second: offset + lastSound(second), at: at * sampleRate };
	}

	test('a call to two sounds that started at different times is heard by both at once', async () => {
		// 9.33 ms apart, so the second starts at the next base tick.
		// At a time off the grid, and off the blocks.
		const { first, second, at } = await silenceTwo(48000, 0.00933, 0.3137);
		assert.equal(blockOf(second), blockOf(first));
		// Heard from the first base tick after the call, in its block.
		assert.ok(first >= at && first < at + 960 + 64, `heard at ${first}, called at ${at}`);
	});

	test('at 44.1 kHz, a sound started one base tick after another stays on its grid', async () => {
		// Base tick 33, at frame 29106, is in the block before the one that
		// holds the 32nd base tick of a sound started at the nearest block to
		// frame 882 (at 896, 14 frames late), so a sound off the grid fails.
		const { first, second } = await silenceTwo(44100, 0.02, 0.6537);
		assert.equal(blockOf(second), blockOf(first));
	});

	test('a start between two base ticks begins at the next one', async () => {
		for (const sampleRate of [48000, 44100]) {
			const { context, synth } = await createSynth({ sampleRate });
			const program = await synth.loadProgram({ ...saw, voices: [{ waveform: 'pulse', pulseWidth: 0.5 }] });
			synth.start(program, { at: 0.0101 });
			const samples = await context.render(0.1);
			const tickFrame = Math.floor((sampleRate * 1) / 50);
			assert.equal(blockOf(firstSound(samples)), blockOf(tickFrame), `at ${sampleRate} Hz`);
			synth.close();
		}
	});

	test('a call timed on the grid is heard from that base tick, not the next', async () => {
		for (const sampleRate of [48000, 44100]) {
			// Finds where the sound falls silent.
			const { context, synth } = await createSynth({ sampleRate }, exact);
			const sound = synth.start(await synth.loadProgram(saw));
			sound.updateControls({ gainMultiplier: 0 }, { at: 0.3 });
			const samples = await context.render(0.4);
			const tickFrame = Math.floor((sampleRate * 15) / 50);
			// The gain ramps down over the block that holds the tick.
			assert.equal(blockOf(lastSound(samples)), blockOf(tickFrame), `at ${sampleRate} Hz`);
			synth.close();
		}
	});
});
