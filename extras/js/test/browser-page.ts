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

/**
 * Suspending one context pauses its synth, with the calls waiting for their
 * time, and leaves the synth of another context playing.
 */
async function checkSuspend(other: AudioContext): Promise<void> {
	const context = new AudioContext();
	await context.resume();
	// Without the output stage, whose filters ring on after a sound, silence is exact.
	const [synth, otherSynth] = await Promise.all([Synth.create(context, { outputStage: 'none' }), Synth.create(other)]);
	const analyser = context.createAnalyser();
	synth.output.connect(analyser);
	analyser.connect(context.destination);
	// A browser need not run a synth whose output leads nowhere.
	otherSynth.output.connect(other.destination);
	const program = await synth.loadProgram({ gate: { releaseSubtick: 160 }, voices: [{}] });
	const sound = synth.start(program, { at: context.currentTime + 0.4 });
	await wait(100);
	await context.suspend();
	const frozen = context.currentTime;
	const elsewhere = otherSynth.start(await otherSynth.loadProgram({ gate: { releaseSubtick: 160 }, voices: [{}] }));
	check(reasonOf(await ended(elsewhere)) === 'completed', 'another context plays while one is suspended');
	await wait(600);
	check(context.currentTime === frozen && sound.result === undefined,
		'a suspended context keeps its time, and a waiting sound its place');
	await context.resume();
	check((await peakDuring(analyser, 150)) === 0, 'after resuming, the sound still waits for its time');
	check((await peakDuring(analyser, 350)) > 0.02, 'and then it is audible');
	check(reasonOf(await ended(sound)) === 'completed', 'and completes');
	synth.close();
	otherSynth.close();
	await context.close();
}

/**
 * A sound on a bus that a `StereoPannerNode` pans hard left is heard on the
 * left channel only, which shows that the node's outputs reach the page as
 * separate mono buses.
 */
async function checkBuses(context: AudioContext): Promise<void> {
	const synth = await Synth.create(context, { buses: 2 });
	check(synth.busCount === 2 && synth.output === synth.bus(0) && synth.bus(1) !== synth.bus(0),
		'a synth with two buses');
	const panner = context.createStereoPanner();
	panner.pan.value = -1;
	synth.bus(1).connect(panner);
	const splitter = context.createChannelSplitter(2);
	panner.connect(splitter);
	const [left, right] = [context.createAnalyser(), context.createAnalyser()];
	splitter.connect(left, 0);
	splitter.connect(right, 1);
	left.connect(context.destination);
	right.connect(context.destination);
	// Bus 0 leads nowhere, and carries nothing.
	const program = await synth.loadProgram({ gate: 'held', voices: [{ waveform: 'sawtooth' }] });
	const sound = synth.start(program, { bus: 1 });
	await wait(150);
	const [leftPeak, rightPeak] = await Promise.all([peakDuring(left, 250), peakDuring(right, 250)]);
	check(leftPeak > 0.02, `a sound on bus 1, panned left, is heard on the left (${leftPeak.toFixed(3)})`);
	check(rightPeak === 0, `and not on the right (${rightPeak})`);
	sound.stop();
	check(reasonOf(await ended(sound)) === 'stopped', 'it stops');
	synth.close();
}

async function run(): Promise<void> {
	const context = new AudioContext();
	await context.resume();
	// Without the output stage, whose filters ring on after a sound, silence is exact.
	const synth = await Synth.create(context, { outputStage: 'none' });
	const errors: string[] = [];
	synth.onError = (message) => errors.push(message);
	const analyser = context.createAnalyser();
	synth.output.connect(analyser);
	analyser.connect(context.destination);
	check(true, `created a synth at ${context.sampleRate} Hz`);

	const timed = await synth.loadProgram({ gate: { releaseSubtick: 400 }, voices: [{}] });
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
	// A program that uses tables, the filter, and the fastest updates.
	const swept = await synth.loadProgram({
		gate: 'held',
		grit: { tickMultiplier: 16 },
		filter: {
			resonanceQ: 4,
			tables: { cutoff: { values: [300, 3000], intervalSubticks: 160, mode: 'linear', loop: true } },
		},
		voices: [{ waveform: 'sawtooth', tables: { arpeggio: { values: [0, 7], intervalSubticks: 8, loop: true } } }],
	});
	synth.setGritScale(0);
	// Until the analyser holds no more of the sounds before.
	await wait(150);
	await synth.debugStats();
	const at = context.currentTime + 0.5;
	const fourth = synth.start(swept, { at, controls: { gainMultiplier: 0.8 } });
	fourth.stop({ at: at + 0.4 });
	check((await peakDuring(analyser, 300)) === 0, 'a scheduled sound waits for its time');
	await wait(300);
	check((await peakDuring(analyser, 100)) > 0.02, 'then it is audible');
	fourth.updateControls({ pitchCents: 700 });
	check(reasonOf(await ended(fourth)) === 'stopped', 'it stops at its time');
	const late = context.currentTime - (at + 0.4);
	// A stop runs at the next base tick, in the engine's block that holds it, which
	// can start before its time, and its end can arrive before the context's clock
	// has moved on.
	check(late >= -128 / context.sampleRate && late < 0.2, `${(1000 * late).toFixed(1)} ms of audio time after it`);
	const stats = await synth.debugStats();
	check(stats.peak > 0.02 && stats.nonFinite === 0 && stats.rejected === 0 && stats.late === 0,
		`the engine's statistics: ${JSON.stringify(stats)}`);
	check(errors.length === 0, `no errors were reported ${errors.join('; ')}`);
	synth.close();

	await checkSuspend(context);
	await checkBuses(context);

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
