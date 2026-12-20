# openhash

A small string-to-`int` hash map library written in ISO C11. It uses open addressing with linear probing and owns copies of its string keys.

## Features

- Linear probing with bounded searches
- Empty, occupied, and tombstone slot states
- Tombstone reuse without duplicate keys
- Dynamic growth at a conservative occupied-plus-tombstone limit below 75%
- Owned string keys and explicit cleanup
- Opaque public map type
- Status codes that distinguish invalid input, missing keys, allocation failure, and capacity limits
- Size, contains, clear, reserve, compaction, and callback traversal operations
- SipHash-2-4 hashing with a random 128-bit seed for each map
- Standard C11 with no external runtime dependencies; platform calls only fetch random seed bytes
- Supports empty, long, UTF-8, and high-bit byte string keys without embedded NUL bytes

## Requirements and portability

The supported baseline is a hosted ISO C11 implementation with 8-bit bytes and an exact 64-bit unsigned integer type (`uint64_t`). Compilation stops with an error if either requirement is unavailable. The only platform-specific code draws random seed bytes: `getentropy` on Linux and macOS, and `rand_s` on Windows. Linux needs glibc 2.25 or later, or musl. The provided CI workflow builds and tests with GCC and Clang on Linux, Clang on Intel macOS, MSVC on Windows, and GCC for 32-bit Linux.

The library is not internally synchronized. Callers must provide external synchronization if a map is shared between threads.

Keys are hashed with SipHash-2-4 using a 128-bit seed. `hm_create` draws the seed from the operating system, and each map keeps its own seed for its whole life. The probe layout and iteration order therefore differ between maps and between runs. `hm_create` returns `NULL` when no random bytes are available, because a predictable seed would give no protection. SipHash is a keyed hash, so an attacker who does not know the seed cannot choose keys that collide. It is not a cryptographic hash of the data, and the seed does not protect against code that can read the process memory. Keys are not wiped before the map frees them, and lookups compare keys with strcmp, which is not constant-time.

## Public API

```c
struct hashmap;

enum hm_status {
    HM_OK = 0,
    HM_NOT_FOUND = 1,
    HM_INVALID_ARGUMENT = -1,
    HM_OUT_OF_MEMORY = -2,
    HM_CAPACITY_OVERFLOW = -3
};

typedef void (*hm_visit_fn)(const char *key, int value, void *context);
```

### Status values

| Status | Meaning |
| --- | --- |
| `HM_OK` | Operation succeeded |
| `HM_NOT_FOUND` | Key is not present in the map |
| `HM_INVALID_ARGUMENT` | A required pointer is `NULL` or another argument is invalid |
| `HM_OUT_OF_MEMORY` | Memory allocation failed |
| `HM_CAPACITY_OVERFLOW` | The requested or required capacity cannot be represented |

### Functions

| Function | Behavior |
| --- | --- |
| `struct hashmap *hm_create(void)` | Creates an empty map with its own random seed. Returns `NULL` if allocation fails or the operating system cannot provide random bytes. |
| `void hm_free(struct hashmap *h)` | Frees the map and all owned keys. Accepts `NULL`. |
| `size_t hm_size(const struct hashmap *h)` | Returns the number of live entries, or `0` when `h` is `NULL`. |
| `int hm_contains(const struct hashmap *h, const char *key)` | Returns `1` if present, `0` if absent, and `-1` for invalid arguments. |
| `enum hm_status hm_get(const struct hashmap *h, const char *key, int *out_value)` | Stores the value and returns `HM_OK` when found. Returns `HM_NOT_FOUND` when absent and leaves `*out_value` unchanged. |
| `enum hm_status hm_put(struct hashmap *h, const char *key, int value)` | Inserts or updates an entry. Copies the key. Returns a status value. |
| `enum hm_status hm_remove(struct hashmap *h, const char *key)` | Removes an entry and frees its owned key. |
| `enum hm_status hm_clear(struct hashmap *h)` | Frees all owned keys and empties the map while retaining its allocated slot array. |
| `enum hm_status hm_reserve(struct hashmap *h, size_t min_entries)` | Ensures capacity for at least `min_entries` live entries at the growth threshold. Never shrinks. May clear tombstones when needed for headroom. |
| `enum hm_status hm_compact(struct hashmap *h)` | Rehashes at the current capacity to remove tombstones without shrinking. Preserves live entries, does not allocate when there are no tombstones, and leaves the map unchanged if allocation fails. |
| `enum hm_status hm_foreach(const struct hashmap *h, hm_visit_fn visit, void *context)` | Calls `visit` for each live entry in unspecified order. The order differs between maps and between runs. |

Keys are compared as NUL-terminated byte strings. Embedded NUL bytes are not supported. `hm_put` copies each new key, and the map frees that copy on removal, clear, or destruction. Because `hm_put` and `hm_get` copy and hash the whole key, callers that accept untrusted keys should bound key lengths themselves.

`hm_free` accepts `NULL`, and `hm_size(NULL)` returns `0`. `hm_contains` returns `-1` for invalid arguments. Every other function that accepts a map pointer returns `HM_INVALID_ARGUMENT` for `NULL` inputs; the `context` passed to `hm_foreach` may be `NULL`.

A failed `hm_put` does not insert or update the key. Allocation can fail after an internal resize has succeeded, so the map layout and tombstone count are not guaranteed to be unchanged by a failed insertion, though all existing entries remain valid.

`hm_compact` removes accumulated tombstones without changing the map capacity. It takes O(capacity) time plus key hashing on success, and returns `HM_OK` immediately without allocating when there are no tombstones. If allocation fails, the map and its tombstones are left unchanged.

During `hm_foreach`, keys are borrowed for the duration of the callback. The map must not be modified or freed until traversal finishes. Reading the map through const operations is allowed.

## Example

```c
#include <stdio.h>
#include "hashmap.h"

int main(void)
{
    struct hashmap *h = hm_create();
    if (h == NULL) {
        return 1;
    }

    if (hm_put(h, "cat", 3) != HM_OK) {
        hm_free(h);
        return 1;
    }

    int value = 0;
    enum hm_status status = hm_get(h, "cat", &value);
    if (status == HM_OK) {
        printf("cat = %d\n", value);
    }

    hm_free(h);
    return 0;
}
```

## Complexity

With a good hash distribution, lookup, insertion, and removal are expected O(1), and growth is amortized O(1) per insertion. Worst-case probing is O(capacity), plus time proportional to key length for hashing and comparison. Memory usage is O(capacity) for slots plus the total size of owned keys.

## Building with Make

| Command | Purpose |
| --- | --- |
| `make all` | Build `libopenhash.a` and the demo binary `./openhash` |
| `make test` | Build and run the internal and public API test suites |
| `make stress` | Build and run the long randomized stress test |
| `make bench` | Build and run the benchmark suite |
| `make memcheck` | Run both test suites under Valgrind |
| `make sanitize` | Run both test suites under ASan and UBSan, then clean build artifacts |
| `make fuzz` | Build the libFuzzer harness and run a bounded fuzzing session |
| `make format-check` | Check C and C++ formatting with `clang-format` |
| `make tidy` | Run `clang-tidy` static analysis |
| `make werror` | Build and test with warnings treated as errors |

Use `make stress STRESS_ARGS="0x12345678 100000"`, `make bench BENCH_RUNS=10`, or `make fuzz FUZZ_TIME=5` to pass arguments or set bounded run lengths. `make format` rewrites the tracked C and C++ sources in place.

Valgrind, Clang with libFuzzer, `clang-format`, and `clang-tidy` are optional and may not be available on every platform. Compiler sanitizers require GCC or Clang support.

## Building and installing with CMake

```sh
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --config Release
ctest --test-dir build -C Release --output-on-failure
cmake --install build --prefix /path/to/prefix
```

The installed CMake package exports the `openhash::openhash` target:

```cmake
find_package(openhash 2.0 CONFIG REQUIRED)
target_link_libraries(your_target PRIVATE openhash::openhash)
```

Set `-DOPENHASH_BUILD_TESTS=OFF` to disable test targets when embedding the project. Additional options are `-DOPENHASH_BUILD_STRESS=ON`, `-DOPENHASH_BUILD_BENCHMARKS=ON`, `-DOPENHASH_BUILD_FUZZER=ON` (requires Clang), and `-DOPENHASH_WARNINGS_AS_ERRORS=ON`.

## Testing

The default test suite combines internal tests with randomized model tests. The model tests give each map a random seed, so a printed seed reproduces the operations but not the table layout. The suite covers probing, collisions, wraparound, tombstone reuse, resizing, reserve and compaction behavior, clearing, iteration, key ownership, empty, long, UTF-8, and high-byte keys, error statuses, and allocation failures. Stress, fuzzer, sanitizer, Valgrind, coverage, package-consumer, and formatting or static-analysis checks are also available. CI runs the build matrix with warnings as errors, sanitizer, coverage, quality, bounded fuzzing, package-consumer, and 32-bit Linux jobs.

See [docs/TESTING.md](docs/TESTING.md) for test layers and commands, [docs/DESIGN.md](docs/DESIGN.md) for implementation details, and [docs/BENCHMARKS.md](docs/BENCHMARKS.md) for benchmark methodology and recorded results.

## Needs improvement

- Keys and the per-map seed are not wiped before memory is freed. The map is not suitable for scrubbing secrets from memory.
- Key lookup compares with `strcmp` and is not constant-time.
- `hm_create` may block until the operating system has entropy; there is no non-blocking or injectable entropy source in the public API.
- The API has no key-size limit; callers accepting untrusted keys must bound them.
- The defensive post-resize checks in `hm_put` are unreachable in normal use and are kept deliberately to guard future changes.
