# Writes the module that holds the hash of the wasm file.
file(SHA256 "${WASM_FILE}" wasm_sha256)
file(WRITE "${OUTPUT_FILE}" "export const wasmSha256 = '${wasm_sha256}';\n")
