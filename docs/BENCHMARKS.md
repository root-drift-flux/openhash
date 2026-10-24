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
| `crafted_key_insert` | Insert 512 crafted keys into a 1,024-slot table | 512 |
| `crafted_key_lookup` | Look up 512 present and 512 absent crafted keys | 1,024 |
| `delete_reinsert_churn` | Remove and reinsert 20,000 keys for 20 rounds | 800,000 |
| `compact_after_deletion` | Compact a 65,536-slot map holding 24,000 tombstones and 24,000 live entries | 1 |

The crafted keys were chosen to share one bucket under the unseeded FNV-1a
hash that openhash 1.0 used. Under the current SipHash-2-4 hash with a random
seed per map, they spread across the table. The crafted-key benchmarks
therefore measure how crafted keys behave now, not a collision chain.

For `compact_after_deletion`, one operation is reported, so the
`ns_per_op` column is the total time for one call in nanoseconds.

## Recorded results

Environment for the recorded runs:

- Date: 2026-12-28
- Machine: x86_64, Intel Core Ultra 7 256V, 8 logical CPUs
- OS: Linux 6.18.48-gentoo-llvm, musl libc
- Compiler: GCC 15.3.0 (Gentoo Hardened 15.3.0 p8)
- Build: `cc -std=c11 -Wall -Wextra -Wpedantic -O2 -g` on
  `bench/bench_hashmap.c` and `hashmap.c`, the same flags as `make bench`
- Load: other jobs were running on the machine. The one-minute load average
  before each invocation was between 5.9 and 7.2 on the 8 CPUs.

Method: the "FNV-1a" column is commit `71a9e9e`, the last commit before
SipHash, and the "SipHash-2-4" column is `hashmap.c` from `a2e8817`. Both
were built from `git archive` copies in a scratch directory and ran the same
renamed benchmark source. Each run was one invocation with `BENCH_RUNS=5`.
Invocations alternated between the two builds in ten pairs, and the order
within each pair flipped. Each figure is the median over the ten invocations
of each invocation's median.

A first pass of ten pairs, run while the load average reached 8.2, showed
up to 2.2 times spread on one FNV-1a row, so the comparison was repeated. The
repeat is recorded here. Its medians were within 5 percent of the first pass
on every row. The largest difference was 4.7 percent, on `update_short`.

| Benchmark | Operations | FNV-1a median ms | SipHash-2-4 median ms | FNV-1a ns/op | SipHash-2-4 ns/op | Change |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| `insert_short_unreserved` | 100,000 | 15.273 | 19.869 | 152.73 | 198.69 | +30.1 percent |
| `insert_short_reserved` | 100,000 | 8.149 | 10.450 | 81.50 | 104.50 | +28.2 percent |
| `lookup_hit_short` | 100,000 | 2.114 | 4.075 | 21.14 | 40.75 | +92.8 percent |
| `lookup_miss_short` | 100,000 | 2.048 | 4.219 | 20.48 | 42.19 | +106.0 percent |
| `update_short` | 400,000 | 18.371 | 26.352 | 45.92 | 65.89 | +43.5 percent |
| `insert_long_unreserved` | 10,000 | 10.239 | 7.197 | 1,023.82 | 719.67 | -29.7 percent |
| `lookup_hit_long` | 10,000 | 4.636 | 3.202 | 463.65 | 320.16 | -30.9 percent |
| `crafted_key_insert` | 512 | 0.372 | 0.043 | 727.36 | 84.75 | -88.3 percent |
| `crafted_key_lookup` | 1,024 | 0.961 | 0.041 | 938.19 | 39.70 | -95.8 percent |
| `delete_reinsert_churn` | 800,000 | 62.605 | 75.369 | 78.26 | 94.21 | +20.4 percent |
| `compact_after_deletion` | 1 | 1.267 | 1.614 | 1,267,313.96 | 1,613,974.57 | +27.4 percent |

Negative changes are faster and positive changes are slower.

Reading the table:

- Short keys are slower. Lookups of 7-byte keys went from about 21 ns to about
  41 ns for hits and from about 20 ns to about 42 ns for misses. Short-key
  inserts and updates cost 28 to 43 percent more. SipHash-2-4 does more work
  per short key than FNV-1a, and this is the cost of the protection.
- Long keys are faster. A 256-byte lookup fell from about 464 ns to about
  320 ns, and long-key inserts were 30 percent faster. FNV-1a multiplies once
  per byte, while SipHash-2-4 consumes 8 bytes per compression round. That is
  the likely reason; the code was not profiled to confirm it.
- The crafted-key rows show the intended effect. Under FNV-1a, these 512 keys
  formed one collision chain and cost about 730 ns per insert and about 940 ns
  per lookup. Under SipHash-2-4 they spread out, and the same operations take
  about 85 ns and 40 ns. These rows show that crafted keys no longer cluster.
  They do not show a general speedup.
- `compact_after_deletion` is 27 percent slower. Compaction rehashes 24,000
  live keys, so its time follows the per-key hash cost. `delete_reinsert_churn`
  is 20 percent slower, which is consistent with the same cause. Neither
  explanation was profiled.

These values are a single-machine snapshot and will vary with compiler,
optimization flags, CPU frequency, and system load.

## Power-of-two masking comparison

These measurements were taken with the FNV-1a hash, before the change to
SipHash-2-4. The masking still applies to the current code, but the hash
changed, so the collision rows below describe the old FNV-1a crafted keys
(then named `collision_heavy_insert` and `collision_heavy_lookup`). They do not
describe the current code. Use the recorded results above for current numbers.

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
| `collision_heavy_insert` (now `crafted_key_insert`) | 2,029.82 | 737.61 | 63.7 percent lower |
| `collision_heavy_lookup` (now `crafted_key_lookup`) | 2,915.74 | 936.68 | 67.9 percent lower |
| `delete_reinsert_churn` | 97.84 | 77.91 | 20.4 percent lower |
| `compact_after_deletion` | 1,314,878.46 | 1,226,186.75 | noise, same algorithm |

The short-key lookups improved by roughly 13 to 21 percent, and collision-heavy
probing improved by roughly 64 to 68 percent (about 2.8 to 3.1 times faster)
because modulo operations are replaced by bitwise masks inside the probe loop.
`compact_after_deletion` rehashes once and its values are dominated by
call-to-call noise; both versions perform the same amount of work.

The load threshold, initial capacity, growth factor, and tombstone policy were
left unchanged. The hash function changed in the SipHash-2-4 commit. Any further
tuning should be justified by similar measurements rather than assumption.
