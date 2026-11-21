#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "hashmap.h"

#define MAX_RUNS 100

#define OPENHASH_STRINGIFY_IMPL(value) #value
#define OPENHASH_STRINGIFY(value) OPENHASH_STRINGIFY_IMPL(value)

struct bench_result {
    double seconds;
    unsigned long long operations;
    long long checksum;
};

struct benchmark {
    const char *name;
    struct bench_result (*run)(void);
};

static void fail(const char *message)
{
    fprintf(stderr, "benchmark failure: %s\n", message);
    exit(1);
}

static void check_status(enum hm_status status)
{
    if (status != HM_OK) {
        fail("hashmap operation returned an error");
    }
}

static void *xmalloc(size_t size)
{
    void *ptr = malloc(size);
    if (ptr == NULL) {
        fail("out of memory");
    }
    return ptr;
}

static double now_seconds(void)
{
    struct timespec ts;
    if (timespec_get(&ts, TIME_UTC) != TIME_UTC) {
        fail("timespec_get failed");
    }
    return (double)ts.tv_sec + (double)ts.tv_nsec * 1e-9;
}

static void make_short_keys(char (*keys)[32], unsigned count,
                            const char *prefix)
{
    for (unsigned i = 0; i < count; i++) {
        snprintf(keys[i], 32, "%s%06u", prefix, i);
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

/*
 * These keys share a bucket only under the unseeded FNV-1a hash that openhash
 * 1.0 used. The crafted-key benchmarks still use them with the current
 * SipHash seeds, so they show that crafted keys no longer cluster.
 */
static void find_fnv_bucket_keys(char (*keys)[32], unsigned count,
                                 size_t capacity, size_t bucket)
{
    unsigned found = 0;
    for (unsigned i = 0; found < count; i++) {
        char candidate[32];
        snprintf(candidate, sizeof(candidate), "col%u", i);
        if ((size_t)(fnv1a(candidate) % capacity) == bucket) {
            memcpy(keys[found], candidate, strlen(candidate) + 1);
            found++;
        }
    }
}

static struct bench_result bench_insert_short_unreserved(void)
{
    enum { N = 100000 };
    char (*keys)[32] = xmalloc(N * sizeof(*keys));
    make_short_keys(keys, N, "k");

    struct hashmap *h = hm_create();
    if (h == NULL) {
        fail("hm_create failed");
    }

    double start = now_seconds();
    for (unsigned i = 0; i < N; i++) {
        check_status(hm_put(h, keys[i], (int)i));
    }
    double elapsed = now_seconds() - start;

    long long checksum = (long long)hm_size(h);
    int value = 0;
    check_status(hm_get(h, keys[N - 1], &value));
    checksum += value;

    hm_free(h);
    free(keys);
    return (struct bench_result){ elapsed, N, checksum };
}

static struct bench_result bench_insert_short_reserved(void)
{
    enum { N = 100000 };
    char (*keys)[32] = xmalloc(N * sizeof(*keys));
    make_short_keys(keys, N, "k");

    struct hashmap *h = hm_create();
    if (h == NULL) {
        fail("hm_create failed");
    }

    double start = now_seconds();
    check_status(hm_reserve(h, N));
    for (unsigned i = 0; i < N; i++) {
        check_status(hm_put(h, keys[i], (int)i));
    }
    double elapsed = now_seconds() - start;

    long long checksum = (long long)hm_size(h);
    int value = 0;
    check_status(hm_get(h, keys[N - 1], &value));
    checksum += value;

    hm_free(h);
    free(keys);
    return (struct bench_result){ elapsed, N, checksum };
}

static struct bench_result bench_lookup_hit_short(void)
{
    enum { N = 100000 };
    char (*keys)[32] = xmalloc(N * sizeof(*keys));
    make_short_keys(keys, N, "k");

    struct hashmap *h = hm_create();
    if (h == NULL) {
        fail("hm_create failed");
    }
    check_status(hm_reserve(h, N));
    for (unsigned i = 0; i < N; i++) {
        check_status(hm_put(h, keys[i], (int)i));
    }

    long long checksum = 0;
    int value = 0;
    double start = now_seconds();
    for (unsigned i = 0; i < N; i++) {
        check_status(hm_get(h, keys[i], &value));
        checksum += value;
    }
    double elapsed = now_seconds() - start;

    hm_free(h);
    free(keys);
    return (struct bench_result){ elapsed, N, checksum };
}

static struct bench_result bench_lookup_miss_short(void)
{
    enum { N = 100000 };
    char (*keys)[32] = xmalloc(N * sizeof(*keys));
    char (*missing)[32] = xmalloc(N * sizeof(*missing));
    make_short_keys(keys, N, "k");
    make_short_keys(missing, N, "m");

    struct hashmap *h = hm_create();
    if (h == NULL) {
        fail("hm_create failed");
    }
    check_status(hm_reserve(h, N));
    for (unsigned i = 0; i < N; i++) {
        check_status(hm_put(h, keys[i], (int)i));
    }

    long long checksum = 0;
    int value = 12345;
    double start = now_seconds();
    for (unsigned i = 0; i < N; i++) {
        if (hm_get(h, missing[i], &value) != HM_NOT_FOUND) {
            fail("missing lookup found a key");
        }
        checksum += value;
    }
    double elapsed = now_seconds() - start;

    hm_free(h);
    free(keys);
    free(missing);
    return (struct bench_result){ elapsed, N, checksum };
}

static struct bench_result bench_update_short(void)
{
    enum { N = 100000, UPDATES = 4 * N };
    char (*keys)[32] = xmalloc(N * sizeof(*keys));
    make_short_keys(keys, N, "k");

    struct hashmap *h = hm_create();
    if (h == NULL) {
        fail("hm_create failed");
    }
    check_status(hm_reserve(h, N));
    for (unsigned i = 0; i < N; i++) {
        check_status(hm_put(h, keys[i], (int)i));
    }

    uint32_t state = UINT32_C(0x9e3779b9);
    double start = now_seconds();
    for (unsigned i = 0; i < UPDATES; i++) {
        state ^= state << 13;
        state ^= state >> 17;
        state ^= state << 5;
        unsigned index = state % N;
        check_status(hm_put(h, keys[index], (int)(i % 1000000u)));
    }
    double elapsed = now_seconds() - start;

    long long checksum = (long long)hm_size(h);
    hm_free(h);
    free(keys);
    return (struct bench_result){ elapsed, UPDATES, checksum };
}

static void make_long_keys(char (*keys)[257], unsigned count)
{
    enum { LONG_LENGTH = 256 };
    for (unsigned i = 0; i < count; i++) {
        memset(keys[i], 'a' + (int)(i % 26), LONG_LENGTH);
        if (snprintf(keys[i] + LONG_LENGTH - 16, 17, "%016u", i) != 16) {
            fail("long key formatting failed");
        }
        keys[i][LONG_LENGTH] = '\0';
    }
}

static struct bench_result bench_insert_long_unreserved(void)
{
    enum { N = 10000 };
    char (*keys)[257] = xmalloc(N * sizeof(*keys));
    make_long_keys(keys, N);

    struct hashmap *h = hm_create();
    if (h == NULL) {
        fail("hm_create failed");
    }

    double start = now_seconds();
    for (unsigned i = 0; i < N; i++) {
        check_status(hm_put(h, keys[i], (int)i));
    }
    double elapsed = now_seconds() - start;

    long long checksum = (long long)hm_size(h);
    hm_free(h);
    free(keys);
    return (struct bench_result){ elapsed, N, checksum };
}

static struct bench_result bench_lookup_hit_long(void)
{
    enum { N = 10000 };
    char (*keys)[257] = xmalloc(N * sizeof(*keys));
    make_long_keys(keys, N);

    struct hashmap *h = hm_create();
    if (h == NULL) {
        fail("hm_create failed");
    }
    check_status(hm_reserve(h, N));
    for (unsigned i = 0; i < N; i++) {
        check_status(hm_put(h, keys[i], (int)i));
    }

    long long checksum = 0;
    int value = 0;
    double start = now_seconds();
    for (unsigned i = 0; i < N; i++) {
        check_status(hm_get(h, keys[i], &value));
        checksum += value;
    }
    double elapsed = now_seconds() - start;

    hm_free(h);
    free(keys);
    return (struct bench_result){ elapsed, N, checksum };
}

static struct bench_result bench_crafted_key_insert(void)
{
    enum { N = 512, TOTAL = 1024, CAPACITY = 1024, BUCKET = 1023 };
    char (*all)[32] = xmalloc(TOTAL * sizeof(*all));
    find_fnv_bucket_keys(all, TOTAL, CAPACITY, BUCKET);

    struct hashmap *h = hm_create();
    if (h == NULL) {
        fail("hm_create failed");
    }
    check_status(hm_reserve(h, N));

    double start = now_seconds();
    for (unsigned i = 0; i < N; i++) {
        check_status(hm_put(h, all[i], (int)i));
    }
    double elapsed = now_seconds() - start;

    long long checksum = (long long)hm_size(h);
    hm_free(h);
    free(all);
    return (struct bench_result){ elapsed, N, checksum };
}

static struct bench_result bench_crafted_key_lookup(void)
{
    enum { N = 512, TOTAL = 1024, CAPACITY = 1024, BUCKET = 1023 };
    char (*all)[32] = xmalloc(TOTAL * sizeof(*all));
    find_fnv_bucket_keys(all, TOTAL, CAPACITY, BUCKET);

    struct hashmap *h = hm_create();
    if (h == NULL) {
        fail("hm_create failed");
    }
    check_status(hm_reserve(h, N));
    for (unsigned i = 0; i < N; i++) {
        check_status(hm_put(h, all[i], (int)i));
    }

    long long checksum = 0;
    int value = 0;
    double start = now_seconds();
    for (unsigned i = 0; i < N; i++) {
        check_status(hm_get(h, all[i], &value));
        checksum += value;
    }
    for (unsigned i = N; i < TOTAL; i++) {
        if (hm_get(h, all[i], &value) != HM_NOT_FOUND) {
            fail("collision miss found a key");
        }
    }
    double elapsed = now_seconds() - start;

    hm_free(h);
    free(all);
    return (struct bench_result){ elapsed, 2ULL * N, checksum };
}

static struct bench_result bench_delete_reinsert_churn(void)
{
    enum { N = 20000, ROUNDS = 20 };
    char (*keys)[32] = xmalloc(N * sizeof(*keys));
    make_short_keys(keys, N, "churn");

    struct hashmap *h = hm_create();
    if (h == NULL) {
        fail("hm_create failed");
    }
    check_status(hm_reserve(h, N));
    for (unsigned i = 0; i < N; i++) {
        check_status(hm_put(h, keys[i], (int)i));
    }

    double start = now_seconds();
    for (unsigned round = 0; round < ROUNDS; round++) {
        for (unsigned i = 0; i < N; i++) {
            check_status(hm_remove(h, keys[i]));
        }
        for (unsigned i = 0; i < N; i++) {
            check_status(hm_put(h, keys[i], (int)(round * N + i)));
        }
    }
    double elapsed = now_seconds() - start;

    long long checksum = (long long)hm_size(h);
    int value = 0;
    check_status(hm_get(h, keys[N - 1], &value));
    checksum += value;

    hm_free(h);
    free(keys);
    return (struct bench_result){ elapsed, (unsigned long long)ROUNDS * 2 * N,
                                  checksum };
}

static struct bench_result bench_compact_after_deletion(void)
{
    enum { N = 48000 };
    char (*keys)[32] = xmalloc(N * sizeof(*keys));
    make_short_keys(keys, N, "compact");

    struct hashmap *h = hm_create();
    if (h == NULL) {
        fail("hm_create failed");
    }
    check_status(hm_reserve(h, N));
    for (unsigned i = 0; i < N; i++) {
        check_status(hm_put(h, keys[i], (int)i));
    }
    for (unsigned i = 0; i < N; i += 2) {
        check_status(hm_remove(h, keys[i]));
    }

    double start = now_seconds();
    check_status(hm_compact(h));
    double elapsed = now_seconds() - start;

    long long checksum = (long long)hm_size(h);
    int value = 0;
    check_status(hm_get(h, keys[1], &value));
    checksum += value;

    hm_free(h);
    free(keys);
    return (struct bench_result){ elapsed, 1, checksum };
}

static int compare_double(const void *left, const void *right)
{
    double a = *(const double *)left;
    double b = *(const double *)right;
    return (a > b) - (a < b);
}

static const char *compiler_description(void)
{
#if defined(__clang__)
    return "Clang " __clang_version__;
#elif defined(_MSC_VER)
    return "MSVC " OPENHASH_STRINGIFY(_MSC_VER);
#elif defined(__GNUC__)
    return "GCC " __VERSION__;
#else
    return "unknown";
#endif
}

static const char *optimization_status(void)
{
#if defined(__OPTIMIZE__)
    return "enabled";
#elif defined(__GNUC__) || defined(__clang__)
    return "disabled";
#else
    return "not reported";
#endif
}

int main(int argc, char **argv)
{
    int runs = 5;

    if (argc > 2) {
        fprintf(stderr, "usage: %s [runs]\n", argv[0]);
        return 1;
    }
    if (argc == 2) {
        char *end = NULL;
        long value = strtol(argv[1], &end, 10);
        if (argv[1][0] == '\0' || end == NULL || *end != '\0' || value < 1 ||
            value > MAX_RUNS) {
            fprintf(stderr, "invalid run count: %s\n", argv[1]);
            return 1;
        }
        runs = (int)value;
    }

    static const struct benchmark benchmarks[] = {
        { "insert_short_unreserved", bench_insert_short_unreserved },
        { "insert_short_reserved", bench_insert_short_reserved },
        { "lookup_hit_short", bench_lookup_hit_short },
        { "lookup_miss_short", bench_lookup_miss_short },
        { "update_short", bench_update_short },
        { "insert_long_unreserved", bench_insert_long_unreserved },
        { "lookup_hit_long", bench_lookup_hit_long },
        { "crafted_key_insert", bench_crafted_key_insert },
        { "crafted_key_lookup", bench_crafted_key_lookup },
        { "delete_reinsert_churn", bench_delete_reinsert_churn },
        { "compact_after_deletion", bench_compact_after_deletion },
    };

    printf("compiler: %s\n", compiler_description());
    printf("optimization: %s\n", optimization_status());
    printf("runs: %d (median)\n", runs);
    printf("%-28s %12s %12s %14s\n", "benchmark", "median_ms", "operations",
           "ns_per_op");

    for (size_t b = 0; b < sizeof(benchmarks) / sizeof(benchmarks[0]); b++) {
        double times[MAX_RUNS];
        unsigned long long operations = 0;
        for (int run = 0; run < runs; run++) {
            struct bench_result result = benchmarks[b].run();
            times[run] = result.seconds;
            operations = result.operations;
        }
        qsort(times, (size_t)runs, sizeof(times[0]), compare_double);
        double median = times[runs / 2];
        double ns_per_op =
            operations == 0 ? 0.0 : median * 1e9 / (double)operations;
        printf("%-28s %12.3f %12llu %14.2f\n", benchmarks[b].name,
               median * 1000.0, operations, ns_per_op);
    }

    return 0;
}
