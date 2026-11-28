// Sound programs, as the JavaScript API takes them.

export const waveforms = ['triangle', 'sawtooth', 'pulse', 'noise'] as const;
/** Base waveform of one voice. */
export type Waveform = (typeof waveforms)[number];

/** A sound. Every numeric range includes both ends. */
export interface SoundProgram {
	/** The version of this format. Missing means 1. */
	readonly formatVersion?: 1;
	/** The pitch every voice starts from. */
	readonly basePitch?: Pitch;
	/** When the sound's gate closes. */
	readonly gate: Gate;
	/** The level of the whole sound, 0 to 1. Default 1. */
	readonly outputGain?: number;
	/** 1 to 4 voices. */
	readonly voices: readonly Voice[];
}

/** A note index plus cents. */
export interface Pitch {
	/** Semitones above C-0, an integer from 0 to 119. Default 36 (C-3). */
	readonly semitone?: number;
	/** An integer from -1200 to 1200. Default 0. */
	readonly cents?: number;
}

/**
 * `'held'`: the gate stays on until `setGate(false)`.
 *
 * `releaseTick`: the gate closes at this time. It is counted in base ticks of
 * 20 ms from the start of the sound, from 1/16 to 30000, in steps of 1/16.
 */
export type Gate = 'held' | { readonly releaseTick: number };

/** One oscillator with its own envelope and gain. */
export interface Voice {
	/** Default `'pulse'`. */
	readonly waveform?: Waveform;
	/** The duty cycle of the pulse waveform, 0 to 1. Default 0.5. */
	readonly pulseWidth?: number;
	/** 0 to 1. Default 1. */
	readonly gain?: number;
	/** The voice's amplitude envelope. */
	readonly envelope?: Envelope;
}

/** An amplitude envelope. */
export interface Envelope {
	/** The time to rise to 99% of full level, 0.002 to 8. Default 0.002. */
	readonly attackSeconds?: number;
	/** The time to fall to within 1% of the sustain level, 0.006 to 24. Default 0.006. */
	readonly decaySeconds?: number;
	/**
	 * The level held while the gate stays on, 0 to 1. A level of 0.001 (-60 dB)
	 * or less is silent and counts as 0. Default 1.
	 */
	readonly sustainLevel?: number;
	/** The time to fall from the sustain level to silence, 0.006 to 24. Default 0.006. */
	readonly releaseSeconds?: number;
}

/** One thing that is wrong with a sound program. */
export interface ValidationError {
	/** For example `voices[0].envelope.attackSeconds`. Empty for the program itself. */
	readonly path: string;
	/** For example `must be from 0.002 to 8`. */
	readonly message: string;
}

/** A sound program was rejected. */
export class ProgramError extends Error {
	/** Everything that is wrong with the program. */
	readonly errors: readonly ValidationError[];

	constructor(errors: readonly ValidationError[]) {
		super(`invalid sound program: ${errors.map(({ path, message }) => `${path || 'program'} ${message}`).join('; ')}`);
		this.name = 'ProgramError';
		this.errors = errors;
	}
}

/**
 * A checked program with every default filled in.
 * @internal
 */
export interface CheckedProgram {
	readonly semitone: number;
	readonly cents: number;
	/** In subticks of 1/16 tick; 0 for a held sound. */
	readonly releaseSubtick: number;
	readonly outputGain: number;
	readonly voices: readonly CheckedVoice[];
}

/** @internal */
export interface CheckedVoice {
	/** Index into `waveforms`. */
	readonly waveform: number;
	readonly pulseWidth: number;
	readonly gain: number;
	readonly attackSeconds: number;
	readonly decaySeconds: number;
	readonly sustainLevel: number;
	readonly releaseSeconds: number;
}

const subticksPerTick = 16;
const maxTick = 30000;
const maxVoices = 4;

type Fields<Key extends string> = Partial<Record<Key, unknown>>;

/** Reads a program, collecting everything that is wrong with it. */
class Reader {
	readonly errors: ValidationError[] = [];

	fail(path: string, message: string): void {
		this.errors.push({ path, message });
	}

	/** An object with no fields but `keys`; empty if it is missing or invalid. */
	object<Key extends string>(value: unknown, path: string, keys: readonly Key[]): Fields<Key> {
		if (value === undefined) return {};
		if (value === null || typeof value !== 'object' || Array.isArray(value)) {
			this.fail(path, 'must be an object');
			return {};
		}
		for (const key of Object.keys(value)) {
			if (!(keys as readonly string[]).includes(key)) this.fail(join(path, key), 'is not a supported field');
		}
		return value as Fields<Key>;
	}

	number(value: unknown, path: string, fallback: number, min: number, max: number): number {
		if (value === undefined) return fallback;
		// The comparisons are false for NaN.
		if (typeof value === 'number' && value >= min && value <= max) return value;
		this.fail(path, `must be from ${min} to ${max}`);
		return fallback;
	}

	integer(value: unknown, path: string, fallback: number, min: number, max: number): number {
		if (value === undefined) return fallback;
		if (typeof value === 'number' && Number.isInteger(value) && value >= min && value <= max) return value;
		this.fail(path, `must be an integer from ${min} to ${max}`);
		return fallback;
	}

	/** Returns the release time in subticks, or 0 for a held sound. */
	gate(value: unknown): number {
		if (value === 'held') return 0;
		if (value === undefined) {
			this.fail('gate', 'is required');
			return 0;
		}
		if (value === null || typeof value !== 'object' || Array.isArray(value)) {
			this.fail('gate', "must be 'held' or { releaseTick }");
			return 0;
		}
		const { releaseTick } = this.object(value, 'gate', ['releaseTick']);
		const path = 'gate.releaseTick';
		if (releaseTick === undefined) {
			this.fail(path, 'is required');
			return 0;
		}
		const subticks = this.number(releaseTick, path, 1, 1 / subticksPerTick, maxTick) * subticksPerTick;
		if (!Number.isInteger(subticks)) this.fail(path, 'must be a multiple of 1/16');
		return subticks;
	}

	voice(value: unknown, path: string): CheckedVoice {
		if (value === undefined) this.fail(path, 'must be an object');
		const voice = this.object(value, path, ['waveform', 'pulseWidth', 'gain', 'envelope']);
		const { waveform = 'pulse' } = voice;
		const waveformIndex = (waveforms as readonly unknown[]).indexOf(waveform);
		if (waveformIndex < 0) this.fail(`${path}.waveform`, `must be one of ${waveforms.join(', ')}`);

		const at = `${path}.envelope`;
		const envelope = this.object(voice.envelope, at,
			['attackSeconds', 'decaySeconds', 'sustainLevel', 'releaseSeconds']);
		return {
			waveform: waveformIndex,
			pulseWidth: this.number(voice.pulseWidth, `${path}.pulseWidth`, 0.5, 0, 1),
			gain: this.number(voice.gain, `${path}.gain`, 1, 0, 1),
			attackSeconds: this.number(envelope.attackSeconds, `${at}.attackSeconds`, 0.002, 0.002, 8),
			decaySeconds: this.number(envelope.decaySeconds, `${at}.decaySeconds`, 0.006, 0.006, 24),
			sustainLevel: this.number(envelope.sustainLevel, `${at}.sustainLevel`, 1, 0, 1),
			releaseSeconds: this.number(envelope.releaseSeconds, `${at}.releaseSeconds`, 0.006, 0.006, 24),
		};
	}

	voices(value: unknown): CheckedVoice[] {
		if (!Array.isArray(value) || value.length < 1 || value.length > maxVoices) {
			this.fail('voices', `must be an array of 1 to ${maxVoices} voices`);
			return [];
		}
		// `Array.from` visits the holes of a sparse array, which `map` skips.
		return Array.from(value as unknown[], (voice, i) => this.voice(voice, `voices[${i}]`));
	}
}

function join(path: string, key: string): string {
	return path ? `${path}.${key}` : key;
}

/**
 * Checks a program and copies it. Throws a `ProgramError` naming everything
 * that is wrong, including fields it does not know.
 * @internal
 */
export function checkProgram(input: unknown): CheckedProgram {
	const reader = new Reader();
	if (input === undefined) reader.fail('', 'must be an object');
	const program = reader.object(input, '', ['formatVersion', 'basePitch', 'gate', 'outputGain', 'voices']);
	// Without an object, the missing fields would only repeat the one error.
	if (reader.errors.some(({ path }) => path === '')) throw new ProgramError(reader.errors);

	if (program.formatVersion !== undefined && program.formatVersion !== 1) {
		reader.fail('formatVersion', 'must be 1');
	}
	const pitch = reader.object(program.basePitch, 'basePitch', ['semitone', 'cents']);
	const checked: CheckedProgram = {
		semitone: reader.integer(pitch.semitone, 'basePitch.semitone', 36, 0, 119),
		cents: reader.integer(pitch.cents, 'basePitch.cents', 0, -1200, 1200),
		releaseSubtick: reader.gate(program.gate),
		outputGain: reader.number(program.outputGain, 'outputGain', 1, 0, 1),
		voices: reader.voices(program.voices),
	};
	if (reader.errors.length > 0) throw new ProgramError(reader.errors);
	return checked;
}

/**
 * The flat form the engine reads; `native/Layout.hpp` describes it.
 * @internal
 */
export function encodeProgram(program: CheckedProgram): Float64Array {
	return Float64Array.from([
		program.voices.length, program.semitone, program.cents, program.releaseSubtick, program.outputGain,
		...program.voices.flatMap((voice) => [
			voice.waveform, voice.pulseWidth, voice.gain,
			voice.attackSeconds, voice.decaySeconds, voice.sustainLevel, voice.releaseSeconds,
		]),
	]);
}
