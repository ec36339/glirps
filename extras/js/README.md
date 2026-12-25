# GLIRPS for JavaScript

GLIRPS compiled to WebAssembly, with a TypeScript API for the browser. JavaScript decides what is heard; the synth runs in an [audio worklet](https://developer.mozilla.org/en-US/docs/Web/API/AudioWorklet).

The API is for TypeScript. It may still change, and no compatibility is promised.

## Using it

Import from `glirps.js`, in a release package or in the `lib` folder of a build. Keep the files together in one folder and serve them as they are:

- The JavaScript finds the worklet script and the wasm file next to itself.
- The `.js` and `.mjs` files need the content type `text/javascript`.
- The wasm file must come from the same build as the JavaScript. `Synth.create` checks this.
- Browsers offer audio worklets only in [secure contexts](https://developer.mozilla.org/en-US/docs/Web/Security/Secure_Contexts), such as HTTPS or `localhost`.

```ts
import { Synth } from './glirps.js';

// In a click handler: the browser stays silent without a user gesture.
const context = new AudioContext();
const resumed = context.resume();
const synth = await Synth.create(context);
await resumed;
synth.output.connect(context.destination);

const drone = await synth.loadProgram({
	gate: 'held',
	voices: [{ waveform: 'sawtooth', envelope: { releaseSeconds: 0.6 } }],
});
const sound = synth.start(drone);
setTimeout(() => sound.setGate(false), 2000);
await sound.done;
drone.dispose();
```

## The API

The [API reference](https://ec36339.github.io/glirps/js/) of the `develop` branch is made from the doc comments in these files:

| File | Content |
| --- | --- |
| [`lib/program.ts`](lib/program.ts) | Sound programs |
| [`lib/validate.ts`](lib/validate.ts) | `validateProgram`, which checks a program without audio |
| [`lib/limits.ts`](lib/limits.ts) | `limits` and `defaults`, for example for the controls of an editor |
| [`lib/synth.ts`](lib/synth.ts) | The synth and its sounds |

How a synth plays a program is described for the whole library in the [sound program manual](../../docs/sound-program.md) and the pages it links to.

Differences from the C++ library:

- Names are in camel case, and no field needs a `has_` flag.
- Programs are checked when they are loaded. Unknown fields are errors.
- A sound that has finished is released, also a held one, so its gate cannot be opened again. `setGate` throws for a program with a timed gate.
- Up to 16 sounds can play at once, and up to 128 programs can be loaded. A disposed program keeps its place while sounds play it or wait to.
- The seed is 0 unless a start names one, and the gain of each output bus starts at 0.5.
- A synth has one mono output bus unless `CreateOptions.buses` asks for up to 16, and a sound is heard on the bus that its start names, 0 by default, and on a second bus if its start names a `sendBus`.
- There is no onset delay. `CreateOptions.controlAlignment` and `StartOptions.immediate` decide where a sound's onset lands, and `StartOptions.at` and `Voice.startSubtick` serve most other uses.
- How sounds line up with each other is set for the whole synth by `CreateOptions.controlAlignment`, `'baseTick'` by default. See [Timing](#timing).
- The [output stage](../../docs/output-stage.md) filters each bus, `'c64'` by default as in the C++ library. `CreateOptions.outputStage` chooses it when the synth is created, and it cannot change later.
- The oversampling factor is 4 unless `CreateOptions.oversampling` names another, of at most 16. The C++ library's `default_oversampling_factor` is 16, so a program can sound different with the defaults of the two.
- A `'step'` segment can give each value its own duration with `durationsSubticks`. The C++ library has no such field, and needs none:
  - It adds no sound. A value that holds for its own duration is a step segment of one value with that interval. glirps-js sends such a segment to the engine as exactly that, one segment for each value, and the engine plays it the same, random values included, as the values keep their places in the table.
  - It answers limits of the JavaScript format, not of the engine. A program written as data would need one segment for each value, which is verbose and soon reaches the limit of 256 segments in a table. In C++ a program is built by code, which writes the segments in a loop, and a table may have any number of them.
  - It would cost the core more than it gives. One segment for each value takes about as much memory as a list of durations, and the engine finds the segment at a time with a binary search either way. A field in `Segment` or `Table` would change their layout, so the ABI, and give every table a second way to say when a value starts, which the evaluator, its checks and its loops would all have to handle.

## Timing

- Connect `Synth.output`, which is bus 0, and every other bus you start sounds on. Until the buses lead to a destination, a browser need not run the synth, and its sounds may never end.
- `at` is a time of the `AudioContext` in seconds.
- Each sound ticks on a grid of base ticks, every 20 ms, and its effective ticks, with a tick multiplier above 1, divide its base ticks. The synth has a global grid of base ticks too, every 20 ms from its first rendered frame. If the browser skips frames without rendering them, as it may around a dropout, the grid moves by them. Calls are still made at the first tick at or after their time `at`.
- A change to a playing sound's gate or live controls is heard from the sound's next base tick at or after its time, up to 20 ms later, whatever the sound's tick multiplier. So is a new grit scale.
- `CreateOptions.controlAlignment` decides where each sound's grid lies, and so when a sound starts and stops and when it hears a call. It is fixed for the life of the synth:

| `controlAlignment` | A start | A stop | A sound's grid | A call made to several sounds at once |
| --- | --- | --- | --- | --- |
| `'baseTick'`, the default | At the first base tick of the global grid at or after its time | At the first base tick of the global grid at or after its time | The global grid, as the voices of one player | Heard by all of them at the same time |
| `'tick'` | At the first effective tick of the sound's tick multiplier, on the global grid, at or after its time | At the sound's first base tick at or after its time | Offset from the global grid by whole effective ticks, so it stays in phase with every sound of the same multiplier | Heard by each at its own base tick, up to 20 ms apart |
| `'none'` | In the first block of 64 samples at or after its time | In the first block of 64 samples at or after its time | Its own, from its start | Heard by each at its own base tick, up to 20 ms apart |

A start with `StartOptions.immediate`, below, saves 10 ms of latency on average. The sound's first base tick is evaluated at once and cut short, to end at the sound's next base tick on the grid with `'baseTick'`, or at its next effective tick on the grid with `'tick'`. From then on, the sound ticks on the grid like any other. With a tick multiplier above 1, the effective ticks of the short first base tick keep their places on the grid, and those already past are all applied in the sound's first block, in order. If a tick of the sound's grid falls in the block it starts in, it starts on that tick, as without the option.

- `'baseTick'` suits music, where sounds should behave like the voices of one player. `'none'` starts and stops sounds as early as it can, for example sound effects that follow input. `'tick'` is in between: a sound starts at most one effective tick late, and sounds of the same tick multiplier keep their ticks in phase. With a tick multiplier of 1, `'tick'` is the same as `'baseTick'`.
- `StartOptions.immediate` starts one sound in the block of 64 samples that holds its time, up to 20 ms earlier, for sounds where even a small delay would be noticeable, such as a live instrument or some sound effects in a game. After its first base tick, the sound is back on the grid. With `'none'`, it does nothing.
- A tick is heard from the engine's block of 64 samples that holds it, which can start up to 63 samples before the tick. Only `'none'` never starts or stops a sound before its time.
- `context.suspend()` pauses everything the context plays, along with its clock, so waiting calls keep their places. To pause some sounds and not others, give them an `AudioContext` and a synth of their own.

## Routing and panning

A synth has `CreateOptions.buses` mono output buses, 1 by default and 16 at most. Each is an ordinary `GainNode` that you connect anywhere: `Synth.bus(i)` returns bus `i`, and `Synth.output` is bus 0, so a synth with one bus works as before. `Synth.busCount` is the number of buses.

`StartOptions.bus` chooses the bus a sound is heard on, 0 by default. The sounds of a bus are summed, a sound cannot change its bus while it plays, and `start` throws if the bus is not an integer from 0 to `busCount - 1`. The synth only routes sounds: panning and spatial processing are done by Web Audio nodes that you put after a bus. Buses are mono, so stereo content takes two buses.

```js
const synth = await Synth.create(context, { buses: 2 });

// A pan for each bus.
for (const [i, pan] of [-0.8, 0.8].entries()) {
	const panner = context.createStereoPanner();
	panner.pan.value = pan;
	synth.bus(i).connect(panner).connect(context.destination);
}
const program = await synth.loadProgram(definition);
synth.start(program, { bus: 0 }); // heard on the left
synth.start(program, { bus: 1 }); // heard on the right
```

For a position in space, give a bus a `PannerNode`, and move it as the sound moves:

```js
const panner = new PannerNode(context, { panningModel: 'HRTF', distanceModel: 'inverse' });
synth.bus(0).connect(panner).connect(context.destination);
panner.positionX.value = 3; // metres to the right of the listener
```

Give each sound that needs its own position a bus of its own. With 16 buses, every sound of the 16 that can play at once can have one.

### Sends

A sound can also be heard on a second bus, for a dry/wet split, a parallel effect bus, or a sound panned to two places. `StartOptions.sendBus` names that bus, and the live control `sendGain`, from 0 to 1 and 1 by default, sets the sound's level there as a fraction of its level on its own bus. The sound on its own bus does not change. Like `bus`, `sendBus` cannot change while the sound plays, and `start` throws if it is not an integer from 0 to `busCount - 1`. A `sendBus` equal to `bus` is the same as none: the sound is heard on `bus` only, at its own level.

```js
const synth = await Synth.create(context, { buses: 2 });
synth.bus(0).connect(context.destination); // dry
const reverb = new ConvolverNode(context, { buffer: impulse });
synth.bus(1).connect(reverb).connect(context.destination); // wet

const sound = synth.start(program, { bus: 0, sendBus: 1, controls: { sendGain: 0.3 } });
sound.updateControls({ sendGain: 0.6 }); // wetter, from the next base tick
```

A change of `sendGain` is heard from the sound's next base tick, as other live controls are, and fades over one block of 64 samples. A send costs one multiply-add per sample.

## Live controls

`SoundInstance.updateControls` changes a playing sound without restarting it, and `resetControls` and `resetVoiceControls` return controls to the program's own values. `StartOptions.controls` applies them from the start, and calls on a sound that is still waiting for a free slot are kept until it starts.

| Control | Effect |
| --- | --- |
| `pitchCents`, `gainMultiplier` | Added to the pitch of the sound, and a multiplier of its output gain. A change of a pitch glides over the program's `pitchGlideSeconds`, or the voice's |
| `sendGain` | The level of the sound on its `sendBus`, as a fraction of its level on its `bus`. A reset returns it to 1. See [Sends](#sends) |
| `cutoffHz`, `resonanceQ`, `filterModes` | Replace the shared filter's cutoff, resonance, and modes. No mode passes the sound through the filter unfiltered |
| `voices[i].pitchCents` | Added to the pitch of voice `i`, on top of `pitchCents` |
| `pitchGlideSeconds`, `voices[i].pitchGlideSeconds` | Replace the program's glide times of `pitchCents` and of `voices[i].pitchCents` |
| `voices[i].pulseWidth` | Added to the pulse width of voice `i` |
| `voices[i].gainMultiplier` | A multiplier of the gain of voice `i`, on top of `gainMultiplier`. 0 silences the voice without ending it |
| `voices[i].waveform`, `voices[i].bypassFilter` | Replace the waveform and the filter routing of voice `i` |
| `voices[i].attackSeconds`, `decaySeconds`, `sustainLevel`, `releaseSeconds` | Replace the envelope times and the sustain level of voice `i`. The envelope goes on from its phase and level |
| `voices[i].ringMod`, `voices[i].hardSync` | Turn the ring modulation and the hard sync of voice `i` on or off, against the source voice that the program names for it |
| `voices[i].gate` | Opens or closes the gate of voice `i`, in addition to the sound's gate and the voice's `tables.gate` |
| `voices[i].restartPhaseOnGate` | Replaces the program's `restartPhaseOnGate` of voice `i` |

- A control keeps its value until it is reset. Its tables and envelopes run on, and the value applies on top of them: none of these controls restarts a table, and only `gate` retriggers an envelope, as any gate edge does. The envelope times and sustain level change the envelope where it is.
- `resetControls(['voices'])` resets everything that is set for all voices. `resetVoiceControls(i, names)` resets some or all of one voice.
- The gate of a voice works on every sound, held or not, and a sound can start with it closed. It is combined with the sound's gate and the voice's `tables.gate`, so opening it never makes a voice sound that either holds closed. A sound ends only after its own gate closes, see `SoundInstance.setGate`, so closing the gates of all its voices leaves a silent sound that keeps its slot until its gate closes or it is stopped.
- `gainMultiplier` steps, as a fade of the reference chip's master volume does. The program's `outputGain` times `gainMultiplier` is quantized to `grit.bitDepths.gain`, by default 4 bits: 15 steps from 0 to 1, truncated, so 0.97 plays as 0.933 and 0.05 as 0. For a smooth fade, raise `grit.bitDepths.gain`, set the grit scale to 0, or fade each voice instead, with `voices[i].gainMultiplier`, quantized to 255 steps, or `voices[i].sustainLevel`, which the envelope follows without steps.
- Switching a voice in or out of the shared filter, or switching a waveform, takes effect at once, with no smoothing, so it may click.
- The ranges are in [`limits`](lib/limits.ts). At most 4 voices can be named, and an entry for a voice that the program does not have is ignored.

Two start options are read only when a sound starts. `startPhases` gives the phase each voice's oscillator starts at, as a fraction of a cycle from 0 to 1. A voice whose program sets `restartPhaseOnGate` starts each new note at it too, so that every note starts alike, and voices doubled at one pitch start in step. `tableStartSubticks` starts all of a sound's tables that far in, as if it had been playing that long: several sounds of one program started at staggered table positions give a chorus or a flanger.

```ts
for (const [i, tableStartSubticks] of [0, 3, 6].entries()) {
	synth.start(sweep, { tableStartSubticks, startPhases: [i / 3] });
}
```

## Grit

Two things give a sound its lo-fi character:

| Setting | What it does |
| --- | --- |
| `Synth.setGritScale` | Scales the quantization of pitch, pulse width, gains, and filter settings, from 0 (none) to 1 (each program's `grit.bitDepths`; the gain of a voice has a fixed resolution) |
| `grit.tickMultiplier` | How often a sound's parameters are computed: from 50 times a second at 1 to 800 times at 16 |

For a clean sound, set the grit scale to 0, and use a higher tick multiplier for smoother changes.

> [!NOTE]
> Above a tick multiplier of `Synth.info.maxCollisionFreeTickMultiplier`, updates come faster than the engine's blocks of 64 samples. A value then changes at most once per block, to the last update's. No update is lost: envelope changes and gate edges in between all take effect.

`grit.enableSidAdsrDelayBug` simulates a bug of the reference chip, the ADSR delay bug: a gate on or off can hold a voice's level for up to about 33 ms, typically a new note after a slow release. It is off by default, and the grit scale does not affect it. It is new in format version 2.

A live `sustainLevel` never makes the level jump. Lowered below a decaying or sustaining voice, the level decays to it. Raised above it, `grit.raisedSustain` says what happens:

| `grit.raisedSustain` | The level |
| --- | --- |
| `'rise'` (default) | rises to the new sustain at the attack rate |
| `'hold'` | stays where it is; the raised sustain applies from the next gate on |
| `'sidFall'` | as on the reference chip, never meets it: it falls to silence in the decay time and stays there until the next gate on |

`grit.enableSidDecayRate` makes every decay run at a fixed rate, as on the reference chip: the decay time is then the time from full level to silence, and a decay to a high sustain level ends early.

The release time is the time from full level to silence, and a gate off in any phase releases from the voice's current level at that rate, as on the reference chip.

Two settings restore the envelope of format version 3 and earlier, for sounds written for it. `grit.snapSustainChanges` makes a live `sustainLevel` take effect at once; with `raisedSustain: 'sidFall'`, it reproduces the former `enableSidSustainNoRise`. `grit.releaseFromSustainLevel` measures the release time from the sustain level, which cuts off a voice with a sustain level of 0 as soon as its gate closes.

None of these settings is affected by the grit scale. They are new in format version 4. `grit.enableSidSustainNoRise`, from format version 3, is deprecated: `true` is `raisedSustain: 'sidFall'`.

`grit.enableSidRingMod` makes ring modulation work as on the reference chip: a triangle voice has its sign flipped while the oscillator of its `ringModSource` is in the second half of its cycle, whatever that voice's waveform, and a voice of any other waveform is not modulated. By default, the voice is multiplied by its source's output. It is off by default, and the grit scale does not affect it. It is new in format version 4.

A table's `restart` sends its time back to 0 each time a gate opens, so a shape written once plays again on every note of a held sound: `'gateOn'` for a voice table, on its voice's gate, which combines the sound's gate, the voice's `gate` table and its live `gate` control. A restart also draws random values anew and starts `pitchSlide` and `pulseWidthDelta` again from their base values. A filter table takes `'instanceGateOn'`, for the sound's own gate, or `'anyVoiceGateOn'`, for the gate of any of its voices. It is new in format version 4.

```ts
const drum: SoundProgram = {
	formatVersion: 4,
	gate: 'held',
	voices: [{
		tables: {
			waveform: { values: ['noise', 'triangle'], restart: 'gateOn' },
			gain: { values: [1, 0.8, 0.5, 0.2, 0], restart: 'gateOn' },
			gate: { values: [true, true, true, false], intervalSubticks: 64, loop: true },
		},
	}],
};
```

## Release package

A release package is a zip file, `glirps-js-<version>.zip`, with one folder. It has the same version as the C++ library.

A build of the same commit with the same tools gives the same zip file, byte for byte, so you can check a release by [building it yourself](../../extras/js/README.md#reproducing-a-release).

The package of the latest development build is in the latest pre-release on the [releases page](https://github.com/ec36339/glirps/releases), with a tag such as `dev-abc1234`.

| Files | Content |
| --- | --- |
| `*.js`, `glirps-engine.mjs`, `glirps-engine.wasm` | What a web page needs |
| `*.d.ts` | The type declarations of the API, with its doc comments |
| `README.md` | How to use the package |
| `LICENSE`, `THIRD-PARTY-NOTICES.txt` | The license of GLIRPS, and the notices for the third-party code in the engine |
| `build.json` | The version, the commit, the Emscripten version, and the SHA-256 of the wasm file |

### Checking a package

The `.sha256` file next to the zip file shows that a download is intact. The [GitHub CLI](https://cli.github.com/) also checks where it came from.

Releases after 0.3.1, and development builds made since then, have an attestation: a signed statement of which workflow of this repository built the zip file, from which commit, and in which run. For a release:

```
gh attestation verify glirps-js-<version>.zip --repo ec36339/glirps --signer-workflow ec36339/glirps/.github/workflows/release.yml
```

For a development build, use `ci.yml` in place of `release.yml`.

Published releases are immutable, and this checks that the zip file is the one in the release:

```
gh release verify-asset v<version> glirps-js-<version>.zip --repo ec36339/glirps
```

For a development build, give its tag, such as `dev-abc1234`, in place of `v<version>`. That works only until the next development build replaces it.

## Building

You need:

- [Emscripten](https://emscripten.org/docs/getting_started/downloads.html) **7.0.1**, installed with emsdk. Other versions are refused.
- Node **26**.
- CMake 3.25 or later and Ninja.

Other major versions of Node are refused, including the older one that comes with emsdk. CMake takes a `node` that it finds, such as the one on `PATH`; name another with `-DGLIRPS_JS_NODE=<path>`. The build also has Emscripten use that Node. Emscripten run by hand uses its own.

Install and activate Emscripten once, in your emsdk folder:

```
emsdk install 7.0.1
emsdk activate 7.0.1
```

Then set up the shell with `source ./emsdk_env.sh`, or `emsdk_env.bat` in a Windows command prompt. This sets `EMSDK`, which the CMake preset needs. In other Windows shells, set `EMSDK` to the emsdk folder yourself.

Run these in `extras/js`:

```
npm ci
cmake --preset wasm
cmake --build --preset wasm
ctest --preset wasm
```

`npm ci` installs TypeScript. The build goes to `out/build/wasm` at the repository root:

| Folder | Content |
| --- | --- |
| `lib` | What a web page needs: the JavaScript, its type declarations, and the wasm file |
| `test` | The compiled tests |
| `listen` | The listening page |
| `package` | The [release package](#release-package) and a file with its SHA-256 |

## Testing

`ctest` runs the tests in Node, which uses the real worklet script and wasm file with stand-ins for the browser's audio objects. It runs them on the build, and again on the unpacked release package.

To also test in a headless browser, which must be Chrome, Chromium, or Edge:

```
cmake --preset wasm -DGLIRPS_JS_BROWSER_TEST=ON
```

If the browser is not found, name it with `-DGLIRPS_JS_BROWSER=<path>`.

To listen, build, then run in `extras/js`, and open the address it prints:

```
node tools/serve.mjs ../../out/build/wasm
```

## Reproducing a release

The zip file of a release can be built again from its source, byte for byte. You need:

- Emscripten **7.0.1**, set up as under [Building](#building).
- The exact release of Node that CI uses, which [`.github/actions/setup-node/action.yml`](../../.github/actions/setup-node/action.yml) names. Node compresses the zip file, so another release may give different bytes.
- Linux on x86-64, as CI uses. Other systems and versions may give different bytes.
- CMake, Ninja, and Git.

Clone the repository, check out the tag of the release, such as `v<version>`, and build:

```
git clone https://github.com/ec36339/glirps.git
cd glirps
git checkout v<version>
cd extras/js
npm ci
cmake --preset wasm
cmake --build --preset wasm
sha256sum ../../out/build/wasm/package/glirps-js-<version>.zip
```

The clone must have no local changes, and a release is built without `GLIRPS_JS_VERSION_SUFFIX`.

Each release on the [releases page](https://github.com/ec36339/glirps/releases) has the file `glirps-js-<version>.zip.sha256` with the SHA-256 to expect. The build writes a file of the same name next to its zip file, so save the one of the release somewhere else, and give its path:

```
cd ../../out/build/wasm/package
sha256sum --check <download folder>/glirps-js-<version>.zip.sha256
```

A development build is reproduced the same way. Check out its commit, which `build.json` in the package names, and configure with `-DGLIRPS_JS_VERSION_SUFFIX=-dev.<first 7 digits of the commit>`.

The releases up to 0.3.1 were made before builds were reproducible. Their zip files differ from a new build in the times and the order of the files, but you can compare their unpacked files with those in `out/build/wasm/package/staging`.

## API reference

To build the [API reference](https://ec36339.github.io/glirps/js/) as a website, run these in `extras/js`. This needs Node 26 and Git, but no Emscripten or CMake:

```
npm ci
node tools/build-docs.mjs ../../out/js-docs
node tools/serve.mjs ../../out/js-docs
```

Then open the address that the last command prints. The site works only over HTTP: if its files are opened directly, its search finds nothing.
