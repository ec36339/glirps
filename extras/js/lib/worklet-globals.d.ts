// What an audio worklet provides. TypeScript's libraries do not declare it.

interface WorkletPort {
	onmessage: ((event: { readonly data: unknown }) => void) | null;
	postMessage(message: unknown): void;
}

declare class AudioWorkletProcessor {
	readonly port: WorkletPort;
}

declare const sampleRate: number;

declare function registerProcessor(name: string, processor: new () => AudioWorkletProcessor): void;
