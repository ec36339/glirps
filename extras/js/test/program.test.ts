import assert from 'node:assert/strict';
import { describe, test } from 'node:test';

import { checkProgram, ProgramError, waveforms } from '../lib/program.js';

const voice = {};
const held = { gate: 'held', voices: [voice] };

function errorsOf(input: unknown): string[] {
	try {
		checkProgram(input);
	} catch (error) {
		assert.ok(error instanceof ProgramError, String(error));
		return error.errors.map(({ path, message }) => `${path}: ${message}`);
	}
	return [];
}

/** A program with one value set at a path such as `voices.0.envelope.sustainLevel`. */
function withField(path: string, value: unknown): unknown {
	const program: Record<string, unknown> = { gate: 'held', voices: [{ envelope: {} }], basePitch: {} };
	const keys = path.split('.');
	const last = keys.pop() as string;
	let at = program;
	for (const key of keys) at = at[key] as Record<string, unknown>;
	at[last] = value;
	return program;
}

describe('checkProgram', () => {
	test('fills in every default', () => {
		assert.deepEqual(checkProgram(held), {
			semitone: 36,
			cents: 0,
			releaseSubtick: 0,
			outputGain: 1,
			voices: [{
				waveform: waveforms.indexOf('pulse'),
				pulseWidth: 0.5,
				gain: 1,
				attackSeconds: 0.002,
				decaySeconds: 0.006,
				sustainLevel: 1,
				releaseSeconds: 0.006,
			}],
		});
	});

	const ranges: [path: string, min: number, max: number, integer?: boolean][] = [
		['basePitch.semitone', 0, 119, true],
		['basePitch.cents', -1200, 1200, true],
		['outputGain', 0, 1],
		['voices.0.pulseWidth', 0, 1],
		['voices.0.gain', 0, 1],
		['voices.0.envelope.attackSeconds', 0.002, 8],
		['voices.0.envelope.decaySeconds', 0.006, 24],
		['voices.0.envelope.sustainLevel', 0, 1],
		['voices.0.envelope.releaseSeconds', 0.006, 24],
	];
	for (const [path, min, max, integer] of ranges) {
		test(`checks the range of ${path}`, () => {
			assert.deepEqual(errorsOf(withField(path, min)), []);
			assert.deepEqual(errorsOf(withField(path, max)), []);
			const name = path.replace('voices.0', 'voices[0]');
			const message = `${name}: must be ${integer ? 'an integer ' : ''}from ${min} to ${max}`;
			const step = integer ? 1 : 1e-6;
			for (const bad of [min - step, max + step, NaN, Infinity, -Infinity, '1', null, true]) {
				assert.deepEqual(errorsOf(withField(path, bad)), [message], `${path} = ${String(bad)}`);
			}
			if (integer) assert.deepEqual(errorsOf(withField(path, min + 0.5)), [message]);
		});
	}

	test('accepts each waveform and rejects others', () => {
		for (const waveform of waveforms) assert.deepEqual(errorsOf(withField('voices.0.waveform', waveform)), []);
		for (const bad of ['sine', 'Pulse', 2, null]) {
			assert.deepEqual(errorsOf(withField('voices.0.waveform', bad)),
				['voices[0].waveform: must be one of triangle, sawtooth, pulse, noise']);
		}
	});

	test('takes a release time in steps of a sixteenth of a tick', () => {
		const subtick = (releaseTick: number) => checkProgram({ ...held, gate: { releaseTick } }).releaseSubtick;
		assert.equal(subtick(1 / 16), 1);
		assert.equal(subtick(12.5), 200);
		assert.equal(subtick(30000), 480000);
		for (const bad of [0, -1, 30000.0625, NaN]) {
			assert.deepEqual(errorsOf({ ...held, gate: { releaseTick: bad } }),
				['gate.releaseTick: must be from 0.0625 to 30000']);
		}
		assert.deepEqual(errorsOf({ ...held, gate: { releaseTick: 1.01 } }),
			['gate.releaseTick: must be a multiple of 1/16']);
	});

	test('requires a gate', () => {
		assert.deepEqual(errorsOf({ voices: [voice] }), ['gate: is required']);
		assert.deepEqual(errorsOf({ ...held, gate: {} }), ['gate.releaseTick: is required']);
		for (const bad of ['open', null, 1, []]) {
			assert.deepEqual(errorsOf({ ...held, gate: bad }), ["gate: must be 'held' or { releaseTick }"]);
		}
	});

	test('takes one to four voices', () => {
		const message = 'voices: must be an array of 1 to 4 voices';
		assert.deepEqual(errorsOf({ gate: 'held', voices: [voice, voice, voice, voice] }), []);
		for (const voices of [undefined, [], [voice, voice, voice, voice, voice], voice, 'one']) {
			assert.deepEqual(errorsOf({ gate: 'held', voices }), [message]);
		}
		for (const bad of [null, undefined, 1, []]) {
			assert.deepEqual(errorsOf({ gate: 'held', voices: [bad] }), ['voices[0]: must be an object']);
		}
		// A hole in a sparse array is a missing voice, not one with defaults.
		assert.deepEqual(errorsOf({ gate: 'held', voices: new Array(1) }), ['voices[0]: must be an object']);
	});

	test('rejects fields it does not know, at every level', () => {
		const message = 'is not a supported field';
		assert.deepEqual(errorsOf({ ...held, tempo: 1 }), [`tempo: ${message}`]);
		assert.deepEqual(errorsOf({ ...held, filter: {} }), [`filter: ${message}`]);
		assert.deepEqual(errorsOf(withField('basePitch.note', 'C-3')), [`basePitch.note: ${message}`]);
		assert.deepEqual(errorsOf({ ...held, gate: { releaseTick: 1, onset: 0 } }), [`gate.onset: ${message}`]);
		assert.deepEqual(errorsOf(withField('voices.0.tables', {})), [`voices[0].tables: ${message}`]);
		assert.deepEqual(errorsOf(withField('voices.0.envelope.attack', 1)),
			[`voices[0].envelope.attack: ${message}`]);
	});

	test('rejects what is not an object', () => {
		for (const bad of [undefined, null, 1, 'held', []]) {
			assert.deepEqual(errorsOf(bad), [': must be an object']);
		}
		assert.deepEqual(errorsOf(withField('basePitch', 4)), ['basePitch: must be an object']);
		assert.deepEqual(errorsOf(withField('voices.0.envelope', null)), ['voices[0].envelope: must be an object']);
	});

	test('accepts format version 1 only', () => {
		assert.deepEqual(errorsOf({ ...held, formatVersion: 1 }), []);
		assert.deepEqual(errorsOf({ ...held, formatVersion: 2 }), ['formatVersion: must be 1']);
	});

	test('reports every error at once', () => {
		const input = { outputGain: 2, voices: [{ gain: -1 }, { waveform: 'sine' }], extra: 0 };
		assert.deepEqual(errorsOf(input).map((line) => line.split(':')[0]).sort(),
			['extra', 'gate', 'outputGain', 'voices[0].gain', 'voices[1].waveform']);
		assert.throws(() => checkProgram(input), /invalid sound program: extra is not a supported field; /);
	});

	test('copies the program', () => {
		const input = { gate: 'held' as const, voices: [{ gain: 0.5 }] };
		const checked = checkProgram(input);
		input.voices[0] = { gain: 1 };
		assert.equal(checked.voices[0]?.gain, 0.5);
	});
});
