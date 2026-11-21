#include "hashmap.h"

#include <stdio.h>

static int put_or_report(struct hashmap *h, const char *key, int value)
{
    enum hm_status status = hm_put(h, key, value);
    if (status != HM_OK) {
        fprintf(stderr, "failed to store %s (status %d)\n", key, (int)status);
        return -1;
    }
    return 0;
}

static int print_lookup(const struct hashmap *h, const char *key)
{
    int value = 0;
    enum hm_status status = hm_get(h, key, &value);

    if (status == HM_OK) {
        printf("%s = %d\n", key, value);
        return 0;
    }
    if (status == HM_NOT_FOUND) {
        printf("%s not found\n", key);
        return 0;
    }

    fprintf(stderr, "failed to look up %s (status %d)\n", key, (int)status);
    return -1;
}

int main(void)
{
    struct hashmap *h = hm_create();
    if (h == NULL) {
        fprintf(stderr, "failed to create hashmap\n");
        return 1;
    }

    int failed = 0;
    failed |= put_or_report(h, "cat", 3) != 0;
    failed |= put_or_report(h, "dog", 7) != 0;
    failed |= put_or_report(h, "bird", 42) != 0;

    if (!failed) {
        failed |= print_lookup(h, "dog") != 0;
        failed |= print_lookup(h, "cat") != 0;
        failed |= print_lookup(h, "fish") != 0;
    }

    hm_free(h);
    return failed ? 1 : 0;
}
