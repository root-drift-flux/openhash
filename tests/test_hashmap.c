#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include "hashmap.h"

static uint64_t fnv1a(const char *key)
{
    uint64_t hash = UINT64_C(14695981039346656037);
    for (const unsigned char *p = (const unsigned char *)key; *p; p++) {
        hash ^= *p;
        hash *= UINT64_C(1099511628211);
    }
    return hash;
}

// Finds three distinct keys that all map to the same initial bucket.
static void find_colliding_keys(char keys[3][16], size_t capacity)
{
    for (int i = 0; ; i++) {
        char first[16];
        snprintf(first, sizeof(first), "k%d", i);
        size_t bucket = (size_t)(fnv1a(first) % capacity);

        for (int j = i + 1; ; j++) {
            char second[16];
            snprintf(second, sizeof(second), "k%d", j);
            if ((size_t)(fnv1a(second) % capacity) != bucket) {
                continue;
            }

            for (int k = j + 1; ; k++) {
                char third[16];
                snprintf(third, sizeof(third), "k%d", k);
                if ((size_t)(fnv1a(third) % capacity) == bucket) {
                    strcpy(keys[0], first);
                    strcpy(keys[1], second);
                    strcpy(keys[2], third);
                    return;
                }
            }
        }
    }
}

static void test_basic_put_get_update(void)
{
    hashmap *h = hm_create();
    assert(h != NULL);

    int value = -1;
    assert(hm_get(h, "missing", &value) == -1);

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
    hashmap *h = hm_create();
    assert(h != NULL);

    int value = -1;
    assert(hm_put(h, "cat", 3) == 0);
    assert(hm_put(h, "dog", 7) == 0);

    assert(hm_remove(h, "cat") == 0);
    assert(hm_remove(h, "cat") == -1);
    assert(hm_get(h, "cat", &value) == -1);
    assert(hm_get(h, "dog", &value) == 0 && value == 7);
    assert(h->count == 1);

    assert(hm_put(h, "cat", 11) == 0);
    assert(hm_get(h, "cat", &value) == 0 && value == 11);
    assert(h->count == 2);

    hm_free(h);
}

static void test_tombstone_update_does_not_duplicate(void)
{
    hashmap *h = hm_create();
    assert(h != NULL);

    char keys[3][16];
    find_colliding_keys(keys, h->capacity);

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
    assert(hm_remove(h, keys[1]) == 0);
    assert(hm_get(h, keys[1], &value) == -1);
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
    hashmap *h = hm_create();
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
        assert(hm_get(h, keys[i], &value) == -1);
    }
    for (int i = 1; i < N; i += 2) {
        assert(hm_get(h, keys[i], &value) == 0 && value == i * 3 + 1);
    }
    assert(hm_get(h, "definitely-missing", &value) == -1);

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
    hashmap *h = hm_create();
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

    assert(hm_put(h, "fresh", 99) == 0);
    assert(h->capacity == 32);
    assert(h->tombstones == 0);

    for (int i = 1; i < N; i++) {
        assert(hm_get(h, keys[i], &value) == 0 && value == i);
    }
    assert(hm_get(h, keys[0], &value) == -1);
    assert(hm_get(h, "fresh", &value) == 0 && value == 99);

    hm_free(h);
}

static void test_tombstone_reuse_at_threshold_does_not_resize(void)
{
    hashmap *h = hm_create();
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
    hashmap *h = hm_create();
    assert(h != NULL);

    char key[16] = "mutable";
    int value = 0;

    assert(hm_put(h, key, -5) == 0);
    strcpy(key, "changed");
    assert(hm_get(h, "mutable", &value) == 0 && value == -5);
    assert(hm_get(h, "changed", &value) == -1);

    assert(hm_put(h, "", 7) == 0);
    assert(hm_get(h, "", &value) == 0 && value == 7);
    assert(hm_put(h, "", -8) == 0);
    assert(hm_get(h, "", &value) == 0 && value == -8);
    assert(h->count == 2);

    hm_free(h);
}

static void test_null_arguments(void)
{
    hashmap *h = hm_create();
    assert(h != NULL);

    int value = 0;
    assert(hm_put(NULL, "x", 1) == -1);
    assert(hm_put(h, NULL, 1) == -1);
    assert(hm_get(NULL, "x", &value) == -1);
    assert(hm_get(h, NULL, &value) == -1);
    assert(hm_get(h, "x", NULL) == -1);
    assert(hm_remove(NULL, "x") == -1);
    assert(hm_remove(h, NULL) == -1);
    hm_free(NULL);
    hm_free(h);
}

int main(void)
{
    test_basic_put_get_update();
    test_remove_and_reinsert();
    test_tombstone_update_does_not_duplicate();
    test_resize_and_tombstone_heavy_lookups();
    test_resize_clears_tombstones();
    test_tombstone_reuse_at_threshold_does_not_resize();
    test_key_ownership_and_empty_key();
    test_null_arguments();
    puts("all tests passed");
    return 0;
}
