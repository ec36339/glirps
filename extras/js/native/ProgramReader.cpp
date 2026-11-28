#include "ProgramReader.hpp"

#include "Layout.hpp"

#include <cstddef>
#include <cstdint>
#include <limits>

namespace glirps_js
{
	namespace
	{
		// Whether converting `value` to `Integer` is defined. False for NaN.
		template<typename Integer>
		bool fits(double value)
		{
			return value >= static_cast<double>(std::numeric_limits<Integer>::min())
				&& value <= static_cast<double>(std::numeric_limits<Integer>::max());
		}

		bool readVoice(std::span<const double, program_voice_size> values, glirps::VoiceProgram& voice)
		{
			// The core uses the waveform to select code, so it must be one of
			// the enumerators.
			const double waveform = values[0];
			if (!(waveform >= 0.0 && waveform <= static_cast<double>(glirps::Waveform::noise)))
				return false;
			voice.waveform = static_cast<glirps::Waveform>(static_cast<int>(waveform));
			voice.pulse_width = static_cast<float>(values[1]);
			voice.gain = static_cast<float>(values[2]);
			voice.envelope = glirps::EnvelopeSpec{.attack_seconds = static_cast<float>(values[3]),
				.decay_seconds = static_cast<float>(values[4]),
				.sustain_level = static_cast<float>(values[5]),
				.release_seconds = static_cast<float>(values[6])};
			return true;
		}
	}

	bool readProgram(std::span<const double> values, ProgramData& data)
	{
		if (values.size() < program_header_size)
			return false;
		const double voice_count_value = values[0];
		if (!(voice_count_value >= 1.0 && voice_count_value <= glirps::max_voices_per_instance))
			return false;
		const auto voice_count = static_cast<std::uint32_t>(voice_count_value);
		if (values.size() != program_header_size + std::size_t{voice_count} * program_voice_size)
			return false;

		const double semitone = values[1];
		const double cents = values[2];
		const double release_subtick = values[3];
		if (!fits<std::int32_t>(semitone) || !fits<std::int32_t>(cents) || !fits<std::uint32_t>(release_subtick))
			return false;

		data = ProgramData{};
		for (std::uint32_t v = 0; v < voice_count; ++v)
		{
			const auto record
				= values.subspan(program_header_size + std::size_t{v} * program_voice_size).first<program_voice_size>();
			if (!readVoice(record, data.voices.at(v)))
				return false;
		}

		glirps::SoundProgram& program = data.program;
		program.base_pitch
			= glirps::Pitch{.semitone = static_cast<std::int32_t>(semitone), .cents = static_cast<std::int32_t>(cents)};
		const auto release = static_cast<std::uint32_t>(release_subtick);
		program.gate = glirps::GateProgram{.has_release_subtick = release != 0, .release_subtick = release};
		program.output_gain = static_cast<float>(values[4]);
		program.voices = data.voices.data();
		program.voice_count = voice_count;
		return true;
	}
}
