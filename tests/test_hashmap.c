#ifdef NDEBUG
#undef NDEBUG
#endif
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include "hashmap_internal.h"

static size_t bucket_of(const struct hashmap *h, const char *key,
                        size_t capacity)
{
    return (size_t)(hm_test_hash_key(h, key) % capacity);
}

// Finds three distinct keys that all map to the same initial bucket.
static void find_colliding_keys(const struct hashmap *h, char keys[3][16],
                                size_t capacity)
{
    for (int i = 0;; i++) {
        char first[16];
        snprintf(first, sizeof(first), "k%d", i);
        size_t bucket = bucket_of(h, first, capacity);

        for (int j = i + 1;; j++) {
            char second[16];
            snprintf(second, sizeof(second), "k%d", j);
            if (bucket_of(h, second, capacity) != bucket) {
                continue;
            }

            for (int k = j + 1;; k++) {
                char third[16];
                snprintf(third, sizeof(third), "k%d", k);
                if (bucket_of(h, third, capacity) == bucket) {
                    snprintf(keys[0], sizeof(keys[0]), "%s", first);
                    snprintf(keys[1], sizeof(keys[1]), "%s", second);
                    snprintf(keys[2], sizeof(keys[2]), "%s", third);
                    return;
                }
            }
        }
    }
}

static void find_keys_in_bucket(const struct hashmap *h, char keys[][16],
                                size_t count, size_t capacity, size_t bucket)
{
    size_t found = 0;
    for (int i = 0; found < count; i++) {
        char candidate[16];
        snprintf(candidate, sizeof(candidate), "w%d", i);
        if (bucket_of(h, candidate, capacity) == bucket) {
            snprintf(keys[found], sizeof(keys[found]), "%s", candidate);
            found++;
        }
    }
}

// Finds a new key whose probe path reaches an empty slot without seeing a
// tombstone, so inserting it must grow the table rather than reuse one.
static void find_key_without_tombstone_on_path(const struct hashmap *h,
                                               char out[16])
{
    for (int i = 0;; i++) {
        char candidate[16];
        snprintf(candidate, sizeof(candidate), "f%d", i);
        size_t index = bucket_of(h, candidate, h->capacity);
        int sees_tombstone = 0;

        for (size_t step = 0; step < h->capacity; step++) {
            if (h->slots[index].state == SLOT_EMPTY) {
                break;
            }
            if (h->slots[index].state == SLOT_TOMBSTONE) {
                sees_tombstone = 1;
                break;
            }
            index = (index + 1) % h->capacity;
        }

        if (!sees_tombstone) {
            snprintf(out, 16, "%s", candidate);
            return;
        }
    }
}

static void test_basic_put_get_update(void)
{
    struct hashmap *h = hm_create();
    assert(h != NULL);

    int value = -1;
    assert(hm_get(h, "missing", &value) == HM_NOT_FOUND);
    assert(value == -1);

    assert(hm_put(h, "cat", 3) == 0);
    assert(hm_put(h, "dog", 7) == 0);
    assert(hm_put(h, "bird", 42) == 0);
    assert(h->count == 3);

    assert(hm_get(h, "cat", &value) == 0 && value == 3);
    assert(hm_get(h, "dog", &value) == 0 && value == 7);
    assert(hm_get(h, "bird", &value) == 0 && value == 42);

    assert(hm_put(h, "dog", 99) == 0);
    assert(h->count == 3);
    assert(hm_get(h, "dog", &value) == 0 && value == 99);

    hm_free(h);
}

static void test_remove_and_reinsert(void)
{
    struct hashmap *h = hm_create();
    assert(h != NULL);

    int value = -1;
    assert(hm_put(h, "cat", 3) == 0);
    assert(hm_put(h, "dog", 7) == 0);

    assert(hm_remove(h, "cat") == 0);
    assert(hm_remove(h, "cat") == HM_NOT_FOUND);
    assert(hm_get(h, "cat", &value) == HM_NOT_FOUND);
    assert(hm_get(h, "dog", &value) == 0 && value == 7);
    assert(h->count == 1);

    assert(hm_put(h, "cat", 11) == 0);
    assert(hm_get(h, "cat", &value) == 0 && value == 11);
    assert(h->count == 2);

    hm_free(h);
}

static void test_tombstone_update_does_not_duplicate(void)
{
    struct hashmap *h = hm_create();
    assert(h != NULL);

    char keys[3][16];
    find_colliding_keys(h, keys, h->capacity);

    int value = -1;
    assert(hm_put(h, keys[0], 1) == 0);
    assert(hm_put(h, keys[1], 2) == 0);

    // Remove the first entry so a tombstone sits in front of keys[1].
    assert(hm_remove(h, keys[0]) == 0);
    assert(h->count == 1);

    // Updating keys[1] must find the existing entry beyond the tombstone.
    assert(hm_put(h, keys[1], 20) == 0);
    assert(h->count == 1);
    assert(hm_get(h, keys[1], &value) == 0 && value == 20);

    // Removing it once must make it fully gone.
    assert(hm_remove(h, keys[1]) == HM_OK);
    assert(hm_get(h, keys[1], &value) == HM_NOT_FOUND);
    assert(h->count == 0);

    // A new colliding key should reuse the tombstone without hiding others.
    assert(hm_put(h, keys[0], 1) == 0);
    assert(hm_put(h, keys[1], 2) == 0);
    assert(hm_remove(h, keys[0]) == 0);
    assert(hm_put(h, keys[2], 3) == 0);
    assert(hm_get(h, keys[1], &value) == 0 && value == 2);
    assert(hm_get(h, keys[2], &value) == 0 && value == 3);

    hm_free(h);
}

static void test_resize_and_tombstone_heavy_lookups(void)
{
    struct hashmap *h = hm_create();
    assert(h != NULL);

    enum { N = 200 };
    static char keys[N][32];

    int value = -1;
    for (int i = 0; i < N; i++) {
        snprintf(keys[i], sizeof(keys[i]), "key-%d", i);
        assert(hm_put(h, keys[i], i * 3 + 1) == 0);
    }
    assert(h->capacity > 16);
    assert(h->capacity >= N);
    assert(h->count == N);

    for (int i = 0; i < N; i++) {
        assert(hm_get(h, keys[i], &value) == 0 && value == i * 3 + 1);
    }

    for (int i = 0; i < N; i += 2) {
        assert(hm_remove(h, keys[i]) == 0);
    }
    assert(h->count == N / 2);
    assert(h->tombstones == N / 2);

    for (int i = 0; i < N; i += 2) {
        assert(hm_get(h, keys[i], &value) == HM_NOT_FOUND);
    }
    for (int i = 1; i < N; i += 2) {
        assert(hm_get(h, keys[i], &value) == 0 && value == i * 3 + 1);
    }
    assert(hm_get(h, "definitely-missing", &value) == HM_NOT_FOUND);

    // Reinserting the removed keys reuses their tombstones.
    for (int i = 0; i < N; i += 2) {
        assert(hm_put(h, keys[i], i * 3 + 2) == 0);
    }
    assert(h->count == N);
    assert(h->tombstones == 0);

    for (int i = 0; i < N; i++) {
        int expected = (i % 2 == 0) ? i * 3 + 2 : i * 3 + 1;
        assert(hm_get(h, keys[i], &value) == 0 && value == expected);
    }

    hm_free(h);
}

static void test_resize_clears_tombstones(void)
{
    struct hashmap *h = hm_create();
    assert(h != NULL);

    enum { N = 11 };
    static char keys[N][32];
    int value = -1;

    // 11 occupied slots fit in the initial capacity of 16 without resizing.
    for (int i = 0; i < N; i++) {
        snprintf(keys[i], sizeof(keys[i]), "key-%d", i);
        assert(hm_put(h, keys[i], i) == 0);
    }
    assert(h->capacity == 16);
    assert(h->count == N);

    // Leave one tombstone; the next new key should trigger a resize.
    assert(hm_remove(h, keys[0]) == 0);
    assert(h->tombstones == 1);

    char fresh[16];
    find_key_without_tombstone_on_path(h, fresh);
    assert(hm_put(h, fresh, 99) == 0);
    assert(h->capacity == 32);
    assert(h->tombstones == 0);

    for (int i = 1; i < N; i++) {
        assert(hm_get(h, keys[i], &value) == 0 && value == i);
    }
    assert(hm_get(h, keys[0], &value) == HM_NOT_FOUND);
    assert(hm_get(h, fresh, &value) == HM_OK && value == 99);

    hm_free(h);
}

static void test_tombstone_reuse_at_threshold_does_not_resize(void)
{
    struct hashmap *h = hm_create();
    assert(h != NULL);

    enum { N = 11 };
    static char keys[N][32];
    int value = -1;

    for (int i = 0; i < N; i++) {
        snprintf(keys[i], sizeof(keys[i]), "reuse-%d", i);
        assert(hm_put(h, keys[i], i * 10 + 1) == 0);
    }
    assert(h->capacity == 16);
    assert(h->count == N);
    assert(h->tombstones == 0);

    assert(hm_remove(h, keys[0]) == 0);
    assert(h->count == 10);
    assert(h->tombstones == 1);

    assert(hm_put(h, keys[0], 999) == 0);
    assert(h->capacity == 16);
    assert(h->count == N);
    assert(h->tombstones == 0);
    assert(hm_get(h, keys[0], &value) == 0 && value == 999);

    for (int i = 1; i < N; i++) {
        assert(hm_get(h, keys[i], &value) == 0 && value == i * 10 + 1);
    }

    hm_free(h);
}

static void test_key_ownership_and_empty_key(void)
{
    struct hashmap *h = hm_create();
    assert(h != NULL);

    char key[16] = "mutable";
    int value = 0;

    assert(hm_put(h, key, -5) == 0);
    snprintf(key, sizeof(key), "%s", "changed");
    assert(hm_get(h, "mutable", &value) == 0 && value == -5);
    assert(hm_get(h, "changed", &value) == HM_NOT_FOUND);

    assert(hm_put(h, "", 7) == 0);
    assert(hm_get(h, "", &value) == 0 && value == 7);
    assert(hm_put(h, "", -8) == 0);
    assert(hm_get(h, "", &value) == 0 && value == -8);
    assert(h->count == 2);

    hm_free(h);
}

static void test_probe_wraparound(void)
{
    struct hashmap *h = hm_create();
    assert(h != NULL);

    char keys[4][16];
    find_keys_in_bucket(h, keys, 4, h->capacity, h->capacity - 1);

    int value = -1;
    assert(hm_put(h, keys[0], 10) == HM_OK);
    assert(hm_put(h, keys[1], 20) == HM_OK);
    assert(hm_put(h, keys[2], 30) == HM_OK);
    assert(h->count == 3);
    assert(hm_get(h, keys[1], &value) == HM_OK && value == 20);
    assert(hm_get(h, keys[2], &value) == HM_OK && value == 30);

    // Remove the slot at the end of the array, then reuse it while other
    // colliding keys remain reachable across the wraparound boundary.
    assert(hm_remove(h, keys[0]) == HM_OK);
    assert(hm_get(h, keys[1], &value) == HM_OK && value == 20);
    assert(hm_put(h, keys[2], 300) == HM_OK);
    assert(h->count == 2);
    assert(hm_remove(h, keys[1]) == HM_OK);
    assert(hm_put(h, keys[3], 40) == HM_OK);
    assert(h->count == 2);
    assert(h->tombstones == 1);

    assert(hm_get(h, keys[0], &value) == HM_NOT_FOUND);
    assert(hm_get(h, keys[1], &value) == HM_NOT_FOUND);
    assert(hm_get(h, keys[2], &value) == HM_OK && value == 300);
    assert(hm_get(h, keys[3], &value) == HM_OK && value == 40);

    hm_free(h);
}

static void test_clear_and_reuse(void)
{
    struct hashmap *h = hm_create();
    assert(h != NULL);

    assert(hm_put(h, "one", 1) == HM_OK);
    assert(hm_put(h, "two", 2) == HM_OK);
    assert(hm_put(h, "three", 3) == HM_OK);
    assert(hm_remove(h, "two") == HM_OK);

    size_t capacity = h->capacity;
    assert(hm_clear(h) == HM_OK);
    assert(h->capacity == capacity);
    assert(h->count == 0);
    assert(h->tombstones == 0);
    assert(hm_size(h) == 0);

    for (size_t i = 0; i < h->capacity; i++) {
        assert(h->slots[i].state == SLOT_EMPTY);
    }

    int value = -1;
    assert(hm_get(h, "one", &value) == HM_NOT_FOUND);
    assert(hm_get(h, "two", &value) == HM_NOT_FOUND);
    assert(hm_get(h, "three", &value) == HM_NOT_FOUND);
    assert(hm_put(h, "four", 4) == HM_OK);
    assert(hm_get(h, "four", &value) == HM_OK && value == 4);

    hm_free(h);
}

static void test_reserve_capacity(void)
{
    struct hashmap *h = hm_create();
    assert(h != NULL);

    assert(h->capacity == 16);
    assert(hm_reserve(h, 11) == HM_OK);
    assert(h->capacity == 16);
    assert(hm_reserve(h, 12) == HM_OK);
    assert(h->capacity == 32);
    assert(hm_reserve(h, 5) == HM_OK);
    assert(h->capacity == 32);
    assert(hm_reserve(h, 100) == HM_OK);
    assert(h->capacity == 256);

    size_t before = h->capacity;
    assert(hm_reserve(h, SIZE_MAX) == HM_CAPACITY_OVERFLOW);
    assert(h->capacity == before);
    assert(h->count == 0);
    hm_free(h);

    h = hm_create();
    assert(h != NULL);

    char keys[11][32];
    for (int i = 0; i < 11; i++) {
        snprintf(keys[i], sizeof(keys[i]), "reserve-%d", i);
        assert(hm_put(h, keys[i], i) == HM_OK);
    }
    assert(hm_remove(h, keys[0]) == HM_OK);
    assert(h->capacity == 16);
    assert(h->count == 10);
    assert(h->tombstones == 1);

    // Reserve clears tombstones when it needs to guarantee insertion headroom
    // without increasing capacity.
    assert(hm_reserve(h, 11) == HM_OK);
    assert(h->capacity == 16);
    assert(h->tombstones == 0);

    int value = -1;
    for (int i = 1; i < 11; i++) {
        assert(hm_get(h, keys[i], &value) == HM_OK && value == i);
    }

    hm_free(h);
}

static void test_compact_removes_tombstones(void)
{
    enum { N = 11 };
    struct hashmap *h = hm_create();
    assert(h != NULL);

    char keys[N][32];
    for (int i = 0; i < N; i++) {
        snprintf(keys[i], sizeof(keys[i]), "compact-%d", i);
        assert(hm_put(h, keys[i], i * 5 + 1) == HM_OK);
    }
    assert(h->capacity == 16);
    assert(h->count == N);
    assert(h->tombstones == 0);

    // With no tombstones, compaction is a no-op and does not allocate.
    hm_test_fail_allocation_after(0);
    assert(hm_compact(h) == HM_OK);
    assert(hm_reserve(h, 12) == HM_OUT_OF_MEMORY);
    hm_test_allow_all_allocations();
    assert(h->capacity == 16);
    assert(h->count == N);
    assert(h->tombstones == 0);

    assert(hm_remove(h, keys[0]) == HM_OK);
    assert(hm_remove(h, keys[4]) == HM_OK);
    assert(hm_remove(h, keys[10]) == HM_OK);
    assert(h->capacity == 16);
    assert(h->count == 8);
    assert(h->tombstones == 3);

    // Allocation failure leaves capacity, entries, and tombstones unchanged.
    hm_test_fail_allocation_after(0);
    assert(hm_compact(h) == HM_OUT_OF_MEMORY);
    hm_test_allow_all_allocations();
    assert(h->capacity == 16);
    assert(h->count == 8);
    assert(h->tombstones == 3);

    int value = -1;
    for (int i = 0; i < N; i++) {
        enum hm_status status = hm_get(h, keys[i], &value);
        if (i == 0 || i == 4 || i == 10) {
            assert(status == HM_NOT_FOUND);
        } else {
            assert(status == HM_OK && value == i * 5 + 1);
        }
    }

    assert(hm_compact(h) == HM_OK);
    assert(h->capacity == 16);
    assert(h->count == 8);
    assert(h->tombstones == 0);

    for (int i = 0; i < N; i++) {
        enum hm_status status = hm_get(h, keys[i], &value);
        if (i == 0 || i == 4 || i == 10) {
            assert(status == HM_NOT_FOUND);
        } else {
            assert(status == HM_OK && value == i * 5 + 1);
        }
    }

    hm_free(h);
}

static void test_long_collision_chain_across_resizes(void)
{
    enum { N = 48, FITS_IN_64 = 40 };
    struct hashmap *h = hm_create();
    assert(h != NULL);

    char keys[N][16];
    find_keys_in_bucket(h, keys, N, 64, 63);

    for (int i = 0; i < FITS_IN_64; i++) {
        assert(hm_put(h, keys[i], i * 7 + 1) == HM_OK);
    }
    assert(h->capacity == 64);
    assert(h->count == FITS_IN_64);
    assert(h->tombstones == 0);

    int value = -1;
    for (int i = 0; i < FITS_IN_64; i++) {
        assert(hm_get(h, keys[i], &value) == HM_OK && value == i * 7 + 1);
    }

    for (int i = 0; i < FITS_IN_64; i += 3) {
        assert(hm_remove(h, keys[i]) == HM_OK);
    }
    assert(h->count == FITS_IN_64 - 14);
    assert(h->tombstones == 14);

    for (int i = 0; i < FITS_IN_64; i += 3) {
        assert(hm_get(h, keys[i], &value) == HM_NOT_FOUND);
        assert(hm_put(h, keys[i], i * 7 + 2) == HM_OK);
    }
    assert(h->capacity == 64);
    assert(h->count == FITS_IN_64);
    assert(h->tombstones == 0);

    for (int i = FITS_IN_64; i < N; i++) {
        assert(hm_put(h, keys[i], i * 7 + 1) == HM_OK);
    }
    assert(h->capacity == 128);
    assert(h->count == N);
    assert(h->tombstones == 0);

    for (int i = 0; i < N; i++) {
        int expected = i * 7 + 1;
        if (i < FITS_IN_64 && i % 3 == 0) {
            expected++;
        }
        assert(hm_get(h, keys[i], &value) == HM_OK && value == expected);
    }

    hm_free(h);
}

static void test_deletion_heavy_tombstone_churn(void)
{
    enum { N = 80, ROUNDS = 50 };
    struct hashmap *h = hm_create();
    assert(h != NULL);

    char keys[N][16];
    find_keys_in_bucket(h, keys, N, 128, 127);
    for (int i = 0; i < N; i++) {
        assert(hm_put(h, keys[i], i) == HM_OK);
    }
    assert(h->capacity == 128);
    assert(h->count == N);
    assert(h->tombstones == 0);

    for (int round = 0; round < ROUNDS; round++) {
        for (int i = 0; i < N; i++) {
            assert(hm_remove(h, keys[i]) == HM_OK);
        }
        assert(h->capacity == 128);
        assert(h->count == 0);
        assert(h->tombstones == N);

        for (int i = 0; i < N; i++) {
            assert(hm_put(h, keys[i], round * 1000 + i) == HM_OK);
        }
        assert(h->capacity == 128);
        assert(h->count == N);
        assert(h->tombstones == 0);

        int value = -1;
        for (int i = 0; i < N; i++) {
            assert(hm_get(h, keys[i], &value) == HM_OK &&
                   value == round * 1000 + i);
        }
    }

    hm_free(h);
}

static void test_allocation_failure_sweep(void)
{
    char keys[11][32];
    for (int i = 0; i < 11; i++) {
        snprintf(keys[i], sizeof(keys[i]), "sweep-%d", i);
    }

    // hm_create performs two allocations.
    unsigned create_failures = 0;
    for (size_t fail_after = 0; fail_after < 8; fail_after++) {
        hm_test_fail_allocation_after(fail_after);
        struct hashmap *h = hm_create();
        hm_test_allow_all_allocations();
        if (h != NULL) {
            hm_free(h);
            break;
        }
        create_failures++;
    }
    assert(create_failures == 2);

    // A plain insertion performs one allocation for the copied key.
    for (size_t fail_after = 0; fail_after <= 1; fail_after++) {
        struct hashmap *h = hm_create();
        assert(h != NULL);

        hm_test_fail_allocation_after(fail_after);
        enum hm_status status = hm_put(h, "sweep-single", 77);
        hm_test_allow_all_allocations();

        int value = -1;
        if (fail_after == 0) {
            assert(status == HM_OUT_OF_MEMORY);
            assert(h->count == 0);
            assert(hm_get(h, "sweep-single", &value) == HM_NOT_FOUND);
        } else {
            assert(status == HM_OK);
            assert(h->count == 1);
            assert(hm_get(h, "sweep-single", &value) == HM_OK && value == 77);
        }
        hm_free(h);
    }

    // Growth with tombstones performs a resize allocation followed by a key
    // copy allocation.
    for (size_t fail_after = 0; fail_after <= 2; fail_after++) {
        struct hashmap *h = hm_create();
        assert(h != NULL);
        for (int i = 0; i < 11; i++) {
            assert(hm_put(h, keys[i], i) == HM_OK);
        }
        assert(hm_remove(h, keys[0]) == HM_OK);
        assert(h->capacity == 16);
        assert(h->count == 10);
        assert(h->tombstones == 1);

        char new_key[16];
        find_key_without_tombstone_on_path(h, new_key);

        hm_test_fail_allocation_after(fail_after);
        enum hm_status status = hm_put(h, new_key, 99);
        hm_test_allow_all_allocations();

        int value = -1;
        if (fail_after == 0) {
            assert(status == HM_OUT_OF_MEMORY);
            assert(h->capacity == 16);
            assert(h->count == 10);
            assert(h->tombstones == 1);
        } else if (fail_after == 1) {
            assert(status == HM_OUT_OF_MEMORY);
            assert(h->capacity == 32);
            assert(h->count == 10);
            assert(h->tombstones == 0);
        } else {
            assert(status == HM_OK);
            assert(h->capacity == 32);
            assert(h->count == 11);
            assert(h->tombstones == 0);
        }

        for (int i = 1; i < 11; i++) {
            assert(hm_get(h, keys[i], &value) == HM_OK && value == i);
        }
        if (fail_after < 2) {
            assert(hm_get(h, new_key, &value) == HM_NOT_FOUND);
            assert(hm_put(h, new_key, 99) == HM_OK);
        }
        assert(hm_get(h, new_key, &value) == HM_OK && value == 99);
        hm_free(h);
    }

    // Reusing a tombstone performs only the key copy allocation.
    for (size_t fail_after = 0; fail_after <= 1; fail_after++) {
        struct hashmap *h = hm_create();
        assert(h != NULL);
        for (int i = 0; i < 11; i++) {
            assert(hm_put(h, keys[i], i) == HM_OK);
        }
        assert(hm_remove(h, keys[0]) == HM_OK);
        assert(h->capacity == 16);
        assert(h->count == 10);
        assert(h->tombstones == 1);

        hm_test_fail_allocation_after(fail_after);
        enum hm_status status = hm_put(h, keys[0], 123);
        hm_test_allow_all_allocations();

        int value = -1;
        if (fail_after == 0) {
            assert(status == HM_OUT_OF_MEMORY);
            assert(h->capacity == 16);
            assert(h->count == 10);
            assert(h->tombstones == 1);
            assert(hm_get(h, keys[0], &value) == HM_NOT_FOUND);
            assert(hm_put(h, keys[0], 123) == HM_OK);
        } else {
            assert(status == HM_OK);
            assert(h->capacity == 16);
            assert(h->count == 11);
            assert(h->tombstones == 0);
        }
        assert(hm_get(h, keys[0], &value) == HM_OK && value == 123);
        for (int i = 1; i < 11; i++) {
            assert(hm_get(h, keys[i], &value) == HM_OK && value == i);
        }
        hm_free(h);
    }

    // Capacity growth through hm_reserve performs one allocation.
    for (size_t fail_after = 0; fail_after <= 1; fail_after++) {
        struct hashmap *h = hm_create();
        assert(h != NULL);

        hm_test_fail_allocation_after(fail_after);
        enum hm_status status = hm_reserve(h, 12);
        hm_test_allow_all_allocations();

        if (fail_after == 0) {
            assert(status == HM_OUT_OF_MEMORY);
            assert(h->capacity == 16);
        } else {
            assert(status == HM_OK);
            assert(h->capacity == 32);
        }
        hm_free(h);
    }

    // Same-capacity rehash through hm_reserve performs one allocation.
    for (size_t fail_after = 0; fail_after <= 1; fail_after++) {
        struct hashmap *h = hm_create();
        assert(h != NULL);
        for (int i = 0; i < 11; i++) {
            assert(hm_put(h, keys[i], i) == HM_OK);
        }
        assert(hm_remove(h, keys[0]) == HM_OK);
        assert(h->capacity == 16);
        assert(h->count == 10);
        assert(h->tombstones == 1);

        hm_test_fail_allocation_after(fail_after);
        enum hm_status status = hm_reserve(h, 11);
        hm_test_allow_all_allocations();

        int value = -1;
        if (fail_after == 0) {
            assert(status == HM_OUT_OF_MEMORY);
            assert(h->capacity == 16);
            assert(h->count == 10);
            assert(h->tombstones == 1);
        } else {
            assert(status == HM_OK);
            assert(h->capacity == 16);
            assert(h->count == 10);
            assert(h->tombstones == 0);
        }
        for (int i = 1; i < 11; i++) {
            assert(hm_get(h, keys[i], &value) == HM_OK && value == i);
        }
        hm_free(h);
    }

    // Compaction with tombstones performs one allocation.
    for (size_t fail_after = 0; fail_after <= 1; fail_after++) {
        struct hashmap *h = hm_create();
        assert(h != NULL);
        for (int i = 0; i < 11; i++) {
            assert(hm_put(h, keys[i], i) == HM_OK);
        }
        assert(hm_remove(h, keys[0]) == HM_OK);
        assert(h->capacity == 16);
        assert(h->count == 10);
        assert(h->tombstones == 1);

        hm_test_fail_allocation_after(fail_after);
        enum hm_status status = hm_compact(h);
        hm_test_allow_all_allocations();

        int value = -1;
        if (fail_after == 0) {
            assert(status == HM_OUT_OF_MEMORY);
            assert(h->capacity == 16);
            assert(h->count == 10);
            assert(h->tombstones == 1);
        } else {
            assert(status == HM_OK);
            assert(h->capacity == 16);
            assert(h->count == 10);
            assert(h->tombstones == 0);
        }
        for (int i = 1; i < 11; i++) {
            assert(hm_get(h, keys[i], &value) == HM_OK && value == i);
        }
        hm_free(h);
    }

    // A reserve request that already fits does not allocate.
    struct hashmap *h = hm_create();
    assert(h != NULL);
    hm_test_fail_allocation_after(0);
    assert(hm_reserve(h, 5) == HM_OK);
    assert(hm_reserve(h, 12) == HM_OUT_OF_MEMORY);
    hm_test_allow_all_allocations();
    assert(h->capacity == 16);
    hm_free(h);
}

static void test_allocation_failures(void)
{
    hm_test_allow_all_allocations();

    hm_test_fail_allocation_after(0);
    assert(hm_create() == NULL);
    hm_test_allow_all_allocations();

    hm_test_fail_allocation_after(1);
    assert(hm_create() == NULL);
    hm_test_allow_all_allocations();

    struct hashmap *h = hm_create();
    assert(h != NULL);

    hm_test_fail_allocation_after(0);
    assert(hm_put(h, "first", 1) == HM_OUT_OF_MEMORY);
    hm_test_allow_all_allocations();
    assert(h->count == 0);
    assert(hm_put(h, "first", 1) == HM_OK);
    assert(h->count == 1);
    hm_free(h);

    // Resize allocation failure leaves the original table unchanged.
    h = hm_create();
    assert(h != NULL);
    char keys[11][32];
    for (int i = 0; i < 11; i++) {
        snprintf(keys[i], sizeof(keys[i]), "alloc-%d", i);
        assert(hm_put(h, keys[i], i) == HM_OK);
    }
    assert(h->capacity == 16);
    assert(h->count == 11);

    hm_test_fail_allocation_after(0);
    assert(hm_put(h, "new", 99) == HM_OUT_OF_MEMORY);
    hm_test_allow_all_allocations();
    assert(h->capacity == 16);
    assert(h->count == 11);
    int value = -1;
    for (int i = 0; i < 11; i++) {
        assert(hm_get(h, keys[i], &value) == HM_OK && value == i);
    }
    assert(hm_get(h, "new", &value) == HM_NOT_FOUND);

    // Resize can succeed before a later key-copy failure. Existing entries
    // must remain intact and the failed key must not be present.
    hm_test_fail_allocation_after(1);
    assert(hm_put(h, "new", 99) == HM_OUT_OF_MEMORY);
    hm_test_allow_all_allocations();
    assert(h->capacity == 32);
    assert(h->count == 11);
    assert(h->tombstones == 0);
    for (int i = 0; i < 11; i++) {
        assert(hm_get(h, keys[i], &value) == HM_OK && value == i);
    }
    assert(hm_get(h, "new", &value) == HM_NOT_FOUND);
    assert(hm_put(h, "new", 99) == HM_OK);
    assert(hm_get(h, "new", &value) == HM_OK && value == 99);
    hm_free(h);

    // Reserve allocation failure preserves the current capacity.
    h = hm_create();
    assert(h != NULL);
    hm_test_fail_allocation_after(0);
    assert(hm_reserve(h, 12) == HM_OUT_OF_MEMORY);
    hm_test_allow_all_allocations();
    assert(h->capacity == 16);
    assert(hm_reserve(h, 12) == HM_OK);
    assert(h->capacity == 32);
    hm_free(h);

    // Rehashing at the same capacity can also fail without altering the map.
    h = hm_create();
    assert(h != NULL);
    for (int i = 0; i < 11; i++) {
        assert(hm_put(h, keys[i], i) == HM_OK);
    }
    assert(hm_remove(h, keys[0]) == HM_OK);
    assert(h->capacity == 16);
    assert(h->count == 10);
    assert(h->tombstones == 1);

    hm_test_fail_allocation_after(0);
    assert(hm_reserve(h, 11) == HM_OUT_OF_MEMORY);
    hm_test_allow_all_allocations();
    assert(h->capacity == 16);
    assert(h->count == 10);
    assert(h->tombstones == 1);
    assert(hm_reserve(h, 11) == HM_OK);
    assert(h->capacity == 16);
    assert(h->tombstones == 0);
    for (int i = 1; i < 11; i++) {
        assert(hm_get(h, keys[i], &value) == HM_OK && value == i);
    }
    hm_free(h);
}

static void test_null_arguments(void)
{
    struct hashmap *h = hm_create();
    assert(h != NULL);

    int value = 0;
    assert(hm_put(NULL, "x", 1) == HM_INVALID_ARGUMENT);
    assert(hm_put(h, NULL, 1) == HM_INVALID_ARGUMENT);
    assert(hm_get(NULL, "x", &value) == HM_INVALID_ARGUMENT);
    assert(hm_get(h, NULL, &value) == HM_INVALID_ARGUMENT);
    assert(hm_get(h, "x", NULL) == HM_INVALID_ARGUMENT);
    assert(hm_remove(NULL, "x") == HM_INVALID_ARGUMENT);
    assert(hm_remove(h, NULL) == HM_INVALID_ARGUMENT);
    hm_free(NULL);
    hm_free(h);
}

/*
 * Published SipHash-2-4 vectors: the seed is bytes 00 to 0f and message n is
 * the n bytes 00, 01, 02 and so on.
 */
static void test_siphash_reference_vectors(void)
{
    static const uint64_t expected[64] = {
        UINT64_C(0x726fdb47dd0e0e31), UINT64_C(0x74f839c593dc67fd),
        UINT64_C(0x0d6c8009d9a94f5a), UINT64_C(0x85676696d7fb7e2d),
        UINT64_C(0xcf2794e0277187b7), UINT64_C(0x18765564cd99a68d),
        UINT64_C(0xcbc9466e58fee3ce), UINT64_C(0xab0200f58b01d137),
        UINT64_C(0x93f5f5799a932462), UINT64_C(0x9e0082df0ba9e4b0),
        UINT64_C(0x7a5dbbc594ddb9f3), UINT64_C(0xf4b32f46226bada7),
        UINT64_C(0x751e8fbc860ee5fb), UINT64_C(0x14ea5627c0843d90),
        UINT64_C(0xf723ca908e7af2ee), UINT64_C(0xa129ca6149be45e5),
        UINT64_C(0x3f2acc7f57c29bdb), UINT64_C(0x699ae9f52cbe4794),
        UINT64_C(0x4bc1b3f0968dd39c), UINT64_C(0xbb6dc91da77961bd),
        UINT64_C(0xbed65cf21aa2ee98), UINT64_C(0xd0f2cbb02e3b67c7),
        UINT64_C(0x93536795e3a33e88), UINT64_C(0xa80c038ccd5ccec8),
        UINT64_C(0xb8ad50c6f649af94), UINT64_C(0xbce192de8a85b8ea),
        UINT64_C(0x17d835b85bbb15f3), UINT64_C(0x2f2e6163076bcfad),
        UINT64_C(0xde4daaaca71dc9a5), UINT64_C(0xa6a2506687956571),
        UINT64_C(0xad87a3535c49ef28), UINT64_C(0x32d892fad841c342),
        UINT64_C(0x7127512f72f27cce), UINT64_C(0xa7f32346f95978e3),
        UINT64_C(0x12e0b01abb051238), UINT64_C(0x15e034d40fa197ae),
        UINT64_C(0x314dffbe0815a3b4), UINT64_C(0x027990f029623981),
        UINT64_C(0xcadcd4e59ef40c4d), UINT64_C(0x9abfd8766a33735c),
        UINT64_C(0x0e3ea96b5304a7d0), UINT64_C(0xad0c42d6fc585992),
        UINT64_C(0x187306c89bc215a9), UINT64_C(0xd4a60abcf3792b95),
        UINT64_C(0xf935451de4f21df2), UINT64_C(0xa9538f0419755787),
        UINT64_C(0xdb9acddff56ca510), UINT64_C(0xd06c98cd5c0975eb),
        UINT64_C(0xe612a3cb9ecba951), UINT64_C(0xc766e62cfcadaf96),
        UINT64_C(0xee64435a9752fe72), UINT64_C(0xa192d576b245165a),
        UINT64_C(0x0a8787bf8ecb74b2), UINT64_C(0x81b3e73d20b49b6f),
        UINT64_C(0x7fa8220ba3b2ecea), UINT64_C(0x245731c13ca42499),
        UINT64_C(0xb78dbfaf3a8d83bd), UINT64_C(0xea1ad565322a1a0b),
        UINT64_C(0x60e61c23a3795013), UINT64_C(0x6606d7e446282b93),
        UINT64_C(0x6ca4ecb15c5f91e1), UINT64_C(0x9f626da15c9625f3),
        UINT64_C(0xe51b38608ef25f57), UINT64_C(0x958a324ceb064572),
    };
    const uint64_t seed[2] = { UINT64_C(0x0706050403020100),
                               UINT64_C(0x0f0e0d0c0b0a0908) };
    unsigned char message[64];

    for (size_t i = 0; i < 64; i++) {
        message[i] = (unsigned char)i;
    }
    for (size_t length = 0; length < 64; length++) {
        assert(hm_test_siphash24(seed, message, length) == expected[length]);
    }
}

static uint64_t fnv1a(const char *key)
{
    uint64_t hash = UINT64_C(14695981039346656037);
    for (const unsigned char *p = (const unsigned char *)key; *p; p++) {
        hash ^= *p;
        hash *= UINT64_C(1099511628211);
    }
    return hash;
}

// An attack on an unseeded hash: every key lands in one bucket under FNV-1a,
// which openhash used before 1.1.0. In one bucket, the distances from the home
// slots would add up to N * (N - 1) / 2. Spread out, they stay near N.
static void test_crafted_keys_do_not_cluster(void)
{
    enum { N = 512, CAPACITY = 1024 };
    struct hashmap *h = hm_create();
    assert(h != NULL);
    assert(hm_reserve(h, N) == HM_OK);
    assert(h->capacity == CAPACITY);

    int inserted = 0;
    for (int i = 0; inserted < N; i++) {
        char key[16];
        snprintf(key, sizeof(key), "c%d", i);
        if (fnv1a(key) % CAPACITY == 0) {
            assert(hm_put(h, key, i) == HM_OK);
            inserted++;
        }
    }
    assert(h->capacity == CAPACITY);

    size_t distance = 0;
    for (size_t i = 0; i < CAPACITY; i++) {
        if (h->slots[i].state == SLOT_OCCUPIED) {
            size_t home = bucket_of(h, h->slots[i].key, CAPACITY);
            distance += (i + CAPACITY - home) % CAPACITY;
        }
    }
    assert(distance < (size_t)N * 8);
    hm_free(h);
}

static void test_each_map_gets_its_own_seed(void)
{
    hm_test_use_random_seed();
    struct hashmap *first = hm_create();
    struct hashmap *second = hm_create();
    assert(first != NULL && second != NULL);

    // Both halves must be random. Each check fails by chance once in 2^64.
    assert(first->seed[0] != second->seed[0]);
    assert(first->seed[1] != second->seed[1]);
    assert(first->seed[0] != first->seed[1]);

    // A map keeps its seed, or its entries could no longer be found.
    uint64_t seed[2] = { first->seed[0], first->seed[1] };
    assert(hm_put(first, "key", 1) == HM_OK);
    assert(hm_reserve(first, 100) == HM_OK);
    assert(hm_clear(first) == HM_OK);
    assert(first->seed[0] == seed[0] && first->seed[1] == seed[1]);

    hm_free(first);
    hm_free(second);
}

static void test_create_fails_without_random_bytes(void)
{
    hm_test_fail_random(1);
    assert(hm_create() == NULL);
    hm_test_fail_random(0);

    struct hashmap *h = hm_create();
    assert(h != NULL);
    hm_free(h);
}

static void run_map_tests(void)
{
    test_basic_put_get_update();
    test_remove_and_reinsert();
    test_tombstone_update_does_not_duplicate();
    test_resize_and_tombstone_heavy_lookups();
    test_resize_clears_tombstones();
    test_tombstone_reuse_at_threshold_does_not_resize();
    test_key_ownership_and_empty_key();
    test_probe_wraparound();
    test_clear_and_reuse();
    test_reserve_capacity();
    test_compact_removes_tombstones();
    test_long_collision_chain_across_resizes();
    test_deletion_heavy_tombstone_churn();
    test_allocation_failure_sweep();
    test_allocation_failures();
    test_null_arguments();
    test_crafted_keys_do_not_cluster();
}

int main(void)
{
    test_siphash_reference_vectors();
    test_each_map_gets_its_own_seed();
    test_create_fails_without_random_bytes();

    // The layout depends on the seed, so the map tests run with several fixed
    // seeds, which keeps a failure reproducible, and once with random ones.
    enum { SEEDS = 16 };
    for (uint64_t i = 0; i < SEEDS; i++) {
        hm_test_fix_seed(i * UINT64_C(0x9e3779b97f4a7c15), i);
        run_map_tests();
    }
    hm_test_use_random_seed();
    run_map_tests();

    puts("all tests passed");
    return 0;
}
