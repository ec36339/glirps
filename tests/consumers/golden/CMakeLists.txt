# A project that checks its build of GLIRPS with the golden render checks,
# through FetchContent. By default it uses the checkout it is part of.
cmake_minimum_required(VERSION 3.24)

project(glirps_golden_consumer LANGUAGES CXX)

# `glirps::golden` raises the targets that link it to C++23.
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

if(NOT DEFINED FETCHCONTENT_SOURCE_DIR_GLIRPS)
	cmake_path(SET FETCHCONTENT_SOURCE_DIR_GLIRPS NORMALIZE "${CMAKE_CURRENT_SOURCE_DIR}/../../..")
endif()

set(GLIRPS_BUILD_GOLDEN ON)

include(FetchContent)
FetchContent_Declare(glirps
	GIT_REPOSITORY https://github.com/ec36339/glirps.git
	GIT_TAG develop)
FetchContent_MakeAvailable(glirps)

foreach(unwanted IN ITEMS glirps_tests glirps_tests_tsan hello-wav gtest glirps_docs glirps_benchmarks benchmark)
	if(TARGET ${unwanted})
		message(FATAL_ERROR "A consumer must not get the target `${unwanted}`.")
	endif()
endforeach()

add_executable(golden_parity main.cpp)
target_link_libraries(golden_parity PRIVATE glirps::golden)

enable_testing()
add_test(NAME golden_parity COMMAND golden_parity)
# CTest reports a skipped comparison as skipped, not as passed.
set_tests_properties(golden_parity PROPERTIES SKIP_RETURN_CODE 77)
