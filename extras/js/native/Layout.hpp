#pragma once

#include <cstdint>

// What the C++ and the TypeScript sides of the binding agree on.
// `lib/protocol.ts` holds the TypeScript side. The two are built and shipped
// together.
namespace glirps_js
{
	// A sound program arrives as a flat array of numbers: the header, then one
	// record per voice.
	//
	// Header: voice count, base semitone, base cents, release subtick (0 for a
	// held sound), output gain.
	inline constexpr std::uint32_t program_header_size = 5;
	// Voice: waveform, pulse width, gain, attack, decay, sustain, release.
	inline constexpr std::uint32_t program_voice_size = 7;

	// Results of the engine's functions that can fail. Success is never
	// negative.
	inline constexpr int result_invalid = -1;
	inline constexpr int result_full = -2;
	inline constexpr int result_refused = -3;
}
