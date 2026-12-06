#pragma once

#include "glirps/SoundProgram.hpp"
#include "glirps/Table.hpp"
#include "glirps/constants.hpp"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <memory>
#include <optional>
#include <utility>
#include <vector>

// Builds sound programs that own their data. Internal: no compatibility is
// promised for anything in `detail`.
namespace glirps::golden::detail
{
	// Owns the data a program points to.
	class ProgramStorage
	{
	public:
		ProgramStorage() = default;
		ProgramStorage(const ProgramStorage&) = delete;
		ProgramStorage& operator=(const ProgramStorage&) = delete;
		ProgramStorage(ProgramStorage&&) = default;
		ProgramStorage& operator=(ProgramStorage&&) = default;
		~ProgramStorage() = default;

		// The program being built. Every pointer member is non-owning and
		// points into one of the backing members below.
		SoundProgram program;

		// Backing storage for `program.scale`.
		std::vector<std::int32_t> scale_storage;
		// Backing storage for `program.voices`.
		std::vector<VoiceProgram> voice_storage;

		// Per-table backing storage.
		std::deque<std::vector<Segment>> segment_storage;
		std::deque<std::vector<Waveform>> waveform_value_storage;
		std::deque<std::vector<ValueRange<std::int32_t>>> int_value_storage;
		std::deque<std::vector<ValueRange<float>>> float_value_storage;
		// `bool` value storage cannot use `std::vector<bool>`: it is a bitset
		// specialization with no contiguous storage.
		// NOLINTNEXTLINE(cppcoreguidelines-avoid-c-arrays, modernize-avoid-c-arrays): see above.
		std::deque<std::unique_ptr<bool[]>> bool_value_storage;
	};

	// Copies `values` into `storage` and returns a pointer to the copy, for
	// each stored value type of a `Table<Row>`.
	[[nodiscard]] inline const Waveform* storeValues(ProgramStorage& storage, std::vector<Waveform> values)
	{
		return storage.waveform_value_storage.emplace_back(std::move(values)).data();
	}

	[[nodiscard]] inline const ValueRange<std::int32_t>* storeValues(ProgramStorage& storage,
		std::vector<ValueRange<std::int32_t>> values)
	{
		return storage.int_value_storage.emplace_back(std::move(values)).data();
	}

	[[nodiscard]] inline const ValueRange<float>* storeValues(ProgramStorage& storage,
		std::vector<ValueRange<float>> values)
	{
		return storage.float_value_storage.emplace_back(std::move(values)).data();
	}

	[[nodiscard]] inline const bool* storeValues(ProgramStorage& storage, std::vector<bool> values)
	{
		// NOLINTNEXTLINE(cppcoreguidelines-avoid-c-arrays, modernize-avoid-c-arrays): see `bool_value_storage`.
		auto owned_values = std::make_unique<bool[]>(values.size());
		std::ranges::copy(values, owned_values.get());
		return storage.bool_value_storage.emplace_back(std::move(owned_values)).get();
	}

	// Builds a non-owning `Table<Row>` from explicit `segments` over the
	// value pool `values`, copying both into `storage`. `loop_start_subtick`
	// set makes the table loop to it.
	template<typename Row>
	[[nodiscard]] Table<Row> makeSegmentTable(ProgramStorage& storage,
		std::vector<Segment> segments,
		std::vector<TableValue<Row>> values,
		std::optional<std::uint32_t> loop_start_subtick = std::nullopt)
	{
		const auto segment_count = static_cast<std::uint32_t>(segments.size());
		const auto value_count = static_cast<std::uint32_t>(values.size());
		return Table<Row>{.segments = storage.segment_storage.emplace_back(std::move(segments)).data(),
			.segment_count = segment_count,
			.values = storeValues(storage, std::move(values)),
			.value_count = value_count,
			.loops = loop_start_subtick.has_value(),
			.loop_start_subtick = loop_start_subtick.value_or(0)};
	}

	// Builds the segment-table equivalent of a row table: `rows` as one
	// `step` segment holding each row for `ticks_per_value` effective ticks at
	// `tick_multiplier`, looping back to row `loop`. Looping to the last row
	// holds it.
	template<typename Row>
	[[nodiscard]] Table<Row> makeRowTable(ProgramStorage& storage,
		std::vector<TableValue<Row>> rows,
		std::uint32_t loop = 0,
		std::uint32_t ticks_per_value = 1,
		std::uint32_t tick_multiplier = 1)
	{
		const auto interval = static_cast<std::uint16_t>(ticks_per_value * subticks_per_base_tick / tick_multiplier);
		const Segment segment{.start_subtick = 0,
			.first_value = 0,
			.value_count = static_cast<std::uint16_t>(rows.size()),
			.interval_subticks = interval,
			.interpolation_mode = InterpolationMode::step};
		return makeSegmentTable<Row>(storage, {segment}, std::move(rows), loop * static_cast<std::uint32_t>(interval));
	}

	// Builds a `Table<Waveform>` row table; see `makeRowTable`.
	[[nodiscard]] inline Table<Waveform> makeWaveformTable(ProgramStorage& storage,
		std::vector<Waveform> rows,
		std::uint32_t loop = 0,
		std::uint32_t ticks_per_value = 1)
	{
		return makeRowTable<Waveform>(storage, std::move(rows), loop, ticks_per_value);
	}

	// Builds a `Table<bool>` row table; see `makeRowTable`.
	[[nodiscard]] inline Table<bool> makeBoolTable(ProgramStorage& storage,
		std::vector<bool> rows,
		std::uint32_t loop = 0,
		std::uint32_t ticks_per_value = 1)
	{
		return makeRowTable<bool>(storage, std::move(rows), loop, ticks_per_value);
	}

	// Returns `rows` as fixed `ValueRange`s, each replaced by its entry in
	// `random_values` where that entry is present.
	template<typename Row>
	[[nodiscard]] std::vector<ValueRange<Row>> toValueRanges(const std::vector<Row>& rows,
		const std::vector<std::optional<ValueRange<Row>>>& random_values)
	{
		std::vector<ValueRange<Row>> values;
		values.reserve(rows.size());
		std::size_t index = 0;
		for (const Row& row : rows)
		{
			const ValueRange<Row> fixed{.min = row, .max = row};
			values.push_back(index < random_values.size() ? random_values.at(index).value_or(fixed) : fixed);
			++index;
		}
		return values;
	}

	// Builds a `Table<std::int32_t>` row table; see `makeRowTable`. A
	// present `random_values` entry makes that row a random value.
	[[nodiscard]] inline Table<std::int32_t> makeIntTable(ProgramStorage& storage,
		const std::vector<std::int32_t>& rows,
		std::uint32_t loop = 0,
		std::uint32_t ticks_per_value = 1,
		const std::vector<std::optional<ValueRange<std::int32_t>>>& random_values = {})
	{
		return makeRowTable<std::int32_t>(storage, toValueRanges(rows, random_values), loop, ticks_per_value);
	}

	// Builds a `Table<float>` row table; see `makeRowTable`. A present
	// `random_values` entry makes that row a random value.
	[[nodiscard]] inline Table<float> makeFloatTable(ProgramStorage& storage,
		const std::vector<float>& rows,
		std::uint32_t loop = 0,
		std::uint32_t ticks_per_value = 1,
		const std::vector<std::optional<ValueRange<float>>>& random_values = {})
	{
		return makeRowTable<float>(storage, toValueRanges(rows, random_values), loop, ticks_per_value);
	}

	// Sets `program.scale`/`scale_count` from `scale`, copying it into
	// `storage`. `program` need not be `storage.program` itself: a helper
	// that returns a `SoundProgram` by value (copied out of `storage.program`
	// before this call) passes that copy here so the copy's own pointer is
	// set, not just the original's.
	inline void setScale(ProgramStorage& storage, SoundProgram& program, std::vector<std::int32_t> scale)
	{
		storage.scale_storage = std::move(scale);
		program.scale = storage.scale_storage.data();
		program.scale_count = static_cast<std::uint32_t>(storage.scale_storage.size());
	}

	// As the four-argument `setScale`, targeting `storage.program` itself.
	inline void setScale(ProgramStorage& storage, std::vector<std::int32_t> scale)
	{
		setScale(storage, storage.program, std::move(scale));
	}

	// Copies `voices` into `storage` and points `program` at them. See
	// `setScale` for `program`.
	inline void setVoices(ProgramStorage& storage, SoundProgram& program, std::vector<VoiceProgram> voices)
	{
		storage.voice_storage = std::move(voices);
		program.voices = storage.voice_storage.data();
		program.voice_count = static_cast<std::uint32_t>(storage.voice_storage.size());
	}

	// As the three-argument `setVoices`, targeting `storage.program` itself.
	inline void setVoices(ProgramStorage& storage, std::vector<VoiceProgram> voices)
	{
		setVoices(storage, storage.program, std::move(voices));
	}
}
