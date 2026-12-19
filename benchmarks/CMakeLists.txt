include(FetchContent)

FetchContent_Declare(
	benchmark
	GIT_REPOSITORY https://github.com/google/benchmark.git
	# The commit of v1.9.5, as a tag can be moved. A shallow clone cannot
	# fetch a commit by its hash.
	GIT_TAG 192ef10025eb2c4cdd392bc502f0c852196baa48
	FIND_PACKAGE_ARGS NAMES benchmark)

set(BENCHMARK_ENABLE_TESTING OFF CACHE BOOL "" FORCE)
set(BENCHMARK_ENABLE_GTEST_TESTS OFF CACHE BOOL "" FORCE)
set(BENCHMARK_ENABLE_INSTALL OFF CACHE BOOL "" FORCE)
set(BENCHMARK_INSTALL_DOCS OFF CACHE BOOL "" FORCE)
set(BENCHMARK_ENABLE_WERROR OFF CACHE BOOL "" FORCE)

FetchContent_MakeAvailable(benchmark)

if(NOT CMAKE_BUILD_TYPE STREQUAL "Release")
	message(STATUS "The benchmarks are built in a ${CMAKE_BUILD_TYPE} build. Only Release results are meaningful.")
endif()

add_executable(glirps_benchmarks
	ComponentBenchmarks.cpp
	ControlBenchmarks.cpp
	EngineBenchmarks.cpp
	main.cpp
	Pinning.hpp
	Registration.hpp
	Scenarios.hpp)

# Pinning to a core, the only code that differs by system. The top-level
# CMakeLists.txt adds this folder on Windows and Linux only.
if(WIN32)
	target_sources(glirps_benchmarks PRIVATE PinningWindows.cpp)
else()
	target_sources(glirps_benchmarks PRIVATE PinningLinux.cpp)
endif()

# `src/` gives the component benchmarks the private `impl/` headers.
target_include_directories(glirps_benchmarks PRIVATE ${PROJECT_SOURCE_DIR}/src)

target_link_libraries(glirps_benchmarks
	PRIVATE
		glirps::glirps
		glirps::golden
		benchmark::benchmark)

target_compile_features(glirps_benchmarks PRIVATE cxx_std_23)
target_compile_options(glirps_benchmarks PRIVATE ${glirps_compile_options})
