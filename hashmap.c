#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include "hashmap.h"

#define INITIAL_CAPACITY 16

static char *key_copy(const char *key)
{
    size_t length = strlen(key) + 1;
    char *copy = malloc(length);
    if (copy != NULL) {
        memcpy(copy, key, length);
    }
    return copy;
}

static uint64_t hash_key(const char *key)
{
    uint64_t hash = UINT64_C(14695981039346656037);    // FNV offset basis (64-bit)
    for (const char *p = key; *p; p++) {
        hash ^= (unsigned char)*p;                     // XOR in the byte
        hash *= UINT64_C(1099511628211);               // multiply by FNV prime
    }

    return hash;
}

typedef struct {
    size_t index;   // matching slot, or insertion slot when found == 0
    int    found;
} probe_result;

static probe_result probe(const hashmap *h, const char *key, uint64_t hash)
{
    size_t capacity = h->capacity;
    size_t index = (size_t)(hash % capacity);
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

        index = (index + 1) % capacity;
    }

    // No empty slot left; reuse a tombstone if we saw one.
    return (probe_result){ first_tombstone, 0 };
}

static int hm_resize(hashmap *h, size_t new_capacity)
{
    if (new_capacity <= h->capacity || new_capacity > SIZE_MAX / sizeof(slot)) {
        return -1;
    }

    slot *new_slots = calloc(new_capacity, sizeof(slot));
    if (new_slots == NULL) {
        return -1;
    }

    for (size_t i = 0; i < h->capacity; i++) {
        if (h->slots[i].state != SLOT_OCCUPIED) {
            continue;
        }

        size_t index = (size_t)(hash_key(h->slots[i].key) % new_capacity);
        while (new_slots[index].state == SLOT_OCCUPIED) {
            index = (index + 1) % new_capacity;
        }
        new_slots[index] = h->slots[i];
    }

    free(h->slots);
    h->slots = new_slots;
    h->capacity = new_capacity;
    h->tombstones = 0;
    return 0;
}

hashmap *hm_create(void)
{
    hashmap *h = malloc(sizeof(hashmap));
    if (h == NULL) {
        return NULL;
    }

    h->slots = calloc(INITIAL_CAPACITY, sizeof(slot));
    if (h->slots == NULL) {
        free(h);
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
            free(h->slots[i].key);
        }
    }

    free(h->slots);
    free(h);
}

int hm_put(hashmap *h, const char *key, int value)
{
    if (h == NULL || key == NULL) {
        return -1;
    }

    uint64_t hash = hash_key(key);
    probe_result result = probe(h, key, hash);

    if (result.found) {
        h->slots[result.index].value = value;
        return 0;
    }

    // Grow when occupied + tombstones would reach 75% of capacity.
    // Reusing a tombstone leaves that total unchanged.
    size_t used = h->count + h->tombstones;
    int reuses_tombstone = result.index < h->capacity &&
        h->slots[result.index].state == SLOT_TOMBSTONE;
    if (!reuses_tombstone && used >= h->capacity - h->capacity / 4 - 1) {
        if (h->capacity > SIZE_MAX / 2) {
            return -1;
        }
        if (hm_resize(h, h->capacity * 2) != 0) {
            return -1;
        }
        result = probe(h, key, hash);
        if (result.found) {
            h->slots[result.index].value = value;
            return 0;
        }
    }

    if (result.index >= h->capacity) {
        return -1;
    }

    char *copy = key_copy(key);
    if (copy == NULL) {
        return -1;
    }

    slot *dest = &h->slots[result.index];
    if (dest->state == SLOT_TOMBSTONE) {
        h->tombstones--;
    }
    dest->key = copy;
    dest->value = value;
    dest->state = SLOT_OCCUPIED;
    h->count++;
    return 0;
}

int hm_get(hashmap *h, const char *key, int *out_value)
{
    if (h == NULL || key == NULL || out_value == NULL) {
        return -1;
    }

    uint64_t hash = hash_key(key);
    size_t index = (size_t)(hash % h->capacity);

    for (size_t i = 0; i < h->capacity; i++) {
        const slot *s = &h->slots[index];

        if (s->state == SLOT_EMPTY) {
            return -1;
        }
        if (s->state == SLOT_OCCUPIED && strcmp(s->key, key) == 0) {
            *out_value = s->value;
            return 0;
        }

        index = (index + 1) % h->capacity;
    }

    return -1;
}

int hm_remove(hashmap *h, const char *key)
{
    if (h == NULL || key == NULL) {
        return -1;
    }

    size_t index = (size_t)(hash_key(key) % h->capacity);

    for (size_t i = 0; i < h->capacity; i++) {
        slot *s = &h->slots[index];

        if (s->state == SLOT_EMPTY) {
            return -1;
        }
        if (s->state == SLOT_OCCUPIED && strcmp(s->key, key) == 0) {
            free(s->key);
            s->key = NULL;
            s->state = SLOT_TOMBSTONE;
            h->count--;
            h->tombstones++;
            return 0;
        }

        index = (index + 1) % h->capacity;
    }

    return -1;
}
