# The Output Stage

The *output stage* is the last step of rendering. It filters the output of a synth after [the mixer](mixer.md), and the output of a [block renderer](block-renderer.md) after its voices, in place.

## Modes

The parameter `output_stage` selects what the stage does:

- `OutputStageMode::c64`, the default, models the output of the C64 board: a one-pole high-pass at 16 Hz, which removes the DC offset of the voices, then a one-pole low-pass at 16 kHz. Each filter has its -3 dB point at that frequency. At sample rates of 32000 Hz and below the low-pass is left out, as 16 kHz is at or above the Nyquist frequency there.
- `OutputStageMode::none` passes the output unchanged.

```cpp
glirps::synthSetParameter(synth, glirps::parameters::output_stage, glirps::OutputStageMode::none);
const glirps::ParameterApplyResult applied = glirps::synthApplyParameters(synth);
```

A block renderer takes the same key with `blockRendererSetParameter` and `blockRendererApplyParameters`.

## State

The stage keeps one filter state per output channel: one per channel of the installed mixer for a synth, and one for a block renderer. Its filters ring on for a moment after a sound ends, so the output reaches exact silence a little later than the voices do.

Changing only the mode keeps sounds playing. The state is cleared when the mode changes and when the sample rate or the oversampling factor is applied. On a synth it is also cleared when a mixer is installed, and on a block renderer by `blockRendererResetState`.

## With a consumer mixer

The stage works on whole channels, after the mixer:

- A mixer that reads `output` back in `end_block`, for example for a meter, sees the signal before the stage.
- Every channel is filtered. A channel that carries something other than audio, such as a control signal, needs the stage off.

`synthSetMixer` allocates the state for the mixer's channels, and fails with `SetMixerError::allocation_failure` if it cannot. See [installing a mixer](mixer.md#installing-a-mixer).
