// `StartOptions.immediate`: a start in the block of 64 samples that holds its
// time, with a short first base tick, after which the sound ticks on its grid.

import assert from 'node:assert/strict';
import { describe, test } from 'node:test';

import {
	baseTicks,
	blockFrames,
	blockOf,
	createSynth,
	effectiveTicks,
	exact,
	firstSound,
	held,
	rms,
} from './play.js';
import type { ControlAlignment, CreateOptions, SoundProgram, StartOptions } from '../lib/glirps.js';

const sampleRates = [48000, 44100];

/** Loud from its first sample, so that its onset is exact. */
const square = (tickMultiplier = 1): SoundProgram =>
	({ ...held({ waveform: 'pulse', pulseWidth: 0.5 }), grit: { tickMultiplier } });

/** The index of the last sample that is not silent. */
function lastSound(samples: Float32Array): number {
	let i = samples.length - 1;
	while (i >= 0 && Math.abs(samples[i] as number) <= 1e-6) --i;
	return i;
}

/** What one sound sounds like for `seconds`, started with `options` for frame `at`. */
async function render(sampleRate: number, controlAlignment: ControlAlignment, program: SoundProgram, at: number,
	options: StartOptions, seconds = 0.2, create: CreateOptions = {}) {
	const { context, synth, warnings } = await createSynth({ sampleRate }, { controlAlignment, ...create });
	synth.setGritScale(0);
	synth.start(await synth.loadProgram(program), { ...options, at: at / sampleRate });
	const samples = await context.render(seconds);
	assert.deepEqual(warnings, []);
	assert.equal((await synth.debugStats()).late, 0);
	synth.close();
	return samples;
}

describe('an immediate start', () => {
	test('must be a boolean', async () => {
		const { synth } = await createSynth();
		const program = await synth.loadProgram(square());
		for (const immediate of [1, 'true', null]) {
			assert.throws(() => synth.start(program, { immediate: immediate as never }), TypeError);
		}
		synth.close();
	});

	test('is off by default', async () => {
		for (const alignment of ['baseTick', 'tick'] as const) {
			const at = Math.round(0.0101 * 48000);
			assert.deepEqual(await render(48000, alignment, square(4), at, { immediate: false }),
				await render(48000, alignment, square(4), at, {}), alignment);
		}
	});

	for (const sampleRate of sampleRates) {
		// Between two base ticks, and between two effective ticks at ×4.
		const at = Math.round(0.0101 * sampleRate);

		test(`baseTick and tick: is heard in the block that holds its time, at ${sampleRate} Hz`, async () => {
			for (const alignment of ['baseTick', 'tick'] as const) {
				for (const multiplier of [1, 4]) {
					const samples = await render(sampleRate, alignment, square(multiplier), at, { immediate: true }, 0.05);
					const label = `${alignment} ×${multiplier}`;
					assert.equal(blockOf(firstSound(samples)), blockOf(at), label);
					// Without the option, at its first tick on the grid, a later block.
					const ticks = baseTicks(alignment, sampleRate, multiplier, at);
					assert.ok(blockOf(ticks(0)) > blockOf(at), label);
				}
			}
		});

		test(`baseTick and tick: without a time, is heard in the first block after the call, at ${sampleRate} Hz`,
			async () => {
				for (const alignment of ['baseTick', 'tick'] as const) {
					const { context, synth, warnings } = await createSynth({ sampleRate }, { controlAlignment: alignment });
					const program = await synth.loadProgram(square(4));
					await context.render(0.0101);
					const begin = context.frame;
					synth.start(program, { immediate: true });
					const samples = await context.render(0.05);
					assert.deepEqual(warnings, []);
					synth.close();
					const onset = begin + firstSound(samples);
					assert.equal(blockOf(onset), blockOf(begin), alignment);
					assert.ok(blockOf(onset) < blockOf(baseTicks(alignment, sampleRate, 4, begin)(0)), alignment);
				}
			});

		test(`none: does nothing, at ${sampleRate} Hz`, async () => {
			for (const multiplier of [1, 4]) {
				for (const start of [0, at]) {
					assert.deepEqual(await render(sampleRate, 'none', square(multiplier), start, { immediate: true }),
						await render(sampleRate, 'none', square(multiplier), start, {}), `×${multiplier} from ${start}`);
				}
			}
		});

		test(`a start whose block holds a tick of its grid starts on it as without the option, at ${sampleRate} Hz`,
			async () => {
				for (const alignment of ['baseTick', 'tick'] as const) {
					for (const multiplier of [1, 4]) {
						const tick = baseTicks(alignment, sampleRate, multiplier, sampleRate / 10)(0);
						// On the tick, and before it in the same block.
						for (const start of new Set([tick, blockOf(tick) * blockFrames])) {
							const label = `${alignment} ×${multiplier} from ${start}`;
							const program = square(multiplier);
							assert.deepEqual(await render(sampleRate, alignment, program, start, { immediate: true }),
								await render(sampleRate, alignment, program, start, {}), label);
						}
					}
				}
			});
	}
});

describe('an immediate sound after its first base tick', () => {
	/**
	 * Starts a sound on the grid at 0 on bus 0, and an immediate one for frame
	 * `start` on bus 1, silences both with a call for frame `callAt`, and
	 * returns the frame at which each was last heard.
	 */
	async function silenced(sampleRate: number, alignment: ControlAlignment, multiplier: number, start: number,
		callAt: number) {
		// Finds where each sound falls silent.
		const { context, synth, warnings } = await createSynth({ sampleRate },
			{ buses: 2, controlAlignment: alignment, ...exact });
		const program = await synth.loadProgram(square(multiplier));
		const sounds = [
			synth.start(program, { bus: 0 }),
			synth.start(program, { bus: 1, at: start / sampleRate, immediate: true }),
		];
		for (const sound of sounds) sound.updateControls({ gainMultiplier: 0 }, { at: callAt / sampleRate });
		const buses = await context.renderBuses(callAt / sampleRate + 0.05);
		assert.deepEqual(warnings, []);
		synth.close();
		return buses.map(lastSound);
	}

	for (const sampleRate of sampleRates) {
		const start = Math.round(0.0101 * sampleRate);

		test(`baseTick: hears calls on the same base ticks as a sound on the grid, at ${sampleRate} Hz`, async () => {
			for (const multiplier of [1, 4]) {
				const ticks = baseTicks('baseTick', sampleRate, 1, 0);
				// During the short first base tick, and much later.
				for (const callAt of [start + 1, Math.round(0.3137 * sampleRate)]) {
					let k = 0;
					while (ticks(k) < callAt) ++k;
					const [onGrid, immediate] = await silenced(sampleRate, 'baseTick', multiplier, start, callAt);
					const label = `×${multiplier}, called for ${callAt}`;
					assert.equal(blockOf(immediate as number), blockOf(onGrid as number), label);
					assert.equal(blockOf(immediate as number), blockOf(ticks(k)), label);
				}
			}
		});

		test(`tick: hears calls on the base ticks of a sound started on the grid at its time, at ${sampleRate} Hz`,
			async () => {
				for (const multiplier of [1, 4]) {
					// The first base tick ends at the sound's next effective tick.
					const ticks = baseTicks('tick', sampleRate, multiplier, start);
					for (const callAt of [start + 1, Math.round(0.3137 * sampleRate)]) {
						let k = 0;
						while (ticks(k) < callAt) ++k;
						const [, immediate] = await silenced(sampleRate, 'tick', multiplier, start, callAt);
						assert.equal(blockOf(immediate as number), blockOf(ticks(k)), `×${multiplier}, called for ${callAt}`);
					}
				}
			});
	}

	test('baseTick: a sound that waited for a free slot starts at once when it gets one', async () => {
		const { context, synth, warnings } = await createSynth({}, { controlAlignment: 'baseTick' });
		const program = await synth.loadProgram(square());
		await context.render(0.1);
		// Each stop frees an instance only after the next block, so 32
		// started and stopped sounds take every instance until then.
		for (let round = 0; round < 2; ++round) {
			for (const sound of Array.from({ length: 16 }, () => synth.start(program))) sound.stop();
		}
		const begin = context.frame;
		const waiting = synth.start(program, { immediate: true });
		const samples = await context.render(0.05);
		assert.equal(waiting.result, undefined);
		assert.deepEqual(warnings, []);
		synth.close();
		const onset = begin + firstSound(samples);
		// One block later, and before the next base tick.
		assert.equal(blockOf(onset), blockOf(begin) + 1);
		assert.ok(onset < baseTicks('baseTick', 48000, 1, begin + 1)(0));
	});
});

describe('the short first base tick of an immediate sound at a tick multiplier above 1', () => {
	const multiplier = 4;
	/** The gain of the voice on each effective tick, and from then on. */
	const gains = [0.15, 0.3, 0.45, 0.6, 0.75, 0.9];
	/** With the gains, or at the voice's full gain. */
	const program = (withGains: boolean): SoundProgram => ({
		gate: 'held',
		grit: { tickMultiplier: multiplier },
		voices: [{
			waveform: 'pulse',
			pulseWidth: 0.5,
			...(withGains ? { tables: { gain: { values: gains, intervalSubticks: 16 / multiplier } } } : {}),
		}],
	});

	/** The index of the gain nearest to what `window` sounds like, against `reference` at full gain. */
	function heardGain(window: Float32Array, reference: Float32Array): number {
		const level = rms(window) / rms(reference);
		let nearest = 0;
		gains.forEach((gain, i) => {
			if (Math.abs(gain - level) < Math.abs((gains[nearest] as number) - level)) nearest = i;
		});
		return nearest;
	}

	for (const sampleRate of sampleRates) {
		test(`baseTick and tick: its effective ticks keep their places on the grid, at ${sampleRate} Hz`, async () => {
			const heard: Record<string, number[]> = {};
			const expected: Record<string, number[]> = {};
			for (const alignment of ['baseTick', 'tick'] as const) {
				// Halfway between the third and fourth effective tick of a base tick,
				// so that the first base tick has ticks before and after its start in
				// baseTick.
				const ticksOfGlobal = effectiveTicks('baseTick', sampleRate, multiplier, 0);
				const start = Math.round((ticksOfGlobal(6) + ticksOfGlobal(7)) / 2);
				const samples = await render(sampleRate, alignment, program(true), start, { immediate: true }, 0.2);
				const full = await render(sampleRate, alignment, program(false), start, { immediate: true }, 0.2);
				const ticks = effectiveTicks(alignment, sampleRate, multiplier, start);
				// The block each gain is applied in: the start block for the ticks
				// before it.
				const applied = gains.map((_, i) => Math.max(blockOf(ticks(i - multiplier)), blockOf(start)));
				const label = `${alignment} from ${start}`;
				heard[label] = [];
				expected[label] = [];
				applied.forEach((block, i) => {
					const next = applied[i + 1] ?? block + 8;
					// The block after the one a gain is applied in, as it ramps there.
					if (next > block + 1) {
						const [from, to] = [(block + 1) * blockFrames, next * blockFrames];
						heard[label]?.push(heardGain(samples.subarray(from, to), full.subarray(from, to)));
						expected[label]?.push(i);
					}
				});
			}
			assert.deepEqual(heard, expected);
			// baseTick heard two effective ticks of its short first base tick, and
			// tick only its last.
			assert.deepEqual(Object.values(expected).map((indexes) => indexes[0]), [2, 3]);
		});
	}

	test('baseTick: a gate pulse among the ticks already past is not lost', async () => {
		// The gate table closes the voice on effective tick 0, opens it on 1,
		// and closes it on 2. Ticks 0 and 1 are past when the sound starts, so
		// they are applied in its first block, and it is heard until tick 2.
		const sampleRate = 48000;
		const pulse: SoundProgram = {
			gate: 'held',
			grit: { tickMultiplier: multiplier },
			voices: [{
				waveform: 'pulse',
				pulseWidth: 0.5,
				envelope: { attackSeconds: 0.002, releaseSeconds: 0.006 },
				tables: { gate: { values: [false, true, false], intervalSubticks: 16 / multiplier } },
			}],
		};
		const ticks = effectiveTicks('baseTick', sampleRate, multiplier, 0);
		const start = Math.round((ticks(5) + ticks(6)) / 2);
		// Finds where the sound falls silent.
		const samples = await render(sampleRate, 'baseTick', pulse, start, { immediate: true }, 0.1, exact);
		assert.equal(blockOf(firstSound(samples)), blockOf(start));
		const closed = effectiveTicks('baseTick', sampleRate, multiplier, start)(2 - multiplier);
		assert.ok(rms(samples.subarray((blockOf(start) + 1) * blockFrames, blockOf(closed) * blockFrames)) > 0.1);
		assert.ok(lastSound(samples) < closed + 0.01 * sampleRate);
	});
});
