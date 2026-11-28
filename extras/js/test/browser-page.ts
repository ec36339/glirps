// The binding in a real browser and its audio worklet. `tools/browser-test.mjs`
// reads the report.

import { Synth, SynthError, type EndResult, type SoundInstance } from '../lib/glirps.js';

const lines: string[] = [];
let passed = true;

function check(ok: boolean, what: string): void {
	lines.push(`${ok ? 'PASS' : 'FAIL'}  ${what}`);
	passed &&= ok;
}

const wait = (ms: number) => new Promise((resolve) => setTimeout(resolve, ms));

function ended(sound: SoundInstance): Promise<EndResult | 'no end'> {
	return Promise.race([sound.done, wait(5000).then(() => 'no end' as const)]);
}

const reasonOf = (result: EndResult | 'no end') => (result === 'no end' ? result : result.reason);

/** The highest level the analyser sees during `ms`. */
async function peakDuring(analyser: AnalyserNode, ms: number): Promise<number> {
	const samples = new Float32Array(analyser.fftSize);
	let peak = 0;
	const end = performance.now() + ms;
	while (performance.now() < end) {
		await wait(10);
		analyser.getFloatTimeDomainData(samples);
		for (const sample of samples) peak = Math.max(peak, Math.abs(sample));
	}
	return peak;
}

async function run(): Promise<void> {
	const context = new AudioContext();
	await context.resume();
	const synth = await Synth.create(context);
	const errors: string[] = [];
	synth.onError = (message) => errors.push(message);
	const analyser = context.createAnalyser();
	synth.output.connect(analyser);
	analyser.connect(context.destination);
	check(true, `created a synth at ${context.sampleRate} Hz`);

	const timed = await synth.loadProgram({ gate: { releaseTick: 25 }, voices: [{}] });
	const started = context.currentTime;
	const first = synth.start(timed);
	check((await peakDuring(analyser, 250)) > 0.02, 'a sound is audible');
	check(reasonOf(await ended(first)) === 'completed', 'a timed sound completes');
	const took = context.currentTime - started;
	check(took > 0.45 && took < 1.5, `it took ${took.toFixed(2)} s of audio time for a gate of 0.5 s`);
	await wait(100);
	check((await peakDuring(analyser, 100)) === 0, 'then it is silent');

	const held = await synth.loadProgram({ gate: 'held', voices: [{ waveform: 'noise' }] });
	const second = synth.start(held, { seed: 1n });
	await wait(200);
	check(second.result === undefined, 'a held sound keeps playing');
	second.setGate(false);
	check(reasonOf(await ended(second)) === 'completed', 'it completes after its gate closes');
	const third = synth.start(held);
	third.stop();
	check(reasonOf(await ended(third)) === 'stopped', 'a sound can be stopped');
	check(errors.length === 0, `no errors were reported ${errors.join('; ')}`);
	synth.close();

	const wasm = await (await fetch(new URL('../lib/glirps-engine.wasm', import.meta.url))).arrayBuffer();
	(await Synth.create(context, { wasm, oversampling: 16 })).close();
	check(true, 'a second synth starts, from a buffer');
	const mismatch = await Synth.create(context, { wasm: wasm.slice(0, 8) }).catch((error: unknown) => error);
	check(mismatch instanceof SynthError && mismatch.code === 'wasmMismatch', 'other wasm is refused');
	await context.close();
}

try {
	await run();
} catch (error) {
	check(false, error instanceof Error ? `${error.message} ${String(error.cause ?? '')}` : String(error));
}
(globalThis as unknown as { testReport: unknown }).testReport = { passed, lines };
