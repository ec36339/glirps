// The page's side of the binding. The engine runs in the audio worklet.

import { wasmSha256 } from './build-info.js';
import { encodeProgram } from './encode.js';
import { limits, type LimitName, type ValueRange } from './limits.js';
import type { SoundProgram } from './program.js';
import {
	controlFlags,
	engineFull,
	processorName,
	type ControlValues,
	type FromWorklet,
	type SoundCommand,
	type ToWorklet,
} from './protocol.js';
import { checkProgram } from './validate.js';

const defaultOversampling = 4;
const initialOutputGain = 0.5;

/**
 * Why a synth could not be created.
 *
 * - `wasmLoad`: the wasm file could not be fetched.
 * - `wasmMismatch`: the wasm file does not belong to this JavaScript.
 * - `workletLoad`: the worklet script could not be loaded.
 * - `engineStart`: the engine could not be compiled or initialized.
 */
export type SynthErrorCode = 'wasmLoad' | 'wasmMismatch' | 'workletLoad' | 'engineStart';

/** A synth could not be created. */
export class SynthError extends Error {
	/** What failed. `cause` holds the underlying error, if there is one. */
	readonly code: SynthErrorCode;

	constructor(code: SynthErrorCode, message: string, cause?: unknown) {
		super(message, cause === undefined ? undefined : { cause });
		this.name = 'SynthError';
		this.code = code;
	}
}

/** Options of `Synth.create`. */
export interface CreateOptions {
	/**
	 * How many times the output sample rate the synth runs at, an integer from
	 * 1 to 16. Higher values reduce aliasing and cost more CPU time. Default 4.
	 */
	readonly oversampling?: number;
	/**
	 * Replaces the location of the bundled wasm file, or provides its contents.
	 * It must be the file this JavaScript was built with. A buffer is copied,
	 * not taken over.
	 */
	readonly wasm?: URL | ArrayBuffer;
}

/** A loaded copy of a sound program. */
export interface Program {
	/** Whether the program's gate is `'held'`. */
	readonly held: boolean;
	/** Whether `dispose` was called. */
	readonly disposed: boolean;
	/** Frees the program. Sounds already started, including those scheduled for later, still play. */
	dispose(): void;
}

/** Options of the calls that can be scheduled. */
export interface ScheduleOptions {
	/**
	 * When to make the call: a time of the audio context in seconds, 0 or later.
	 * Omitted or past means as soon as possible, but a call on a sound that has
	 * not started waits for its start, except `stop` without `at`. A start or a
	 * stop is made at the engine's nearest block of 64 samples; a change to a
	 * playing sound's gate or controls is then heard from its next base tick.
	 */
	readonly at?: number;
}

/** Options of `Synth.start`. */
export interface StartOptions extends ScheduleOptions {
	/**
	 * Seeds everything random in the sound: an unsigned 64-bit integer. A
	 * number must be a safe integer. Default 0.
	 */
	readonly seed?: number | bigint;
	/** Live controls that apply from the start. */
	readonly controls?: Controls;
}

/** Live controls of one sound. An omitted control keeps its value. */
export interface Controls {
	/** Added to the pitch, -4800 to 4800 cents. */
	readonly pitchCents?: number;
	/** Replaces the filter's cutoff, 20 to 20000 Hz. */
	readonly cutoffHz?: number;
	/** Multiplies the program's `outputGain`, 0 to 4. */
	readonly gainMultiplier?: number;
}

/**
 * What the engine did since the last call of `debugStats`. Unstable: may change
 * or disappear.
 */
export interface DebugStats {
	/** The highest level of a sample the engine rendered. */
	readonly peak: number;
	/** Rendered samples that were not finite numbers. */
	readonly nonFinite: number;
	/** Sounds that could not start. */
	readonly rejected: number;
	/** Calls that reached the engine after their time `at`. */
	readonly late: number;
}

/** How a sound ended. */
export interface EndResult {
	/**
	 * - `completed`: every voice finished after the gate closed.
	 * - `stopped`: by `stop` or `stopAll`.
	 * - `rejected`: the sound never started.
	 * - `failed`: the synth failed.
	 * - `closed`: by `Synth.close`.
	 */
	readonly reason: 'completed' | 'stopped' | 'rejected' | 'failed' | 'closed';
	/** More about a sound that was rejected, failed, or closed. */
	readonly message?: string;
}

/** One playing sound. After it has ended, valid calls do nothing. */
export interface SoundInstance {
	/** Resolves when the sound has ended. It never rejects. */
	readonly done: Promise<EndResult>;
	/** Undefined until the sound has ended. */
	readonly result: EndResult | undefined;
	// After the sound has ended, valid calls do nothing.

	/**
	 * Changes live controls. The change is heard from the sound's next base
	 * tick, up to 20 ms later.
	 */
	updateControls(controls: Controls, options?: ScheduleOptions): void;
	/**
	 * Returns the named controls, or all of them, to the program's own values,
	 * from the sound's next base tick.
	 */
	resetControls(names?: readonly (keyof Controls)[], options?: ScheduleOptions): void;
	/**
	 * Opens or closes the gate of a held sound, from its next base tick. A sound
	 * that has ended cannot be opened again. Throws unless the program is held.
	 */
	setGate(on: boolean, options?: ScheduleOptions): void;
	/**
	 * Cuts the sound off, which may click. Without `at`, it also cancels the
	 * calls still waiting for their time.
	 */
	stop(options?: ScheduleOptions): void;
}

class LoadedProgram implements Program {
	readonly owner: Synth;
	readonly id: number;
	readonly held: boolean;
	#disposed = false;
	readonly #free: () => void;

	constructor(owner: Synth, id: number, held: boolean, free: () => void) {
		this.owner = owner;
		this.id = id;
		this.held = held;
		this.#free = free;
	}

	get disposed(): boolean {
		return this.#disposed;
	}

	dispose(): void {
		if (this.#disposed) return;
		this.#disposed = true;
		this.#free();
	}
}

class Sound implements SoundInstance {
	readonly done: Promise<EndResult>;
	#result: EndResult | undefined;
	#resolve!: (result: EndResult) => void;
	readonly #id: number;
	readonly #held: boolean;
	readonly #send: (message: SoundCommand) => void;

	constructor(id: number, held: boolean, send: (message: SoundCommand) => void) {
		this.#id = id;
		this.#held = held;
		this.#send = send;
		this.done = new Promise((resolve) => {
			this.#resolve = resolve;
		});
	}

	get result(): EndResult | undefined {
		return this.#result;
	}

	updateControls(controls: Controls, options: ScheduleOptions = {}): void {
		const values = readControls(controls, 'controls');
		const when = readSchedule(options);
		if (!this.#result && values.flags !== 0) {
			this.#send({ type: 'updateControls', sound: this.#id, controls: values, ...when });
		}
	}

	resetControls(names?: readonly (keyof Controls)[], options: ScheduleOptions = {}): void {
		const flags = readControlNames(names);
		const when = readSchedule(options);
		if (!this.#result && flags !== 0) this.#send({ type: 'resetControls', sound: this.#id, flags, ...when });
	}

	setGate(on: boolean, options: ScheduleOptions = {}): void {
		if (typeof on !== 'boolean') throw new TypeError('on must be a boolean');
		if (!this.#held) throw new Error("setGate needs a program whose gate is 'held'");
		const when = readSchedule(options);
		if (!this.#result) this.#send({ type: 'setGate', sound: this.#id, on, ...when });
	}

	stop(options: ScheduleOptions = {}): void {
		const when = readSchedule(options);
		if (!this.#result) this.#send({ type: 'stop', sound: this.#id, ...when });
	}

	end(result: EndResult): void {
		if (this.#result) return;
		this.#result = Object.freeze(result);
		this.#resolve(this.#result);
	}
}

interface Request {
	/** Takes the reply, whose type fits what was requested. */
	readonly resolve: (reply: Reply) => void;
	readonly reject: (error: Error) => void;
}

type Reply = Extract<FromWorklet, { type: 'reply' | 'stats' }>;

/** Rejects a field that is not supported, so that none is silently ignored. */
function checkOptions(options: object, name: string, keys: readonly string[]): void {
	if (options === null || typeof options !== 'object') throw new TypeError(`${name} must be an object`);
	for (const key of Object.keys(options)) {
		if (!keys.includes(key)) throw new TypeError(`${name}.${key} is not a supported option`);
	}
}

/** A number within the limits of `limit`. */
function checkNumber(value: unknown, name: string, limit: LimitName): number {
	const { min, max }: ValueRange = limits[limit];
	if (typeof value !== 'number') throw new TypeError(`${name} must be a number`);
	// The comparisons are false for NaN.
	if (!(value >= min && value <= max)) throw new RangeError(`${name} must be from ${min} to ${max}`);
	return value;
}

const controlLimits: Readonly<Record<keyof Controls, LimitName>> = {
	pitchCents: 'pitchCentsControl',
	cutoffHz: 'cutoffHz',
	gainMultiplier: 'gainMultiplier',
};
const controlNames = Object.keys(controlLimits) as readonly (keyof Controls)[];

function readControls(controls: Controls, name: string): ControlValues {
	checkOptions(controls, name, controlNames);
	let flags = 0;
	const values = { pitchCents: 0, cutoffHz: 0, gainMultiplier: 1 };
	for (const control of controlNames) {
		const value: unknown = controls[control];
		if (value === undefined) continue;
		values[control] = checkNumber(value, `${name}.${control}`, controlLimits[control]);
		flags |= controlFlags[control];
	}
	return { flags, ...values };
}

/** The bits of the named controls, or of all of them. */
function readControlNames(names: readonly (keyof Controls)[] = controlNames): number {
	if (!Array.isArray(names)) throw new TypeError('names must be an array');
	let flags = 0;
	for (const name of names as readonly unknown[]) {
		if (!(controlNames as readonly unknown[]).includes(name)) {
			throw new TypeError(`names must hold only ${controlNames.join(', ')}`);
		}
		flags |= controlFlags[name as keyof Controls];
	}
	return flags;
}

/** The checked `at`, as the field of a command. */
function checkTime(at: unknown): { at?: number } {
	if (at === undefined) return {};
	if (typeof at !== 'number') throw new TypeError('options.at must be a number');
	if (!(at >= 0 && at < Infinity)) throw new RangeError('options.at must be a time of 0 seconds or later');
	return { at };
}

function readSchedule(options: ScheduleOptions): { at?: number } {
	checkOptions(options, 'options', ['at']);
	return checkTime(options.at);
}

function splitSeed(seed: unknown): { seedLow: number; seedHigh: number } {
	if (typeof seed !== 'number' && typeof seed !== 'bigint') {
		throw new TypeError('seed must be a number or a bigint');
	}
	if (typeof seed === 'number' && !Number.isSafeInteger(seed)) {
		throw new RangeError('a number seed must be a safe integer');
	}
	const value = BigInt(seed);
	if (value < 0n || value >= 1n << 64n) throw new RangeError('seed must be from 0 to 2^64 - 1');
	return { seedLow: Number(value & 0xffffffffn), seedHigh: Number(value >> 32n) };
}

function readCreateOptions(options: CreateOptions): { oversampling: number; wasm: URL | ArrayBuffer } {
	checkOptions(options, 'options', ['oversampling', 'wasm']);
	const { oversampling = defaultOversampling, wasm = new URL('./glirps-engine.wasm', import.meta.url) } = options;
	if (!Number.isInteger(checkNumber(oversampling, 'oversampling', 'oversampling'))) {
		throw new RangeError('oversampling must be an integer');
	}
	if (!(wasm instanceof URL) && !(wasm instanceof ArrayBuffer)) {
		throw new TypeError('wasm must be a URL or an ArrayBuffer');
	}
	// Copied now, so later changes to the caller's buffer have no effect.
	return { oversampling, wasm: wasm instanceof ArrayBuffer ? wasm.slice(0) : wasm };
}

async function fetchWasm(url: URL): Promise<ArrayBuffer> {
	try {
		const response = await fetch(url);
		if (!response.ok) throw new Error(`HTTP status ${response.status}`);
		return await response.arrayBuffer();
	} catch (error) {
		throw new SynthError('wasmLoad', `could not fetch ${url.href}`, error);
	}
}

async function checkWasm(binary: ArrayBuffer): Promise<void> {
	const digest = new Uint8Array(await crypto.subtle.digest('SHA-256', binary));
	const hash = Array.from(digest, (byte) => byte.toString(16).padStart(2, '0')).join('');
	if (hash !== wasmSha256) {
		throw new SynthError('wasmMismatch', 'the wasm file does not belong to this JavaScript');
	}
}

/** Plays sound programs through an `AudioContext`. */
export class Synth {
	/** The master output. Connect it yourself. Its gain starts at 0.5. */
	readonly output: GainNode;
	/** Receives problems that no call can report. By default they go to the console. */
	onError: (message: string) => void = (message) => console.error(`glirps: ${message}`);

	readonly #node: AudioWorkletNode;
	readonly #sounds = new Map<number, Sound>();
	readonly #requests = new Map<number, Request>();
	#nextSound = 1;
	#nextRequest = 1;
	/** Why the synth can no longer be used. */
	#closed: string | undefined;
	/** False until `create` has succeeded. Failures before that reject it. */
	#ready = false;

	/**
	 * Creates a synth. In a browser, create or resume the context from a user
	 * gesture, or it stays silent.
	 *
	 * Every failure rejects the promise: invalid options with a `TypeError` or
	 * a `RangeError`, and a failed startup with a `SynthError`. The context
	 * stays open.
	 */
	static async create(context: AudioContext, options: CreateOptions = {}): Promise<Synth> {
		const { oversampling, wasm } = readCreateOptions(options);
		const wasmBinary = wasm instanceof URL ? await fetchWasm(wasm) : wasm;
		await checkWasm(wasmBinary);

		let synth: Synth;
		try {
			await context.audioWorklet.addModule(new URL('./worklet.js', import.meta.url));
			synth = new Synth(context);
		} catch (error) {
			throw new SynthError('workletLoad', 'could not load the audio worklet', error);
		}
		try {
			await synth.#result((request) => ({ type: 'init', request, wasmBinary, oversampling }), [wasmBinary]);
		} catch (error) {
			synth.close();
			throw new SynthError('engineStart', 'could not start the engine', error);
		}
		synth.#ready = true;
		return synth;
	}

	private constructor(context: AudioContext) {
		this.#node = new AudioWorkletNode(context, processorName, { numberOfInputs: 0, outputChannelCount: [1] });
		this.#node.port.onmessage = ({ data }: MessageEvent<FromWorklet>) => this.#receive(data);
		this.#node.onprocessorerror = () => this.#shutDown('failed', 'the audio processor stopped');
		this.output = context.createGain();
		this.output.gain.value = initialOutputGain;
		this.#node.connect(this.output);
	}

	/**
	 * Loads a copy of a program. Rejects with a `ProgramError` if the program is
	 * invalid, and with an `Error` if all 128 program slots are in use. The
	 * slot of a disposed program is in use while sounds play it or wait to.
	 */
	async loadProgram(definition: SoundProgram): Promise<Program> {
		const checked = checkProgram(definition);
		const encoded = encodeProgram(checked);
		const id = await this.#result((request) => ({ type: 'load', request, program: encoded }));
		if (id === engineFull) throw new Error('no free program slot');
		if (id < 0) throw new Error('the engine rejected the program');
		return new LoadedProgram(this, id, checked.releaseSubtick === 0, () => {
			this.#send({ type: 'dispose', program: id });
		});
	}

	/**
	 * Starts a sound. Throws on invalid arguments. If the sound cannot start,
	 * for example because 16 sounds are playing, `done` says so.
	 */
	start(program: Program, options: StartOptions = {}): SoundInstance {
		if (this.#closed) throw new Error(this.#closed);
		if (!(program instanceof LoadedProgram) || program.owner !== this) {
			throw new TypeError('program must be a program that this synth loaded');
		}
		if (program.disposed) throw new TypeError('the program is disposed');
		checkOptions(options, 'options', ['seed', 'controls', 'at']);
		const { seed = 0, controls = {} } = options;
		const { seedLow, seedHigh } = splitSeed(seed);
		const values = readControls(controls, 'options.controls');
		const when = checkTime(options.at);

		const id = this.#nextSound++;
		const sound = new Sound(id, program.held, (message) => this.#send(message));
		this.#sounds.set(id, sound);
		this.#send({ type: 'start', sound: id, program: program.id, seedLow, seedHigh, controls: values, ...when });
		return sound;
	}

	/**
	 * Scales the quantization of every sound, 0 to 1: at 0, parameters have
	 * their full resolution; at 1, the default, the steps of each program's grit
	 * profile. Playing sounds follow from their next base tick. It does not
	 * change how often parameters are updated.
	 */
	setGritScale(scale: number): void {
		this.#send({ type: 'gritScale', scale: checkNumber(scale, 'scale', 'gritScale') });
	}

	/** Stops every sound. */
	stopAll(): void {
		for (const sound of this.#sounds.values()) sound.stop();
	}

	/**
	 * Returns what the engine did since the last call. Unstable: may change or
	 * disappear.
	 */
	async debugStats(): Promise<DebugStats> {
		const reply = await this.#request((request) => ({ type: 'stats', request }));
		if (reply.type !== 'stats') throw new Error('the engine sent an unexpected reply');
		return reply.stats;
	}

	/** Frees the engine. The `AudioContext` stays open. */
	close(): void {
		this.#shutDown('closed', 'the synth is closed');
	}

	#send(message: ToWorklet, transfer: Transferable[] = []): void {
		if (!this.#closed) this.#node.port.postMessage(message, transfer);
	}

	/** A request whose reply is a number. */
	async #result(message: (request: number) => ToWorklet, transfer?: Transferable[]): Promise<number> {
		const reply = await this.#request(message, transfer);
		if (reply.type !== 'reply') throw new Error('the engine sent an unexpected reply');
		if (reply.error !== undefined) throw new Error(reply.error);
		return reply.result;
	}

	#request(message: (request: number) => ToWorklet, transfer?: Transferable[]): Promise<Reply> {
		if (this.#closed) return Promise.reject(new Error(this.#closed));
		const request = this.#nextRequest++;
		return new Promise((resolve, reject) => {
			this.#requests.set(request, { resolve, reject });
			this.#send(message(request), transfer);
		});
	}

	#receive(message: FromWorklet): void {
		switch (message.type) {
			case 'reply':
			case 'stats':
				this.#requests.get(message.request)?.resolve(message);
				this.#requests.delete(message.request);
				break;
			case 'ended': {
				const { reason, message: detail } = message;
				this.#sounds.get(message.sound)?.end(detail === undefined ? { reason } : { reason, message: detail });
				this.#sounds.delete(message.sound);
				break;
			}
			case 'warning':
				if (this.#ready) this.onError(message.message);
				break;
			case 'fatal':
				this.#shutDown('failed', message.message);
				break;
		}
	}

	#shutDown(reason: 'closed' | 'failed', message: string): void {
		if (this.#closed) return;
		this.#send({ type: 'close' });
		this.#closed = reason === 'failed' ? `the synth failed: ${message}` : message;
		const sounds = [...this.#sounds.values()];
		const requests = [...this.#requests.values()];
		this.#sounds.clear();
		this.#requests.clear();
		this.#node.disconnect();
		this.output.disconnect();
		for (const sound of sounds) sound.end({ reason, message });
		for (const { reject } of requests) reject(new Error(this.#closed));
		if (reason === 'failed' && this.#ready) this.onError(message);
	}
}
