// Benchmarks of glirps-js: how long the real worklet script and wasm take to
// render a quantum of 128 frames. A standalone program, not a test; see
// docs/benchmarks.md.
//
//   node out/build/wasm/test/benchmark.js [--filter=<regex>] [--repetitions=<n>]
//        [--min-time=<seconds>] [--out=<file.json>] [--quick]
//
// The engine's `render` does the control side and the render of each sub-block
// of 64 frames, so a quantum's time is both. The scenarios follow those of the
// C++ benchmarks in benchmarks/Scenarios.hpp, so that the numbers can be read
// side by side, with the oversampling that glirps-js has by default.

import { execFileSync } from 'node:child_process';
import { mkdirSync, readdirSync, readFileSync, writeFileSync } from 'node:fs';
import os from 'node:os';
import { dirname, join } from 'node:path';
import { fileURLToPath } from 'node:url';

import { FakeContext, settle } from './fake-audio.js';
import { Synth, type OutputStage, type SoundProgram, type Voice } from '../lib/glirps.js';

const quantumFrames = 128;
const subBlockFrames = 64;

// The programs. Each is the program of the C++ benchmark of the same name: the
// golden case of that feature, with a held gate so that it sustains.

/** What the golden programs share: the pitch with its scale, and one voice. */
function basePitch(): Pick<SoundProgram, 'formatVersion' | 'basePitch' | 'scale' | 'gate'> {
	return {
		formatVersion: 4,
		basePitch: { semitone: 45, cents: 7 },
		// Seeded pitch variation, so different seeds sound different.
		scale: [0, 2, 3, 5, 7, 8, 10],
		gate: 'held',
	};
}

/** The voice of `makeBaseVoice` in the golden programs. */
function baseVoice(waveform: NonNullable<Voice['waveform']>): Voice {
	return {
		waveform,
		pulseWidth: 0.3,
		envelope: { attackSeconds: 0.01, decaySeconds: 0.05, sustainLevel: 0.6, releaseSeconds: 0.08 },
	};
}

/** `ticks` effective ticks of 16 subticks, as the C++ row tables space their values. */
const every = (ticks: number) => ({ intervalSubticks: 16 * ticks, loop: true as const });

/** The voice tables of `addVoiceTables`: five row tables that loop from the first row. */
const voiceTables = {
	waveform: { values: ['pulse', 'sawtooth'], ...every(4) },
	// The second value is random, from 2 to 5.
	arpeggio: { values: [0, [2, 5], 7], ...every(2) },
	pitchSlide: { values: [15], ...every(1) },
	pulseWidth: { values: [0.1, 0.5, 0.8], ...every(3) },
	gain: { values: [1, 0.4], ...every(5) },
	gate: { values: [true, true, true, false], ...every(2) },
} as const satisfies NonNullable<Voice['tables']>;

/** The LFOs of `addLfos`. */
const voiceLfos = {
	pitchOffset: { shape: 'sine', hz: 5.5, depth: 0.3, delaySubticks: 16, fadeInSubticks: 32 },
	pulseWidth: { shape: 'triangle', hz: 2, depth: 0.2 },
	gain: { shape: 'square', hz: 4, depth: 0.4, phase: 0.5 },
} as const satisfies NonNullable<Voice['lfos']>;

/** The filter of `addFilter`: a lowpass at 1200 Hz with a Q of 4. */
const lowpass = { modes: ['lowpass'], cutoffHz: 1200, resonanceQ: 4 } as const;

const pulse: SoundProgram = { ...basePitch(), voices: [baseVoice('pulse')] };
const noise: SoundProgram = { ...basePitch(), voices: [baseVoice('noise')] };
const lowpassProgram: SoundProgram = { ...basePitch(), filter: lowpass, voices: [baseVoice('sawtooth')] };
const saturationProgram: SoundProgram = { ...lowpassProgram, filter: { ...lowpass, saturation: 0.5 } };

// As `buildFourVoices`: four voices through a lowpass filter whose cutoff
// follows a table and a random LFO, with voice tables on the first voice and
// LFOs on the second. Nothing differs from the C++ program in what is played.
// The pitch slide of the first voice adds 15 cents each tick for as long as the
// sound plays, as it does there.
const fourVoices: SoundProgram = {
	...basePitch(),
	filter: {
		...lowpass,
		tables: { cutoff: { values: [500, 2000, 6000], ...every(4) } },
		lfos: { cutoff: { shape: 'random', hz: 8, depth: 1.5 } },
	},
	voices: [
		{ ...baseVoice('pulse'), tables: voiceTables },
		{ ...baseVoice('sawtooth'), lfos: voiceLfos },
		baseVoice('triangle'),
		baseVoice('noise'),
	],
};

const programs = { pulse, noise, lowpass: lowpassProgram, saturation: saturationProgram, four_voices: fourVoices } as const;
type ProgramName = keyof typeof programs;

interface Scenario {
	readonly program: ProgramName;
	readonly sounds: number;
	readonly rate: number;
	readonly oversampling: number;
	readonly stage: OutputStage;
}

const scenarioName = ({ program, sounds, rate, oversampling, stage }: Scenario) =>
	`Engine/${program}/sounds:${sounds}/rate:${rate}/os:${oversampling}/stage:${stage}`;

const scenarios: readonly Scenario[] = (() => {
	const base = { program: 'four_voices', sounds: 1, rate: 48000, oversampling: 4, stage: 'c64' } as const satisfies Scenario;
	return [
		...(['pulse', 'noise', 'lowpass', 'saturation', 'four_voices'] as const).map((program) => ({ ...base, program })),
		{ ...base, sounds: 4 },
		{ ...base, sounds: 16 },
		{ ...base, sounds: 0 },
		{ ...base, oversampling: 1 },
		{ ...base, oversampling: 16 },
		{ ...base, rate: 44100 },
		{ ...base, rate: 96000 },
		{ ...base, stage: 'none' },
	];
})();

// Running.

interface Options {
	filter: RegExp | undefined;
	repetitions: number;
	minTime: number;
	warmUp: number;
	out: string | undefined;
}

function fail(message: string): never {
	console.error(`benchmark: ${message}`);
	process.exit(1);
}

function parseOptions(args: readonly string[]): Options {
	const options: Options = { filter: undefined, repetitions: 5, minTime: 0.5, warmUp: 0.5, out: undefined };
	let quick = false;
	const positive = (name: string, text: string, integer = false) => {
		const value = Number(text);
		if (text === '' || !Number.isFinite(value) || value <= 0 || (integer && !Number.isInteger(value))) {
			fail(`${name} needs a positive ${integer ? 'integer' : 'number'}, not '${text}'`);
		}
		return value;
	};
	for (const arg of args) {
		const [name = '', ...rest] = arg.split('=');
		const value = rest.join('=');
		switch (name) {
			case '--filter':
				try {
					options.filter = new RegExp(value);
				} catch {
					fail(`--filter is not a regular expression: ${value}`);
				}
				break;
			case '--repetitions': options.repetitions = positive(name, value, true); break;
			case '--min-time': options.minTime = positive(name, value); break;
			case '--out':
				if (value === '') fail('--out needs a file name');
				options.out = value;
				break;
			case '--quick': quick = rest.length === 0 ? true : fail('--quick takes no value'); break;
			default: fail(`unknown option ${arg}`);
		}
	}
	if (quick) Object.assign(options, { repetitions: 2, minTime: 0.05, warmUp: 0.05 });
	return options;
}

interface Result {
	readonly name: string;
	readonly median_us_per_quantum: number;
	readonly median_us_per_sub_block: number;
	readonly load_pct: number;
	readonly cv: number;
	readonly max_us_per_quantum: number;
	readonly repetitions: readonly number[];
}

const median = (values: readonly number[]) => {
	const sorted = [...values].sort((a, b) => a - b);
	const middle = sorted.length >> 1;
	return sorted.length % 2 === 1 ? (sorted[middle] as number) : ((sorted[middle - 1] as number) + (sorted[middle] as number)) / 2;
};

/** The standard deviation of the sample, as a fraction of the mean. */
function coefficientOfVariation(values: readonly number[]): number {
	if (values.length < 2) return 0;
	const mean = values.reduce((sum, value) => sum + value, 0) / values.length;
	const variance = values.reduce((sum, value) => sum + (value - mean) ** 2, 0) / (values.length - 1);
	return Math.sqrt(variance) / mean;
}

async function run(scenario: Scenario, options: Options): Promise<Result> {
	const context = new FakeContext({ sampleRate: scenario.rate, quantumFrames });
	const synth = await Synth.create(context.asAudioContext(), {
		oversampling: scenario.oversampling,
		outputStage: scenario.stage,
	});
	const warnings: string[] = [];
	synth.onError = (message) => warnings.push(message);
	const sounds = [];
	if (scenario.sounds > 0) {
		const program = await synth.loadProgram(programs[scenario.program]);
		// Held sounds that never end, each with a seed of its own.
		for (let seed = 0; seed < scenario.sounds; ++seed) sounds.push(synth.start(program, { seed }));
	}
	// Let the messages arrive, so that the timed loop handles none.
	await settle();
	await settle();

	const render = context.quantumRenderer();
	const output = [[new Float32Array(quantumFrames)]];
	const channel = output[0]?.[0] as Float32Array;

	// Times quanta for `seconds` of wall time, with one clock read each. The
	// time of a quantum is the time since the previous read, so it includes the
	// loop and the read, a few tens of nanoseconds. Returns the mean time of a
	// quantum in microseconds, and the longest.
	const timeQuanta = (seconds: number): { mean: number; max: number } => {
		const limit = seconds * 1000;
		let previous = performance.now();
		const start = previous;
		let longest = 0;
		let count = 0;
		for (;;) {
			render(output);
			const now = performance.now();
			const took = now - previous;
			if (took > longest) longest = took;
			previous = now;
			++count;
			if (now - start >= limit) return { mean: ((now - start) * 1000) / count, max: longest * 1000 };
		}
	};

	timeQuanta(options.warmUp);
	// A benchmark of silence would measure nothing: check that the sounds play.
	if (sounds.length > 0) {
		let peak = 0;
		for (let i = 0; i < 100; ++i) {
			render(output);
			for (const sample of channel) peak = Math.max(peak, Math.abs(sample));
		}
		if (!(peak > 0)) fail(`${scenarioName(scenario)} is silent`);
	}

	const means: number[] = [];
	let max = 0;
	for (let i = 0; i < options.repetitions; ++i) {
		const timed = timeQuanta(options.minTime);
		means.push(timed.mean);
		max = Math.max(max, timed.max);
	}

	// Messages that came meanwhile, such as an end of a sound, show a problem.
	await settle();
	for (const sound of sounds) {
		if (sound.result) fail(`${scenarioName(scenario)}: a sound ended: ${sound.result.reason} ${sound.result.message ?? ''}`);
	}
	if (warnings.length > 0) fail(`${scenarioName(scenario)}: ${warnings.join('; ')}`);
	synth.close();

	const perQuantum = median(means);
	return {
		name: scenarioName(scenario),
		median_us_per_quantum: perQuantum,
		median_us_per_sub_block: perQuantum / (quantumFrames / subBlockFrames),
		load_pct: (perQuantum / ((quantumFrames / scenario.rate) * 1e6)) * 100,
		cv: coefficientOfVariation(means),
		max_us_per_quantum: max,
		repetitions: means,
	};
}

// Reporting.

function git(...args: string[]): string | undefined {
	try {
		return execFileSync('git', args, {
			cwd: dirname(fileURLToPath(import.meta.url)),
			encoding: 'utf8',
			stdio: ['ignore', 'pipe', 'ignore'],
		}).trim();
	} catch {
		return undefined;
	}
}

function commit(): string {
	const head = git('rev-parse', '--short', 'HEAD');
	const changes = git('status', '--porcelain');
	if (!head || changes === undefined) return 'unknown';
	return changes === '' ? head : `${head}+dirty`;
}

/** The versions that the build recorded in the release package, if it was made. */
function buildInfo(): { version: string; emscripten: string } {
	const unknown = { version: 'unknown', emscripten: 'unknown' };
	try {
		const staging = join(dirname(fileURLToPath(import.meta.url)), '..', 'package', 'staging');
		const folder = readdirSync(staging)[0];
		if (!folder) return unknown;
		const info = JSON.parse(readFileSync(join(staging, folder, 'build.json'), 'utf8')) as Record<string, unknown>;
		return {
			version: typeof info['version'] === 'string' ? info['version'] : 'unknown',
			emscripten: typeof info['emscripten'] === 'string' ? info['emscripten'] : 'unknown',
		};
	} catch {
		return unknown;
	}
}

function printTable(results: readonly Result[]): void {
	const rows = [
		['Benchmark', 'us/quantum', 'us/sub-block', 'load %', 'CV %', 'max us'],
		...results.map((r) => [
			r.name,
			r.median_us_per_quantum.toFixed(2),
			r.median_us_per_sub_block.toFixed(2),
			r.load_pct.toFixed(3),
			(r.cv * 100).toFixed(1),
			r.max_us_per_quantum.toFixed(0),
		]),
	];
	const widths = (rows[0] as string[]).map((_, i) => Math.max(...rows.map((row) => (row[i] as string).length)));
	for (const row of rows) {
		console.log(row.map((cell, i) => (i === 0 ? cell.padEnd(widths[i] as number) : cell.padStart(widths[i] as number))).join('  '));
	}
}

async function main(): Promise<void> {
	const options = parseOptions(process.argv.slice(2));
	const selected = scenarios.filter((scenario) => options.filter?.test(scenarioName(scenario)) ?? true);
	if (selected.length === 0) fail('the filter matches no benchmark');
	const state = commit();
	const results: Result[] = [];
	for (const scenario of selected) results.push(await run(scenario, options));
	printTable(results);
	if (options.out !== undefined) {
		const info = buildInfo();
		const cpus = os.cpus();
		const report = {
			context: {
				date: new Date().toISOString(),
				commit: state,
				node: process.version,
				emscripten: info.emscripten,
				glirps_js: info.version,
				cpu: cpus[0]?.model.trim() ?? 'unknown',
				cpu_count: cpus.length,
				platform: `${process.platform} ${process.arch}`,
				os_release: os.release(),
				quantum_frames: quantumFrames,
				sub_block_frames: subBlockFrames,
				repetitions: options.repetitions,
				min_time_seconds: options.minTime,
			},
			benchmarks: results,
		};
		mkdirSync(dirname(options.out), { recursive: true });
		writeFileSync(options.out, `${JSON.stringify(report, null, '\t')}\n`);
	}
}

await main();
