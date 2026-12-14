# API Conventions

How the public API of GLIRPS is shaped, and the rules for growing it without breaking consumers. They apply to every function and type in `include/glirps/`. A change that breaks one of them needs a breaking release, and the changelog, `CHANGELOG.md`, says so.

## Compatibility

- **ABI compatibility:** a consumer binary built against an older release keeps working with a newer library without being rebuilt.
- **API compatibility:** a consumer's source built against an older release still compiles against a newer one and means the same.

Additions keep both. Removing or changing anything that is published breaks at least one.

## Language level

- Public headers need C++20. The library itself is built as C++23, so C++23 types, such as `std::expected`, are used inside but never in a public header.
- The API uses `glirps::shims::Span` and `glirps::shims::Array` in place of `std::span` and `std::array`.
- Public headers use no range views or range adaptors (rule 6 of `CODING_RULES.md`).

## Errors

- Public functions are `noexcept` unless their documentation says what they throw. The library reports errors with exceptions only for `std::bad_alloc` and for a failing `at()`.
- A function that can fail returns a result struct: trivially copyable, standard-layout, with an `explicit operator bool` that is true on success and an error enum that is meaningful only when it is false. A function that returns one reports allocation failure in it instead of throwing.
- An expired handle is safe to pass to any function, which then has no effect.

```cpp
const glirps::StartResult started = glirps::synthStart(synth, program, seed);
if (!started)
    return report(started.error);
```

## Callback structs

A consumer extension point, such as the mixer, is a struct of C-style function pointers and a `void*` context. Either all of its function pointers are set, or none, which selects the default.

## Parameters and queries

Settings and read-only information are reached through an enum key, not through a function per value:

| Purpose | Key enum | Typed keys | Functions |
| --- | --- | --- | --- |
| Parameters of a synth or a block renderer | `SynthParameter` | `ParameterKey<T>`, in `glirps::parameters` | set, get, apply |
| Read-only information about a synth | `SynthQuery` | `QueryKey<T>`, in `glirps::queries` | `synthQuery` |

- Setting a parameter checks the value and stages it. Applying (`synthApplyParameters`, `blockRendererApplyParameters`) makes every staged value take effect at once. Getting a parameter returns the applied value, never a staged one.
- A set that fails stages nothing, and its error is kept until the next apply, which reports it with the key that failed and applies nothing. Checking only the apply is enough, so set results are not `[[nodiscard]]`.
- A query answers from what has been applied. Its errors are a `QueryError`, and a query that needs a setting that has never been applied, such as the sample rate, reports `QueryError::not_configured`.
- `synthConfigure` and `blockRendererReconfigure` set the sample rate and the oversampling factor and apply every staged parameter with them.

```cpp
namespace gp = glirps::parameters;
glirps::synthSetParameter(synth, gp::sample_rate_hz, 44100u);
glirps::synthSetParameter(synth, gp::oversampling_factor, 8u);
if (const auto applied = glirps::synthApplyParameters(synth); !applied)
    return report(applied.error, applied.key);

if (const auto rate = glirps::synthGetParameter(synth, gp::sample_rate_hz))
    use(rate.value);  // std::uint32_t
```

```cpp
namespace gq = glirps::queries;
if (const auto limit = glirps::synthQuery(synth, gq::max_collision_free_tick_multiplier))
    multiplier = std::min(multiplier, limit.value);
```

### Two layers

- **Typed:** inline templates with plain names (`synthSetParameter`, `synthGetParameter`, `synthQuery`) take a typed key. The value type comes from the key, so a value of another type, or one that would narrow, does not compile: write `44100u`, not `44100`. Results carry the key's type.
- **Raw:** public non-template functions, one set per value type, named for that type: `synthSetParameterF64`, `synthGetParameterF64`, `synthQueryF64`, with more to come for other value types. They take the plain key enum and check every value at run time. They are the ABI, and they serve callers that cannot use templates or do not know the key at compile time: language bindings, editors, saved settings.

```cpp
// A binding forwards a number it received at run time.
const auto set = glirps::synthSetParameterF64(synth, static_cast<glirps::SynthParameter>(key), value);
```

The type is in the raw names because getters cannot be overloaded on their return type, and because a second setter overload would make existing calls with an integer argument ambiguous.

### Rules

1. Keys and error values are only appended. An existing value keeps its number and its meaning.
2. An unknown key gives a defined error (`unknown_key`), never undefined behavior. A key that an object does not have counts as unknown to it.
3. Each value type has its own pair of raw functions, named for the type. A new pair is an addition.
4. A key may gain raw functions for further value types. Every raw function that ever accepted a key keeps accepting it, with the same values and meaning, because inline template code in binaries built against older headers calls it directly. Moving a key to a new function changes only which function the template calls.
5. A raw function returns `type_mismatch` for a key it never accepted.
6. If a key's values outgrow an older function's type, that getter returns `not_representable` for such a value, never a rounded one.
7. The `T` of an existing typed key never changes.
8. Callers handle error values they do not know, for example with a default branch.
9. Every raw function checks values at run time: integral keys reject non-integral values, and every key checks its range, which NaN and infinities are outside of.
10. A set error is kept until the next apply.

## Frozen functions and deprecation

- A function that takes settings as arguments, such as `synthConfigure` and `blockRendererReconfigure`, is frozen: it keeps its signature, and new settings become parameters instead of new arguments.
- A function that is replaced is marked `[[deprecated]]` in one release and removed in a later breaking release. Its documentation names the replacement.
