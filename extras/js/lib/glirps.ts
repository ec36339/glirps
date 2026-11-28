/** GLIRPS in the browser. Import everything from this module. */

export { defaults, limits, type LimitName, type ValueRange } from './limits.js';
export {
	filterModes,
	interpolationModes,
	ProgramError,
	steppingModes,
	waveforms,
	type BitDepths,
	type Bounds,
	type Envelope,
	type Filter,
	type FilterMode,
	type FilterTables,
	type Gate,
	type GritProfile,
	type InterpolationMode,
	type NumberValue,
	type Pitch,
	type RandomRange,
	type Segment,
	type SoundProgram,
	type SteppingMode,
	type Table,
	type ValidationError,
	type Voice,
	type VoiceTables,
	type Waveform,
} from './program.js';
export {
	Synth,
	SynthError,
	type Controls,
	type CreateOptions,
	type DebugStats,
	type EndResult,
	type Program,
	type ScheduleOptions,
	type SoundInstance,
	type StartOptions,
	type SynthErrorCode,
} from './synth.js';
export { validateProgram, type ValidationResult } from './validate.js';
