#ifdef NDEBUG
#undef NDEBUG
#endif
#include <assert.h>
#include <stdint.h>
#include <stdio.h>

#include "fuzz/fuzz_decode.h"

/*
 * The decoders must consume input bytes in source order. They used to read
 * two bytes inside one expression, which leaves the order unspecified and
 * made the meaning of an input depend on the compiler.
 */
static void test_value_byte_order(void)
{
    const uint8_t input[] = { 0x01, 0x02 };
    size_t pos = 0;

    /* First byte is the high byte: (0x01 << 8) | 0x02 - 32768. */
    assert(decode_value(input, sizeof input, &pos) ==
           (int)((0x01u << 8) | 0x02u) - 32768);
    assert(pos == 2);
}

static void test_min_entries_byte_order(void)
{
    const uint8_t input[] = { 0x01, 0x02 };
    size_t pos = 0;

    /* First byte is the low byte: 0x01 | (0x02 << 8), then modulo 1024. */
    assert(decode_min_entries(input, sizeof input, &pos) ==
           (0x01u | (0x02u << 8)) % 1024u);
    assert(pos == 2);
}

static void test_exhausted_input_reads_zero(void)
{
    const uint8_t nothing[1] = { 0 };
    size_t pos = 0;

    /* Past the end of the input the decoders read zero bytes, as before. */
    assert(decode_value(nothing, 0, &pos) == -32768);
    assert(decode_min_entries(nothing, 0, &pos) == 0);
    assert(pos == 0);
}

int main(void)
{
    test_value_byte_order();
    test_min_entries_byte_order();
    test_exhausted_input_reads_zero();
    puts("all fuzz decode tests passed");
    return 0;
}
