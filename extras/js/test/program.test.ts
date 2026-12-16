import assert from 'node:assert/strict';
import { describe, test } from 'node:test';

import { defaults, limits, subticksPerBaseTick, type LimitName } from '../lib/limits.js';
import { ProgramError, raisedSustainModes, waveforms } from '../lib/program.js';
import { checkProgram, validateProgram } from '../lib/validate.js';

const voice = {};
const held = { gate: 'held', voices: [voice] };

function errorsOf(input: unknown): string[] {
	const result = validateProgram(input);
	return result.ok ? [] : result.errors.map(({ path, message }) => `${path}: ${message}`);
}

/** The paths of the errors. */
const pathsOf = (input: unknown) => errorsOf(input).map((line) => line.split(':')[0]);

/** A program with one value set at a path such as `voices.0.envelope.sustainLevel`. */
function withField(path: string, value: unknown): unknown {
	const program: Record<string, unknown> = {
		gate: 'held', voices: [{ envelope: {} }, {}], basePitch: {}, grit: { bitDepths: {} },
		filter: { keyTracking: { referencePitch: {} } },
	};
	const keys = path.split('.');
	const last = keys.pop() as string;
	let at = program;
	for (const key of keys) at = at[key] as Record<string, unknown>;
	at[last] = value;
	return program;
}

const withVoice = (fields: object, grit: object = {}) => ({ gate: 'held', grit, voices: [fields] });
const withTable = (name: string, table: unknown, grit: object = {}) => withVoice({ tables: { [name]: table } }, grit);
const withFilterTable = (name: string, table: unknown) => ({ ...held, filter: { tables: { [name]: table } } });
const withLfo = (name: string, lfo: unknown) => withVoice({ lfos: { [name]: lfo } });
const noLfo = { enabled: false, shape: 0, hz: 1, depth: 0, phase: 0, delaySubticks: 0, fadeInSubticks: 0, restart: 0 };

describe('checkProgram', () => {
	test('fills in every default', () => {
		assert.deepEqual(checkProgram(held), {
			semitone: 36,
			cents: 0,
			releaseSubtick: 0,
			outputGain: 1,
			pitchGlideSeconds: 0,
			grit: {
				tickMultiplier: 1,
				steppingMode: 0,
				pitchBits: 16,
				pulseWidthBits: 12,
				cutoffBits: 11,
				resonanceBits: 4,
				gainBits: 4,
				enableSidAdsrDelayBug: false,
				enableSidDecayRate: false,
				raisedSustain: 0,
				snapSustainChanges: false,
				releaseFromSustainLevel: false,
				enableSidRingMod: false,
			},
			filter: {
				modes: 1, cutoffHz: 20000, resonanceQ: 0.707, saturation: 0,
				keyTracking: { amount: 0, referenceSemitone: 36, referenceCents: 0, voice: -1 },
				cutoffLfo: noLfo,
			},
			scale: [],
			voices: [{
				waveform: waveforms.indexOf('pulse'),
				pulseWidth: 0.5,
				gain: 1,
				attackSeconds: 0.002,
				decaySeconds: 0.006,
				sustainLevel: 1,
				releaseSeconds: 0.006,
				startSubtick: 0,
				ringModSource: -1,
				hardSyncSource: -1,
				bypassFilter: false,
				restartPhaseOnGate: false,
				pitchSlideBounds: { min: undefined, max: undefined },
				pulseWidthDeltaBounds: { min: undefined, max: undefined },
				pitchOffsetLfo: noLfo,
				pulseWidthLfo: noLfo,
				gainLfo: noLfo,
				pitchGlideSeconds: 0,
			}],
			tables: [],
		});
	});

	test('takes every default written out', () => {
		const { basePitch, grit, filter, keyTracking, outputGain, envelope } = defaults;
		const written = {
			gate: 'held', basePitch, grit, filter: { ...filter, keyTracking }, outputGain,
			voices: [{ ...defaults.voice, envelope }],
		};
		assert.deepEqual(checkProgram(written), checkProgram(held));
	});

	const ranges: [path: string, limit: LimitName, integer?: boolean][] = [
		['basePitch.semitone', 'semitone', true],
		['basePitch.cents', 'cents', true],
		['outputGain', 'outputGain'],
		['pitchGlideSeconds', 'pitchGlideSeconds'],
		['voices.0.pitchGlideSeconds', 'pitchGlideSeconds'],
		['grit.tickMultiplier', 'tickMultiplier', true],
		['grit.bitDepths.pitch', 'bitDepth', true],
		['grit.bitDepths.pulseWidth', 'bitDepth', true],
		['grit.bitDepths.cutoff', 'bitDepth', true],
		['grit.bitDepths.resonance', 'bitDepth', true],
		['grit.bitDepths.gain', 'bitDepth', true],
		['filter.cutoffHz', 'cutoffHz'],
		['filter.resonanceQ', 'resonanceQ'],
		['filter.saturation', 'saturation'],
		['filter.keyTracking.amount', 'keyTrackingAmount'],
		['filter.keyTracking.referencePitch.semitone', 'semitone', true],
		['filter.keyTracking.referencePitch.cents', 'cents', true],
		['voices.0.pulseWidth', 'pulseWidth'],
		['voices.0.gain', 'voiceGain'],
		['voices.0.envelope.attackSeconds', 'attackSeconds'],
		['voices.0.envelope.decaySeconds', 'decaySeconds'],
		['voices.0.envelope.sustainLevel', 'sustainLevel'],
		['voices.0.envelope.releaseSeconds', 'releaseSeconds'],
	];
	for (const [path, limit, integer] of ranges) {
		test(`checks the range of ${path}`, () => {
			const { min, max } = limits[limit];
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

	test('accepts each name of each list and rejects others', () => {
		const lists: [path: string, names: string[]][] = [
			['voices.0.waveform', ['triangle', 'sawtooth', 'pulse', 'noise']],
			['grit.steppingMode', ['truncate', 'round']],
		];
		for (const [path, names] of lists) {
			for (const name of names) assert.deepEqual(errorsOf(withField(path, name)), []);
			for (const bad of ['sine', 'Pulse', 2, null]) {
				assert.deepEqual(errorsOf(withField(path, bad)),
					[`${path.replace('.0', '[0]')}: must be one of ${names.join(', ')}`]);
			}
		}
	});

	test('takes a release time in whole subticks', () => {
		const subtick = (releaseSubtick: number) => checkProgram({ ...held, gate: { releaseSubtick } }).releaseSubtick;
		assert.equal(subtick(1), 1);
		assert.equal(subtick(200), 200);
		assert.equal(subtick(480000), 480000);
		for (const bad of [0, -1, 480001, 1.5, NaN, '1']) {
			assert.deepEqual(errorsOf({ ...held, gate: { releaseSubtick: bad } }),
				['gate.releaseSubtick: must be an integer from 1 to 480000']);
		}
	});

	test('requires a gate', () => {
		assert.deepEqual(errorsOf({ voices: [voice] }), ['gate: is required']);
		assert.deepEqual(errorsOf({ ...held, gate: {} }), ['gate.releaseSubtick: is required']);
		for (const bad of ['open', null, 1, []]) {
			assert.deepEqual(errorsOf({ ...held, gate: bad }),
				["gate: must be 'held', { releaseSubtick }, or { releaseTick }"]);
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

	test('takes a scale of ascending degrees', () => {
		for (const scale of [[], [0], [0, 2, 4, 5, 7, 9, 11], Array.from({ length: 12 }, (_, i) => i), [3, 7]]) {
			assert.deepEqual(errorsOf({ ...held, scale }), []);
		}
		for (const scale of [[0, 0], [2, 1], [-1], [12], [1.5], new Array(1), Array(13).fill(0), 'major', null]) {
			assert.notDeepEqual(errorsOf({ ...held, scale }), [], JSON.stringify(scale));
		}
		assert.deepEqual(errorsOf({ ...held, scale: [0, 5, 3] }),
			['scale[2]: must be greater than the degree before it']);
	});

	test('takes each filter mode once, or none', () => {
		const modes = (value: unknown) => ({ ...held, filter: { modes: value } });
		const bits = (value: string[]) => checkProgram(modes(value)).filter.modes;
		assert.equal(bits([]), 0);
		assert.equal(bits(['lowpass']), 1);
		assert.equal(bits(['notch', 'bandpass']), 10);
		assert.equal(bits(['lowpass', 'bandpass', 'highpass', 'notch']), 15);
		assert.deepEqual(errorsOf(modes(['lowpass', 'lowpass'])), ['filter.modes[1]: must not repeat a mode']);
		for (const bad of [['allpass'], 'lowpass', new Array(1), null]) {
			assert.notDeepEqual(errorsOf(modes(bad)), [], JSON.stringify(bad));
		}
	});

	test('takes another voice as a source of ring modulation and hard sync', () => {
		for (const name of ['ringModSource', 'hardSyncSource']) {
			assert.deepEqual(errorsOf({ gate: 'held', voices: [{ [name]: 1 }, { [name]: 0 }] }), []);
			for (const bad of [0, 2, -1, 0.5, '1', null]) {
				assert.deepEqual(errorsOf({ gate: 'held', voices: [{ [name]: bad }, {}] }),
					[`voices[0].${name}: must be the index of another voice`]);
			}
		}
	});

	test('takes a voice out of the filter', () => {
		assert.equal(checkProgram(withVoice({ bypassFilter: true })).voices[0]?.bypassFilter, true);
		for (const bad of [0, 1, 'true', null]) {
			assert.deepEqual(errorsOf(withVoice({ bypassFilter: bad })),
				['voices[0].bypassFilter: must be true or false']);
		}
	});

	test('takes a start time in whole subticks', () => {
		assert.equal(checkProgram(withVoice({ startSubtick: 40 })).voices[0]?.startSubtick, 40);
		assert.deepEqual(errorsOf(withVoice({ startSubtick: 480000 })), []);
		for (const bad of [-1, 480001, 0.5]) {
			assert.deepEqual(errorsOf(withVoice({ startSubtick: bad })),
				['voices[0].startSubtick: must be an integer from 0 to 480000']);
		}
	});

	test('rejects fields it does not know, at every level', () => {
		const message = 'is not a supported field';
		const cases: [input: unknown, path: string][] = [
			[{ ...held, tempo: 1 }, 'tempo'],
			[withField('basePitch.note', 'C-3'), 'basePitch.note'],
			[withField('grit.scale', 1), 'grit.scale'],
			[withField('grit.bitDepths.volume', 1), 'grit.bitDepths.volume'],
			[withField('filter.cutoff', 1), 'filter.cutoff'],
			[{ ...held, filter: { tables: { gain: {} } } }, 'filter.tables.gain'],
			[{ ...held, gate: { releaseSubtick: 1, onset: 0 } }, 'gate.onset'],
			[withVoice({ pan: 0 }), 'voices[0].pan'],
			[withField('voices.0.envelope.attack', 1), 'voices[0].envelope.attack'],
			[withTable('cutoff', { values: [100] }), 'voices[0].tables.cutoff'],
			[withTable('gain', { values: [1], every: 1 }), 'voices[0].tables.gain.every'],
			[withTable('gain', { segments: [{ values: [1], at: 1 }] }), 'voices[0].tables.gain.segments[0].at'],
			[withTable('gain', { values: [1], loop: { fromSubtick: 0, to: 1 } }), 'voices[0].tables.gain.loop.to'],
			[withVoice({ tables: { gain: { values: [1] }, gainBounds: {} } }), 'voices[0].tables.gainBounds'],
			[withVoice({ tables: { pitchSlide: { values: [1] }, pitchSlideBounds: { mid: 1 } } }),
				'voices[0].tables.pitchSlideBounds.mid'],
			[withVoice({ lfos: { cutoff: { hz: 1, depth: 1 } } }), 'voices[0].lfos.cutoff'],
			[withLfo('gain', { hz: 1, depth: 1, rate: 1 }), 'voices[0].lfos.gain.rate'],
			[{ ...held, filter: { lfos: { resonance: { hz: 1, depth: 1 } } } }, 'filter.lfos.resonance'],
		];
		for (const [input, path] of cases) assert.deepEqual(errorsOf(input), [`${path}: ${message}`]);
	});

	test('rejects what is not an object', () => {
		for (const bad of [undefined, null, 1, 'held', []]) {
			assert.deepEqual(errorsOf(bad), [': must be an object']);
		}
		assert.deepEqual(errorsOf(withField('basePitch', 4)), ['basePitch: must be an object']);
		assert.deepEqual(errorsOf(withField('grit', null)), ['grit: must be an object']);
		assert.deepEqual(errorsOf(withField('filter', [])), ['filter: must be an object']);
		assert.deepEqual(errorsOf(withField('voices.0.envelope', null)), ['voices[0].envelope: must be an object']);
		assert.deepEqual(errorsOf(withTable('gain', 1)), ['voices[0].tables.gain: must be an object']);
	});

	test('accepts format versions 1 to 4 only', () => {
		for (const version of [1, 2, 3, 4]) assert.deepEqual(errorsOf({ ...held, formatVersion: version }), []);
		for (const bad of [0, 5, 1.5, '2', null]) {
			assert.deepEqual(errorsOf({ ...held, formatVersion: bad }),
				['formatVersion: must be 1, 2, 3, or 4'], String(bad));
		}
	});

	test('takes the key tracking of the filter', () => {
		const tracking = (keyTracking: unknown, voices: object[] = [{}, {}]) =>
			({ gate: 'held', voices, filter: { keyTracking } });
		assert.deepEqual(checkProgram(tracking({ amount: -1.5, referencePitch: { semitone: 48, cents: -25 } }))
			.filter.keyTracking, { amount: -1.5, referenceSemitone: 48, referenceCents: -25, voice: -1 });
		assert.equal(checkProgram(tracking({ source: 'basePitch' })).filter.keyTracking.voice, -1);
		assert.equal(checkProgram(tracking({ source: { voice: 1 } })).filter.keyTracking.voice, 1);

		const message = `must be 'basePitch' or { voice } with the index of a voice`;
		for (const bad of ['voice', 0, null, []]) {
			assert.deepEqual(errorsOf(tracking({ source: bad })), [`filter.keyTracking.source: ${message}`],
				JSON.stringify(bad));
		}
		for (const bad of [2, -1, 0.5, '0', undefined]) {
			assert.deepEqual(errorsOf(tracking({ source: { voice: bad } })),
				['filter.keyTracking.source.voice: must be the index of a voice'], String(bad));
		}
		assert.deepEqual(errorsOf(tracking({ source: { voice: 0, index: 0 } })),
			['filter.keyTracking.source.index: is not a supported field']);
		assert.deepEqual(errorsOf(tracking({ pitch: 36 })), ['filter.keyTracking.pitch: is not a supported field']);
		assert.deepEqual(errorsOf(tracking(null)), ['filter.keyTracking: must be an object']);
	});

	test('takes the SID ADSR delay bug setting', () => {
		const delay = (grit: object) => checkProgram(withVoice({}, grit)).grit.enableSidAdsrDelayBug;
		assert.equal(delay({}), false);
		assert.equal(delay({ enableSidAdsrDelayBug: true }), true);
		assert.equal(delay({ enableSidAdsrDelayBug: false }), false);
		for (const bad of [0, 1, 'true', null]) {
			assert.deepEqual(errorsOf(withVoice({}, { enableSidAdsrDelayBug: bad })),
				['grit.enableSidAdsrDelayBug: must be true or false']);
		}
	});

	test('takes the envelope flags of format version 4', () => {
		for (const name of ['enableSidDecayRate', 'snapSustainChanges', 'releaseFromSustainLevel'] as const) {
			const flag = (grit: object) => checkProgram(withVoice({}, grit)).grit[name];
			assert.equal(flag({}), false, name);
			assert.equal(flag({ [name]: true }), true, name);
			assert.equal(flag({ [name]: false }), false, name);
			for (const bad of [0, 1, 'true', null]) {
				assert.deepEqual(errorsOf(withVoice({}, { [name]: bad })), [`grit.${name}: must be true or false`]);
			}
		}
	});

	test('takes the raised sustain setting', () => {
		const raised = (grit: object) => checkProgram(withVoice({}, grit)).grit.raisedSustain;
		assert.equal(raised({}), raisedSustainModes.indexOf('rise'));
		for (const mode of raisedSustainModes) assert.equal(raised({ raisedSustain: mode }), raisedSustainModes.indexOf(mode));
		for (const bad of ['sid_fall', 'fall', 0, true, null]) {
			assert.deepEqual(errorsOf(withVoice({}, { raisedSustain: bad })),
				['grit.raisedSustain: must be one of rise, hold, sidFall'], String(bad));
		}
	});

	test('reads the deprecated SID sustain no-rise setting as a raised sustain', () => {
		const raised = (grit: object) => checkProgram(withVoice({}, grit)).grit.raisedSustain;
		assert.equal(raised({ enableSidSustainNoRise: true }), raisedSustainModes.indexOf('sidFall'));
		assert.equal(raised({ enableSidSustainNoRise: false }), raisedSustainModes.indexOf('rise'));
		for (const bad of [0, 1, 'true', null]) {
			assert.deepEqual(errorsOf(withVoice({}, { enableSidSustainNoRise: bad })),
				['grit.enableSidSustainNoRise: must be true or false']);
		}
		for (const both of [{ raisedSustain: 'sidFall', enableSidSustainNoRise: true },
			{ raisedSustain: 'rise', enableSidSustainNoRise: false }]) {
			assert.deepEqual(errorsOf(withVoice({}, both)),
				['grit: must not have both raisedSustain and enableSidSustainNoRise']);
		}
	});

	test('accepts a grit profile spread from the defaults', () => {
		assert.deepEqual(errorsOf(withVoice({}, { ...defaults.grit })), []);
	});

	test('takes the SID ring modulation setting', () => {
		const sidRingMod = (grit: object) => checkProgram(withVoice({}, grit)).grit.enableSidRingMod;
		assert.equal(sidRingMod({}), false);
		assert.equal(sidRingMod({ enableSidRingMod: true }), true);
		assert.equal(sidRingMod({ enableSidRingMod: false }), false);
		for (const bad of [0, 1, 'true', null]) {
			assert.deepEqual(errorsOf(withVoice({}, { enableSidRingMod: bad })),
				['grit.enableSidRingMod: must be true or false']);
		}
	});

	test('reports every error at once', () => {
		const input = { outputGain: 2, voices: [{ gain: -1 }, { waveform: 'sine' }], extra: 0 };
		assert.deepEqual(pathsOf(input).sort(),
			['extra', 'gate', 'outputGain', 'voices[0].gain', 'voices[1].waveform']);
		assert.throws(() => checkProgram(input),
			(error) => error instanceof ProgramError
				&& error.message.startsWith('invalid sound program: extra is not a supported field; '));
	});

	test('copies the program', () => {
		const input = { gate: 'held' as const, voices: [{ gain: 0.5 }] };
		const checked = checkProgram(input);
		input.voices[0] = { gain: 1 };
		assert.equal(checked.voices[0]?.gain, 0.5);
	});
});

describe('tables', () => {
	/** For each table, a value it takes and values it does not. */
	const kinds: [name: string, good: unknown[], bad: unknown[]][] = [
		['waveform', ['triangle', 'noise'], ['sine', 0, ['pulse', 'noise']]],
		['arpeggio', [-120, 120, [-120, 120], [3, 3]], [-121, 121, 0.5, [1, 0], [0, 0.5], [1], [1, 2, 3], '1']],
		['pitchSlide', [-4800, 4800, [-0.5, 0.5]], [-4801, 4801, NaN]],
		['pitchOffset', [-120, 120, 0.25, [-1, 1]], [-121, 121, Infinity]],
		['pulseWidthDelta', [-1, 1, [-0.1, 0.1]], [-1.1, 1.1]],
		['pulseWidth', [0, 1, [0.2, 0.8]], [-0.1, 1.1, [0.8, 0.2]]],
		['gain', [0, 1, [0, 1]], [-0.1, 1.1, [0], null]],
		['gate', [true, false], [0, 1, 'true', [false, true]]],
		['cutoff', [20, 20000, [20, 20000]], [19, 20001]],
		['resonance', [0.5, 20, [0.5, 20]], [0.4, 21]],
	];
	const isFilterTable = (name: string) => name === 'cutoff' || name === 'resonance';
	const program = (name: string, table: unknown, grit?: object) =>
		(isFilterTable(name) ? withFilterTable(name, table) : withTable(name, table, grit));
	const pathOf = (name: string) => (isFilterTable(name) ? `filter.tables.${name}` : `voices[0].tables.${name}`);

	for (const [name, good, bad] of kinds) {
		test(`checks the values of the ${name} table`, () => {
			assert.deepEqual(errorsOf(program(name, { values: good })), []);
			for (const value of bad) {
				assert.deepEqual(pathsOf(program(name, { values: [good[0], value] })), [`${pathOf(name)}.values[1]`],
					JSON.stringify(value));
			}
			assert.deepEqual(pathsOf(program(name, { values: new Array(1) })), [`${pathOf(name)}.values[0]`]);
		});

		const interpolates = ['pitchOffset', 'pulseWidth', 'gain', 'cutoff', 'resonance'].includes(name);
		test(`${interpolates ? 'interpolates' : 'does not interpolate'} the ${name} table`, () => {
			for (const mode of ['linear', 'catmullRom']) {
				const errors = errorsOf(program(name, { values: [good[0], good[0]], mode }));
				assert.deepEqual(errors, interpolates ? [] : [`${pathOf(name)}.mode: must be one of step`]);
			}
		});

		const exponential = ['pulseWidth', 'gain', 'cutoff', 'resonance'].includes(name);
		test(`${exponential ? 'interpolates' : 'does not interpolate'} the ${name} table exponentially`, () => {
			// A value above 0 that every table takes, or a waveform or a boolean.
			const value = typeof good[1] === 'number' && good[1] > 0 ? good[1] : good[0];
			const errors = errorsOf(program(name, { values: [value, value], mode: 'exponential' }));
			const modes = interpolates ? 'step, linear, catmullRom' : 'step';
			assert.deepEqual(errors, exponential ? [] : [`${pathOf(name)}.mode: must be one of ${modes}`]);
		});
	}

	test('take only values above 0 in an exponential segment', () => {
		const message = 'must be above 0 in an exponential segment';
		assert.deepEqual(errorsOf(withTable('gain', { values: [1, 0], mode: 'exponential' })),
			[`voices[0].tables.gain.values[1]: ${message}`]);
		assert.deepEqual(errorsOf(withTable('pulseWidth', { values: [[0, 0.5], 0.5], mode: 'exponential' })),
			[`voices[0].tables.pulseWidth.values[0]: ${message}`]);
		assert.deepEqual(errorsOf(withTable('gain', { values: [0.001, [0.5, 1]], mode: 'exponential' })), []);
		// The index of `InterpolationMode::exponential`.
		assert.equal(checkProgram(withTable('gain', { values: [0.5, 1], mode: 'exponential' })).tables[0]
			?.segments[0]?.mode, 3);
		// Other segments of the table may hold 0.
		assert.deepEqual(errorsOf(withTable('gain', { segments: [{ values: [0] },
			{ startSubtick: 16, values: [0.25, 1], mode: 'exponential' }] })), []);
		// Out of range is reported as such, not as 0 or below.
		assert.deepEqual(errorsOf(withTable('gain', { values: [-1, 1], mode: 'exponential' })),
			['voices[0].tables.gain.values[0]: must be a number from 0 to 1, or [min, max] of two']);
	});

	test('are encoded in subticks, with indices for names', () => {
		const table = { segments: [{ values: ['noise'] }, { startSubtick: 32, values: ['pulse', 'sawtooth'] }],
			loop: { fromSubtick: 24 } };
		assert.deepEqual(checkProgram({ gate: 'held', voices: [{}, { tables: { waveform: table } }] }).tables, [{
			target: 0,
			voice: 1,
			loops: true,
			loopStartSubtick: 24,
			restart: 0,
			segments: [
				{ startSubtick: 0, valueCount: 1, intervalSubticks: 16, mode: 0 },
				{ startSubtick: 32, valueCount: 2, intervalSubticks: 16, mode: 0 },
			],
			values: [[3, 3], [2, 2], [1, 1]],
		}]);
	});

	test('with durations are encoded as one segment for each value', () => {
		const { tables } = checkProgram(withTable('arpeggio',
			{ startSubtick: 16, values: [0, [5, 7], 12], durationsSubticks: [32, 16, 48], loop: { fromSubtick: 50 } }));
		assert.deepEqual(tables[0]?.segments, [
			{ startSubtick: 16, valueCount: 1, intervalSubticks: 32, mode: 0 },
			{ startSubtick: 48, valueCount: 1, intervalSubticks: 16, mode: 0 },
			{ startSubtick: 64, valueCount: 1, intervalSubticks: 48, mode: 0 },
		]);
		assert.deepEqual(tables[0]?.values, [[0, 0], [5, 7], [12, 12]]);
		// Also in a list of segments, between others.
		const listed = checkProgram(withTable('gate', { segments: [
			{ values: [true] },
			{ startSubtick: 16, values: [false, true], durationsSubticks: [16, 64], mode: 'step' },
			{ startSubtick: 96, values: [false] },
		] })).tables[0]?.segments.map(({ startSubtick, intervalSubticks }) => [startSubtick, intervalSubticks]);
		assert.deepEqual(listed, [[0, 16], [16, 16], [32, 64], [96, 16]]);
	});

	test('with durations end after the sum of the durations', () => {
		const table = (more: object) => ({ startSubtick: 16, values: [1, 2], durationsSubticks: [16, 32], ...more });
		assert.deepEqual(errorsOf(withTable('arpeggio', table({ loop: { fromSubtick: 63 } }))), []);
		assert.deepEqual(errorsOf(withTable('arpeggio', table({ loop: { fromSubtick: 64 } }))),
			['voices[0].tables.arpeggio.loop: must start before the table ends, at subtick 64']);
		const overlapping = { segments: [{ values: [1, 2], durationsSubticks: [16, 32] }, { startSubtick: 47, values: [3] }] };
		assert.deepEqual(errorsOf(withTable('arpeggio', overlapping)),
			['voices[0].tables.arpeggio.segments[1].startSubtick: must not overlap the segment before it']);
		assert.deepEqual(errorsOf(withTable('arpeggio',
			{ segments: [{ values: [1, 2], durationsSubticks: [16, 32] }, { startSubtick: 48, values: [3] }] })), []);
	});

	test('check durations', () => {
		const at = 'voices[0].tables.gain.durationsSubticks';
		const gain = (more: object, grit?: object) => errorsOf(withTable('gain', { values: [0.5, 1], ...more }, grit));
		assert.deepEqual(gain({ durationsSubticks: [16, 65535] }), []);
		for (const bad of [[16], [16, 16, 16], 16, null, 'x']) {
			assert.deepEqual(gain({ durationsSubticks: bad }), [`${at}: must be an array with one duration for each value`],
				JSON.stringify(bad));
		}
		for (const bad of [0, 65536, 1.5, -16, '16', null, NaN]) {
			assert.deepEqual(gain({ durationsSubticks: [16, bad] }), [`${at}[1]: must be an integer from 1 to 65535`],
				String(bad));
		}
		const both = `${at}: takes the place of the interval, so the segment must not have both`;
		assert.deepEqual(gain({ durationsSubticks: [16, 16], intervalSubticks: 16 }), [both]);
		assert.deepEqual(gain({ durationsSubticks: [16, 16], intervalTicks: 1 }), [both]);
		assert.deepEqual(gain({ durationsSubticks: [16, 16], mode: 'linear' }), [`${at}: needs the mode 'step'`]);
		assert.deepEqual(gain({ durationsSubticks: [16, 16], mode: 'step' }), []);
		// Each value of several lasts at least one effective tick, a single one need not.
		assert.deepEqual(gain({ durationsSubticks: [16, 15] }),
			[`${at}[1]: must be at least 16, so that each step lasts an effective tick`]);
		assert.deepEqual(gain({ durationsSubticks: [4, 4] }, { tickMultiplier: 4 }), []);
		assert.deepEqual(gain({ durationsSubticks: [3, 4] }, { tickMultiplier: 4 }),
			[`${at}[0]: must be at least 4, so that each step lasts an effective tick`]);
		assert.deepEqual(errorsOf(withTable('gain', { values: [1], durationsSubticks: [1] })), []);
		// Wrong values hide a count that does not match them.
		assert.deepEqual(errorsOf(withTable('gain', { values: [2], durationsSubticks: [16, 16] })),
			['voices[0].tables.gain.values[0]: must be a number from 0 to 1, or [min, max] of two']);
	});

	test('are written as one segment or as a list', () => {
		assert.deepEqual(errorsOf(withTable('gain', { values: [1], segments: [{ values: [1] }] })),
			['voices[0].tables.gain: takes either segments or values, not both']);
		assert.notDeepEqual(errorsOf(withTable('gain', { mode: 'step', segments: [{ values: [1] }] })), []);
		for (const bad of [{}, { values: [] }, { segments: [] }, { segments: {} }, { segments: [1] },
			{ segments: new Array(1) }]) {
			assert.notDeepEqual(errorsOf(withTable('gain', bad)), [], JSON.stringify(bad));
		}
	});

	test('take limited numbers of segments and values', () => {
		const segments = (count: number) =>
			({ segments: Array.from({ length: count }, (_, i) => ({ startSubtick: 16 * i, values: [1] })) });
		assert.deepEqual(errorsOf(withTable('gain', segments(256))), []);
		assert.notDeepEqual(errorsOf(withTable('gain', segments(257))), []);
		assert.deepEqual(errorsOf(withTable('gain', { values: Array(1024).fill(1) })), []);
		assert.notDeepEqual(errorsOf(withTable('gain', { values: Array(1025).fill(1) })), []);
		const halves = (second: number) =>
			({ segments: [{ values: Array(512).fill(1) }, { startSubtick: 8192, values: Array(second).fill(1) }] });
		assert.deepEqual(errorsOf(withTable('gain', halves(512))), []);
		assert.deepEqual(errorsOf(withTable('gain', halves(513))),
			['voices[0].tables.gain: must not have more than 1024 values']);
	});

	test('take segments that follow each other', () => {
		const two = (first: object, startSubtick: number) =>
			withTable('gain', { segments: [first, { startSubtick, values: [1] }] });
		// A step value lasts one interval; a ramp ends on its last value.
		const steps = { values: [0, 1, 0], intervalSubticks: 32 };
		const ramp = { ...steps, mode: 'linear' };
		const message = ['voices[0].tables.gain.segments[1].startSubtick: must not overlap the segment before it'];
		assert.deepEqual(errorsOf(two(steps, 96)), []);
		assert.deepEqual(errorsOf(two(steps, 95)), message);
		assert.deepEqual(errorsOf(two(ramp, 64)), []);
		assert.deepEqual(errorsOf(two(ramp, 63)), message);
		// A ramp of one value takes no time, but segments cannot start together.
		assert.deepEqual(errorsOf(two({ values: [1], mode: 'linear' }, 0)), message);
		assert.deepEqual(errorsOf(two({ startSubtick: 48, values: [1] }, 16)), message);
	});

	test('take times in whole subticks', () => {
		for (const [field, limit] of [['startSubtick', 'subtick'], ['intervalSubticks', 'intervalSubticks']] as const) {
			const { min, max } = limits[limit];
			const one = (value: unknown) => withTable('gain', { values: [1], [field]: value });
			const message = [`voices[0].tables.gain.${field}: must be an integer from ${min} to ${max}`];
			assert.deepEqual(errorsOf(one(min)), []);
			assert.deepEqual(errorsOf(one(max)), []);
			for (const bad of [min - 1, max + 1, 16.5, NaN, '16']) assert.deepEqual(errorsOf(one(bad)), message);
		}
	});

	test('need each of several step values to last an effective tick', () => {
		const stepped = (intervalSubticks: number, tickMultiplier: number) =>
			errorsOf(withTable('gain', { values: [0, 1], intervalSubticks }, { tickMultiplier }));
		const message = (least: number) =>
			[`voices[0].tables.gain.intervalSubticks: must be at least ${least}, `
				+ 'so that each step lasts an effective tick'];
		assert.deepEqual(stepped(16, 1), []);
		assert.deepEqual(stepped(15, 1), message(16));
		assert.deepEqual(stepped(4, 4), []);
		assert.deepEqual(stepped(3, 4), message(4));
		assert.deepEqual(stepped(6, 3), []);
		assert.deepEqual(stepped(5, 3), message(6));
		assert.deepEqual(stepped(1, 16), []);
		// A single value, and a ramp, may be shorter.
		assert.deepEqual(errorsOf(withTable('gain', { values: [1], intervalSubticks: 1 })), []);
		assert.deepEqual(errorsOf(withTable('gain', { values: [0, 1], intervalSubticks: 1, mode: 'linear' })), []);
		// The multiplier counts wherever the program states it.
		const tables = { gain: { values: [0, 1], intervalSubticks: 4 } };
		assert.deepEqual(errorsOf({ gate: 'held', voices: [{ tables }], grit: { tickMultiplier: 4 } }), []);
	});

	test('loop from a time before their end', () => {
		const looped = (loop: unknown, table: object = { values: [0, 1, 0] }) =>
			errorsOf(withTable('gain', { ...table, loop }));
		for (const loop of [true, false, { fromSubtick: 0 }, { fromSubtick: 47 }]) {
			assert.deepEqual(looped(loop), []);
		}
		assert.deepEqual(looped({ fromSubtick: 48 }),
			['voices[0].tables.gain.loop: must start before the table ends, at subtick 48']);
		assert.deepEqual(looped(true, { values: [1], mode: 'linear' }),
			['voices[0].tables.gain.loop: must start before the table ends, at subtick 0']);
		assert.deepEqual(looped({}), ['voices[0].tables.gain.loop.fromSubtick: is required']);
		for (const bad of [{ fromSubtick: -1 }, { fromSubtick: 0.5 }, 1, null, 'yes']) {
			assert.notDeepEqual(looped(bad), [], JSON.stringify(bad));
		}
	});

	test('restart on the gate their place allows', () => {
		const restartOf = (program: unknown) => checkProgram(program).tables.map((table) => table.restart);
		const filterTable = (restart: unknown) =>
			({ gate: 'held', voices: [{}], filter: { tables: { cutoff: { values: [1000], restart } } } });
		assert.deepEqual(restartOf(withTable('gain', { values: [1] })), [0]);
		assert.deepEqual(restartOf(withTable('gain', { values: [1], restart: 'never' })), [0]);
		assert.deepEqual(restartOf(withTable('gain', { values: [1], restart: 'gateOn' })), [1]);
		assert.deepEqual(restartOf(filterTable('never')), [0]);
		assert.deepEqual(restartOf(filterTable('instanceGateOn')), [2]);
		assert.deepEqual(restartOf(filterTable('anyVoiceGateOn')), [3]);
		for (const bad of ['instanceGateOn', 'anyVoiceGateOn', 'always', true, null]) {
			assert.deepEqual(errorsOf(withTable('gain', { values: [1], restart: bad })),
				['voices[0].tables.gain.restart: must be one of never, gateOn'], String(bad));
		}
		assert.deepEqual(errorsOf(filterTable('gateOn')),
			['filter.tables.cutoff.restart: must be one of never, instanceGateOn, anyVoiceGateOn']);
		assert.deepEqual(errorsOf(withTable('gate', { values: [true], restart: 'never' })), []);
		assert.deepEqual(errorsOf(withTable('gate', { values: [true], restart: 'gateOn' })),
			['voices[0].tables.gate.restart: must be one of never']);
	});

	test('restart the phase of a voice on gate on', () => {
		assert.deepEqual(checkProgram(withVoice({ restartPhaseOnGate: true })).voices[0]?.restartPhaseOnGate, true);
		assert.deepEqual(errorsOf(withVoice({ restartPhaseOnGate: 1 })),
			['voices[0].restartPhaseOnGate: must be true or false']);
	});

	test('cannot both set and accumulate the pulse width', () => {
		const tables = { pulseWidth: { values: [0.5] }, pulseWidthDelta: { values: [0.1] } };
		assert.deepEqual(errorsOf(withVoice({ tables })),
			['voices[0].tables: must not have both pulseWidth and pulseWidthDelta']);
	});

	test('take bounds for what accumulates', () => {
		const bounded = (name: string, bounds: unknown) =>
			errorsOf(withVoice({ tables: { [name]: { values: [0.1] }, [`${name}Bounds`]: bounds } }));
		for (const bounds of [{}, { min: -1e30 }, { max: 1e30 }, { min: 5, max: 5 }]) {
			assert.deepEqual(bounded('pitchSlide', bounds), []);
		}
		// The engine holds bounds in single precision.
		for (const bad of [Infinity, NaN, 1e39, '0', null]) {
			assert.deepEqual(bounded('pitchSlide', { max: bad }),
				['voices[0].tables.pitchSlideBounds.max: must be a finite number']);
		}
		assert.deepEqual(bounded('pulseWidthDelta', { min: 0, max: 1 }), []);
		assert.deepEqual(bounded('pulseWidthDelta', { min: -0.1 }),
			['voices[0].tables.pulseWidthDeltaBounds.min: must be from 0 to 1']);
		assert.deepEqual(bounded('pulseWidthDelta', { min: 0.6, max: 0.4 }),
			['voices[0].tables.pulseWidthDeltaBounds: must not have min above max']);
		assert.deepEqual(errorsOf(withVoice({ tables: { pitchSlideBounds: { max: 1 } } })),
			['voices[0].tables.pitchSlideBounds: needs a pitchSlide table']);
		assert.deepEqual(errorsOf(withVoice({ tables: { pulseWidthDeltaBounds: {} } })),
			['voices[0].tables.pulseWidthDeltaBounds: needs a pulseWidthDelta table']);
	});
});

describe('LFOs', () => {
	test('are encoded with every field, and with indices for shapes', () => {
		const lfo = {
			shape: 'saw', hz: 6.8, depth: -0.5, phase: 0.25, delaySubticks: 112, fadeInSubticks: 96, restart: 'gateOn',
		};
		const checked = checkProgram({ ...withLfo('pitchOffset', lfo), filter: { lfos: { cutoff: { hz: 2, depth: 3 } } } });
		assert.deepEqual(checked.voices[0]?.pitchOffsetLfo, {
			enabled: true, shape: 3, hz: 6.8, depth: -0.5, phase: 0.25, delaySubticks: 112, fadeInSubticks: 96, restart: 1,
		});
		assert.deepEqual(checked.voices[0]?.pulseWidthLfo, noLfo);
		assert.deepEqual(checked.filter.cutoffLfo,
			{ enabled: true, shape: 0, hz: 2, depth: 3, phase: 0, delaySubticks: 0, fadeInSubticks: 0, restart: 0 });
	});

	test('restart on the gates of their parameter\'s tables', () => {
		const voiceRestart = (restart: unknown) => withLfo('gain', { hz: 1, depth: 1, restart });
		const cutoffRestart = (restart: unknown) => ({ ...held, filter: { lfos: { cutoff: { hz: 1, depth: 1, restart } } } });
		assert.equal(checkProgram(voiceRestart('never')).voices[0]?.gainLfo.restart, 0);
		assert.equal(checkProgram(voiceRestart('gateOn')).voices[0]?.gainLfo.restart, 1);
		assert.equal(checkProgram(cutoffRestart('instanceGateOn')).filter.cutoffLfo.restart, 2);
		assert.equal(checkProgram(cutoffRestart('anyVoiceGateOn')).filter.cutoffLfo.restart, 3);
		for (const bad of ['instanceGateOn', 'anyVoiceGateOn', 'always', true, null]) {
			assert.deepEqual(errorsOf(voiceRestart(bad)),
				['voices[0].lfos.gain.restart: must be one of never, gateOn'], String(bad));
		}
		assert.deepEqual(errorsOf(cutoffRestart('gateOn')),
			['filter.lfos.cutoff.restart: must be one of never, instanceGateOn, anyVoiceGateOn']);
	});

	test('take each shape', () => {
		['sine', 'triangle', 'square', 'saw', 'random'].forEach((shape, i) => {
			assert.equal(checkProgram(withLfo('gain', { shape, hz: 1, depth: 1 })).voices[0]?.gainLfo.shape, i);
		});
		assert.deepEqual(errorsOf(withLfo('gain', { shape: 'ramp', hz: 1, depth: 1 })),
			['voices[0].lfos.gain.shape: must be one of sine, triangle, square, saw, random']);
	});

	test('need a rate and a depth', () => {
		assert.deepEqual(errorsOf(withLfo('gain', {})),
			['voices[0].lfos.gain.hz: is required', 'voices[0].lfos.gain.depth: is required']);
		assert.deepEqual(errorsOf(withLfo('gain', null)), ['voices[0].lfos.gain: must be an object']);
	});

	test('check the rate, the phase, and the times', () => {
		const at = (field: object) => errorsOf(withLfo('pitchOffset', { hz: 1, depth: 1, ...field }));
		assert.deepEqual(at({ hz: 0.05 }), []);
		assert.deepEqual(at({ hz: 20 }), []);
		for (const hz of [0.04, 21, 0, NaN, '1']) {
			assert.deepEqual(at({ hz }), ['voices[0].lfos.pitchOffset.hz: must be from 0.05 to 20'], String(hz));
		}
		assert.deepEqual(at({ phase: 0 }), []);
		assert.deepEqual(at({ phase: 0.999 }), []);
		// 0.99999999 is 1 in single precision, which the engine uses.
		for (const phase of [1, 0.99999999, -0.1, NaN, '0']) {
			assert.deepEqual(at({ phase }),
				['voices[0].lfos.pitchOffset.phase: must be from 0 up to but not including 1'], String(phase));
		}
		assert.deepEqual(at({ delaySubticks: 480000, fadeInSubticks: 480000 }), []);
		assert.deepEqual(at({ delaySubticks: 1.5 }),
			['voices[0].lfos.pitchOffset.delaySubticks: must be an integer from 0 to 480000']);
		assert.deepEqual(at({ fadeInSubticks: -1 }),
			['voices[0].lfos.pitchOffset.fadeInSubticks: must be an integer from 0 to 480000']);
	});

	test('check the depth in the range of their parameter', () => {
		const depths: [name: string, min: number, max: number][] = [
			['pitchOffset', -120, 120], ['pulseWidth', -1, 1], ['gain', 0, 1],
		];
		for (const [name, min, max] of depths) {
			assert.deepEqual(errorsOf(withLfo(name, { hz: 1, depth: min })), []);
			assert.deepEqual(errorsOf(withLfo(name, { hz: 1, depth: max })), []);
			for (const depth of [min - 0.01, max + 0.01, NaN]) {
				assert.deepEqual(errorsOf(withLfo(name, { hz: 1, depth })),
					[`voices[0].lfos.${name}.depth: must be from ${min} to ${max}`], `${name} ${depth}`);
			}
		}
		const cutoff = (depth: number) => errorsOf({ ...held, filter: { lfos: { cutoff: { hz: 1, depth } } } });
		assert.deepEqual(cutoff(-10), []);
		assert.deepEqual(cutoff(10), []);
		assert.deepEqual(cutoff(10.5), ['filter.lfos.cutoff.depth: must be from -10 to 10']);
	});
});

describe('validateProgram', () => {
	const program = {
		gate: { releaseSubtick: 128 },
		scale: [0, 7],
		filter: { modes: ['bandpass'], tables: { cutoff: { values: [[100, 200]], loop: true } } },
		voices: [{ tables: { arpeggio: { values: [0, [1, 2]] } } }],
	};

	test('returns a copy of a valid program, without defaults', () => {
		const result = validateProgram(program);
		assert.ok(result.ok);
		assert.deepEqual(result.program, program);
		assert.notEqual(result.program, program);
		assert.notEqual(result.program.voices[0]?.tables?.arpeggio?.values,
			program.voices[0]?.tables.arpeggio.values);
		assert.notEqual(result.program.scale, program.scale);
	});

	test('returns the errors of an invalid one', () => {
		const result = validateProgram({ ...program, outputGain: 2 });
		assert.deepEqual(result, { ok: false, errors: [{ path: 'outputGain', message: 'must be from 0 to 1' }] });
	});

	test('does not throw for input that is far from a program', () => {
		const cycle: Record<string, unknown> = { gate: 'held' };
		cycle['voices'] = [cycle];
		for (const input of [cycle, () => {}, 1n, Symbol('program'), new Map()]) {
			assert.equal(validateProgram(input).ok, false);
		}
	});
});

describe('limits and defaults', () => {
	test('cannot be changed', () => {
		assert.throws(() => { (limits.voices as { max: number }).max = 8; }, TypeError);
		assert.throws(() => { (limits as Record<string, unknown>)['voices'] = undefined; }, TypeError);
		assert.throws(() => { (defaults.grit.bitDepths as { gain: number }).gain = 8; }, TypeError);
		assert.throws(() => { (defaults.filter.modes as string[]).push('notch'); }, TypeError);
	});

	test('have no empty range', () => {
		for (const [name, { min, max }] of Object.entries(limits)) assert.ok(min < max, name);
	});

	test('give the ranges of times in subticks, and in ticks for the deprecated names', () => {
		const pairs = [
			['subtick', 'tick'], ['releaseSubtick', 'releaseTick'], ['intervalSubticks', 'intervalTicks'],
		] as const;
		for (const [name, tickName] of pairs) {
			assert.equal(limits[name].min, limits[tickName].min * subticksPerBaseTick, name);
			assert.equal(limits[name].max, limits[tickName].max * subticksPerBaseTick, name);
		}
	});

	test('give the default start of a voice under both names, but spread only one', () => {
		assert.equal(defaults.voice.startSubtick, 0);
		assert.equal(defaults.voice.startTick, 0);
		assert.deepEqual(errorsOf(withVoice({ ...defaults.voice })), []);
		assert.deepEqual(errorsOf(withVoice({ ...defaults.voice, startTick: 1 })), []);
	});
});

/** Each time under its deprecated name in ticks, and under its name in subticks. */
describe('deprecated times in ticks', () => {
	type Times = Record<string, number>;
	/** What a time is part of, its two names, and the path of the object that holds it. */
	const cases: [what: string, make: (times: Times) => unknown, name: string, tickName: string, path: string][] = [
		['the release', (times) => ({ ...held, gate: times }), 'releaseSubtick', 'releaseTick', 'gate'],
		['a voice start', (times) => withVoice(times), 'startSubtick', 'startTick', 'voices[0]'],
		['a segment start', (times) => withTable('gain', { values: [1], ...times }), 'startSubtick', 'startTick',
			'voices[0].tables.gain'],
		['an interval', (times) => withTable('gain', { values: [0, 1], ...times }), 'intervalSubticks',
			'intervalTicks', 'voices[0].tables.gain'],
		['a loop start', (times) => withTable('gain', { values: [0, 1, 0], intervalSubticks: 32, loop: times }),
			'fromSubtick', 'fromTick', 'voices[0].tables.gain.loop'],
	];

	for (const [what, make, name, tickName, path] of cases) {
		test(`give the same program as the new names: ${what}`, () => {
			for (const subticks of [24, 40, 80]) {
				assert.deepEqual(checkProgram(make({ [tickName]: subticks / subticksPerBaseTick })),
					checkProgram(make({ [name]: subticks })), String(subticks));
			}
		});

		test(`are rejected together with the new names: ${what}`, () => {
			// Even when both give the same time.
			for (const [subticks, ticks] of [[16, 1], [16, 2]] as const) {
				assert.deepEqual(errorsOf(make({ [name]: subticks, [tickName]: ticks })),
					[`${path}: must not have both ${name} and ${tickName}`]);
			}
		});
	}

	test('take a release time in steps of a sixteenth of a tick', () => {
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

	test('take a voice start in steps of a sixteenth of a tick', () => {
		assert.equal(checkProgram(withVoice({ startTick: 2.5 })).voices[0]?.startSubtick, 40);
		assert.deepEqual(errorsOf(withVoice({ startTick: 30000 })), []);
		assert.deepEqual(errorsOf(withVoice({ startTick: 30001 })),
			['voices[0].startTick: must be from 0 to 30000']);
		assert.deepEqual(errorsOf(withVoice({ startTick: 0.01 })), ['voices[0].startTick: must be a multiple of 1/16']);
	});

	test('take table times in steps of a sixteenth of a tick', () => {
		for (const [field, low, high] of [['startTick', 0, 30000], ['intervalTicks', 0.0625, 4095.9375]] as const) {
			const one = (value: number) => withTable('gain', { values: [1], [field]: value });
			assert.deepEqual(errorsOf(one(low)), []);
			assert.deepEqual(errorsOf(one(high)), []);
			assert.notDeepEqual(errorsOf(one(low - 0.0625)), []);
			assert.notDeepEqual(errorsOf(one(high + 0.0625)), []);
			assert.deepEqual(errorsOf(one(1.01)), [`voices[0].tables.gain.${field}: must be a multiple of 1/16`]);
		}
	});

	test('name the overlapping segment start as it was given', () => {
		const table = { segments: [{ values: [0, 1, 0], intervalTicks: 2 }, { startTick: 5.9375, values: [1] }] };
		assert.deepEqual(errorsOf(withTable('gain', table)),
			['voices[0].tables.gain.segments[1].startTick: must not overlap the segment before it']);
	});

	test('give the shortest step interval in ticks', () => {
		const stepped = (intervalTicks: number, tickMultiplier: number) =>
			errorsOf(withTable('gain', { values: [0, 1], intervalTicks }, { tickMultiplier }));
		const message = (least: number) =>
			[`voices[0].tables.gain.intervalTicks: must be at least ${least}, `
				+ 'so that each step lasts an effective tick'];
		assert.deepEqual(stepped(1, 1), []);
		assert.deepEqual(stepped(0.9375, 1), message(1));
		assert.deepEqual(stepped(0.25, 4), []);
		assert.deepEqual(stepped(0.1875, 4), message(0.25));
		assert.deepEqual(stepped(0.375, 3), []);
		assert.deepEqual(stepped(0.3125, 3), message(0.375));
		assert.deepEqual(stepped(0.0625, 16), []);
	});

	test('give the end of a table in ticks for a loop start in ticks', () => {
		const looped = (loop: unknown) => errorsOf(withTable('gain', { values: [0, 1, 0], loop }));
		for (const loop of [{ fromTick: 0 }, { fromTick: 2.9375 }]) assert.deepEqual(looped(loop), []);
		assert.deepEqual(looped({ fromTick: 3 }),
			['voices[0].tables.gain.loop: must start before the table ends, at tick 3']);
		for (const bad of [{ fromTick: -1 }, { fromTick: 0.01 }]) {
			assert.notDeepEqual(looped(bad), [], JSON.stringify(bad));
		}
	});
});
