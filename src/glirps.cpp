#include "glirps/glirps.hpp"

#include "impl/Allocator.hpp"
#include "impl/Logger.hpp"
#include "impl/Mixer.hpp"
#include "impl/QueryStage.hpp"
#include "impl/SumToMonoMixer.hpp"
#include "impl/Synth.hpp"

#include <expected>
#include <memory>
#include <optional>
#include <span>
#include <tuple>
#include <utility>

namespace glirps
{
	namespace
	{
		// Adapts the C-style `MixerCallbacks` to the internal `Mixer` interface.
		// Lives only in this translation unit.
		class CallbackMixer final : public impl::Mixer
		{
		public:
			explicit CallbackMixer(const MixerCallbacks& callbacks) noexcept
				: callbacks_(callbacks)
			{
			}

			[[nodiscard]] std::uint32_t getChannelCount() const noexcept override
			{
				return callbacks_.get_channel_count(callbacks_.context);
			}

			void beginBlock(std::span<float> output, std::uint32_t frame_count) noexcept override
			{
				callbacks_.begin_block(callbacks_.context, shims::toSpan(output), frame_count);
			}

			void submitInstance(ChipInstanceHandle instance, std::span<const float> mono) noexcept override
			{
				callbacks_.submit_instance(callbacks_.context, instance, shims::toSpan(mono));
			}

			void endBlock() noexcept override { callbacks_.end_block(callbacks_.context); }

		private:
			MixerCallbacks callbacks_;
		};

		// Reports an allocator pair with exactly one function pointer set, which
		// `impl::AllocatorRef` replaces with the default allocation.
		void warnOnPartialAllocator(const impl::Logger& logger, const AllocatorCallbacks& allocator) noexcept
		{
			if ((allocator.allocate == nullptr) != (allocator.deallocate == nullptr))
			{
				logger.log(LogSeverity::warning,
					"AllocatorCallbacks is partially populated; using the default allocation");
			}
		}

		// The name of `error` for a log message.
		[[nodiscard]] const char* getStartErrorName(StartError error) noexcept
		{
			switch (error)
			{
			case StartError::chip_instances_exhausted:
				return "chip_instances_exhausted";
			case StartError::voices_exhausted:
				return "voices_exhausted";
			case StartError::invalid_program:
				return "invalid_program";
			}
			return "unknown";
		}
	}
}

// The opaque type `SynthHandle` points at. Owns the backend `Synth` plus the
// two mixers it may reference, and the allocator and logger of the environment
// it was created with. The mixers are declared before `backend` so they
// outlive it: `Synth` stores a non-owning `Mixer&`, so the referenced mixer
// must be destroyed after the synth.
struct glirps::SynthObject final
{
	SynthObject(std::uint32_t max_chip_instances,
		std::uint32_t max_voices,
		const impl::AllocatorRef& environment_allocator,
		const impl::Logger& environment_logger)
		: allocator(environment_allocator)
		, logger(environment_logger)
		, backend(max_chip_instances, max_voices, environment_allocator)
	{
	}

	// The allocation of the environment, used to release this object.
	impl::AllocatorRef allocator;
	// The log callback of the environment.
	impl::Logger logger;
	// Installed when the callbacks are null or incomplete.
	impl::SumToMonoMixer default_mixer;
	// The active callback adaptor, present only while custom callbacks are
	// installed.
	std::optional<CallbackMixer> callback_mixer;
	// The synthesis backend behind the opaque handle.
	impl::Synth backend;
};

namespace glirps
{
	// NOLINTBEGIN(cppcoreguidelines-owning-memory): `SynthHandle` is a raw
	// owning pointer by design (a binary-compatible C-style boundary
	// with no RAII types on the surface, per glirps.hpp); `synthCreate` and
	// `synthDestroy` are its matched allocate/free pair.
	CreateResult
	synthCreate(std::uint32_t max_chip_instances, std::uint32_t max_voices, const Environment* environment) noexcept
	{
		const Environment resolved = environment != nullptr ? *environment : Environment{};
		const impl::Logger logger(resolved.logger);
		warnOnPartialAllocator(logger, resolved.allocator);
		// A synth that could never start an instance is an invalid request.
		if (max_chip_instances == 0 || max_voices == 0)
		{
			logger.log(LogSeverity::error,
				"synthCreate: max_chip_instances ({}) and max_voices ({}) SHALL be non-zero",
				max_chip_instances,
				max_voices);
			return CreateResult{.error = CreateError::invalid_arguments};
		}
		// The backend constructor allocates and may throw `std::bad_alloc`;
		// catch everything so the `noexcept` boundary reports failure instead.
		try
		{
			const impl::AllocatorRef allocator(resolved.allocator);
			impl::UniquePtr<SynthObject> object
				= impl::makeUnique<SynthObject>(allocator, max_chip_instances, max_voices, allocator, logger);
			logger.log(LogSeverity::debug,
				"synthCreate: created a synth with {} chip instances and {} voices",
				max_chip_instances,
				max_voices);
			return CreateResult{.synth = object.release()};
		}
		catch (...)
		{
			logger.log(LogSeverity::error, "synthCreate: allocation failed");
			return CreateResult{.error = CreateError::allocation_failure};
		}
	}

	void synthDestroy(SynthHandle synth) noexcept
	{
		if (synth == nullptr)
			return;
		// The object holds the allocator that releases it, so copy both out first.
		const impl::AllocatorRef allocator = synth->allocator;
		const impl::Logger logger = synth->logger;
		logger.log(LogSeverity::debug, "synthDestroy: destroying a synth");
		impl::destroyAndDeallocate(synth, allocator);
	}
	// NOLINTEND(cppcoreguidelines-owning-memory)

	void synthConfigure(SynthHandle synth, std::uint32_t sample_rate_hz, std::uint32_t oversampling_factor)
	{
		synth->logger.log(LogSeverity::debug,
			"synthConfigure: sample rate {} Hz, oversampling factor {}",
			sample_rate_hz,
			oversampling_factor);
		// It returns nothing, so a kept error of a set cannot be reported: log it
		// and apply the values that were staged.
		if (const std::optional<impl::ParameterFailure> failure = synth->backend.takeParameterFailure())
			synth->logger.log(LogSeverity::warning,
				"synthConfigure: discarding the error {} of setting parameter {}",
				std::to_underlying(failure->error),
				std::to_underlying(failure->key));
		const ParameterSetResult rate
			= synth->backend.setParameter(SynthParameter::sample_rate_hz, static_cast<double>(sample_rate_hz));
		const ParameterSetResult oversampling = synth->backend.setParameter(SynthParameter::oversampling_factor,
			static_cast<double>(oversampling_factor));
		if (!rate || !oversampling)
		{
			synth->logger.log(LogSeverity::error,
				"synthConfigure: sample rate {} Hz or oversampling factor {} out of range; nothing applied",
				sample_rate_hz,
				oversampling_factor);
			synth->backend.clearStagedParameters();
			return;
		}
		// The sample rate is staged, so applying cannot fail with `not_set`.
		std::ignore = synth->backend.applyParameters(true);
	}

	ParameterSetResult synthSetParameterF64(SynthHandle synth, SynthParameter key, double value) noexcept
	{
		const ParameterSetResult result = synth->backend.setParameter(key, value);
		if (!result)
			synth->logger.log(LogSeverity::debug,
				"synthSetParameterF64: parameter {} rejected {} with error {}",
				std::to_underlying(key),
				value,
				std::to_underlying(result.error));
		return result;
	}

	ParameterF64Result synthGetParameterF64(SynthHandle synth, SynthParameter key) noexcept
	{
		return synth->backend.getParameter(key);
	}

	QueryF64Result synthQueryF64(SynthHandle synth, SynthQuery key) noexcept
	{
		const ParameterF64Result rate = synth->backend.getParameter(SynthParameter::sample_rate_hz);
		return impl::queryF64(rate ? static_cast<std::uint32_t>(rate.value) : 0, key);
	}

	ParameterApplyResult synthApplyParameters(SynthHandle synth) noexcept
	{
		if (const std::optional<impl::ParameterFailure> failure = synth->backend.takeParameterFailure())
		{
			synth->backend.clearStagedParameters();
			return ParameterApplyResult{.error = failure->error, .key = failure->key};
		}
		try
		{
			const std::expected<void, impl::ParameterFailure> applied = synth->backend.applyParameters(false);
			if (!applied)
				return ParameterApplyResult{.error = applied.error().error, .key = applied.error().key};
			return ParameterApplyResult{.ok = true};
		}
		catch (...)
		{
			synth->logger.log(LogSeverity::error, "synthApplyParameters: allocation failed");
			return ParameterApplyResult{.error = ParameterError::allocation_failure,
				.key = SynthParameter::oversampling_factor};
		}
	}

	void synthSetGritScale(SynthHandle synth, float scale) noexcept { synth->backend.setGritScale(scale); }

	SetMixerResult synthSetMixer(SynthHandle synth, const MixerCallbacks* mixer) noexcept
	{
		const bool none = mixer == nullptr
			|| (mixer->get_channel_count == nullptr && mixer->begin_block == nullptr
				&& mixer->submit_instance == nullptr && mixer->end_block == nullptr);
		if (none)
		{
			// The default mixer's one channel is reserved at creation, so this
			// cannot fail.
			synth->backend.setMixer(synth->default_mixer, synth->default_mixer.getChannelCount());
			synth->callback_mixer.reset();
			return SetMixerResult{.ok = true};
		}
		const bool complete = mixer->get_channel_count != nullptr && mixer->begin_block != nullptr
			&& mixer->submit_instance != nullptr && mixer->end_block != nullptr;
		if (!complete)
		{
			synth->logger.log(LogSeverity::error,
				"synthSetMixer: MixerCallbacks is partially populated; the previous mixer stays installed");
			return SetMixerResult{.error = SetMixerError::incomplete_callbacks};
		}
		const std::uint32_t channel_count = mixer->get_channel_count(mixer->context);
		if (channel_count == 0)
		{
			synth->logger.log(LogSeverity::error,
				"synthSetMixer: get_channel_count returned 0; the previous mixer stays installed");
			return SetMixerResult{.error = SetMixerError::invalid_channel_count};
		}
		// Allocate first, then install, so a failure leaves the previous mixer
		// in place.
		try
		{
			synth->backend.reserveOutputStage(channel_count);
		}
		catch (...)
		{
			synth->logger.log(LogSeverity::error,
				"synthSetMixer: allocating the output stage for {} channels failed",
				channel_count);
			return SetMixerResult{.error = SetMixerError::allocation_failure};
		}
		// The backend stops referencing the previous adaptor before it is
		// replaced: install the default mixer, then the new adaptor.
		synth->backend.setMixer(synth->default_mixer, synth->default_mixer.getChannelCount());
		synth->callback_mixer.emplace(*mixer);
		synth->backend.setMixer(*synth->callback_mixer, channel_count);
		return SetMixerResult{.ok = true};
	}

	StartResult synthStart(SynthHandle synth,
		const SoundProgram& program,
		std::uint64_t instance_seed,
		std::uint32_t onset_delay_base_ticks,
		ControlParams initial) noexcept
	{
		const std::expected<ChipInstanceHandle, StartError> result
			= synth->backend.start(program, instance_seed, onset_delay_base_ticks, initial);
		if (result.has_value())
			return StartResult{.instance = *result};
		// Pool exhaustion is an expected, recoverable condition that a consumer
		// handles by evicting or retrying, so only a rejected program warns.
		const LogSeverity severity
			= result.error() == StartError::invalid_program ? LogSeverity::warning : LogSeverity::debug;
		synth->logger.log(severity, "synthStart: failed with {}", getStartErrorName(result.error()));
		return StartResult{.error = result.error()};
	}

	bool synthIsComplete(SynthHandle synth, ChipInstanceHandle instance) noexcept
	{
		return synth->backend.isComplete(instance);
	}

	void synthRelease(SynthHandle synth, ChipInstanceHandle instance) noexcept { synth->backend.release(instance); }

	void synthSetGate(SynthHandle synth, ChipInstanceHandle instance, bool gate_on) noexcept
	{
		synth->backend.setGate(instance, gate_on);
	}

	void synthUpdateControlParams(SynthHandle synth, ChipInstanceHandle instance, ControlParams control) noexcept
	{
		synth->backend.updateControlParams(instance, control);
	}

	std::uint32_t synthGetBlocksPerBaseTick(SynthHandle synth, ChipInstanceHandle instance) noexcept
	{
		return synth->backend.getBlocksPerBaseTick(instance);
	}

	std::uint32_t synthEvaluateTick(SynthHandle synth,
		ChipInstanceHandle instance,
		shims::Span<ParameterBlock> blocks,
		shims::Span<TickSubBlockSpan> sub_block_spans) noexcept
	{
		return synth->backend.evaluateTick(instance,
			static_cast<std::span<ParameterBlock>>(blocks),
			static_cast<std::span<TickSubBlockSpan>>(sub_block_spans));
	}

	void synthApplyBlock(SynthHandle synth, const ParameterBlock& block) noexcept { synth->backend.applyBlock(block); }

	std::uint32_t synthGetChannelCount(SynthHandle synth) noexcept { return synth->backend.getChannelCount(); }

	void synthRender(SynthHandle synth, shims::Span<float> output) noexcept
	{
		synth->backend.render(static_cast<std::span<float>>(output));
	}
}
