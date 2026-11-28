// A page for checking the binding by ear.

import { Synth, waveforms, type Program, type SoundInstance, type SoundProgram } from '../lib/glirps.js';

const sounds: Record<string, SoundProgram> = {
	'pluck': {
		basePitch: { semitone: 48 },
		gate: { releaseTick: 12 },
		voices: [{
			waveform: 'sawtooth',
			envelope: { decaySeconds: 0.4, sustainLevel: 0.2, releaseSeconds: 0.3 },
		}],
	},
	'chord': {
		gate: { releaseTick: 50 },
		voices: [48, 52, 55].map((semitone) => ({
			waveform: 'pulse' as const,
			pulseWidth: semitone / 160,
			gain: 0.5,
			envelope: { attackSeconds: 0.05, releaseSeconds: 0.6 },
		})),
	},
	...Object.fromEntries(waveforms.map((waveform): [string, SoundProgram] => [`held ${waveform}`, {
		basePitch: { semitone: waveform === 'noise' ? 84 : 45 },
		gate: 'held',
		voices: [{ waveform, envelope: { attackSeconds: 0.02, releaseSeconds: 0.4 } }],
	}])),
};

const element = (id: string) => document.getElementById(id) as HTMLElement;

function log(line: string): void {
	element('log').textContent += `${line}\n`;
}

interface Audio {
	readonly synth: Synth;
	readonly programs: Map<string, Program>;
}

let starting: Promise<Audio> | undefined;
/** The held sounds that are playing, by name. */
const playing = new Map<string, SoundInstance>();
let seed = 0;

async function createAudio(): Promise<Audio> {
	const context = new AudioContext();
	const resumed = context.resume();
	const oversampling = Number((element('oversampling') as HTMLSelectElement).value);
	const synth = await Synth.create(context, { oversampling });
	await resumed;
	synth.onError = (message) => log(`ERROR ${message}`);
	synth.output.connect(context.destination);
	log(`${context.sampleRate} Hz, ${oversampling}x oversampling`);
	const programs = new Map<string, Program>();
	for (const [name, program] of Object.entries(sounds)) {
		programs.set(name, await synth.loadProgram(program));
	}
	return { synth, programs };
}

/** Starts a sound. A second click on a held sound releases it. */
async function toggle(name: string): Promise<void> {
	// The context is created here, in the click.
	starting ??= createAudio();
	const { synth, programs } = await starting;
	const current = playing.get(name);
	if (current) {
		playing.delete(name);
		current.setGate(false);
		return;
	}
	const program = programs.get(name) as Program;
	const sound = synth.start(program, { seed: ++seed });
	if (program.held) playing.set(name, sound);
	const { reason, message = '' } = await sound.done;
	if (playing.get(name) === sound) playing.delete(name);
	log(`${name}: ${reason} ${message}`);
}

for (const name of Object.keys(sounds)) {
	const button = document.createElement('button');
	button.type = 'button';
	button.dataset['sound'] = name;
	button.textContent = name;
	button.onclick = () => {
		toggle(name).catch((error: unknown) => log(`ERROR ${String(error)}`));
	};
	element('sounds').append(button);
}

element('stop').onclick = () => {
	playing.clear();
	void starting?.then(({ synth }) => synth.stopAll());
};
