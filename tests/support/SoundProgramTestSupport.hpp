#pragma once

#include "glirps/SoundProgram.hpp"
#include "glirps/Table.hpp"
#include "glirps/constants.hpp"
#include "glirps_golden/detail/program_builder.hpp"

#include <cstddef>
#include <cstdint>
#include <vector>

namespace glirps::test_support
{
	// Shared with the golden programs.
	using TestProgramStorage = golden::detail::ProgramStorage;
	using golden::detail::makeBoolTable;
	using golden::detail::makeFloatTable;
	using golden::detail::makeIntTable;
	using golden::detail::makeRowTable;
	using golden::detail::makeSegmentTable;
	using golden::detail::makeWaveformTable;
	using golden::detail::setScale;
	using golden::detail::setVoices;
	using golden::detail::storeValues;
	using golden::detail::toValueRanges;

	// Points `program` at `count` default voices in `storage`; edit them
	// through `storage.voice_storage`. See `setScale` for `program`.
	inline void resizeVoices(TestProgramStorage& storage, SoundProgram& program, std::size_t count)
	{
		storage.voice_storage.assign(count, VoiceProgram{});
		program.voices = storage.voice_storage.data();
		program.voice_count = static_cast<std::uint32_t>(storage.voice_storage.size());
	}

	// As the three-argument `resizeVoices`, targeting `storage.program`
	// itself.
	inline void resizeVoices(TestProgramStorage& storage, std::size_t count)
	{
		resizeVoices(storage, storage.program, count);
	}
}
