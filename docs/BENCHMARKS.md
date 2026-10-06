# Benchmarks

`bench/bench_hashmap.c` is a small single-threaded benchmark runner for the
public API. It is intended for regression checks and design comparisons, not
for comparing different hash map libraries on equal terms.

## Running

With Make:

```sh
make bench
make bench BENCH_RUNS=10
```

`BENCH_RUNS` selects the number of samples per benchmark (default 5, maximum
100). The runner prints a compiler description, whether optimization was
enabled, disabled, or not reported for the compiler, and the median time over
the requested runs.

With CMake:

```sh
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release \
    -DOPENHASH_BUILD_BENCHMARKS=ON
cmake --build build --config Release
./build/openhash_bench 5
```

On multi-config generators, use the appropriate configuration path and run
the built `openhash_bench` executable. Build with `-O2` or another optimized
configuration. When tests and benchmarks are both enabled, CTest includes an
`openhash_bench_smoke` test that runs the benchmark once; CI uses this smoke
test on every build-matrix platform. The runner reports optimization as
disabled for GCC or Clang builds without optimization and as not reported for
compilers such as MSVC where the status is not exposed portably.

## Workloads

All keys and maps are prepared before the timed region unless noted. Each
benchmark returns a checksum so the compiler cannot eliminate the work, and
results print the median elapsed time, operation count, and nanoseconds per
operation.

| Benchmark | Timed work | Operations |
| --- | --- | --- |
| `insert_short_unreserved` | Insert 100,000 short keys without calling `hm_reserve`; includes growth rehashes | 100,000 |
| `insert_short_reserved` | `hm_reserve` for 100,000 keys, then insert 100,000 short keys | 100,000 |
| `lookup_hit_short` | Look up 100,000 present short keys | 100,000 |
| `lookup_miss_short` | Look up 100,000 absent short keys | 100,000 |
| `update_short` | Update existing keys at pseudo-random indices | 400,000 |
| `insert_long_unreserved` | Insert 10,000 keys of 256 bytes without reserving | 10,000 |
| `lookup_hit_long` | Look up 10,000 present 256-byte keys | 10,000 |
| `collision_heavy_insert` | Insert 512 keys forced into one bucket of a 1,024-slot table | 512 |
| `collision_heavy_lookup` | Look up 512 present and 512 absent keys in that collision chain | 1,024 |
| `delete_reinsert_churn` | Remove and reinsert 20,000 keys for 20 rounds | 800,000 |
| `compact_after_deletion` | Compact a 65,536-slot map holding 24,000 tombstones and 24,000 live entries | 1 |

For `compact_after_deletion`, one operation is reported, so the
`ns_per_op` column is the total time for one call in nanoseconds.

## Recorded results

Environment for the recorded run:

- Date: 2026-12-28
- Machine: x86_64, Intel Core Ultra 7 256V
- OS: Linux 6.18.48-gentoo-llvm
- Compiler: GCC 15.3.0 (Gentoo Hardened 15.3.0 p8) 15.3.0
- Command: `make bench BENCH_RUNS=5` (optimization enabled, `-O2`)

| Benchmark | Median ms | Operations | ns/op |
| --- | ---: | ---: | ---: |
| `insert_short_unreserved` | 15.698 | 100,000 | 156.98 |
| `insert_short_reserved` | 7.965 | 100,000 | 79.65 |
| `lookup_hit_short` | 2.097 | 100,000 | 20.97 |
| `lookup_miss_short` | 2.019 | 100,000 | 20.19 |
| `update_short` | 18.380 | 400,000 | 45.95 |
| `insert_long_unreserved` | 10.286 | 10,000 | 1,028.63 |
| `lookup_hit_long` | 4.689 | 10,000 | 468.87 |
| `collision_heavy_insert` | 0.378 | 512 | 738.07 |
| `collision_heavy_lookup` | 0.966 | 1,024 | 942.96 |
| `delete_reinsert_churn` | 63.896 | 800,000 | 79.87 |
| `compact_after_deletion` | 1.334 | 1 | 1,333,713.53 |

These values are a single-machine snapshot and will vary with compiler,
optimization flags, CPU frequency, and system load.

## Power-of-two masking comparison

The implementation uses power-of-two capacities and bucket masking instead of
integer modulo in the probe and rehash loops:

```c
size_t index = (size_t)hash & (capacity - 1);
index = (index + 1) & (capacity - 1);
```

To validate that change, the same benchmark source was compiled with GCC
15.3.0 at `-O2` against two otherwise identical copies of `hashmap.c`: one
using `% capacity` and one using `& (capacity - 1)`. Both were run with
`BENCH_RUNS=5` on the machine above. The results below are in nanoseconds per
operation; they are paired samples, not a rigorous statistical benchmark.

| Benchmark | Modulo ns/op | Mask ns/op | Observed change |
| --- | ---: | ---: | ---: |
| `insert_short_unreserved` | 180.73 | 154.49 | 14.5 percent lower |
| `insert_short_reserved` | 81.67 | 78.87 | 3.4 percent lower |
| `lookup_hit_short` | 23.88 | 20.67 | 13.4 percent lower |
| `lookup_miss_short` | 25.53 | 20.23 | 20.8 percent lower |
| `update_short` | 51.30 | 46.08 | 10.2 percent lower |
| `insert_long_unreserved` | 1,046.61 | 1,020.67 | 2.5 percent lower |
| `lookup_hit_long` | 479.20 | 463.65 | 3.2 percent lower |
| `collision_heavy_insert` | 2,029.82 | 737.61 | 63.7 percent lower |
| `collision_heavy_lookup` | 2,915.74 | 936.68 | 67.9 percent lower |
| `delete_reinsert_churn` | 97.84 | 77.91 | 20.4 percent lower |
| `compact_after_deletion` | 1,314,878.46 | 1,226,186.75 | noise, same algorithm |

The short-key lookups improved by roughly 13 to 21 percent, and collision-heavy
probing improved by roughly 64 to 68 percent (about 2.8 to 3.1 times faster)
because modulo operations are replaced by bitwise masks inside the probe loop.
`compact_after_deletion` rehashes once and its values are dominated by
call-to-call noise; both versions perform the same amount of work.

The load threshold, initial capacity, growth factor, hash function, and
tombstone policy were left unchanged. Any further tuning should be justified
by similar measurements rather than assumption.
