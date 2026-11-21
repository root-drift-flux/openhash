# Design

OpenHash is a focused string-to-`int` hash map library written in ISO C11. This
document describes the data layout, invariants, and tradeoffs behind the
implementation in `hashmap.c`.

## Scope

The public API is deliberately narrow:

- Keys are NUL-terminated byte strings. Embedded NUL bytes are not supported.
- Values are `int`.
- The map owns a copy of every inserted key and frees those copies on removal,
  clear, and destruction.
- The map is not internally synchronized. Callers must provide external
  synchronization when sharing a map between threads.
- The map never shrinks automatically. Callers that want to discard tombstones
  after many deletions can call `hm_compact`.

## Data representation

The public type is an opaque forward declaration. The implementation uses:

```c
enum slot_state { SLOT_EMPTY, SLOT_OCCUPIED, SLOT_TOMBSTONE };

struct slot {
    char *key;
    int value;
    enum slot_state state;
};

struct hashmap {
    struct slot *slots;
    size_t capacity; /* Always a nonzero power of two. */
    size_t count;
    size_t tombstones;
    uint64_t seed[2]; /* Random hash key, fixed for the life of the map. */
};
```

`SLOT_EMPTY` terminates a linear probe sequence. `SLOT_OCCUPIED` holds a live
key and value. `SLOT_TOMBSTONE` marks a removed entry while keeping the probe
sequence intact: lookups and insertions continue past it instead of treating
it as the end of the chain.

Keys are copied into separately allocated buffers. Resizing and rehashing move
the `struct slot` values, and therefore the key pointers, without copying key
bytes.

## Invariants

The implementation maintains these invariants:

- `capacity` is always a nonzero power of two, starting at 16 and at least
  doubling when the table grows.
- `count` is the number of `SLOT_OCCUPIED` slots.
- `tombstones` is the number of `SLOT_TOMBSTONE` slots.
- Every live key appears exactly once. A slot marked occupied has a non-NULL
  owned key pointer; empty and tombstone slots do not own a key.
- `count + tombstones` never exceeds
  `max_entries_for_capacity(capacity) = capacity - capacity / 4 - 1`.
  For the initial capacity of 16 this limit is 11, keeping the occupied plus
  tombstone ratio below 75 percent and leaving at least one empty slot so
  probing always terminates.
- Reusing a tombstone does not increase `count + tombstones`; inserting a new
  key into an empty slot does. When `count + tombstones` is already at that
  limit, inserting a new key into an empty slot grows the table first.

## Hashing and probing

Hashing is SipHash-2-4 with 64-bit words and a 128-bit key. The key is the
map's `seed`, which `hm_create` fills from the operating system: `getentropy`
on Linux and macOS, and `rand_s` on Windows. The seed is fixed for the life of
the map, so every key keeps the same hash through resizes. Two maps use
different seeds, so their probe layouts and iteration orders differ. Seeds
also change from run to run, so the same keys produce different layouts in
different runs.

An attacker who does not know the seed cannot choose keys that collide, which
is what made unseeded FNV-1a vulnerable. SipHash is a keyed hash, not a
cryptographic hash of the data, and the seed does not protect against code that
can read the process memory.

Because every capacity is a power of two, bucket selection is
`(size_t)hash & (capacity - 1)` and linear probe steps use
`(index + 1) & (capacity - 1)`. This avoids integer division in the probe
loop.

A probe walks forward from the initial bucket, wrapping at the end of the slot
array:

- An `SLOT_EMPTY` slot ends the search.
- The first `SLOT_TOMBSTONE` seen is remembered as a candidate insertion slot.
- An `SLOT_OCCUPIED` slot with an equal key is a match.
- The walk is bounded by `capacity` iterations, so a malformed full table
  cannot cause an unbounded loop.

If the key is not found and an empty slot was reached, insertion reuses the
first tombstone seen, if any; otherwise it uses the empty slot. Checking the
whole probe path before reusing a tombstone is what prevents duplicate keys
when an existing entry lies beyond a tombstone.

## Operations

### Creation and destruction

`hm_create` allocates the `struct hashmap`, fills its seed from the operating
system,
and then allocates a zeroed array of 16 slots. A `calloc` result has
`SLOT_EMPTY` state, which is zero by definition of the enum. If the seed cannot
be obtained or either allocation fails, the partially created map is freed and
`NULL` is returned. A predictable fallback seed is never used.

`hm_free` releases every owned key in occupied slots, then the slot array and
the map. Passing `NULL` is allowed.

### Insertion and updates

`hm_put` first probes for an existing key. If found, it updates the value in
place without allocating or resizing. Otherwise it decides whether the probe
result reuses a tombstone. If it does not reuse a tombstone and
`count + tombstones` has reached the growth threshold, the table doubles in
capacity before inserting.

The new key is copied only after any resize succeeds. If the key-copy
allocation fails, the new key is not inserted or updated. A resize may already
have succeeded before that failure, so the layout and tombstone count are not
guaranteed to be unchanged by a failed insertion, but all existing entries
remain valid. The public API documents this behavior.

### Removal

`hm_remove` finds the live slot, frees its key, clears its pointer, changes the
state to `SLOT_TOMBSTONE`, decrements `count`, and increments `tombstones`.
Removal does not shrink or compact the table. Repeated removals and insertions
can accumulate tombstones until a grow, `hm_reserve`, or `hm_compact` rehashes
the table.

### Resizing and rehashing

`hm_resize` allocates a new zeroed slot array with `calloc`, rehashes every
occupied slot into it with the map's existing seed, and only then frees the old
array and updates the map.
The old map is therefore untouched if allocation fails. Rehashing preserves
the owned key pointers and clears all tombstones. The function checks the
requested capacity against `SIZE_MAX / sizeof(struct slot)` before allocating.

`capacity_for_entries` finds the smallest power-of-two capacity whose growth
threshold is at least the requested entry count. It reports failure instead of
overflowing when no representable capacity can satisfy the request.

### Reserving and compacting

`hm_reserve(h, min_entries)` computes the capacity needed for `min_entries`
live entries at the growth threshold. If that target is larger than the
current capacity, it resizes to the target. If the target already fits but
there are tombstones and `min_entries > count`, it rehashes at the current
capacity to clear tombstones and guarantee insertion headroom. It never
shrinks, and a request that is already satisfied without needing to clear
tombstones performs no allocation.

`hm_compact(h)` rehashes at the current capacity when tombstones exist. It
preserves capacity and all live entries while making every remaining slot
either empty or occupied. If there are no tombstones it returns `HM_OK`
without allocating. If allocation fails during the rehash, the map keeps its
old slot array, entries, and tombstones.

### Clearing and traversal

`hm_clear` frees all owned keys and resets every slot to `SLOT_EMPTY` while
retaining the allocated slot array and capacity.

`hm_foreach` scans all slots in array order and invokes the callback for each
occupied slot. Order is unspecified. Callbacks receive borrowed key pointers
valid only for the duration of the callback; they must not modify or free the
map during traversal. Passing a `NULL` context is allowed.

## Error handling and portability

The library compiles with ISO C11 and checks at compile time that bytes have
8 bits and that an exact 64-bit unsigned type (`uint64_t`) exists. It uses
`UINT64_C` for the SipHash constants so the hash does not depend on the width
of `unsigned long` or `size_t`. The message words are read byte by byte in
little-endian order, so the hash value does not depend on the host's byte
order.

The only platform calls fill the seed: `getentropy` on Linux and macOS, and
`rand_s` on Windows. A host that is neither Windows nor Unix-like stops
compilation with an error.

Every public function that takes a map validates required pointers and
returns a documented status for invalid arguments. Allocation and capacity
failures are reported separately as `HM_OUT_OF_MEMORY` and
`HM_CAPACITY_OVERFLOW`.

Under `OPENHASH_TESTING`, allocation macros route through small wrappers that
can fail after a configured number of successful allocations. This hook is
used by the internal tests to exercise every allocation failure point and is
not part of the public header or normal library build.

## Tradeoffs

Linear probing is simple, cache friendly, and has low per-operation overhead,
but collisions form contiguous clusters. The sub-75 percent occupied-plus-
tombstone threshold and tombstone reuse keep probe lengths bounded for normal
use. An
explicit `hm_compact` gives callers a way to reclaim tombstone overhead after
deletion-heavy workloads without making every removal shift entries or
rehash.

Using a power-of-two capacity allows masking instead of modulo in the probe
loop. Benchmarks in `docs/BENCHMARKS.md` record the measured effect of that
choice.

SipHash-2-4 costs more per short key than the FNV-1a hash it replaced, which
the benchmarks show. In return, a caller's keys cannot be chosen to fill one
bucket without knowing the map's seed. Lookups of 256-byte keys are faster
than they were with FNV-1a.

The capacity still doubles at the same load threshold; no load factor
change was made without measurements.
