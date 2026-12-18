#include "ProgramReader.hpp"

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <type_traits>
#include <utility>

namespace glirps_js
{
	namespace
	{
		constexpr std::uint32_t all_control_flags = glirps::ControlFlag::pitch_cents | glirps::ControlFlag::cutoff_hz
			| glirps::ControlFlag::gain_multiplier | glirps::ControlFlag::resonance_q
			| glirps::ControlFlag::filter_modes | glirps::ControlFlag::table_start_subticks
			| glirps::ControlFlag::pitch_glide_seconds;
		constexpr std::uint32_t all_voice_control_flags = glirps::VoiceControlFlag::pitch_cents
			| glirps::VoiceControlFlag::pulse_width | glirps::VoiceControlFlag::gain_multiplier
			| glirps::VoiceControlFlag::waveform | glirps::VoiceControlFlag::bypass_filter
			| glirps::VoiceControlFlag::gate | glirps::VoiceControlFlag::attack_seconds
			| glirps::VoiceControlFlag::decay_seconds | glirps::VoiceControlFlag::sustain_level
			| glirps::VoiceControlFlag::release_seconds | glirps::VoiceControlFlag::ring_mod
			| glirps::VoiceControlFlag::hard_sync | glirps::VoiceControlFlag::restart_phase_on_gate
			| glirps::VoiceControlFlag::start_phase | glirps::VoiceControlFlag::pitch_glide_seconds;

		// Reads the array in order. After the first failure, `ok` stays false and
		// every read returns zero.
		class Reader
		{
		public:
			explicit Reader(std::span<const double> values)
				: values_(values)
			{
			}

			[[nodiscard]] bool ok() const { return ok_; }
			[[nodiscard]] bool atEnd() const { return values_.empty(); }
			void fail() { ok_ = false; }

			double number()
			{
				if (!ok_ || values_.empty())
				{
					fail();
					return 0.0;
				}
				const double value = values_.front();
				values_ = values_.subspan(1);
				return value;
			}

			// A value that converting to `float` is defined for.
			float real()
			{
				const double value = number();
				if (std::isfinite(value) && std::abs(value) > static_cast<double>(std::numeric_limits<float>::max()))
				{
					fail();
					return 0.0f;
				}
				return static_cast<float>(value);
			}

			// A value that converting to `Integer` is defined for.
			template<typename Integer>
			Integer integer()
			{
				const double value = number();
				// False for NaN.
				if (!(value >= static_cast<double>(std::numeric_limits<Integer>::min())
						&& value <= static_cast<double>(std::numeric_limits<Integer>::max())))
				{
					fail();
					return Integer{};
				}
				return static_cast<Integer>(value);
			}

			// An integer from `low` to `high`, which fit in `std::uint32_t`.
			std::uint32_t within(std::uint32_t low, std::uint32_t high)
			{
				const auto value = integer<std::uint32_t>();
				if (value < low || value > high)
				{
					fail();
					return low;
				}
				return value;
			}

			bool flag() { return within(0, 1) != 0; }

			// For an enumeration whose enumerators are 0 to `last`. The core uses
			// such values to select code, so they must be one of them.
			template<typename Enum>
			Enum choice(Enum last)
			{
				return static_cast<Enum>(within(0, static_cast<std::uint32_t>(last)));
			}

		private:
			// The values not read yet.
			std::span<const double> values_;
			bool ok_ = true;
		};

		// Reads a set of filter responses, one bit each: bit `i` is entry `i` of
		// `filterModes` in `lib/program.ts`.
		glirps::FilterModeSet readFilterModes(Reader& reader)
		{
			constexpr std::uint32_t all_filter_modes = 0b1111U;
			const std::uint32_t modes = reader.within(0, all_filter_modes);
			const auto has = [modes](std::uint32_t bit) { return ((modes >> bit) & 1U) != 0; };
			return glirps::FilterModeSet{.lowpass = has(0), .bandpass = has(1), .highpass = has(2), .notch = has(3)};
		}

		template<typename Row>
		struct TableStorage
		{
			std::vector<glirps::Segment> segments;
			// Not a vector, because `std::vector<bool>` has no contiguous bools.
			// NOLINTNEXTLINE(cppcoreguidelines-avoid-c-arrays, modernize-avoid-c-arrays): see above.
			std::unique_ptr<glirps::TableValue<Row>[]> values;
		};

		template<typename Row>
		glirps::TableValue<Row> readValue(Reader& reader)
		{
			if constexpr (std::is_same_v<Row, glirps::Waveform>)
			{
				const auto value = reader.choice(glirps::Waveform::noise);
				reader.number();
				return value;
			}
			else if constexpr (std::is_same_v<Row, bool>)
			{
				const bool value = reader.flag();
				reader.number();
				return value;
			}
			else if constexpr (std::is_same_v<Row, float>)
			{
				const float min = reader.real();
				const float max = reader.real();
				return {min, max};
			}
			else
			{
				const auto min = reader.integer<Row>();
				const auto max = reader.integer<Row>();
				return {min, max};
			}
		}

		// Reads the rest of one table, after its target and voice.
		template<typename Row>
		void readTable(Reader& reader, ProgramData& data, glirps::Table<Row>& table)
		{
			// Each target has at most one table.
			if (table.enabled)
				reader.fail();
			const bool loops = reader.flag();
			const auto loop_start = reader.integer<std::uint32_t>();
			// `glirps::synthStart` checks that the table may restart so.
			const auto restart = reader.choice(glirps::TableRestart::any_voice_gate_on);
			const std::uint32_t segment_count = reader.within(1, max_segments_per_table);
			const std::uint32_t value_count = reader.within(1, max_values_per_table);
			if (!reader.ok())
				return;

			auto storage = std::make_shared<TableStorage<Row>>();
			storage->segments.resize(segment_count);
			// NOLINTNEXTLINE(cppcoreguidelines-avoid-c-arrays, modernize-avoid-c-arrays): see `TableStorage`.
			storage->values = std::make_unique<glirps::TableValue<Row>[]>(value_count);

			std::uint32_t first_value = 0;
			for (glirps::Segment& segment : storage->segments)
			{
				segment.start_subtick = reader.integer<std::uint32_t>();
				segment.first_value = first_value;
				segment.value_count = reader.integer<std::uint16_t>();
				segment.interval_subticks = reader.integer<std::uint16_t>();
				segment.interpolation_mode = reader.choice(glirps::InterpolationMode::exponential);
				first_value += segment.value_count;
				// The segments' values must lie in the pool.
				if (first_value > value_count)
					reader.fail();
				if (!reader.ok())
					return;
			}
			for (glirps::TableValue<Row>& value : std::span(storage->values.get(), value_count))
				value = readValue<Row>(reader);
			if (!reader.ok())
				return;

			table.enabled = true;
			table.segments = storage->segments.data();
			table.segment_count = segment_count;
			table.values = storage->values.get();
			table.value_count = value_count;
			table.loops = loops;
			table.loop_start_subtick = loop_start;
			table.restart = restart;
			data.tables.push_back(std::move(storage));
		}

		void readAnyTable(Reader& reader, ProgramData& data, std::uint32_t voice_count)
		{
			const auto target
				= static_cast<TableTarget>(reader.within(0, static_cast<std::uint32_t>(TableTarget::count) - 1));
			const bool is_filter_table = static_cast<std::uint32_t>(target) >= voice_table_target_count;
			const std::uint32_t voice = reader.within(0, is_filter_table ? 0 : voice_count - 1);
			if (!reader.ok())
				return;

			glirps::VoiceTables& tables = data.voices.at(voice).tables;
			glirps::FilterTables& filter = data.program.filter.tables;
			switch (target)
			{
			case TableTarget::waveform:
				readTable(reader, data, tables.waveform);
				break;
			case TableTarget::arpeggio:
				readTable(reader, data, tables.arpeggio);
				break;
			case TableTarget::pitch_slide:
				readTable(reader, data, tables.pitch_slide);
				break;
			case TableTarget::pitch_offset:
				readTable(reader, data, tables.pitch_offset);
				break;
			case TableTarget::pulse_width_delta:
				readTable(reader, data, tables.pulse_width_delta);
				break;
			case TableTarget::pulse_width:
				readTable(reader, data, tables.pulse_width);
				break;
			case TableTarget::gain:
				readTable(reader, data, tables.gain);
				break;
			case TableTarget::gate:
				readTable(reader, data, tables.gate);
				break;
			case TableTarget::cutoff:
				readTable(reader, data, filter.cutoff);
				break;
			case TableTarget::resonance:
				readTable(reader, data, filter.resonance);
				break;
			case TableTarget::count:
				reader.fail();
				break;
			}
		}

		void readBounds(Reader& reader, glirps::AccumulateBounds& bounds)
		{
			bounds.has_min = reader.flag();
			bounds.min = reader.real();
			bounds.has_max = reader.flag();
			bounds.max = reader.real();
		}

		void readLfo(Reader& reader, glirps::Lfo& lfo)
		{
			lfo.enabled = reader.flag();
			lfo.shape = reader.choice(glirps::LfoShape::random);
			lfo.hz = reader.real();
			lfo.depth = reader.real();
			lfo.phase = reader.real();
			lfo.delay_subticks = reader.integer<std::uint32_t>();
			lfo.fade_in_subticks = reader.integer<std::uint32_t>();
			// `glirps::synthStart` checks that the LFO may restart so.
			lfo.restart = reader.choice(glirps::TableRestart::any_voice_gate_on);
		}

		void readVoice(Reader& reader, glirps::VoiceProgram& voice, std::uint32_t voice_count)
		{
			voice.waveform = reader.choice(glirps::Waveform::noise);
			voice.pulse_width = reader.real();
			voice.gain = reader.real();
			voice.envelope.attack_seconds = reader.real();
			voice.envelope.decay_seconds = reader.real();
			voice.envelope.sustain_level = reader.real();
			voice.envelope.release_seconds = reader.real();
			voice.start_subtick = reader.integer<std::uint32_t>();

			// A source must be a voice of the program.
			const auto read_source = [&](bool& has_source, std::uint32_t& source)
			{
				const auto value = reader.integer<std::int32_t>();
				has_source = value >= 0;
				source = has_source ? static_cast<std::uint32_t>(value) : 0;
				if (has_source && source >= voice_count)
					reader.fail();
			};
			read_source(voice.has_ring_mod_source, voice.ring_mod_source);
			read_source(voice.has_hard_sync_source, voice.hard_sync_source);
			voice.bypass_filter = reader.flag();

			readBounds(reader, voice.tables.pitch_slide_bounds);
			readBounds(reader, voice.tables.pulse_width_delta_bounds);
			voice.restart_phase_on_gate = reader.flag();
			readLfo(reader, voice.lfos.pitch_offset);
			readLfo(reader, voice.lfos.pulse_width);
			readLfo(reader, voice.lfos.gain);
			voice.pitch_glide_seconds = reader.real();
		}
	}

	bool readProgram(std::span<const double> values, ProgramData& data)
	{
		Reader reader(values);
		data = ProgramData{};
		glirps::SoundProgram& program = data.program;

		const std::uint32_t voice_count = reader.within(1, glirps::max_voices_per_instance);
		program.base_pitch.semitone = reader.integer<std::int32_t>();
		program.base_pitch.cents = reader.integer<std::int32_t>();
		const auto release = reader.integer<std::uint32_t>();
		program.gate = glirps::GateProgram{.has_release_subtick = release != 0, .release_subtick = release};
		program.output_gain = reader.real();
		program.pitch_glide_seconds = reader.real();

		program.grit.tick_multiplier = reader.integer<std::uint32_t>();
		program.grit.stepping_mode = reader.choice(glirps::SteppingMode::round);
		program.grit.bit_depths.pitch = reader.integer<std::uint32_t>();
		program.grit.bit_depths.pulse_width = reader.integer<std::uint32_t>();
		program.grit.bit_depths.cutoff = reader.integer<std::uint32_t>();
		program.grit.bit_depths.resonance = reader.integer<std::uint32_t>();
		program.grit.bit_depths.gain = reader.integer<std::uint32_t>();
		program.grit.enable_sid_adsr_delay_bug = reader.flag();
		program.grit.enable_sid_decay_rate = reader.flag();
		program.grit.raised_sustain = reader.choice(glirps::RaisedSustain::sid_fall);
		program.grit.snap_sustain_changes = reader.flag();
		program.grit.release_from_sustain_level = reader.flag();
		program.grit.enable_sid_ring_mod = reader.flag();

		program.filter.modes = readFilterModes(reader);
		program.filter.cutoff_hz = reader.real();
		program.filter.resonance_q = reader.real();
		program.filter.saturation = reader.real();

		glirps::FilterKeyTracking& tracking = program.filter.key_tracking;
		tracking.amount = reader.real();
		tracking.reference_pitch.semitone = reader.integer<std::int32_t>();
		tracking.reference_pitch.cents = reader.integer<std::int32_t>();
		// A tracked voice must be a voice of the program.
		const auto tracked_voice = reader.integer<std::int32_t>();
		if (tracked_voice >= 0)
		{
			tracking.source = glirps::KeyTrackingSource::voice;
			tracking.voice = static_cast<std::uint32_t>(tracked_voice);
			if (tracking.voice >= voice_count)
				reader.fail();
		}

		readLfo(reader, program.filter.lfos.cutoff);

		const std::uint32_t scale_count = reader.within(0, program_max_scale_size);
		for (std::uint32_t i = 0; i < scale_count; ++i)
			data.scale.at(i) = reader.integer<std::int32_t>();
		program.scale = scale_count != 0 ? data.scale.data() : nullptr;
		program.scale_count = scale_count;

		for (std::uint32_t v = 0; v < voice_count && reader.ok(); ++v)
			readVoice(reader, data.voices.at(v), voice_count);

		const std::uint32_t table_count = reader.within(0, max_tables);
		for (std::uint32_t i = 0; i < table_count && reader.ok(); ++i)
			readAnyTable(reader, data, voice_count);

		program.voices = data.voices.data();
		program.voice_count = voice_count;
		return reader.ok() && reader.atEnd();
	}

	bool readControls(std::span<const double> values, glirps::ControlParams& controls, MixControls& mix)
	{
		Reader reader(values);
		controls = glirps::ControlParams{};
		mix = MixControls{};

		controls.flags = reader.within(0, all_control_flags);
		controls.reset_flags = reader.within(0, all_control_flags);
		controls.pitch_cents = reader.real();
		controls.cutoff_hz = reader.real();
		controls.gain_multiplier = reader.real();
		controls.resonance_q = reader.real();
		controls.filter_modes = readFilterModes(reader);
		controls.pitch_glide_seconds = reader.real();

		for (glirps::VoiceControl& voice : controls.voices)
		{
			voice.flags = reader.within(0, all_voice_control_flags);
			voice.reset_flags = reader.within(0, all_voice_control_flags);
			voice.pitch_cents = reader.real();
			voice.pulse_width = reader.real();
			voice.gain_multiplier = reader.real();
			voice.waveform = reader.choice(glirps::Waveform::noise);
			voice.bypass_filter = reader.flag();
			voice.gate = reader.flag();
			voice.envelope.attack_seconds = reader.real();
			voice.envelope.decay_seconds = reader.real();
			voice.envelope.sustain_level = reader.real();
			voice.envelope.release_seconds = reader.real();
			voice.ring_mod = reader.flag();
			voice.hard_sync = reader.flag();
			voice.restart_phase_on_gate = reader.flag();
			voice.start_phase = reader.real();
			voice.pitch_glide_seconds = reader.real();
		}
		controls.table_start_subticks = reader.integer<std::uint32_t>();
		mix.flags = reader.within(0, MixControlFlag::send_gain);
		mix.reset_flags = reader.within(0, MixControlFlag::send_gain);
		mix.send_gain = reader.real();
		return reader.ok() && reader.atEnd();
	}
}
