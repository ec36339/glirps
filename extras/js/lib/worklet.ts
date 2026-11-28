// The audio thread's side of the binding. The whole engine runs here, so
// control and rendering never overlap.

import createEngineModule, { type EngineModule } from './glirps-engine.mjs';
import { engineFull, processorName, type FromWorklet, type ToWorklet } from './protocol.js';

/** The frames the engine renders at a time. */
const subBlockFrames = 64;

class GlirpsProcessor extends AudioWorkletProcessor {
	#engine: EngineModule | undefined;
	#closed = false;
	/** The page's sound ids and the engine's tokens, both ways. */
	readonly #tokens = new Map<number, number>();
	readonly #sounds = new Map<number, number>();
	/** The last sub-block, and how much of it has been output. */
	readonly #block = new Float32Array(subBlockFrames);
	#blockOffset = subBlockFrames;

	constructor() {
		super();
		// Messages arrive between `process` calls, on this same thread.
		this.port.onmessage = ({ data }) => {
			this.#receive(data as ToWorklet).catch((error: unknown) => this.#fail(error));
		};
	}

	process(_inputs: Float32Array[][], outputs: Float32Array[][]): boolean {
		if (this.#closed) return false;
		const engine = this.#engine;
		const channels = outputs[0];
		const first = channels?.[0];
		if (!engine || !channels || !first) return true;
		try {
			// A render quantum need not be a whole number of sub-blocks, so
			// what is left of one is kept for the next call.
			let written = 0;
			while (written < first.length) {
				if (this.#blockOffset === subBlockFrames) this.#renderSubBlock(engine);
				const count = Math.min(first.length - written, subBlockFrames - this.#blockOffset);
				const samples = this.#block.subarray(this.#blockOffset, this.#blockOffset + count);
				for (const channel of channels) channel.set(samples, written);
				this.#blockOffset += count;
				written += count;
			}
		} catch (error) {
			this.#fail(error);
		}
		return true;
	}

	#renderSubBlock(engine: EngineModule): void {
		const start = engine._gjs_render() >> 2;
		// The heap views are read anew, as memory growth replaces them.
		this.#block.set(engine.HEAPF32.subarray(start, start + subBlockFrames));
		this.#blockOffset = 0;
		for (let token = engine._gjs_take_ended(); token !== 0; token = engine._gjs_take_ended()) {
			this.#end(token, 'completed');
		}
	}

	async #receive(message: ToWorklet): Promise<void> {
		if (this.#closed) return;
		if (message.type === 'init') {
			await this.#init(message);
			return;
		}
		if (message.type === 'close') {
			this.#closed = true;
			this.#engine = undefined;
			return;
		}
		const engine = this.#engine;
		if (!engine) throw new Error('the engine has not started');
		switch (message.type) {
			case 'load': {
				engine.HEAPF64.set(message.program, engine._gjs_scratch() >> 3);
				this.#post({ type: 'reply', request: message.request,
					result: engine._gjs_load_program(message.program.length) });
				break;
			}
			case 'dispose':
				this.#expect(engine._gjs_dispose_program(message.program), 'dispose');
				break;
			case 'start': {
				const token = engine._gjs_start(message.program, message.seedLow, message.seedHigh);
				if (token > 0) {
					this.#tokens.set(message.sound, token);
					this.#sounds.set(token, message.sound);
				} else {
					this.#post({ type: 'ended', sound: message.sound, reason: 'rejected',
						message: token === engineFull ? 'too many sounds are playing' : 'the engine refused the sound' });
				}
				break;
			}
			case 'setGate':
			case 'stop': {
				// The sound may have ended while the message was on its way.
				const token = this.#tokens.get(message.sound);
				if (token === undefined) break;
				if (message.type === 'setGate') {
					this.#expect(engine._gjs_set_gate(token, message.on ? 1 : 0), 'setGate');
				} else {
					this.#expect(engine._gjs_stop(token), 'stop');
					this.#end(token, 'stopped');
				}
				break;
			}
		}
	}

	async #init(message: Extract<ToWorklet, { type: 'init' }>): Promise<void> {
		const warn = (text: string) => this.#post({ type: 'warning', message: text });
		try {
			const engine = await createEngineModule({ wasmBinary: message.wasmBinary, print: warn, printErr: warn });
			if (engine._gjs_create(sampleRate, message.oversampling) !== 0) {
				throw new Error(`the engine cannot run at ${sampleRate} Hz`);
			}
			this.#engine = engine;
			this.#post({ type: 'reply', request: message.request, result: 0 });
		} catch (error) {
			this.#post({ type: 'reply', request: message.request, result: -1, error: describe(error) });
		}
	}

	#expect(result: number, what: string): void {
		if (result !== 0) this.#post({ type: 'warning', message: `${what} failed in the engine` });
	}

	#end(token: number, reason: 'completed' | 'stopped'): void {
		const sound = this.#sounds.get(token);
		if (sound === undefined) return;
		this.#sounds.delete(token);
		this.#tokens.delete(sound);
		this.#post({ type: 'ended', sound, reason });
	}

	#fail(error: unknown): void {
		this.#closed = true;
		this.#engine = undefined;
		this.#post({ type: 'fatal', message: describe(error) });
	}

	#post(message: FromWorklet): void {
		this.port.postMessage(message);
	}
}

function describe(error: unknown): string {
	return error instanceof Error ? error.message : String(error);
}

registerProcessor(processorName, GlirpsProcessor);
