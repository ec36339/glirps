// What an audio worklet provides. TypeScript's libraries do not declare it.

interface WorkletPort {
	onmessage: ((event: { readonly data: unknown }) => void) | null;
	postMessage(message: unknown): void;
}

declare class AudioWorkletProcessor {
	readonly port: WorkletPort;
}

declare const sampleRate: number;
/** The context time, in frames, of the first frame of the coming quantum. */
declare const currentFrame: number;

declare function registerProcessor(name: string, processor: new () => AudioWorkletProcessor): void;
