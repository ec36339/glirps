#include "glirps/glirps_render.hpp"

#include "impl/Allocator.hpp"
#include "impl/BlockRenderer.hpp"
#include "impl/Logger.hpp"
#include "impl/OutputStage.hpp"
#include "impl/ParameterStage.hpp"

#include <optional>
#include <span>
#include <utility>

// The opaque type `BlockRendererHandle` points at. Owns the backend
// `BlockRenderer` plus the allocator and logger of the environment it was
// created with.
struct glirps::BlockRendererObject final
{
	BlockRendererObject(std::uint32_t sample_rate_hz,
		std::uint32_t oversampling_factor,
		const impl::AllocatorRef& environment_allocator,
		const impl::Logger& environment_logger)
		: allocator(environment_allocator)
		, logger(environment_logger)
		, applied{.sample_rate_hz = sample_rate_hz, .oversampling_factor = oversampling_factor}
		, backend(sample_rate_hz, oversampling_factor, environment_allocator)
		, output_stage(environment_allocator)
	{
		output_stage.reset(1);
		output_stage.configure(sample_rate_hz);
	}

	// Applies the staged parameters and forgets them. Recomputes the
	// rate-dependent constants when the sample rate or the oversampling factor
	// changes or `force` is set. A changed output stage mode only switches the
	// stage and clears its state. A failed allocation throws `std::bad_alloc`.
	void applyParameters(bool force)
	{
		const glirps::impl::ParameterValues values = staged.over(applied);
		staged.clear();
		if (force || values.sample_rate_hz != applied.sample_rate_hz
			|| values.oversampling_factor != applied.oversampling_factor)
		{
			backend.reconfigure(values.sample_rate_hz, values.oversampling_factor);
			output_stage.configure(values.sample_rate_hz);
			applied.sample_rate_hz = values.sample_rate_hz;
			applied.oversampling_factor = values.oversampling_factor;
		}
		if (force || values.output_stage != applied.output_stage)
		{
			output_stage.setMode(values.output_stage);
			applied.output_stage = values.output_stage;
		}
	}

	// The allocation of the environment, used to release this object.
	impl::AllocatorRef allocator;
	// The log callback of the environment.
	impl::Logger logger;
	// The applied parameters.
	impl::ParameterValues applied;
	// The staged parameters and the kept error of a set.
	impl::ParameterStage staged;
	// The synthesis backend behind the opaque handle.
	impl::BlockRenderer backend;
	// The output stage after the backend, with one channel.
	impl::OutputStage output_stage;
};

namespace glirps
{
	// NOLINTBEGIN(cppcoreguidelines-owning-memory): `BlockRendererHandle` is a
	// raw owning pointer by design (a binary-compatible C-style
	// boundary with no RAII types on the surface, per glirps_render.hpp);
	// `blockRendererCreate` and `blockRendererDestroy` are its matched
	// allocate/free pair.
	BlockRendererCreateResult blockRendererCreate(std::uint32_t sample_rate_hz,
		std::uint32_t oversampling_factor,
		const Environment* environment) noexcept
	{
		const Environment resolved = environment != nullptr ? *environment : Environment{};
		const impl::Logger logger(resolved.logger);
		if (!impl::checkParameter(SynthParameter::sample_rate_hz, static_cast<double>(sample_rate_hz))
			|| !impl::checkParameter(SynthParameter::oversampling_factor, static_cast<double>(oversampling_factor)))
		{
			logger.log(LogSeverity::error,
				"blockRendererCreate: sample rate {} Hz or oversampling factor {} out of range",
				sample_rate_hz,
				oversampling_factor);
			return BlockRendererCreateResult{.error = BlockRendererCreateError::invalid_arguments};
		}
		if ((resolved.allocator.allocate == nullptr) != (resolved.allocator.deallocate == nullptr))
		{
			logger.log(LogSeverity::warning, "AllocatorCallbacks is partially populated; using the default allocation");
		}
		// The wrapped constructor allocates and may throw `std::bad_alloc`;
		// catch everything so the `noexcept` boundary reports failure instead.
		try
		{
			const impl::AllocatorRef allocator(resolved.allocator);
			impl::UniquePtr<BlockRendererObject> object = impl::makeUnique<BlockRendererObject>(allocator,
				sample_rate_hz,
				oversampling_factor,
				allocator,
				logger);
			logger.log(LogSeverity::debug,
				"blockRendererCreate: created a renderer at {} Hz, oversampling factor {}",
				sample_rate_hz,
				oversampling_factor);
			return BlockRendererCreateResult{.renderer = object.release()};
		}
		catch (...)
		{
			logger.log(LogSeverity::error, "blockRendererCreate: allocation failed");
			return BlockRendererCreateResult{.error = BlockRendererCreateError::allocation_failure};
		}
	}

	void blockRendererDestroy(BlockRendererHandle renderer) noexcept
	{
		if (renderer == nullptr)
			return;
		// The object holds the allocator that releases it, so copy both out first.
		const impl::AllocatorRef allocator = renderer->allocator;
		const impl::Logger logger = renderer->logger;
		logger.log(LogSeverity::debug, "blockRendererDestroy: destroying a renderer");
		impl::destroyAndDeallocate(renderer, allocator);
	}
	// NOLINTEND(cppcoreguidelines-owning-memory)

	void blockRendererReconfigure(BlockRendererHandle renderer,
		std::uint32_t sample_rate_hz,
		std::uint32_t oversampling_factor)
	{
		renderer->logger.log(LogSeverity::debug,
			"blockRendererReconfigure: sample rate {} Hz, oversampling factor {}",
			sample_rate_hz,
			oversampling_factor);
		// It returns nothing, so a kept error of a set cannot be reported: log it
		// and apply the values that were staged.
		if (const std::optional<impl::ParameterFailure> failure = renderer->staged.takeFailure())
			renderer->logger.log(LogSeverity::warning,
				"blockRendererReconfigure: discarding the error {} of setting parameter {}",
				std::to_underlying(failure->error),
				std::to_underlying(failure->key));
		const ParameterSetResult rate
			= renderer->staged.set(SynthParameter::sample_rate_hz, static_cast<double>(sample_rate_hz));
		const ParameterSetResult oversampling
			= renderer->staged.set(SynthParameter::oversampling_factor, static_cast<double>(oversampling_factor));
		if (!rate || !oversampling)
		{
			renderer->logger.log(LogSeverity::error,
				"blockRendererReconfigure: sample rate {} Hz or oversampling factor {} out of range; nothing applied",
				sample_rate_hz,
				oversampling_factor);
			renderer->staged.clear();
			return;
		}
		renderer->applyParameters(true);
	}

	ParameterSetResult
	blockRendererSetParameterF64(BlockRendererHandle renderer, SynthParameter key, double value) noexcept
	{
		const ParameterSetResult result = renderer->staged.set(key, value);
		if (!result)
			renderer->logger.log(LogSeverity::debug,
				"blockRendererSetParameterF64: parameter {} rejected {} with error {}",
				std::to_underlying(key),
				value,
				std::to_underlying(result.error));
		return result;
	}

	ParameterF64Result blockRendererGetParameterF64(BlockRendererHandle renderer, SynthParameter key) noexcept
	{
		return impl::getParameterF64(renderer->applied, key);
	}

	ParameterApplyResult blockRendererApplyParameters(BlockRendererHandle renderer) noexcept
	{
		if (const std::optional<impl::ParameterFailure> failure = renderer->staged.takeFailure())
		{
			renderer->staged.clear();
			return ParameterApplyResult{.error = failure->error, .key = failure->key};
		}
		try
		{
			renderer->applyParameters(false);
			return ParameterApplyResult{.ok = true};
		}
		catch (...)
		{
			renderer->logger.log(LogSeverity::error, "blockRendererApplyParameters: allocation failed");
			return ParameterApplyResult{.error = ParameterError::allocation_failure,
				.key = SynthParameter::oversampling_factor};
		}
	}

	void blockRendererResetState(BlockRendererHandle renderer) noexcept
	{
		renderer->backend.resetState();
		renderer->output_stage.clear();
	}

	void
	blockRendererSeedVoiceNoise(BlockRendererHandle renderer, std::uint32_t voice_index, std::uint32_t seed) noexcept
	{
		renderer->backend.seedVoiceNoise(voice_index, seed);
	}

	void blockRendererConfigureVoice(BlockRendererHandle renderer,
		std::uint32_t voice_index,
		Waveform waveform,
		float frequency_hz,
		float pulse_width,
		float gain,
		std::uint64_t seed) noexcept
	{
		renderer->backend.configureVoice(voice_index, waveform, frequency_hz, pulse_width, gain, seed);
	}

	void blockRendererSetVoiceEnvelope(BlockRendererHandle renderer,
		std::uint32_t voice_index,
		std::uint32_t attack_index,
		std::uint32_t decay_index,
		std::uint32_t release_index,
		float sustain_level) noexcept
	{
		renderer->backend.setVoiceEnvelope(voice_index, attack_index, decay_index, release_index, sustain_level);
	}

	void blockRendererSetVoiceEnvelopeSeconds(BlockRendererHandle renderer,
		std::uint32_t voice_index,
		float attack_seconds,
		float decay_seconds,
		float release_seconds,
		float sustain_level) noexcept
	{
		renderer->backend.setVoiceEnvelopeSeconds(voice_index,
			attack_seconds,
			decay_seconds,
			release_seconds,
			sustain_level);
	}

	void blockRendererSetGate(BlockRendererHandle renderer, std::uint32_t voice_index, bool gate_on) noexcept
	{
		renderer->backend.setGate(voice_index, gate_on);
	}

	void
	blockRendererSetVoiceFrequency(BlockRendererHandle renderer, std::uint32_t voice_index, float frequency_hz) noexcept
	{
		renderer->backend.setVoiceFrequency(voice_index, frequency_hz);
	}

	void blockRendererSetRingModSource(BlockRendererHandle renderer,
		std::uint32_t voice_index,
		std::uint32_t source_index) noexcept
	{
		renderer->backend.setRingModSource(voice_index, source_index);
	}

	void blockRendererSetHardSyncSource(BlockRendererHandle renderer,
		std::uint32_t voice_index,
		std::uint32_t source_index) noexcept
	{
		renderer->backend.setHardSyncSource(voice_index, source_index);
	}

	void blockRendererSetSidRingMod(BlockRendererHandle renderer, bool enabled) noexcept
	{
		renderer->backend.setSidRingMod(enabled);
	}

	void blockRendererSetVoiceFilterBypass(BlockRendererHandle renderer,
		std::uint32_t voice_index,
		bool bypass_filter) noexcept
	{
		renderer->backend.setVoiceFilterBypass(voice_index, bypass_filter);
	}

	void blockRendererSetFilter(BlockRendererHandle renderer,
		float cutoff_hz,
		float resonance_q,
		FilterMode mode,
		float saturation) noexcept
	{
		renderer->backend.setFilter(cutoff_hz, resonance_q, mode, saturation);
	}

	void blockRendererSetFilterCutoff(BlockRendererHandle renderer, float cutoff_hz) noexcept
	{
		renderer->backend.setFilterCutoff(cutoff_hz);
	}

	void blockRendererSetFilterSaturation(BlockRendererHandle renderer, float saturation) noexcept
	{
		renderer->backend.setFilterSaturation(saturation);
	}

	void blockRendererSetOutputGain(BlockRendererHandle renderer, float gain) noexcept
	{
		renderer->backend.setOutputGain(gain);
	}

	std::uint32_t blockRendererGetDecimatorGroupDelayInFrames(BlockRendererHandle renderer) noexcept
	{
		return renderer->backend.getDecimatorGroupDelayInFrames();
	}

	void blockRendererApplyBlock(BlockRendererHandle renderer, const ParameterBlock& block) noexcept
	{
		renderer->backend.applyBlock(block);
	}

	void blockRendererApplyBaseBlock(BlockRendererHandle renderer, const ParameterBlock& block) noexcept
	{
		renderer->backend.applyBaseBlock(block);
	}

	void blockRendererRender(BlockRendererHandle renderer, shims::Span<float> output) noexcept
	{
		const auto samples = static_cast<std::span<float>>(output);
		renderer->backend.render(samples);
		renderer->output_stage.process(samples, 1);
	}

	float blockRendererRenderOne(BlockRendererHandle renderer) noexcept
	{
		float sample = renderer->backend.renderOne();
		renderer->output_stage.process(std::span<float>(&sample, 1), 1);
		return sample;
	}

	bool blockRendererIsComplete(BlockRendererHandle renderer) noexcept { return renderer->backend.isComplete(); }
}
