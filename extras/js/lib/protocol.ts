// The messages between the page (`synth.ts`) and the audio worklet
// (`worklet.ts`).

export const processorName = 'glirps';

/** The engine's result for a program or sound that has no free slot. */
export const engineFull = -2;

/** The keys of the engine's queries, as in `glirps::SynthQuery`. */
export const synthQueries = { maxCollisionFreeTickMultiplier: 0 } as const;

/** The engine's answer to every query in `synthQueries`. */
export type Info = { readonly [K in keyof typeof synthQueries]: number };

/** The engine's bits for the live controls, as in `glirps::ControlFlag`. */
export const controlFlags = {
	pitchCents: 1, cutoffHz: 2, gainMultiplier: 4, resonanceQ: 8, filterModes: 16, pitchGlideSeconds: 64,
} as const;

/** The engine's bit for `ControlParams::table_start_subticks`, which only a start reads. */
export const tableStartSubticksFlag = 32;

/**
 * The engine's bits for the live controls that its bus mixer reads, as in
 * `glirps_js::MixControlFlag`. The core never sees them.
 */
export const mixControlFlags = { sendGain: 1 } as const;

/** The `sendBus` of a start that sends to no second bus. */
export const noSendBus = -1;

/** The engine's bits for a voice's live controls, as in `glirps::VoiceControlFlag`. */
export const voiceControlFlags = {
	pitchCents: 1, pulseWidth: 2, gainMultiplier: 4, waveform: 8, bypassFilter: 16, gate: 32,
	attackSeconds: 64, decaySeconds: 128, sustainLevel: 256, releaseSeconds: 512,
	ringMod: 1024, hardSync: 2048, restartPhaseOnGate: 4096, pitchGlideSeconds: 16384,
} as const;

/** The engine's bit for `VoiceControl::start_phase`, which only a start reads. */
export const startPhaseFlag = 8192;

/**
 * The live controls of a call in the flat form that the engine reads, whose
 * layout `native/Layout.hpp` describes. For a reset, only its reset flags count.
 */
export type ControlImage = Float64Array;

export interface Stats {
	readonly peak: number;
	readonly nonFinite: number;
	readonly rejected: number;
	readonly late: number;
	readonly skipped: number;
}

/**
 * A call about one sound. With `at`, a time of the audio context in seconds, it
 * is made then.
 */
export type SoundCommand = { readonly sound: number; readonly at?: number } & (
	| { readonly type: 'start'; readonly program: number; readonly seedLow: number; readonly seedHigh: number;
		readonly bus: number; readonly sendBus: number; readonly immediate: boolean; readonly controls: ControlImage }
	| { readonly type: 'updateControls'; readonly controls: ControlImage }
	| { readonly type: 'resetControls'; readonly controls: ControlImage }
	| { readonly type: 'setGate'; readonly on: boolean }
	| { readonly type: 'stop' }
);

export type ToWorklet =
	| { readonly type: 'init'; readonly request: number; readonly wasmBinary: ArrayBuffer;
		readonly oversampling: number; readonly buses: number; readonly controlAlignment: number;
		readonly outputStage: number }
	| { readonly type: 'load'; readonly request: number; readonly program: Float64Array }
	| { readonly type: 'dispose'; readonly program: number }
	| SoundCommand
	| { readonly type: 'gritScale'; readonly scale: number }
	| { readonly type: 'stats'; readonly request: number }
	| { readonly type: 'info'; readonly request: number }
	| { readonly type: 'close' };

export type FromWorklet =
	/** `error` is set if the request failed outright. */
	| { readonly type: 'reply'; readonly request: number; readonly result: number; readonly error?: string }
	| { readonly type: 'stats'; readonly request: number; readonly stats: Stats }
	/** `error` is set, and `info` is not, if a query failed. */
	| { readonly type: 'info'; readonly request: number; readonly info?: Info; readonly error?: string }
	| { readonly type: 'ended'; readonly sound: number; readonly reason: 'completed' | 'stopped' | 'rejected';
		readonly message?: string }
	| { readonly type: 'warning'; readonly message: string }
	| { readonly type: 'fatal'; readonly message: string };
