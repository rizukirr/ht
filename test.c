#define HT_IMPLEMENTATION
#include "ht.h"

#include <stdio.h>
#include <stdlib.h>

#define TEST_ZERO {}

HT_DEFINE(U64Map, uint64_t, uint64_t)
HT_DEFINE(I32Set, int32_t, char)
HT_DEFINE_STR(StrMap, int)
HT_DEFINE_SET(U64Set, uint64_t)
HT_DEFINE_STR_SET(StrSet)

typedef struct { char tag; int x; } Padded; /* has padding: needs _EX */
static uint64_t padded_hash(const Padded *p, uint64_t seed)
{
    uint64_t h = ht_hash_bytes(&p->x, sizeof p->x, seed);
    return ht_hash_bytes(&p->tag, 1, h);
}
static int padded_eq(const Padded *a, const Padded *b) { return a->tag == b->tag && a->x == b->x; }
HT_DEFINE_EX(PadMap, Padded, int, padded_hash, padded_eq)
HT_DEFINE_SET_EX(PadSet, Padded, padded_hash, padded_eq)

typedef struct { unsigned char b[37]; } Blob; /* odd size, byte hash path */
HT_DEFINE(BlobMap, Blob, double)

static int fails;
#define CHECK(c) do { if (!(c)) { fprintf(stderr, "%s:%d: CHECK(%s)\n", __FILE__, __LINE__, #c); fails++; } } while (0)

static uint64_t rng = 0x123456789abcdefull;
static uint64_t rnd(void) { rng ^= rng << 13; rng ^= rng >> 7; rng ^= rng << 17; return rng; }

#define UNIVERSE 50000

static void test_bit_scans(void)
{
    unsigned i;
    CHECK(ht__ctz32(UINT32_MAX) == 0);
    CHECK(ht__clz32(UINT32_MAX) == 0);
    CHECK(ht__ctz64(UINT64_MAX) == 0);
    CHECK(ht__clz64(UINT64_MAX) == 0);
    for (i = 0; i < 32; i++) {
        uint32_t bit = (uint32_t)1 << i;
        CHECK(ht__ctz32(bit) == i);
        CHECK(ht__clz32(bit) == 31u - i);
        CHECK(ht__ctz32(bit | UINT32_C(0x80000000)) == i);
        CHECK(ht__clz32(bit | UINT32_C(1)) == 31u - i);
    }
    for (i = 0; i < 64; i++) {
        uint64_t bit = UINT64_C(1) << i;
        CHECK(ht__ctz64(bit) == i);
        CHECK(ht__clz64(bit) == 63u - i);
        CHECK(ht__ctz64(bit | UINT64_C(0x8000000000000000)) == i);
        CHECK(ht__clz64(bit | UINT64_C(1)) == 63u - i);
    }
}

/* White-box SwissTable invariants: mirrored control tail matches, all control
   bytes are valid states, full count equals len, full + deleted + growth_left
   equals max_len, and at least one empty slot exists when cap > 0. */
static void check_ctrl_invariants(const uint8_t *ctrl, size_t cap, size_t len,
                                  size_t max_len, size_t growth_left)
{
    size_t i, full = 0, deleted = 0, empty = 0;
    if (!cap) {
        CHECK(ctrl == NULL);
        CHECK(len == 0);
        CHECK(max_len == 0);
        CHECK(growth_left == 0);
        return;
    }
    CHECK(ctrl != NULL);
    CHECK((cap & (cap - 1u)) == 0 && cap >= HT__MINCAP);
    CHECK(max_len == cap - cap / 8u);
    for (i = 0; i < (size_t)(HT__G - 1u); i++) {
        CHECK(ctrl[cap + i] == ctrl[i]);
    }
    for (i = 0; i < cap; i++) {
        uint8_t c = ctrl[i];
        if (HT__IS_FULL(c)) {
            full++;
        } else if (c == HT__DELETED) {
            deleted++;
        } else {
            CHECK(c == HT__EMPTY);
            empty++;
        }
    }
    CHECK(full == len);
    CHECK(full + deleted + growth_left == max_len);
    CHECK(empty >= 1);
}

static void check_map_invariants(const U64Map *m)
{
    size_t max_len = m->cap ? (m->cap - m->cap / 8u) : 0;
    check_ctrl_invariants(m->ctrl, m->cap, m->len, max_len, m->growth_left);
}

static void check_generic_invariants(const ht *t)
{
    check_ctrl_invariants(t->ctrl, t->cap, t->len, t->max_len, t->growth_left);
}

static void test_random_vs_reference(void)
{
    static uint64_t ref_val[UNIVERSE];
    static char ref_has[UNIVERSE];
    size_t ref_len = 0, i;
    U64Map m;
    U64Map_init(&m);
    for (i = 0; i < 3000000; i++) {
        uint64_t k = rnd() % UNIVERSE, v = rnd();
        switch (rnd() % 4) {
        case 0: case 1: {
            int r = U64Map_put(&m, k, v);
            CHECK(r == !ref_has[k]);
            if (!ref_has[k]) ref_len++;
            ref_has[k] = 1;
            ref_val[k] = v;
            break;
        }
        case 2: {
            uint64_t out = 0;
            int r = U64Map_del(&m, k, &out);
            CHECK(r == ref_has[k]);
            if (ref_has[k]) { CHECK(out == ref_val[k]); ref_len--; }
            ref_has[k] = 0;
            break;
        }
        case 3: {
            uint64_t *p = U64Map_get(&m, k);
            CHECK((p != NULL) == ref_has[k]);
            if (p) CHECK(*p == ref_val[k]);
            break;
        }
        }
        CHECK(U64Map_len(&m) == ref_len);
        if (i % 100000 == 0) check_map_invariants(&m);
    }
    check_map_invariants(&m);
    /* full scan agrees */
    for (i = 0; i < UNIVERSE; i++) {
        uint64_t *p = U64Map_get(&m, (uint64_t)i);
        CHECK((p != NULL) == ref_has[i]);
        if (p) CHECK(*p == ref_val[i]);
    }
    U64Map_free(&m);
    CHECK(U64Map_len(&m) == 0);
    CHECK(U64Map_get(&m, 1) == NULL);
    /* usable again after free */
    CHECK(U64Map_put(&m, 1, 2) == 1);
    CHECK(*U64Map_get(&m, 1) == 2);
    U64Map_free(&m);
}

static void test_iter_delete(void)
{
    int round;
    for (round = 0; round < 50; round++) {
        I32Set s;
        ht_iter it = TEST_ZERO;
        int32_t k, n = (int32_t)(rnd() % 5000) + 1, i, seen = 0, kept = 0;
        char *v;
        static char visited[5000];
        I32Set_init(&s);
        memset(visited, 0, sizeof visited);
        for (i = 0; i < n; i++) I32Set_put(&s, i, 0);
        while (I32Set_next(&s, &it, &k, &v)) {
            CHECK(k >= 0 && k < n);
            CHECK(!visited[k]); /* each entry exactly once */
            visited[k] = 1;
            seen++;
            if (k % 3 == 0) I32Set_iter_del(&s, &it);
            else kept++;
        }
        CHECK(seen == n);
        CHECK((int32_t)I32Set_len(&s) == kept);
        for (i = 0; i < n; i++) CHECK(I32Set_has(&s, i) == (i % 3 != 0));
        I32Set_free(&s);
    }
}

static void test_strings(void)
{
    static const char *words[] = { "apple", "banana", "apple", "cherry", "", "banana", "apple" };
    char buf[16];
    StrMap m;
    size_t i;
    int fresh, *c;
    StrMap_init(&m);
    for (i = 0; i < sizeof words / sizeof *words; i++) {
        c = StrMap_upsert(&m, words[i], &fresh);
        CHECK(c != NULL);
        if (fresh) CHECK(*c == 0); /* new values start zeroed */
        (*c)++;
    }
    CHECK(StrMap_len(&m) == 4);
    strcpy(buf, "apple"); /* different pointer, same content */
    CHECK(*StrMap_get(&m, buf) == 3);
    CHECK(*StrMap_get(&m, "banana") == 2);
    CHECK(*StrMap_get(&m, "") == 1);
    CHECK(StrMap_get(&m, "durian") == NULL);
    StrMap_free(&m);
}

static void test_custom_and_blob(void)
{
    PadMap pm;
    BlobMap bm;
    Padded a, b;
    Blob x;
    int i;
    PadMap_init(&pm);
    memset(&a, 0xAA, sizeof a); a.tag = 'q'; a.x = 7;
    memset(&b, 0x55, sizeof b); b.tag = 'q'; b.x = 7; /* differs only in padding */
    PadMap_put(&pm, a, 99);
    CHECK(PadMap_get(&pm, b) && *PadMap_get(&pm, b) == 99);
    PadMap_free(&pm);

    BlobMap_init(&bm);
    for (i = 0; i < 10000; i++) {
        memset(&x, 0, sizeof x);
        memcpy(x.b + 20, &i, sizeof i);
        CHECK(BlobMap_put(&bm, x, i * 0.5) == 1);
    }
    for (i = 0; i < 10000; i++) {
        double *p;
        memset(&x, 0, sizeof x);
        memcpy(x.b + 20, &i, sizeof i);
        p = BlobMap_get(&bm, x);
        CHECK(p && *p == i * 0.5);
    }
    BlobMap_free(&bm);
}

static void test_aliasing_and_reserve(void)
{
    ht t;
    uint64_t i, k, three = 3, *v;
    ht_iter it = TEST_ZERO;
    void *kp, *vp;
    ht_init(&t, sizeof(uint64_t), sizeof(uint64_t), NULL, NULL);
    CHECK(ht_reserve(&t, 1000) == HT_OK);
    CHECK(t.max_len >= 1000);
    for (i = 0; i < 7; i++) ht_put(&t, &i, &i);
    /* fill right up to the grow threshold, then put a value that lives
       inside the table: the resize must not read freed memory (ASan) */
    for (i = 7; t.len < t.max_len; i++) ht_put(&t, &i, &i);
    v = (uint64_t *)ht_get(&t, &three);
    k = 1u << 30;
    CHECK(ht_put(&t, &k, v) == 1);
    CHECK(*(uint64_t *)ht_get(&t, &k) == 3);
    /* key and value pointer straight from the table */
    CHECK(ht_next(&t, &it, &kp, &vp));
    CHECK(ht_put(&t, kp, vp) == 0);
    check_generic_invariants(&t);
    ht_free(&t);
}

static void test_ergonomics_and_sets(void)
{
    U64Map m = TEST_ZERO;
    U64Map a = TEST_ZERO, b = TEST_ZERO;
    uint64_t k = 0, *pv = NULL, sum_k, sum_v;
    size_t count, i;
    U64Set s = TEST_ZERO;
    StrSet ss = TEST_ZERO;
    PadSet ps = TEST_ZERO;
    char buf[16];
    const char *sk = NULL;
    Padded pa, pb;
    ht_iter ita = TEST_ZERO, itb = TEST_ZERO;

    CHECK(U64Map_empty(&m));
    CHECK(U64Map_cap(&m) == 0);
    CHECK(U64Map_len(&m) == 0);
    CHECK(U64Map_get(&m, 42) == NULL);
    CHECK(!U64Map_has(&m, 42));
    CHECK(U64Map_get_or(&m, 42, 999) == 999);
    CHECK(U64Map_del(&m, 42, NULL) == 0);
    check_map_invariants(&m);

    CHECK(U64Map_put(&m, 10, 100) == 1);
    CHECK(U64Map_put(&m, 20, 200) == 1);
    CHECK(U64Map_put(&m, 30, 300) == 1);
    CHECK(U64Map_put(&m, 40, 400) == 1);
    CHECK(!U64Map_empty(&m));
    CHECK(U64Map_len(&m) == 4);
    CHECK(U64Map_cap(&m) >= HT__MINCAP);
    CHECK(U64Map_get_or(&m, 10, 999) == 100);
    CHECK(U64Map_get_or(&m, 11, 999) == 999);
    check_map_invariants(&m);

    sum_k = 0;
    sum_v = 0;
    count = 0;
    HT_FOREACH(U64Map, &m, &k, &pv) {
        sum_k += k;
        sum_v += *pv;
        count++;
    }
    CHECK(count == 4 && sum_k == 100 && sum_v == 1000);

    count = 0;
    HT_FOREACH(U64Map, &m, &k, &pv) {
        count++;
        if (count == 2) break;
    }
    CHECK(count == 2);

    sum_v = 0;
    HT_FOREACH(U64Map, &m, NULL, &pv) {
        sum_v += *pv;
    }
    CHECK(sum_v == 1000);

    sum_k = 0;
    HT_FOREACH(U64Map, &m, &k, NULL) {
        sum_k += k;
    }
    CHECK(sum_k == 100);

    count = 0;
    HT_FOREACH(U64Map, &m, NULL, NULL) {
        count++;
    }
    CHECK(count == 4);

    U64Map_clear(&m);
    CHECK(U64Map_empty(&m));
    CHECK(U64Map_len(&m) == 0);
    CHECK(U64Map_cap(&m) > 0);
    CHECK(U64Map_get_or(&m, 10, 777) == 777);
    check_map_invariants(&m);

    count = 0;
    HT_FOREACH(U64Map, &m, &k, &pv) { count++; }
    CHECK(count == 0);

    U64Map_free(&m);
    CHECK(U64Map_empty(&m));
    CHECK(U64Map_len(&m) == 0);
    CHECK(U64Map_cap(&m) == 0);
    check_map_invariants(&m);

    CHECK(U64Map_put(&m, 5, 55) == 1);
    CHECK(U64Map_get_or(&m, 5, 0) == 55);
    U64Map_free(&m);

    U64Map_seed(&a, 0);
    U64Map_seed(&b, 0);
    for (i = 0; i < 100; i++) {
        CHECK(U64Map_put(&a, (uint64_t)i, (uint64_t)(i * 3u)) == 1);
        CHECK(U64Map_put(&b, (uint64_t)i, (uint64_t)(i * 3u)) == 1);
    }
    CHECK(U64Map_cap(&a) == U64Map_cap(&b));
    CHECK(U64Map_len(&a) == U64Map_len(&b));
    CHECK(memcmp(a.ctrl, b.ctrl, a.cap + (size_t)(HT__G - 1u)) == 0);
    {
        uint64_t ka = 0, kb = 0, *pva = NULL, *pvb = NULL;
        count = 0;
        while (U64Map_next(&a, &ita, &ka, &pva)) {
            CHECK(U64Map_next(&b, &itb, &kb, &pvb));
            CHECK(ka == kb && *pva == *pvb);
            count++;
        }
        CHECK(!U64Map_next(&b, &itb, &kb, &pvb));
        CHECK(count == 100);
    }
    U64Map_free(&a);
    U64Map_free(&b);

    /* Value-free sets: U64Set, StrSet, PadSet */
    CHECK(U64Set_empty(&s));
    CHECK(U64Set_cap(&s) == 0);
    CHECK(U64Set_len(&s) == 0);
    CHECK(!U64Set_has(&s, 1));
    CHECK(U64Set_reserve(&s, 100) == HT_OK);
    CHECK(U64Set_empty(&s));
    CHECK(U64Set_cap(&s) >= 128);
    check_ctrl_invariants(s.ctrl, s.cap, s.len, s.cap ? s.cap - s.cap / 8u : 0, s.growth_left);

    for (i = 0; i < 100; i++) {
        CHECK(U64Set_add(&s, (uint64_t)i) == 1);
    }
    CHECK(U64Set_add(&s, 42) == 0);
    CHECK(U64Set_len(&s) == 100);
    CHECK(!U64Set_empty(&s));
    for (i = 0; i < 100; i++) CHECK(U64Set_has(&s, (uint64_t)i));
    CHECK(!U64Set_has(&s, 100));
    CHECK(U64Set_del(&s, 50) == 1);
    CHECK(U64Set_del(&s, 50) == 0);
    CHECK(!U64Set_has(&s, 50));
    CHECK(U64Set_len(&s) == 99);

    count = 0;
    sum_k = 0;
    HT_SET_FOREACH(U64Set, &s, &k) {
        CHECK(k < 100 && k != 50);
        sum_k += k;
        count++;
    }
    CHECK(count == 99 && sum_k == 4950u - 50u);

    count = 0;
    HT_SET_FOREACH(U64Set, &s, NULL) {
        count++;
        if (count == 10) break;
    }
    CHECK(count == 10);

    {
        ht_iter sit = TEST_ZERO;
        size_t kept = 0;
        while (U64Set_next(&s, &sit, &k)) {
            if (k % 2u == 0) U64Set_iter_del(&s, &sit);
            else kept++;
        }
        CHECK(kept == 50);
        CHECK(U64Set_len(&s) == 50);
    }
    for (i = 0; i < 100; i++) {
        CHECK(U64Set_has(&s, (uint64_t)i) == (i % 2u != 0));
    }
    check_ctrl_invariants(s.ctrl, s.cap, s.len, s.cap ? s.cap - s.cap / 8u : 0, s.growth_left);
    U64Set_clear(&s);
    CHECK(U64Set_empty(&s));
    U64Set_free(&s);
    CHECK(U64Set_cap(&s) == 0);

    CHECK(StrSet_empty(&ss));
    CHECK(StrSet_add(&ss, "alpha") == 1);
    CHECK(StrSet_add(&ss, "alpha") == 0);
    CHECK(StrSet_add(&ss, "beta") == 1);
    CHECK(StrSet_add(&ss, "") == 1);
    CHECK(StrSet_len(&ss) == 3);
    strcpy(buf, "alpha");
    CHECK(StrSet_has(&ss, buf));
    CHECK(!StrSet_has(&ss, "gamma"));
    CHECK(StrSet_del(&ss, buf) == 1);
    CHECK(!StrSet_has(&ss, "alpha"));
    CHECK(StrSet_len(&ss) == 2);
    count = 0;
    HT_SET_FOREACH(StrSet, &ss, &sk) {
        CHECK(sk != NULL);
        count++;
    }
    CHECK(count == 2);
    StrSet_free(&ss);

    memset(&pa, 0xAA, sizeof pa); pa.tag = 'k'; pa.x = 42;
    memset(&pb, 0x55, sizeof pb); pb.tag = 'k'; pb.x = 42;
    CHECK(PadSet_add(&ps, pa) == 1);
    CHECK(PadSet_add(&ps, pb) == 0);
    CHECK(PadSet_has(&ps, pb));
    CHECK(PadSet_len(&ps) == 1);
    CHECK(PadSet_del(&ps, pb) == 1);
    CHECK(!PadSet_has(&ps, pa));
    CHECK(PadSet_len(&ps) == 0);
    PadSet_free(&ps);
}

static void test_tombstone_churn_once(int use_seed, uint64_t seed)
{
    U64Map m = TEST_ZERO;
    size_t init_cap, max_len, live, i, rehashes = 0, prev_gl;
    uint64_t next_k = 0, del_k = 0;
    if (use_seed) {
        U64Map_seed(&m, seed);
    }
    CHECK(U64Map_reserve(&m, 400) == HT_OK);
    check_map_invariants(&m);
    init_cap = U64Map_cap(&m);
    CHECK(init_cap == 512);
    max_len = init_cap - init_cap / 8u;
    live = max_len / 2u - 10u;
    for (i = 0; i < max_len; i++) {
        uint64_t k = next_k++;
        CHECK(U64Map_put(&m, k, k * 7u + 3u) == 1);
    }
    for (i = 0; i < max_len - live; i++) {
        uint64_t k = del_k++;
        uint64_t out = 0;
        CHECK(U64Map_del(&m, k, &out) == 1);
        CHECK(out == k * 7u + 3u);
    }
    check_map_invariants(&m);
    prev_gl = m.growth_left;
    for (i = 0; i < 5000; i++) {
        uint64_t old_k = del_k++;
        uint64_t new_k = next_k++;
        uint64_t out = 0;
        CHECK(U64Map_del(&m, old_k, &out) == 1);
        CHECK(out == old_k * 7u + 3u);
        CHECK(U64Map_put(&m, new_k, new_k * 7u + 3u) == 1);
        if (m.growth_left > prev_gl + 1u) {
            rehashes++;
        }
        prev_gl = m.growth_left;
        CHECK(U64Map_cap(&m) == init_cap);
        if (i % 500u == 0) {
            check_map_invariants(&m);
        }
    }
    check_map_invariants(&m);
    CHECK(rehashes > 0);
    CHECK(U64Map_len(&m) == live);
    CHECK(U64Map_cap(&m) == init_cap);
    for (i = 0; i < live; i++) {
        uint64_t k = del_k + (uint64_t)i;
        uint64_t *p = U64Map_get(&m, k);
        CHECK(p != NULL && *p == k * 7u + 3u);
    }
    for (i = 0; i < del_k; i += 997) {
        CHECK(U64Map_get(&m, (uint64_t)i) == NULL);
    }
    U64Map_free(&m);
    check_map_invariants(&m);
}

static void test_tombstone_churn(void)
{
    uint64_t seed;
    for (seed = 1; seed <= 20; seed++) {
        test_tombstone_churn_once(1, seed);
    }
    test_tombstone_churn_once(0, 0);
}

#define GEN_UNIVERSE 10000

static void test_generic_random_and_iter_del(void)
{
    static uint64_t ref_val[GEN_UNIVERSE];
    static unsigned char ref_has[GEN_UNIVERSE];
    static unsigned char seen[GEN_UNIVERSE];
    size_t ref_len = 0, i, seen_count = 0, kept = 0, pre_len;
    ht t;
    ht_iter it = TEST_ZERO;
    void *kp = NULL, *vp = NULL;
    uint32_t k_check = 42;
    uint64_t v_check = 123456;

    memset(ref_val, 0, sizeof ref_val);
    memset(ref_has, 0, sizeof ref_has);
    memset(seen, 0, sizeof seen);

    CHECK(ht_init(&t, sizeof(uint32_t), sizeof(uint64_t), NULL, NULL) == HT_OK);
    ht_seed(&t, 12345ull);
    for (i = 0; i < 200000; i++) {
        uint32_t k = (uint32_t)(rnd() % GEN_UNIVERSE);
        uint64_t v = rnd();
        switch (rnd() % 4) {
        case 0: {
            int r = ht_put(&t, &k, &v);
            CHECK(r == !ref_has[k]);
            if (!ref_has[k]) ref_len++;
            ref_has[k] = 1;
            ref_val[k] = v;
            break;
        }
        case 1: {
            int ins = -1;
            uint64_t *up = (uint64_t *)ht_upsert(&t, &k, &ins);
            CHECK(up != NULL);
            CHECK(ins == !ref_has[k]);
            if (ins) {
                CHECK(*up == 0);
                ref_len++;
            } else {
                CHECK(*up == ref_val[k]);
            }
            *up = v;
            ref_has[k] = 1;
            ref_val[k] = v;
            break;
        }
        case 2: {
            uint64_t out = 0;
            int r = ht_del(&t, &k, &out);
            CHECK(r == ref_has[k]);
            if (ref_has[k]) {
                CHECK(out == ref_val[k]);
                ref_len--;
            }
            ref_has[k] = 0;
            break;
        }
        case 3: {
            uint64_t *p = (uint64_t *)ht_get(&t, &k);
            CHECK((p != NULL) == ref_has[k]);
            if (p) CHECK(*p == ref_val[k]);
            break;
        }
        }
        CHECK(t.len == ref_len);
        if (i % 10000u == 0) check_generic_invariants(&t);
    }
    check_generic_invariants(&t);
    for (i = 0; i < GEN_UNIVERSE; i++) {
        uint32_t k = (uint32_t)i;
        uint64_t *p = (uint64_t *)ht_get(&t, &k);
        CHECK((p != NULL) == ref_has[i]);
        if (p) CHECK(*p == ref_val[i]);
    }

    pre_len = ref_len;
    while (ht_next(&t, &it, &kp, &vp)) {
        uint32_t k = 0;
        uint64_t v = 0;
        memcpy(&k, kp, sizeof k);
        memcpy(&v, vp, sizeof v);
        CHECK(k < GEN_UNIVERSE);
        CHECK(ref_has[k]);
        CHECK(v == ref_val[k]);
        CHECK(!seen[k]);
        seen[k] = 1;
        seen_count++;
        if (k % 2u == 0) {
            ht_iter_del(&t, &it);
            ref_has[k] = 0;
            ref_len--;
        } else {
            kept++;
        }
    }
    CHECK(seen_count == pre_len);
    CHECK(t.len == kept && t.len == ref_len);
    check_generic_invariants(&t);
    for (i = 0; i < GEN_UNIVERSE; i++) {
        uint32_t k = (uint32_t)i;
        uint64_t *p = (uint64_t *)ht_get(&t, &k);
        CHECK((p != NULL) == ref_has[i]);
        if (p) CHECK(*p == ref_val[i]);
    }

    ht_clear(&t);
    CHECK(t.len == 0 && t.cap > 0);
    check_generic_invariants(&t);
    memset(&it, 0, sizeof it);
    CHECK(!ht_next(&t, &it, &kp, &vp));
    CHECK(ht_put(&t, &k_check, &v_check) == 1);
    CHECK(*(uint64_t *)ht_get(&t, &k_check) == v_check);

    ht_free(&t);
    check_generic_invariants(&t);
    CHECK(ht_put(&t, &k_check, &v_check) == 1);
    CHECK(*(uint64_t *)ht_get(&t, &k_check) == v_check);
    ht_free(&t);
}

int main(void)
{
    test_bit_scans();
    test_random_vs_reference();
    test_iter_delete();
    test_strings();
    test_custom_and_blob();
    test_aliasing_and_reserve();
    test_ergonomics_and_sets();
    test_tombstone_churn();
    test_generic_random_and_iter_del();
    if (fails) { printf("FAILED: %d checks\n", fails); return 1; }
    printf("all tests passed\n");
    return 0;
}
