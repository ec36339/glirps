// The module Emscripten generates; `native/exports.cpp` defines the functions.

export interface EngineModule {
	readonly HEAPF32: Float32Array;
	readonly HEAPF64: Float64Array;
	_gjs_create(sampleRate: number, oversampling: number): number;
	_gjs_scratch(): number;
	_gjs_load_program(count: number): number;
	_gjs_dispose_program(program: number): number;
	_gjs_start(program: number, seedLow: number, seedHigh: number, flags: number, pitchCents: number,
		cutoffHz: number, gainMultiplier: number): number;
	_gjs_update_controls(token: number, flags: number, resetFlags: number, pitchCents: number, cutoffHz: number,
		gainMultiplier: number): number;
	_gjs_set_grit_scale(scale: number): void;
	_gjs_set_gate(token: number, on: number): number;
	_gjs_stop(token: number): number;
	_gjs_take_ended(): number;
	_gjs_render(): number;
}

export interface EngineOptions {
	readonly wasmBinary: ArrayBuffer;
	readonly print: (text: string) => void;
	readonly printErr: (text: string) => void;
}

declare function createEngineModule(options: EngineOptions): Promise<EngineModule>;
export default createEngineModule;
