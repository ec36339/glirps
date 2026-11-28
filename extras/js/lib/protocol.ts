// The messages between the page (`synth.ts`) and the audio worklet
// (`worklet.ts`).

export const processorName = 'glirps';

/** The engine's result for a program or sound that has no free slot. */
export const engineFull = -2;

export type ToWorklet =
	| { readonly type: 'init'; readonly request: number; readonly wasmBinary: ArrayBuffer;
		readonly oversampling: number }
	| { readonly type: 'load'; readonly request: number; readonly program: Float64Array }
	| { readonly type: 'dispose'; readonly program: number }
	| { readonly type: 'start'; readonly sound: number; readonly program: number; readonly seedLow: number;
		readonly seedHigh: number }
	| { readonly type: 'setGate'; readonly sound: number; readonly on: boolean }
	| { readonly type: 'stop'; readonly sound: number }
	| { readonly type: 'close' };

export type FromWorklet =
	/** `error` is set if the request failed outright. */
	| { readonly type: 'reply'; readonly request: number; readonly result: number; readonly error?: string }
	| { readonly type: 'ended'; readonly sound: number; readonly reason: 'completed' | 'stopped' | 'rejected';
		readonly message?: string }
	| { readonly type: 'warning'; readonly message: string }
	| { readonly type: 'fatal'; readonly message: string };
