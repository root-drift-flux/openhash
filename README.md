# openhash

A hash map in C, built from scratch to sharpen my systems programming.
Open addressing with linear probing.

> **Status:** in progress. A learning project — I'm implementing this
> from the ground up to get fluent writing (not just reading) low-level C.

## Design

- **Open addressing, linear probing.** All entries live in one contiguous
  slot array rather than in per-bucket linked lists. On a collision, the
  insert probes forward to the next open slot. This keeps lookups
  cache-friendly, since probed slots are adjacent in memory.
- **Three slot states** — empty, occupied, tombstone. Tombstones mark
  deleted entries so a deletion doesn't break the probe chain that later
  lookups depend on. Insertion probes past tombstones to check for an
  existing key, then reuses the first tombstone it saw if the key is new.
- **Load-factor resizing** — when inserting a new key would bring occupied
  plus tombstone slots to at least 75% of capacity, the table doubles and
  all live entries are rehashed (clearing tombstones).
- **String keys, owned by the map.** Keys are copied on insert and freed
  on removal, so callers keep ownership of their own strings.
- **FNV-1a** 64-bit hashing with portable constants from `<stdint.h>`.
- **Standard C11, no POSIX extensions.** Key copying and resizing use only
  the ISO C standard library; capacity growth is checked for overflow.

## API

```c
hashmap *hm_create(void);
void     hm_free(hashmap *h);
int      hm_put(hashmap *h, const char *key, int value);
int      hm_get(hashmap *h, const char *key, int *out_value);
int      hm_remove(hashmap *h, const char *key);
```

## Building and testing

```sh
make all       # builds the demo binary (./openhash)
make test      # builds and runs the unit tests
make memcheck  # runs tests under valgrind
make sanitize  # runs tests under ASan/UBSan
```

## Roadmap

- [x] Core create / free
- [x] put / get / remove
- [x] Load-factor–triggered resize (rehash into a larger table)
- [x] Test suite + valgrind-clean
