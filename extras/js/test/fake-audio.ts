// Stand-ins for the few browser objects the binding uses, so that the real page
// code, worklet script, and wasm run in Node. Rendering happens when a test
// asks for it, and messages are delivered as structured clones.

import { readFile } from 'node:fs/promises';

interface Port {
	onmessage: ((event: { readonly data: unknown }) => void) | null;
	postMessage(message: unknown, transfer?: Transferable[]): void;
}

interface Processor {
	readonly port: Port;
	process(inputs: Float32Array[][], outputs: Float32Array[][]): boolean;
}

type ProcessorType = new () => Processor;

let processorType: ProcessorType | undefined;
/** The port the processor under construction takes. */
let nextPort: Port | undefined;

function deliver(to: Port, message: unknown, transfer: Transferable[] = []): void {
	const data: unknown = structuredClone(message, { transfer });
	queueMicrotask(() => to.onmessage?.({ data }));
}

function portPair(): [Port, Port] {
	const first: Port = { onmessage: null, postMessage: (message, transfer) => deliver(second, message, transfer) };
	const second: Port = { onmessage: null, postMessage: (message, transfer) => deliver(first, message, transfer) };
	return [first, second];
}

class FakeWorkletNode {
	readonly port: Port;
	onprocessorerror: (() => void) | null = null;
	readonly processor: Processor;
	connected = false;

	constructor(context: FakeContext) {
		const [page, worklet] = portPair();
		this.port = page;
		if (!processorType) throw new Error('no processor is registered');
		nextPort = worklet;
		this.processor = new processorType();
		context.nodes.push(this);
	}

	connect(): void {
		this.connected = true;
	}

	disconnect(): void {
		this.connected = false;
	}
}

const globals = globalThis as unknown as Record<string, unknown>;
globals['AudioWorkletProcessor'] = class {
	readonly port = nextPort;
};
globals['registerProcessor'] = (_name: string, type: ProcessorType) => {
	processorType = type;
};
globals['AudioWorkletNode'] = FakeWorkletNode;

// Node's `fetch` does not read files.
globals['fetch'] = async (url: URL) => {
	try {
		const bytes = await readFile(url);
		return { ok: true, status: 200, arrayBuffer: async () => new Uint8Array(bytes).buffer };
	} catch {
		return { ok: false, status: 404 };
	}
};

/** Lets the messages in flight, and what they cause, arrive. */
export function settle(): Promise<void> {
	return new Promise((resolve) => setImmediate(resolve));
}

export class FakeContext {
	readonly nodes: FakeWorkletNode[] = [];
	readonly sampleRate: number;
	readonly quantumFrames: number;
	/** The frames rendered so far. */
	frame = 0;
	/** Set to make loading the worklet fail. */
	moduleError: Error | undefined;

	constructor({ sampleRate = 48000, quantumFrames = 128 } = {}) {
		this.sampleRate = sampleRate;
		this.quantumFrames = quantumFrames;
		globals['sampleRate'] = sampleRate;
		globals['currentFrame'] = 0;
	}

	get currentTime(): number {
		return this.frame / this.sampleRate;
	}

	readonly audioWorklet = {
		addModule: async (url: URL): Promise<void> => {
			if (this.moduleError) throw this.moduleError;
			await import(url.href);
		},
	};

	createGain() {
		return { gain: { value: 1 }, connect() {}, disconnect() {} };
	}

	asAudioContext(): AudioContext {
		return this as unknown as AudioContext;
	}

	/** Renders at least `seconds` of the newest synth's output. */
	async render(seconds: number): Promise<Float32Array> {
		const node = this.nodes.at(-1);
		if (!node) throw new Error('there is no synth');
		globals['sampleRate'] = this.sampleRate;
		globals['currentFrame'] = this.frame;
		const quanta = Math.ceil((seconds * this.sampleRate) / this.quantumFrames);
		const output = new Float32Array(quanta * this.quantumFrames);
		await settle();
		for (let i = 0; i < quanta; ++i) {
			const block = output.subarray(i * this.quantumFrames, (i + 1) * this.quantumFrames);
			globals['currentFrame'] = this.frame;
			node.processor.process([], [[block]]);
			this.frame += this.quantumFrames;
			globals['currentFrame'] = this.frame;
			// Ends of sounds reach the page between render quanta.
			await settle();
		}
		return output;
	}
}
