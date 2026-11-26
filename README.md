# ht.h

`ht.h` is a C23 library for storing items and finding them by a key. Copy the header into your project and include it. Compile C code with `-std=c23` or later. C++11 and later are also supported.

## What does a map store?

A map stores pairs of keys and values. The key is what you look up. The value is the information you get back.

For example, an inventory can use a fruit name as the key and its quantity as the value:

| Key | Value |
|---|---|
| `"apple"` | `3` |
| `"banana"` | `5` |

Each key appears only once. Storing `"apple"` with a new quantity updates its value. Different keys can have the same value.

## Your first map

Save this as `example.c`, next to `ht.h`:

```c
#include "ht.h"
#include <stdio.h>

/* Create a map type with string keys and int values. */
HT_DEFINE_STR(Inventory, int)

int main(void) {
    Inventory stock = {0};

    if (Inventory_put(&stock, "apple", 3) < 0) {
        Inventory_free(&stock);
        return 1;
    }

    /* The same key updates the existing entry. */
    if (Inventory_put(&stock, "apple", 5) < 0) {
        Inventory_free(&stock);
        return 1;
    }

    int *quantity = Inventory_get(&stock, "apple");
    if (quantity != NULL) {
        printf("apple: %d\n", *quantity);
    }

    printf("entries: %zu\n", Inventory_len(&stock));
    printf("orange: %d\n", Inventory_get_or(&stock, "orange", 0));

    Inventory_del(&stock, "apple", NULL);
    printf("after delete: %zu\n", Inventory_len(&stock));

    Inventory_free(&stock);
    return 0;
}
```

Compile and run it:

```sh
cc -std=c23 -Wall -Wextra example.c -o example
./example
```

Output:

```text
apple: 5
entries: 1
orange: 0
after delete: 0
```

`Inventory stock = {0}` creates an empty map. `put` adds or updates an entry. `get` returns a pointer to its value, or `NULL` when the key is missing. `get_or` returns a value directly, using your default when the key is missing. The final `NULL` in `del` means you do not need a copy of the removed value. `free` releases the map's allocated memory.

`put` returns `1` for a new key, `0` for an update, and a negative number on allocation failure. Check for failure with `< 0`.

String keys are compared by their text. The map stores the string pointer without copying the text, so keep the string alive and unchanged while its entry exists. The string literals above stay alive for the whole program.

## What does HT_DEFINE mean?

`HT_DEFINE(Name, KeyType, ValueType)` creates a map type and functions for the types you choose. Write it outside functions. `Name` is a name you choose and becomes the prefix of the generated functions.

| Definition | Keys | Values | Generated functions include |
|---|---|---|---|
| `HT_DEFINE(Scores, int, double)` | `int` | `double` | `Scores_put`, `Scores_get`, `Scores_free` |
| `HT_DEFINE_STR(Inventory, int)` | C strings | `int` | `Inventory_put`, `Inventory_get`, `Inventory_free` |

`STR` means the key is a string. The `int` in the second definition is the value type. Defining a type does not create a map instance. After the definition, you can create separate maps with `Inventory shop = {0}` and `Inventory warehouse = {0}`.

## When do I use a set?

A set stores unique keys without attached values. Both maps and sets have unique keys. Choose a map when you need an answer such as a user's score. Choose a set when you only need to know whether a user ID is present, such as whether you have already processed that user.

```c
#include "ht.h"

HT_DEFINE_SET(SeenUsers, int)

int main(void) {
    SeenUsers seen = {0};

    int first = SeenUsers_add(&seen, 42);
    int again = SeenUsers_add(&seen, 42);
    if (first < 0 || again < 0) {
        SeenUsers_free(&seen);
        return 1;
    }
    /* first is 1, again is 0, and the set contains one key. */

    if (SeenUsers_has(&seen, 42)) {
        SeenUsers_del(&seen, 42);
    }
    SeenUsers_free(&seen);
    return 0;
}
```

Use `HT_DEFINE_STR_SET(SeenWords)` for a set of strings. String sets follow the same string lifetime rules as string maps.

## Next steps

The [usage guide and API reference](DOCUMENTATION.md) explain iteration, updating values in place, custom struct keys, and reserving memory. Start with the typed functions shown above. They work with only `#include "ht.h"`. The separate generic `ht_*` API is an advanced option for code that chooses key and value sizes at runtime.

## Implementation features

The library uses SwissTable probing with SSE2 on x86/x64, NEON on little-endian ARM64, and a portable scalar fallback. Allocations check size overflow and report failure. Capacity grows automatically, and `reserve` lets you allocate space ahead of time. See the [design notes](DOCUMENTATION.md#design-and-portability) for details.

## Benchmarks

Recorded with `cc -std=gnu99 -O3 -march=native -DNDEBUG` on 1,000,000 `uint64_t` keys (20,000,000 operations per phase, Intel Core i7-13620H). The current `make bench` uses `-std=gnu23`:

| Operation | Latency |
|---|---:|
| insert (growing) | 89.80 ns/op |
| insert (reserved) | 34.58 ns/op |
| lookup hit | 23.51 ns/op |
| lookup miss | 18.14 ns/op |
| update existing | 25.50 ns/op |
| delete+reinsert | 71.93 ns/op |

## Building and testing

Run the test suite (ASan+UBSan, `-O2`, scalar SWAR `-DHT_NO_SIMD`, and header-only build):

```sh
make test
```

Run the cross-compiler and cross-platform portability matrix (Clang C23, `g++` C++17, `clang++` C++17, and MinGW C23 Windows cross-build):

```sh
make test-portability
```

Run the benchmark:

```sh
make bench
```

## Documentation

See [DOCUMENTATION.md](DOCUMENTATION.md) for the full API reference, custom key types, iteration and deletion rules, configuration macros, and SwissTable internals.

## License

Public domain or MIT, your choice.
