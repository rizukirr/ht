#include "ht.h"

#include <stdio.h>
#include <string.h>

#define HO_ZERO {}

typedef struct {
    char tag;
    int id;
} TagItem;

static uint64_t tag_item_hash(const TagItem *p, uint64_t seed)
{
    uint64_t h = ht_hash_bytes(&p->id, sizeof p->id, seed);
    return ht_hash_bytes(&p->tag, 1, h);
}

static int tag_item_eq(const TagItem *a, const TagItem *b)
{
    return a->tag == b->tag && a->id == b->id;
}

HT_DEFINE(IntMap, int, int)
HT_DEFINE_STR(StrMap, int)
HT_DEFINE_EX(TagMap, TagItem, double, tag_item_hash, tag_item_eq)
HT_DEFINE_SET(IntSet, int)
HT_DEFINE_STR_SET(StrSet)

static int fails;
#define CHECK(c) do { if (!(c)) { fprintf(stderr, "%s:%d: CHECK(%s)\n", __FILE__, __LINE__, #c); fails++; } } while (0)

int main(void)
{
    IntMap im = HO_ZERO;
    StrMap sm = HO_ZERO;
    TagMap tm = HO_ZERO;
    IntSet is = HO_ZERO;
    StrSet ss = HO_ZERO;
    int ik = 0, *iv = nullptr, sum = 0;
    const char *sk = nullptr;
    TagItem a, b;
    char buf[16];
    size_t count = 0;

    CHECK(IntMap_empty(&im));
    CHECK(IntMap_get_or(&im, 7, -1) == -1);
    CHECK(IntMap_put(&im, 1, 10) == 1);
    CHECK(IntMap_put(&im, 2, 20) == 1);
    CHECK(IntMap_put(&im, 3, 30) == 1);
    CHECK(IntMap_get_or(&im, 2, -1) == 20);
    CHECK(IntMap_get_or(&im, 99, -1) == -1);
    HT_FOREACH(IntMap, &im, &ik, &iv) {
        sum += ik + *iv;
        count++;
    }
    CHECK(count == 3 && sum == 66);
    IntMap_free(&im);

    CHECK(StrMap_put(&sm, "one", 1) == 1);
    CHECK(StrMap_put(&sm, "two", 2) == 1);
    strcpy(buf, "one");
    CHECK(StrMap_get_or(&sm, buf, 0) == 1);
    CHECK(StrMap_get_or(&sm, "missing", -5) == -5);
    count = 0;
    HT_FOREACH(StrMap, &sm, &sk, &iv) {
        CHECK(sk != nullptr && *iv > 0);
        count++;
    }
    CHECK(count == 2);
    StrMap_free(&sm);

    memset(&a, 0xAA, sizeof a); a.tag = 'x'; a.id = 12;
    memset(&b, 0x55, sizeof b); b.tag = 'x'; b.id = 12;
    CHECK(TagMap_put(&tm, a, 2.5) == 1);
    CHECK(TagMap_get(&tm, b) != nullptr && *TagMap_get(&tm, b) == 2.5);
    CHECK(TagMap_get_or(&tm, b, 0.0) == 2.5);
    TagMap_free(&tm);

    CHECK(IntSet_empty(&is));
    CHECK(IntSet_add(&is, 10) == 1);
    CHECK(IntSet_add(&is, 20) == 1);
    CHECK(IntSet_add(&is, 10) == 0);
    CHECK(IntSet_has(&is, 20));
    CHECK(IntSet_del(&is, 10) == 1);
    sum = 0;
    count = 0;
    HT_SET_FOREACH(IntSet, &is, &ik) {
        sum += ik;
        count++;
    }
    CHECK(count == 1 && sum == 20);
    IntSet_free(&is);

    CHECK(StrSet_add(&ss, "red") == 1);
    CHECK(StrSet_add(&ss, "blue") == 1);
    CHECK(StrSet_has(&ss, "red"));
    count = 0;
    HT_SET_FOREACH(StrSet, &ss, &sk) {
        CHECK(sk != nullptr);
        count++;
    }
    CHECK(count == 2);
    StrSet_free(&ss);

    if (fails) {
        fprintf(stderr, "FAILED: %d checks\n", fails);
        return 1;
    }
    printf("header-only tests passed\n");
    return 0;
}
