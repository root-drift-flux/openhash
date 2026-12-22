#ifndef HASHMAP_INTERNAL_H
#define HASHMAP_INTERNAL_H

#include <stdint.h>

#include "hashmap.h"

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

#ifdef OPENHASH_TESTING
void hm_test_fail_allocation_after(size_t successful_allocations);
void hm_test_allow_all_allocations(void);

/* While should_fail is nonzero, hm_create cannot obtain a random seed. */
void hm_test_fail_random(int should_fail);

/* Gives every map created from now on this seed instead of a random one. */
void hm_test_fix_seed(uint64_t k0, uint64_t k1);
void hm_test_use_random_seed(void);

uint64_t hm_test_siphash24(const uint64_t seed[2], const unsigned char *data,
			   size_t length);
uint64_t hm_test_hash_key(const struct hashmap *h, const char *key);
int hm_test_key_equal(const char *a, const char *b);

/* Calls the wipe helper; every helper call bumps hm_test_wipe_count. */
void hm_test_wipe_memory(void *memory, size_t length);
void hm_test_reset_wipe_count(void);
size_t hm_test_wipe_count(void);
#endif

#endif
