# Using ht.h in C

Start with the [complete example in the README](README.md#your-first-map) if this is your first hash table. This guide explains the operations, followed by the full function reference and advanced configuration.

Use a C23 compiler with `-std=c23`, or a C++11 or later compiler. The header uses `nullptr` and empty initializers (`{}`). C23 builds use `[[maybe_unused]]` for generated functions and prefer the standard `<stdbit.h>` bit operations when that header is available.

## Choose a map or a set

A key is the thing you search for, such as a user ID or a fruit name. A map stores one value for each key, such as a score or a quantity. A set stores keys alone, so you can check whether an item is present. Both keep keys unique.

| What you want to store | Definition at file scope | Example entry |
|---|---|---|
| Integer keys with double values | `HT_DEFINE(Scores, int, double)` | `42` with value `9.5` |
| String keys with integer values | `HT_DEFINE_STR(Inventory, int)` | `"apple"` with value `3` |
| Integer keys with no values | `HT_DEFINE_SET(SeenUsers, int)` | `42` |
| String keys with no values | `HT_DEFINE_STR_SET(SeenWords)` | `"apple"` |

In `HT_DEFINE(Name, KeyType, ValueType)`, you choose the name, then the key type, then the value type. `STR` fixes the key type to `const char *` and compares string contents. `SET` means there is no value type. For example, the `int` in `HT_DEFINE_STR(Inventory, int)` is the value type.

These definitions create C types and functions with the name you chose as their prefix. `HT_DEFINE_STR(Inventory, int)` generates functions such as `Inventory_put` and `Inventory_get`. It does not allocate a map. Each `Inventory stock = {0}` declaration creates a separate empty instance.

## Add, read, update, and remove values

Copy `ht.h` into your project. Put this at the top of your C file, outside functions:

```c
#include "ht.h"
#include <stdio.h>

HT_DEFINE_STR(Inventory, int)
```

The following snippets go inside one `int main(void)` function, in order. First, create an empty map and add a key with its value:

```c
Inventory stock = {0};
int result = Inventory_put(&stock, "apple", 3);
if (result < 0) {
    Inventory_free(&stock);
    return 1;
}
```

The `&stock` argument passes the address of your map. `put` returns `1` when it adds a new key, `0` when it updates an existing key, and a negative number when allocation fails. Calling `put` again with `"apple"` changes the value of that entry, so the map still has one entry.

`get` returns a pointer to the stored value. Check for `NULL` before using it. Writing through the pointer updates the value in the map:

```c
int *quantity = Inventory_get(&stock, "apple");
if (quantity != NULL) {
    *quantity += 2;
    printf("apple: %d\n", *quantity); /* Prints 5. */
}

if (Inventory_get(&stock, "orange") == NULL) {
    puts("orange is missing");
}
```

Use `get_or` when you want a value directly and have a suitable default for a missing key. `has` answers only whether the key exists. `len` counts stored keys:

```c
printf("orange: %d\n", Inventory_get_or(&stock, "orange", 0));
printf("has apple: %d\n", Inventory_has(&stock, "apple"));
printf("entries: %zu\n", Inventory_len(&stock));
```

A default of `0` does not tell you whether the map stores a real zero or the key is missing. Use `get` or `has` when that distinction matters.

To remove an entry, pass `NULL` if you do not need its value back. Pass the address of an output variable if you do. Finish by releasing the map's storage:

```c
int removed_quantity = 0;
if (Inventory_del(&stock, "apple", &removed_quantity)) {
    printf("removed: %d\n", removed_quantity); /* Prints 5. */
}
Inventory_del(&stock, "orange", NULL); /* Missing keys return 0. */
Inventory_free(&stock);
return 0;
```

## String and memory rules

String maps and string sets keep the string pointer you pass in. They do not copy the text. String literals such as `"apple"` stay alive for the entire program and work in the examples above. If you use a character buffer or allocated string, keep its text unchanged and its memory alive while the key is stored. Reusing one buffer for several keys does not create separate stored strings.

The table copies key and value objects into its own storage. If an object is a pointer, it copies that pointer, not the pointed data. Deleting entries and freeing the table do not free memory that your pointers refer to. You manage that memory yourself.

A pointer returned by `get` or `upsert` points inside the table. Get a fresh pointer after an operation that can grow or rebuild the table, such as an insertion or `reserve`. Stop using an entry's pointer after deleting that entry, clearing the table, or freeing it.

Do not copy a populated map or set with struct assignment. That copies its storage pointers and gives two objects the same allocation, which can cause a double free. Pass the table's address to functions instead.

## Terms used in the reference

| Term | Meaning |
|---|---|
| Entry | One stored key and its value, or one key in a set |
| Length (`len`) | Number of entries you have stored |
| Capacity (`cap`) | Number of allocated slots, including unused slots |
| Reserve | Allocate enough space for a requested total number of entries |
| Hash | A number computed from a key to help choose where it is stored |
| Equality | The rule for deciding whether two keys represent the same key |
| Rehash | Rebuild the table's storage, either to grow it or clean up deleted slots |

In signatures below, `Name` means the name you chose, `K` means your key type, and `V` means your value type. For `Inventory`, read `Name_get` as `Inventory_get`, `K` as `const char *`, and `V` as `int`.

## Status codes

| Constant | Value | Meaning |
|---|---:|---|
| `HT_OK` | `0` | Operation succeeded |
| `HT_ENOMEM` | `-1` | Memory allocation failed or capacity/size calculation overflowed |
| `HT_EINVAL` | `-2` | Invalid argument (such as `key_size == 0` or oversized key/value in `ht_init`) |

## Typed map API

The definitions below generate functions for your chosen key and value types. A typed function accepts those C types directly, so `Inventory_put` accepts a string key and an integer value.

### Defining a typed map

```c
HT_DEFINE(Name, K, V)
HT_DEFINE_STR(Name, V)
HT_DEFINE_EX(Name, K, V, hashfn, eqfn)
```

| Macro | Key hashing and equality | When to use |
|---|---|---|
| `HT_DEFINE(Name, K, V)` | Raw bytes of `K` (fast 1/2/4/8-byte inline hash and compare, byte hash and `memcmp` for larger types) | Integers, pointers, and padding-free structs |
| `HT_DEFINE_STR(Name, V)` | Content of NUL-terminated `const char *` keys (`ht_hash_str`, `ht_eq_str`) | Borrowed C string keys |
| `HT_DEFINE_EX(Name, K, V, hashfn, eqfn)` | Custom `uint64_t hashfn(const K *k, uint64_t seed)` and `int eqfn(const K *a, const K *b)` | Structs with padding, floats (`-0.0` vs `0.0`, `NaN`), case-insensitive strings, or structs containing pointers |

`HT_DEFINE_STR` stores the `const char *` pointer itself and does not copy the string bytes. The pointed string must outlive its entry in the map.

Use the `STR` version to compare string contents. `HT_DEFINE(Name, const char *, V)` compares the pointer bytes, so different addresses containing the same text are different keys.

`HT_DEFINE_EX` applies a final mixing step to the number returned by `hashfn` to spread its bits across the table. Your hash and equality functions must agree: keys considered equal must produce the same hash for a given seed. Mixing cannot separate keys when your hash returns the same number for all of them.

### Initialization and lifecycle

Zero initialization works directly without calling `Name_init`:

```c
/* At file scope. */
HT_DEFINE(IntMap, int, double)

/* Inside your function. */
IntMap m = {0};   /* Empty and ready to use. */
```

Calling `Name_init(&m)` explicitly is also supported and seeds the table immediately.

| Function | Signature | Description |
|---|---|---|
| `Name_init` | `void Name_init(Name *m)` | Zeroes `m` and assigns an ASLR-derived seed |
| `Name_free` | `void Name_free(Name *m)` | Frees storage and resets `cap`, `len`, and `growth_left` to `0`. Preserves `seed` and `flags` so `m` remains usable as an empty map |
| `Name_clear` | `void Name_clear(Name *m)` | Removes all entries in O(cap) while keeping the allocated buffer |
| `Name_seed` | `void Name_seed(Name *m, uint64_t s)` | Sets a custom or deterministic seed. Must be called while the map is empty (`len == 0`) |
| `Name_reserve` | `int Name_reserve(Name *m, size_t n)` | Ensures capacity for at least `n` entries without growing, clearing tombstones if needed. Returns `HT_OK` or `HT_ENOMEM` |

### Queries and mutations

| Function | Signature | Description |
|---|---|---|
| `Name_len` | `size_t Name_len(const Name *m)` | Number of live entries |
| `Name_cap` | `size_t Name_cap(const Name *m)` | Allocated slot capacity (`0` or a power of two >= `16`) |
| `Name_empty` | `int Name_empty(const Name *m)` | Nonzero when `len == 0`, `0` otherwise |
| `Name_get` | `V *Name_get(const Name *m, K key)` | Pointer to stored value, or `NULL` if missing |
| `Name_get_or` | `V Name_get_or(const Name *m, K key, V def)` | Stored value by value if present, or `def` if missing |
| `Name_has` | `int Name_has(const Name *m, K key)` | Returns `1` if `key` is present, `0` otherwise |
| `Name_put` | `int Name_put(Name *m, K key, V val)` | Inserts a key and value, or updates the value of an existing key. Returns `1` if inserted, `0` if updated, or `HT_ENOMEM` on allocation failure |
| `Name_upsert` | `V *Name_upsert(Name *m, K key, int *inserted)` | Finds or inserts `key` and returns a pointer to its value. All bytes of a new value start at zero. Sets `*inserted` to `1` if new or `0` if existing (when non-NULL). Returns `NULL` on allocation failure |
| `Name_del` | `int Name_del(Name *m, K key, V *out)` | Removes `key`. If `out != NULL` and the key existed, writes the removed value to `*out`. Returns `1` if removed, `0` if missing |

### Find or create a value with upsert

`upsert` means find the entry if it exists, or insert it if it is missing. It returns a pointer to the value. A new value starts with zeroed bytes, so an integer counter starts at `0`. For an existing value, `upsert` preserves it.

Given an `Inventory stock` initialized as above, this increments the quantity for `"banana"`, creating the entry when needed:

```c
int inserted = 0;
int *count = Inventory_upsert(&stock, "banana", &inserted);
if (count == NULL) {
    Inventory_free(&stock);
    return 1;
}
(*count)++;
```

`inserted` is `1` for a new entry and `0` for an existing entry. Pass `NULL` instead of `&inserted` when you do not need that information. Always check the returned pointer for allocation failure first.

### Map iteration and safe deletion

The examples here assume `HT_DEFINE(IntMap, int, double)` at file scope and an initialized `IntMap m`. Use `HT_FOREACH` to visit each entry in an unspecified order. It expands to a single `for` loop, so `break` and `continue` work normally. Pass `NULL` for `key_ptr` or `val_ptr` if unused:

```c
int k = 0;
double *pv = NULL;
HT_FOREACH(IntMap, &m, &k, &pv) {
    if (*pv > 10.0) break;
    *pv += 1.0;
}
```

Use `Name_next` and `Name_iter_del` to delete entries safely during iteration:

```c
ht_iter it = {0, 0};
int k = 0;
double *pv = NULL;
while (IntMap_next(&m, &it, &k, &pv)) {
    if (*pv < 0.0) {
        IntMap_iter_del(&m, &it);
    }
}
```

| Function or macro | Signature | Description |
|---|---|---|
| `Name_next` | `int Name_next(const Name *m, ht_iter *it, K *k, V **v)` | Advances `it` to the next live entry. Copies key to `*k` (if non-NULL) and stores value pointer in `*v` (if non-NULL). Returns `1` if an entry was yielded, `0` when done |
| `Name_iter_del` | `void Name_iter_del(Name *m, ht_iter *it)` | Deletes the entry most recently yielded by `Name_next` without invalidating iteration |
| `HT_FOREACH` | `HT_FOREACH(Name, map_ptr, key_ptr, val_ptr)` | Convenience `for` loop over all entries in `*map_ptr` |

## Typed set API

Use a set to track membership, such as user IDs that have been processed. `Name_add` adds a key, `Name_has` checks whether it is present, and `Name_del` removes it. Adding the same key twice keeps one entry. There is no attached value to read or update.

### Defining a typed set

```c
HT_DEFINE_SET(Name, K)
HT_DEFINE_STR_SET(Name)
HT_DEFINE_SET_EX(Name, K, hashfn, eqfn)
```

### Set operations

| Function or macro | Signature | Description |
|---|---|---|
| `Name_init` | `void Name_init(Name *s)` | Zeroes `s` and assigns an ASLR-derived seed (optional if zero-initialized) |
| `Name_free` | `void Name_free(Name *s)` | Frees storage and resets `s` to empty while preserving `seed` |
| `Name_clear` | `void Name_clear(Name *s)` | Removes all keys while keeping allocated storage |
| `Name_seed` | `void Name_seed(Name *s, uint64_t seed)` | Sets a custom seed while `len == 0` |
| `Name_len` | `size_t Name_len(const Name *s)` | Number of stored keys |
| `Name_cap` | `size_t Name_cap(const Name *s)` | Allocated slot capacity |
| `Name_empty` | `int Name_empty(const Name *s)` | Nonzero when `len == 0` |
| `Name_reserve` | `int Name_reserve(Name *s, size_t n)` | Reserves space for at least `n` keys. Returns `HT_OK` or `HT_ENOMEM` |
| `Name_add` | `int Name_add(Name *s, K key)` | Adds `key`. Returns `1` if newly added, `0` if already present, or `HT_ENOMEM` on allocation failure |
| `Name_has` | `int Name_has(const Name *s, K key)` | Returns `1` if `key` is in the set, `0` otherwise |
| `Name_del` | `int Name_del(Name *s, K key)` | Removes `key`. Returns `1` if removed, `0` if missing |
| `Name_next` | `int Name_next(const Name *s, ht_iter *it, K *k)` | Advances `it` to the next key and copies it to `*k` (if non-NULL). Returns `1` or `0` |
| `Name_iter_del` | `void Name_iter_del(Name *s, ht_iter *it)` | Deletes the key most recently yielded by `Name_next` |
| `HT_SET_FOREACH` | `HT_SET_FOREACH(Name, set_ptr, key_ptr)` | Single-`for` iteration loop over all keys in `*set_ptr` |

This complete example stores two distinct words and prints each one. The order of the output is unspecified:

```c
#include "ht.h"
#include <stdio.h>

HT_DEFINE_STR_SET(WordSet)

int main(void) {
    WordSet ws = {0};
    if (WordSet_add(&ws, "alpha") < 0 || WordSet_add(&ws, "beta") < 0) {
        WordSet_free(&ws);
        return 1;
    }

    const char *word = NULL;
    HT_SET_FOREACH(WordSet, &ws, &word) {
        puts(word);
    }
    WordSet_free(&ws);
    return 0;
}
```

## Custom key types

The default macros compare every byte of a key. A C struct can contain padding bytes between its fields, so two structs with equal field values can still have different bytes. Use custom hash and equality functions that read the fields you care about. Floating-point keys and structs containing pointers also need custom rules when byte equality does not match the equality you want:

In this example, keys are equal when both `tag` and `id` match:

```c
typedef struct {
    char tag;
    int id;
} Key;

static uint64_t key_hash(const Key *k, uint64_t seed) {
    uint64_t h = ht_hash_bytes(&k->id, sizeof k->id, seed);
    return ht_hash_bytes(&k->tag, sizeof k->tag, h);
}

static int key_eq(const Key *a, const Key *b) {
    return a->tag == b->tag && a->id == b->id;
}

HT_DEFINE_EX(KeyMap, Key, double, key_hash, key_eq)
HT_DEFINE_SET_EX(KeySet, Key, key_hash, key_eq)
```

## Advanced: generic C API

The typed API above chooses C types when your code is compiled. The generic API accepts key and value sizes at runtime and uses `void *` arguments. Use it when those sizes are chosen while your program is running.

### Enabling the generic API

Copy `ht.h` into your project include path. It depends only on `<stddef.h>`, `<stdint.h>`, `<string.h>`, `<stdlib.h>` (when using the default allocator), `<assert.h>` (when using the default assert), optional `<stdbit.h>` in C23 builds, and architecture-gated compiler intrinsics.

| Mode | How to include | What it provides |
|---|---|---|
| Header-only (recommended) | `#include "ht.h"` | All typed maps (`HT_DEFINE*`), typed sets (`HT_DEFINE_SET*`), iteration macros (`HT_FOREACH`, `HT_SET_FOREACH`), and inline hash helpers (`ht_hash_bytes`, `ht_hash_str`, `ht_eq_str`) |
| With generic C API | `#define HT_IMPLEMENTATION` before `#include "ht.h"` in one `.c` or `.cpp` file | Everything above plus the non-inline `ht_*` type-erased C API |

Define `HT_IMPLEMENTATION` in exactly one source file before including the header. Include the header normally in the other files. Typed maps and sets do not need this definition.

Define `HT_STATIC` before `#include "ht.h"` if you want the generic functions to have internal (`static`) linkage instead.

### Callback types

```c
typedef uint64_t (*ht_hash_fn)(const void *key, size_t key_size, uint64_t seed);
typedef int (*ht_eq_fn)(const void *a, const void *b, size_t key_size);
```

Pass `NULL` for `hash` and `eq` in `ht_init` to use the built-in byte hash and byte equality.

### Functions

| Function | Signature | Description |
|---|---|---|
| `ht_init` | `int ht_init(ht *t, size_t key_size, size_t val_size, ht_hash_fn hash, ht_eq_fn eq)` | Initializes `t` for inline keys of `key_size` bytes (`> 0`) and values of `val_size` bytes (`0` allowed for set usage). Returns `HT_OK` or `HT_EINVAL` |
| `ht_free` | `void ht_free(ht *t)` | Frees storage and resets `cap`, `len`, `max_len`, and `growth_left` to `0` |
| `ht_seed` | `void ht_seed(ht *t, uint64_t seed)` | Sets a custom seed while `t->len == 0` |
| `ht_clear` | `void ht_clear(ht *t)` | Clears all entries while retaining capacity |
| `ht_reserve` | `int ht_reserve(ht *t, size_t n)` | Reserves space for at least `n` entries. Returns `HT_OK` or `HT_ENOMEM` |
| `ht_get` | `void *ht_get(const ht *t, const void *key)` | Returns pointer to value slot or `NULL` if missing |
| `ht_upsert` | `void *ht_upsert(ht *t, const void *key, int *inserted)` | Finds or inserts `key` (zeroing new value bytes). Safe even if `key` points into `t->slots` across a resize. Returns `NULL` on OOM |
| `ht_put` | `int ht_put(ht *t, const void *key, const void *val)` | Inserts or updates `(key, val)`. Safe even if `key` or `val` points into `t->slots` across a resize. `val` may be `NULL` when `val_size == 0`. Returns `1` (new), `0` (replaced), or `HT_ENOMEM` |
| `ht_del` | `int ht_del(ht *t, const void *key, void *val_out)` | Deletes `key`, optionally copying value bytes to `val_out`. Returns `1` or `0` |
| `ht_next` | `int ht_next(const ht *t, ht_iter *it, void **key, void **val)` | Advances iterator `it`, writing pointers to the key and value inside the slot. Returns `1` or `0` |
| `ht_iter_del` | `void ht_iter_del(ht *t, ht_iter *it)` | Deletes the current iterated entry safely |

### Built-in hash and equality helpers

Available inline in both header-only and `HT_IMPLEMENTATION` modes:

| Function | Signature | Description |
|---|---|---|
| `ht_hash_bytes` | `uint64_t ht_hash_bytes(const void *data, size_t len, uint64_t seed)` | Fast wyhash-style 64-bit hash over arbitrary bytes |
| `ht_hash_str` | `uint64_t ht_hash_str(const void *key, size_t key_size, uint64_t seed)` | Hashes a `const char *` stored at `key` by string content (`strlen`) |
| `ht_eq_str` | `int ht_eq_str(const void *a, const void *b, size_t key_size)` | Compares two `const char *` pointers stored at `a` and `b` by pointer equality or `strcmp` |

## Configuration macros

Define any of these macros before `#include "ht.h"` to customize behavior:

| Macro | Default | Purpose |
|---|---|---|
| `HT_MALLOC(sz)` | `malloc(sz)` | Custom memory allocator for table storage and generic self-aliasing copies |
| `HT_FREE(p)` | `free(p)` | Matching deallocator for `HT_MALLOC` |
| `HT_ASSERT(x)` | `assert(x)` | Runtime invariant and precondition assertion macro |
| `HT_STATIC` | undefined | Makes the generic `ht_*` functions `static` instead of `extern` |
| `HT_API` | `extern` or `static` | Explicit linkage/visibility qualifier for generic `ht_*` declarations and definitions |
| `HT_NO_SIMD` | undefined | Disables SSE2 and NEON intrinsics and forces the portable 64-bit SWAR backend |
| `HT_IMPLEMENTATION` | undefined | Emits the implementation of the type-erased `ht_*` functions |

## Design and portability

### SwissTable memory layout

Each table stores all slots and control bytes in one aligned allocation:

- `slots` begins at offset `0` of the allocation returned by `HT_MALLOC`. The default `malloc` provides fundamental alignment. Types with a stronger alignment requirement, such as types containing `alignas(64)` members, need additional care. A custom allocator can provide that alignment for typed tables. The generic API estimates alignment from sizes and caps it at 16 bytes, so it does not support such over-aligned types.
- `ctrl` starts immediately after `slots`, rounded up to a 16-byte boundary, with `cap + G - 1` bytes.
- Control byte states: `0x80` (`HT__EMPTY`), `0xFE` (`HT__DELETED`), and `0x00..0x7F` (full slot storing the top 7 bits `h >> 57` as `H2`).
- The first `G - 1` control bytes are mirrored at `ctrl[cap .. cap + G - 2]` via a branchless index calculation so group loads never wrap around the end of the array.
- Probing uses triangular group offsets (`step += G`, `pos = (pos + step) & (cap - 1)`), so the sequence of group-sized windows covers the table for any supported power-of-two capacity.
- Maximum load factor is `7/8` (`max_len = cap - cap / 8`), guaranteeing at least `cap / 8` empty slots so probes always terminate.

### Tombstone management

On deletion, `ht__was_never_full` checks the `G` bytes before `pos` and the `G` bytes starting at `pos`. If every group window containing `pos` already has an `EMPTY` slot, `ctrl[pos]` is restored directly to `EMPTY` and `growth_left` is incremented. Otherwise `ctrl[pos]` is marked `DELETED` (tombstone) without moving any other entries.

On insert, `DELETED` slots are reused directly without consuming `growth_left`. When an insert lands on an `EMPTY` slot and `growth_left == 0`, the table rehashes at the same capacity to clear tombstones whenever `len * 2 < max_len`, or doubles capacity otherwise.

### Portable SIMD and SWAR backends

| Target | Macro guard | Group width `G` | Implementation |
|---|---|---:|---|
| x86 and x86-64 with SSE2 | `__SSE2__`, `_M_X64`, or `_M_IX86_FP >= 2` | 16 | `_mm_loadu_si128`, `_mm_cmpeq_epi8`, `_mm_movemask_epi8` |
| Little-endian ARM64 | `(__aarch64__ || _M_ARM64)` and not big-endian | 16 | `vld1q_u8`, `vceqq_u8` / `vcltzq_s8`, `vshrn_n_u16(..., 4)` nibble bitmask |
| All other CPUs or `HT_NO_SIMD` | fallback | 8 | Endian-safe `uint64_t` load (`memcpy` on little-endian, byte assembly on big-endian) with carry-free bitwise SWAR matching |

Bit scans use C23 `stdc_trailing_zeros` and `stdc_leading_zeros` when `<stdbit.h>` is available. C++ builds and C libraries without that header use GCC/Clang builtins, MSVC `_BitScanForward`/`_BitScanReverse`, or portable loops. The 128-bit multiply (`ht__mum`) uses `unsigned __int128`, MSVC `_umul128`/`__umulh`, or portable integer arithmetic.

## Safety rules

- Pointers returned by `get`, `upsert`, and `next` become invalid when the table grows, rehashes, is cleared, or is freed. Deleting an entry invalidates pointers to that entry without moving other entries.
- You can update values during iteration. Do not insert, delete, clear, free, or rehash during iteration. To remove the current entry safely, use `*_iter_del` with a manual `*_next` loop. Modification checks use assertions, so they are not a release-build safety guarantee.
- `HT_DEFINE_STR` and `HT_DEFINE_STR_SET` assert that string keys are non-NULL and require the caller to keep strings alive while stored.
- `*_seed` must only be called while the table is empty (`len == 0`). Auto-seeding uses ASLR address mixing, which mitigates casual collisions but is not a cryptographic defense against adversarial hash flooding.
- Allocation failures leave the existing table contents intact and return `HT_ENOMEM` or `NULL`.
- Tables are not thread-safe for concurrent mutation. Concurrent read-only lookups (`get`, `get_or`, `has`, `next`) on an unmodified table are safe.
