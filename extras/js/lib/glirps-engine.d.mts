// The module Emscripten generates; `native/exports.cpp` defines the functions.

export interface EngineModule {
	readonly HEAPF32: Float32Array;
	readonly HEAPF64: Float64Array;
	_gjs_create(sampleRate: number, oversampling: number, busCount: number, alignment: number,
		outputStage: number): number;
	_gjs_bus_count(): number;
	_gjs_query(key: number): number;
	_gjs_scratch(): number;
	_gjs_load_program(count: number): number;
	_gjs_dispose_program(program: number): number;
	_gjs_control_scratch(): number;
	_gjs_start(program: number, seedLow: number, seedHigh: number, bus: number, sendBus: number, at: number,
		immediate: number, controls: number): number;
	_gjs_start_frame(program: number, at: number, immediate: number): number;
	_gjs_call_frame(token: number, isStop: number, at: number): number;
	_gjs_update_controls(token: number, controls: number): number;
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
