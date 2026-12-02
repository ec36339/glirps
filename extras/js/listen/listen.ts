// A page for checking the binding by ear.

import {
	Synth,
	filterModes,
	waveforms,
	type Controls,
	type FilterMode,
	type SoundInstance,
	type SoundProgram,
	type VoiceControls,
	type Waveform,
} from '../lib/glirps.js';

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
	// For the controls of one voice.
	'two voices': {
		basePitch: { semitone: 40 },
		gate: 'held',
		filter: { cutoffHz: 1800, resonanceQ: 3 },
		voices: [
			{
				waveform: 'pulse',
				pulseWidth: 0.4,
				gain: 0.5,
				envelope: { attackSeconds: 0.05, releaseSeconds: 0.4 },
			},
			{
				waveform: 'sawtooth',
				gain: 0.5,
				envelope: { attackSeconds: 0.05, releaseSeconds: 0.4 },
				tables: { pitchOffset: { values: [7] } },
			},
		],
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

/** What Chromium browsers report about playing out, in `AudioContext.playoutStats`. */
interface PlayoutStats {
	/** In milliseconds. */
	readonly underrunDuration: number;
	readonly underrunEvents: number;
	/** In seconds. */
	readonly totalDuration: number;
	/** In milliseconds. */
	readonly averageLatency: number;
	readonly maximumLatency: number;
}

/** The underruns before the last "Count from now", which the display subtracts. */
let healthMark = { events: 0, duration: 0, total: 0 };
let healthTimer: number | undefined;

function showHealth({ context }: Audio): void {
	const stats = (context as AudioContext & { playoutStats?: PlayoutStats }).playoutStats;
	const latency = `base latency ${(1000 * context.baseLatency).toFixed(1)} ms, `
		+ `output latency ${(1000 * (context.outputLatency || 0)).toFixed(1)} ms`;
	element('health').textContent = stats
		? `${stats.underrunEvents - healthMark.events} underruns, `
			+ `${(stats.underrunDuration - healthMark.duration).toFixed(1)} ms of silence, `
			+ `in ${(stats.totalDuration - healthMark.total).toFixed(1)} s of audio
`
			+ `playout latency ${stats.averageLatency.toFixed(1)} ms on average, up to ${stats.maximumLatency.toFixed(1)} ms
`
			+ latency
		: `This browser does not report underruns (no AudioContext.playoutStats).
${latency}`;
}

element('markHealth').onclick = () => {
	void starting?.then(({ context }) => {
		const stats = (context as AudioContext & { playoutStats?: PlayoutStats }).playoutStats;
		if (stats) healthMark = { events: stats.underrunEvents, duration: stats.underrunDuration,
			total: stats.totalDuration };
	});
};

/** How many buses the synth has, each with its own panner. */
const busCount = 2;

interface Audio {
	readonly context: AudioContext;
	readonly synth: Synth;
	/** The panner of each bus. */
	readonly panners: readonly StereoPannerNode[];
}

let starting: Promise<Audio> | undefined;
/** The held sounds that are playing, by name. */
const playing = new Map<string, SoundInstance>();
/** The live controls of the sound that have been moved, other than the filter modes and the voices'. */
let controls: Controls = {};
/** The filter modes, while they are overridden. */
let modes: readonly FilterMode[] | undefined;
/** The live controls that have been moved, for each of the four voices. */
let voiceControls: VoiceControls[] = [{}, {}, {}, {}];

/** All the live controls that have been moved, for a sound that starts. */
const movedControls = (): Controls => ({
	...controls,
	...(modes && { filterModes: modes }),
	voices: voiceControls,
});
let seed = 0;

async function createAudio(): Promise<Audio> {
	const context = new AudioContext();
	const resumed = context.resume();
	const oversampling = Number((element('oversampling') as HTMLSelectElement).value);
	const synth = await Synth.create(context, { oversampling, buses: busCount });
	await resumed;
	synth.onError = (message) => log(`ERROR ${message}`);
	// The synth only routes sounds to buses. The panning is Web Audio's.
	const panners = Array.from({ length: busCount }, (_, i) => {
		const panner = context.createStereoPanner();
		panner.pan.value = Number(slider(`pan${i}`).value);
		synth.bus(i).connect(panner);
		panner.connect(context.destination);
		return panner;
	});
	synth.setGritScale(Number(slider('gritScale').value));
	log(`${context.sampleRate} Hz, ${oversampling}x oversampling, ${busCount} buses`);
	const created = { context, synth, panners };
	window.clearInterval(healthTimer);
	healthTimer = window.setInterval(() => showHealth(created), 250);
	return created;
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

/** The bus that the next sound starts on. */
function chosenBus(): number {
	const { value } = element('bus') as HTMLSelectElement;
	return value === 'random' ? Math.floor(Math.random() * busCount) : Number(value);
}

/** Starts a sound with the chosen tick multiplier. */
async function play(name: string, { synth }: Audio, soundSeed: number): Promise<void> {
	const definition = sounds[name] as SoundProgram;
	const program = await synth.loadProgram({ ...definition, grit: { tickMultiplier: multiplier() } });
	const sound = synth.start(program,
		{ seed: soundSeed, bus: chosenBus(), ...(program.held ? { controls: movedControls() } : {}) });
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

// --- Placement

function applyPan(bus: number): void {
	const pan = Number(slider(`pan${bus}`).value);
	element(`pan${bus}Value`).textContent = String(pan);
	// A jump of the pan is audible as crackle while the slider moves, so the
	// pan glides to its new value.
	void starting?.then(({ context, panners }) => {
		(panners[bus] as StereoPannerNode).pan.setTargetAtTime(pan, context.currentTime, 0.02);
	});
}

for (let bus = 0; bus < busCount; ++bus) {
	slider(`pan${bus}`).oninput = () => applyPan(bus);
	applyPan(bus);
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

const controlNames = ['pitchCents', 'cutoffHz', 'gainMultiplier', 'resonanceQ'] as const;

for (const name of controlNames) {
	slider(name).oninput = () => {
		const value = Number(slider(name).value);
		element(`${name}Value`).textContent = String(value);
		controls = { ...controls, [name]: value };
		for (const sound of playing.values()) sound.updateControls({ [name]: value });
	};
}

/** The modes that are checked. */
const modeBox = (mode: FilterMode) => slider('filterModes').querySelector<HTMLInputElement>(`[data-mode="${mode}"]`);
const checkedModes = (): FilterMode[] => filterModes.filter((mode) => modeBox(mode)?.checked);

function applyModes(): void {
	if (slider('filterModesOverride').checked) {
		modes = checkedModes();
		for (const sound of playing.values()) sound.updateControls({ filterModes: modes });
	} else {
		modes = undefined;
		for (const sound of playing.values()) sound.resetControls(['filterModes']);
	}
}

slider('filterModesOverride').onchange = applyModes;
for (const mode of filterModes) {
	const box = modeBox(mode);
	if (box) box.onchange = applyModes;
}

element('reset').onclick = () => {
	controls = {};
	modes = undefined;
	voiceControls = [{}, {}, {}, {}];
	for (const sound of playing.values()) sound.resetControls();
	slider('pitchCents').value = '0';
	slider('cutoffHz').value = '2000';
	slider('gainMultiplier').value = '1';
	slider('resonanceQ').value = '0.7';
	for (const name of controlNames) {
		element(`${name}Value`).textContent = name === 'cutoffHz' || name === 'resonanceQ' ? 'as is' : '';
	}
	slider('filterModesOverride').checked = false;
	showVoice();
};

// --- Live controls of one voice

const voiceNumbers = ['pitchCents', 'pulseWidth', 'gainMultiplier', 'attackSeconds', 'decaySeconds', 'sustainLevel',
	'releaseSeconds'] as const;
const voiceDefaults = {
	pitchCents: 0, pulseWidth: 0, gainMultiplier: 1, attackSeconds: 0.002, decaySeconds: 0.006, sustainLevel: 1,
	releaseSeconds: 0.006,
};
const voice = () => Number((element('voice') as HTMLSelectElement).value);
const voiceSelect = (id: string) => element(id) as HTMLSelectElement;
const voiceSlider = (name: (typeof voiceNumbers)[number]) =>
	slider(`voice${name.charAt(0).toUpperCase()}${name.slice(1)}`);

/** Changes the controls of the chosen voice, here and in the playing sounds. */
function changeVoice(changes: VoiceControls): void {
	const chosen = voice();
	voiceControls = voiceControls.map((old, i) => (i === chosen ? { ...old, ...changes } : old));
	const voices = Array.from({ length: voiceControls.length }, (_, i) => (i === chosen ? changes : undefined));
	for (const sound of playing.values()) sound.updateControls({ voices });
}

/** Shows the controls of the chosen voice. */
function showVoice(): void {
	const shown = voiceControls[voice()] as VoiceControls;
	for (const name of voiceNumbers) {
		voiceSlider(name).value = String(shown[name] ?? voiceDefaults[name]);
		element(`${voiceSlider(name).id}Value`).textContent = shown[name] === undefined ? '' : String(shown[name]);
	}
	voiceSelect('voiceWaveform').value = shown.waveform ?? '';
	voiceSelect('voiceBypassFilter').value = shown.bypassFilter === undefined ? '' : String(shown.bypassFilter);
	voiceSelect('voiceGate').value = shown.gate === undefined ? '' : String(shown.gate);
	voiceSelect('voiceRingMod').value = shown.ringMod === undefined ? '' : String(shown.ringMod);
	voiceSelect('voiceHardSync').value = shown.hardSync === undefined ? '' : String(shown.hardSync);
}

for (const name of voiceNumbers) {
	voiceSlider(name).oninput = () => {
		const value = Number(voiceSlider(name).value);
		element(`${voiceSlider(name).id}Value`).textContent = String(value);
		changeVoice({ [name]: value });
	};
}

voiceSelect('voice').onchange = showVoice;
voiceSelect('voiceWaveform').onchange = () => {
	const waveform = voiceSelect('voiceWaveform').value as Waveform | '';
	if (waveform === '') resetVoice(['waveform']);
	else changeVoice({ waveform });
};
voiceSelect('voiceBypassFilter').onchange = () => {
	const value = voiceSelect('voiceBypassFilter').value;
	if (value === '') resetVoice(['bypassFilter']);
	else changeVoice({ bypassFilter: value === 'true' });
};
voiceSelect('voiceGate').onchange = () => {
	const value = voiceSelect('voiceGate').value;
	if (value === '') resetVoice(['gate']);
	else changeVoice({ gate: value === 'true' });
};
voiceSelect('voiceRingMod').onchange = () => {
	const value = voiceSelect('voiceRingMod').value;
	if (value === '') resetVoice(['ringMod']);
	else changeVoice({ ringMod: value === 'true' });
};
voiceSelect('voiceHardSync').onchange = () => {
	const value = voiceSelect('voiceHardSync').value;
	if (value === '') resetVoice(['hardSync']);
	else changeVoice({ hardSync: value === 'true' });
};

/** Returns the named controls of the chosen voice, or all of them, to the program's. */
function resetVoice(names?: readonly (keyof VoiceControls)[]): void {
	const chosen = voice();
	voiceControls = voiceControls.map((old, i) => {
		if (i !== chosen) return old;
		if (names === undefined) return {};
		return Object.fromEntries(Object.entries(old).filter(([name]) => !names.includes(name as keyof VoiceControls)));
	});
	for (const sound of playing.values()) sound.resetVoiceControls(chosen, names);
	showVoice();
}

element('resetVoice').onclick = () => resetVoice();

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
		synth.start(program, { at: start + i * 0.15, bus: chosenBus() });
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
