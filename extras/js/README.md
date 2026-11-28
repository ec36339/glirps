# GLIRPS for JavaScript

GLIRPS compiled to WebAssembly, with a TypeScript API for the browser. JavaScript decides what is heard; the synth runs in an [audio worklet](https://developer.mozilla.org/en-US/docs/Web/API/AudioWorklet).

The API is for TypeScript. It may still change, and no compatibility is promised.

## Using it

Import from `glirps.js` in the `lib` folder of a build. Serve that folder as it is, as the JavaScript finds the worklet script and the wasm file next to itself. Browsers offer audio worklets only in [secure contexts](https://developer.mozilla.org/en-US/docs/Web/Security/Secure_Contexts), such as HTTPS or `localhost`.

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

The doc comments in [`lib/program.ts`](lib/program.ts) and [`lib/synth.ts`](lib/synth.ts) describe the API. How sounds behave is described for the whole library in the [chip instance manual](../../docs/chip-instance.md). A sound program here has these fields:

- `gate`, `basePitch`, and `outputGain`.
- 1 to 4 `voices`, each with a `waveform`, `pulseWidth`, `gain`, and `envelope`.

Any other field is an error. The grit profile is the library's default.

`gate.releaseTick` counts base ticks of 20 ms, and envelope times are in seconds. Up to 16 sounds can play at once, and up to 128 programs can be loaded.

## Building

You need:

- [Emscripten](https://emscripten.org/docs/getting_started/downloads.html) **7.0.1**, installed with emsdk. Other versions are refused.
- Node 24.15 or newer. The one that comes with emsdk will do.
- CMake 3.25 or later and Ninja.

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

The JavaScript works only with the wasm file of the same build. `Synth.create` checks this.

## Testing

`ctest` runs the tests in Node, which uses the real worklet script and wasm file with stand-ins for the browser's audio objects.

To also test in a headless browser, which must be Chrome, Chromium, or Edge:

```
cmake --preset wasm -DGLIRPS_JS_BROWSER_TEST=ON
```

If the browser is not found, name it with `-DGLIRPS_JS_BROWSER=<path>`.

To listen, build, then run in `extras/js`, and open the address it prints:

```
node tools/serve.mjs ../../out/build/wasm
```
