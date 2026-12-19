// Stand-ins for the few browser objects the binding uses, so that the real page
// code, worklet script, and wasm run in Node. Rendering happens when a test
// asks for it, and messages are delivered as structured clones.

import assert from 'node:assert/strict';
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

interface NodeOptions {
	readonly numberOfInputs?: number;
	readonly numberOfOutputs?: number;
	readonly outputChannelCount?: readonly number[];
}

export interface FakeGain {
	readonly gain: { value: number };
	/** False after `disconnect`. */
	connected: boolean;
	connect(): void;
	disconnect(): void;
}

class FakeWorkletNode {
	readonly port: Port;
	onprocessorerror: (() => void) | null = null;
	readonly processor: Processor;
	connected = false;
	readonly numberOfInputs: number;
	readonly numberOfOutputs: number;
	/** The channels of each output. */
	readonly outputChannelCount: readonly number[];
	/** What each output is connected to, by output index. */
	readonly destinations: unknown[] = [];

	constructor(context: FakeContext, _name?: string, options: NodeOptions = {}) {
		// The defaults are those of the Web Audio API.
		this.numberOfInputs = options.numberOfInputs ?? 1;
		this.numberOfOutputs = options.numberOfOutputs ?? 1;
		this.outputChannelCount = options.outputChannelCount ?? Array<number>(this.numberOfOutputs).fill(1);
		assert.equal(this.outputChannelCount.length, this.numberOfOutputs);
		const [page, worklet] = portPair();
		this.port = page;
		if (!processorType) throw new Error('no processor is registered');
		nextPort = worklet;
		this.processor = new processorType();
		context.nodes.push(this);
	}

	connect(destination?: unknown, output = 0): void {
		assert.ok(Number.isInteger(output) && output >= 0 && output < this.numberOfOutputs, 'no such output');
		this.destinations[output] = destination;
		this.connected = true;
	}

	disconnect(): void {
		this.destinations.length = 0;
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

	createGain(): FakeGain {
		const gain: FakeGain = {
			gain: { value: 1 },
			connected: true,
			connect() {},
			disconnect() {
				gain.connected = false;
			},
		};
		return gain;
	}

	/**
	 * Advances the context by `frames` without rendering them, as a browser may
	 * around a dropout. A negative count goes back, so that frames are rendered
	 * twice.
	 */
	skip(frames: number): void {
		this.frame += frames;
	}

	asAudioContext(): AudioContext {
		return this as unknown as AudioContext;
	}

	/**
	 * Returns a function that makes the newest synth's processor render one
	 * quantum into `outputs`, and moves the context on by it. It does not let
	 * messages arrive, so a benchmark can time the processor alone.
	 */
	quantumRenderer(): (outputs: Float32Array[][]) => void {
		const node = this.nodes.at(-1);
		if (!node) throw new Error('there is no synth');
		globals['sampleRate'] = this.sampleRate;
		return (outputs) => {
			globals['currentFrame'] = this.frame;
			node.processor.process([], outputs);
			this.frame += this.quantumFrames;
		};
	}

	/** Renders at least `seconds` of the newest synth's first bus. */
	async render(seconds: number): Promise<Float32Array> {
		return (await this.renderBuses(seconds))[0] as Float32Array;
	}

	/**
	 * Renders at least `seconds` of the newest synth, and returns the samples of
	 * each of its outputs, one array per bus. An output with more channels than
	 * one has the same samples in every channel, which is checked. The outputs
	 * in `withoutChannels` get no channels, as a browser may give an output
	 * that is not connected; their samples stay 0.
	 */
	async renderBuses(seconds: number, withoutChannels: readonly number[] = []): Promise<Float32Array[]> {
		const node = this.nodes.at(-1);
		if (!node) throw new Error('there is no synth');
		globals['sampleRate'] = this.sampleRate;
		globals['currentFrame'] = this.frame;
		const quanta = Math.ceil((seconds * this.sampleRate) / this.quantumFrames);
		const frames = quanta * this.quantumFrames;
		const buses = Array.from({ length: node.numberOfOutputs }, () => new Float32Array(frames));
		// The channels after the first of an output, which only get compared.
		const extra = node.outputChannelCount.map((count) =>
			Array.from({ length: count - 1 }, () => new Float32Array(frames)));
		await settle();
		for (let i = 0; i < quanta; ++i) {
			const range = (samples: Float32Array) =>
				samples.subarray(i * this.quantumFrames, (i + 1) * this.quantumFrames);
			globals['currentFrame'] = this.frame;
			node.processor.process([], buses.map((bus, b) =>
				withoutChannels.includes(b) ? [] : [range(bus), ...(extra[b] ?? []).map(range)]));
			this.frame += this.quantumFrames;
			globals['currentFrame'] = this.frame;
			// Ends of sounds reach the page between render quanta.
			await settle();
		}
		buses.forEach((bus, b) => {
			for (const channel of extra[b] ?? []) assert.deepEqual(channel, bus, `the channels of bus ${b} differ`);
		});
		return buses;
	}
}
