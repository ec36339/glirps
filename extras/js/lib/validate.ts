// Checking sound programs. A program that passes is one the library accepts.

import { defaults, limits, subticksPerBaseTick, type ValueRange } from './limits.js';
import {
	filterModes,
	interpolationModes,
	lfoShapes,
	ProgramError,
	raisedSustainModes,
	steppingModes,
	tableRestarts,
	type TableRestart,
	waveforms,
	type SoundProgram,
	type ValidationError,
} from './program.js';

/**
 * What `validateProgram` returns. If `ok` is true, `program` is a copy of the
 * checked program, without defaults filled in. Otherwise, `errors` says what
 * is wrong. Some errors can hide others.
 */
export type ValidationResult =
	| { readonly ok: true; readonly program: SoundProgram }
	| { readonly ok: false; readonly errors: readonly ValidationError[] };

/**
 * A checked program with every default filled in. Times are in subticks of
 * 1/16 tick, and names are indices into their lists.
 * @internal
 */
export interface CheckedProgram {
	readonly semitone: number;
	readonly cents: number;
	/** 0 for a held sound. */
	readonly releaseSubtick: number;
	readonly outputGain: number;
	readonly pitchGlideSeconds: number;
	readonly grit: CheckedGrit;
	readonly filter: CheckedFilter;
	readonly scale: readonly number[];
	readonly voices: readonly CheckedVoice[];
	readonly tables: readonly CheckedTable[];
}

/** @internal */
export interface CheckedGrit {
	readonly tickMultiplier: number;
	readonly steppingMode: number;
	readonly pitchBits: number;
	readonly pulseWidthBits: number;
	readonly cutoffBits: number;
	readonly resonanceBits: number;
	readonly gainBits: number;
	readonly enableSidAdsrDelayBug: boolean;
	readonly enableSidDecayRate: boolean;
	readonly raisedSustain: number;
	readonly snapSustainChanges: boolean;
	readonly releaseFromSustainLevel: boolean;
	readonly enableSidRingMod: boolean;
}

/** @internal */
export interface CheckedFilter {
	/** One bit for each of `filterModes`. */
	readonly modes: number;
	readonly cutoffHz: number;
	readonly resonanceQ: number;
	readonly saturation: number;
	readonly keyTracking: CheckedKeyTracking;
	readonly cutoffLfo: CheckedLfo;
}

/** @internal */
export interface CheckedKeyTracking {
	readonly amount: number;
	readonly referenceSemitone: number;
	readonly referenceCents: number;
	/** -1 for the base pitch, otherwise the index of the voice. */
	readonly voice: number;
}

/** An LFO; `enabled` false for none. @internal */
export interface CheckedLfo {
	readonly enabled: boolean;
	/** Index into `lfoShapes`. */
	readonly shape: number;
	readonly hz: number;
	readonly depth: number;
	readonly phase: number;
	readonly delaySubticks: number;
	readonly fadeInSubticks: number;
	/** Index into `tableRestarts`. */
	readonly restart: number;
}

/** The engine's LFO when there is none. */
const noLfo: CheckedLfo = Object.freeze(
	{ enabled: false, shape: 0, hz: 1, depth: 0, phase: 0, delaySubticks: 0, fadeInSubticks: 0, restart: 0 });

/** The restarts a voice's LFO allows: on its voice's gate, as its tables. */
const voiceLfoRestarts: readonly TableRestart[] = ['never', 'gateOn'];

/** @internal */
export interface CheckedVoice {
	readonly waveform: number;
	readonly pulseWidth: number;
	readonly gain: number;
	readonly attackSeconds: number;
	readonly decaySeconds: number;
	readonly sustainLevel: number;
	readonly releaseSeconds: number;
	readonly startSubtick: number;
	/** -1 for none. */
	readonly ringModSource: number;
	readonly hardSyncSource: number;
	readonly bypassFilter: boolean;
	readonly restartPhaseOnGate: boolean;
	readonly pitchSlideBounds: CheckedBounds;
	readonly pulseWidthDeltaBounds: CheckedBounds;
	readonly pitchOffsetLfo: CheckedLfo;
	readonly pulseWidthLfo: CheckedLfo;
	readonly gainLfo: CheckedLfo;
	readonly pitchGlideSeconds: number;
}

/** @internal */
export interface CheckedBounds {
	readonly min: number | undefined;
	readonly max: number | undefined;
}

/**
 * The tables of a voice and then of the filter, in the order the engine numbers
 * them.
 * @internal
 */
export const tableTargets = [
	'waveform', 'arpeggio', 'pitchSlide', 'pitchOffset', 'pulseWidthDelta', 'pulseWidth', 'gain', 'gate',
	'cutoff', 'resonance',
] as const;

type TableName = (typeof tableTargets)[number];

/** @internal */
export interface CheckedSegment {
	readonly startSubtick: number;
	readonly valueCount: number;
	readonly intervalSubticks: number;
	readonly mode: number;
}

/** @internal */
export interface CheckedTable {
	/** Index into `tableTargets`. */
	readonly target: number;
	/** 0 for a table of the filter. */
	readonly voice: number;
	readonly loops: boolean;
	readonly loopStartSubtick: number;
	/** The C++ `TableRestart`. */
	readonly restart: number;
	readonly segments: readonly CheckedSegment[];
	/** Each value's minimum and maximum, which are equal unless it is random. */
	readonly values: readonly (readonly [number, number])[];
}

/** What the values of one table may be. */
interface TableRule {
	readonly interpolates: boolean;
	/** Whether the table also takes `'exponential'`, which `interpolates` requires. */
	readonly exponential: boolean;
	/** Reads one value as its minimum and maximum, or returns what is wrong. */
	readonly value: (value: unknown) => readonly [number, number] | string;
}

const isWithin = (value: unknown, { min, max }: ValueRange): value is number =>
	// The comparisons are false for NaN.
	typeof value === 'number' && value >= min && value <= max;

function numbers(bounds: ValueRange,
	{ integer = false, interpolates = true, exponential = interpolates }:
		{ integer?: boolean; interpolates?: boolean; exponential?: boolean } = {}): TableRule {
	const fits = (value: unknown): value is number => isWithin(value, bounds) && (!integer || Number.isInteger(value));
	const what = integer ? 'an integer' : 'a number';
	const message = `must be ${what} from ${bounds.min} to ${bounds.max}, or [min, max] of two`;
	return {
		interpolates,
		exponential,
		value: (value) => {
			if (fits(value)) return [value, value];
			if (!Array.isArray(value) || value.length !== 2) return message;
			const [min, max] = value as unknown[];
			return fits(min) && fits(max) && min <= max ? [min, max] : message;
		},
	};
}

const tableRules: Readonly<Record<TableName, TableRule>> = {
	waveform: {
		interpolates: false,
		exponential: false,
		value: (value) => {
			const index = (waveforms as readonly unknown[]).indexOf(value);
			return index < 0 ? `must be one of ${waveforms.join(', ')}` : [index, index];
		},
	},
	arpeggio: numbers(limits.arpeggio, { integer: true, interpolates: false }),
	// An accumulating table adds each value once per effective tick, so its
	// values are not interpolated.
	pitchSlide: numbers(limits.pitchSlide, { interpolates: false }),
	// Semitones are already a logarithmic unit, and an offset often crosses 0.
	pitchOffset: numbers(limits.pitchOffset, { exponential: false }),
	pulseWidthDelta: numbers(limits.pulseWidthDelta, { interpolates: false }),
	pulseWidth: numbers(limits.pulseWidth),
	gain: numbers(limits.voiceGain),
	gate: {
		interpolates: false,
		exponential: false,
		value: (value) => (typeof value === 'boolean' ? [Number(value), Number(value)] : 'must be true or false'),
	},
	cutoff: numbers(limits.cutoffHz),
	resonance: numbers(limits.resonanceQ),
};

const voiceTableNames = tableTargets.slice(0, tableTargets.indexOf('cutoff'));
const filterTableNames = tableTargets.slice(tableTargets.indexOf('cutoff'));

type Fields<Key extends string> = Partial<Record<Key, unknown>>;

/** The name of a time in subticks, and its deprecated name in ticks. */
type TimeNames<Key extends string> = readonly [subticks: Key, ticks: Key];

const releaseNames = ['releaseSubtick', 'releaseTick'] as const;
const startNames = ['startSubtick', 'startTick'] as const;
const intervalNames = ['intervalSubticks', 'intervalTicks'] as const;
const loopNames = ['fromSubtick', 'fromTick'] as const;

const isObject = (value: unknown): boolean => value !== null && typeof value === 'object' && !Array.isArray(value);

function join(path: string, key: string): string {
	return path ? `${path}.${key}` : key;
}

/** The name a time is given under: the deprecated one only if it is there. */
function usedName<Key extends string>(fields: Fields<Key>, [name, tickName]: TimeNames<Key>): Key {
	return fields[tickName] === undefined ? name : tickName;
}

/** Reads a program, collecting everything that is wrong with it. */
class Reader {
	readonly errors: ValidationError[] = [];
	readonly tables: CheckedTable[] = [];
	/** Table times depend on the multiplier, so it is read first. */
	tickMultiplier: number = defaults.grit.tickMultiplier;

	fail(path: string, message: string): void {
		this.errors.push({ path, message });
	}

	/** An object with no fields but `keys`; empty if it is missing or invalid. */
	object<Key extends string>(value: unknown, path: string, keys: readonly Key[]): Fields<Key> {
		if (value === undefined) return {};
		if (!isObject(value)) {
			this.fail(path, 'must be an object');
			return {};
		}
		for (const key of Object.keys(value as object)) {
			if (!(keys as readonly string[]).includes(key)) this.fail(join(path, key), 'is not a supported field');
		}
		return value as Fields<Key>;
	}

	/** An array of `min` to `max` entries; empty if it is invalid. */
	array(value: unknown, path: string, { min, max }: ValueRange, what: string): unknown[] {
		if (!Array.isArray(value) || value.length < min || value.length > max) {
			this.fail(path, `must be an array of ${min} to ${max} ${what}`);
			return [];
		}
		// `Array.from` visits the holes of a sparse array, which `map` skips.
		return Array.from(value as unknown[]);
	}

	number(value: unknown, path: string, fallback: number, bounds: ValueRange): number {
		if (value === undefined) return fallback;
		if (isWithin(value, bounds)) return value;
		this.fail(path, `must be from ${bounds.min} to ${bounds.max}`);
		return fallback;
	}

	integer(value: unknown, path: string, fallback: number, bounds: ValueRange): number {
		if (value === undefined) return fallback;
		if (isWithin(value, bounds) && Number.isInteger(value)) return value;
		this.fail(path, `must be an integer from ${bounds.min} to ${bounds.max}`);
		return fallback;
	}

	boolean(value: unknown, path: string, fallback: boolean): boolean {
		if (value === undefined) return fallback;
		if (typeof value === 'boolean') return value;
		this.fail(path, 'must be true or false');
		return fallback;
	}

	/**
	 * A time in the object at `path`: in subticks under its name, or in ticks
	 * under its deprecated name, but not under both. Returned in subticks, like
	 * `fallback`. `bounds` are in subticks and `tickBounds` in ticks.
	 */
	time<Key extends string>(fields: Fields<Key>, path: string, [name, tickName]: TimeNames<Key>, fallback: number,
		bounds: ValueRange, tickBounds: ValueRange): number {
		const subticks = fields[name];
		const ticks = fields[tickName];
		if (ticks === undefined) return this.integer(subticks, join(path, name), fallback, bounds);
		if (subticks !== undefined) {
			this.fail(path, `must not have both ${name} and ${tickName}`);
			return fallback;
		}
		const tickPath = join(path, tickName);
		const checked = this.number(ticks, tickPath, fallback / subticksPerBaseTick, tickBounds) * subticksPerBaseTick;
		if (Number.isInteger(checked)) return checked;
		this.fail(tickPath, 'must be a multiple of 1/16');
		return fallback;
	}

	/** One of `list`, returned as its index. */
	choice(value: unknown, path: string, fallback: string, list: readonly string[]): number {
		const index = (list as readonly unknown[]).indexOf(value === undefined ? fallback : value);
		if (index >= 0) return index;
		this.fail(path, `must be one of ${list.join(', ')}`);
		return 0;
	}

	/** Returns the release time in subticks, or 0 for a held sound. */
	gate(value: unknown): number {
		if (value === 'held') return 0;
		if (value === undefined) {
			this.fail('gate', 'is required');
			return 0;
		}
		if (!isObject(value)) {
			this.fail('gate', "must be 'held', { releaseSubtick }, or { releaseTick }");
			return 0;
		}
		const gate = this.object(value, 'gate', releaseNames);
		if (gate.releaseSubtick === undefined && gate.releaseTick === undefined) {
			this.fail('gate.releaseSubtick', 'is required');
			return 0;
		}
		return this.time(gate, 'gate', releaseNames, subticksPerBaseTick, limits.releaseSubtick, limits.releaseTick);
	}

	grit(value: unknown): CheckedGrit {
		const grit = this.object(value, 'grit',
			['tickMultiplier', 'steppingMode', 'bitDepths', 'enableSidAdsrDelayBug', 'enableSidDecayRate',
				'raisedSustain', 'snapSustainChanges', 'releaseFromSustainLevel', 'enableSidSustainNoRise',
				'enableSidRingMod']);
		const names = ['pitch', 'pulseWidth', 'cutoff', 'resonance', 'gain'] as const;
		const depths = this.object(grit.bitDepths, 'grit.bitDepths', names);
		const bits = (name: (typeof names)[number]) =>
			this.integer(depths[name], `grit.bitDepths.${name}`, defaults.grit.bitDepths[name], limits.bitDepth);
		this.tickMultiplier = this.integer(grit.tickMultiplier, 'grit.tickMultiplier',
			defaults.grit.tickMultiplier, limits.tickMultiplier);
		return {
			tickMultiplier: this.tickMultiplier,
			steppingMode: this.choice(grit.steppingMode, 'grit.steppingMode', defaults.grit.steppingMode,
				steppingModes),
			pitchBits: bits('pitch'),
			pulseWidthBits: bits('pulseWidth'),
			cutoffBits: bits('cutoff'),
			resonanceBits: bits('resonance'),
			gainBits: bits('gain'),
			enableSidAdsrDelayBug: this.boolean(grit.enableSidAdsrDelayBug, 'grit.enableSidAdsrDelayBug',
				defaults.grit.enableSidAdsrDelayBug),
			enableSidDecayRate: this.boolean(grit.enableSidDecayRate, 'grit.enableSidDecayRate',
				defaults.grit.enableSidDecayRate),
			raisedSustain: this.raisedSustain(grit.raisedSustain, grit.enableSidSustainNoRise),
			snapSustainChanges: this.boolean(grit.snapSustainChanges, 'grit.snapSustainChanges',
				defaults.grit.snapSustainChanges),
			releaseFromSustainLevel: this.boolean(grit.releaseFromSustainLevel, 'grit.releaseFromSustainLevel',
				defaults.grit.releaseFromSustainLevel),
			enableSidRingMod: this.boolean(grit.enableSidRingMod, 'grit.enableSidRingMod',
				defaults.grit.enableSidRingMod),
		};
	}

	/**
	 * `grit.raisedSustain`, or its deprecated form `grit.enableSidSustainNoRise`,
	 * but not both. Returned as an index into `raisedSustainModes`.
	 */
	raisedSustain(value: unknown, noRise: unknown): number {
		if (noRise === undefined)
			return this.choice(value, 'grit.raisedSustain', defaults.grit.raisedSustain, raisedSustainModes);
		if (value !== undefined) {
			this.fail('grit', 'must not have both raisedSustain and enableSidSustainNoRise');
			return 0;
		}
		const sidFall = this.boolean(noRise, 'grit.enableSidSustainNoRise', false);
		return raisedSustainModes.indexOf(sidFall ? 'sidFall' : 'rise');
	}

	scale(value: unknown): number[] {
		if (value === undefined) return [];
		let previous = -1;
		return this.array(value, 'scale', limits.scaleLength, 'degrees').map((degree, i) => {
			const path = `scale[${i}]`;
			if (degree === undefined) this.fail(path, 'must be a number');
			const checked = this.integer(degree, path, previous + 1, limits.scaleDegree);
			if (checked <= previous) this.fail(path, 'must be greater than the degree before it');
			previous = checked;
			return checked;
		});
	}

	filter(value: unknown, voiceCount: number): CheckedFilter {
		const filter = this.object(value, 'filter',
			['modes', 'cutoffHz', 'resonanceQ', 'saturation', 'tables', 'keyTracking', 'lfos']);
		const lfos = this.object(filter.lfos, 'filter.lfos', ['cutoff']);
		const tables = this.object(filter.tables, 'filter.tables', filterTableNames);
		for (const name of filterTableNames) this.table(tables[name], `filter.tables.${name}`, name, 0);
		return {
			modes: this.modes(filter.modes),
			cutoffHz: this.number(filter.cutoffHz, 'filter.cutoffHz', defaults.filter.cutoffHz, limits.cutoffHz),
			resonanceQ: this.number(filter.resonanceQ, 'filter.resonanceQ', defaults.filter.resonanceQ,
				limits.resonanceQ),
			saturation: this.number(filter.saturation, 'filter.saturation', defaults.filter.saturation,
				limits.saturation),
			keyTracking: this.keyTracking(filter.keyTracking, voiceCount),
			cutoffLfo: this.lfo(lfos.cutoff, 'filter.lfos.cutoff', limits.lfoCutoffOctaves,
				['never', 'instanceGateOn', 'anyVoiceGateOn']),
		};
	}

	/**
	 * An LFO, if there is one, with `depth` within `depthRange` and a `restart`
	 * of `restarts`, those of the tables of its target.
	 */
	lfo(value: unknown, path: string, depthRange: ValueRange, restarts: readonly TableRestart[]): CheckedLfo {
		if (value === undefined) return noLfo;
		if (!isObject(value)) {
			this.fail(path, 'must be an object');
			return noLfo;
		}
		const lfo = this.object(value, path,
			['shape', 'hz', 'depth', 'phase', 'delaySubticks', 'fadeInSubticks', 'restart']);
		const required = (name: 'hz' | 'depth', range: ValueRange) => {
			if (lfo[name] !== undefined) return this.number(lfo[name], `${path}.${name}`, 0, range);
			this.fail(`${path}.${name}`, 'is required');
			return 0;
		};
		const hz = required('hz', limits.lfoHz);
		const depth = required('depth', depthRange);
		let phase = 0;
		if (lfo.phase !== undefined) {
			// The end is excluded: a phase of 1 is the next cycle's 0. The engine
			// holds it in single precision, where a phase just below 1 is 1.
			if (typeof lfo.phase === 'number' && lfo.phase >= 0 && Math.fround(lfo.phase) < 1) phase = lfo.phase;
			else this.fail(`${path}.phase`, 'must be from 0 up to but not including 1');
		}
		return {
			enabled: true,
			shape: this.choice(lfo.shape, `${path}.shape`, 'sine', lfoShapes),
			hz,
			depth,
			phase,
			delaySubticks: this.integer(lfo.delaySubticks, `${path}.delaySubticks`, 0, limits.subtick),
			fadeInSubticks: this.integer(lfo.fadeInSubticks, `${path}.fadeInSubticks`, 0, limits.subtick),
			restart: this.restartOf(lfo.restart, `${path}.restart`, restarts),
		};
	}

	keyTracking(value: unknown, voiceCount: number): CheckedKeyTracking {
		const path = 'filter.keyTracking';
		const tracking = this.object(value, path, ['amount', 'referencePitch', 'source']);
		const pitch = this.object(tracking.referencePitch, `${path}.referencePitch`, ['semitone', 'cents']);
		const { referencePitch } = defaults.keyTracking;
		return {
			amount: this.number(tracking.amount, `${path}.amount`, defaults.keyTracking.amount,
				limits.keyTrackingAmount),
			referenceSemitone: this.integer(pitch.semitone, `${path}.referencePitch.semitone`,
				referencePitch.semitone, limits.semitone),
			referenceCents: this.integer(pitch.cents, `${path}.referencePitch.cents`, referencePitch.cents,
				limits.cents),
			voice: this.keyTrackingSource(tracking.source, `${path}.source`, voiceCount),
		};
	}

	/** Returns -1 for the base pitch, otherwise the index of the voice. */
	keyTrackingSource(value: unknown, path: string, voiceCount: number): number {
		if (value === undefined || value === 'basePitch') return -1;
		const message = `must be 'basePitch' or { voice } with the index of a voice`;
		if (!isObject(value)) {
			this.fail(path, message);
			return -1;
		}
		const source = this.object(value, path, ['voice']);
		const { voice } = source;
		if (typeof voice === 'number' && Number.isInteger(voice) && voice >= 0 && voice < voiceCount) return voice;
		this.fail(`${path}.voice`, 'must be the index of a voice');
		return -1;
	}

	modes(value: unknown): number {
		const modes = value === undefined
			? defaults.filter.modes
			: this.array(value, 'filter.modes', { min: 0, max: filterModes.length }, 'filter modes');
		let bits = 0;
		modes.forEach((mode, i) => {
			const path = `filter.modes[${i}]`;
			if (mode === undefined) this.fail(path, `must be one of ${filterModes.join(', ')}`);
			const bit = 1 << this.choice(mode, path, 'lowpass', filterModes);
			if ((bits & bit) !== 0) this.fail(path, 'must not repeat a mode');
			bits |= bit;
		});
		return bits;
	}

	/** Reads a table, if there is one, into `tables`. */
	table(value: unknown, path: string, name: TableName, voice: number): void {
		if (value === undefined) return;
		const segmentKeys = [...startNames, 'values', ...intervalNames, 'durationsSubticks', 'mode'] as const;
		const table = this.object(value, path, [...segmentKeys, 'segments', 'loop', 'restart']);
		if (!isObject(value)) return;
		const errorsBefore = this.errors.length;
		const segments: CheckedSegment[] = [];
		const values: (readonly [number, number])[] = [];
		// The end of the segment before, and its start.
		let end = 0;
		let previousStart = -1;
		const read = (fields: Fields<(typeof segmentKeys)[number]>, at: string) => {
			const segment = this.segment(fields, at, tableRules[name], values);
			if (!segment) return;
			if (segment.startSubtick <= previousStart || segment.startSubtick < end) {
				this.fail(join(at, usedName(fields, startNames)), 'must not overlap the segment before it');
			}
			previousStart = segment.startSubtick;
			end = segment.end;
			segments.push(...segment.segments);
		};

		if (table.segments === undefined) {
			read(table, path);
		} else {
			if (segmentKeys.some((key) => table[key] !== undefined)) {
				this.fail(path, 'takes either segments or values, not both');
			}
			const list = this.array(table.segments, `${path}.segments`, limits.segmentsPerTable, 'segments');
			list.forEach((segment, i) => {
				const at = `${path}.segments[${i}]`;
				if (segment === undefined) this.fail(at, 'must be an object');
				const fields = this.object(segment, at, segmentKeys);
				if (isObject(segment)) read(fields, at);
			});
		}
		if (values.length > limits.valuesPerTable.max) {
			this.fail(path, `must not have more than ${limits.valuesPerTable.max} values`);
		}

		const loop = this.loop(table.loop, `${path}.loop`);
		const restart = this.restart(table.restart, `${path}.restart`, name);
		// The end is only known if the segments are right.
		if (this.errors.length > errorsBefore) return;
		if (loop.loops && loop.startSubtick >= end) {
			const at = loop.inTicks ? `tick ${end / subticksPerBaseTick}` : `subtick ${end}`;
			this.fail(`${path}.loop`, `must start before the table ends, at ${at}`);
			return;
		}
		this.tables.push({
			target: tableTargets.indexOf(name),
			voice,
			loops: loop.loops,
			loopStartSubtick: loop.startSubtick,
			restart,
			segments,
			values,
		});
	}

	/**
	 * Reads one segment, adding its values to `values`. A segment with
	 * `durationsSubticks` becomes one step segment for each value, which the
	 * engine plays the same way, and the values keep their places in the pool,
	 * so random ones are drawn as before.
	 */
	segment(fields: Fields<(typeof startNames)[number] | 'values' | (typeof intervalNames)[number]
		| 'durationsSubticks' | 'mode'>, path: string, rule: TableRule, values: (readonly [number, number])[]):
		{ startSubtick: number; end: number; segments: CheckedSegment[] } | undefined {
		const errorsBefore = this.errors.length;
		const startSubtick = this.time(fields, path, startNames, 0, limits.subtick, limits.tick);
		const intervalSubticks = this.time(fields, path, intervalNames, subticksPerBaseTick, limits.intervalSubticks,
			limits.intervalTicks);
		const modes: readonly string[] = interpolationModes.filter((name) => name === 'step'
			|| (rule.interpolates && (name !== 'exponential' || rule.exponential)));
		// `modes` is a prefix of `interpolationModes`, so this is an index into it.
		const mode = this.choice(fields.mode, join(path, 'mode'), 'step', modes);
		const exponential = mode === interpolationModes.indexOf('exponential');
		const list = this.array(fields.values, join(path, 'values'), limits.valuesPerTable, 'values');
		list.forEach((value, i) => {
			const checked = rule.value(value);
			if (typeof checked === 'string') this.fail(`${join(path, 'values')}[${i}]`, checked);
			// A ratio through 0 is not defined.
			else if (exponential && !(checked[0] > 0)) {
				this.fail(`${join(path, 'values')}[${i}]`, 'must be above 0 in an exponential segment');
			} else values.push(checked);
		});
		// Counted against the values only once they are right.
		const durations = fields.durationsSubticks === undefined || this.errors.length > errorsBefore
			? undefined : this.durations(fields, path, mode, list.length);
		if (this.errors.length > errorsBefore) return undefined;
		const least = Math.ceil(subticksPerBaseTick / this.tickMultiplier);
		if (durations) {
			const segments: CheckedSegment[] = [];
			let start = startSubtick;
			durations.forEach((duration, i) => {
				// A shorter step value could never be heard.
				if (list.length > 1 && duration < least) {
					this.fail(`${join(path, 'durationsSubticks')}[${i}]`,
						`must be at least ${least}, so that each step lasts an effective tick`);
				}
				segments.push({ startSubtick: start, valueCount: 1, intervalSubticks: duration, mode: 0 });
				start += duration;
			});
			return { startSubtick, end: start, segments };
		}
		// A shorter step value could never be heard.
		if (mode === 0 && list.length > 1 && intervalSubticks * this.tickMultiplier < subticksPerBaseTick) {
			const name = usedName(fields, intervalNames);
			const shown = name === 'intervalTicks' ? least / subticksPerBaseTick : least;
			this.fail(join(path, name), `must be at least ${shown}, so that each step lasts an effective tick`);
		}
		// A step value lasts one interval; an interpolating segment ends on its
		// last value.
		const intervals = mode === 0 ? list.length : list.length - 1;
		return {
			startSubtick,
			end: startSubtick + intervals * intervalSubticks,
			segments: [{ startSubtick, valueCount: list.length, intervalSubticks, mode }],
		};
	}

	/** Reads `durationsSubticks`: one duration for each of `count` values, in a `'step'` segment without an interval. */
	durations(fields: Fields<'durationsSubticks' | 'mode' | (typeof intervalNames)[number]>, path: string, mode: number,
		count: number): number[] | undefined {
		const at = join(path, 'durationsSubticks');
		if (intervalNames.some((name) => fields[name] !== undefined)) {
			this.fail(at, 'takes the place of the interval, so the segment must not have both');
		}
		if (fields.mode !== undefined && mode !== 0) this.fail(at, `needs the mode 'step'`);
		const value = fields.durationsSubticks;
		if (!Array.isArray(value) || value.length !== count) {
			this.fail(at, 'must be an array with one duration for each value');
			return undefined;
		}
		const { min, max } = limits.intervalSubticks;
		return (value as unknown[]).map((duration, i) => {
			if (isWithin(duration, limits.intervalSubticks) && Number.isInteger(duration)) return duration;
			this.fail(`${at}[${i}]`, `must be an integer from ${min} to ${max}`);
			return min;
		});
	}

	/**
	 * Reads when a table restarts, as an index into `tableRestarts`, which
	 * follow the C++ `TableRestart`. A voice's `gate` table is part of the gate
	 * whose edge restarts the others, so it cannot restart itself.
	 */
	restart(value: unknown, path: string, name: TableName): number {
		return this.restartOf(value, path, (filterTableNames as readonly string[]).includes(name)
			? ['never', 'instanceGateOn', 'anyVoiceGateOn']
			: name === 'gate' ? ['never'] : voiceLfoRestarts);
	}

	/** Reads a restart of `allowed`, as an index into `tableRestarts`. */
	restartOf(value: unknown, path: string, allowed: readonly TableRestart[]): number {
		if (value === undefined) return 0;
		if (!(allowed as readonly unknown[]).includes(value)) {
			this.fail(path, `must be one of ${allowed.join(', ')}`);
			return 0;
		}
		return tableRestarts.indexOf(value as TableRestart);
	}

	/** `inTicks` is true if the loop's start is given in ticks. */
	loop(value: unknown, path: string): { loops: boolean; startSubtick: number; inTicks: boolean } {
		if (value === undefined || value === false) return { loops: false, startSubtick: 0, inTicks: false };
		if (value === true) return { loops: true, startSubtick: 0, inTicks: false };
		if (!isObject(value)) {
			this.fail(path, 'must be true, false, { fromSubtick }, or { fromTick }');
			return { loops: false, startSubtick: 0, inTicks: false };
		}
		const loop = this.object(value, path, loopNames);
		if (loop.fromSubtick === undefined && loop.fromTick === undefined) {
			this.fail(`${path}.fromSubtick`, 'is required');
		}
		return {
			loops: true,
			startSubtick: this.time(loop, path, loopNames, 0, limits.subtick, limits.tick),
			inTicks: usedName(loop, loopNames) === 'fromTick',
		};
	}

	/** The bounds of an accumulating table, which must be there. */
	bounds(value: unknown, path: string, hasTable: boolean, tableName: string, range: ValueRange): CheckedBounds {
		if (value === undefined) return { min: undefined, max: undefined };
		const bounds = this.object(value, path, ['min', 'max']);
		if (!hasTable) this.fail(path, `needs a ${tableName} table`);
		const bound = (name: 'min' | 'max') => {
			const given = bounds[name];
			if (given === undefined) return undefined;
			// The engine holds it in single precision.
			if (isWithin(given, range) && Number.isFinite(Math.fround(given))) return given;
			const finite = range.min === -Number.MAX_VALUE;
			const message = finite ? 'must be a finite number' : `must be from ${range.min} to ${range.max}`;
			this.fail(`${path}.${name}`, message);
			return undefined;
		};
		const min = bound('min');
		const max = bound('max');
		if (min !== undefined && max !== undefined && min > max) this.fail(path, 'must not have min above max');
		return { min, max };
	}

	voice(value: unknown, path: string, index: number, voiceCount: number): CheckedVoice {
		if (value === undefined) this.fail(path, 'must be an object');
		const voice = this.object(value, path,
			['waveform', 'pulseWidth', 'gain', 'envelope', 'tables', ...startNames, 'ringModSource', 'hardSyncSource',
				'bypassFilter', 'restartPhaseOnGate', 'lfos', 'pitchGlideSeconds']);
		const lfosPath = `${path}.lfos`;
		const lfos = this.object(voice.lfos, lfosPath, ['pitchOffset', 'pulseWidth', 'gain']);

		const at = `${path}.envelope`;
		const envelope = this.object(voice.envelope, at,
			['attackSeconds', 'decaySeconds', 'sustainLevel', 'releaseSeconds']);
		const stage = (name: keyof typeof defaults.envelope) =>
			this.number(envelope[name], `${at}.${name}`, defaults.envelope[name], limits[name]);

		const source = (name: 'ringModSource' | 'hardSyncSource') => {
			const given = voice[name];
			if (given === undefined) return -1;
			if (typeof given === 'number' && Number.isInteger(given) && given >= 0 && given < voiceCount
				&& given !== index) {
				return given;
			}
			this.fail(`${path}.${name}`, 'must be the index of another voice');
			return -1;
		};

		const tablesPath = `${path}.tables`;
		const tables = this.object(voice.tables, tablesPath,
			[...voiceTableNames, 'pitchSlideBounds', 'pulseWidthDeltaBounds']);
		for (const name of voiceTableNames) this.table(tables[name], `${tablesPath}.${name}`, name, index);
		if (tables['pulseWidth'] !== undefined && tables['pulseWidthDelta'] !== undefined) {
			this.fail(tablesPath, 'must not have both pulseWidth and pulseWidthDelta');
		}

		return {
			waveform: this.choice(voice.waveform, `${path}.waveform`, defaults.voice.waveform, waveforms),
			pulseWidth: this.number(voice.pulseWidth, `${path}.pulseWidth`, defaults.voice.pulseWidth,
				limits.pulseWidth),
			gain: this.number(voice.gain, `${path}.gain`, defaults.voice.gain, limits.voiceGain),
			attackSeconds: stage('attackSeconds'),
			decaySeconds: stage('decaySeconds'),
			sustainLevel: stage('sustainLevel'),
			releaseSeconds: stage('releaseSeconds'),
			startSubtick: this.time(voice, path, startNames, defaults.voice.startSubtick, limits.subtick, limits.tick),
			ringModSource: source('ringModSource'),
			hardSyncSource: source('hardSyncSource'),
			bypassFilter: this.boolean(voice.bypassFilter, `${path}.bypassFilter`, defaults.voice.bypassFilter),
			restartPhaseOnGate: this.boolean(voice.restartPhaseOnGate, `${path}.restartPhaseOnGate`,
				defaults.voice.restartPhaseOnGate),
			pitchSlideBounds: this.bounds(tables['pitchSlideBounds'], `${tablesPath}.pitchSlideBounds`,
				tables['pitchSlide'] !== undefined, 'pitchSlide', { min: -Number.MAX_VALUE, max: Number.MAX_VALUE }),
			pulseWidthDeltaBounds: this.bounds(tables['pulseWidthDeltaBounds'], `${tablesPath}.pulseWidthDeltaBounds`,
				tables['pulseWidthDelta'] !== undefined, 'pulseWidthDelta', limits.pulseWidth),
			pitchOffsetLfo: this.lfo(lfos.pitchOffset, `${lfosPath}.pitchOffset`, limits.pitchOffset,
				voiceLfoRestarts),
			pulseWidthLfo: this.lfo(lfos.pulseWidth, `${lfosPath}.pulseWidth`, limits.pulseWidthDelta,
				voiceLfoRestarts),
			gainLfo: this.lfo(lfos.gain, `${lfosPath}.gain`, limits.voiceGain, voiceLfoRestarts),
			pitchGlideSeconds: this.number(voice.pitchGlideSeconds, `${path}.pitchGlideSeconds`,
				defaults.voice.pitchGlideSeconds, limits.pitchGlideSeconds),
		};
	}

	voices(value: unknown): CheckedVoice[] {
		const voices = this.array(value, 'voices', limits.voices, 'voices');
		return voices.map((voice, i) => this.voice(voice, `voices[${i}]`, i, voices.length));
	}
}

/**
 * Checks a program and copies it. Throws a `ProgramError` naming everything
 * that is wrong, including fields it does not know.
 * @internal
 */
export function checkProgram(input: unknown): CheckedProgram {
	const reader = new Reader();
	if (input === undefined) reader.fail('', 'must be an object');
	const program = reader.object(input, '',
		['formatVersion', 'basePitch', 'scale', 'gate', 'grit', 'filter', 'outputGain', 'pitchGlideSeconds',
			'voices']);
	// Without an object, the missing fields would only repeat the one error.
	if (reader.errors.some(({ path }) => path === '')) throw new ProgramError(reader.errors);

	if (program.formatVersion !== undefined && ![1, 2, 3, 4].includes(program.formatVersion as number)) {
		reader.fail('formatVersion', 'must be 1, 2, 3, or 4');
	}
	const pitch = reader.object(program.basePitch, 'basePitch', ['semitone', 'cents']);
	const grit = reader.grit(program.grit);
	const checked: CheckedProgram = {
		semitone: reader.integer(pitch.semitone, 'basePitch.semitone', defaults.basePitch.semitone, limits.semitone),
		cents: reader.integer(pitch.cents, 'basePitch.cents', defaults.basePitch.cents, limits.cents),
		releaseSubtick: reader.gate(program.gate),
		outputGain: reader.number(program.outputGain, 'outputGain', defaults.outputGain, limits.outputGain),
		pitchGlideSeconds: reader.number(program.pitchGlideSeconds, 'pitchGlideSeconds', defaults.pitchGlideSeconds,
			limits.pitchGlideSeconds),
		grit,
		scale: reader.scale(program.scale),
		filter: reader.filter(program.filter, Array.isArray(program.voices) ? program.voices.length : 0),
		voices: reader.voices(program.voices),
		tables: reader.tables,
	};
	if (reader.errors.length > 0) throw new ProgramError(reader.errors);
	return checked;
}

/** Copies the plain data of a program that has passed the checks. */
function copyData(value: unknown): unknown {
	if (Array.isArray(value)) return value.map(copyData);
	if (value === null || typeof value !== 'object') return value;
	return Object.fromEntries(Object.entries(value).map(([key, entry]) => [key, copyData(entry)]));
}

/**
 * Checks a program without audio or an engine. A valid program is returned as a
 * copy, without defaults filled in.
 */
export function validateProgram(input: unknown): ValidationResult {
	try {
		checkProgram(input);
	} catch (error) {
		if (error instanceof ProgramError) return { ok: false, errors: error.errors };
		throw error;
	}
	return { ok: true, program: copyData(input) as SoundProgram };
}
