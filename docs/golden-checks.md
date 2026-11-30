# Golden render checks

If you build GLIRPS from source with your own compiler settings, such as architecture flags, LTO, or unity builds, you can check that build against the *golden hashes*, which GLIRPS's CI uses to detect changes in the sound. The `glirps::golden` target renders a fixed set of sound programs, the *golden cases*, and hashes their output.

## What a match shows

A match covers only the golden cases, compared as 16-bit PCM, with their fixed render settings. It does not show that your whole build renders the same output as the CI build. For example, the cases do not use the block renderer API directly.

## Setup

`glirps::golden` exists in source builds only: with `FetchContent` or `add_subdirectory`. An installed package does not have it. Releases up to `v0.1.1` do not have it. Until a later release, fetch a commit of `develop`.

Set `GLIRPS_BUILD_GOLDEN` before GLIRPS is added, and link the target to a test program of your own:

```cmake
set(GLIRPS_BUILD_GOLDEN ON)

include(FetchContent)
FetchContent_Declare(glirps
	GIT_REPOSITORY https://github.com/ec36339/glirps.git
	GIT_TAG <commit or tag>)
FetchContent_MakeAvailable(glirps)

add_executable(golden_parity golden_parity.cpp)
target_link_libraries(golden_parity PRIVATE glirps::golden)
```

Do not pass `FIND_PACKAGE_ARGS` here, as an installed package would be used instead of the sources.

The target links `glirps::glirps` and needs no test framework. It requires C++23, and CMake compiles the programs that link it as C++23. Programs that link only `glirps::glirps` still need only C++20.

## Interface

Include `<glirps_golden/golden.hpp>`. Everything is in the namespace `glirps::golden`.

| Name | Meaning |
| --- | --- |
| `cases()` | All golden cases. Each has a `name()` and an `expectedHash()` |
| `renderCaseHash(name)` | Renders the case called `name`. Returns a `std::expected` with the actual hash, or with a message that says why there is none |
| `hashes_comparable` | Whether the expected hashes can be compared with this build: Clang with libc++ on x86-64 Linux |

## The test

Run every case, even after a failure. Report a mismatch with the case name, the expected hash, and the actual hash, and report the error if rendering fails. Do not report a skipped comparison as a pass.

[The consumer test in the repository](https://github.com/ec36339/glirps/tree/develop/tests/consumers/golden) does this. It exits with 77 if the hashes cannot be compared, and tells CTest to report that as skipped:

```cmake
add_test(NAME golden_parity COMMAND golden_parity)
set_tests_properties(golden_parity PROPERTIES SKIP_RETURN_CODE 77)
```

CTest succeeds when a test is skipped. If your CI must compare the hashes, run the program directly, so that the exit code 77 fails the step.

## Compiler flags

### Making flags apply to the library

Flags that you set only on your test target, for example with `target_compile_options(golden_parity ...)`, do not reach the library. The test then does not check the library as built with those flags. Set them where the library gets them too:

- For the whole build, with `CMAKE_CXX_FLAGS`, or with variables such as `CMAKE_INTERPROCEDURAL_OPTIMIZATION` (LTO) and `CMAKE_UNITY_BUILD`, set before GLIRPS is added.
- For the library alone, with `target_compile_options(glirps PRIVATE ...)` after GLIRPS is added.

Use the same settings as the build that you ship.

### The golden code is affected too

`glirps::golden` is header-only, and it does not try to override your flags. Its code is compiled as part of your target, so the flags of your target can affect it. Its floating-point math is kept to a minimum. Still, consumer flags can affect both the library and the golden code, so a mismatch alone does not show which of the two caused it.

### Floating-point flags

GLIRPS compiles its library without floating-point contraction, so that the compiler does not fuse operations and change the output. With Clang on Linux, it adds `-ffp-contract=off` to the library's options:

- It comes after the flags in `CMAKE_CXX_FLAGS`, so it overrides a `-ffp-contract` setting there.
- Options that you add with `target_compile_options(glirps ...)` come after it, so they can turn contraction on again. This includes `-ffp-contract=fast`, and flags that imply it, such as `-ffast-math`.

Disabling contraction does not reverse everything that flags such as `-ffast-math` allow. They also let the compiler reorder and simplify floating-point operations, which can change the output with contraction off.

## Mismatches

A mismatch means that the output of this build differs from the expected output, as 16-bit PCM. It does not identify its cause. GLIRPS does not diagnose it. To narrow it down, you can build with the [setup of CI](#the-setup-of-ci) and then change one setting at a time.

`hashes_comparable` means that the hashes can be compared, not that they are guaranteed to match. Output also depends on things that it does not check, such as the compiler version, the math library, and the compiler flags. On other platforms, a comparison says nothing, but rendering the cases still finds errors.

## The setup of CI

CI compares the hashes with this setup, defined in [the CI workflow](https://github.com/ec36339/glirps/blob/develop/.github/workflows/ci.yml):

| Setting | Value |
| --- | --- |
| System | x86-64, GitHub's `ubuntu-24.04` runner image, with its math library |
| Compiler | Clang 22 from <https://apt.llvm.org> |
| Standard library | libc++ 22 |
| Build type | `Release` |
| Compiler flags | `-stdlib=libc++` |
| Linker flags | `-stdlib=libc++ -lc++abi` |
| Added by GLIRPS to the library | `-ffp-contract=off` |

## Compatibility

The goal is source compatibility, so that the interface can grow in small, non-breaking steps. Binary compatibility is not a goal.

- Only read the cases, through their member functions. Constructing a case or unpacking its fields is not supported.
- Case names, the number of cases, and hash values may change. Expected hashes change when the sound is deliberately changed. Take the hashes from the same sources as the library, and do not store copies of them.
- Nothing in the namespace `glirps::golden::detail`, or in the headers under `glirps_golden/detail/`, is covered.
