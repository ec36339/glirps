#include "impl/ExternalVoiceControl.hpp"

#include "glirps/constants.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>

namespace glirps::impl
{
	bool EnvelopeOverride::update(const EnvelopeOverrideChange& change) noexcept
	{
		if ((change.resets & change.flag) != 0)
		{
			active = false;
			return true;
		}
		if ((change.flags & change.flag) != 0 && std::isfinite(change.control))
		{
			value = clampToRange(change.control, change.floor, change.ceiling);
			active = true;
			return true;
		}
		return false;
	}

	void ExternalVoiceControl::apply(const VoiceControl& control, bool honour_resets) noexcept
	{
		const std::uint32_t resets = honour_resets ? control.reset_flags : 0;
		if ((resets & VoiceControlFlag::pitch_cents) != 0)
			pitch_cents = 0.0f;
		else if ((control.flags & VoiceControlFlag::pitch_cents) != 0 && std::isfinite(control.pitch_cents))
			pitch_cents = control.pitch_cents;
		if ((resets & VoiceControlFlag::pulse_width) != 0)
			pulse_width_offset = 0.0f;
		else if ((control.flags & VoiceControlFlag::pulse_width) != 0 && std::isfinite(control.pulse_width))
			pulse_width_offset = control.pulse_width;
		if ((resets & VoiceControlFlag::gain_multiplier) != 0)
			gain_multiplier = 1.0f;
		else if ((control.flags & VoiceControlFlag::gain_multiplier) != 0 && std::isfinite(control.gain_multiplier))
			gain_multiplier = control.gain_multiplier;
		if ((resets & VoiceControlFlag::waveform) != 0)
			waveform_active = false;
		else if ((control.flags & VoiceControlFlag::waveform) != 0 && isWaveformEnumerator(control.waveform))
		{
			waveform = control.waveform;
			waveform_active = true;
		}
		if ((resets & VoiceControlFlag::bypass_filter) != 0)
			bypass_filter_active = false;
		else if ((control.flags & VoiceControlFlag::bypass_filter) != 0)
		{
			bypass_filter = control.bypass_filter;
			bypass_filter_active = true;
		}
		if ((resets & VoiceControlFlag::gate) != 0)
			gate = true;
		else if ((control.flags & VoiceControlFlag::gate) != 0)
			gate = control.gate;
		if ((resets & VoiceControlFlag::ring_mod) != 0)
			ring_mod = true;
		else if ((control.flags & VoiceControlFlag::ring_mod) != 0)
			ring_mod = control.ring_mod;
		if ((resets & VoiceControlFlag::hard_sync) != 0)
			hard_sync = true;
		else if ((control.flags & VoiceControlFlag::hard_sync) != 0)
			hard_sync = control.hard_sync;
		if ((resets & VoiceControlFlag::restart_phase_on_gate) != 0)
			restart_phase_on_gate_active = false;
		else if ((control.flags & VoiceControlFlag::restart_phase_on_gate) != 0)
		{
			restart_phase_on_gate = control.restart_phase_on_gate;
			restart_phase_on_gate_active = true;
		}
		if ((resets & VoiceControlFlag::pitch_glide_seconds) != 0)
			pitch_glide_active = false;
		else if ((control.flags & VoiceControlFlag::pitch_glide_seconds) != 0
			&& std::isfinite(control.pitch_glide_seconds))
		{
			pitch_glide_seconds = std::clamp(control.pitch_glide_seconds, 0.0f, pitch_glide_seconds_ceiling);
			pitch_glide_active = true;
		}
		const auto changes = [&](std::uint32_t flag, float floor, float ceiling, float value)
		{
			return EnvelopeOverrideChange{.flag = flag,
				.floor = floor,
				.ceiling = ceiling,
				.control = value,
				.flags = control.flags,
				.resets = resets};
		};
		const std::array<bool, 4> changed{attack.update(changes(VoiceControlFlag::attack_seconds,
											  attack_seconds_floor,
											  attack_seconds_ceiling,
											  control.envelope.attack_seconds)),
			decay.update(changes(VoiceControlFlag::decay_seconds,
				fall_seconds_floor,
				fall_seconds_ceiling,
				control.envelope.decay_seconds)),
			sustain.update(changes(VoiceControlFlag::sustain_level,
				sustain_level_floor,
				sustain_level_ceiling,
				control.envelope.sustain_level)),
			release.update(changes(VoiceControlFlag::release_seconds,
				fall_seconds_floor,
				fall_seconds_ceiling,
				control.envelope.release_seconds))};
		if (std::ranges::any_of(changed, [](bool field_changed) { return field_changed; }))
			envelope_dirty = true;
	}

	EnvelopeSpec ExternalVoiceControl::envelopeOr(const EnvelopeSpec& authored) const noexcept
	{
		return EnvelopeSpec{.attack_seconds
			= attack.valueOr(authored.attack_seconds, attack_seconds_floor, attack_seconds_ceiling),
			.decay_seconds = decay.valueOr(authored.decay_seconds, fall_seconds_floor, fall_seconds_ceiling),
			.sustain_level = sustain.valueOr(authored.sustain_level, sustain_level_floor, sustain_level_ceiling),
			.release_seconds = release.valueOr(authored.release_seconds, fall_seconds_floor, fall_seconds_ceiling)};
	}
}
