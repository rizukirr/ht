# Using ht.h

`ht.h` stores items so you can find them by a key, such as a name or an ID. Copy the single header into your project, choose the types you want to store, and call the generated functions.

Start with [your first map](#your-first-map) for a working program. Once it runs, use the recipes below to adapt it to your project.

- [Choose a map or a set](#choose-a-map-or-a-set)
- [Your first map](#your-first-map)
- [Common map operations](#common-map-operations)
- [String and memory rules](#string-and-memory-rules)
- [Use a set](#use-a-set)
- [Troubleshooting](#troubleshooting)

For individual functions and advanced use, see the [map reference](#typed-map-api), [set reference](#typed-set-api), [custom keys](#custom-key-types), [generic C API](#advanced-generic-c-api), [configuration](#configuration-macros), and [design notes](#design-and-portability).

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

## Your first map

1. Copy `ht.h` into your project folder. You need a compiler that supports C23, or C++11 or later. The C examples use `-std=c23`.
2. Save the following program as `example.c` in the same folder as `ht.h`.

```c
#include "ht.h"
#include <stdio.h>

/* Define a map type with string keys and int values, outside functions. */
HT_DEFINE_STR(Inventory, int)

int main(void) {
    Inventory stock = {0};

    /* Add an entry. A negative result means allocation failed. */
    if (Inventory_put(&stock, "apple", 3) < 0) {
        Inventory_free(&stock);
        return 1;
    }

    /* Read and update the stored value through its pointer. */
    int *quantity = Inventory_get(&stock, "apple");
    if (quantity != NULL) {
        *quantity += 2;
        printf("apple: %d\n", *quantity);
    }

    /* Use a default value when the key is missing. */
    printf("orange: %d\n", Inventory_get_or(&stock, "orange", 0));
    printf("entries: %zu\n", Inventory_len(&stock));

    /* Remove the entry and copy its value into removed_quantity. */
    int removed_quantity = 0;
    if (Inventory_del(&stock, "apple", &removed_quantity)) {
        printf("removed: %d\n", removed_quantity);
    }
    printf("after delete: %zu\n", Inventory_len(&stock));

    /* Release the table's allocated memory. */
    Inventory_free(&stock);
    return 0;
}
```

3. Open a terminal in that folder, compile the program, and run it:

```sh
cc -std=c23 -Wall -Wextra example.c -o example
./example
```

Expected output:

```text
apple: 5
orange: 0
entries: 1
removed: 5
after delete: 0
```

`Inventory` is the type created by the macro. `stock` is one map of that type. `Inventory stock = {0}` makes it empty and ready to use, so no separate initialization call is needed. The `&stock` argument passes the map's address so the functions can work with it.

If you compile this example as C++, use `g++ -std=c++11 -Wall -Wextra -x c++ example.c -o example`. The run command is the same. In a Windows terminal, run `example.exe` instead of `./example`.

## Common map operations

These recipes use the same `Inventory` type as the first example. Try each recipe separately inside `main`, after `Inventory stock = {0}` and before `Inventory_free(&stock)`. Some recipes reuse local variable names, so give those variables different names if you combine the snippets.

| What you want to do | Call | Result |
|---|---|---|
| Add or replace a value | `Inventory_put(&stock, "apple", 3)` | `1` for a new key, `0` for an update, negative on allocation failure |
| Read or change a value | `Inventory_get(&stock, "apple")` | Pointer to the stored `int`, or `NULL` if missing |
| Read with a default | `Inventory_get_or(&stock, "orange", 0)` | Stored value, or `0` if missing |
| Check membership | `Inventory_has(&stock, "apple")` | `1` if present, `0` if missing |
| Count entries | `Inventory_len(&stock)` | Number of stored keys |
| Remove an entry | `Inventory_del(&stock, "apple", NULL)` | `1` if removed, `0` if missing |

### Add or replace a value

Calling `put` with an existing key replaces its value. The number of entries stays the same. Always check for a negative return value, since `0` is a successful update:

```c
if (Inventory_put(&stock, "apple", 8) < 0) {
    Inventory_free(&stock);
    return 1;
}
```

The error paths in these recipes return from an `int` function, such as `main`. Adapt the error handling if you use them in another kind of function.

### Read or change a value

`get` returns a pointer to the stored value. Check for `NULL` before using it. Writing through the pointer updates the value in the map:

```c
int *quantity = Inventory_get(&stock, "apple");
if (quantity != NULL) {
    *quantity += 2;
    printf("apple: %d\n", *quantity);
}

if (Inventory_get(&stock, "orange") == NULL) {
    puts("orange is missing");
}
```

Use `get_or` when you want a value directly and have a suitable default for a missing key. A default of `0` does not tell you whether the map stores a real zero or the key is missing. Use `get` or `has` when that distinction matters.

### Remove an entry

Pass `NULL` if you do not need the removed value. Pass an output variable's address to get that value back. The output variable is written only when the key existed:

```c
int removed_quantity = 0;
if (Inventory_del(&stock, "apple", &removed_quantity)) {
    printf("removed: %d\n", removed_quantity);
}
Inventory_del(&stock, "orange", NULL); /* Missing keys return 0. */
```

### Find or create a value with upsert

`upsert` finds an entry or creates it if missing. It returns a pointer to the value, preserving an existing value and setting every byte of a new value to zero. That makes it useful for integer counters:

```c
int inserted = 0;
int *count = Inventory_upsert(&stock, "banana", &inserted);
if (count == NULL) {
    Inventory_free(&stock);
    return 1;
}
(*count)++;
```

`inserted` is `1` for a new entry and `0` for an existing entry. Pass `NULL` instead of `&inserted` when you do not need that information. Always check the returned pointer before using it.

### Visit every entry

`HT_FOREACH` visits entries in an unspecified order. It copies each key into `fruit` and makes `quantity` point to its stored value:

```c
const char *fruit = NULL;
int *quantity = NULL;
HT_FOREACH(Inventory, &stock, &fruit, &quantity) {
    printf("%s: %d\n", fruit, *quantity);
}
```

You can change values through the pointer, and `break` and `continue` work normally. Pass `NULL` for the key or value output if you do not need it. Do not add or remove entries inside this loop.

To remove entries while visiting them, use a manual iterator and `iter_del`. This removes entries whose quantities are zero or negative:

```c
ht_iter it = {0, 0};
int *quantity = NULL;
while (Inventory_next(&stock, &it, NULL, &quantity)) {
    if (*quantity <= 0) {
        Inventory_iter_del(&stock, &it);
    }
}
```

Start each new traversal with a zero-initialized `ht_iter`. After `iter_del`, stop using the deleted entry's value pointer.

### Reserve space or empty a map

If you expect to store 1,000 entries, reserve that space before inserting them to reduce repeated allocations:

```c
if (Inventory_reserve(&stock, 1000) != HT_OK) {
    Inventory_free(&stock);
    return 1;
}
```

The argument is the total number of entries you want room for, including any entries already stored. Reserving space does not add entries or change the length.

Use `Inventory_clear(&stock)` to remove all entries while keeping storage for reuse. Use `Inventory_free(&stock)` when you want to release that storage. Both leave the map empty and usable again. Do not call `Inventory_init` on a map that still owns storage, since it resets the fields without freeing that storage.

## String and memory rules

String maps and string sets keep the string pointer you pass in. They do not copy the text. String literals such as `"apple"` stay alive for the entire program and work in the examples above. If you use a character buffer or allocated string, keep its text unchanged and its memory alive while the key is stored. Reusing one buffer for several keys does not create separate stored strings.

The table copies key and value objects into its own storage. If an object is a pointer, it copies that pointer, not the pointed data. Deleting entries and freeing the table do not free memory that your pointers refer to. You manage that memory yourself.

A pointer returned by `get` or `upsert` points inside the table. Get a fresh pointer after an operation that can grow or rebuild the table, such as an insertion or `reserve`. Stop using an entry's pointer after deleting that entry, clearing the table, or freeing it.

Do not copy a populated map or set with struct assignment. That copies its storage pointers and gives two objects the same allocation, which can cause a double free. Pass the table's address to functions instead.

## Use a set

A set answers whether a key is present. Use `add` instead of a map's `put`, and omit the value argument. Adding a key that is already present returns `0` and keeps one entry.

Save this complete example as `set_example.c` next to `ht.h`:

```c
#include "ht.h"
#include <stdio.h>

HT_DEFINE_STR_SET(WordSet)

int main(void) {
    WordSet words = {0};
    if (WordSet_add(&words, "alpha") < 0 ||
        WordSet_add(&words, "beta") < 0) {
        WordSet_free(&words);
        return 1;
    }

    printf("has alpha: %d\n", WordSet_has(&words, "alpha"));
    printf("has gamma: %d\n", WordSet_has(&words, "gamma"));
    printf("words: %zu\n", WordSet_len(&words));

    const char *word = NULL;
    HT_SET_FOREACH(WordSet, &words, &word) {
        puts(word);
    }

    WordSet_del(&words, "alpha");
    WordSet_free(&words);
    return 0;
}
```

Compile with `cc -std=c23 -Wall -Wextra set_example.c -o set_example`, then run `./set_example`. The first three lines are:

```text
has alpha: 1
has gamma: 0
words: 2
```

The last two lines are `alpha` and `beta`, in either order. String sets follow the same [string and memory rules](#string-and-memory-rules) as string maps. To remove keys during iteration, use `Name_next` and `Name_iter_del`, as in the map recipe, but without the value output argument.

## Troubleshooting

| Problem | What to check |
|---|---|
| The compiler cannot find `ht.h` | Put it next to your source file, or add its folder to the include path with `-I/path/to/headers` |
| The compiler rejects `-std=c23`, `nullptr`, or `[[maybe_unused]]` | Use a compiler with C23 support and compile with `-std=c23`. You can also compile as C++11 or later |
| An update looks like a failure | `put` returns `0` for a successful update. Check `< 0` for an allocation error |
| Reading a missing key crashes | `get` returns `NULL` when missing. Check it before dereferencing, or use `get_or` |
| Strings with the same text appear as different keys | Use `HT_DEFINE_STR` or `HT_DEFINE_STR_SET` to compare text. The default macros compare pointer bytes for pointer keys |
| Keys change after reusing an input buffer | String tables keep the pointer you pass. Give each stored key text that stays alive and unchanged until the entry is removed |
| A saved value pointer stops working after insertion | Growth can move entries. Call `get` again after inserting or reserving space |
| An assertion reports modification during iteration | Change values only. Use a manual `next` loop with `iter_del` to remove the current entry |
| The linker reports missing or duplicate `ht_*` functions | For the generic API, define `HT_IMPLEMENTATION` before including `ht.h` in exactly one source file |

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

Return values depend on the operation. For `put` and `add`, `0` means the key already existed. For `del`, `0` means the key was missing. For `reserve` and generic `ht_init`, `HT_OK` (`0`) means success. Functions that return a pointer use `NULL` for a missing key or an allocation failure, as described in their reference entries.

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

### Map iteration and safe deletion

See [visit every entry](#visit-every-entry) for examples of ordinary iteration and deletion during iteration.

| Function or macro | Signature | Description |
|---|---|---|
| `Name_next` | `int Name_next(const Name *m, ht_iter *it, K *k, V **v)` | Advances `it` to the next live entry. Copies key to `*k` (if non-NULL) and stores value pointer in `*v` (if non-NULL). Returns `1` if an entry was yielded, `0` when done |
| `Name_iter_del` | `void Name_iter_del(Name *m, ht_iter *it)` | Deletes the entry most recently yielded by `Name_next` without invalidating iteration |
| `HT_FOREACH` | `HT_FOREACH(Name, map_ptr, key_ptr, val_ptr)` | Convenience `for` loop over all entries in `*map_ptr` |

## Typed set API

See [use a set](#use-a-set) for a complete example. Set functions use the same naming pattern as map functions, but store only keys.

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

## Custom key types

The default macros compare every byte of a key. A C struct can contain padding bytes between its fields, so two structs with equal field values can still have different bytes. Use custom hash and equality functions that read the fields you care about. Floating-point keys and structs containing pointers also need custom rules when byte equality does not match the equality you want:

Put this definition after `#include "ht.h"`, outside functions. Keys are equal when both `tag` and `id` match:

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

`KeyMap` uses the same map operations as `Inventory`, but takes a `Key` object instead of a string. `KeySet` takes the same key type and has no values. For any custom key, keys that compare equal must produce the same hash for a given seed.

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
