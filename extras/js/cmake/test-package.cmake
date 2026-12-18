# Tests the release package as someone gets it: unpacked from the zip file,
# which takes the place of the build's `lib` folder under the compiled tests.
# So a file that the package lacks fails them.
#
# With BROWSER set, runs the browser test. Otherwise checks the package's
# content and types, and runs the tests in Node.
cmake_minimum_required(VERSION 3.25)

foreach(variable IN ITEMS SOURCE_DIR BUILD_DIR VERSION NODE TSC WORK_DIR)
	if("${${variable}}" STREQUAL "")
		message(FATAL_ERROR "${variable} is not set.")
	endif()
endforeach()

set(name glirps-js-${VERSION})
set(zip_file ${BUILD_DIR}/package/${name}.zip)

file(SHA256 ${zip_file} zip_sha256)
# Compared as bytes: reading the file as text would hide Windows line endings,
# which `sha256sum` rejects.
file(READ ${zip_file}.sha256 checksum HEX)
string(HEX "${zip_sha256}  ${name}.zip\n" expected_checksum)
if(NOT checksum STREQUAL expected_checksum)
	message(FATAL_ERROR "${zip_file}.sha256 does not match the zip file.")
endif()

file(REMOVE_RECURSE ${WORK_DIR})
file(ARCHIVE_EXTRACT INPUT ${zip_file} DESTINATION ${WORK_DIR})
file(GLOB top RELATIVE ${WORK_DIR} ${WORK_DIR}/*)
if(NOT top STREQUAL name)
	message(FATAL_ERROR "The zip file should hold one folder, ${name}, but holds: ${top}")
endif()
file(RENAME ${WORK_DIR}/${name} ${WORK_DIR}/lib)
file(COPY ${BUILD_DIR}/test ${BUILD_DIR}/listen ${BUILD_DIR}/package.json DESTINATION ${WORK_DIR})

function(run)
	execute_process(COMMAND ${ARGN} WORKING_DIRECTORY ${WORK_DIR} RESULT_VARIABLE result)
	if(NOT result EQUAL 0)
		message(FATAL_ERROR "Failed with ${result}: ${ARGN}")
	endif()
endfunction()

if(BROWSER)
	run(${NODE} ${SOURCE_DIR}/tools/browser-test.mjs ${BROWSER} ${WORK_DIR})
	return()
endif()

set(expected
	LICENSE
	README.md
	THIRD-PARTY-NOTICES.txt
	build-info.js
	build.json
	encode.js
	glirps-engine.mjs
	glirps-engine.wasm
	glirps.d.ts
	glirps.js
	limits.d.ts
	limits.js
	program.d.ts
	program.js
	protocol.js
	synth.d.ts
	synth.js
	validate.d.ts
	validate.js
	worklet.js)
file(GLOB_RECURSE actual LIST_DIRECTORIES true RELATIVE ${WORK_DIR}/lib ${WORK_DIR}/lib/*)
list(SORT expected)
list(SORT actual)
if(NOT actual STREQUAL expected)
	message(FATAL_ERROR "The package holds:\n${actual}\nbut should hold:\n${expected}")
endif()

file(READ ${WORK_DIR}/lib/build.json build)
string(JSON version GET "${build}" version)
string(JSON wasm_sha256 GET "${build}" wasmSha256)
file(SHA256 ${WORK_DIR}/lib/glirps-engine.wasm actual_wasm_sha256)
if(NOT version STREQUAL VERSION OR NOT wasm_sha256 STREQUAL actual_wasm_sha256)
	message(FATAL_ERROR "build.json does not describe this package:\n${build}")
endif()

# The pages that use the public API type check against the package alone.
file(COPY ${SOURCE_DIR}/listen/listen.ts DESTINATION ${WORK_DIR}/listen)
file(COPY ${SOURCE_DIR}/test/browser-page.ts DESTINATION ${WORK_DIR}/test)
file(WRITE ${WORK_DIR}/tsconfig.json
"{
	\"extends\": \"${SOURCE_DIR}/tsconfig.base.json\",
	\"compilerOptions\": { \"lib\": [\"es2022\", \"dom\"], \"types\": [], \"noEmit\": true, \"rootDir\": \".\" },
	\"files\": [\"listen/listen.ts\", \"test/browser-page.ts\"]
}
")
run(${NODE} ${TSC} --project ${WORK_DIR}/tsconfig.json)

run(${NODE} --test test/program.test.js test/synth.test.js test/features.test.js test/controls.test.js test/golden.test.js test/buses.test.js test/alignment.test.js test/immediate.test.js test/skipped-frames.test.js)
