#pragma once

/// @file
/// GLIRPS's public API for BlockRenderer: free functions in namespace
/// `glirps` that create, configure, drive, and render one chip instance
/// directly, without a synth or a mixer. Free a `BlockRendererHandle` with
/// `blockRendererDestroy`.

#include "BlockRendererHandle.hpp"
#include "Environment.hpp"
#include "FilterMode.hpp"
#include "ParameterBlock.hpp"
#include "Span.hpp"
#include "Waveform.hpp"
#include "constants.hpp"
#include "parameters.hpp"

#include <cstdint>
#include <utility>

namespace glirps
{
	/// Why @ref blockRendererCreate did not produce a usable handle. Meaningful
	/// only when the result is falsy.
	enum class BlockRendererCreateError : std::uint8_t
	{
		/// The renderer could not be allocated.
		allocation_failure,
		/// The sample rate or the oversampling factor is out of range.
		invalid_arguments,
	};

	/// The outcome of @ref blockRendererCreate, returned by value in place of a
	/// null handle so a failure carries its reason. On success `renderer` is a
	/// valid handle; on failure `renderer` is null. Trivially copyable and
	/// standard-layout.
	struct BlockRendererCreateResult final
	{
		/// The created handle on success; null on failure.
		BlockRendererHandle renderer{};
		/// The reason for failure. Meaningful only when the result is falsy.
		BlockRendererCreateError error{};

		/// Returns true on success.
		[[nodiscard]] explicit operator bool() const noexcept { return renderer != nullptr; }
	};

	/// @defgroup blockRenderer Rendering
	/// Free functions that create and drive a block renderer.
	///
	/// **Threading.** GLIRPS creates no threads and holds no locks. A
	/// `BlockRendererHandle` has no synchronization of its own and belongs to one
	/// thread at a time: no two calls on the same handle must overlap, and
	/// handing a handle to another thread needs a happens-before relation that
	/// the consumer provides. Different handles are independent.
	///
	/// A consumer rendering in an audio thread calls every function on a handle
	/// from that thread. The exceptions are calls made while that thread is not
	/// using the handle: setup such as @ref blockRendererCreate and @ref
	/// blockRendererConfigureVoice, @ref blockRendererReconfigure, and @ref
	/// blockRendererDestroy. To change parameters from another thread, the
	/// consumer passes the values to the audio thread, for example as
	/// `ParameterBlock` values for @ref blockRendererApplyBlock, instead of
	/// calling the setters directly.
	///
	/// **Voices.** A block renderer holds `max_voices_per_instance` voices, numbered from 0. Every `voice_index`
	/// must be below that; an out-of-range index terminates the program.
	///
	/// **Blocking.** No function waits on another thread. @ref blockRendererCreate,
	/// @ref blockRendererDestroy, and @ref blockRendererReconfigure may block in the
	/// memory allocator or in the consumer's allocator callbacks, so a
	/// real-time consumer calls them only while the audio thread is not
	/// rendering. Any function may call the consumer's log callback; see
	/// `LogCallbacks`. Computation and atomic operations do not count as blocking.

	/// Creates a renderer at `sample_rate_hz`, deriving every rate-dependent
	/// constant once. Fails on an argument out of range or on allocation failure.
	/// @param sample_rate_hz The output sample rate, in hertz, from `min_sample_rate_hz` to `max_sample_rate_hz`.
	/// @param oversampling_factor The internal oversampling factor, from 1 to `max_oversampling_factor`.
	///   Oscillators, envelopes, and filter run at this multiple of `sample_rate_hz`, so CPU cost grows with it.
	/// @param environment Null selects default allocation and no logging. See @ref Environment.
	/// @return The created handle, or a falsy result stating why creation failed.
	/// @ingroup blockRenderer
	[[nodiscard]] BlockRendererCreateResult blockRendererCreate(std::uint32_t sample_rate_hz,
		std::uint32_t oversampling_factor,
		const Environment* environment = nullptr) noexcept;

	/// Destroys a renderer. Null-safe.
	/// @param renderer The renderer to destroy; may be null.
	/// @ingroup blockRenderer
	void blockRendererDestroy(BlockRendererHandle renderer) noexcept;

	/// Sets the sample rate and the oversampling factor and applies them together with every staged parameter,
	/// as @ref blockRendererApplyParameters does. Its arguments take the place of staged values of the same keys.
	/// Unlike @ref blockRendererApplyParameters, it always recomputes every rate-dependent constant.
	///
	/// Recomputing discards every voice's frequency, pulse width, envelope settings, and gate, and clears filter
	/// and decimator history. Set the envelope, frequency, and pulse width again, then turn the gate on.
	///
	/// This function is frozen: new settings become parameters, never new arguments of it.
	///
	/// It returns nothing, so errors are logged instead. A kept error of an earlier
	/// @ref blockRendererSetParameterF64 is logged as a warning and discarded, and the values that were staged are
	/// applied. An argument out of range is logged as an error, and then nothing is applied and every staged value
	/// is discarded.
	/// @param renderer The renderer to reconfigure.
	/// @param sample_rate_hz The output sample rate, in hertz, from `min_sample_rate_hz` to `max_sample_rate_hz`.
	/// @param oversampling_factor The internal oversampling factor, from 1 to `max_oversampling_factor`.
	///   Oscillators, envelopes, and filter run at this multiple of `sample_rate_hz`, so CPU cost grows with it.
	/// @throws std::bad_alloc An oversampling factor above the one given to @ref blockRendererCreate can allocate,
	///   and a failed allocation throws. `renderer` may then only be reconfigured again or destroyed.
	/// @ingroup blockRenderer
	void blockRendererReconfigure(BlockRendererHandle renderer,
		std::uint32_t sample_rate_hz,
		std::uint32_t oversampling_factor);

	/// Stages a parameter, carried as a `double`. The value is checked now and takes effect at the next
	/// @ref blockRendererApplyParameters or @ref blockRendererReconfigure. A value that fails stages nothing, and
	/// its error is kept until the next apply, which reports it, so a caller may check only the apply. A later
	/// failure does not replace a kept one.
	///
	/// This is the untyped form, for callers that know the key only at run time. C++ callers use
	/// @ref blockRendererSetParameter with a typed key.
	/// @param renderer The renderer to update.
	/// @param key The parameter.
	/// @param value The value, checked against the key's range and, for an integer key, for a fractional part.
	/// @return Whether the value was staged.
	/// @ingroup blockRenderer
	ParameterSetResult
	blockRendererSetParameterF64(BlockRendererHandle renderer, SynthParameter key, double value) noexcept;

	/// Returns the applied value of a parameter, carried as a `double`. Staged values are not returned.
	/// @param renderer The renderer to query.
	/// @param key The parameter.
	/// @return The applied value.
	/// @ingroup blockRenderer
	[[nodiscard]] ParameterF64Result blockRendererGetParameterF64(BlockRendererHandle renderer,
		SynthParameter key) noexcept;

	/// Makes every staged parameter take effect at once, and forgets the staged values.
	///
	/// If a set failed since the last apply, it reports that error and the key it concerns, applies nothing, and
	/// forgets the error, so the next round starts clean. With nothing staged, it succeeds and does nothing.
	///
	/// When the sample rate or the oversampling factor changes, every rate-dependent constant is recomputed, as
	/// with @ref blockRendererReconfigure, with the same loss of voice settings. Otherwise nothing is reset.
	/// @param renderer The renderer to update.
	/// @return Whether the staged values were applied.
	/// @post After `ParameterError::allocation_failure`, `renderer` may only be reconfigured again or destroyed.
	/// @ingroup blockRenderer
	[[nodiscard]] ParameterApplyResult blockRendererApplyParameters(BlockRendererHandle renderer) noexcept;

	/// Stages a parameter through its typed key. A value of another type, or one that would narrow, does not
	/// compile. Otherwise as @ref blockRendererSetParameterF64, which it calls.
	/// @tparam T The value type of the key.
	/// @tparam V The type of the value given.
	/// @param renderer The renderer to update.
	/// @param key The typed key, from namespace `glirps::parameters`.
	/// @param value The value.
	/// @return Whether the value was staged.
	/// @ingroup blockRenderer
	template<class T, class V>
		requires detail::F64Value<T> && detail::ConvertsWithoutNarrowing<V, T>
	inline ParameterSetResult
	blockRendererSetParameter(BlockRendererHandle renderer, ParameterKey<T> key, V&& value) noexcept
	{
		return blockRendererSetParameterF64(renderer, key.id, detail::toF64(T{std::forward<V>(value)}));
	}

	/// Returns the applied value of a parameter through its typed key. Otherwise as
	/// @ref blockRendererGetParameterF64, which it calls.
	/// @tparam T The value type of the key.
	/// @param renderer The renderer to query.
	/// @param key The typed key, from namespace `glirps::parameters`.
	/// @return The applied value, of the key's type.
	/// @ingroup blockRenderer
	template<detail::F64Value T>
	[[nodiscard]] inline ParameterResult<T> blockRendererGetParameter(BlockRendererHandle renderer,
		ParameterKey<T> key) noexcept
	{
		return detail::toTyped<T>(blockRendererGetParameterF64(renderer, key.id));
	}

	/// Deactivates every voice, turns every gate off, clears ring modulation and
	/// hard sync, turns the reference chip's ring modulation off (see
	/// @ref blockRendererSetSidRingMod), routes every voice through the filter again, and clears signal
	/// history. The filter responses and saturation are kept. Set up
	/// voices, envelopes, cutoff, resonance, and output gain again before reuse.
	/// @param renderer The renderer to reset.
	/// @ingroup blockRenderer
	void blockRendererResetState(BlockRendererHandle renderer) noexcept;

	/// Reseeds one voice's noise register from `seed`, leaving every other
	/// voice field untouched.
	/// @param renderer The renderer owning the voice.
	/// @param voice_index The voice to reseed.
	/// @param seed The new noise seed.
	/// @remark A value gives the same noise here as when passed to @ref blockRendererConfigureVoice, whose seed has 64
	///   bits.
	/// @ingroup blockRenderer
	void
	blockRendererSeedVoiceNoise(BlockRendererHandle renderer, std::uint32_t voice_index, std::uint32_t seed) noexcept;

	/// Configures one voice directly: waveform, frequency, pulse width, gain, and noise seed. It also makes the voice
	/// take part in rendering. On a new renderer the gate is already on; after a reset or reconfiguration, turn it on
	/// with @ref blockRendererSetGate.
	/// @param renderer The renderer owning the voice.
	/// @param voice_index The voice to configure.
	/// @param waveform The voice's waveform.
	/// @param frequency_hz The oscillator frequency, in hertz. See [frequency
	/// limits](block-renderer.md#driving-the-block-renderer).
	/// @param pulse_width The pulse duty cycle in `[pulse_width_floor, pulse_width_ceiling]`.
	/// @param gain The voice gain as a linear multiplier.
	/// @param seed The noise seed.
	/// @ingroup blockRenderer
	void blockRendererConfigureVoice(BlockRendererHandle renderer,
		std::uint32_t voice_index,
		Waveform waveform,
		float frequency_hz,
		float pulse_width,
		float gain,
		std::uint64_t seed) noexcept;

	/// Selects one voice's envelope rate indices and sustain level. Each index, 0 to 15, selects one of 16 presets:
	/// the envelope rates of the MOS 6581 datasheet, from an attack of 2 ms at index 0 to 8 s at index 15. The
	/// decay and release times of an index are three
	/// times its attack time. An index of 16 or more is ignored and leaves the envelope unchanged.
	/// @ref blockRendererSetVoiceEnvelopeSeconds sets the times directly.
	/// @param renderer The renderer owning the voice.
	/// @param voice_index The voice to configure.
	/// @param attack_index Attack rate index, 0 to 15.
	/// @param decay_index Decay rate index, 0 to 15.
	/// @param release_index Release rate index, 0 to 15.
	/// @param sustain_level Sustain level as a linear multiplier. A level of 0.001 or less counts as 0.
	/// @ingroup blockRenderer
	void blockRendererSetVoiceEnvelope(BlockRendererHandle renderer,
		std::uint32_t voice_index,
		std::uint32_t attack_index,
		std::uint32_t decay_index,
		std::uint32_t release_index,
		float sustain_level) noexcept;

	/// Selects one voice's envelope from durations in seconds and a sustain
	/// level.
	/// @param renderer The renderer owning the voice.
	/// @param voice_index The voice to configure.
	/// @param attack_seconds Attack duration, in seconds.
	/// @param decay_seconds Decay duration, in seconds.
	/// @param release_seconds Release duration, in seconds.
	/// @param sustain_level Sustain level as a linear multiplier. A level of 0.001 or less counts as 0.
	/// @ingroup blockRenderer
	void blockRendererSetVoiceEnvelopeSeconds(BlockRendererHandle renderer,
		std::uint32_t voice_index,
		float attack_seconds,
		float decay_seconds,
		float release_seconds,
		float sustain_level) noexcept;

	/// Gates one voice's envelope.
	/// @param renderer The renderer owning the voice.
	/// @param voice_index The voice to gate.
	/// @param gate_on True to gate the envelope on, false to release it.
	/// @ingroup blockRenderer
	void blockRendererSetGate(BlockRendererHandle renderer, std::uint32_t voice_index, bool gate_on) noexcept;

	/// Sets one voice's oscillator frequency (used for sweeps).
	/// @param renderer The renderer owning the voice.
	/// @param voice_index The voice to update.
	/// @param frequency_hz The new oscillator frequency, in hertz. See [frequency
	/// limits](block-renderer.md#driving-the-block-renderer).
	/// @ingroup blockRenderer
	void blockRendererSetVoiceFrequency(BlockRendererHandle renderer,
		std::uint32_t voice_index,
		float frequency_hz) noexcept;

	/// Enables ring modulation on one voice from another voice's oscillator.
	/// A `source_index` of `max_voices_per_instance` or above, such as `no_source_voice`, turns ring modulation
	/// off for that voice.
	/// @param renderer The renderer owning the voices.
	/// @param voice_index The voice that is ring-modulated.
	/// @param source_index The voice whose oscillator modulates it, or an out-of-range value to turn ring
	///   modulation off.
	/// @ingroup blockRenderer
	void blockRendererSetRingModSource(BlockRendererHandle renderer,
		std::uint32_t voice_index,
		std::uint32_t source_index) noexcept;

	/// Enables hard sync on one voice from another voice's oscillator overflow.
	/// A `source_index` of `max_voices_per_instance` or above, such as `no_source_voice`, turns hard sync
	/// off for that voice.
	/// @param renderer The renderer owning the voices.
	/// @param voice_index The voice that is synced.
	/// @param source_index The voice whose oscillator overflow resets it, or an out-of-range value to turn hard
	///   sync off.
	/// @ingroup blockRenderer
	void blockRendererSetHardSyncSource(BlockRendererHandle renderer,
		std::uint32_t voice_index,
		std::uint32_t source_index) noexcept;

	/// Sets whether ring modulation is limited as on the reference chip, for every voice of the renderer. See
	/// `GritProfile::enable_sid_ring_mod`: true flips the sign of a triangle carrier while its source's oscillator
	/// is in the second half of its cycle, and leaves a carrier of any other waveform unmodulated. False multiplies
	/// the carrier by the source's output. A new renderer has it off, and @ref blockRendererResetState turns it off.
	/// The change is immediate, with no smoothing. Ring modulation still needs a source, set with
	/// @ref blockRendererSetRingModSource.
	/// @param renderer The renderer to set.
	/// @param enabled True for the reference chip's ring modulation, false for the multiply.
	/// @ingroup blockRenderer
	void blockRendererSetSidRingMod(BlockRendererHandle renderer, bool enabled) noexcept;

	/// Sets whether one voice bypasses the shared filter. No voice of a new renderer does, and
	/// @ref blockRendererResetState restores that. The change is immediate, with no smoothing. Applying a block sets
	/// this for each of its voices from `VoiceParameters::bypass_filter`.
	/// @param renderer The renderer owning the voice.
	/// @param voice_index The voice to route.
	/// @param bypass_filter True to route the voice around the filter, false to send it through.
	/// @ingroup blockRenderer
	void blockRendererSetVoiceFilterBypass(BlockRendererHandle renderer,
		std::uint32_t voice_index,
		bool bypass_filter) noexcept;
	/// Configures the shared filter.
	/// @param renderer The renderer to configure.
	/// @param cutoff_hz Filter cutoff, in hertz.
	/// @param resonance_q Filter resonance as a Q factor.
	/// @param mode The filter response to emit.
	/// @param saturation Saturation drive in `[0, 1]`.
	/// @ingroup blockRenderer
	void blockRendererSetFilter(BlockRendererHandle renderer,
		float cutoff_hz,
		float resonance_q,
		FilterMode mode,
		float saturation) noexcept;

	/// Updates only the shared filter cutoff (used for sweeps).
	/// @param renderer The renderer to update.
	/// @param cutoff_hz The new filter cutoff, in hertz.
	/// @ingroup blockRenderer
	void blockRendererSetFilterCutoff(BlockRendererHandle renderer, float cutoff_hz) noexcept;

	/// Sets the shared filter's saturation. `ParameterBlock` carries no
	/// saturation field, so applying a block does not change it.
	/// @param renderer The renderer to update.
	/// @param saturation The new saturation drive in `[0, 1]`.
	/// @ingroup blockRenderer
	void blockRendererSetFilterSaturation(BlockRendererHandle renderer, float saturation) noexcept;

	/// Sets the shared output gain.
	/// @param renderer The renderer to update.
	/// @param gain The new output gain as a linear multiplier.
	/// @ingroup blockRenderer
	void blockRendererSetOutputGain(BlockRendererHandle renderer, float gain) noexcept;

	/// Returns the decimator's group delay in output frames, so a measurement
	/// can align renders at different oversampling factors.
	/// @param renderer The renderer to query.
	/// @return The decimator group delay, in output frames.
	/// @ingroup blockRenderer
	[[nodiscard]] std::uint32_t blockRendererGetDecimatorGroupDelayInFrames(BlockRendererHandle renderer) noexcept;

	/// Installs `block`'s parameters on the instance: waveform, frequency,
	/// pulse width, filter modes, filter routing, and gate change immediately; cutoff,
	/// resonance, per-voice gain, and output gain ramp to their new values
	/// over one sub-block.
	/// @param renderer The renderer to update.
	/// @param block The parameters to install.
	/// @ingroup blockRenderer
	void blockRendererApplyBlock(BlockRendererHandle renderer, const ParameterBlock& block) noexcept;

	/// Snaps every field of `block` directly with no ramp, establishing the
	/// instance's base state.
	/// @param renderer The renderer to update.
	/// @param block The parameters to snap to.
	/// @ingroup blockRenderer
	void blockRendererApplyBaseBlock(BlockRendererHandle renderer, const ParameterBlock& block) noexcept;

	/// Renders `output.size()` frames of mono, which must be a whole number of sub-blocks. Allocates nothing, takes
	/// no lock, issues no syscall. Unlike @ref synthRender, it does not change the floating-point mode; a consumer that
	/// wants flush-to-zero sets it on the render thread.
	/// @param renderer The renderer to run.
	/// @param output Caller-owned mono buffer to fill.
	/// @ingroup blockRenderer
	void blockRendererRender(BlockRendererHandle renderer, shims::Span<float> output) noexcept;

	/// Advances one sample and returns it, for a caller that sweeps a
	/// parameter every sample.
	/// @param renderer The renderer to advance.
	/// @return The rendered sample.
	/// @ingroup blockRenderer
	[[nodiscard]] float blockRendererRenderOne(BlockRendererHandle renderer) noexcept;

	/// Returns true when every voice of the renderer has finished.
	/// @param renderer The renderer to query.
	/// @return Whether every voice has finished.
	/// @ingroup blockRenderer
	[[nodiscard]] bool blockRendererIsComplete(BlockRendererHandle renderer) noexcept;
}
