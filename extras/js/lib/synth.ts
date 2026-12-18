// The page's side of the binding. The engine runs in the audio worklet.

import { wasmSha256 } from './build-info.js';
import { encodeControls, encodeProgram, type CheckedControls, type CheckedVoiceControls } from './encode.js';
import { defaults, limits, type LimitName, type ValueRange } from './limits.js';
import { filterModes, waveforms, type FilterMode, type SoundProgram, type Waveform } from './program.js';
import {
	controlFlags,
	mixControlFlags,
	noSendBus,
	startPhaseFlag,
	tableStartSubticksFlag,
	engineFull,
	processorName,
	voiceControlFlags,
	type FromWorklet,
	type SoundCommand,
	type ToWorklet,
} from './protocol.js';
import { checkProgram } from './validate.js';

const defaultOversampling = 4;
const defaultBuses = 1;
const defaultControlAlignment: ControlAlignment = 'baseTick';
const defaultOutputStage: OutputStage = 'c64';
const initialOutputGain = 0.5;
/** The `Controls.sendGain` of a sound that names none, and that a reset restores. */
const defaultSendGain = 1;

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

/**
 * Where each sound's grid of base ticks lies, and so when it starts and when
 * it hears calls. See `CreateOptions.controlAlignment`.
 */
export type ControlAlignment = 'baseTick' | 'tick' | 'none';

/** The values of `ControlAlignment`, in the order of the engine's `ControlAlignment`. */
const controlAlignments: readonly ControlAlignment[] = ['baseTick', 'tick', 'none'];

/**
 * What the synth does to its output after mixing, the last step of
 * rendering. See `CreateOptions.outputStage`.
 */
export type OutputStage = 'c64' | 'none';

/** The values of `OutputStage`, in the order of the C++ `OutputStageMode`. */
const outputStages: readonly OutputStage[] = ['c64', 'none'];

/** Options of `Synth.create`. */
export interface CreateOptions {
	/**
	 * How many times the output sample rate the synth runs at, an integer from
	 * 1 to 16. Higher values reduce aliasing and cost more CPU time. Default 4.
	 */
	readonly oversampling?: number;
	/**
	 * How many mono output buses the synth has, an integer from 1 to 16: more
	 * than one lets the application place sounds apart, for example with a
	 * `StereoPannerNode` or a `PannerNode` on each bus. It cannot change later.
	 * Default 1.
	 */
	readonly buses?: number;
	/**
	 * Where each sound's grid of base ticks lies, and so when it starts and
	 * when it hears calls. A sound hears live controls and gate changes at its
	 * next base tick, up to 20 ms later, in every mode. It cannot change later.
	 * Default `'baseTick'`.
	 *
	 * - `'baseTick'`: all sounds share one grid of base ticks, every 20 ms from
	 *   the synth's first rendered frame, as the voices of one player do. If
	 *   the browser skips frames without rendering them, the grid moves by
	 *   them, so it stays every 20 ms of what the synth renders. A
	 *   start or a stop is made at the first base tick at or after its time. A
	 *   call made to several sounds at once is heard by all of them at the same
	 *   time.
	 * - `'tick'`: a sound starts at the first effective tick at or after its
	 *   time, on the same grid divided by the sound's tick multiplier, so it
	 *   stays in phase with every other sound of the same multiplier. A stop is
	 *   made at the sound's next base tick. A sound with a tick multiplier of 1
	 *   behaves as in `'baseTick'`.
	 * - `'none'`: a start or a stop is made in the first block of 64 samples at
	 *   or after its time. Each sound ticks on a grid of its own, from its start.
	 *
	 * In `'tick'` and `'none'`, a call made to several sounds at once is heard
	 * by each at its own next base tick, up to 20 ms apart.
	 */
	readonly controlAlignment?: ControlAlignment;
	/**
	 * What the synth does to each bus after mixing. It cannot change later.
	 * Default `'c64'`.
	 *
	 * - `'c64'`: filters as the output of the C64 board does: a high-pass at
	 *   16 Hz, which removes the DC offset of the voices, then a low-pass at
	 *   16 kHz, which is left out at sample rates of 32000 Hz and below.
	 * - `'none'`: passes the output unchanged, with any DC offset.
	 */
	readonly outputStage?: OutputStage;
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
	 * not started waits for its start, except `stop` without `at`. A call is
	 * made at the first base tick of the sound at or after its time, up to 20
	 * ms later, in the engine's block of 64 samples that holds that tick. Where
	 * a sound's base ticks lie, and when it starts and stops, depends on
	 * `CreateOptions.controlAlignment`. With the default, `'baseTick'`, all
	 * sounds of a synth share one grid of base ticks, every 20 ms from the
	 * synth's first rendered frame, moved by any frames that the browser skips
	 * without rendering them, and a call made to several sounds at once
	 * is heard by all of them at the same time. A start with
	 * `StartOptions.immediate` is made in the block that holds its time.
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
	/**
	 * The bus the sound is heard on, an integer from 0 to `busCount - 1`. The
	 * sounds of a bus are summed. It cannot change while the sound plays. Default 0.
	 */
	readonly bus?: number;
	/**
	 * A second bus the sound is also heard on, an integer from 0 to
	 * `busCount - 1`: its level there is `Controls.sendGain` times its level on
	 * `bus`, for example for a dry/wet split, a parallel effect bus, or a sound
	 * panned to two places. It cannot change while the sound plays. A `sendBus`
	 * equal to `bus` is the same as none: the sound is heard on `bus` only, at
	 * its own level. Default: none.
	 */
	readonly sendBus?: number;
	/** Live controls that apply from the start. */
	readonly controls?: Controls;
	/**
	 * How far into its tables the sound starts, in subticks, an integer from 0
	 * to 480000: every table starts as if the sound had been playing that long,
	 * for example to stagger several sounds of one program for a chorus. A table
	 * that restarts on gate on keeps the offset for its first note only. The
	 * sound's accumulating tables still start from their base values, and the
	 * start times of its voices and its gate's release are not moved. Default 0.
	 */
	readonly tableStartSubticks?: number;
	/**
	 * The phase each voice's oscillator starts at, as a fraction of a cycle from
	 * 0 to 1: the entry at index `i` is for voice `i`. A voice whose
	 * `restartPhaseOnGate` is true also starts each new note at it. A missing or
	 * `undefined` entry is 0, as is the start phase of a voice the program does
	 * not have. There are at most 4.
	 */
	readonly startPhases?: readonly (number | undefined)[];
	/**
	 * Starts the sound in the engine's block of 64 samples that holds its time,
	 * instead of at its first base tick, which saves up to 20 ms of latency,
	 * 10 ms on average. Default `false`.
	 *
	 * It is meant for single sounds that must answer at once, where even a
	 * small delay would be noticeable, such as a live instrument or some sound
	 * effects in a game. Sounds that must line up with each other, such as
	 * music, should start on the grid.
	 *
	 * The sound's first base tick is cut short: it is evaluated at once and
	 * ends where the next tick of the sound's grid starts. With the
	 * `controlAlignment` `'baseTick'`, that is the next base tick of the global
	 * grid. With `'tick'`, it is the sound's next effective tick on the global
	 * grid, so that it stays in phase with every sound of the same tick
	 * multiplier. From its second base tick on, the sound ticks on its grid,
	 * with the same timing as a sound started without the option. If a tick of
	 * the sound's grid falls in the block it starts in, it starts on that tick,
	 * as without the option.
	 *
	 * With a tick multiplier above 1, the effective ticks of the short first
	 * base tick keep their places on the grid, as if the base tick had started
	 * in full. Those already past when the sound starts are all applied in its
	 * first block, in order, so the last of them sets the values, and a gate
	 * pulse among them is not lost. The others follow on the grid.
	 *
	 * With the `controlAlignment` `'none'`, it does nothing: a sound already
	 * starts in the first block of 64 samples at or after its time.
	 */
	readonly immediate?: boolean;
}

/**
 * Live controls of one voice. An omitted control keeps its value. None of them
 * restarts an envelope or a table: the voice's tables run on, and the values
 * apply on top of them.
 */
export interface VoiceControls {
	/**
	 * Added to the voice's pitch, on top of `Controls.pitchCents`, -4800 to 4800
	 * cents. A change glides over the voice's `pitchGlideSeconds`.
	 */
	readonly pitchCents?: number;
	/**
	 * Replaces the voice's `Voice.pitchGlideSeconds` until it is reset, 0 to 10.
	 * A change during a glide takes the rest of it from the current pitch.
	 */
	readonly pitchGlideSeconds?: number;
	/**
	 * Added to the voice's pulse width, -1 to 1. The sum is limited to the range
	 * of a pulse width.
	 */
	readonly pulseWidth?: number;
	/**
	 * Multiplies the voice's gain, 0 to 4, and stacks with
	 * `Controls.gainMultiplier`. 1 leaves the level as it is, and 0 silences the
	 * voice without ending it.
	 */
	readonly gainMultiplier?: number;
	/** Replaces the voice's waveform, whatever its tables do, until it is reset. */
	readonly waveform?: Waveform;
	/**
	 * Replaces the voice's `bypassFilter` until it is reset: true routes the
	 * voice around the shared filter, false through it.
	 */
	readonly bypassFilter?: boolean;
	/**
	 * Opens or closes the voice's gate. It is combined with the sound's gate and
	 * the voice's `tables.gate`, and the voice sounds only while all of them are
	 * open, so opening it never makes a voice sound that either of the others
	 * holds closed. Closing it releases the voice's envelope, and opening it
	 * again starts a new attack. It works on a held sound and on one that ends by
	 * itself alike, and a sound can start with the gate closed. A sound whose
	 * voices all have a closed gate does not end until its own gate closes, see
	 * `SoundInstance.setGate`, or it is stopped. Reset, it is open.
	 */
	readonly gate?: boolean;
	/**
	 * Replaces the voice's `envelope.attackSeconds` until it is reset,
	 * 0.002 to 8. The envelope keeps its phase and level, so a voice in its
	 * attack goes on at the new rate.
	 */
	readonly attackSeconds?: number;
	/** Replaces the voice's `envelope.decaySeconds` until it is reset, 0.006 to 24. */
	readonly decaySeconds?: number;
	/**
	 * Replaces the voice's `envelope.sustainLevel` until it is reset, 0 to 1. If
	 * the level is lowered below a voice that decays or sustains, the voice
	 * decays to it. If it is raised above it, the program's `grit.raisedSustain`
	 * says what happens: by default, the level rises to it at the attack rate.
	 * With the program's `grit.snapSustainChanges`, the level jumps instead.
	 */
	readonly sustainLevel?: number;
	/** Replaces the voice's `envelope.releaseSeconds` until it is reset, 0.006 to 24. */
	readonly releaseSeconds?: number;
	/**
	 * Turns the voice's ring modulation on or off until it is reset, against the
	 * voice that the program names in `Voice.ringModSource`. If the program names
	 * none, there is nothing to turn on. Reset, it is on.
	 */
	readonly ringMod?: boolean;
	/**
	 * Turns the voice's hard sync on or off until it is reset, against the voice
	 * that the program names in `Voice.hardSyncSource`. If the program names
	 * none, there is nothing to turn on. Reset, it is on.
	 */
	readonly hardSync?: boolean;
	/**
	 * Replaces the voice's `restartPhaseOnGate` until it is reset: true starts
	 * the voice's oscillator again at its start phase each time the voice's gate
	 * opens, false lets its phase run on.
	 */
	readonly restartPhaseOnGate?: boolean;
}

/** Live controls of one sound. An omitted control keeps its value. */
export interface Controls {
	/**
	 * Added to the pitch, -4800 to 4800 cents. A change glides over the
	 * sound's `pitchGlideSeconds`; the value a sound starts with applies at
	 * once. A reset glides back to 0.
	 */
	readonly pitchCents?: number;
	/**
	 * Replaces the program's `SoundProgram.pitchGlideSeconds` until it is
	 * reset, 0 to 10. A change during a glide takes the rest of it from the
	 * current pitch.
	 */
	readonly pitchGlideSeconds?: number;
	/** Replaces the filter's cutoff, 20 to 20000 Hz, including a cutoff that `Filter.keyTracking` moves. */
	readonly cutoffHz?: number;
	/**
	 * Multiplies the program's `outputGain`, 0 to 4.
	 *
	 * The product is quantized like the master volume of the reference chip,
	 * to the program's `grit.bitDepths.gain`. By default that is 4 bits, 15
	 * steps from 0 to 1, truncated, so a fade written with this control steps
	 * audibly: 0.97 plays as 0.933, and 0.05 as 0. To fade smoothly, raise
	 * `grit.bitDepths.gain`, set the grit scale to 0 with `Synth.setGritScale`,
	 * or fade each voice instead, with `VoiceControls.gainMultiplier` or
	 * `VoiceControls.sustainLevel`.
	 */
	readonly gainMultiplier?: number;
	/**
	 * The sound's level on its `StartOptions.sendBus`, as a fraction of its
	 * level on its `bus`, 0 to 1. A change fades over one block of 64 samples.
	 * A reset returns it to 1, the default. It does nothing for a sound
	 * without a send bus.
	 */
	readonly sendGain?: number;
	/** Replaces the filter's resonance, 0.5 to 20. */
	readonly resonanceQ?: number;
	/**
	 * Replaces the filter's modes. Each mode may occur once. An empty array
	 * passes the sound through the filter unfiltered.
	 */
	readonly filterModes?: readonly FilterMode[];
	/**
	 * The controls of each voice: the entry at index `i` is for voice `i` of the
	 * program. An entry that is `undefined` or empty, or a missing one, changes
	 * nothing. There are at most 4. An entry for a voice that the program does
	 * not have is ignored.
	 */
	readonly voices?: readonly (VoiceControls | undefined)[];
}

/**
 * What the engine did since the last call of `debugStats`. Unstable: may change
 * or disappear.
 */
export interface DebugStats {
	/** The highest level of a sample the engine rendered, on any bus. */
	readonly peak: number;
	/** Rendered samples that were not finite numbers. */
	readonly nonFinite: number;
	/** Sounds that could not start. */
	readonly rejected: number;
	/** Calls that reached the engine after their time `at`. */
	readonly late: number;
	/**
	 * Frames by which the audio context advanced without the engine rendering
	 * them, less those it was given twice. The synth's grid moves by them.
	 */
	readonly skipped: number;
}

/**
 * Read-only information about a synth, which `Synth.info` holds. Fields are
 * only added.
 */
export interface SynthInfo {
	/**
	 * The highest `grit.tickMultiplier` at which every tick of a sound falls
	 * in a block of 64 samples of its own, at the context's sample rate: 13 at
	 * 44.1 kHz, 15 at 48 kHz, and 16 from 51.2 kHz. Above it, a value changes
	 * at most once per block. Cap the multiplier at this value for full time
	 * resolution.
	 */
	readonly maxCollisionFreeTickMultiplier: number;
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
	 * from the sound's next base tick. `'voices'` stands for all controls of
	 * all voices.
	 */
	resetControls(names?: readonly (keyof Controls)[], options?: ScheduleOptions): void;
	/**
	 * Returns the named controls of one voice, or all of them, to the program's
	 * own values, from the sound's next base tick. `resetControls(['voices'])`
	 * does the same for every voice. Throws if `voice` is not an integer from 0
	 * to 3.
	 */
	resetVoiceControls(voice: number, names?: readonly (keyof VoiceControls)[], options?: ScheduleOptions): void;
	/**
	 * Opens or closes the gate of a held sound, from its next base tick. A sound
	 * that has ended cannot be opened again. Throws unless the program is held.
	 */
	setGate(on: boolean, options?: ScheduleOptions): void;
	/**
	 * Cuts the sound off at its next base tick, which may click. With the
	 * `controlAlignment` `'none'`, it is cut off in the next block of 64
	 * samples instead. Without `at`, it also cancels the calls still waiting
	 * for their time.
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
		if (!this.#result && changesControls(values, 'flags')) {
			this.#send({ type: 'updateControls', sound: this.#id, controls: encodeControls(values), ...when });
		}
	}

	resetControls(names?: readonly (keyof Controls)[], options: ScheduleOptions = {}): void {
		const values = readControlNames(names);
		const when = readSchedule(options);
		if (!this.#result && changesControls(values, 'resetFlags')) {
			this.#send({ type: 'resetControls', sound: this.#id, controls: encodeControls(values), ...when });
		}
	}

	resetVoiceControls(voice: number, names?: readonly (keyof VoiceControls)[],
		options: ScheduleOptions = {}): void {
		const values = readVoiceControlNames(voice, names);
		const when = readSchedule(options);
		if (!this.#result && changesControls(values, 'resetFlags')) {
			this.#send({ type: 'resetControls', sound: this.#id, controls: encodeControls(values), ...when });
		}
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

type Reply = Extract<FromWorklet, { type: 'reply' | 'stats' | 'info' }>;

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

const controlLimits = {
	pitchCents: 'pitchCentsControl',
	cutoffHz: 'cutoffHz',
	gainMultiplier: 'gainMultiplier',
	resonanceQ: 'resonanceQ',
	pitchGlideSeconds: 'pitchGlideSeconds',
} as const satisfies Partial<Record<keyof Controls, LimitName>>;
const controlNames =
	[...Object.keys(controlLimits), 'filterModes', 'sendGain', 'voices'] as readonly (keyof Controls)[];
const voiceControlLimits = {
	pitchCents: 'pitchCentsControl',
	pulseWidth: 'pulseWidthOffset',
	gainMultiplier: 'gainMultiplier',
	attackSeconds: 'attackSeconds',
	decaySeconds: 'decaySeconds',
	sustainLevel: 'sustainLevel',
	releaseSeconds: 'releaseSeconds',
	pitchGlideSeconds: 'pitchGlideSeconds',
} as const satisfies Partial<Record<keyof VoiceControls, LimitName>>;
const voiceControlNames =
	[...Object.keys(voiceControlLimits), 'waveform', 'bypassFilter', 'gate', 'ringMod', 'hardSync',
		'restartPhaseOnGate'] as readonly (keyof VoiceControls)[];
const allVoiceControlFlags = Object.values(voiceControlFlags).reduce((all, flag) => all | flag, 0);
const maxVoices = limits.voices.max;

/** The controls of a call that changes none: its values are those of no change. */
function noControls(changes: Partial<CheckedControls> = {}): CheckedControls {
	return {
		flags: 0, resetFlags: 0, pitchCents: 0, cutoffHz: 0, gainMultiplier: 1,
		resonanceQ: defaults.filter.resonanceQ, filterModes: 0, pitchGlideSeconds: 0, voices: [], tableStartSubticks: 0,
		mixFlags: 0, mixResetFlags: 0, sendGain: defaultSendGain, ...changes,
	};
}

function noVoiceControls(changes: Partial<CheckedVoiceControls> = {}): CheckedVoiceControls {
	return {
		flags: 0, resetFlags: 0, pitchCents: 0, pulseWidth: 0, gainMultiplier: 1, waveform: 0,
		bypassFilter: false, gate: true, ringMod: true, hardSync: true, restartPhaseOnGate: false, startPhase: 0,
		pitchGlideSeconds: 0,
		...defaults.envelope, ...changes,
	};
}

/** Whether the call applies or resets any control, named by its flags field. */
function changesControls(controls: CheckedControls, field: 'flags' | 'resetFlags'): boolean {
	const mixField = field === 'flags' ? 'mixFlags' : 'mixResetFlags';
	return controls[field] !== 0 || controls[mixField] !== 0
		|| controls.voices.some((voice) => voice !== undefined && voice[field] !== 0);
}

function readControls(controls: Controls, name: string): CheckedControls {
	checkOptions(controls, name, controlNames);
	let flags = 0;
	const values = {
		pitchCents: 0, cutoffHz: 0, gainMultiplier: 1, resonanceQ: defaults.filter.resonanceQ, pitchGlideSeconds: 0,
	};
	for (const control of Object.keys(controlLimits) as (keyof typeof controlLimits)[]) {
		const value: unknown = controls[control];
		if (value === undefined) continue;
		values[control] = checkNumber(value, `${name}.${control}`, controlLimits[control]);
		flags |= controlFlags[control];
	}
	let filterModeBits = 0;
	if (controls.filterModes !== undefined) {
		filterModeBits = readFilterModes(controls.filterModes, `${name}.filterModes`);
		flags |= controlFlags.filterModes;
	}
	let mixFlags = 0;
	let sendGain = defaultSendGain;
	if (controls.sendGain !== undefined) {
		sendGain = checkNumber(controls.sendGain, `${name}.sendGain`, 'sendGain');
		mixFlags |= mixControlFlags.sendGain;
	}
	const voices = controls.voices === undefined ? [] : readVoices(controls.voices, `${name}.voices`);
	return noControls({ flags, ...values, filterModes: filterModeBits, voices, mixFlags, sendGain });
}

/** One bit for each of `filterModes`, as the engine reads them. */
function readFilterModes(modes: unknown, name: string): number {
	if (!Array.isArray(modes)) throw new TypeError(`${name} must be an array`);
	let bits = 0;
	for (const mode of modes as readonly unknown[]) {
		const index = (filterModes as readonly unknown[]).indexOf(mode);
		if (index < 0) throw new RangeError(`${name} must hold only ${filterModes.join(', ')}`);
		if ((bits & (1 << index)) !== 0) throw new RangeError(`${name} must not repeat a mode`);
		bits |= 1 << index;
	}
	return bits;
}

function readVoices(voices: unknown, name: string): (CheckedVoiceControls | undefined)[] {
	if (!Array.isArray(voices)) throw new TypeError(`${name} must be an array`);
	if (voices.length > maxVoices) throw new RangeError(`${name} must have at most ${maxVoices} entries`);
	return (voices as readonly unknown[]).map((voice, i) =>
		voice === undefined ? undefined : readVoiceControls(voice as VoiceControls, `${name}[${i}]`));
}

function readVoiceControls(controls: VoiceControls, name: string): CheckedVoiceControls {
	checkOptions(controls, name, voiceControlNames);
	let flags = 0;
	const values = { pitchCents: 0, pulseWidth: 0, gainMultiplier: 1, pitchGlideSeconds: 0, ...defaults.envelope };
	for (const control of Object.keys(voiceControlLimits) as (keyof typeof voiceControlLimits)[]) {
		const value: unknown = controls[control];
		if (value === undefined) continue;
		values[control] = checkNumber(value, `${name}.${control}`, voiceControlLimits[control]);
		flags |= voiceControlFlags[control];
	}
	let waveform = 0;
	if (controls.waveform !== undefined) {
		waveform = (waveforms as readonly unknown[]).indexOf(controls.waveform);
		if (waveform < 0) throw new RangeError(`${name}.waveform must be one of ${waveforms.join(', ')}`);
		flags |= voiceControlFlags.waveform;
	}
	let bypassFilter = false;
	if (controls.bypassFilter !== undefined) {
		if (typeof controls.bypassFilter !== 'boolean') throw new TypeError(`${name}.bypassFilter must be a boolean`);
		bypassFilter = controls.bypassFilter;
		flags |= voiceControlFlags.bypassFilter;
	}
	let gate = true;
	if (controls.gate !== undefined) {
		if (typeof controls.gate !== 'boolean') throw new TypeError(`${name}.gate must be a boolean`);
		gate = controls.gate;
		flags |= voiceControlFlags.gate;
	}
	let ringMod = true;
	if (controls.ringMod !== undefined) {
		if (typeof controls.ringMod !== 'boolean') throw new TypeError(`${name}.ringMod must be a boolean`);
		ringMod = controls.ringMod;
		flags |= voiceControlFlags.ringMod;
	}
	let hardSync = true;
	if (controls.hardSync !== undefined) {
		if (typeof controls.hardSync !== 'boolean') throw new TypeError(`${name}.hardSync must be a boolean`);
		hardSync = controls.hardSync;
		flags |= voiceControlFlags.hardSync;
	}
	let restartPhaseOnGate = false;
	if (controls.restartPhaseOnGate !== undefined) {
		if (typeof controls.restartPhaseOnGate !== 'boolean') {
			throw new TypeError(`${name}.restartPhaseOnGate must be a boolean`);
		}
		restartPhaseOnGate = controls.restartPhaseOnGate;
		flags |= voiceControlFlags.restartPhaseOnGate;
	}
	return noVoiceControls({ flags, ...values, waveform, bypassFilter, gate, ringMod, hardSync, restartPhaseOnGate });
}

/** Adds the start options that only a start reads to the start's `controls`. */
function withStartControls(controls: CheckedControls, tableStartSubticks: unknown, startPhases: unknown):
	CheckedControls {
	let { flags } = controls;
	let start = 0;
	if (tableStartSubticks !== undefined) {
		start = checkNumber(tableStartSubticks, 'options.tableStartSubticks', 'subtick');
		if (!Number.isInteger(start)) throw new RangeError('options.tableStartSubticks must be an integer');
		flags |= tableStartSubticksFlag;
	}
	const voices = [...controls.voices];
	if (startPhases !== undefined) {
		if (!Array.isArray(startPhases)) throw new TypeError('options.startPhases must be an array');
		if (startPhases.length > maxVoices) {
			throw new RangeError(`options.startPhases must have at most ${maxVoices} entries`);
		}
		(startPhases as readonly unknown[]).forEach((phase, i) => {
			if (phase === undefined) return;
			const startPhase = checkNumber(phase, `options.startPhases[${i}]`, 'startPhase');
			const voice = voices[i] ?? noVoiceControls();
			voices[i] = { ...voice, flags: voice.flags | startPhaseFlag, startPhase };
		});
	}
	return { ...controls, flags, voices, tableStartSubticks: start };
}

/** The controls that reset the named controls, or all of them. */
function readControlNames(names: readonly (keyof Controls)[] = controlNames): CheckedControls {
	if (!Array.isArray(names)) throw new TypeError('names must be an array');
	let resetFlags = 0;
	let mixResetFlags = 0;
	let allVoices = false;
	for (const name of names as readonly unknown[]) {
		if (!(controlNames as readonly unknown[]).includes(name)) {
			throw new TypeError(`names must hold only ${controlNames.join(', ')}`);
		}
		if (name === 'voices') allVoices = true;
		else if (name === 'sendGain') mixResetFlags |= mixControlFlags.sendGain;
		else resetFlags |= controlFlags[name as keyof typeof controlFlags];
	}
	const voices = allVoices
		? Array.from({ length: maxVoices }, () => noVoiceControls({ resetFlags: allVoiceControlFlags }))
		: [];
	return noControls({ resetFlags, voices, mixResetFlags });
}

/** The controls that reset the named controls of one voice, or all of them. */
function readVoiceControlNames(voice: number,
	names: readonly (keyof VoiceControls)[] = voiceControlNames): CheckedControls {
	if (typeof voice !== 'number') throw new TypeError('voice must be a number');
	if (!Number.isInteger(voice) || voice < 0 || voice >= maxVoices) {
		throw new RangeError(`voice must be an integer from 0 to ${maxVoices - 1}`);
	}
	if (!Array.isArray(names)) throw new TypeError('names must be an array');
	let resetFlags = 0;
	for (const name of names as readonly unknown[]) {
		if (!(voiceControlNames as readonly unknown[]).includes(name)) {
			throw new TypeError(`names must hold only ${voiceControlNames.join(', ')}`);
		}
		resetFlags |= voiceControlFlags[name as keyof typeof voiceControlFlags];
	}
	const voices: (CheckedVoiceControls | undefined)[] = [];
	voices[voice] = noVoiceControls({ resetFlags });
	return noControls({ voices });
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

/** A whole number within the limits of `limit`. */
function checkInteger(value: unknown, name: string, limit: LimitName): number {
	if (!Number.isInteger(checkNumber(value, name, limit))) throw new RangeError(`${name} must be an integer`);
	return value as number;
}

interface CheckedCreateOptions {
	readonly oversampling: number;
	readonly buses: number;
	readonly controlAlignment: ControlAlignment;
	readonly outputStage: OutputStage;
	readonly wasm: URL | ArrayBuffer;
}

function readCreateOptions(options: CreateOptions): CheckedCreateOptions {
	checkOptions(options, 'options', ['oversampling', 'buses', 'controlAlignment', 'outputStage', 'wasm']);
	const {
		oversampling = defaultOversampling,
		buses = defaultBuses,
		controlAlignment = defaultControlAlignment,
		outputStage = defaultOutputStage,
		wasm = new URL('./glirps-engine.wasm', import.meta.url),
	} = options;
	checkInteger(oversampling, 'oversampling', 'oversampling');
	checkInteger(buses, 'buses', 'buses');
	if (typeof controlAlignment !== 'string') throw new TypeError('controlAlignment must be a string');
	if (!(controlAlignments as readonly string[]).includes(controlAlignment)) {
		throw new RangeError(`controlAlignment must be one of ${controlAlignments.join(', ')}`);
	}
	if (typeof outputStage !== 'string') throw new TypeError('outputStage must be a string');
	if (!(outputStages as readonly string[]).includes(outputStage)) {
		throw new RangeError(`outputStage must be one of ${outputStages.join(', ')}`);
	}
	if (!(wasm instanceof URL) && !(wasm instanceof ArrayBuffer)) {
		throw new TypeError('wasm must be a URL or an ArrayBuffer');
	}
	// Copied now, so later changes to the caller's buffer have no effect.
	return {
		oversampling,
		buses,
		controlAlignment,
		outputStage,
		wasm: wasm instanceof ArrayBuffer ? wasm.slice(0) : wasm,
	};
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
	/**
	 * Bus 0, the same object as `bus(0)`: connect it yourself. It receives the
	 * sounds that name no bus. Its gain starts at 0.5.
	 */
	readonly output: GainNode;
	/** The number of buses, as `CreateOptions.buses` set it. */
	readonly busCount: number;
	/** Where each sound's grid of base ticks lies, as `CreateOptions.controlAlignment` set it. */
	readonly controlAlignment: ControlAlignment;
	/** What the synth does to its output after mixing, as `CreateOptions.outputStage` set it. */
	readonly outputStage: OutputStage;
	/** Read-only information about the synth, read once when it is created. Frozen. */
	get info(): SynthInfo {
		return this.#info;
	}
	/** Receives problems that no call can report. By default they go to the console. */
	onError: (message: string) => void = (message) => console.error(`glirps: ${message}`);

	readonly #node: AudioWorkletNode;
	readonly #buses: readonly GainNode[];
	readonly #sounds = new Map<number, Sound>();
	readonly #requests = new Map<number, Request>();
	#nextSound = 1;
	#nextRequest = 1;
	/** Why the synth can no longer be used. */
	#closed: string | undefined;
	/** False until `create` has succeeded. Failures before that reject it. */
	#ready = false;
	/** Set by `create`, before the synth is handed out. */
	#info: SynthInfo = Object.freeze({ maxCollisionFreeTickMultiplier: 0 });

	/**
	 * Creates a synth. In a browser, create or resume the context from a user
	 * gesture, or it stays silent.
	 *
	 * Every failure rejects the promise: invalid options with a `TypeError` or
	 * a `RangeError`, and a failed startup with a `SynthError`. The context
	 * stays open.
	 */
	static async create(context: AudioContext, options: CreateOptions = {}): Promise<Synth> {
		const { oversampling, buses, controlAlignment, outputStage, wasm } = readCreateOptions(options);
		const wasmBinary = wasm instanceof URL ? await fetchWasm(wasm) : wasm;
		await checkWasm(wasmBinary);

		let synth: Synth;
		try {
			await context.audioWorklet.addModule(new URL('./worklet.js', import.meta.url));
			synth = new Synth(context, buses, controlAlignment, outputStage);
		} catch (error) {
			throw new SynthError('workletLoad', 'could not load the audio worklet', error);
		}
		try {
			await synth.#result((request) => ({ type: 'init', request, wasmBinary, oversampling, buses,
				controlAlignment: controlAlignments.indexOf(controlAlignment),
				outputStage: outputStages.indexOf(outputStage) }), [wasmBinary]);
			synth.#info = Object.freeze(await synth.#readInfo());
		} catch (error) {
			synth.close();
			throw new SynthError('engineStart', 'could not start the engine', error);
		}
		synth.#ready = true;
		return synth;
	}

	private constructor(context: AudioContext, buses: number, controlAlignment: ControlAlignment,
		outputStage: OutputStage) {
		this.#node = new AudioWorkletNode(context, processorName,
			{ numberOfInputs: 0, numberOfOutputs: buses, outputChannelCount: Array<number>(buses).fill(1) });
		this.#node.port.onmessage = ({ data }: MessageEvent<FromWorklet>) => this.#receive(data);
		this.#node.onprocessorerror = () => this.#shutDown('failed', 'the audio processor stopped');
		// Each output of the node is one bus, which the application connects on.
		this.#buses = Array.from({ length: buses }, (_, i) => {
			const bus = context.createGain();
			bus.gain.value = initialOutputGain;
			this.#node.connect(bus, i);
			return bus;
		});
		this.output = this.#buses[0] as GainNode;
		this.busCount = buses;
		this.controlAlignment = controlAlignment;
		this.outputStage = outputStage;
	}

	/**
	 * Returns bus `i`, a gain node that carries the sounds started on it, mono.
	 * Connect it to the destination or to a panner. Throws unless `i` is an
	 * integer from 0 to `busCount - 1`.
	 */
	bus(i: number): GainNode {
		return this.#buses[this.#checkBus(i, 'i')] as GainNode;
	}

	#checkBus(bus: unknown, name: string): number {
		if (typeof bus !== 'number') throw new TypeError(`${name} must be a number`);
		if (!Number.isInteger(bus) || bus < 0 || bus >= this.busCount) {
			throw new RangeError(`${name} must be an integer from 0 to ${this.busCount - 1}`);
		}
		return bus;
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
	 * Starts a sound as soon as possible, or at `options.at`: at the first base
	 * tick, effective tick, or block of 64 samples at or after that time, as
	 * `CreateOptions.controlAlignment` decides, or with `options.immediate` in
	 * the block of 64 samples that holds that time. Throws on invalid arguments. If the sound cannot start,
	 * for example because 16 sounds are playing, `done` says so.
	 */
	start(program: Program, options: StartOptions = {}): SoundInstance {
		if (this.#closed) throw new Error(this.#closed);
		if (!(program instanceof LoadedProgram) || program.owner !== this) {
			throw new TypeError('program must be a program that this synth loaded');
		}
		if (program.disposed) throw new TypeError('the program is disposed');
		checkOptions(options, 'options',
			['seed', 'bus', 'sendBus', 'controls', 'at', 'immediate', 'tableStartSubticks', 'startPhases']);
		const { seed = 0, bus = 0, controls = {}, immediate = false } = options;
		if (typeof immediate !== 'boolean') throw new TypeError('options.immediate must be a boolean');
		const { seedLow, seedHigh } = splitSeed(seed);
		this.#checkBus(bus, 'options.bus');
		const sendBus = options.sendBus === undefined ? noSendBus : this.#checkBus(options.sendBus, 'options.sendBus');
		const values = withStartControls(readControls(controls, 'options.controls'), options.tableStartSubticks,
			options.startPhases);
		const when = checkTime(options.at);

		const id = this.#nextSound++;
		const sound = new Sound(id, program.held, (message) => this.#send(message));
		this.#sounds.set(id, sound);
		this.#send({ type: 'start', sound: id, program: program.id, seedLow, seedHigh, bus, sendBus, immediate,
			controls: encodeControls(values), ...when });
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

	async #readInfo(): Promise<SynthInfo> {
		const reply = await this.#request((request) => ({ type: 'info', request }));
		if (reply.type !== 'info') throw new Error('the engine sent an unexpected reply');
		if (reply.info === undefined) throw new Error(reply.error ?? 'the engine sent no information');
		return { ...reply.info };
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
			case 'info':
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
		for (const bus of this.#buses) bus.disconnect();
		for (const sound of sounds) sound.end({ reason, message });
		for (const { reject } of requests) reject(new Error(this.#closed));
		if (reason === 'failed' && this.#ready) this.onError(message);
	}
}
