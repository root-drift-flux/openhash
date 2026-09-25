#ifndef HASHMAP_H
#define HASHMAP_H
#include <stddef.h>

typedef enum {
	SLOT_EMPTY,
	SLOT_OCCUPIED,
	SLOT_TOMBSTONE

} slot_state;


typedef struct {
    char        *key;
    int         value;
    slot_state  state;
} slot;


typedef struct {
    slot    *slots;
    size_t  capacity;
    size_t  count;
    size_t  tombstones;
} hashmap;

hashmap *hm_create(void);
void    hm_free(hashmap *h);
// Returns 0 on success, -1 on invalid arguments or allocation failure.
int     hm_put(hashmap *h, const char *key, int value);
// Returns 0 and writes *out_value when found, -1 otherwise.
int     hm_get(hashmap *h, const char *key, int *out_value);
// Returns 0 when removed, -1 if not found or invalid arguments.
int     hm_remove(hashmap *h, const char *key);

#endif
