// The output buses: how many there are, where sounds go, and what the page can
// connect. The one-bus output itself is pinned in `golden.test.ts`.

import assert from 'node:assert/strict';
import { describe, test } from 'node:test';

import { FakeContext, type FakeGain } from './fake-audio.js';
import { createSynth, exact, firstSound, held, peak, timed } from './play.js';
import { Synth, limits, type CreateOptions, type SoundProgram } from '../lib/glirps.js';

const tone = timed({ waveform: 'sawtooth' }, 320);
const hiss = timed({ waveform: 'noise' }, 320);

/** The newest fake worklet node of a context, which is what `Synth` made. */
const nodeOf = (context: FakeContext) => context.nodes.at(-1) as NonNullable<(typeof context.nodes)[number]>;

const isSilent = (samples: Float32Array) => samples.every((sample) => sample === 0);

/** Renders sounds on the buses of a new synth and returns each bus. */
async function renderOn(buses: number, starts: readonly { program: SoundProgram; bus?: number; seed?: number;
	at?: number }[], seconds = 0.5, create: CreateOptions = {}): Promise<Float32Array[]> {
	const { context, synth, warnings } = await createSynth(undefined, { buses, ...create });
	for (const { program, bus, seed = 0, at } of starts) {
		synth.start(await synth.loadProgram(program), {
			seed,
			...(bus === undefined ? {} : { bus }),
			...(at === undefined ? {} : { at }),
		});
	}
	const samples = await context.renderBuses(seconds);
	assert.deepEqual(warnings, []);
	synth.close();
	return samples;
}

describe('creating buses', () => {
	test('a synth has one bus by default, and it is the output', async () => {
		const { context, synth } = await createSynth();
		assert.equal(synth.busCount, 1);
		assert.equal(synth.bus(0), synth.output);
		assert.equal(synth.output.gain.value, 0.5);
		const node = nodeOf(context);
		assert.equal(node.numberOfInputs, 0);
		assert.equal(node.numberOfOutputs, 1);
		assert.deepEqual(node.outputChannelCount, [1]);
		assert.deepEqual(node.destinations, [synth.output]);
		synth.close();
	});

	test('`buses` makes that many mono outputs, each with its own gain node', async () => {
		for (const buses of [2, 3, limits.buses.max]) {
			const { context, synth } = await createSynth(undefined, { buses });
			assert.equal(synth.busCount, buses);
			const node = nodeOf(context);
			assert.equal(node.numberOfInputs, 0);
			assert.equal(node.numberOfOutputs, buses);
			assert.deepEqual(node.outputChannelCount, Array(buses).fill(1));
			const gains = Array.from({ length: buses }, (_, i) => synth.bus(i));
			assert.equal(new Set(gains).size, buses, 'the buses are distinct');
			assert.equal(synth.output, gains[0]);
			gains.forEach((gain, i) => {
				assert.equal(gain.gain.value, 0.5);
				assert.equal(node.destinations[i], gain, `output ${i} feeds bus ${i}`);
			});
			synth.close();
		}
	});

	test('rejects a number of buses that is not an integer from 1 to the limit', async () => {
		const context = new FakeContext().asAudioContext();
		for (const buses of [0, -1, limits.buses.max + 1, 1.5, NaN, Infinity]) {
			await assert.rejects(Synth.create(context, { buses }), RangeError, `buses: ${buses}`);
		}
		await assert.rejects(Synth.create(context, { buses: '2' as never }), TypeError);
	});

	test('the limit is the engine\'s: every one of its buses can be used', async () => {
		const buses = limits.buses.max;
		const starts = Array.from({ length: buses }, (_, bus) => ({ program: tone, bus, seed: bus }));
		const output = await renderOn(buses, starts);
		assert.ok(output.every((samples) => peak(samples) > 0.05));
	});
});

describe('bus(i)', () => {
	test('returns the bus, and rejects an index that is not one', async () => {
		const { synth } = await createSynth(undefined, { buses: 3 });
		for (const i of [0, 1, 2]) assert.ok(synth.bus(i));
		for (const i of [-1, 3, 4, 1.5, NaN, Infinity]) assert.throws(() => synth.bus(i), RangeError, `bus(${i})`);
		for (const i of ['1', null, undefined, {}]) assert.throws(() => synth.bus(i as never), TypeError);
		synth.close();
	});

	test('with one bus, only 0 is an index', async () => {
		const { synth } = await createSynth();
		assert.throws(() => synth.bus(1), RangeError);
		synth.close();
	});
});

describe('routing', () => {
	test('a sound on a bus is heard on that bus only, and the others are exactly silent', async () => {
		for (let bus = 0; bus < 4; ++bus) {
			const output = await renderOn(4, [{ program: tone, bus }]);
			output.forEach((samples, i) => {
				if (i === bus) assert.ok(peak(samples) > 0.05, `bus ${bus} is audible`);
				else assert.ok(isSilent(samples), `bus ${i} is silent for a sound on bus ${bus}`);
			});
		}
	});

	test('a sound that names no bus is heard on bus 0', async () => {
		const output = await renderOn(3, [{ program: tone }]);
		assert.ok(peak(output[0] as Float32Array) > 0.05);
		assert.ok(isSilent(output[1] as Float32Array) && isSilent(output[2] as Float32Array));
	});

	test('the sounds of a bus are summed, and a bus does not change a sound', async () => {
		const a = { program: tone, seed: 1 };
		const b = { program: hiss, seed: 2 };
		// Compares samples exactly: the output stage's filters round a sum
		// differently from the sum of their outputs.
		const [aAlone] = await renderOn(1, [a], 0.5, exact);
		const [bAlone] = await renderOn(1, [b], 0.5, exact);
		const together = await renderOn(3, [{ ...a, bus: 2 }, { ...b, bus: 2 }], 0.5, exact);
		const sum = Float32Array.from(aAlone as Float32Array, (sample, i) => sample + (bAlone as Float32Array)[i]!);
		assert.deepEqual(together[2], sum);
		assert.ok(isSilent(together[0] as Float32Array) && isSilent(together[1] as Float32Array));
		// On another bus, the same sound is the same samples.
		const [elsewhere] = (await renderOn(3, [{ ...a, bus: 1 }], 0.5, exact)).slice(1);
		assert.deepEqual(elsewhere, aAlone);
	});

	test('sounds on different buses do not mix', async () => {
		const [aAlone] = await renderOn(1, [{ program: tone, seed: 1 }]);
		const [bAlone] = await renderOn(1, [{ program: hiss, seed: 2 }]);
		const output = await renderOn(2, [{ program: tone, seed: 1, bus: 0 }, { program: hiss, seed: 2, bus: 1 }]);
		assert.deepEqual(output[0], aAlone);
		assert.deepEqual(output[1], bAlone);
	});

	test('scheduled sounds on different buses start at the frame they would on one', async () => {
		const at = 0.1;
		const [one] = await renderOn(1, [{ program: tone, at }]);
		const output = await renderOn(3, [{ program: tone, at, bus: 0 }, { program: tone, at, bus: 2 }]);
		const expected = firstSound(one as Float32Array);
		assert.ok(expected > 0.09 * 48000, `it starts at frame ${expected}`);
		assert.equal(firstSound(output[0] as Float32Array), expected);
		assert.equal(firstSound(output[2] as Float32Array), expected);
		assert.ok(isSilent(output[1] as Float32Array));
	});

	test('does not depend on the size of the render quantum', async () => {
		const scene = [{ program: hiss, seed: 7, bus: 1 }, { program: tone, seed: 3, bus: 0 }];
		const usual = await renderOn(2, scene);
		for (const quantumFrames of [1, 100, 480]) {
			const { context, synth } = await createSynth({ quantumFrames }, { buses: 2 });
			for (const { program, seed, bus } of scene) synth.start(await synth.loadProgram(program), { seed, bus });
			const output = await context.renderBuses(0.5);
			output.forEach((samples, i) => {
				assert.deepEqual(samples.subarray(0, 24000), (usual[i] as Float32Array).subarray(0, 24000),
					`bus ${i} with ${quantumFrames} frames`);
			});
			synth.close();
		}
	});

	test('a held sound keeps its bus, and two sounds on one bus play on their own', async () => {
		const { context, synth, warnings } = await createSynth(undefined, { buses: 2 });
		const program = await synth.loadProgram(held({ waveform: 'triangle' }));
		const first = synth.start(program, { bus: 1 });
		const second = synth.start(program, { bus: 1, seed: 1 });
		const output = await context.renderBuses(0.2);
		assert.ok(isSilent(output[0] as Float32Array));
		assert.ok(peak(output[1] as Float32Array) > 0.05);
		first.setGate(false);
		const after = await context.renderBuses(0.3);
		assert.equal(first.result?.reason, 'completed');
		assert.equal(second.result, undefined);
		assert.ok(isSilent(after[0] as Float32Array));
		assert.ok(peak(after[1] as Float32Array) > 0.05, 'the second sound plays on');
		assert.deepEqual(warnings, []);
		synth.close();
	});
});

describe('the bus of a sound', () => {
	test('is checked before anything reaches the worklet', async () => {
		const { context, synth } = await createSynth(undefined, { buses: 2 });
		const program = await synth.loadProgram(tone);
		const port = nodeOf(context).port;
		const original = port.postMessage.bind(port);
		const sent: unknown[] = [];
		port.postMessage = (message, transfer) => {
			sent.push(message);
			original(message, transfer);
		};
		for (const bus of [-1, 2, 3, 0.5, NaN, Infinity]) {
			assert.throws(() => synth.start(program, { bus }), RangeError, `bus: ${bus}`);
		}
		for (const bus of ['0', null, {}]) assert.throws(() => synth.start(program, { bus: bus as never }), TypeError);
		assert.deepEqual(sent, []);
		synth.start(program, { bus: 1 });
		assert.equal(sent.length, 1);
		synth.close();
	});

	test('with one bus, only 0 is valid', async () => {
		const { synth } = await createSynth();
		const program = await synth.loadProgram(tone);
		assert.throws(() => synth.start(program, { bus: 1 }), RangeError);
		synth.start(program, { bus: 0 }).stop();
		synth.close();
	});
});

describe('closing and statistics', () => {
	test('close disconnects the node and every bus', async () => {
		const { context, synth } = await createSynth(undefined, { buses: 3 });
		const gains = [0, 1, 2].map((i) => synth.bus(i) as unknown as FakeGain);
		assert.ok(gains.every((gain) => gain.connected));
		synth.close();
		assert.equal(nodeOf(context).connected, false);
		assert.deepEqual(gains.map((gain) => gain.connected), [false, false, false]);
	});

	test('a failed engine start disconnects every bus', async () => {
		const context = new FakeContext({ sampleRate: 4000 });
		await assert.rejects(Synth.create(context.asAudioContext(), { buses: 2 }));
		assert.equal(nodeOf(context).connected, false);
	});

	test('an ended sound frees its slot, whatever its bus', async () => {
		const { context, synth, warnings } = await createSynth(undefined, { buses: 4 });
		const program = await synth.loadProgram(timed({}, 16));
		// Two rounds of 16, which would not fit if the first did not free its slots.
		const start = (round: number) =>
			Array.from({ length: 16 }, (_, i) => synth.start(program, { bus: (i + round) % 4, seed: i }));
		const first = start(0);
		await context.render(0.5);
		assert.ok(first.every((sound) => sound.result?.reason === 'completed'));
		const second = start(1);
		await context.render(0.5);
		assert.ok(second.every((sound) => sound.result?.reason === 'completed'));
		assert.deepEqual(warnings, []);
		assert.equal((await synth.debugStats()).rejected, 0);
		synth.close();
	});

	test('the peak covers every bus', async () => {
		const { context, synth } = await createSynth(undefined, { buses: 4 });
		synth.start(await synth.loadProgram(tone), { bus: 3 });
		const output = await context.renderBuses(0.3);
		const stats = await synth.debugStats();
		assert.ok(stats.peak > 0.05);
		assert.equal(stats.peak, peak(output[3] as Float32Array));
		assert.equal(stats.nonFinite, 0);
		synth.close();
	});
});
