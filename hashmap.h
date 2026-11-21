#ifndef HASHMAP_H
#define HASHMAP_H

#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Opaque string-to-int map. Keys are NUL-terminated and owned by the map. */
struct hashmap;

enum hm_status {
    HM_OK = 0,
    HM_NOT_FOUND = 1,
    HM_INVALID_ARGUMENT = -1,
    HM_OUT_OF_MEMORY = -2,
    HM_CAPACITY_OVERFLOW = -3
};

/*
 * Visits one live entry during hm_foreach. key is borrowed for the duration
 * of the callback. Modifying or freeing the map during traversal is invalid.
 */
typedef void (*hm_visit_fn)(const char *key, int value, void *context);

/*
 * Creates an empty map with its own random hash seed. Returns NULL when
 * allocation fails or the operating system cannot provide random bytes.
 */
struct hashmap *hm_create(void);

/* Frees the map and all owned keys. Passing NULL is allowed. */
void hm_free(struct hashmap *h);

/* Returns the live entry count, or 0 when h is NULL. */
size_t hm_size(const struct hashmap *h);

/* Returns 1 when found, 0 when absent, and -1 when h or key is NULL. */
int hm_contains(const struct hashmap *h, const char *key);

/*
 * Returns HM_OK and writes *out_value when found.
 * Returns HM_NOT_FOUND without changing *out_value when absent.
 * Returns HM_INVALID_ARGUMENT when h, key, or out_value is NULL.
 */
enum hm_status hm_get(const struct hashmap *h, const char *key, int *out_value);

/*
 * Inserts or updates an entry and copies key.
 * Returns HM_INVALID_ARGUMENT when h or key is NULL.
 * A failed insertion does not add or update the entry. Allocation can fail
 * after an internal resize, so the layout and tombstone count may change.
 */
enum hm_status hm_put(struct hashmap *h, const char *key, int value);

/*
 * Removes an existing entry and frees its owned key.
 * Returns HM_INVALID_ARGUMENT when h or key is NULL.
 * Returns HM_NOT_FOUND when key is absent.
 */
enum hm_status hm_remove(struct hashmap *h, const char *key);

/*
 * Frees all owned keys and empties the map while retaining allocated storage.
 * Returns HM_INVALID_ARGUMENT when h is NULL.
 */
enum hm_status hm_clear(struct hashmap *h);

/*
 * Ensures capacity for at least min_entries live entries at the growth
 * threshold. Never shrinks. May rehash to clear tombstones when needed.
 * Returns HM_INVALID_ARGUMENT when h is NULL.
 * Returns HM_CAPACITY_OVERFLOW when that capacity cannot be represented.
 */
enum hm_status hm_reserve(struct hashmap *h, size_t min_entries);

/*
 * Rehashes the map at its current capacity to remove tombstones without
 * shrinking. Preserves all live entries. Returns HM_OK without allocating if
 * there are no tombstones. Returns HM_OUT_OF_MEMORY without modifying the map
 * when replacement storage cannot be allocated, and HM_INVALID_ARGUMENT when
 * h is NULL. Successful compaction takes O(capacity) time plus key hashing.
 */
enum hm_status hm_compact(struct hashmap *h);

/*
 * Visits every live entry in unspecified order. The map is read-only during
 * traversal and must not be modified or freed until hm_foreach returns.
 * context is passed to visit unchanged and may be NULL.
 * Returns HM_INVALID_ARGUMENT when h or visit is NULL.
 */
enum hm_status hm_foreach(const struct hashmap *h, hm_visit_fn visit,
                          void *context);

#ifdef __cplusplus
}
#endif

#endif
