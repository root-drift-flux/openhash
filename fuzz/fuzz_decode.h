#ifndef FUZZ_DECODE_H
#define FUZZ_DECODE_H

#include <stddef.h>
#include <stdint.h>

/* Reads the next input byte, or zero when the input is exhausted. */
static inline unsigned char take_byte(const uint8_t *data, size_t size,
                                      size_t *pos)
{
    if (*pos >= size) {
        return 0;
    }
    return data[(*pos)++];
}

/*
 * Reads the two value bytes in source order: the first byte is the high byte.
 * The reads must be separate statements. Both in one expression would leave
 * their order unspecified, so the same input could mean different values on
 * different compilers.
 */
static inline int decode_value(const uint8_t *data, size_t size, size_t *pos)
{
    uint16_t high = take_byte(data, size, pos);
    uint16_t low = take_byte(data, size, pos);
    return (int)((uint16_t)((high << 8) | low)) - 32768;
}

/* Reads the two reserve-size bytes in source order: first byte is the low. */
static inline size_t decode_min_entries(const uint8_t *data, size_t size,
                                        size_t *pos)
{
    size_t low = take_byte(data, size, pos);
    size_t high = take_byte(data, size, pos);
    return (low | (high << 8)) % 1024;
}

#endif
