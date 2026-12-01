// A page for checking the binding by ear.

import { Synth, waveforms, type Controls, type SoundInstance, type SoundProgram } from '../lib/glirps.js';

const sounds: Record<string, SoundProgram> = {
	'pluck': {
		basePitch: { semitone: 48 },
		gate: { releaseSubtick: 192 },
		voices: [{
			waveform: 'sawtooth',
			envelope: { decaySeconds: 0.4, sustainLevel: 0.2, releaseSeconds: 0.3 },
		}],
	},
	'chord': {
		gate: { releaseSubtick: 800 },
		voices: [48, 52, 55].map((semitone) => ({
			waveform: 'pulse' as const,
			pulseWidth: semitone / 160,
			gain: 0.5,
			envelope: { attackSeconds: 0.05, releaseSeconds: 0.6 },
		})),
	},
	// Held sounds whose parameters change all the time, which shows how
	// coarsely and how often they are updated.
	'filter sweep': {
		basePitch: { semitone: 33 },
		gate: 'held',
		filter: {
			resonanceQ: 6,
			tables: {
				cutoff: { values: [150, 2500, 150], intervalSubticks: 960, mode: 'linear', loop: true },
			},
		},
		voices: [{ waveform: 'sawtooth', envelope: { attackSeconds: 0.05, releaseSeconds: 0.4 } }],
	},
	'pitch glide': {
		basePitch: { semitone: 45 },
		gate: 'held',
		voices: [{
			waveform: 'triangle',
			envelope: { attackSeconds: 0.05, releaseSeconds: 0.4 },
			tables: {
				pitchOffset: { values: [0, 12, 7, 19, 0], intervalSubticks: 640, mode: 'catmullRom', loop: true },
			},
		}],
	},
	'pulse sweep': {
		basePitch: { semitone: 33 },
		gate: 'held',
		voices: [0, 8].map((cents) => ({
			gain: 0.5,
			pulseWidth: 0.5,
			envelope: { attackSeconds: 0.05, releaseSeconds: 0.4 },
			tables: {
				pulseWidth: {
					values: [0.08, 0.92, 0.08], intervalSubticks: 1200 + 16 * cents, mode: 'linear' as const,
					loop: true,
				},
				pitchOffset: { values: [cents / 100] },
			},
		})),
	},
	'swell': {
		basePitch: { semitone: 57 },
		gate: 'held',
		voices: [{
			waveform: 'triangle',
			tables: { gain: { values: [0, 1, 0], intervalSubticks: 1200, mode: 'linear', loop: true } },
		}],
	},
	'random arpeggio': {
		basePitch: { semitone: 45 },
		gate: 'held',
		scale: [0, 3, 5, 7, 10],
		filter: { cutoffHz: 3000 },
		voices: [{
			waveform: 'pulse',
			pulseWidth: 0.25,
			envelope: { decaySeconds: 0.1, sustainLevel: 0.4, releaseSeconds: 0.2 },
			tables: {
				arpeggio: { values: [0, [0, 3], 7, 12, [12, 19]], intervalSubticks: 80, loop: true },
				gate: { values: [true, false], intervalSubticks: 64, loop: true },
			},
		}],
	},
	...Object.fromEntries(waveforms.map((waveform): [string, SoundProgram] => [`held ${waveform}`, {
		basePitch: { semitone: waveform === 'noise' ? 84 : 45 },
		gate: 'held',
		voices: [{ waveform, envelope: { attackSeconds: 0.02, releaseSeconds: 0.4 } }],
	}])),
};

const element = (id: string) => document.getElementById(id) as HTMLElement;
const slider = (id: string) => element(id) as HTMLInputElement;
const multiplier = () => Number((element('tickMultiplier') as HTMLSelectElement).value);

function log(line: string): void {
	element('log').textContent += `${line}\n`;
}

interface Audio {
	readonly context: AudioContext;
	readonly synth: Synth;
}

let starting: Promise<Audio> | undefined;
/** The held sounds that are playing, by name. */
const playing = new Map<string, SoundInstance>();
/** The live controls that have been moved. */
let controls: Controls = {};
let seed = 0;

async function createAudio(): Promise<Audio> {
	const context = new AudioContext();
	const resumed = context.resume();
	const oversampling = Number((element('oversampling') as HTMLSelectElement).value);
	const synth = await Synth.create(context, { oversampling });
	await resumed;
	synth.onError = (message) => log(`ERROR ${message}`);
	synth.output.connect(context.destination);
	synth.setGritScale(Number(slider('gritScale').value));
	log(`${context.sampleRate} Hz, ${oversampling}x oversampling`);
	return { context, synth };
}

/** Call from a click, where the context may be created. */
function audio(): Promise<Audio> {
	starting ??= createAudio();
	return starting;
}

function showPlaying(name: string): void {
	const button = document.querySelector(`button[data-sound="${name}"]`);
	button?.setAttribute('aria-pressed', String(playing.has(name)));
}

/** Starts a sound with the chosen tick multiplier. */
async function play(name: string, { synth }: Audio, soundSeed: number): Promise<void> {
	const definition = sounds[name] as SoundProgram;
	const program = await synth.loadProgram({ ...definition, grit: { tickMultiplier: multiplier() } });
	const sound = synth.start(program, { seed: soundSeed, ...(program.held ? { controls } : {}) });
	// The sound carries on without its program.
	program.dispose();
	if (program.held) {
		playing.set(name, sound);
		showPlaying(name);
		seeds.set(name, soundSeed);
	}
	const { reason, message = '' } = await sound.done;
	if (playing.get(name) === sound) {
		playing.delete(name);
		showPlaying(name);
	}
	if (!restarted.delete(sound)) log(`${name}: ${reason} ${message}`);
}

/** The seeds of the held sounds, so that restarting one changes nothing else. */
const seeds = new Map<string, number>();
const restarted = new Set<SoundInstance>();

/** Starts a sound. A second click on a held sound releases it. */
async function toggle(name: string): Promise<void> {
	const ready = await audio();
	const current = playing.get(name);
	if (current) {
		playing.delete(name);
		showPlaying(name);
		current.setGate(false);
		return;
	}
	await play(name, ready, ++seed);
}

function report(error: unknown): void {
	log(`ERROR ${String(error)}`);
}

for (const name of Object.keys(sounds)) {
	const button = document.createElement('button');
	button.type = 'button';
	button.dataset['sound'] = name;
	button.textContent = name;
	button.onclick = () => {
		toggle(name).catch(report);
	};
	element('sounds').append(button);
}

// --- Grit

function applyGritScale(): void {
	const scale = Number(slider('gritScale').value);
	element('gritScaleValue').textContent = String(scale);
	void starting?.then(({ synth }) => synth.setGritScale(scale));
}

async function restartHeld(): Promise<void> {
	if (!starting) return;
	const ready = await starting;
	for (const [name, sound] of [...playing]) {
		restarted.add(sound);
		sound.stop();
		play(name, ready, seeds.get(name) as number).catch(report);
	}
}

function choose(scale: number, tickMultiplier: number): void {
	slider('gritScale').value = String(scale);
	(element('tickMultiplier') as HTMLSelectElement).value = String(tickMultiplier);
	applyGritScale();
	restartHeld().catch(report);
}

element('gritty').onclick = () => choose(1, 1);
element('clean').onclick = () => choose(0, 16);
slider('gritScale').oninput = applyGritScale;
element('tickMultiplier').onchange = () => {
	restartHeld().catch(report);
};
applyGritScale();

// --- Live controls

const controlNames = ['pitchCents', 'cutoffHz', 'gainMultiplier'] as const;

for (const name of controlNames) {
	slider(name).oninput = () => {
		const value = Number(slider(name).value);
		element(`${name}Value`).textContent = String(value);
		controls = { ...controls, [name]: value };
		for (const sound of playing.values()) sound.updateControls({ [name]: value });
	};
}

element('reset').onclick = () => {
	controls = {};
	for (const sound of playing.values()) sound.resetControls();
	slider('pitchCents').value = '0';
	slider('cutoffHz').value = '2000';
	slider('gainMultiplier').value = '1';
	for (const name of controlNames) element(`${name}Value`).textContent = name === 'cutoffHz' ? 'as is' : '';
};

// --- Scheduled notes

/** A bar of eighth notes, scheduled all at once. */
async function playNotes(): Promise<void> {
	const { context, synth } = await audio();
	const start = context.currentTime + 0.1;
	const notes = [0, 3, 7, 12, 10, 7, 3, 5, 0, 3, 7, 12, 15, 12, 7, 3];
	for (const [i, note] of notes.entries()) {
		const program = await synth.loadProgram({
			basePitch: { semitone: 45 + note },
			gate: { releaseSubtick: 64 },
			grit: { tickMultiplier: multiplier() },
			voices: [{ pulseWidth: 0.25, envelope: { decaySeconds: 0.15, sustainLevel: 0.3, releaseSeconds: 0.1 } }],
		});
		synth.start(program, { at: start + i * 0.15 });
		program.dispose();
	}
}

element('notes').onclick = () => {
	playNotes().catch(report);
};

element('stop').onclick = () => {
	const names = [...playing.keys()];
	playing.clear();
	names.forEach(showPlaying);
	void starting?.then(({ synth }) => synth.stopAll());
};
