# Testing

The test suite combines deterministic unit tests, randomized reference-model
tests, a long stress harness, a libFuzzer harness, sanitizer and Valgrind runs,
coverage collection, package-consumer checks, and optional formatting and
static-analysis checks.

## Test layers

### Internal unit tests

`tests/test_hashmap.c` includes `hashmap_internal.h` and tests both the public
API and internal state. It covers:

- Basic insertion, lookup, update, removal, and reinsertion
- Tombstone reuse without duplicate keys
- Resizing and tombstone-heavy lookups
- Resize triggering, tombstone clearing, and tombstone reuse at the threshold
- Long collision chains across resizes and wraparound probing
- Deletion-heavy tombstone churn across repeated rounds
- Key ownership, empty keys, and mutable caller key buffers
- Reserve behavior, capacity growth, and same-capacity rehashing
- `hm_compact` no-op, success, and allocation-failure behavior
- Deterministic allocation-failure sweeps for create, insert, resize, reserve,
  tombstone reuse, and compact
- `NULL` argument handling
- SipHash-2-4 reference vectors: the 64 published messages, of lengths 0 to 63
  bytes, under the published key bytes 00 to 0f
- Crafted keys: 512 keys that share one bucket under the old FNV-1a hash must
  spread out in a 1,024-slot table, with total probe distance under 8 per key
- Seeds: two maps get different seeds, a map keeps its seed through clear and
  growth, and `hm_create` returns `NULL` when no random bytes are available

Because the internal test is built with `OPENHASH_TESTING`, allocation
wrappers can simulate failure after an exact number of successful allocations.
The same build fixes the seed through `hm_test_fix_seed`. Every map test runs
with 16 fixed seeds, so a layout-dependent failure reproduces, and then once
with random seeds. The random run prints no seed, so a failure there cannot be
replayed from the output. The fixed-seed runs exercise the same operations.

### Public API model test

`tests/test_hashmap_api.c` includes only the public `hashmap.h` header. It
checks public status values, null guards, iteration, empty/long/UTF-8/high-byte
keys, and runs a randomized operation sequence against a reference model. The
model tracks 64 keys and 10,000 steps per seed, mixing puts, removals, gets,
contains checks, reserve, compact, and clear.

By default it runs four fixed seeds. A specific seed can be supplied on the
command line:

```sh
./test_hashmap_api
./test_hashmap_api 0xdeadbeef
```

Failures print the active seed and the failed requirement. Seeds must be
nonzero 32-bit values, with leading zeroes or `0x` accepted by `strtoull`.

This test includes only the public header, so it cannot fix a map seed. Each
map it creates gets a random seed. The printed seed therefore reproduces the
operation sequence but not the table layout, which changes from run to run.

### Stress harness

`tests/stress_hashmap.c` runs a long randomized model test over 1,024 keys. The
default is 500,000 steps; the seed and step count are optional arguments:

```sh
make stress
./test_hashmap_stress 0x12345678 100000
./test_hashmap_stress 0x9e3779b9 500000
```

Operations include puts, removes, gets, contains, reserve, compact, clear, and
periodic full verification of every model key and `hm_foreach`. Like the API
model test, it uses random map seeds, so the printed seed reproduces the
operations but not the table layout. It prints the seed on success and on
failure. It is not part
of the default test target because it is intentionally long-running. It can
also be built through CMake with `-DOPENHASH_BUILD_STRESS=ON`.

### Fuzz harness

`fuzz/fuzz_hashmap.c` is a libFuzzer target with its own reference model of up
to 64 keys, key lengths up to 32 bytes, and 17 operation classes. It checks
operation statuses and `hm_size` against the model after every operation,
checks query results on get and contains operations, and verifies full
key/value agreement plus `hm_foreach` uniqueness and sums on traversal or
compaction operations and at the end of each input. Seed corpus files live in
`fuzz/corpus/`:

- `basic`: simple put/get/contains/compact/clear/foreach operations
- `unusual_keys`: empty, long, UTF-8, and high-bit bytes
- `collision_wrap`: 20 keys that share the last slot of a 32-slot table. Replayed
  with the fuzzer's seed, the longest probe is 19 slots and 19 keys wrap past
  the end of the table
- `retain_reserve`: reserve, clear, and reinsertion sequences

The fuzzer fixes the map seed to 0,0 through `hm_test_fix_seed`, so every input
replays the same layout. The Make and CMake builds define `OPENHASH_TESTING`
for that hook. The keys in `collision_wrap` collide only under that seed. If the
hash or the fuzzer seed changes, regenerate the file.

Run a bounded fuzz session with Clang:

```sh
make fuzz FUZZ_TIME=10
```

The Make target copies the corpus to `.fuzz-corpus` and runs with ASan and
UBSan. The fuzzer is not a library dependency and is disabled by default in
CMake (`-DOPENHASH_BUILD_FUZZER=ON` enables it when Clang is available).

### Package-consumer fixture

`tests/package/` is a standalone CMake project that calls
`find_package(openhash 2.0 CONFIG REQUIRED)` and links `openhash::openhash`. It
builds a C11 consumer and a C++11 consumer against an installed prefix. The
package-consumer CI job performs the install and runs both binaries.

### Sanitizers, Valgrind, and coverage

The Makefile provides:

```sh
make sanitize
make memcheck
```

`make sanitize` rebuilds and runs both default test binaries with ASan and
UBSan, then cleans artifacts. `make memcheck` runs both binaries under Valgrind
with leak checking and a failing exit code on errors. Both tools are optional
local dependencies.

CI collects GCC branch coverage separately for the internal test's copy of
`hashmap.c` and the library build used by the public API test, then uploads
the generated `.gcov` reports as an artifact. The coverage job discovers the
two `.gcno` files and requires exactly one match for each report rather than
assuming a full generated path. The reports are split because the internal
test compiles its own translation unit with `-DOPENHASH_TESTING`. Across the
two reports, remaining uncovered branches are primarily defensive overflow and
impossible-state guards that public inputs cannot reach. Each individual
report also shows paths exercised only by the other test binary.

### Formatting, static analysis, and warnings as errors

Optional development checks use `clang-format` and `clang-tidy`:

```sh
make format-check
make tidy
make werror
```

`make format` rewrites the tracked C and C++ sources in place. `make tidy`
runs the checks in `.clang-tidy` over the library, demo, tests, stress harness,
fuzz harness, benchmarks, and package consumers. `make werror` rebuilds the
test, stress, and benchmark targets with `-Werror`. CMake exposes the same
warnings-as-errors option as `-DOPENHASH_WARNINGS_AS_ERRORS=ON`.

## CI jobs

The workflow in `.github/workflows/ci.yml` runs:

- `build-and-test`: GCC and Clang on Linux, Clang on macOS, and MSVC on
  Windows, configured with warnings as errors and a benchmark smoke test
- `sanitizers`: Clang ASan and UBSan on Linux
- `coverage`: GCC branch coverage reports
- `quality`: clang-format check, clang-tidy, and Make warnings-as-errors build
- `fuzzing`: bounded libFuzzer run
- `package-consumer`: install, then build and run C and C++ consumers
- `linux-32-bit`: 32-bit Linux build and tests

When adding a check, verify that it fails for the corresponding defect before
relying on it. For randomized checks, record the seed printed on failure and
rerun it with the optional seed argument.
