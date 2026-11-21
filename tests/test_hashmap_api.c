#ifdef NDEBUG
#undef NDEBUG
#endif
#include <assert.h>
#include <inttypes.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "hashmap.h"

enum { RANDOM_KEY_COUNT = 64 };

static uint32_t current_seed;

#define REQUIRE(condition)                                                     \
    do {                                                                       \
        if (!(condition)) {                                                    \
            fprintf(stderr,                                                    \
                    "model test failed (seed 0x%08" PRIx32 "): %s at %s:%d\n", \
                    current_seed, #condition, __FILE__, __LINE__);             \
            abort();                                                           \
        }                                                                      \
    } while (0)

struct visit_check {
    size_t count;
    long long sum;
};

static void visit_value(const char *key, int value, void *context)
{
    struct visit_check *check = context;
    assert(key != NULL);
    check->count++;
    check->sum += value;
}

static void visit_without_context(const char *key, int value, void *context)
{
    assert(key != NULL);
    assert(context == NULL);
    (void)value;
}

static uint32_t next_random(uint32_t *state)
{
    uint32_t x = *state;
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    *state = x;
    return x;
}

static void test_public_queries_and_null_arguments(void)
{
    int value = 12345;
    struct visit_check check = { 0, 0 };

    assert(hm_size(NULL) == 0);
    assert(hm_contains(NULL, "x") == -1);
    assert(hm_get(NULL, "x", &value) == HM_INVALID_ARGUMENT);
    assert(hm_put(NULL, "x", 1) == HM_INVALID_ARGUMENT);
    assert(hm_remove(NULL, "x") == HM_INVALID_ARGUMENT);
    assert(hm_clear(NULL) == HM_INVALID_ARGUMENT);
    assert(hm_reserve(NULL, 10) == HM_INVALID_ARGUMENT);
    assert(hm_compact(NULL) == HM_INVALID_ARGUMENT);
    assert(hm_foreach(NULL, visit_value, &check) == HM_INVALID_ARGUMENT);
    hm_free(NULL);

    struct hashmap *h = hm_create();
    assert(h != NULL);
    assert(hm_contains(h, NULL) == -1);
    assert(hm_get(h, NULL, &value) == HM_INVALID_ARGUMENT);
    assert(hm_get(h, "missing", NULL) == HM_INVALID_ARGUMENT);
    assert(hm_put(h, NULL, 1) == HM_INVALID_ARGUMENT);
    assert(hm_remove(h, NULL) == HM_INVALID_ARGUMENT);
    assert(hm_compact(h) == HM_OK);
    assert(hm_foreach(h, NULL, &check) == HM_INVALID_ARGUMENT);
    assert(hm_foreach(h, visit_value, &check) == HM_OK);
    assert(check.count == 0);

    assert(hm_get(h, "missing", &value) == HM_NOT_FOUND);
    assert(value == 12345);
    assert(hm_contains(h, "missing") == 0);
    assert(hm_size(h) == 0);

    assert(hm_put(h, "answer", 42) == HM_OK);
    assert(hm_size(h) == 1);
    assert(hm_contains(h, "answer") == 1);
    assert(hm_get(h, "answer", &value) == HM_OK && value == 42);
    assert(hm_foreach(h, visit_without_context, NULL) == HM_OK);
    assert(hm_put(h, "answer", -7) == HM_OK);
    assert(hm_size(h) == 1);
    assert(hm_get(h, "answer", &value) == HM_OK && value == -7);

    assert(hm_clear(h) == HM_OK);
    assert(hm_size(h) == 0);
    assert(hm_contains(h, "answer") == 0);
    assert(hm_remove(h, "answer") == HM_NOT_FOUND);
    hm_free(h);
}

static void test_iteration_and_string_variants(void)
{
    struct hashmap *h = hm_create();
    assert(h != NULL);

    assert(hm_reserve(h, 32) == HM_OK);
    assert(hm_put(h, "", -100) == HM_OK);
    assert(hm_put(h, "one", 1) == HM_OK);
    assert(hm_put(h, "two", 2) == HM_OK);
    assert(hm_put(h, "three", 3) == HM_OK);
    assert(hm_remove(h, "two") == HM_OK);

    char utf8_key[] = "caf\xc3\xa9";
    assert(hm_put(h, utf8_key, 66) == HM_OK);

    char high_bytes[] = "\x80\xff\x7f"
                        "bytes";
    assert(hm_put(h, high_bytes, 77) == HM_OK);

    enum { LONG_LENGTH = 4096 };
    char long_key[LONG_LENGTH + 1];
    memset(long_key, 'x', LONG_LENGTH);
    long_key[LONG_LENGTH] = '\0';
    assert(hm_put(h, long_key, 88) == HM_OK);
    long_key[LONG_LENGTH - 1] = 'y';
    int value = 0;
    assert(hm_get(h, long_key, &value) == HM_NOT_FOUND);
    long_key[LONG_LENGTH - 1] = 'x';

    struct visit_check check = { 0, 0 };
    assert(hm_foreach(h, visit_value, &check) == HM_OK);
    assert(check.count == 6);
    assert(check.sum == -100 + 1 + 3 + 66 + 77 + 88);

    assert(hm_get(h, utf8_key, &value) == HM_OK && value == 66);
    assert(hm_get(h, high_bytes, &value) == HM_OK && value == 77);
    assert(hm_get(h, long_key, &value) == HM_OK && value == 88);
    assert(hm_remove(h, long_key) == HM_OK);
    assert(hm_get(h, long_key, &value) == HM_NOT_FOUND);

    check.count = 0;
    check.sum = 0;
    assert(hm_foreach(h, visit_value, &check) == HM_OK);
    assert(check.count == 5);
    assert(check.sum == -100 + 1 + 3 + 66 + 77);

    hm_free(h);
}

static void verify_random_model(const struct hashmap *h, char keys[][32],
                                const int present[], const int expected[],
                                size_t model_size)
{
    REQUIRE(hm_size(h) == model_size);

    long long model_sum = 0;
    for (int i = 0; i < RANDOM_KEY_COUNT; i++) {
        int value = 67890;
        enum hm_status status = hm_get(h, keys[i], &value);
        if (present[i]) {
            REQUIRE(status == HM_OK && value == expected[i]);
            REQUIRE(hm_contains(h, keys[i]) == 1);
            model_sum += expected[i];
        } else {
            REQUIRE(status == HM_NOT_FOUND && value == 67890);
            REQUIRE(hm_contains(h, keys[i]) == 0);
        }
    }

    struct visit_check check = { 0, 0 };
    REQUIRE(hm_foreach(h, visit_value, &check) == HM_OK);
    REQUIRE(check.count == model_size);
    REQUIRE(check.sum == model_sum);
}

static void test_random_operations_against_model(uint32_t seed)
{
    enum { STEPS = 10000 };
    char keys[RANDOM_KEY_COUNT][32];
    int present[RANDOM_KEY_COUNT] = { 0 };
    int expected[RANDOM_KEY_COUNT] = { 0 };

    for (int i = 0; i < RANDOM_KEY_COUNT; i++) {
        snprintf(keys[i], sizeof(keys[i]), "random-key-%d", i);
    }

    current_seed = seed;
    struct hashmap *h = hm_create();
    REQUIRE(h != NULL);

    uint32_t random_state = seed;
    size_t model_size = 0;

    for (int step = 0; step < STEPS; step++) {
        int index = (int)(next_random(&random_state) % RANDOM_KEY_COUNT);
        uint32_t operation = next_random(&random_state) % 20;

        if (operation < 9) {
            int value = (int)(next_random(&random_state) % 2001) - 1000;
            REQUIRE(hm_put(h, keys[index], value) == HM_OK);
            if (!present[index]) {
                present[index] = 1;
                model_size++;
            }
            expected[index] = value;
        } else if (operation < 15) {
            enum hm_status status = hm_remove(h, keys[index]);
            if (present[index]) {
                REQUIRE(status == HM_OK);
                present[index] = 0;
                model_size--;
            } else {
                REQUIRE(status == HM_NOT_FOUND);
            }
        } else if (operation < 17) {
            int value = 12345;
            enum hm_status status = hm_get(h, keys[index], &value);
            if (present[index]) {
                REQUIRE(status == HM_OK && value == expected[index]);
            } else {
                REQUIRE(status == HM_NOT_FOUND && value == 12345);
            }
            REQUIRE(hm_contains(h, keys[index]) == (present[index] ? 1 : 0));
        } else if (operation < 18) {
            size_t min_entries = next_random(&random_state) % 200;
            REQUIRE(hm_reserve(h, min_entries) == HM_OK);
        } else if (operation < 19) {
            REQUIRE(hm_compact(h) == HM_OK);
        } else {
            REQUIRE(hm_clear(h) == HM_OK);
            memset(present, 0, sizeof(present));
            model_size = 0;
        }

        REQUIRE(hm_size(h) == model_size);

        if (step % 250 == 0) {
            verify_random_model(h, keys, present, expected, model_size);
        }
    }

    verify_random_model(h, keys, present, expected, model_size);
    hm_free(h);
}

static int parse_seed(const char *text, uint32_t *out_seed)
{
    char *end = NULL;
    unsigned long long value = strtoull(text, &end, 0);
    if (text[0] == '\0' || end == NULL || *end != '\0' || value == 0 ||
        value > UINT32_MAX) {
        return -1;
    }
    *out_seed = (uint32_t)value;
    return 0;
}

int main(int argc, char **argv)
{
    test_public_queries_and_null_arguments();
    test_iteration_and_string_variants();

    if (argc > 2) {
        fprintf(stderr, "usage: %s [seed]\n", argv[0]);
        return 1;
    }

    if (argc == 2) {
        uint32_t seed = 0;
        if (parse_seed(argv[1], &seed) != 0) {
            fprintf(stderr, "invalid seed: %s\n", argv[1]);
            return 1;
        }
        test_random_operations_against_model(seed);
    } else {
        static const uint32_t seeds[] = { UINT32_C(0x6d2b79f5),
                                          UINT32_C(0x1b873593),
                                          UINT32_C(0x85ebca6b),
                                          UINT32_C(0x9e3779b9) };
        for (size_t i = 0; i < sizeof(seeds) / sizeof(seeds[0]); i++) {
            test_random_operations_against_model(seeds[i]);
        }
    }

    puts("all API tests passed");
    return 0;
}
