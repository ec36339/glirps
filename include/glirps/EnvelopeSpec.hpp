#pragma once

/// @file
/// The amplitude envelope of a voice.

namespace glirps
{
	/// Envelope parameters in seconds.
	struct EnvelopeSpec
	{
		/// Linear rise from gate on to full level. The time to reach 99% of it.
		// NOLINTNEXTLINE(cppcoreguidelines-avoid-magic-numbers): a default value, named by its member.
		float attack_seconds = 0.002f;
		/// Exponential fall from full level to `sustain_level`. The time to come
		/// within 1% of it. With a sustain level that counts as 0, the time to
		/// reach 0.001 of full level (-60 dB). `GritProfile::enable_sid_decay_rate`
		/// makes it the time from full level to 0.001 of it, whatever the sustain
		/// level.
		// NOLINTNEXTLINE(cppcoreguidelines-avoid-magic-numbers): a default value, named by its member.
		float decay_seconds = 0.006f;
		/// Level held while the gate stays on, as a linear multiplier. A level of
		/// 0.001 (-60 dB) or less is silent and counts as 0.
		float sustain_level = 1.0f;
		/// Exponential fall after gate off, from the level the voice has then, in
		/// any phase. The time to fall from full level to 0.001 of it (-60 dB),
		/// where the voice counts as silent, so from a lower level it takes less.
		/// `GritProfile::release_from_sustain_level` measures it from
		/// `sustain_level` instead.
		// NOLINTNEXTLINE(cppcoreguidelines-avoid-magic-numbers): a default value, named by its member.
		float release_seconds = 0.006f;
	};
}
