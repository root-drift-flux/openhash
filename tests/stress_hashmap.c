#include <inttypes.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "hashmap.h"

#define STRESS_KEY_COUNT 1024u
#define STRESS_DEFAULT_STEPS 500000UL

static uint32_t stress_seed;

#define CHECK(condition)                                          \
    do {                                                          \
        if (!(condition)) {                                       \
            fprintf(stderr,                                       \
                    "stress test failed (seed 0x%08" PRIx32       \
                    "): %s at %s:%d\n",                           \
                    stress_seed, #condition, __FILE__, __LINE__); \
            abort();                                              \
        }                                                         \
    } while (0)

struct visit_totals {
    size_t count;
    long long sum;
};

static uint32_t next_random(uint32_t *state)
{
    uint32_t x = *state;
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    *state = x;
    return x;
}

static void visit_sum(const char *key, int value, void *context)
{
    struct visit_totals *totals = context;
    CHECK(key != NULL);
    totals->count++;
    totals->sum += value;
}

static void verify_all(const struct hashmap *h, char keys[][32],
                       const int present[], const int expected[],
                       size_t model_size)
{
    CHECK(hm_size(h) == model_size);

    long long model_sum = 0;
    for (unsigned i = 0; i < STRESS_KEY_COUNT; i++) {
        int value = 0x13572468;
        enum hm_status status = hm_get(h, keys[i], &value);
        if (present[i]) {
            CHECK(status == HM_OK);
            CHECK(value == expected[i]);
            CHECK(hm_contains(h, keys[i]) == 1);
            model_sum += expected[i];
        } else {
            CHECK(status == HM_NOT_FOUND);
            CHECK(value == 0x13572468);
            CHECK(hm_contains(h, keys[i]) == 0);
        }
    }

    struct visit_totals totals = { 0, 0 };
    CHECK(hm_foreach(h, visit_sum, &totals) == HM_OK);
    CHECK(totals.count == model_size);
    CHECK(totals.sum == model_sum);
}

static int parse_u32(const char *text, uint32_t *out_value)
{
    char *end = NULL;
    unsigned long long value = strtoull(text, &end, 0);
    if (text[0] == '\0' || end == NULL || *end != '\0' || value == 0 ||
        value > UINT32_MAX) {
        return -1;
    }
    *out_value = (uint32_t)value;
    return 0;
}

static int parse_steps(const char *text, unsigned long *out_steps)
{
    char *end = NULL;
    unsigned long value = strtoul(text, &end, 0);
    if (text[0] == '\0' || end == NULL || *end != '\0' || value == 0) {
        return -1;
    }
    *out_steps = value;
    return 0;
}

int main(int argc, char **argv)
{
    uint32_t seed = UINT32_C(0x9e3779b9);
    unsigned long steps = STRESS_DEFAULT_STEPS;

    if (argc > 3) {
        fprintf(stderr, "usage: %s [seed [steps]]\n", argv[0]);
        return 1;
    }
    if (argc >= 2 && parse_u32(argv[1], &seed) != 0) {
        fprintf(stderr, "invalid seed: %s\n", argv[1]);
        return 1;
    }
    if (argc >= 3 && parse_steps(argv[2], &steps) != 0) {
        fprintf(stderr, "invalid step count: %s\n", argv[2]);
        return 1;
    }

    stress_seed = seed;
    static char keys[STRESS_KEY_COUNT][32];
    static int present[STRESS_KEY_COUNT];
    static int expected[STRESS_KEY_COUNT];

    for (unsigned i = 0; i < STRESS_KEY_COUNT; i++) {
        snprintf(keys[i], sizeof(keys[i]), "stress-key-%u", i);
    }

    struct hashmap *h = hm_create();
    CHECK(h != NULL);

    uint32_t random_state = seed;
    size_t model_size = 0;

    for (unsigned long step = 0; step < steps; step++) {
        unsigned index = next_random(&random_state) % STRESS_KEY_COUNT;
        uint32_t operation = next_random(&random_state) % 100;

        if (operation < 45) {
            int value = (int)(next_random(&random_state) % 200001) - 100000;
            CHECK(hm_put(h, keys[index], value) == HM_OK);
            if (!present[index]) {
                present[index] = 1;
                model_size++;
            }
            expected[index] = value;
        } else if (operation < 75) {
            enum hm_status status = hm_remove(h, keys[index]);
            if (present[index]) {
                CHECK(status == HM_OK);
                present[index] = 0;
                model_size--;
            } else {
                CHECK(status == HM_NOT_FOUND);
            }
        } else if (operation < 87) {
            int value = 0x13572468;
            enum hm_status status = hm_get(h, keys[index], &value);
            if (present[index]) {
                CHECK(status == HM_OK);
                CHECK(value == expected[index]);
            } else {
                CHECK(status == HM_NOT_FOUND);
                CHECK(value == 0x13572468);
            }
        } else if (operation < 92) {
            CHECK(hm_contains(h, keys[index]) == (present[index] ? 1 : 0));
        } else if (operation < 96) {
            size_t min_entries = next_random(&random_state) % 2048;
            CHECK(hm_reserve(h, min_entries) == HM_OK);
        } else if (operation < 98) {
            CHECK(hm_compact(h) == HM_OK);
        } else if (operation < 99) {
            CHECK(hm_clear(h) == HM_OK);
            memset(present, 0, sizeof(present));
            model_size = 0;
        } else {
            verify_all(h, keys, present, expected, model_size);
        }

        CHECK(hm_size(h) == model_size);
        if (step % 5000 == 0) {
            verify_all(h, keys, present, expected, model_size);
        }
    }

    verify_all(h, keys, present, expected, model_size);

    CHECK(hm_clear(h) == HM_OK);
    memset(present, 0, sizeof(present));
    CHECK(hm_size(h) == 0);
    verify_all(h, keys, present, expected, 0);

    hm_free(h);
    printf("stress test passed (seed 0x%08" PRIx32 ", steps %lu)\n", seed,
           steps);
    return 0;
}
