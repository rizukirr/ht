#define HT_IMPLEMENTATION
#include "ht.h"

#include <stdio.h>
#include <stdlib.h>
#include <time.h>

HT_DEFINE(Map, uint64_t, uint64_t)

static double now(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (double)ts.tv_sec + (double)ts.tv_nsec * 1e-9;
}

/* Every phase runs at least MIN_OPS operations so small tables are timed
   over a long enough window. Usage: ./bench [n] */
#define MIN_OPS 20000000u

int main(int argc, char **argv)
{
    size_t n = argc > 1 ? strtoull(argv[1], NULL, 10) : 1000000, i, r, reps;
    uint64_t *keys = malloc(n * sizeof *keys), x = 88172645463325252ull, sum = 0;
    double t0;
    Map m;
    if (!keys || n == 0) return 1;
    for (i = 0; i < n; i++) { x ^= x << 13; x ^= x >> 7; x ^= x << 17; keys[i] = x; }
    reps = n >= MIN_OPS ? 1 : MIN_OPS / n;

#define BENCH(label, setup, body)                                              \
    t0 = now();                                                                \
    for (r = 0; r < reps; r++) { setup; for (i = 0; i < n; i++) { body; } }    \
    printf("%-20s %7.2f ns/op\n", label, (now() - t0) * 1e9 / (double)(n * reps));

    Map_init(&m);
    BENCH("insert (growing)", (Map_free(&m), Map_init(&m)), Map_put(&m, keys[i], i))
    BENCH("insert (reserved)", (Map_free(&m), Map_init(&m), Map_reserve(&m, n)), Map_put(&m, keys[i], i))
    BENCH("lookup hit", (void)0, sum += *Map_get(&m, keys[i]))
    BENCH("lookup miss", (void)0, sum += Map_get(&m, keys[i] + 1) != NULL)
    BENCH("update existing", (void)0, Map_put(&m, keys[i], i + r))
    BENCH("delete+reinsert", (void)0, (Map_del(&m, keys[i], NULL), Map_put(&m, keys[i], i)))
    printf("n=%zu reps=%zu checksum=%llu\n", n, reps, (unsigned long long)sum);
    Map_free(&m);
    free(keys);
    return 0;
}
