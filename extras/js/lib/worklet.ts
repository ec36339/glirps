// The audio thread's side of the binding. The whole engine runs here, so
// control and rendering never overlap.

import createEngineModule, { type EngineModule } from './glirps-engine.mjs';
import {
	engineFull,
	processorName,
	synthQueries,
	type ControlImage,
	type FromWorklet,
	type Info,
	type SoundCommand,
	type Stats,
	type ToWorklet,
} from './protocol.js';

/** The frames the engine renders at a time. */
const subBlockFrames = 64;

/** The frames of a render quantum when no output says how many. */
const defaultQuantumFrames = 128;

/** A command waiting for its time. */
interface Scheduled {
	/**
	 * The context time in frames. The command takes effect at the first frame
	 * at or after it that the engine allows, which depends on the synth's
	 * control alignment and on the sound: see `Engine::startFrame` and
	 * `Engine::callFrame`.
	 */
	readonly frame: number;
	readonly command: SoundCommand;
	/** The context frame of the sub-block before which the command runs, once known. */
	run?: number;
}

/** Counted in place, so that rendering does not allocate for it. */
type Counts = { -readonly [Key in keyof Stats]: Stats[Key] };

const noStats = (): Counts => ({ peak: 0, nonFinite: 0, rejected: 0, late: 0, skipped: 0 });

class GlirpsProcessor extends AudioWorkletProcessor {
	#engine: EngineModule | undefined;
	#closed = false;
	/** The page's sound ids and the engine's tokens, both ways. */
	readonly #tokens = new Map<number, number>();
	readonly #sounds = new Map<number, number>();
	/** The mono output buses, which the engine renders interleaved by frame. */
	#buses = 1;
	/** The last sub-block, interleaved, and how many of its frames have been output. */
	#block = new Float32Array(subBlockFrames);
	#blockOffset = subBlockFrames;
	/** Ordered by frame, and then by arrival. */
	#queue: Scheduled[] = [];
	/** The sounds whose start waits in the queue, while `#runQueue` looks through it. */
	readonly #waitingStarts = new Set<number>();
	/**
	 * The context frame of the engine's first frame, which the engine counts
	 * its frames and its global grid from, once it has rendered. It moves by
	 * the frames that the context skips without the engine rendering them, so
	 * that engine frame `n` is always context frame `#origin + n`.
	 */
	#origin: number | undefined;
	/** The frames the engine has rendered. */
	#rendered = 0;
	/** Disposed programs that a waiting start still needs. */
	readonly #disposing = new Set<number>();
	#stats = noStats();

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
		if (!engine) return true;
		const buses = this.#buses;
		// A browser may give an output no channels, for example while it is
		// not connected. The engine renders all the same, so that it keeps time
		// and the other outputs are heard.
		let length = defaultQuantumFrames;
		for (const channels of outputs) {
			const lead = channels[0];
			if (lead) {
				length = lead.length;
				break;
			}
		}
		try {
			// A render quantum need not be a whole number of sub-blocks, so
			// what is left of one is kept for the next call.
			let written = 0;
			while (written < length) {
				if (this.#blockOffset === subBlockFrames) {
					// The sub-block rendered now is heard from here on.
					const boundary = currentFrame + written;
					if (this.#origin === undefined) this.#origin = boundary;
					else this.#keepTime(boundary);
					this.#runQueue(engine, boundary);
					this.#renderSubBlock(engine);
				}
				const count = Math.min(length - written, subBlockFrames - this.#blockOffset);
				// Each output is one bus, and holds the same signal in every channel.
				for (let bus = 0; bus < buses; ++bus) {
					const channels = outputs[bus];
					const lead = channels?.[0];
					if (!channels || !lead) continue;
					for (let k = 0; k < count; ++k) {
						lead[written + k] = this.#block[(this.#blockOffset + k) * buses + bus] as number;
					}
					for (const channel of channels) {
						if (channel !== lead) channel.set(lead.subarray(written, written + count), written);
					}
				}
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
		this.#block.set(engine.HEAPF32.subarray(start, start + subBlockFrames * this.#buses));
		this.#blockOffset = 0;
		this.#rendered += subBlockFrames;
		for (const sample of this.#block) {
			if (Number.isFinite(sample)) this.#stats.peak = Math.max(this.#stats.peak, Math.abs(sample));
			else ++this.#stats.nonFinite;
		}
		for (let token = engine._gjs_take_ended(); token !== 0; token = engine._gjs_take_ended()) {
			this.#end(token, 'completed');
		}
	}

	/**
	 * Keeps the engine's frames on the context's, when the sub-block at
	 * context frame `boundary` is next. A browser may advance its frames
	 * without calling `process`, for example around a dropout, or call it
	 * twice for the same frames. The engine has not rendered those frames, or
	 * has rendered them twice, so without this, starts, which carry an engine
	 * time, would part from the calls that the worklet makes when they are
	 * due, for the life of the synth.
	 */
	#keepTime(boundary: number): void {
		const origin = this.#origin as number;
		const drift = boundary - origin - this.#rendered;
		if (drift === 0) return;
		this.#stats.skipped += drift;
		this.#origin = origin + drift;
		// A known run frame is the origin plus an engine frame, so it moves too.
		for (const entry of this.#queue) {
			if (entry.run !== undefined) entry.run += drift;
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
				this.#disposing.add(message.program);
				this.#disposeUnused(engine);
				break;
			case 'gritScale':
				engine._gjs_set_grit_scale(message.scale);
				break;
			case 'stats':
				this.#post({ type: 'stats', request: message.request, stats: this.#stats });
				this.#stats = noStats();
				break;
			case 'info':
				this.#post(this.#info(engine, message.request));
				break;
			default:
				if (!this.#schedule(engine, message)) this.#run(engine, message);
		}
	}

	/**
	 * Holds back a command that is for later, or whose sound has yet to start.
	 * Returns true if it dealt with the command.
	 */
	#schedule(engine: EngineModule, command: SoundCommand): boolean {
		const isStartOfSound = (entry: Scheduled) =>
			entry.command.type === 'start' && entry.command.sound === command.sound;
		// An immediate stop cancels whatever is still to come.
		if (command.type === 'stop' && command.at === undefined) {
			const cancelsStart = this.#queue.some(isStartOfSound);
			this.#cancel(command.sound);
			if (!cancelsStart) return false;
			this.#post({ type: 'ended', sound: command.sound, reason: 'stopped' });
			this.#disposeUnused(engine);
			return true;
		}
		const start = command.type === 'start' ? undefined : this.#queue.find(isStartOfSound);
		let frame: number;
		if (command.at !== undefined) {
			frame = Math.round(command.at * sampleRate);
			if (frame < currentFrame) ++this.#stats.late;
			// Nothing can happen to a sound before it starts.
			if (start) frame = Math.max(frame, start.frame);
		} else if (start) {
			frame = start.frame;
		} else {
			return false;
		}
		let i = this.#queue.length;
		while (i > 0 && (this.#queue[i - 1] as Scheduled).frame > frame) --i;
		this.#queue.splice(i, 0, { frame, command });
		return true;
	}

	/** The context frame of the sub-block that holds `frame`. */
	static #subBlockOf(origin: number, frame: number): number {
		return origin + Math.floor(Math.max(frame - origin, 0) / subBlockFrames) * subBlockFrames;
	}

	/**
	 * The context frame of the sub-block that holds the frame at which the
	 * engine makes the command, which is at or after its own. The engine makes
	 * a command at the first frame it allows from the time it is run, so a
	 * command run before this sub-block is rendered is made at that frame,
	 * not later. Undefined while the command waits for its sound's start.
	 */
	#runFrame(engine: EngineModule, origin: number, entry: Scheduled): number | undefined {
		if (entry.run !== undefined) return entry.run;
		const { command } = entry;
		const at = Math.max(entry.frame - origin, 0);
		let due: number;
		if (command.type === 'start') {
			due = engine._gjs_start_frame(command.program, at, command.immediate ? 1 : 0);
		} else {
			if (this.#waitingStarts.has(command.sound)) return undefined;
			const token = this.#tokens.get(command.sound);
			// The sound has ended, so the command does nothing and can run now.
			if (token === undefined) return origin;
			due = engine._gjs_call_frame(token, command.type === 'stop' ? 1 : 0, at);
		}
		// The sound's grid is fixed, so the frame stays the same.
		entry.run = GlirpsProcessor.#subBlockOf(origin, origin + Math.max(due, 0));
		return entry.run;
	}

	/** Runs the commands that are due before the sub-block at `boundary` is rendered. */
	#runQueue(engine: EngineModule, boundary: number): void {
		const origin = this.#origin ?? boundary;
		// Different sounds have different grids, so a command can be due while
		// one before it is not. The commands of one sound are due in order.
		for (let i = 0; i < this.#queue.length;) {
			const entry = this.#queue[i] as Scheduled;
			// No command is made before its own frame, and the rest are later.
			if (GlirpsProcessor.#subBlockOf(origin, entry.frame) > boundary) break;
			const run = this.#runFrame(engine, origin, entry);
			if (run === undefined || run > boundary) {
				if (entry.command.type === 'start') this.#waitingStarts.add(entry.command.sound);
				++i;
				continue;
			}
			this.#queue.splice(i, 1);
			this.#run(engine, entry.command, entry.frame - origin);
			if (entry.command.type === 'start') this.#disposeUnused(engine);
			// A stop cancels the commands of its sound, so look again from the start.
			this.#waitingStarts.clear();
			i = 0;
		}
		this.#waitingStarts.clear();
	}

	#cancel(sound: number): void {
		this.#queue = this.#queue.filter((entry) => entry.command.sound !== sound);
	}

	#disposeUnused(engine: EngineModule): void {
		for (const program of this.#disposing) {
			const needed = this.#queue.some(({ command }) => command.type === 'start' && command.program === program);
			if (!needed) {
				this.#disposing.delete(program);
				this.#expect(engine._gjs_dispose_program(program), 'dispose');
			}
		}
	}

	/** Runs the command, for engine frame `at`, or for now if it is 0. */
	#run(engine: EngineModule, command: SoundCommand, at = 0): void {
		if (command.type === 'start') {
			this.#start(engine, command, at);
			return;
		}
		// The sound may have ended while the command was on its way.
		const token = this.#tokens.get(command.sound);
		if (token === undefined) return;
		switch (command.type) {
			case 'updateControls':
			case 'resetControls':
				this.#expect(engine._gjs_update_controls(token, this.#writeControls(engine, command.controls)),
					command.type);
				break;
			case 'setGate':
				this.#expect(engine._gjs_set_gate(token, command.on ? 1 : 0), 'setGate');
				break;
			case 'stop':
				this.#expect(engine._gjs_stop(token), 'stop');
				this.#end(token, 'stopped');
				break;
		}
	}

	/** Writes the image into the engine's memory and returns where it is. */
	#writeControls(engine: EngineModule, image: ControlImage): number {
		const address = engine._gjs_control_scratch();
		engine.HEAPF64.set(image, address >> 3);
		return address;
	}

	#start(engine: EngineModule, command: Extract<SoundCommand, { type: 'start' }>, at: number): void {
		const token = engine._gjs_start(command.program, command.seedLow, command.seedHigh, command.bus,
			command.sendBus, Math.max(at, 0), command.immediate ? 1 : 0, this.#writeControls(engine, command.controls));
		if (token > 0) {
			this.#tokens.set(command.sound, token);
			this.#sounds.set(token, command.sound);
			return;
		}
		this.#cancel(command.sound);
		++this.#stats.rejected;
		this.#post({ type: 'ended', sound: command.sound, reason: 'rejected',
			message: token === engineFull ? 'too many sounds are playing' : 'the engine refused the sound' });
	}

	async #init(message: Extract<ToWorklet, { type: 'init' }>): Promise<void> {
		const warn = (text: string) => this.#post({ type: 'warning', message: text });
		try {
			const engine = await createEngineModule({ wasmBinary: message.wasmBinary, print: warn, printErr: warn });
			if (engine._gjs_create(sampleRate, message.oversampling, message.buses, message.controlAlignment,
				message.outputStage) !== 0) {
				throw new Error(`the engine cannot run at ${sampleRate} Hz`);
			}
			this.#buses = message.buses;
			this.#block = new Float32Array(subBlockFrames * message.buses);
			this.#blockOffset = subBlockFrames;
			this.#engine = engine;
			this.#post({ type: 'reply', request: message.request, result: 0 });
		} catch (error) {
			this.#post({ type: 'reply', request: message.request, result: -1, error: describe(error) });
		}
	}

	#info(engine: EngineModule, request: number): FromWorklet {
		const info: Record<string, number> = {};
		for (const [name, key] of Object.entries(synthQueries)) {
			const value = engine._gjs_query(key);
			if (value < 0) return { type: 'info', request, error: `the engine could not answer ${name}` };
			info[name] = value;
		}
		return { type: 'info', request, info: info as Info };
	}

	#expect(result: number, what: string): void {
		if (result !== 0) this.#post({ type: 'warning', message: `${what} failed in the engine` });
	}

	#end(token: number, reason: 'completed' | 'stopped'): void {
		const sound = this.#sounds.get(token);
		if (sound === undefined) return;
		this.#sounds.delete(token);
		this.#tokens.delete(sound);
		this.#cancel(sound);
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
