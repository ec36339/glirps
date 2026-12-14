# C++ coding rules

Rules for the C++ code that no tool checks. Formatting is defined by [`.clang-format`](.clang-format), and static analysis by [`.clang-tidy`](.clang-tidy). CI fails on any clang-tidy finding, and reports formatting findings without failing on them. To change code, follow them in the lines you touch.

A rule that a tool takes over is removed from this file. Numbers stay with their rules, so that reviews can cite them.

## Element access

1. Prefer a form without an index: a range-based `for` or an algorithm.
2. For an index known at compile time, use `get<I>`, `front()`, or `back()`.
3. Otherwise use `at()`, not `operator[]`.
4. Do not get around the bounds checks of clang-tidy with a form that is just as unchecked, such as `subspan(i, 1).front()`, `data()[i]`, or `*(begin() + i)`.
5. In a `noexcept` function, a failing `at()` ends the program. Validate an index that comes from outside the library before using it, so that bad input never causes a crash.

## Public headers

6. Do not use range views or range adaptors in public headers. They add to the compile time of every consumer.

The shape of the public API, and the rules for growing it without breaking consumers, are in [API conventions](docs/api-conventions.md).

## Rendering

7. Code on the render path keeps the guarantees of [real-time behavior](docs/INDEX.md#real-time-behavior): it does not allocate, lock, make a system call, or log.
8. A refactoring or a fix for a tool finding does not change rendered output. Never update a golden hash to make such a change pass.

## Suppressions

9. A new `NOLINT` comment names the checks that it suppresses, covers as little code as possible, and says why the code is right.

## Discarded results

10. To discard a `[[nodiscard]]` result on purpose in library code and tests, write `std::ignore = f();` and say in a comment why the result does not matter. Public headers and the examples in the documentation keep `(void)f();`, which works for consumers in any language mode. Before C++26 (P2968) the standard does not guarantee assignments to `std::ignore` from every type, but libstdc++, libc++, and the Microsoft STL all accept them.

## Running the checks

CI uses version 22 of both tools. On Linux, from the root of the repository:

```sh
# Formatting of the files that your commits add or modify.
bash .github/scripts/check-format.sh origin/develop

cmake --preset linux-debug
bash .github/scripts/check-tidy.sh out/build/linux-debug src tests examples
```

For the JavaScript binding, build it as described in [its README](extras/js/README.md), then run:

```sh
bash .github/scripts/check-tidy.sh --emscripten out/build/wasm extras/js/native
```
