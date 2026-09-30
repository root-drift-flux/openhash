#ifdef NDEBUG
#undef NDEBUG
#endif
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "hashmap.h"

typedef struct {
    size_t count;
    long long sum;
} visit_check;

static void visit_value(const char *key, int value, void *context)
{
    visit_check *check = context;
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
    visit_check check = { 0, 0 };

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

    hashmap *h = hm_create();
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
    hashmap *h = hm_create();
    assert(h != NULL);

    assert(hm_reserve(h, 32) == HM_OK);
    assert(hm_put(h, "", -100) == HM_OK);
    assert(hm_put(h, "one", 1) == HM_OK);
    assert(hm_put(h, "two", 2) == HM_OK);
    assert(hm_put(h, "three", 3) == HM_OK);
    assert(hm_remove(h, "two") == HM_OK);

    char utf8_key[] = "caf\xc3\xa9";
    assert(hm_put(h, utf8_key, 66) == HM_OK);

    char high_bytes[] = "\x80\xff\x7f" "bytes";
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

    visit_check check = { 0, 0 };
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

static void test_random_operations_against_model(void)
{
    enum { KEY_COUNT = 64, STEPS = 10000 };
    static char keys[KEY_COUNT][32];
    static int present[KEY_COUNT];
    static int expected[KEY_COUNT];

    for (int i = 0; i < KEY_COUNT; i++) {
        snprintf(keys[i], sizeof(keys[i]), "random-key-%d", i);
    }

    hashmap *h = hm_create();
    assert(h != NULL);

    uint32_t random_state = UINT32_C(0x6d2b79f5);
    size_t model_size = 0;

    for (int step = 0; step < STEPS; step++) {
        int index = (int)(next_random(&random_state) % KEY_COUNT);
        uint32_t operation = next_random(&random_state) % 10;

        if (operation < 5) {
            int value = (int)(next_random(&random_state) % 2001) - 1000;
            assert(hm_put(h, keys[index], value) == HM_OK);
            if (!present[index]) {
                present[index] = 1;
                model_size++;
            }
            expected[index] = value;
        } else if (operation < 8) {
            hm_status status = hm_remove(h, keys[index]);
            if (present[index]) {
                assert(status == HM_OK);
                present[index] = 0;
                model_size--;
            } else {
                assert(status == HM_NOT_FOUND);
            }
        } else if (operation < 9) {
            int value = 12345;
            hm_status status = hm_get(h, keys[index], &value);
            if (present[index]) {
                assert(status == HM_OK && value == expected[index]);
            } else {
                assert(status == HM_NOT_FOUND && value == 12345);
            }
            assert(hm_contains(h, keys[index]) == (present[index] ? 1 : 0));
            assert(hm_size(h) == model_size);
        } else {
            assert(hm_clear(h) == HM_OK);
            memset(present, 0, sizeof(present));
            model_size = 0;
        }

        if (step % 250 == 0) {
            assert(hm_size(h) == model_size);
            long long model_sum = 0;
            for (int i = 0; i < KEY_COUNT; i++) {
                int value = 67890;
                hm_status status = hm_get(h, keys[i], &value);
                if (present[i]) {
                    assert(status == HM_OK && value == expected[i]);
                    assert(hm_contains(h, keys[i]) == 1);
                    model_sum += expected[i];
                } else {
                    assert(status == HM_NOT_FOUND && value == 67890);
                    assert(hm_contains(h, keys[i]) == 0);
                }
            }

            visit_check check = { 0, 0 };
            assert(hm_foreach(h, visit_value, &check) == HM_OK);
            assert(check.count == model_size);
            assert(check.sum == model_sum);
        }
    }

    hm_free(h);
}

int main(void)
{
    test_public_queries_and_null_arguments();
    test_iteration_and_string_variants();
    test_random_operations_against_model();
    puts("all API tests passed");
    return 0;
}
