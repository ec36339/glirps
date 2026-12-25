# Makes the release package from a finished build: a zip file with what a web
# page needs, and a file with its SHA-256.
#
# SOURCE_DIR is `extras/js`, and BUILD_DIR its build folder. VERSION is the
# version of the library, with the suffix of a development build if it has one.
# EMSCRIPTEN_DIR is the Emscripten that made the build, and NODE the Node that
# makes the zip file.
cmake_minimum_required(VERSION 3.25)

foreach(variable IN ITEMS SOURCE_DIR BUILD_DIR VERSION EMSCRIPTEN_DIR EMSCRIPTEN_VERSION NODE)
	if("${${variable}}" STREQUAL "")
		message(FATAL_ERROR "${variable} is not set.")
	endif()
endforeach()

set(name glirps-js-${VERSION})
set(package_dir ${BUILD_DIR}/package)
set(staging_dir ${package_dir}/staging/${name})
file(REMOVE_RECURSE ${package_dir})
file(MAKE_DIRECTORY ${staging_dir})

# The JavaScript and wasm of a page, and the declarations of the public modules.
set(runtime_files
	build-info.js
	encode.js
	glirps.js
	glirps-engine.mjs
	glirps-engine.wasm
	limits.js
	program.js
	protocol.js
	synth.js
	validate.js
	worklet.js)
set(declaration_files
	glirps.d.ts
	limits.d.ts
	program.d.ts
	synth.d.ts
	validate.d.ts)
foreach(file IN LISTS runtime_files declaration_files)
	file(COPY ${BUILD_DIR}/lib/${file} DESTINATION ${staging_dir})
endforeach()
file(COPY ${SOURCE_DIR}/../../LICENSE DESTINATION ${staging_dir})

# The commit that was built. A build with local changes says so. The
# files in the zip file have the time of the commit, or if it is not known, the
# earliest time that a zip file can hold: the start of 1980.
set(commit unknown)
set(commit_time 315532800)
find_program(git_program NAMES git NO_CMAKE_FIND_ROOT_PATH)
if(git_program)
	execute_process(COMMAND ${git_program} -C ${SOURCE_DIR} rev-parse HEAD
		OUTPUT_VARIABLE head OUTPUT_STRIP_TRAILING_WHITESPACE
		RESULT_VARIABLE head_result ERROR_QUIET)
	execute_process(COMMAND ${git_program} -C ${SOURCE_DIR} status --porcelain
		OUTPUT_VARIABLE changes OUTPUT_STRIP_TRAILING_WHITESPACE
		RESULT_VARIABLE status_result ERROR_QUIET)
	if(head_result EQUAL 0 AND status_result EQUAL 0)
		set(commit ${head})
		if(NOT changes STREQUAL "")
			string(APPEND commit "-dirty")
		endif()
		# A signature, which the user may have git show, would precede the time.
		execute_process(COMMAND ${git_program} -c log.showSignature=false -C ${SOURCE_DIR}
				log -1 --format=%ct HEAD
			OUTPUT_VARIABLE commit_time OUTPUT_STRIP_TRAILING_WHITESPACE
			COMMAND_ERROR_IS_FATAL ANY)
	endif()
endif()

file(SHA256 ${staging_dir}/glirps-engine.wasm wasm_sha256)
file(WRITE ${staging_dir}/build.json
"{
	\"version\": \"${VERSION}\",
	\"commit\": \"${commit}\",
	\"emscripten\": \"${EMSCRIPTEN_VERSION}\",
	\"wasmSha256\": \"${wasm_sha256}\"
}
")

# The README of the package is the part of the binding's README that is about
# using it. Its links lead to files in the package, or to the repository at the
# commit that was built.
file(READ ${SOURCE_DIR}/README.md readme)
string(FIND "${readme}" "\n## Building\n" building)
if(building EQUAL -1)
	message(FATAL_ERROR "The README has no `Building` section.")
endif()
string(SUBSTRING "${readme}" 0 ${building} readme)

if(commit MATCHES "^([0-9a-f]+)")
	set(ref ${CMAKE_MATCH_1})
else()
	# The tag of the release, without the suffix of a development build.
	string(REGEX REPLACE "[-+].*$" "" release_version "${VERSION}")
	set(ref v${release_version})
endif()
string(REGEX REPLACE "lib/([a-z-]+)\\.ts" "\\1.d.ts" readme "${readme}")
string(REPLACE "](../../" "](https://github.com/ec36339/glirps/blob/${ref}/" readme "${readme}")

# A marker replaces the `]` of each link, as an unmatched one would join the
# items of a CMake list.
string(REPLACE "](" "(link:" marked "${readme}")
string(REGEX MATCHALL "\\(link:[^)]*\\)" links "${marked}")
foreach(link IN LISTS links)
	string(REGEX REPLACE "^\\(link:|\\)$" "" target "${link}")
	if(NOT target MATCHES "^(https://|#)" AND NOT EXISTS ${staging_dir}/${target})
		message(FATAL_ERROR "The package has no file for the README's link to ${target}.")
	endif()
endforeach()
file(WRITE ${staging_dir}/README.md "${readme}")

# Third-party code is linked into the wasm file. The linker's map names the
# libraries it came from, and each of them needs to be covered by the notices.
set(covered_libraries
	libglirps # The library itself.
	libc libemcc-wasmsjlj libnoexit # Emscripten, with musl.
	libc++-wasmexcept libc++abi-wasmexcept libunwind-wasmexcept libclang_rt.builtins # LLVM.
	libdlmalloc)
file(READ ${BUILD_DIR}/glirps-engine.map map)
string(REGEX MATCHALL "[A-Za-z0-9_+.-]+\\.a\\(" libraries "${map}")
list(TRANSFORM libraries REPLACE "\\.a\\($" "")
list(REMOVE_DUPLICATES libraries)
if(NOT "libglirps" IN_LIST libraries)
	message(FATAL_ERROR "The linker map does not name the libraries in the form expected.")
endif()
foreach(library IN LISTS libraries)
	if(NOT library IN_LIST covered_libraries)
		message(FATAL_ERROR
			"The wasm file contains code from ${library}, which the third-party notices do not cover.")
	endif()
endforeach()

set(notices_file ${staging_dir}/THIRD-PARTY-NOTICES.txt)
file(WRITE ${notices_file}
"Third-party notices

GLIRPS has the license in the file LICENSE. The files glirps-engine.mjs and
glirps-engine.wasm also contain code from Emscripten ${EMSCRIPTEN_VERSION} and the libraries
that come with it. Their notices follow.
")

function(append_notice title text)
	string(REPEAT "=" 78 rule)
	file(APPEND ${notices_file} "\n${rule}\n${title}\n${rule}\n\n${text}")
endfunction()

function(append_license_file title path)
	file(READ ${EMSCRIPTEN_DIR}/${path} text)
	append_notice("${title}" "${text}")
endfunction()

append_license_file("Emscripten" LICENSE)
append_license_file("musl" system/lib/libc/musl/COPYRIGHT)
append_license_file("LLVM: libc++" system/lib/libcxx/LICENSE.TXT)
append_license_file("LLVM: libc++abi" system/lib/libcxxabi/LICENSE.TXT)
append_license_file("LLVM: libunwind" system/lib/libunwind/LICENSE.TXT)
append_license_file("LLVM: compiler-rt" system/lib/compiler-rt/LICENSE.TXT)

# dlmalloc states its terms in its source.
file(READ ${EMSCRIPTEN_DIR}/system/lib/dlmalloc.c dlmalloc)
string(REGEX MATCH
	"This is a version \\(aka dlmalloc\\)[^\n]*\n[^\n]*public domain[^\n]*\n[^\n]*publicdomain/zero/1\\.0/"
	dlmalloc_terms "${dlmalloc}")
if(dlmalloc_terms STREQUAL "")
	message(FATAL_ERROR "The terms of dlmalloc were not found in its source.")
endif()
append_notice("dlmalloc" "${dlmalloc_terms}\n")

set(zip_file ${package_dir}/${name}.zip)
# Not `cmake -E tar`, whose zip files also depend on the files' times, order,
# modes, and owner, and on the time zone and the machine's CMake.
execute_process(COMMAND ${NODE} ${SOURCE_DIR}/tools/make-zip.mjs ${staging_dir} ${zip_file} ${commit_time}
	COMMAND_ERROR_IS_FATAL ANY)
# In the format of `sha256sum`, which needs Unix line endings.
file(SHA256 ${zip_file} zip_sha256)
file(CONFIGURE OUTPUT ${zip_file}.sha256 CONTENT "${zip_sha256}  ${name}.zip\n" NEWLINE_STYLE UNIX)
