// `CreateOptions.controlAlignment`: where each sound's grid of base ticks lies,
// and so when it starts, stops, and hears calls.

import assert from 'node:assert/strict';
import { describe, test } from 'node:test';

import { createSynth, firstSound, held, peak, rms } from './play.js';
import type { ControlAlignment, SoundProgram } from '../lib/glirps.js';

const blockFrames = 64;
const blockOf = (frame: number) => Math.floor(frame / blockFrames);
/** The first frame at or after `frame` that starts a block of the engine. */
const nextBlock = (frame: number) => Math.ceil(frame / blockFrames) * blockFrames;

const saw = (tickMultiplier = 1): SoundProgram =>
	({ ...held({ waveform: 'sawtooth' }), grit: { tickMultiplier } });
/** Loud from its first sample, so that its onset is exact. */
const square = (tickMultiplier = 1): SoundProgram =>
	({ ...held({ waveform: 'pulse', pulseWidth: 0.5 }), grit: { tickMultiplier } });

/** The index of the last sample that is not silent. */
function lastSound(samples: Float32Array): number {
	let i = samples.length - 1;
	while (i >= 0 && Math.abs(samples[i] as number) <= 1e-6) --i;
	return i;
}

/**
 * The frames of a sound's effective ticks, as the engine places them, for a
 * sound started for frame `at` (a whole number) of a synth that rendered first
 * at time 0. Tick `i` is the sound's `i`th effective tick, from 0.
 */
function effectiveTicks(alignment: ControlAlignment, sampleRate: number, multiplier: number, at: number) {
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
function baseTicks(alignment: ControlAlignment, sampleRate: number, multiplier: number, at: number) {
	const ticks = effectiveTicks(alignment, sampleRate, multiplier, at);
	return (k: number) => ticks(k * multiplier);
}

interface Start {
	/** The frame the start is asked for. */
	readonly at: number;
	readonly program?: SoundProgram;
}

/**
 * Starts each sound on a bus of its own, calls `silenceAt` frames on each with
 * a gain of 0, and returns the frame at which each was last heard.
 */
async function silenced(sampleRate: number, controlAlignment: ControlAlignment, starts: readonly Start[],
	silenceAt: readonly number[], seconds = 0.6) {
	const { context, synth, warnings } = await createSynth({ sampleRate }, { buses: starts.length, controlAlignment });
	const programs = new Map<SoundProgram, Awaited<ReturnType<typeof synth.loadProgram>>>();
	const sounds = [];
	for (const [bus, { at, program = saw() }] of starts.entries()) {
		if (!programs.has(program)) programs.set(program, await synth.loadProgram(program));
		const sound = synth.start(programs.get(program)!, { bus, at: at / sampleRate });
		sound.updateControls({ gainMultiplier: 0 }, { at: (silenceAt[bus] as number) / sampleRate });
		sounds.push(sound);
	}
	const buses = await context.renderBuses(seconds);
	assert.deepEqual(warnings, []);
	assert.equal((await synth.debugStats()).late, 0);
	synth.close();
	return buses.map(lastSound);
}

describe('control alignment', () => {
	test('is baseTick unless the synth is created with another', async () => {
		const { synth } = await createSynth();
		assert.equal(synth.controlAlignment, 'baseTick');
		synth.close();
		for (const controlAlignment of ['baseTick', 'tick', 'none'] as const) {
			const created = await createSynth({}, { controlAlignment });
			assert.equal(created.synth.controlAlignment, controlAlignment);
			created.synth.close();
		}
	});

	describe('a start', () => {
		/** The block a square wave started for `at` seconds is first heard in. */
		async function onsetBlock(sampleRate: number, controlAlignment: ControlAlignment, tickMultiplier: number,
			at: number) {
			const { context, synth } = await createSynth({ sampleRate }, { controlAlignment });
			synth.start(await synth.loadProgram(square(tickMultiplier)), { at });
			const samples = await context.render(at + 0.05);
			synth.close();
			return blockOf(firstSound(samples));
		}

		for (const sampleRate of [48000, 44100]) {
			// Between two base ticks, and between two effective ticks at ×4.
			const at = 0.0101;
			const frame = Math.round(at * sampleRate);

			test(`baseTick: at the first base tick at or after its time, at ${sampleRate} Hz`, async () => {
				for (const multiplier of [1, 4]) {
					assert.equal(await onsetBlock(sampleRate, 'baseTick', multiplier, at),
						blockOf(baseTicks('baseTick', sampleRate, multiplier, frame)(0)), `×${multiplier}`);
				}
			});

			test(`tick: at the first effective tick at or after its time, at ${sampleRate} Hz`, async () => {
				for (const multiplier of [1, 3, 4]) {
					const expected = baseTicks('tick', sampleRate, multiplier, frame)(0);
					assert.ok(expected >= frame);
					assert.equal(await onsetBlock(sampleRate, 'tick', multiplier, at), blockOf(expected), `×${multiplier}`);
				}
				// Not on a base tick: one effective tick after it.
				assert.notEqual(await onsetBlock(sampleRate, 'tick', 4, at),
					await onsetBlock(sampleRate, 'baseTick', 4, at));
			});

			test(`none: in the first block at or after its time, at ${sampleRate} Hz`, async () => {
				for (const multiplier of [1, 4]) {
					const { context, synth } = await createSynth({ sampleRate }, { controlAlignment: 'none' });
					synth.start(await synth.loadProgram(square(multiplier)), { at });
					const onset = firstSound(await context.render(0.05));
					synth.close();
					assert.ok(onset >= frame, `heard at ${onset}, started for ${frame}`);
					assert.equal(blockOf(onset), blockOf(nextBlock(frame)), `×${multiplier}`);
				}
			});
		}

		test('tick: with a tick multiplier of 1, the same as baseTick', async () => {
			for (const sampleRate of [48000, 44100]) {
				for (const at of [0, 0.0101, 0.25, 0.3137]) {
					assert.equal(await onsetBlock(sampleRate, 'tick', 1, at), await onsetBlock(sampleRate, 'baseTick', 1, at));
				}
			}
		});
	});

	describe('a stop', () => {
		/** The frame a sound started for frame `start` and stopped for frame `stop` is last heard at. */
		async function lastHeard(sampleRate: number, controlAlignment: ControlAlignment, tickMultiplier: number,
			start: number, stop: number) {
			const { context, synth, warnings } = await createSynth({ sampleRate }, { controlAlignment });
			const sound = synth.start(await synth.loadProgram(square(tickMultiplier)), { at: start / sampleRate });
			sound.stop({ at: stop / sampleRate });
			const samples = await context.render(stop / sampleRate + 0.05);
			assert.deepEqual(sound.result, { reason: 'stopped' });
			assert.deepEqual(warnings, []);
			synth.close();
			return lastSound(samples);
		}

		for (const sampleRate of [48000, 44100]) {
			test(`tick: at the sound's next base tick, at ${sampleRate} Hz`, async () => {
				// One effective tick after a base tick, so the sound's base ticks
				// are not those of the global grid.
				const start = Math.ceil(sampleRate / 200);
				const stop = Math.round(0.2537 * sampleRate);
				const ticks = baseTicks('tick', sampleRate, 4, start);
				let k = 0;
				while (ticks(k) < stop) ++k;
				// Heard to the end of the block before the one that holds the tick.
				assert.equal(blockOf(await lastHeard(sampleRate, 'tick', 4, start, stop)), blockOf(ticks(k)) - 1);
			});

			test(`none: in the first block at or after its time, at ${sampleRate} Hz`, async () => {
				const start = Math.round(0.0101 * sampleRate);
				const stop = Math.round(0.2537 * sampleRate);
				assert.equal(await lastHeard(sampleRate, 'none', 1, start, stop), nextBlock(stop) - 1);
			});
		}

		test('tick: frees the sound at once, so another can start', async () => {
			const { context, synth, warnings } = await createSynth({}, { controlAlignment: 'tick' });
			const program = await synth.loadProgram(saw(4));
			const sounds = Array.from({ length: 16 }, (_, i) => synth.start(program, { at: i / 800 }));
			await context.render(0.1);
			sounds[3]?.stop();
			const replacement = synth.start(program);
			await context.render(0.1);
			assert.equal(replacement.result, undefined);
			assert.deepEqual(sounds[3]?.result, { reason: 'stopped' });
			assert.deepEqual(warnings, []);
			synth.close();
		});
	});

	describe('a call', () => {
		// Off the grid, and off the blocks.
		const callAt = (sampleRate: number) => Math.round(0.3137 * sampleRate);

		test('baseTick: made to two sounds, it is heard by both at once', async () => {
			const at = callAt(48000);
			const [first, second] = await silenced(48000, 'baseTick', [{ at: 0 }, { at: 448 }], [at, at]);
			assert.equal(blockOf(second as number), blockOf(first as number));
		});

		for (const sampleRate of [48000, 44100]) {
			test(`tick: two ×4 sounds started one effective tick apart each hear it at their own base tick, at ${
				sampleRate} Hz`, async () => {
				const at = callAt(sampleRate);
				const starts = [0, Math.ceil(sampleRate / 200)];
				const heard = await silenced(sampleRate, 'tick', starts.map((start) => ({ at: start, program: saw(4) })),
					[at, at]);
				starts.forEach((start, i) => {
					const ticks = baseTicks('tick', sampleRate, 4, start);
					let k = 0;
					while (ticks(k) < at) ++k;
					// The gain falls over the block that holds the tick.
					assert.equal(blockOf(heard[i] as number), blockOf(ticks(k)), `sound ${i}`);
				});
				assert.notEqual(blockOf(heard[0] as number), blockOf(heard[1] as number));
			});

			test(`none: a sound started between two base ticks hears it at its own base tick, at ${sampleRate} Hz`,
				async () => {
					const start = Math.round(0.0101 * sampleRate);
					const at = callAt(sampleRate);
					const [heard] = await silenced(sampleRate, 'none', [{ at: start }], [at]);
					const ticks = baseTicks('none', sampleRate, 1, start);
					let k = 0;
					while (ticks(k) < at) ++k;
					assert.equal(blockOf(heard as number), blockOf(ticks(k)));
					// Not on the global grid.
					assert.notEqual(blockOf(heard as number), blockOf(baseTicks('baseTick', sampleRate, 1, at)(0)));
				});
		}

		test('tick: at 44.1 kHz, a ×3 sound stays on its grid over many base ticks', async () => {
			const sampleRate = 44100;
			// Effective tick 1 of the global grid at ×3.
			const start = 294;
			// After more than 32 base ticks, the length of the pattern of a base
			// tick in blocks at 44.1 kHz.
			const at = Math.round(0.7537 * sampleRate);
			const [heard] = await silenced(sampleRate, 'tick', [{ at: start, program: saw(3) }], [at], 0.9);
			const ticks = baseTicks('tick', sampleRate, 3, start);
			let k = 0;
			while (ticks(k) < at) ++k;
			assert.ok(k > 32);
			assert.equal(blockOf(heard as number), blockOf(ticks(k)));
		});

		test('tick: at 44.1 kHz, two ×16 sounds started one effective tick apart stay on their grids', async () => {
			const sampleRate = 44100;
			const at = Math.round(0.7537 * sampleRate);
			const starts = [0, 56];
			const heard = await silenced(sampleRate, 'tick', starts.map((start) => ({ at: start, program: saw(16) })),
				[at, at], 0.9);
			starts.forEach((start, i) => {
				const ticks = baseTicks('tick', sampleRate, 16, start);
				let k = 0;
				while (ticks(k) < at) ++k;
				assert.equal(blockOf(heard[i] as number), blockOf(ticks(k)), `sound ${i}`);
			});
		});

		test('none: a call is not held back by an earlier call to another sound', async () => {
			// The base ticks of the first sound are at multiples of 960, and those
			// of the second at 512 more. The call to the first, at 14405, is made
			// at 15360, and the call to the second, at 14496, earlier, at 14912.
			const [, second] = await silenced(48000, 'none', [{ at: 0 }, { at: 485 }], [14405, 14496]);
			assert.equal(blockOf(second as number), blockOf(14912));
		});

		test('none: a sound that waited for a free slot takes its grid from its real start', async () => {
			const { context, synth, warnings } = await createSynth({}, { controlAlignment: 'none' });
			const program = await synth.loadProgram(saw());
			await context.render(0.1);
			// Each stop frees an instance only after the next block, so 32
			// started and stopped sounds take every instance until then.
			for (let round = 0; round < 2; ++round) {
				for (const sound of Array.from({ length: 16 }, () => synth.start(program))) sound.stop();
			}
			const waiting = synth.start(program);
			const callAt = 0.3137;
			waiting.updateControls({ gainMultiplier: 0 }, { at: callAt });
			const begin = context.frame;
			const samples = await context.render(0.3);
			const onset = begin + firstSound(samples);
			// It waited a block, from the next block onwards.
			assert.ok(onset >= begin + blockFrames, `heard from ${onset}`);
			const ticks = baseTicks('none', 48000, 1, blockOf(onset) * blockFrames);
			let k = 0;
			while (ticks(k) < callAt * 48000) ++k;
			assert.equal(blockOf(begin + lastSound(samples)), blockOf(ticks(k)));
			assert.deepEqual(warnings, []);
			synth.close();
		});
	});
});

describe('control alignment at high tick multipliers', () => {
	// Effective ticks shorter than a block of 64 samples, so that several of
	// them can be due in one block. The engine applies each of them, in order
	// (#88). Applying only the last one loses a block that carries an envelope
	// change or a gate pulse. Which effective ticks share a block of 64
	// samples depends on the alignment mode and on where a sound starts, and
	// at 44.1 kHz it repeats every 32 base ticks, so the tests that guard
	// against it cover 32 base ticks in a row, from starts that lose blocks
	// without the fix.
	const modes = ['baseTick', 'tick', 'none'] as const;

	/** A sound and the base tick of it, counted from its first, at which a call lowers its sustain level. */
	interface Case {
		readonly start: number;
		readonly tick: number;
	}

	/**
	 * Lowers the sustain level of each sound at a base tick of its own, and
	 * returns the cases in which the change was not heard.
	 */
	async function lostChanges(sampleRate: number, controlAlignment: ControlAlignment, tickMultiplier: number,
		cases: readonly Case[]) {
		const program: SoundProgram = {
			...held({ waveform: 'sawtooth', envelope: { attackSeconds: 0.002, sustainLevel: 0.8 } }),
			grit: { tickMultiplier },
		};
		const lost: Case[] = [];
		for (let first = 0; first < cases.length; first += 16) {
			const group = cases.slice(first, first + 16);
			const { context, synth, warnings } = await createSynth({ sampleRate },
				{ buses: group.length, controlAlignment });
			const loaded = await synth.loadProgram(program);
			const changes = group.map(({ start, tick }, bus) => {
				const ticks = baseTicks(controlAlignment, sampleRate, tickMultiplier, start);
				synth.start(loaded, { bus, at: start / sampleRate })
					.updateControls({ voices: [{ sustainLevel: 0.2 }] }, { at: ticks(tick) / sampleRate });
				return { before: ticks(tick - 2), at: ticks(tick), after: ticks(tick + 1) + blockFrames, end: ticks(tick + 3) };
			});
			const end = Math.max(...changes.map(({ end }) => end));
			const buses = await context.renderBuses(end / sampleRate + 0.01);
			assert.deepEqual(warnings, []);
			synth.close();
			changes.forEach(({ before, at, after, end }, bus) => {
				const samples = buses[bus] as Float32Array;
				const ratio = rms(samples.subarray(after, end)) / rms(samples.subarray(before, at - blockFrames));
				if (!(ratio < 0.5)) lost.push(group[bus] as Case);
			});
		}
		return lost;
	}

	/** 32 base ticks in a row, the length of the pattern of a base tick in blocks at 44.1 kHz. */
	const ticksInARow = (start: number) => Array.from({ length: 32 }, (_, i) => ({ start, tick: 10 + i }));

	/**
	 * The first frame at or after `from` that is two effective ticks after a
	 * global base tick, on the grid of the `tick` mode.
	 */
	function twoTicksAfterABaseTick(sampleRate: number, multiplier: number, from: number) {
		const tick = Math.ceil((from * 50) / sampleRate) * multiplier + 2;
		return Math.floor((tick * sampleRate) / (50 * multiplier));
	}

	/**
	 * The first base tick of a sound, from `from` on, whose first two effective
	 * ticks start in the same block of 64 samples, so that applying only the
	 * later one would lose the first.
	 */
	function sharedBaseTick(alignment: ControlAlignment, sampleRate: number, start: number, from: number) {
		const ticks = effectiveTicks(alignment, sampleRate, 16, start);
		for (let k = from; k < from + 32; ++k) {
			if (blockOf(ticks(16 * k)) === blockOf(ticks(16 * k + 1))) return k;
		}
		throw new Error(`no base tick of a sound started at ${start} shares a block in ${alignment} at ${sampleRate} Hz`);
	}

	test('a live envelope change is heard in every mode at ×8, which these tests rely on', async () => {
		for (const sampleRate of [48000, 44100]) {
			for (const alignment of modes) {
				const cases = [...ticksInARow(0), ...Array.from({ length: 8 }, (_, i) => ({ start: 7 * i + 61, tick: 10 }))];
				assert.deepEqual(await lostChanges(sampleRate, alignment, 8, cases), [], `${alignment} at ${sampleRate} Hz`);
			}
		}
	});

	test('baseTick, 48 kHz ×16 and 44.1 kHz ×14 to ×16: a live envelope change is heard on 32 base ticks in a row',
		async () => {
			const lost: Record<string, Case[]> = {};
			for (const [sampleRate, multiplier] of [[48000, 16], [44100, 14], [44100, 15], [44100, 16]] as const)
				lost[`${sampleRate} Hz ×${multiplier}`] = await lostChanges(sampleRate, 'baseTick', multiplier, ticksInARow(4800));
			assert.deepEqual(lost, { '48000 Hz ×16': [], '44100 Hz ×14': [], '44100 Hz ×15': [], '44100 Hz ×16': [] });
		});

	test('tick, 48 kHz, ×16: a live envelope change is heard on 32 base ticks in a row, from a global base tick',
		async () => {
			// Started anywhere else, a sound's base ticks do not start on a block
			// of 64 samples, and it loses no envelope change.
			assert.deepEqual(await lostChanges(48000, 'tick', 16, ticksInARow(4800)), []);
		});

	test('tick, 44.1 kHz, ×14 to ×16: a live envelope change is heard on 32 base ticks in a row', async () => {
		const lost: Record<number, Case[]> = {};
		for (const multiplier of [14, 15, 16]) {
			// Two effective ticks after a global base tick. At ×14 a sound started
			// an odd number of them after one never loses a change.
			const start = twoTicksAfterABaseTick(44100, multiplier, 4410);
			lost[multiplier] = await lostChanges(44100, 'tick', multiplier, ticksInARow(start));
		}
		assert.deepEqual(lost, { 14: [], 15: [], 16: [] });
	});

	test('none, 48 and 44.1 kHz, ×16: a live envelope change is heard on 32 base ticks in a row', async () => {
		// In this mode a sound's grid starts on a block of 64 samples, so where
		// it starts makes no difference.
		const lost: Record<number, Case[]> = {};
		for (const sampleRate of [48000, 44100])
			lost[sampleRate] = await lostChanges(sampleRate, 'none', 16, ticksInARow(4800));
		assert.deepEqual(lost, { 48000: [], 44100: [] });
	});

	test('every mode, ×16: a gate pulse one effective tick long is not lost, on 32 base ticks', async () => {
		// Closed for one effective tick at the start of every fifth base tick
		// from base tick 10 on, so that each of them starts a new attack. As 5
		// and 32 have no common factor, the 32 pulses fall on every base tick of
		// the pattern at 44.1 kHz.
		const gap = 5;
		const program: SoundProgram = {
			gate: 'held',
			grit: { tickMultiplier: 16 },
			voices: [{
				waveform: 'sawtooth',
				envelope: { attackSeconds: 0.002, decaySeconds: 0.05, sustainLevel: 0.3, releaseSeconds: 2 },
				tables: {
					gate: {
						segments: [
							{ values: [true] },
							{ startSubtick: 160, values: [false, ...Array<boolean>(16 * gap - 1).fill(true)], intervalSubticks: 1 },
						],
						loop: { fromSubtick: 160 },
					},
				},
			}],
		};
		const lost: string[] = [];
		for (const sampleRate of [48000, 44100]) {
			for (const alignment of modes) {
				// On a global base tick, and one effective tick after one.
				for (const start of [0, Math.ceil(sampleRate / 800)]) {
					const { context, synth, warnings } = await createSynth({ sampleRate }, { controlAlignment: alignment });
					synth.start(await synth.loadProgram(program), { at: start / sampleRate });
					const ticks = baseTicks(alignment, sampleRate, 16, start);
					const samples = await context.render(ticks(10 + 32 * gap) / sampleRate);
					assert.deepEqual(warnings, []);
					synth.close();
					const sustained = peak(samples.subarray(ticks(8), ticks(9)));
					for (let k = 10; k < 10 + 32 * gap; k += gap) {
						// About 2 to 3.5 where the pulse is heard, and 1 where it is lost.
						const attack = peak(samples.subarray(ticks(k), ticks(k + 1)));
						if (!(attack > 1.5 * sustained)) lost.push(`${alignment} at ${sampleRate} Hz from ${start}: base tick ${k}`);
					}
				}
			}
		}
		assert.deepEqual(lost, []);
	});

	test('every mode, ×16: a held sound whose only gate pulse is shorter than a block still ends', async () => {
		const notEnded: string[] = [];
		for (const sampleRate of [48000, 44100]) {
			for (const alignment of modes) {
				// The voice's gate is open for one effective tick, on a base tick
				// whose first two effective ticks share a block of 64 samples.
				const start = 4800;
				const k = sharedBaseTick(alignment, sampleRate, start, 10);
				const program: SoundProgram = {
					gate: 'held',
					grit: { tickMultiplier: 16 },
					voices: [{
						waveform: 'sawtooth',
						envelope: { attackSeconds: 0.002, releaseSeconds: 0.006 },
						tables: { gate: { segments: [{ values: [false] }, { startSubtick: 16 * k, values: [true, false], intervalSubticks: 1 }] } },
					}],
				};
				const { context, synth, warnings } = await createSynth({ sampleRate }, { controlAlignment: alignment });
				const sound = synth.start(await synth.loadProgram(program), { at: start / sampleRate });
				const ticks = baseTicks(alignment, sampleRate, 16, start);
				await context.render(ticks(k + 2) / sampleRate);
				sound.setGate(false);
				await context.render(0.3);
				assert.deepEqual(warnings, []);
				synth.close();
				if (sound.result?.reason !== 'completed') notEnded.push(`${alignment} at ${sampleRate} Hz, base tick ${k}`);
			}
		}
		assert.deepEqual(notEnded, []);
	});

	test('every mode, ×16: of the blocks due in one block of 64 samples, the last sets the values', async () => {
		// Pitch, voice gain, and cutoff change on the first effective tick of a
		// base tick and back on the second, in the same block of 64 samples.
		// The sound must match one that makes only the second change.
		const program = (k: number, both: boolean): SoundProgram => {
			const at = (first: number, second: number) => (both
				? { startSubtick: 16 * k, values: [first, second], intervalSubticks: 1 }
				: { startSubtick: 16 * k + 1, values: [second] });
			return {
				gate: 'held',
				grit: { tickMultiplier: 16 },
				voices: [{ waveform: 'sawtooth', tables: { arpeggio: at(12, 0), gain: at(0.2, 1) } }],
				filter: { tables: { cutoff: at(20000, 500) } },
			};
		};
		const differ: string[] = [];
		for (const sampleRate of [48000, 44100]) {
			for (const alignment of modes) {
				const start = 4800;
				const k = sharedBaseTick(alignment, sampleRate, start, 10);
				const ticks = baseTicks(alignment, sampleRate, 16, start);
				const [both, second] = await Promise.all([true, false].map(async (changes) => {
					const { context, synth, warnings } = await createSynth({ sampleRate }, { controlAlignment: alignment });
					synth.start(await synth.loadProgram(program(k, changes)), { at: start / sampleRate });
					const samples = await context.render(ticks(k + 4) / sampleRate);
					assert.deepEqual(warnings, []);
					synth.close();
					return samples.subarray(ticks(k + 1), ticks(k + 4));
				})) as [Float32Array, Float32Array];
				const difference = rms(both.map((sample, i) => sample - (second[i] as number)));
				if (!(difference < 0.01 * rms(second))) differ.push(`${alignment} at ${sampleRate} Hz, base tick ${k}`);
			}
		}
		assert.deepEqual(differ, []);
	});
});
