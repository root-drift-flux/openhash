# openhash

A small hash map library written in C, built from scratch to practice systems programming. It uses open addressing with linear probing.

> **Status:** In progress. This is a learning project focused on writing low-level C directly.

## Implementation

- **Collision handling:** Entries are stored in one contiguous slot array. Collisions probe forward to the next available slot, keeping lookup paths cache-friendly.
- **Deletion:** Slots use three states: empty, occupied, and tombstone. Removing an entry leaves a tombstone so later lookups do not stop early. Insertion searches past tombstones for an existing key, then reuses the first tombstone if the key is new.
- **Resizing:** When a new key would bring occupied-plus-tombstone usage to 75% of capacity, the table doubles and all live entries are rehashed. Resizing clears all tombstones.
- **Key ownership:** The map copies string keys on insert and frees them on removal. Callers keep ownership of their own strings.
- **Hashing:** 64-bit FNV-1a with portable constants from `<stdint.h>`.
- **Portability:** Standard ISO C11 with no POSIX extensions. Key copying and resizing use only the C standard library, and capacity growth is checked for overflow.

## API

| Function | Behavior |
| --- | --- |
| `hm_create()` | Creates an empty map. Returns `NULL` on allocation failure. |
| `hm_free(h)` | Frees the map and its keys. Accepts `NULL`. |
| `hm_put(h, key, value)` | Inserts or updates an entry. Returns `0` on success, `-1` on failure. |
| `hm_get(h, key, out_value)` | Retrieves a value. Returns `0` when found, `-1` otherwise. |
| `hm_remove(h, key)` | Removes an entry. Returns `0` when removed, `-1` otherwise. |

```c
hashmap *hm_create(void);
void     hm_free(hashmap *h);
int      hm_put(hashmap *h, const char *key, int value);
int      hm_get(hashmap *h, const char *key, int *out_value);
int      hm_remove(hashmap *h, const char *key);
```

## Building and testing

| Command | Purpose |
| --- | --- |
| `make all` | Build the demo binary (`./openhash`) |
| `make test` | Build and run the unit tests |
| `make memcheck` | Run the tests under Valgrind |
| `make sanitize` | Run the tests under ASan and UBSan |

## Roadmap

- [x] Core create and free
- [x] Put, get, and remove
- [x] Load-factor triggered resizing
- [x] Unit tests, Valgrind checks, and sanitizer checks
