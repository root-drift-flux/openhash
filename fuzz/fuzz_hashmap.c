#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "hashmap_internal.h"

#define MODEL_CAPACITY 64u
#define MAX_KEY_LENGTH 32u
#define MAX_OPERATIONS 1024u

struct model_entry {
    char key[MAX_KEY_LENGTH + 1];
    int value;
};

struct foreach_check {
    const struct model_entry *entries;
    size_t count;
    unsigned char seen[MODEL_CAPACITY];
    size_t visited;
    long long sum;
    int valid;
};

#define FUZZ_CHECK(condition)                                               \
    do {                                                                    \
        if (!(condition)) {                                                 \
            fprintf(stderr, "fuzz check failed: %s at %s:%d\n", #condition, \
                    __FILE__, __LINE__);                                    \
            abort();                                                        \
        }                                                                   \
    } while (0)

static unsigned char take_byte(const uint8_t *data, size_t size, size_t *pos)
{
    if (*pos >= size) {
        return 0;
    }
    return data[(*pos)++];
}

static void make_key(const uint8_t *data, size_t size, size_t *pos, char *key)
{
    size_t length = take_byte(data, size, pos) % (MAX_KEY_LENGTH + 1);
    for (size_t i = 0; i < length; i++) {
        unsigned char byte = take_byte(data, size, pos);
        if (byte == 0) {
            byte = 1;
        }
        key[i] = (char)byte;
    }
    key[length] = '\0';
}

static int model_find(const struct model_entry *entries, size_t count,
                      const char *key)
{
    for (size_t i = 0; i < count; i++) {
        if (strcmp(entries[i].key, key) == 0) {
            return (int)i;
        }
    }
    return -1;
}

static void check_visit(const char *key, int value, void *context)
{
    struct foreach_check *check = context;
    if (!check->valid || key == NULL) {
        check->valid = 0;
        return;
    }

    int index = model_find(check->entries, check->count, key);
    if (index < 0 || check->entries[index].value != value ||
        check->seen[index]) {
        check->valid = 0;
        return;
    }

    check->seen[index] = 1;
    check->visited++;
    check->sum += value;
}

static void verify_foreach(const struct hashmap *h,
                           const struct model_entry *entries, size_t count)
{
    struct foreach_check check;
    memset(&check, 0, sizeof(check));
    check.entries = entries;
    check.count = count;
    check.valid = 1;

    FUZZ_CHECK(hm_foreach(h, check_visit, &check) == HM_OK);
    FUZZ_CHECK(check.valid);
    FUZZ_CHECK(check.visited == count);

    long long expected_sum = 0;
    for (size_t i = 0; i < count; i++) {
        expected_sum += entries[i].value;
    }
    FUZZ_CHECK(check.sum == expected_sum);
}

static void verify_all(const struct hashmap *h,
                       const struct model_entry *entries, size_t count)
{
    FUZZ_CHECK(hm_size(h) == count);
    for (size_t i = 0; i < count; i++) {
        int value = 0x13572468;
        FUZZ_CHECK(hm_get(h, entries[i].key, &value) == HM_OK);
        FUZZ_CHECK(value == entries[i].value);
        FUZZ_CHECK(hm_contains(h, entries[i].key) == 1);
    }
    verify_foreach(h, entries, count);
}

int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size)
{
    /* A fixed seed makes every input reproducible. See docs/TESTING.md. */
    hm_test_fix_seed(0, 0);
    struct hashmap *h = hm_create();
    FUZZ_CHECK(h != NULL);

    struct model_entry entries[MODEL_CAPACITY];
    size_t model_count = 0;
    size_t pos = 0;

    for (size_t operation = 0; pos < size && operation < MAX_OPERATIONS;
         operation++) {
        uint8_t op = take_byte(data, size, &pos) % 17;
        char key[MAX_KEY_LENGTH + 1];
        make_key(data, size, &pos, key);

        if (op < 6) {
            int value =
                (int)((uint16_t)(((uint16_t)take_byte(data, size, &pos) << 8) |
                                 take_byte(data, size, &pos))) -
                32768;
            int index = model_find(entries, model_count, key);
            if (index >= 0) {
                FUZZ_CHECK(hm_put(h, key, value) == HM_OK);
                entries[index].value = value;
            } else if (model_count < MODEL_CAPACITY) {
                FUZZ_CHECK(hm_put(h, key, value) == HM_OK);
                size_t length = strlen(key);
                memcpy(entries[model_count].key, key, length + 1);
                entries[model_count].value = value;
                model_count++;
            }
        } else if (op < 10) {
            int index = model_find(entries, model_count, key);
            enum hm_status status = hm_remove(h, key);
            if (index >= 0) {
                FUZZ_CHECK(status == HM_OK);
                entries[index] = entries[model_count - 1];
                model_count--;
            } else {
                FUZZ_CHECK(status == HM_NOT_FOUND);
            }
        } else if (op == 10) {
            int value = 0x13572468;
            int index = model_find(entries, model_count, key);
            enum hm_status status = hm_get(h, key, &value);
            if (index >= 0) {
                FUZZ_CHECK(status == HM_OK);
                FUZZ_CHECK(value == entries[index].value);
            } else {
                FUZZ_CHECK(status == HM_NOT_FOUND);
                FUZZ_CHECK(value == 0x13572468);
            }
        } else if (op == 11) {
            int index = model_find(entries, model_count, key);
            FUZZ_CHECK(hm_contains(h, key) == (index >= 0 ? 1 : 0));
            FUZZ_CHECK(hm_size(h) == model_count);
        } else if (op == 12) {
            size_t min_entries = ((size_t)take_byte(data, size, &pos) |
                                  ((size_t)take_byte(data, size, &pos) << 8)) %
                                 1024;
            FUZZ_CHECK(hm_reserve(h, min_entries) == HM_OK);
            FUZZ_CHECK(hm_size(h) == model_count);
        } else if (op == 13) {
            FUZZ_CHECK(hm_compact(h) == HM_OK);
            FUZZ_CHECK(hm_size(h) == model_count);
            verify_foreach(h, entries, model_count);
        } else if (op == 14) {
            FUZZ_CHECK(hm_clear(h) == HM_OK);
            model_count = 0;
            FUZZ_CHECK(hm_size(h) == 0);
        } else if (op == 15) {
            verify_foreach(h, entries, model_count);
        } else {
            FUZZ_CHECK(hm_reserve(h, SIZE_MAX) == HM_CAPACITY_OVERFLOW);
            FUZZ_CHECK(hm_size(h) == model_count);
        }

        FUZZ_CHECK(hm_size(h) == model_count);
    }

    verify_all(h, entries, model_count);
    hm_free(h);
    return 0;
}
