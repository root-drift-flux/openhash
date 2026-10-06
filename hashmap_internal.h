#ifndef HASHMAP_INTERNAL_H
#define HASHMAP_INTERNAL_H

#include "hashmap.h"

typedef enum {
    SLOT_EMPTY,
    SLOT_OCCUPIED,
    SLOT_TOMBSTONE
} slot_state;

typedef struct {
    char *key;
    int value;
    slot_state state;
} slot;

struct hashmap {
    slot *slots;
    size_t capacity; /* Always a nonzero power of two. */
    size_t count;
    size_t tombstones;
};

#ifdef OPENHASH_TESTING
void hm_test_fail_allocation_after(size_t successful_allocations);
void hm_test_allow_all_allocations(void);
#endif

#endif
