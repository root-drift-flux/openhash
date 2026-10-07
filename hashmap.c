#include <limits.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#include "hashmap_internal.h"

#if CHAR_BIT != 8
#error "openhash requires 8-bit bytes"
#endif

#if !defined(UINT64_MAX)
#error "openhash requires an exact 64-bit unsigned integer type"
#endif

#define INITIAL_CAPACITY 16

#ifdef OPENHASH_TESTING
static int hm_test_failure_armed;
static size_t hm_test_successes_left;

void hm_test_fail_allocation_after(size_t successful_allocations)
{
    hm_test_failure_armed = 1;
    hm_test_successes_left = successful_allocations;
}

void hm_test_allow_all_allocations(void)
{
    hm_test_failure_armed = 0;
    hm_test_successes_left = 0;
}

static int hm_test_should_fail(void)
{
    if (!hm_test_failure_armed) {
        return 0;
    }
    if (hm_test_successes_left == 0) {
        hm_test_failure_armed = 0;
        return 1;
    }
    hm_test_successes_left--;
    return 0;
}

static void *hm_test_malloc(size_t size)
{
    return hm_test_should_fail() ? NULL : malloc(size);
}

static void *hm_test_calloc(size_t count, size_t size)
{
    return hm_test_should_fail() ? NULL : calloc(count, size);
}

static void hm_test_free(void *ptr)
{
    free(ptr);
}

#define HM_MALLOC(size) hm_test_malloc(size)
#define HM_CALLOC(count, size) hm_test_calloc((count), (size))
#define HM_FREE(ptr) hm_test_free(ptr)
#else
#define HM_MALLOC(size) malloc(size)
#define HM_CALLOC(count, size) calloc((count), (size))
#define HM_FREE(ptr) free(ptr)
#endif

static char *key_copy(const char *key)
{
    size_t length = strlen(key) + 1;
    char *copy = HM_MALLOC(length);
    if (copy != NULL) {
        memcpy(copy, key, length);
    }
    return copy;
}

static uint64_t hash_key(const char *key)
{
    uint64_t hash = UINT64_C(14695981039346656037);
    for (const char *p = key; *p; p++) {
        hash ^= (unsigned char)*p;
        hash *= UINT64_C(1099511628211);
    }
    return hash;
}

typedef struct {
    size_t index;
    int found;
} probe_result;

static probe_result probe(const hashmap *h, const char *key, uint64_t hash)
{
    // Capacity is always a power of two, so masking avoids integer division.
    size_t capacity = h->capacity;
    size_t index = (size_t)hash & (capacity - 1);
    size_t first_tombstone = capacity;

    for (size_t i = 0; i < capacity; i++) {
        const slot *s = &h->slots[index];

        if (s->state == SLOT_EMPTY) {
            if (first_tombstone != capacity) {
                return (probe_result){ first_tombstone, 0 };
            }
            return (probe_result){ index, 0 };
        }

        if (s->state == SLOT_TOMBSTONE) {
            if (first_tombstone == capacity) {
                first_tombstone = index;
            }
        } else if (strcmp(s->key, key) == 0) {
            return (probe_result){ index, 1 };
        }

        index = (index + 1) & (capacity - 1);
    }

    return (probe_result){ first_tombstone, 0 };
}

static size_t max_entries_for_capacity(size_t capacity)
{
    return capacity - capacity / 4 - 1;
}

static int capacity_for_entries(size_t min_entries, size_t *out_capacity)
{
    size_t capacity = INITIAL_CAPACITY;

    while (max_entries_for_capacity(capacity) < min_entries) {
        if (capacity > SIZE_MAX / 2) {
            return -1;
        }
        size_t candidate = capacity * 2;
        if (candidate > SIZE_MAX / sizeof(slot)) {
            return -1;
        }
        capacity = candidate;
    }

    *out_capacity = capacity;
    return 0;
}

static hm_status hm_resize(hashmap *h, size_t new_capacity)
{
    if (new_capacity < h->capacity || new_capacity > SIZE_MAX / sizeof(slot)) {
        return HM_CAPACITY_OVERFLOW;
    }

    slot *new_slots = HM_CALLOC(new_capacity, sizeof(slot));
    if (new_slots == NULL) {
        return HM_OUT_OF_MEMORY;
    }

    for (size_t i = 0; i < h->capacity; i++) {
        if (h->slots[i].state != SLOT_OCCUPIED) {
            continue;
        }

        size_t index = (size_t)hash_key(h->slots[i].key) & (new_capacity - 1);
        while (new_slots[index].state == SLOT_OCCUPIED) {
            index = (index + 1) & (new_capacity - 1);
        }
        new_slots[index] = h->slots[i];
    }

    HM_FREE(h->slots);
    h->slots = new_slots;
    h->capacity = new_capacity;
    h->tombstones = 0;
    return HM_OK;
}

hashmap *hm_create(void)
{
    hashmap *h = HM_MALLOC(sizeof(*h));
    if (h == NULL) {
        return NULL;
    }

    h->slots = HM_CALLOC(INITIAL_CAPACITY, sizeof(slot));
    if (h->slots == NULL) {
        HM_FREE(h);
        return NULL;
    }

    h->capacity = INITIAL_CAPACITY;
    h->count = 0;
    h->tombstones = 0;
    return h;
}

void hm_free(hashmap *h)
{
    if (h == NULL) {
        return;
    }

    for (size_t i = 0; i < h->capacity; i++) {
        if (h->slots[i].state == SLOT_OCCUPIED) {
            HM_FREE(h->slots[i].key);
        }
    }

    HM_FREE(h->slots);
    HM_FREE(h);
}

size_t hm_size(const hashmap *h)
{
    return h == NULL ? 0 : h->count;
}

int hm_contains(const hashmap *h, const char *key)
{
    if (h == NULL || key == NULL) {
        return -1;
    }

    probe_result result = probe(h, key, hash_key(key));
    return result.found ? 1 : 0;
}

hm_status hm_get(const hashmap *h, const char *key, int *out_value)
{
    if (h == NULL || key == NULL || out_value == NULL) {
        return HM_INVALID_ARGUMENT;
    }

    probe_result result = probe(h, key, hash_key(key));
    if (!result.found) {
        return HM_NOT_FOUND;
    }

    *out_value = h->slots[result.index].value;
    return HM_OK;
}

hm_status hm_put(hashmap *h, const char *key, int value)
{
    if (h == NULL || key == NULL) {
        return HM_INVALID_ARGUMENT;
    }

    uint64_t hash = hash_key(key);
    probe_result result = probe(h, key, hash);

    if (result.found) {
        h->slots[result.index].value = value;
        return HM_OK;
    }

    size_t used = h->count + h->tombstones;
    int reuses_tombstone = result.index < h->capacity &&
                           h->slots[result.index].state == SLOT_TOMBSTONE;
    if (!reuses_tombstone && used >= max_entries_for_capacity(h->capacity)) {
        if (h->capacity > SIZE_MAX / 2) {
            return HM_CAPACITY_OVERFLOW;
        }
        hm_status status = hm_resize(h, h->capacity * 2);
        if (status != HM_OK) {
            return status;
        }
        result = probe(h, key, hash);
        if (result.found) {
            h->slots[result.index].value = value;
            return HM_OK;
        }
    }

    if (result.index >= h->capacity) {
        return HM_CAPACITY_OVERFLOW;
    }

    char *copy = key_copy(key);
    if (copy == NULL) {
        return HM_OUT_OF_MEMORY;
    }

    slot *dest = &h->slots[result.index];
    if (dest->state == SLOT_TOMBSTONE) {
        h->tombstones--;
    }
    dest->key = copy;
    dest->value = value;
    dest->state = SLOT_OCCUPIED;
    h->count++;
    return HM_OK;
}

hm_status hm_remove(hashmap *h, const char *key)
{
    if (h == NULL || key == NULL) {
        return HM_INVALID_ARGUMENT;
    }

    probe_result result = probe(h, key, hash_key(key));
    if (!result.found) {
        return HM_NOT_FOUND;
    }

    slot *s = &h->slots[result.index];
    HM_FREE(s->key);
    s->key = NULL;
    s->state = SLOT_TOMBSTONE;
    h->count--;
    h->tombstones++;
    return HM_OK;
}

hm_status hm_clear(hashmap *h)
{
    if (h == NULL) {
        return HM_INVALID_ARGUMENT;
    }

    for (size_t i = 0; i < h->capacity; i++) {
        if (h->slots[i].state == SLOT_OCCUPIED) {
            HM_FREE(h->slots[i].key);
        }
        h->slots[i].key = NULL;
        h->slots[i].value = 0;
        h->slots[i].state = SLOT_EMPTY;
    }

    h->count = 0;
    h->tombstones = 0;
    return HM_OK;
}

hm_status hm_reserve(hashmap *h, size_t min_entries)
{
    if (h == NULL) {
        return HM_INVALID_ARGUMENT;
    }

    size_t target_capacity;
    if (capacity_for_entries(min_entries, &target_capacity) != 0) {
        return HM_CAPACITY_OVERFLOW;
    }

    if (target_capacity > h->capacity) {
        return hm_resize(h, target_capacity);
    }

    if (h->tombstones > 0 && min_entries > h->count) {
        return hm_resize(h, h->capacity);
    }

    return HM_OK;
}

hm_status hm_compact(hashmap *h)
{
    if (h == NULL) {
        return HM_INVALID_ARGUMENT;
    }

    if (h->tombstones == 0) {
        return HM_OK;
    }

    return hm_resize(h, h->capacity);
}

hm_status hm_foreach(const hashmap *h, hm_visit_fn visit, void *context)
{
    if (h == NULL || visit == NULL) {
        return HM_INVALID_ARGUMENT;
    }

    for (size_t i = 0; i < h->capacity; i++) {
        const slot *s = &h->slots[i];
        if (s->state == SLOT_OCCUPIED) {
            visit(s->key, s->value, context);
        }
    }

    return HM_OK;
}
