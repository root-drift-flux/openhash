# OpenHash Codebase: Educational Bug Breakdown

> **Historical note:** This document analyzes the original pre-fix code and is
> kept for reference. Its suggested snippets are incomplete and superseded by
> the current implementation in `hashmap.c` and `tests/test_hashmap.c`
> (bounded probing, tombstone-aware load factor and resizing, `NULL` guards,
> and portable hash types). In particular, the `count >= capacity` guard in
> Bug 1 ignores tombstones and does not prevent loops when no `SLOT_EMPTY`
> slot remains.

 This document provides a detailed breakdown of four critical bugs identified in the `openhash` C codebase. For each bug, we analyze the exact affected code segment, explain the underlying C concepts and why the code fails, and provide a corrected snippet.
 
 ---
 
 ## 1. Infinite Loop on Overfill
 
 ### Affected Code (`hashmap.c`)
 ```c
 int hm_put(hashmap *h, const char *key, int value) 
 {
 	size_t index = hash_key(key) % h->capacity;        // add key 
 
     while (h->slots[index].state == SLOT_OCCUPIED) {   // box taken?
         if (strcmp(h->slots[index].key, key) == 0) {   // by this same key?
             h->slots[index].value = value;             // update, done
             return 0;
         }
         
         index = (index + 1) % h->capacity;             // else walk to next box
     }
 // ...
 ```
 
 ### Educational Explanation
 This hash map uses an **open addressing** collision resolution strategy (specifically linear probing). When a hash collision occurs, the algorithm walks linearly forward to find the next available slot. 
 
 However, the hash map is initialized with a fixed `capacity` of 16 in `hm_create()` and lacks **resizing logic**. If you attempt to insert a 17th unique key (or even probe through a completely full table looking for an empty slot), the `while` loop condition `h->slots[index].state == SLOT_OCCUPIED` will always be true. The code will loop indefinitely, advancing `index` and wrapping around `capacity` without ever finding an exit condition (like `SLOT_EMPTY` or `SLOT_TOMBSTONE`).
 
 To work properly, open addressed hash maps must maintain a healthy **load factor** (the ratio of `count` to `capacity`, typically kept below 0.75). When the table gets too full, the internal array should be reallocated to a larger size, and the existing elements must be rehashed and redistributed. At a bare minimum, the function must abort if the capacity is reached.
 
 ### Corrected Code Snippet
 A basic fix prevents the infinite loop when full. A robust fix would also trigger a resize (not fully implemented here for brevity).
 
 ```c
 int hm_put(hashmap *h, const char *key, int value) 
 {
     if (h == NULL || key == NULL) return -1;
     
     // Prevent infinite loop if table is full. 
     // In a real implementation, this is where hm_resize(h) would be called.
     if (h->count >= h->capacity) {
         return -1; 
     }
 
     size_t index = hash_key(key) % h->capacity;
 
     // Probe loop
     // Note: The probe condition is also flawed (see Bug 2).
     // ...
 ```
 
 ---
 
 ## 2. Tombstone Duplicate Keys
 
 ### Affected Code (`hashmap.c`)
 ```c
     while (h->slots[index].state == SLOT_OCCUPIED) {   // box taken?
         if (strcmp(h->slots[index].key, key) == 0) {   // by this same key?
             h->slots[index].value = value;             // update, done
             return 0;
         }
         
         index = (index + 1) % h->capacity;             // else walk to next box
     }
 
     h->slots[index].key = strdup(key);
 ```
 
 ### Educational Explanation
 When elements are removed from an open addressed hash map, their slots are marked as `SLOT_TOMBSTONE` rather than `SLOT_EMPTY`. This prevents breaking the probe chain for other elements that collided and were stored further down the array.
 
 While `hm_get` correctly loops while `state != SLOT_EMPTY` (stepping over tombstones), `hm_put` only loops while `state == SLOT_OCCUPIED`. When `hm_put` encounters a tombstone, the loop terminates, and it inserts the key right there. 
 
 Why is this bad? The key being inserted might already exist further down the probe chain (inserted *before* the tombstone was created). Because `hm_put` stops at the tombstone, it fails to find the existing key, resulting in a **duplicate key** being inserted into the hash map. This violates the map's uniqueness guarantee and creates orphan entries that can't be reliably retrieved.
 
 ### Corrected Code Snippet
 `hm_put` must probe over both occupied slots *and* tombstones to check for duplicates, while remembering the location of the *first* tombstone it saw so it can reuse it if the key isn't found.
 
 ```c
     size_t index = hash_key(key) % h->capacity;
     size_t insert_index = h->capacity; // Sentinel value representing "not found"
 
     while (h->slots[index].state != SLOT_EMPTY) {
         if (h->slots[index].state == SLOT_TOMBSTONE) {
             // Remember the first tombstone we see to reuse it
             if (insert_index == h->capacity) {
                 insert_index = index;
             }
         } else if (h->slots[index].state == SLOT_OCCUPIED) {
             if (strcmp(h->slots[index].key, key) == 0) {
                 h->slots[index].value = value; // Update existing key
                 return 0;
             }
         }
         index = (index + 1) % h->capacity;
     }
 
     // If we passed a tombstone, use its slot. Otherwise, use the empty slot we hit.
     if (insert_index != h->capacity) {
         index = insert_index;
     }
 
     h->slots[index].key = strdup(key);
 ```
 
 ---
 
 ## 3. Hash Constants Truncation
 
 ### Affected Code (`hashmap.c`)
 ```c
 static size_t hash_key(const char *key)
 {
     size_t hash = 14695981039346656037UL;    // FNV offset basis (64-bit) 
     for (const char *p = key; *p; p++) {
         hash ^= (unsigned char)*p;           // XOR in the byte 
         hash *= 1099511628211UL;             // multiply by FNV prime 
     }
 
     return hash;
 }
 ```
 
 ### Educational Explanation
 The constants hardcoded here belong to the 64-bit version of the **FNV-1a** hash algorithm. There are two severe platform-dependency issues in this snippet:
 
 1. **`size_t` Width Variation:** The C standard dictates that `size_t` is the unsigned integer type returned by the `sizeof` operator. On 64-bit systems, it is 64 bits wide. But on 32-bit systems, it is 32 bits wide. If this code runs on a 32-bit system, the 64-bit literal is silently truncated, irreparably damaging the hash algorithm's avalanche properties and distribution.
 2. **`UL` Suffix:** The `UL` suffix stands for `unsigned long`. The size of `unsigned long` is not strictly 64 bits across all systems. Specifically, on the 64-bit Windows data model (LLP64), `unsigned long` remains 32 bits. This forces the compiler to truncate the literal before it even assigns it to the variable!
 
 For 64-bit constants, one must use fixed-width integer types (`uint64_t`) and the `ULL` suffix (or the `UINT64_C()` macro).
 
 ### Corrected Code Snippet
 Using `<stdint.h>`, we guarantee the variable holds 64 bits and the literals are properly sized across all platforms.
 
 ```c
 #include <stdint.h>
 
 // Return uint64_t to ensure the FNV-1a 64-bit algorithm computes correctly
 static uint64_t hash_key(const char *key)
 {
     uint64_t hash = 14695981039346656037ULL; // ULL ensures a 64-bit literal
     for (const char *p = key; *p; p++) {
         hash ^= (unsigned char)*p;
         hash *= 1099511628211ULL;
     }
 
     return hash;
 }
 ```
 
 ---
 
 ## 4. Null Pointer Dereference
 
 ### Affected Code (`hashmap.c`)
 ```c
 int hm_put(hashmap *h, const char *key, int value) 
 {
 	size_t index = hash_key(key) % h->capacity; 
 // ...
 
 int hm_get(hashmap *h, const char *key, int *out_value)
 {
    size_t index = hash_key(key) % h->capacity;
 // ...
 ```
 
 ### Educational Explanation
 A cornerstone of robust C programming is **defensive programming**. When exposing an API to callers, you cannot trust that the arguments provided are valid. 
 
 In `hm_put`, `hm_get`, and `hm_remove`, there are no checks to ensure that the `hashmap *h` or the `const char *key` pointers are valid before dereferencing them. If a caller accidentally passes `NULL`, attempting to read `h->capacity` or passing `key` into `hash_key` will cause a **segmentation fault** (an invalid memory access), abruptly crashing the entire program.
 
 By adding a simple `NULL` check at the boundary of your API functions, you convert a catastrophic program crash into a predictable, handleable error code.
 
 ### Corrected Code Snippet
 Add guard clauses at the beginning of the public functions.
 
 ```c
 int hm_put(hashmap *h, const char *key, int value) 
 {
     // Guard clause prevents undefined behavior and crashes
     if (h == NULL || key == NULL) {
         return -1;
     }
 
 	size_t index = hash_key(key) % h->capacity;
     // ...
 }
 
 int hm_get(hashmap *h, const char *key, int *out_value)
 {
     if (h == NULL || key == NULL || out_value == NULL) {
         return -1;
     }
     // ...
 }
 ```