/*
 * rand_s is declared by <stdlib.h> only when _CRT_RAND_S is defined before the
 * first include. Unix systems get getentropy from a declaration below instead
 * of a feature macro, because a feature macro would replace the POSIX level a
 * consumer asked for with -D_POSIX_C_SOURCE.
 */
/* NOLINTBEGIN(bugprone-reserved-identifier,cert-dcl37-c,cert-dcl51-cpp) */
#if defined(_WIN32) && !defined(_CRT_RAND_S)
#define _CRT_RAND_S
#endif
/* NOLINTEND(bugprone-reserved-identifier,cert-dcl37-c,cert-dcl51-cpp) */

#include <limits.h>
#include <stddef.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#if defined(_WIN32)
/* rand_s is declared by <stdlib.h> above. */
#elif defined(__APPLE__)
#include <sys/types.h>
#include <sys/random.h>
#elif defined(__unix__)
/*
 * glibc and musl declare getentropy in <sys/random.h> or <unistd.h>, but only
 * when feature macros enable it. This declaration has the same signature.
 */
int getentropy(void *buffer, size_t length);
#else
#error "openhash requires rand_s or getentropy to seed its hash"
#endif

#if CHAR_BIT != 8
#error "openhash requires 8-bit bytes"
#endif

#if !defined(UINT64_MAX)
#error "openhash requires an exact 64-bit unsigned integer type"
#endif

#include "hashmap_internal.h"

#define INITIAL_CAPACITY 16

#ifdef OPENHASH_TESTING
static int hm_test_failure_armed;
static size_t hm_test_successes_left;
static int hm_test_random_fails;
static int hm_test_seed_fixed;
static uint64_t hm_test_seed[2];
static size_t hm_test_wipe_events;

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

void hm_test_fail_random(int should_fail)
{
	hm_test_random_fails = should_fail;
}

void hm_test_fix_seed(uint64_t k0, uint64_t k1)
{
	hm_test_seed_fixed = 1;
	hm_test_seed[0] = k0;
	hm_test_seed[1] = k1;
}

void hm_test_use_random_seed(void)
{
	hm_test_seed_fixed = 0;
}

static int hm_test_should_fail(void)
{
	if (!hm_test_failure_armed)
		return 0;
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

/* Zeroes memory before free so key bytes and the seed do not linger. */
static void wipe_memory(void *memory, size_t length)
{
	volatile unsigned char *bytes = memory;

#ifdef OPENHASH_TESTING
	hm_test_wipe_events++;
#endif
	while (length > 0) {
		*bytes++ = 0;
		length--;
	}
}

#ifdef OPENHASH_TESTING
/* Calls the wipe helper; every helper call bumps hm_test_wipe_count. */
void hm_test_wipe_memory(void *memory, size_t length)
{
	wipe_memory(memory, length);
}

void hm_test_reset_wipe_count(void)
{
	hm_test_wipe_events = 0;
}

size_t hm_test_wipe_count(void)
{
	return hm_test_wipe_events;
}
#endif

/* Fills seed from the operating system. Returns 0 on success, -1 on failure. */
static int fill_seed(uint64_t seed[2])
{
#ifdef OPENHASH_TESTING
	if (hm_test_random_fails)
		return -1;
	if (hm_test_seed_fixed) {
		seed[0] = hm_test_seed[0];
		seed[1] = hm_test_seed[1];
		return 0;
	}
#endif
#if defined(_WIN32)
	for (int i = 0; i < 2; i++) {
		unsigned int high = 0;
		unsigned int low = 0;
		if (rand_s(&high) != 0 || rand_s(&low) != 0)
			return -1;
		seed[i] = ((uint64_t)high << 32) | (uint64_t)low;
	}
	return 0;
#else
	return getentropy(seed, 2 * sizeof(seed[0])) == 0 ? 0 : -1;
#endif
}

/* bits must be 1..63; a shift by 0 or 64 is undefined. */
static uint64_t rotate_left(uint64_t value, unsigned bits)
{
	return (value << bits) | (value >> (64 - bits));
}

/* length must be 0..8; a larger count would shift past the word width. */
static uint64_t load_u64le(const unsigned char *bytes, size_t length)
{
	uint64_t value = 0;
	for (size_t i = 0; i < length; i++)
		value |= (uint64_t)bytes[i] << (8 * i);
	return value;
}

static void sip_rounds(uint64_t v[4], int rounds)
{
	for (int i = 0; i < rounds; i++) {
		v[0] += v[1];
		v[1] = rotate_left(v[1], 13) ^ v[0];
		v[0] = rotate_left(v[0], 32);
		v[2] += v[3];
		v[3] = rotate_left(v[3], 16) ^ v[2];
		v[0] += v[3];
		v[3] = rotate_left(v[3], 21) ^ v[0];
		v[2] += v[1];
		v[1] = rotate_left(v[1], 17) ^ v[2];
		v[2] = rotate_left(v[2], 32);
	}
}

/* SipHash-2-4 by Aumasson and Bernstein, with a 64-bit result. */
static uint64_t siphash24(const uint64_t seed[2], const unsigned char *data,
			  size_t length)
{
	uint64_t v[4] = {
		seed[0] ^ UINT64_C(0x736f6d6570736575),
		seed[1] ^ UINT64_C(0x646f72616e646f6d),
		seed[0] ^ UINT64_C(0x6c7967656e657261),
		seed[1] ^ UINT64_C(0x7465646279746573),
	};
	size_t tail = length % 8;
	const unsigned char *end = data + (length - tail);

	for (; data != end; data += 8) {
		uint64_t word = load_u64le(data, 8);
		v[3] ^= word;
		sip_rounds(v, 2);
		v[0] ^= word;
	}

	/* The last word holds the remaining bytes and the low length byte. */
	uint64_t last =
		load_u64le(data, tail) | ((uint64_t)(length & 0xff) << 56);
	v[3] ^= last;
	sip_rounds(v, 2);
	v[0] ^= last;

	v[2] ^= 0xff;
	sip_rounds(v, 4);
	return v[0] ^ v[1] ^ v[2] ^ v[3];
}

static uint64_t hash_key(const struct hashmap *h, const char *key)
{
	return siphash24(h->seed, (const unsigned char *)key, strlen(key));
}

/*
 * Compares two NUL-terminated keys. Equal only when both lengths and every
 * byte match. The loop runs to the longer length without exiting on a
 * mismatch, so timing does not reveal where two keys differ; it still
 * reveals which key is longer.
 */
static int key_equal(const char *a, const char *b)
{
	size_t length_a = strlen(a);
	size_t length_b = strlen(b);
	size_t length = length_a > length_b ? length_a : length_b;
	int diff = length_a != length_b;

	for (size_t i = 0; i < length; i++) {
		int byte_a = i < length_a ? (unsigned char)a[i] : 0;
		int byte_b = i < length_b ? (unsigned char)b[i] : 0;
		diff |= byte_a ^ byte_b;
	}
	return diff == 0;
}

#ifdef OPENHASH_TESTING
uint64_t hm_test_siphash24(const uint64_t seed[2], const unsigned char *data,
			   size_t length)
{
	return siphash24(seed, data, length);
}

uint64_t hm_test_hash_key(const struct hashmap *h, const char *key)
{
	return hash_key(h, key);
}

int hm_test_key_equal(const char *a, const char *b)
{
	return key_equal(a, b);
}
#endif

struct probe_result {
	size_t index;
	int found;
};

static struct probe_result probe(const struct hashmap *h, const char *key,
				 uint64_t hash)
{
	/* Capacity is always a power of two, so masking avoids integer
	 * division. */
	size_t capacity = h->capacity;
	size_t index = (size_t)hash & (capacity - 1);
	size_t first_tombstone = capacity;

	for (size_t i = 0; i < capacity; i++) {
		const struct slot *s = &h->slots[index];

		if (s->state == SLOT_EMPTY) {
			if (first_tombstone != capacity)
				return (struct probe_result){first_tombstone,
							     0};
			return (struct probe_result){index, 0};
		}

		if (s->state == SLOT_TOMBSTONE) {
			if (first_tombstone == capacity)
				first_tombstone = index;
		} else if (key_equal(s->key, key))
			return (struct probe_result){index, 1};

		index = (index + 1) & (capacity - 1);
	}

	return (struct probe_result){first_tombstone, 0};
}

static size_t max_entries_for_capacity(size_t capacity)
{
	return capacity - capacity / 4 - 1;
}

static int capacity_for_entries(size_t min_entries, size_t *out_capacity)
{
	size_t capacity = INITIAL_CAPACITY;

	while (max_entries_for_capacity(capacity) < min_entries) {
		if (capacity > SIZE_MAX / 2)
			return -1;
		size_t candidate = capacity * 2;
		if (candidate > SIZE_MAX / sizeof(struct slot))
			return -1;
		capacity = candidate;
	}

	*out_capacity = capacity;
	return 0;
}

static enum hm_status hm_resize(struct hashmap *h, size_t new_capacity)
{
	if (new_capacity < h->capacity ||
	    new_capacity > SIZE_MAX / sizeof(struct slot)) {
		return HM_CAPACITY_OVERFLOW;
	}

	struct slot *new_slots = HM_CALLOC(new_capacity, sizeof(struct slot));
	if (new_slots == NULL)
		return HM_OUT_OF_MEMORY;

	for (size_t i = 0; i < h->capacity; i++) {
		if (h->slots[i].state != SLOT_OCCUPIED)
			continue;

		size_t index = (size_t)hash_key(h, h->slots[i].key) &
			       (new_capacity - 1);
		while (new_slots[index].state == SLOT_OCCUPIED)
			index = (index + 1) & (new_capacity - 1);
		new_slots[index] = h->slots[i];
	}

	wipe_memory(h->slots, h->capacity * sizeof *h->slots);
	HM_FREE(h->slots);
	h->slots = new_slots;
	h->capacity = new_capacity;
	h->tombstones = 0;
	return HM_OK;
}

struct hashmap *hm_create(void)
{
	struct hashmap *h = HM_MALLOC(sizeof(*h));
	if (h == NULL)
		return NULL;

	/* A predictable seed would defeat its purpose, so failure is an error.
	 */
	if (fill_seed(h->seed) != 0) {
		HM_FREE(h);
		return NULL;
	}

	h->slots = HM_CALLOC(INITIAL_CAPACITY, sizeof(struct slot));
	if (h->slots == NULL) {
		HM_FREE(h);
		return NULL;
	}

	h->capacity = INITIAL_CAPACITY;
	h->count = 0;
	h->tombstones = 0;
	return h;
}

void hm_free(struct hashmap *h)
{
	if (h == NULL)
		return;

	for (size_t i = 0; i < h->capacity; i++) {
		if (h->slots[i].state == SLOT_OCCUPIED) {
			wipe_memory(h->slots[i].key,
				    strlen(h->slots[i].key) + 1);
			HM_FREE(h->slots[i].key);
		}
	}

	wipe_memory(h->seed, sizeof h->seed);
	wipe_memory(h->slots, h->capacity * sizeof *h->slots);
	HM_FREE(h->slots);
	HM_FREE(h);
}

size_t hm_size(const struct hashmap *h)
{
	return h == NULL ? 0 : h->count;
}

int hm_contains(const struct hashmap *h, const char *key)
{
	if (h == NULL || key == NULL)
		return -1;

	struct probe_result result = probe(h, key, hash_key(h, key));
	return result.found ? 1 : 0;
}

enum hm_status hm_get(const struct hashmap *h, const char *key, int *out_value)
{
	if (h == NULL || key == NULL || out_value == NULL)
		return HM_INVALID_ARGUMENT;

	struct probe_result result = probe(h, key, hash_key(h, key));
	if (!result.found)
		return HM_NOT_FOUND;

	*out_value = h->slots[result.index].value;
	return HM_OK;
}

/*
 * Grows the table when a new key would reach the load threshold, then
 * re-probes so *result points at the insertion slot again. Reusing a
 * tombstone does not add an entry, so those inserts never grow. A table
 * that cannot grow is reported as HM_CAPACITY_OVERFLOW.
 */
static enum hm_status ensure_insert_capacity(struct hashmap *h, const char *key,
					     uint64_t hash,
					     struct probe_result *result)
{
	size_t used = h->count + h->tombstones;
	int reuses_tombstone = result->index < h->capacity &&
			       h->slots[result->index].state == SLOT_TOMBSTONE;

	if (reuses_tombstone || used < max_entries_for_capacity(h->capacity))
		return HM_OK;

	if (h->capacity > SIZE_MAX / 2)
		return HM_CAPACITY_OVERFLOW;

	enum hm_status status = hm_resize(h, h->capacity * 2);
	if (status != HM_OK)
		return status;

	*result = probe(h, key, hash);
	return HM_OK;
}

enum hm_status hm_put(struct hashmap *h, const char *key, int value)
{
	if (h == NULL || key == NULL)
		return HM_INVALID_ARGUMENT;

	uint64_t hash = hash_key(h, key);
	struct probe_result result = probe(h, key, hash);

	if (result.found) {
		h->slots[result.index].value = value;
		return HM_OK;
	}

	enum hm_status status = ensure_insert_capacity(h, key, hash, &result);
	if (status != HM_OK)
		return status;

	/* Kept as a defensive re-check; a resize preserves the key set. */
	if (result.found) {
		h->slots[result.index].value = value;
		return HM_OK;
	}

	if (result.index >= h->capacity)
		return HM_CAPACITY_OVERFLOW;

	size_t length = strlen(key) + 1;
	char *copy = HM_MALLOC(length);
	if (copy == NULL)
		return HM_OUT_OF_MEMORY;
	memcpy(copy, key, length);

	struct slot *dest = &h->slots[result.index];
	if (dest->state == SLOT_TOMBSTONE)
		h->tombstones--;
	dest->key = copy;
	dest->value = value;
	dest->state = SLOT_OCCUPIED;
	h->count++;
	return HM_OK;
}

enum hm_status hm_remove(struct hashmap *h, const char *key)
{
	if (h == NULL || key == NULL)
		return HM_INVALID_ARGUMENT;

	struct probe_result result = probe(h, key, hash_key(h, key));
	if (!result.found)
		return HM_NOT_FOUND;

	struct slot *s = &h->slots[result.index];
	wipe_memory(s->key, strlen(s->key) + 1);
	HM_FREE(s->key);
	s->key = NULL;
	s->state = SLOT_TOMBSTONE;
	h->count--;
	h->tombstones++;
	return HM_OK;
}

enum hm_status hm_clear(struct hashmap *h)
{
	if (h == NULL)
		return HM_INVALID_ARGUMENT;

	for (size_t i = 0; i < h->capacity; i++) {
		if (h->slots[i].state == SLOT_OCCUPIED) {
			wipe_memory(h->slots[i].key,
				    strlen(h->slots[i].key) + 1);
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

enum hm_status hm_reserve(struct hashmap *h, size_t min_entries)
{
	if (h == NULL)
		return HM_INVALID_ARGUMENT;

	size_t target_capacity;
	if (capacity_for_entries(min_entries, &target_capacity) != 0)
		return HM_CAPACITY_OVERFLOW;

	if (target_capacity > h->capacity)
		return hm_resize(h, target_capacity);

	if (h->tombstones > 0 && min_entries > h->count)
		return hm_resize(h, h->capacity);

	return HM_OK;
}

enum hm_status hm_compact(struct hashmap *h)
{
	if (h == NULL)
		return HM_INVALID_ARGUMENT;

	if (h->tombstones == 0)
		return HM_OK;

	return hm_resize(h, h->capacity);
}

enum hm_status hm_foreach(const struct hashmap *h, hm_visit_fn visit,
			  void *context)
{
	if (h == NULL || visit == NULL)
		return HM_INVALID_ARGUMENT;

	for (size_t i = 0; i < h->capacity; i++) {
		const struct slot *s = &h->slots[i];
		if (s->state == SLOT_OCCUPIED)
			visit(s->key, s->value, context);
	}

	return HM_OK;
}
