# The JavaScript binding: GLIRPS compiled to WebAssembly, and a TypeScript API.
# A project of its own, configured with Emscripten. See README.md.
cmake_minimum_required(VERSION 3.25)

project(glirps_js LANGUAGES CXX)

# The one Emscripten version the binding is built and tested with. The CI
# workflow installs the same one.
set(glirps_js_emscripten_version 7.0.1)
# The one major version of Node, for Emscripten, TypeScript, the tests, and the
# tools. The CI workflows install one release of it.
set(glirps_js_node_major 26)

if(NOT EMSCRIPTEN)
	message(FATAL_ERROR "The JavaScript binding needs Emscripten. Use the `wasm` preset; see README.md.")
endif()
if(NOT EMSCRIPTEN_VERSION VERSION_EQUAL glirps_js_emscripten_version)
	message(FATAL_ERROR
		"The JavaScript binding needs Emscripten ${glirps_js_emscripten_version}, not ${EMSCRIPTEN_VERSION}.")
endif()

find_program(GLIRPS_JS_NODE NAMES node
	NO_CMAKE_FIND_ROOT_PATH
	REQUIRED)
execute_process(COMMAND ${GLIRPS_JS_NODE} --version
	OUTPUT_VARIABLE glirps_js_node_version
	OUTPUT_STRIP_TRAILING_WHITESPACE
	COMMAND_ERROR_IS_FATAL ANY)
if(NOT glirps_js_node_version MATCHES "^v${glirps_js_node_major}\\.")
	message(FATAL_ERROR "The JavaScript binding needs Node ${glirps_js_node_major}, but "
		"${GLIRPS_JS_NODE} is ${glirps_js_node_version}. Set GLIRPS_JS_NODE to another one.")
endif()
# Emscripten would use the Node that comes with it. `EM_NODE_JS` replaces that.
# The launchers set it for every compile and link, whatever the shell has.
set(glirps_js_emscripten_launcher ${CMAKE_COMMAND} -E env "EM_NODE_JS=${GLIRPS_JS_NODE}")
set(CMAKE_CXX_COMPILER_LAUNCHER ${glirps_js_emscripten_launcher})
set(CMAKE_CXX_LINKER_LAUNCHER ${glirps_js_emscripten_launcher})

set(glirps_js_tsc ${CMAKE_CURRENT_SOURCE_DIR}/node_modules/typescript/bin/tsc)
if(NOT EXISTS ${glirps_js_tsc})
	message(FATAL_ERROR "The npm packages are missing. Run `npm ci` in ${CMAKE_CURRENT_SOURCE_DIR}.")
endif()

option(GLIRPS_JS_BROWSER_TEST "Also test in a headless browser" OFF)
set(GLIRPS_JS_BROWSER "" CACHE FILEPATH "The browser to test in: Chrome, Chromium, or Edge")
if(GLIRPS_JS_BROWSER_TEST)
	if(NOT GLIRPS_JS_BROWSER)
		unset(GLIRPS_JS_BROWSER CACHE)
		find_program(GLIRPS_JS_BROWSER NAMES google-chrome chromium chromium-browser msedge chrome
			PATHS
				"$ENV{ProgramFiles}/Google/Chrome/Application"
				"$ENV{ProgramFiles}/Microsoft/Edge/Application"
				"C:/Program Files (x86)/Microsoft/Edge/Application"
			NO_CMAKE_FIND_ROOT_PATH
			DOC "The browser to test in: Chrome, Chromium, or Edge")
	endif()
	if(NOT GLIRPS_JS_BROWSER OR NOT EXISTS "${GLIRPS_JS_BROWSER}")
		message(FATAL_ERROR "No browser found for the browser test. Set GLIRPS_JS_BROWSER.")
	endif()
endif()

# Before `add_subdirectory`, so the core is compiled with exception support too.
# `WASM_LEGACY_EXCEPTIONS=0` selects the standard `try_table` instructions
# instead of the deprecated `try`.
add_compile_options(-fwasm-exceptions -sWASM_LEGACY_EXCEPTIONS=0)
add_link_options(-fwasm-exceptions -sWASM_LEGACY_EXCEPTIONS=0)

add_subdirectory(../.. glirps)
# The binding and its release package have the library's version.
get_directory_property(glirps_js_version
	DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR}/../..
	DEFINITION glirps_VERSION)
if(NOT glirps_js_version)
	message(FATAL_ERROR "The version of the library was not found.")
endif()
# A development build adds a suffix to the version of its package, such as
# `-dev.abc1234`. Releases have none. It has the form of a pre-release and build
# metadata of Semantic Versioning.
set(GLIRPS_JS_VERSION_SUFFIX "" CACHE STRING
	"Appended to the version of the release package, such as -dev.abc1234")
if(NOT GLIRPS_JS_VERSION_SUFFIX MATCHES "^(-[0-9A-Za-z.-]+)?(\\+[0-9A-Za-z.-]+)?$")
	message(FATAL_ERROR "GLIRPS_JS_VERSION_SUFFIX is not of the form -dev.abc1234 or -dev+abc1234: ${GLIRPS_JS_VERSION_SUFFIX}")
endif()
set(glirps_js_package_version ${glirps_js_version}${GLIRPS_JS_VERSION_SUFFIX})

# The page and the worklet script go here, and are what a web server serves.
set(glirps_js_lib_dir ${CMAKE_CURRENT_BINARY_DIR}/lib)

add_executable(glirps_engine
	native/BusMixer.cpp
	native/Engine.cpp
	native/ProgramReader.cpp
	native/exports.cpp)
target_compile_features(glirps_engine PRIVATE cxx_std_20)
target_compile_options(glirps_engine PRIVATE -Wall -Wextra -Werror)
target_link_libraries(glirps_engine PRIVATE glirps::glirps)
set_target_properties(glirps_engine PROPERTIES
	OUTPUT_NAME glirps-engine
	SUFFIX .mjs
	RUNTIME_OUTPUT_DIRECTORY ${glirps_js_lib_dir})
target_link_options(glirps_engine PRIVATE
	--no-entry
	-sMODULARIZE=1
	-sEXPORT_ES6=1
	# `node` is for the tests, which run the engine outside a browser.
	-sENVIRONMENT=worklet,node
	-sFILESYSTEM=0
	# No `eval`, so pages with a strict content security policy can use it.
	-sDYNAMIC_EXECUTION=0
	# JavaScript reads the heap views anew on every use.
	-sALLOW_MEMORY_GROWTH=1
	# What the caller may pass in. The worklet supplies the wasm as bytes.
	-sINCOMING_MODULE_JS_API=wasmBinary,print,printErr
	-sEXPORTED_RUNTIME_METHODS=HEAPF32,HEAPF64
	# Names the libraries in the wasm file, for the package's notices.
	-Wl,-Map=${CMAKE_CURRENT_BINARY_DIR}/glirps-engine.map)

# The TypeScript, compiled into the build tree. The projects are the library,
# its worklet script, which runs without the DOM, and the tests.
file(GLOB glirps_js_typescript CONFIGURE_DEPENDS
	${CMAKE_CURRENT_SOURCE_DIR}/lib/*.ts
	${CMAKE_CURRENT_SOURCE_DIR}/lib/*.mts
	${CMAKE_CURRENT_SOURCE_DIR}/test/*.ts
	${CMAKE_CURRENT_SOURCE_DIR}/listen/*.ts)
set(glirps_js_tsconfigs
	${CMAKE_CURRENT_SOURCE_DIR}/tsconfig.base.json
	${CMAKE_CURRENT_SOURCE_DIR}/tsconfig.lib.json
	${CMAKE_CURRENT_SOURCE_DIR}/tsconfig.worklet.json
	${CMAKE_CURRENT_SOURCE_DIR}/tsconfig.test.json)
set(glirps_js_tsc_commands "")
foreach(project IN ITEMS lib worklet test)
	list(APPEND glirps_js_tsc_commands
		COMMAND ${GLIRPS_JS_NODE} ${glirps_js_tsc}
			--project ${CMAKE_CURRENT_SOURCE_DIR}/tsconfig.${project}.json
			--outDir ${CMAKE_CURRENT_BINARY_DIR})
endforeach()
add_custom_command(
	OUTPUT ${CMAKE_CURRENT_BINARY_DIR}/typescript.stamp
	${glirps_js_tsc_commands}
	COMMAND ${CMAKE_COMMAND} -E touch ${CMAKE_CURRENT_BINARY_DIR}/typescript.stamp
	DEPENDS ${glirps_js_typescript} ${glirps_js_tsconfigs}
	COMMENT "Checking and compiling the TypeScript"
	VERBATIM)

# The JavaScript knows the hash of the wasm file it was built with.
add_custom_command(
	OUTPUT ${glirps_js_lib_dir}/build-info.js
	COMMAND ${CMAKE_COMMAND}
		-DWASM_FILE=${glirps_js_lib_dir}/glirps-engine.wasm
		-DOUTPUT_FILE=${glirps_js_lib_dir}/build-info.js
		-P ${CMAKE_CURRENT_SOURCE_DIR}/cmake/write-build-info.cmake
	DEPENDS glirps_engine ${CMAKE_CURRENT_SOURCE_DIR}/cmake/write-build-info.cmake
	COMMENT "Recording the hash of the wasm file"
	VERBATIM)

add_custom_target(glirps_js ALL
	DEPENDS ${CMAKE_CURRENT_BINARY_DIR}/typescript.stamp ${glirps_js_lib_dir}/build-info.js)

configure_file(cmake/build-package.json package.json COPYONLY)
configure_file(listen/index.html listen/index.html COPYONLY)
configure_file(test/browser.html test/browser.html COPYONLY)

# The release package, in `package` in the build folder. It is made again by
# every build, as it names the commit that was built.
add_custom_target(glirps_js_package ALL
	COMMAND ${CMAKE_COMMAND}
		-DSOURCE_DIR=${CMAKE_CURRENT_SOURCE_DIR}
		-DBUILD_DIR=${CMAKE_CURRENT_BINARY_DIR}
		-DVERSION=${glirps_js_package_version}
		-DEMSCRIPTEN_DIR=${EMSCRIPTEN_ROOT_PATH}
		-DEMSCRIPTEN_VERSION=${EMSCRIPTEN_VERSION}
		-DNODE=${GLIRPS_JS_NODE}
		-P ${CMAKE_CURRENT_SOURCE_DIR}/cmake/make-package.cmake
	COMMENT "Making the release package"
	VERBATIM)
add_dependencies(glirps_js_package glirps_js)

enable_testing()
set(glirps_js_unit_tests
	test/program.test.js test/synth.test.js test/features.test.js test/controls.test.js test/golden.test.js test/buses.test.js test/alignment.test.js test/immediate.test.js test/skipped-frames.test.js)
add_test(NAME unit
	COMMAND ${GLIRPS_JS_NODE} --test ${glirps_js_unit_tests}
	WORKING_DIRECTORY ${CMAKE_CURRENT_BINARY_DIR})
# The same tests with the output stage off where a test names none, as before
# the stage existed. `test/play.ts` reads the variable.
add_test(NAME unit-output-stage-none
	COMMAND ${GLIRPS_JS_NODE} --test ${glirps_js_unit_tests}
	WORKING_DIRECTORY ${CMAKE_CURRENT_BINARY_DIR})
set_tests_properties(unit-output-stage-none PROPERTIES ENVIRONMENT GLIRPS_TEST_OUTPUT_STAGE=none)

# A short run of the benchmark, so that it keeps working. Its numbers mean
# nothing; see docs/benchmarks.md for how to measure.
add_test(NAME benchmark-smoke
	COMMAND ${GLIRPS_JS_NODE} test/benchmark.js --quick
	WORKING_DIRECTORY ${CMAKE_CURRENT_BINARY_DIR})

# The same tests, with the unpacked release package in place of the build.
set(glirps_js_package_test
	-DSOURCE_DIR=${CMAKE_CURRENT_SOURCE_DIR}
	-DBUILD_DIR=${CMAKE_CURRENT_BINARY_DIR}
	-DVERSION=${glirps_js_package_version}
	-DNODE=${GLIRPS_JS_NODE}
	-DTSC=${glirps_js_tsc})
add_test(NAME package
	COMMAND ${CMAKE_COMMAND} ${glirps_js_package_test}
		-DWORK_DIR=${CMAKE_CURRENT_BINARY_DIR}/package-test
		-P ${CMAKE_CURRENT_SOURCE_DIR}/cmake/test-package.cmake)

if(GLIRPS_JS_BROWSER_TEST)
	add_test(NAME browser
		COMMAND ${GLIRPS_JS_NODE} ${CMAKE_CURRENT_SOURCE_DIR}/tools/browser-test.mjs
			${GLIRPS_JS_BROWSER} ${CMAKE_CURRENT_BINARY_DIR})
	add_test(NAME package-browser
		COMMAND ${CMAKE_COMMAND} ${glirps_js_package_test}
			-DWORK_DIR=${CMAKE_CURRENT_BINARY_DIR}/package-test-browser
			-DBROWSER=${GLIRPS_JS_BROWSER}
			-P ${CMAKE_CURRENT_SOURCE_DIR}/cmake/test-package.cmake)
	set_tests_properties(browser package-browser PROPERTIES TIMEOUT 180)
endif()
