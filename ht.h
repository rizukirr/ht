/* ht.h: single-header SwissTable hash map and set for C23 and C++11+.
   Public domain or MIT, your choice.

   Header-only typed maps and sets work with zero setup:

       #include "ht.h"

   To also use the type-erased generic ht_* API, define HT_IMPLEMENTATION
   in exactly one C or C++ translation unit before including ht.h:

       #define HT_IMPLEMENTATION
       #include "ht.h"

   ---------------------------------------------------------------------------
   QUICK START (typed API, header-only)

       HT_DEFINE(IntMap, int, double)           // int to double map
       HT_DEFINE_STR(StrMap, int)               // const char * to int map
       HT_DEFINE_SET(IntSet, int)               // int set
       HT_DEFINE_STR_SET(StrSet)                // const char * set

       IntMap m = {};                             // zero-init, no init() needed
       IntMap_put(&m, 42, 3.14);                   // 1 = new, 0 = replaced, <0 = error
       double *v = IntMap_get(&m, 42);             // nullptr if missing
       double d = IntMap_get_or(&m, 99, -1.0);     // default if missing
       IntMap_del(&m, 42, nullptr);                   // 1 = removed, 0 = missing

       int fresh = 0;
       int *count = StrMap_upsert(&s, "word", &fresh); // new values start zeroed
       if (count) (*count)++;

       int k = 0;
       double *pv = nullptr;
       HT_FOREACH(IntMap, &m, &k, &pv) {
           *pv += 1.0;
       }

       ht_iter it = {};
       while (IntMap_next(&m, &it, &k, &pv)) {
           if (*pv < 0) IntMap_iter_del(&m, &it);  // safe delete while iterating
       }
       IntMap_free(&m);                            // table stays usable (empty)

       IntSet set = {};
       IntSet_add(&set, 7);                        // 1 = added, 0 = already present
       if (IntSet_has(&set, 7)) { ... }
       HT_SET_FOREACH(IntSet, &set, &k) { ... }
       IntSet_free(&set);

   Custom key types (structs with padding, floats, case-insensitive strings):

       static uint64_t pt_hash(const Point *p, uint64_t seed) {
           return ht_hash_bytes(p, 2 * sizeof(int), seed);
       }
       static int pt_eq(const Point *a, const Point *b) {
           return a->x == b->x && a->y == b->y;
       }
       HT_DEFINE_EX(PointMap, Point, int, pt_hash, pt_eq)
       HT_DEFINE_SET_EX(PointSet, Point, pt_hash, pt_eq)

   ---------------------------------------------------------------------------
   DESIGN

   - SwissTable open addressing with triangular group probing (step += G).
   - 1-byte control array: 0x80 empty, 0xFE deleted, 0x00..0x7F full (7-bit H2).
     The first G - 1 control bytes are mirrored past the end so group loads
     never wrap.
   - Portable group matching: 16-byte SSE2 on x86/x64, 16-byte NEON on
     little-endian ARM64, and 8-byte endian-safe SWAR elsewhere (or when
     HT_NO_SIMD is defined).
   - Single aligned allocation per table: slots at offset 0, 16-byte-aligned
     control array after slots.
   - Tombstone-free window deletion when was_never_full holds, plus same-cap
     rehash when tombstones exhaust growth_left below 50% live load.
   - Max load factor 7/8. Capacity is a power of two (minimum 16).
   - Keys and values are stored inline (copied in), not pointed to.
   - Per-table seed derived from addresses (ASLR). Call *_seed() while empty
     to set a custom or deterministic seed. Not a cryptographic defense.

   SAFETY RULES

   - Pointers returned by get/upsert/next are valid until the next insert or
     rehash that grows or compacts the table. Deletions do not move entries.
   - Inserting during iteration is caught by HT_ASSERT. Delete during
     iteration only with *_iter_del.
   - Default hashing (HT_DEFINE / HT_DEFINE_SET) hashes raw key bytes.
     Use *_EX for structs with padding, floats, or keys containing pointers.
   - String tables (HT_DEFINE_STR / HT_DEFINE_STR_SET) store the char
     pointer, not a copy. The string must outlive its entry.
   - Allocation failure returns HT_ENOMEM or nullptr. Size math checks overflow.

   CONFIG (define before including ht.h)

       HT_MALLOC(sz) / HT_FREE(p)   allocator (default malloc/free)
       HT_ASSERT(x)                    default assert(x)
       HT_STATIC                       make generic ht_* functions static
       HT_NO_SIMD                      force portable 64-bit SWAR backend
*/
#ifndef HT_H
#define HT_H

#ifndef __cplusplus
#if !defined(__STDC_VERSION__) || __STDC_VERSION__ < 202311L
#error "ht.h requires C23 or later (compile with -std=c23)"
#endif
#if __has_include(<stdbit.h>)
#include <stdbit.h>
#define HT__STDBIT 1
#endif
#endif

#include <stddef.h>
#include <stdint.h>
#include <string.h>

#if !defined(HT_MALLOC) || !defined(HT_FREE)
#include <stdlib.h>
#endif
#ifndef HT_MALLOC
#define HT_MALLOC(sz) malloc(sz)
#endif
#ifndef HT_FREE
#define HT_FREE(p) free(p)
#endif
#ifndef HT_ASSERT
#include <assert.h>
#define HT_ASSERT(x) assert(x)
#endif

#ifndef HT_API
#ifdef HT_STATIC
#define HT_API static
#else
#define HT_API extern
#endif
#endif

#if !defined(__cplusplus) || __cplusplus >= 201703L
#define HT__FN [[maybe_unused]] static inline
#elif defined(__GNUC__) || defined(__clang__)
#define HT__FN static inline __attribute__((unused))
#else
#define HT__FN static inline
#endif

#if defined(__GNUC__) || defined(__clang__)
#define HT__LIKELY(x) __builtin_expect(!!(x), 1)
#define HT__UNLIKELY(x) __builtin_expect(!!(x), 0)
#define HT__PREFETCH(p) __builtin_prefetch(p)
#define HT__PREFETCH_NTA(p) __builtin_prefetch((p), 0, 0)
#else
#define HT__LIKELY(x) (x)
#define HT__UNLIKELY(x) (x)
#define HT__PREFETCH(p) ((void)(p))
#define HT__PREFETCH_NTA(p) ((void)(p))
#endif

#define HT__CAT2(a, b) a##b
#define HT__CAT(a, b) HT__CAT2(a, b)

#ifdef __cplusplus
extern "C" {
#endif

enum { HT_OK = 0, HT_ENOMEM = -1, HT_EINVAL = -2 };

/* hash(key, key_size, seed) and eq(a, b, key_size) -> nonzero if equal */
typedef uint64_t (*ht_hash_fn)(const void *key, size_t key_size,
                                  uint64_t seed);
typedef int (*ht_eq_fn)(const void *a, const void *b, size_t key_size);

typedef struct ht {
  uint8_t *ctrl;
  unsigned char *slots;
  size_t cap, len, max_len, growth_left;
  size_t key_size, val_size, val_off, slot_size;
  uint32_t mods, flags;
  uint64_t seed;
  ht_hash_fn hash;
  ht_eq_fn eq;
} ht;

typedef struct ht_iter {
  size_t idx;
  uint32_t mods;
} ht_iter;

HT_API int ht_init(ht *t, size_t key_size, size_t val_size,
                         ht_hash_fn hash, ht_eq_fn eq);
HT_API void ht_free(ht *t);
HT_API void ht_seed(ht *t, uint64_t seed);
HT_API void *ht_get(const ht *t, const void *key);
HT_API void *ht_upsert(ht *t, const void *key, int *inserted);
HT_API int ht_put(ht *t, const void *key, const void *val);
HT_API int ht_del(ht *t, const void *key, void *val_out);
HT_API int ht_reserve(ht *t, size_t n);
HT_API void ht_clear(ht *t);
HT_API int ht_next(const ht *t, ht_iter *it, void **key,
                         void **val);
HT_API void ht_iter_del(ht *t, ht_iter *it);

#ifdef __cplusplus
}
#endif

/* ================================================= PORTABLE INLINE CORE */

#if !defined(HT_NO_SIMD) &&                                                 \
    (defined(__SSE2__) || defined(_M_X64) ||                                   \
     (defined(_M_IX86_FP) && _M_IX86_FP >= 2))
#include <emmintrin.h>
#define HT__SIMD_SSE2 1
#elif !defined(HT_NO_SIMD) && (defined(__aarch64__) || defined(_M_ARM64)) && \
    !defined(__AARCH64EB__) &&                                                 \
    (!defined(__BYTE_ORDER__) || !defined(__ORDER_BIG_ENDIAN__) ||             \
     __BYTE_ORDER__ != __ORDER_BIG_ENDIAN__)
#include <arm_neon.h>
#define HT__SIMD_NEON 1
#else
#define HT__SIMD_SWAR 1
#endif

#if defined(_MSC_VER) && !defined(__clang__)
#include <intrin.h>
#endif

#define HT__EMPTY ((uint8_t)0x80u)
#define HT__DELETED ((uint8_t)0xFEu)
#define HT__IS_FULL(c) (((c) & 0x80u) == 0)
#define HT__H2(h) ((uint8_t)((h) >> 57))
#define HT__NONE ((size_t)-1)
#define HT__MAXCAP ((size_t)1 << (sizeof(size_t) >= 8 ? 31 : 29))
#define HT__MINCAP ((size_t)16)
#define HT__SEEDED ((uint32_t)1u)

#define HT__P0 0xa0761d6478bd642full
#define HT__P1 0xe7037ed1a0b428dbull
#define HT__P2 0x8ebc6af09c88c6e3ull

HT__FN unsigned ht__ctz32(uint32_t m) {
#if defined(HT__STDBIT)
  return stdc_trailing_zeros(m);
#elif defined(__GNUC__) || defined(__clang__)
  return (unsigned)__builtin_ctz((unsigned)m);
#elif defined(_MSC_VER)
  unsigned long i;
  _BitScanForward(&i, (unsigned long)m);
  return (unsigned)i;
#else
  unsigned i = 0;
  while (!(m & 1u)) {
    m >>= 1;
    i++;
  }
  return i;
#endif
}

HT__FN unsigned ht__clz32(uint32_t m) {
#if defined(HT__STDBIT)
  return stdc_leading_zeros(m);
#elif defined(__GNUC__) || defined(__clang__)
  return (unsigned)__builtin_clz((unsigned)m) -
         (unsigned)((sizeof(unsigned) - 4) * 8);
#elif defined(_MSC_VER)
  unsigned long i;
  _BitScanReverse(&i, (unsigned long)m);
  return 31u - (unsigned)i;
#else
  unsigned i = 0;
  while (!(m & 0x80000000u)) {
    m <<= 1;
    i++;
  }
  return i;
#endif
}

HT__FN unsigned ht__ctz64(uint64_t m) {
#if defined(HT__STDBIT)
  return stdc_trailing_zeros(m);
#elif defined(__GNUC__) || defined(__clang__)
  return (unsigned)__builtin_ctzll((unsigned long long)m);
#elif defined(_MSC_VER) && (defined(_M_X64) || defined(_M_ARM64))
  unsigned long i;
  _BitScanForward64(&i, m);
  return (unsigned)i;
#elif defined(_MSC_VER)
  unsigned long i;
  if ((uint32_t)m != 0) {
    _BitScanForward(&i, (unsigned long)(uint32_t)m);
    return (unsigned)i;
  }
  _BitScanForward(&i, (unsigned long)(uint32_t)(m >> 32));
  return 32u + (unsigned)i;
#else
  unsigned i = 0;
  while (!(m & 1ULL)) {
    m >>= 1;
    i++;
  }
  return i;
#endif
}

HT__FN unsigned ht__clz64(uint64_t m) {
#if defined(HT__STDBIT)
  return stdc_leading_zeros(m);
#elif defined(__GNUC__) || defined(__clang__)
  return (unsigned)__builtin_clzll((unsigned long long)m);
#elif defined(_MSC_VER) && (defined(_M_X64) || defined(_M_ARM64))
  unsigned long i;
  _BitScanReverse64(&i, m);
  return 63u - (unsigned)i;
#elif defined(_MSC_VER)
  unsigned long i;
  uint32_t hi = (uint32_t)(m >> 32);
  if (hi != 0) {
    _BitScanReverse(&i, (unsigned long)hi);
    return 31u - (unsigned)i;
  }
  _BitScanReverse(&i, (unsigned long)(uint32_t)m);
  return 63u - (unsigned)i;
#else
  unsigned i = 0;
  while (!(m & (1ULL << 63))) {
    m <<= 1;
    i++;
  }
  return i;
#endif
}

#if defined(HT__SIMD_SSE2)

#define HT__G 16u
typedef uint32_t ht__mask_t;

HT__FN ht__mask_t ht__match_h2(const uint8_t *ctrl,
                                               uint8_t h2) {
  __m128i g = _mm_loadu_si128((const __m128i *)(const void *)ctrl);
  __m128i k = _mm_set1_epi8((char)h2);
  return (uint32_t)_mm_movemask_epi8(_mm_cmpeq_epi8(g, k));
}

HT__FN ht__mask_t ht__match_empty(const uint8_t *ctrl) {
  __m128i g = _mm_loadu_si128((const __m128i *)(const void *)ctrl);
  __m128i k = _mm_set1_epi8((char)-128);
  return (uint32_t)_mm_movemask_epi8(_mm_cmpeq_epi8(g, k));
}

HT__FN ht__mask_t
ht__match_empty_or_deleted(const uint8_t *ctrl) {
  __m128i g = _mm_loadu_si128((const __m128i *)(const void *)ctrl);
  return (uint32_t)_mm_movemask_epi8(g);
}

HT__FN unsigned ht__mask_first(ht__mask_t m) {
  return ht__ctz32(m);
}

HT__FN unsigned ht__mask_last_dist(ht__mask_t m) {
  return ht__clz32(m) - 16u;
}

HT__FN ht__mask_t ht__mask_next(ht__mask_t m) {
  return m & (m - 1u);
}

#elif defined(HT__SIMD_NEON)

#define HT__G 16u
typedef uint64_t ht__mask_t;

HT__FN ht__mask_t ht__neon_mask(uint8x16_t cmp) {
  uint8x8_t res = vshrn_n_u16(vreinterpretq_u16_u8(cmp), 4);
  return vget_lane_u64(vreinterpret_u64_u8(res), 0) & 0x1111111111111111ULL;
}

HT__FN ht__mask_t ht__match_h2(const uint8_t *ctrl,
                                               uint8_t h2) {
  uint8x16_t g = vld1q_u8(ctrl);
  return ht__neon_mask(vceqq_u8(g, vdupq_n_u8(h2)));
}

HT__FN ht__mask_t ht__match_empty(const uint8_t *ctrl) {
  uint8x16_t g = vld1q_u8(ctrl);
  return ht__neon_mask(vceqq_u8(g, vdupq_n_u8(HT__EMPTY)));
}

HT__FN ht__mask_t
ht__match_empty_or_deleted(const uint8_t *ctrl) {
  uint8x16_t g = vld1q_u8(ctrl);
  return ht__neon_mask(vcltzq_s8(vreinterpretq_s8_u8(g)));
}

HT__FN unsigned ht__mask_first(ht__mask_t m) {
  return ht__ctz64(m) >> 2;
}

HT__FN unsigned ht__mask_last_dist(ht__mask_t m) {
  return ht__clz64(m) >> 2;
}

HT__FN ht__mask_t ht__mask_next(ht__mask_t m) {
  return m & (m - 1ULL);
}

#else /* HT__SIMD_SWAR */

#define HT__G 8u
typedef uint64_t ht__mask_t;

#define HT__SWAR_LSB 0x0101010101010101ULL
#define HT__SWAR_7F 0x7F7F7F7F7F7F7F7FULL
#define HT__SWAR_MSB 0x8080808080808080ULL

HT__FN uint64_t ht__load_le64(const uint8_t *p) {
#if (defined(__BYTE_ORDER__) && defined(__ORDER_LITTLE_ENDIAN__) &&            \
     __BYTE_ORDER__ == __ORDER_LITTLE_ENDIAN__) ||                             \
    defined(_M_IX86) || defined(_M_X64) || defined(_M_ARM64) ||                \
    defined(__LITTLE_ENDIAN__) || defined(__x86_64__) || defined(__i386__)
  uint64_t v;
  memcpy(&v, p, 8);
  return v;
#else
  return (uint64_t)p[0] | ((uint64_t)p[1] << 8) | ((uint64_t)p[2] << 16) |
         ((uint64_t)p[3] << 24) | ((uint64_t)p[4] << 32) |
         ((uint64_t)p[5] << 40) | ((uint64_t)p[6] << 48) |
         ((uint64_t)p[7] << 56);
#endif
}

HT__FN ht__mask_t ht__match_h2(const uint8_t *ctrl,
                                               uint8_t h2) {
  uint64_t x = ht__load_le64(ctrl) ^ (HT__SWAR_LSB * (uint64_t)h2);
  return ~(((x & HT__SWAR_7F) + HT__SWAR_7F) | x | HT__SWAR_7F);
}

HT__FN ht__mask_t ht__match_empty(const uint8_t *ctrl) {
  uint64_t g = ht__load_le64(ctrl);
  return g & ~(g << 1) & HT__SWAR_MSB;
}

HT__FN ht__mask_t
ht__match_empty_or_deleted(const uint8_t *ctrl) {
  return ht__load_le64(ctrl) & HT__SWAR_MSB;
}

HT__FN unsigned ht__mask_first(ht__mask_t m) {
  return ht__ctz64(m) >> 3;
}

HT__FN unsigned ht__mask_last_dist(ht__mask_t m) {
  return ht__clz64(m) >> 3;
}

HT__FN ht__mask_t ht__mask_next(ht__mask_t m) {
  return m & (m - 1ULL);
}

#endif

/* Write ctrl[pos] and update the mirrored tail [cap .. cap + G - 2] without
   a branch. Requires cap >= HT__G and cap a power of two. */
HT__FN void ht__set_ctrl(uint8_t *ctrl, size_t cap, size_t pos,
                                      uint8_t v) {
  size_t mirror = ((pos - (size_t)(HT__G - 1u)) & (cap - 1u)) +
                  (size_t)(HT__G - 1u);
  ctrl[pos] = v;
  ctrl[mirror] = v;
}

/* True iff every group of G slots containing pos holds at least one EMPTY
   byte, so no past probe chain could have skipped pos. */
HT__FN int ht__was_never_full(const uint8_t *ctrl, size_t mask,
                                           size_t pos) {
  size_t before = (pos - (size_t)HT__G) & mask;
  ht__mask_t m_before = ht__match_empty(ctrl + before);
  ht__mask_t m_after = ht__match_empty(ctrl + pos);
  if (!m_before || !m_after)
    return 0;
  return (ht__mask_last_dist(m_before) + ht__mask_first(m_after)) <
         HT__G;
}

HT__FN uint64_t ht__mum(uint64_t a, uint64_t b) {
#if defined(__SIZEOF_INT128__)
  __extension__ unsigned __int128 r =
      (__extension__(unsigned __int128) a) * b;
  return (uint64_t)r ^ (uint64_t)(r >> 64);
#elif defined(_MSC_VER) && defined(_M_X64)
  uint64_t hi;
  uint64_t lo = _umul128(a, b, &hi);
  return lo ^ hi;
#elif defined(_MSC_VER) && defined(_M_ARM64)
  return (a * b) ^ __umulh(a, b);
#else
  uint64_t ha = a >> 32, la = (uint32_t)a, hb = b >> 32, lb = (uint32_t)b;
  uint64_t rh = ha * hb, rm0 = ha * lb, rm1 = hb * la, rl = la * lb;
  uint64_t t = rl + (rm0 << 32), c = (uint64_t)(t < rl);
  uint64_t lo = t + (rm1 << 32);
  c += (uint64_t)(lo < t);
  return lo ^ (rh + (rm0 >> 32) + (rm1 >> 32) + c);
#endif
}

HT__FN uint64_t ht__r64(const unsigned char *p) {
  uint64_t v;
  memcpy(&v, p, 8);
  return v;
}

HT__FN uint64_t ht__r32(const unsigned char *p) {
  uint32_t v;
  memcpy(&v, p, 4);
  return v;
}

static const uint8_t ht__seed_anchor = 0;

HT__FN uint64_t ht__auto_seed(const void *t) {
  int local = 0;
  uint64_t s = (uint64_t)(uintptr_t)t ^
               ((uint64_t)(uintptr_t)&local << 17) ^
               (uint64_t)(uintptr_t)&ht__seed_anchor;
  return ht__mum(s ^ HT__P2, HT__P0);
}

HT__FN uint64_t ht__mix_custom(uint64_t h) {
  return ht__mum(h ^ HT__P0, HT__P1);
}

#ifdef __cplusplus
extern "C" {
#endif

HT__FN uint64_t ht_hash_bytes(const void *data, size_t len,
                                           uint64_t seed) {
  const unsigned char *p = (const unsigned char *)data;
  uint64_t h = seed ^ ht__mum(seed ^ HT__P0, (uint64_t)len ^ HT__P1);
  uint64_t a = 0, b = 0;
  size_t n = len;
  while (n > 16) {
    h = ht__mum(ht__r64(p) ^ HT__P1, ht__r64(p + 8) ^ h);
    p += 16;
    n -= 16;
  }
  if (n >= 8) {
    a = ht__r64(p);
    b = ht__r64(p + n - 8);
  } else if (n >= 4) {
    a = ht__r32(p);
    b = ht__r32(p + n - 4);
  } else if (n > 0) {
    a = ((uint64_t)p[0] << 16) | ((uint64_t)p[n >> 1] << 8) | p[n - 1];
  }
  return ht__mum(ht__mum(a ^ HT__P1, b ^ h) ^ HT__P2,
                    (uint64_t)len ^ HT__P0);
}

HT__FN uint64_t ht_hash_str(const void *key, size_t key_size,
                                         uint64_t seed) {
  const char *s;
  (void)key_size;
  memcpy(&s, key, sizeof s);
  HT_ASSERT(s != nullptr && "null string key");
  return ht_hash_bytes(s, strlen(s), seed);
}

HT__FN int ht_eq_str(const void *a, const void *b,
                                  size_t key_size) {
  const char *x, *y;
  (void)key_size;
  memcpy(&x, a, sizeof x);
  memcpy(&y, b, sizeof y);
  return x == y || strcmp(x, y) == 0;
}

#ifdef __cplusplus
}
#endif

HT__FN uint64_t ht__hash_fixed(const void *key, size_t len,
                                            uint64_t seed) {
  const unsigned char *p = (const unsigned char *)key;
  if (len == 8)
    return ht__mum(ht__r64(p) ^ seed ^ HT__P0, HT__P1);
  if (len == 4)
    return ht__mum(ht__r32(p) ^ seed ^ HT__P0, HT__P1);
  if (len == 2) {
    uint16_t v;
    memcpy(&v, p, 2);
    return ht__mum((uint64_t)v ^ seed ^ HT__P0, HT__P1);
  }
  if (len == 1)
    return ht__mum((uint64_t)p[0] ^ seed ^ HT__P0, HT__P1);
  return ht_hash_bytes(key, len, seed);
}

HT__FN int ht__eq_fixed(const void *a, const void *b, size_t len) {
  const unsigned char *pa = (const unsigned char *)a;
  const unsigned char *pb = (const unsigned char *)b;
  if (len == 8)
    return ht__r64(pa) == ht__r64(pb);
  if (len == 4)
    return ht__r32(pa) == ht__r32(pb);
  if (len == 2) {
    uint16_t x, y;
    memcpy(&x, pa, 2);
    memcpy(&y, pb, 2);
    return x == y;
  }
  if (len == 1)
    return pa[0] == pb[0];
  return memcmp(a, b, len) == 0;
}

HT__FN int ht__alloc_table(size_t ncap, size_t ss,
                                        uint8_t **out_ctrl,
                                        void **out_slots) {
  size_t ctrl_bytes = ncap + (size_t)(HT__G - 1u);
  size_t max_slot_bytes = SIZE_MAX - 15u - ctrl_bytes;
  size_t slot_bytes, ctrl_off, total;
  unsigned char *raw;
  uint8_t *ctrl;
  if (ss == 0 || ncap < HT__MINCAP || ncap > HT__MAXCAP ||
      ncap > max_slot_bytes / ss)
    return HT_ENOMEM;
  slot_bytes = ncap * ss;
  ctrl_off = (slot_bytes + 15u) & ~(size_t)15u;
  total = ctrl_off + ctrl_bytes;
  raw = (unsigned char *)HT_MALLOC(total);
  if (!raw)
    return HT_ENOMEM;
  ctrl = (uint8_t *)(raw + ctrl_off);
  memset(ctrl, (int)HT__EMPTY, ctrl_bytes);
  *out_ctrl = ctrl;
  *out_slots = raw;
  return HT_OK;
}

HT__FN size_t ht__find_empty(const uint8_t *ctrl, size_t cap,
                                          uint64_t h) {
  size_t mask = cap - 1u;
  size_t pos = (size_t)h & mask;
  size_t step = 0;
  for (;;) {
    ht__mask_t em = ht__match_empty(ctrl + pos);
    if (em)
      return (pos + (size_t)ht__mask_first(em)) & mask;
    step += HT__G;
    pos = (pos + step) & mask;
  }
}

HT__FN void ht__del_slot(uint8_t *ctrl, size_t cap, size_t pos,
                                      size_t *growth_left) {
  if (ht__was_never_full(ctrl, cap - 1u, pos)) {
    ht__set_ctrl(ctrl, cap, pos, HT__EMPTY);
    (*growth_left)++;
  } else {
    ht__set_ctrl(ctrl, cap, pos, HT__DELETED);
  }
}

HT__FN int ht__next_slot(const uint8_t *ctrl, size_t cap,
                                      size_t len, uint32_t mods,
                                      ht_iter *it, size_t *out_pos) {
  if (len == 0)
    return 0;
  if (it->idx == 0)
    it->mods = mods;
  else
    HT_ASSERT(it->mods == mods && "table modified during iteration");
  while (it->idx < cap) {
    size_t pos = it->idx++;
    if (HT__IS_FULL(ctrl[pos])) {
      *out_pos = pos;
      return 1;
    }
  }
  return 0;
}

HT__FN void ht__iter_del_slot(uint8_t *ctrl, size_t cap,
                                           size_t *len, size_t *growth_left,
                                           uint32_t *mods, ht_iter *it) {
  size_t pos;
  HT_ASSERT(it->idx > 0 && it->idx <= cap && it->mods == *mods);
  pos = it->idx - 1u;
  HT_ASSERT(HT__IS_FULL(ctrl[pos]));
  ht__del_slot(ctrl, cap, pos, growth_left);
  (*len)--;
  (*mods)++;
  it->mods = *mods;
}

HT__FN size_t ht__next_cap(size_t cur_cap, size_t cur_len) {
  size_t max_len = cur_cap - cur_cap / 8u;
  if (cur_cap == 0)
    return HT__MINCAP;
  if (cur_len * 2u < max_len ||
      (cur_cap >= HT__MAXCAP && cur_len < max_len))
    return cur_cap;
  if (cur_cap >= HT__MAXCAP)
    return 0;
  return cur_cap * 2u;
}

HT__FN int ht__reserve_cap(size_t cur_cap, size_t cur_len,
                                        size_t cur_growth_left, size_t n,
                                        size_t *out_ncap) {
  size_t ncap;
  if (n == 0 || (cur_cap != 0 && n <= cur_len + cur_growth_left)) {
    *out_ncap = 0;
    return HT_OK;
  }
  ncap = cur_cap ? cur_cap : HT__MINCAP;
  while (ncap - ncap / 8u < n) {
    if (ncap >= HT__MAXCAP)
      return HT_ENOMEM;
    ncap *= 2u;
  }
  *out_ncap = ncap;
  return HT_OK;
}

/* =================================================== HEADER-ONLY TYPED API */

#define HT__DEFINE_MAP_IMPL(name, K, V, HASH_EXPR, EQ_EXPR)                 \
  typedef K name##__key;                                                       \
  typedef struct name##__entry {                                               \
    K key;                                                                     \
    V val;                                                                     \
  } name##__entry;                                                             \
  typedef struct name {                                                        \
    uint8_t *ctrl;                                                             \
    name##__entry *slots;                                                      \
    size_t cap, len, growth_left;                                              \
    uint64_t seed;                                                             \
    uint32_t mods, flags;                                                      \
  } name;                                                                      \
  HT__FN uint64_t name##__hash(const name##__key *ht__k,                 \
                                  uint64_t ht__s) {                         \
    return HASH_EXPR;                                                          \
  }                                                                            \
  HT__FN int name##__eq(const name##__key *ht__a,                        \
                           const name##__key *ht__b) {                      \
    return EQ_EXPR;                                                            \
  }                                                                            \
  HT__FN void name##_init(name *m) {                                 \
    HT_ASSERT(m != nullptr);                                                \
    memset(m, 0, sizeof *m);                                                   \
    m->seed = ht__auto_seed(m);                                             \
    m->flags = HT__SEEDED;                                                  \
  }                                                                            \
  HT__FN void name##_free(name *m) {                                 \
    if (!m)                                                                    \
      return;                                                                  \
    if (m->slots)                                                              \
      HT_FREE(m->slots);                                                    \
    m->ctrl = nullptr;                                                         \
    m->slots = nullptr;                                                        \
    m->cap = 0;                                                                \
    m->len = 0;                                                                \
    m->growth_left = 0;                                                        \
    m->mods++;                                                                 \
  }                                                                            \
  HT__FN void name##_clear(name *m) {                                \
    HT_ASSERT(m != nullptr);                                                \
    if (m->cap) {                                                              \
      memset(m->ctrl, (int)HT__EMPTY, m->cap + (size_t)(HT__G - 1u));    \
      m->growth_left = m->cap - m->cap / 8u;                                   \
    } else {                                                                   \
      m->growth_left = 0;                                                      \
    }                                                                          \
    m->len = 0;                                                                \
    m->mods++;                                                                 \
  }                                                                            \
  HT__FN void name##_seed(name *m, uint64_t s) {                     \
    HT_ASSERT(m != nullptr);                                                \
    HT_ASSERT(m->len == 0 && "set the seed while the table is empty");      \
    if (m->len == 0) {                                                         \
      m->seed = s;                                                             \
      m->flags |= HT__SEEDED;                                               \
    }                                                                          \
  }                                                                            \
  HT__FN size_t name##_len(const name *m) { return m->len; }         \
  HT__FN size_t name##_cap(const name *m) { return m->cap; }         \
  HT__FN int name##_empty(const name *m) { return m->len == 0; }     \
  HT__FN int name##__rehash(name *m, size_t ncap) {                  \
    uint8_t *nctrl;                                                            \
    void *nraw;                                                                \
    name##__entry *nslots;                                                     \
    size_t i;                                                                  \
    if (ht__alloc_table(ncap, sizeof(name##__entry), &nctrl, &nraw) !=      \
        HT_OK)                                                              \
      return HT_ENOMEM;                                                     \
    nslots = (name##__entry *)nraw;                                            \
    if (!(m->flags & HT__SEEDED)) {                                         \
      m->seed = ht__auto_seed(m);                                           \
      m->flags |= HT__SEEDED;                                               \
    }                                                                          \
    for (i = 0; i < m->cap; i++) {                                             \
      if (HT__IS_FULL(m->ctrl[i])) {                                        \
        uint64_t h = name##__hash(&m->slots[i].key, m->seed);                  \
        size_t dst = ht__find_empty(nctrl, ncap, h);                        \
        ht__set_ctrl(nctrl, ncap, dst, HT__H2(h));                       \
        nslots[dst] = m->slots[i];                                             \
      }                                                                        \
    }                                                                          \
    if (m->slots)                                                              \
      HT_FREE(m->slots);                                                    \
    m->ctrl = nctrl;                                                           \
    m->slots = nslots;                                                         \
    m->cap = ncap;                                                             \
    m->growth_left = (ncap - ncap / 8u) - m->len;                              \
    m->mods++;                                                                 \
    return HT_OK;                                                           \
  }                                                                            \
  HT__FN int name##_reserve(name *m, size_t n) {                     \
    size_t ncap = 0;                                                           \
    HT_ASSERT(m != nullptr);                                                \
    if (ht__reserve_cap(m->cap, m->len, m->growth_left, n, &ncap) !=        \
        HT_OK)                                                              \
      return HT_ENOMEM;                                                     \
    return ncap ? name##__rehash(m, ncap) : HT_OK;                          \
  }                                                                            \
  HT__FN size_t name##__find(const name *m, K key, uint64_t h) {     \
    size_t mask = m->cap - 1u;                                                 \
    size_t pos = (size_t)h & mask;                                             \
    size_t step = 0;                                                           \
    uint8_t h2 = HT__H2(h);                                                 \
    for (;;) {                                                                 \
      ht__mask_t hm;                                                        \
      HT__PREFETCH_NTA(&m->slots[pos]);                                     \
      hm = ht__match_h2(m->ctrl + pos, h2);                                 \
      while (hm) {                                                             \
        size_t idx = (pos + (size_t)ht__mask_first(hm)) & mask;             \
        if (HT__LIKELY(name##__eq(&m->slots[idx].key, &key)))               \
          return idx;                                                          \
        hm = ht__mask_next(hm);                                             \
      }                                                                        \
      if (HT__LIKELY(ht__match_empty(m->ctrl + pos)))                    \
        return HT__NONE;                                                    \
      step += HT__G;                                                        \
      pos = (pos + step) & mask;                                               \
    }                                                                          \
  }                                                                            \
  HT__FN V *name##_get(const name *m, K key) {                       \
    size_t idx;                                                                \
    HT_ASSERT(m != nullptr);                                                \
    if (HT__UNLIKELY(m->len == 0))                                          \
      return nullptr;                                                          \
    idx = name##__find(m, key, name##__hash(&key, m->seed));                   \
    return idx == HT__NONE ? nullptr : &m->slots[idx].val;                  \
  }                                                                            \
  HT__FN V name##_get_or(const name *m, K key, V def) {              \
    V *p = name##_get(m, key);                                                 \
    return p ? *p : def;                                                       \
  }                                                                            \
  HT__FN int name##_has(const name *m, K key) {                      \
    return name##_get(m, key) != nullptr;                                      \
  }                                                                            \
  HT__FN size_t name##__upsert_idx(name *m, K key, int *inserted) {  \
    uint64_t h;                                                                \
    uint8_t h2;                                                                \
    size_t mask, pos, step = 0, first_free = HT__NONE;                      \
    if (HT__UNLIKELY(m->cap == 0)) {                                        \
      if (name##__rehash(m, HT__MINCAP) != HT_OK)                        \
        return HT__NONE;                                                    \
    }                                                                          \
    h = name##__hash(&key, m->seed);                                           \
    h2 = HT__H2(h);                                                         \
    mask = m->cap - 1u;                                                        \
    pos = (size_t)h & mask;                                                    \
    for (;;) {                                                                 \
      ht__mask_t hm;                                                        \
      ht__mask_t em;                                                        \
      HT__PREFETCH(&m->slots[pos]);                                         \
      hm = ht__match_h2(m->ctrl + pos, h2);                                 \
      while (hm) {                                                             \
        size_t idx = (pos + (size_t)ht__mask_first(hm)) & mask;             \
        if (HT__LIKELY(name##__eq(&m->slots[idx].key, &key))) {             \
          *inserted = 0;                                                       \
          return idx;                                                          \
        }                                                                      \
        hm = ht__mask_next(hm);                                             \
      }                                                                        \
      em = ht__match_empty(m->ctrl + pos);                                  \
      if (first_free == HT__NONE) {                                         \
        ht__mask_t dm = ht__match_empty_or_deleted(m->ctrl + pos);       \
        if (dm)                                                                \
          first_free = (pos + (size_t)ht__mask_first(dm)) & mask;           \
      }                                                                        \
      if (HT__LIKELY(em))                                                   \
        break;                                                                 \
      step += HT__G;                                                        \
      pos = (pos + step) & mask;                                               \
    }                                                                          \
    if (m->ctrl[first_free] == HT__EMPTY) {                                 \
      if (HT__UNLIKELY(m->growth_left == 0)) {                              \
        size_t ncap = ht__next_cap(m->cap, m->len);                         \
        if (!ncap || name##__rehash(m, ncap) != HT_OK)                      \
          return HT__NONE;                                                  \
        first_free = ht__find_empty(m->ctrl, m->cap, h);                    \
      }                                                                        \
      m->growth_left--;                                                        \
    }                                                                          \
    ht__set_ctrl(m->ctrl, m->cap, first_free, h2);                          \
    m->slots[first_free].key = key;                                            \
    m->len++;                                                                  \
    m->mods++;                                                                 \
    *inserted = 1;                                                             \
    return first_free;                                                         \
  }                                                                            \
  HT__FN int name##_put(name *m, K key, V val) {                     \
    int ins = 0;                                                               \
    size_t idx;                                                                \
    HT_ASSERT(m != nullptr);                                                \
    idx = name##__upsert_idx(m, key, &ins);                                    \
    if (HT__UNLIKELY(idx == HT__NONE))                                   \
      return HT_ENOMEM;                                                     \
    m->slots[idx].val = val;                                                   \
    return ins;                                                                \
  }                                                                            \
  HT__FN V *name##_upsert(name *m, K key, int *inserted) {           \
    int ins = 0;                                                               \
    size_t idx;                                                                \
    HT_ASSERT(m != nullptr);                                                \
    idx = name##__upsert_idx(m, key, &ins);                                    \
    if (inserted)                                                              \
      *inserted = ins;                                                         \
    if (HT__UNLIKELY(idx == HT__NONE))                                   \
      return nullptr;                                                          \
    if (ins)                                                                   \
      memset(&m->slots[idx].val, 0, sizeof(V));                                \
    return &m->slots[idx].val;                                                 \
  }                                                                            \
  HT__FN int name##_del(name *m, K key, V *out) {                    \
    size_t idx;                                                                \
    HT_ASSERT(m != nullptr);                                                \
    if (HT__UNLIKELY(m->len == 0))                                          \
      return 0;                                                                \
    idx = name##__find(m, key, name##__hash(&key, m->seed));                   \
    if (idx == HT__NONE)                                                    \
      return 0;                                                                \
    if (out)                                                                   \
      *out = m->slots[idx].val;                                                \
    ht__del_slot(m->ctrl, m->cap, idx, &m->growth_left);                    \
    m->len--;                                                                  \
    m->mods++;                                                                 \
    return 1;                                                                  \
  }                                                                            \
  HT__FN int name##_next(const name *m, ht_iter *it, K *k,        \
                                   V **v) {                                    \
    size_t pos;                                                                \
    HT_ASSERT(m != nullptr && it != nullptr);                               \
    if (!ht__next_slot(m->ctrl, m->cap, m->len, m->mods, it, &pos))         \
      return 0;                                                                \
    if (k)                                                                     \
      *k = m->slots[pos].key;                                                  \
    if (v)                                                                     \
      *v = &m->slots[pos].val;                                                 \
    return 1;                                                                  \
  }                                                                            \
  HT__FN void name##_iter_del(name *m, ht_iter *it) {             \
    HT_ASSERT(m != nullptr && it != nullptr);                               \
    ht__iter_del_slot(m->ctrl, m->cap, &m->len, &m->growth_left, &m->mods,  \
                         it);                                                  \
  }

#define HT__DEFINE_SET_IMPL(name, K, HASH_EXPR, EQ_EXPR)                    \
  typedef K name##__key;                                                       \
  typedef struct name {                                                        \
    uint8_t *ctrl;                                                             \
    K *slots;                                                                  \
    size_t cap, len, growth_left;                                              \
    uint64_t seed;                                                             \
    uint32_t mods, flags;                                                      \
  } name;                                                                      \
  HT__FN uint64_t name##__hash(const name##__key *ht__k,                 \
                                  uint64_t ht__s) {                         \
    return HASH_EXPR;                                                          \
  }                                                                            \
  HT__FN int name##__eq(const name##__key *ht__a,                        \
                           const name##__key *ht__b) {                      \
    return EQ_EXPR;                                                            \
  }                                                                            \
  HT__FN void name##_init(name *s) {                                 \
    HT_ASSERT(s != nullptr);                                                \
    memset(s, 0, sizeof *s);                                                   \
    s->seed = ht__auto_seed(s);                                             \
    s->flags = HT__SEEDED;                                                  \
  }                                                                            \
  HT__FN void name##_free(name *s) {                                 \
    if (!s)                                                                    \
      return;                                                                  \
    if (s->slots)                                                              \
      HT_FREE(s->slots);                                                    \
    s->ctrl = nullptr;                                                         \
    s->slots = nullptr;                                                        \
    s->cap = 0;                                                                \
    s->len = 0;                                                                \
    s->growth_left = 0;                                                        \
    s->mods++;                                                                 \
  }                                                                            \
  HT__FN void name##_clear(name *s) {                                \
    HT_ASSERT(s != nullptr);                                                \
    if (s->cap) {                                                              \
      memset(s->ctrl, (int)HT__EMPTY, s->cap + (size_t)(HT__G - 1u));    \
      s->growth_left = s->cap - s->cap / 8u;                                   \
    } else {                                                                   \
      s->growth_left = 0;                                                      \
    }                                                                          \
    s->len = 0;                                                                \
    s->mods++;                                                                 \
  }                                                                            \
  HT__FN void name##_seed(name *s, uint64_t seed) {                  \
    HT_ASSERT(s != nullptr);                                                \
    HT_ASSERT(s->len == 0 && "set the seed while the table is empty");      \
    if (s->len == 0) {                                                         \
      s->seed = seed;                                                          \
      s->flags |= HT__SEEDED;                                               \
    }                                                                          \
  }                                                                            \
  HT__FN size_t name##_len(const name *s) { return s->len; }         \
  HT__FN size_t name##_cap(const name *s) { return s->cap; }         \
  HT__FN int name##_empty(const name *s) { return s->len == 0; }     \
  HT__FN int name##__rehash(name *s, size_t ncap) {                  \
    uint8_t *nctrl;                                                            \
    void *nraw;                                                                \
    K *nslots;                                                                 \
    size_t i;                                                                  \
    if (ht__alloc_table(ncap, sizeof(K), &nctrl, &nraw) != HT_OK)        \
      return HT_ENOMEM;                                                     \
    nslots = (K *)nraw;                                                        \
    if (!(s->flags & HT__SEEDED)) {                                         \
      s->seed = ht__auto_seed(s);                                           \
      s->flags |= HT__SEEDED;                                               \
    }                                                                          \
    for (i = 0; i < s->cap; i++) {                                             \
      if (HT__IS_FULL(s->ctrl[i])) {                                        \
        uint64_t h = name##__hash(&s->slots[i], s->seed);                      \
        size_t dst = ht__find_empty(nctrl, ncap, h);                        \
        ht__set_ctrl(nctrl, ncap, dst, HT__H2(h));                       \
        nslots[dst] = s->slots[i];                                             \
      }                                                                        \
    }                                                                          \
    if (s->slots)                                                              \
      HT_FREE(s->slots);                                                    \
    s->ctrl = nctrl;                                                           \
    s->slots = nslots;                                                         \
    s->cap = ncap;                                                             \
    s->growth_left = (ncap - ncap / 8u) - s->len;                              \
    s->mods++;                                                                 \
    return HT_OK;                                                           \
  }                                                                            \
  HT__FN int name##_reserve(name *s, size_t n) {                     \
    size_t ncap = 0;                                                           \
    HT_ASSERT(s != nullptr);                                                \
    if (ht__reserve_cap(s->cap, s->len, s->growth_left, n, &ncap) !=        \
        HT_OK)                                                              \
      return HT_ENOMEM;                                                     \
    return ncap ? name##__rehash(s, ncap) : HT_OK;                          \
  }                                                                            \
  HT__FN size_t name##__find(const name *s, K key, uint64_t h) {     \
    size_t mask = s->cap - 1u;                                                 \
    size_t pos = (size_t)h & mask;                                             \
    size_t step = 0;                                                           \
    uint8_t h2 = HT__H2(h);                                                 \
    for (;;) {                                                                 \
      ht__mask_t hm;                                                        \
      HT__PREFETCH_NTA(&s->slots[pos]);                                     \
      hm = ht__match_h2(s->ctrl + pos, h2);                                 \
      while (hm) {                                                             \
        size_t idx = (pos + (size_t)ht__mask_first(hm)) & mask;             \
        if (HT__LIKELY(name##__eq(&s->slots[idx], &key)))                   \
          return idx;                                                          \
        hm = ht__mask_next(hm);                                             \
      }                                                                        \
      if (HT__LIKELY(ht__match_empty(s->ctrl + pos)))                    \
        return HT__NONE;                                                    \
      step += HT__G;                                                        \
      pos = (pos + step) & mask;                                               \
    }                                                                          \
  }                                                                            \
  HT__FN int name##_has(const name *s, K key) {                             \
    HT_ASSERT(s != nullptr);                                                \
    if (HT__UNLIKELY(s->len == 0))                                          \
      return 0;                                                                \
    return name##__find(s, key, name##__hash(&key, s->seed)) != HT__NONE;   \
  }                                                                            \
  HT__FN int name##_add(name *s, K key) {                                   \
    uint64_t h;                                                                \
    uint8_t h2;                                                                \
    size_t mask, pos, step = 0, first_free = HT__NONE;                      \
    HT_ASSERT(s != nullptr);                                                \
    if (HT__UNLIKELY(s->cap == 0)) {                                        \
      if (name##__rehash(s, HT__MINCAP) != HT_OK)                        \
        return HT_ENOMEM;                                                   \
    }                                                                          \
    h = name##__hash(&key, s->seed);                                           \
    h2 = HT__H2(h);                                                         \
    mask = s->cap - 1u;                                                        \
    pos = (size_t)h & mask;                                                    \
    for (;;) {                                                                 \
      ht__mask_t hm;                                                        \
      ht__mask_t em;                                                        \
      HT__PREFETCH(&s->slots[pos]);                                         \
      hm = ht__match_h2(s->ctrl + pos, h2);                                 \
      while (hm) {                                                             \
        size_t idx = (pos + (size_t)ht__mask_first(hm)) & mask;             \
        if (HT__LIKELY(name##__eq(&s->slots[idx], &key)))                   \
          return 0;                                                            \
        hm = ht__mask_next(hm);                                             \
      }                                                                        \
      em = ht__match_empty(s->ctrl + pos);                                  \
      if (first_free == HT__NONE) {                                         \
        ht__mask_t dm = ht__match_empty_or_deleted(s->ctrl + pos);       \
        if (dm)                                                                \
          first_free = (pos + (size_t)ht__mask_first(dm)) & mask;           \
      }                                                                        \
      if (HT__LIKELY(em))                                                   \
        break;                                                                 \
      step += HT__G;                                                        \
      pos = (pos + step) & mask;                                               \
    }                                                                          \
    if (s->ctrl[first_free] == HT__EMPTY) {                                 \
      if (HT__UNLIKELY(s->growth_left == 0)) {                              \
        size_t ncap = ht__next_cap(s->cap, s->len);                         \
        if (!ncap || name##__rehash(s, ncap) != HT_OK)                      \
          return HT_ENOMEM;                                                 \
        first_free = ht__find_empty(s->ctrl, s->cap, h);                    \
      }                                                                        \
      s->growth_left--;                                                        \
    }                                                                          \
    ht__set_ctrl(s->ctrl, s->cap, first_free, h2);                          \
    s->slots[first_free] = key;                                                \
    s->len++;                                                                  \
    s->mods++;                                                                 \
    return 1;                                                                  \
  }                                                                            \
  HT__FN int name##_del(name *s, K key) {                            \
    size_t idx;                                                                \
    HT_ASSERT(s != nullptr);                                                \
    if (HT__UNLIKELY(s->len == 0))                                          \
      return 0;                                                                \
    idx = name##__find(s, key, name##__hash(&key, s->seed));                   \
    if (idx == HT__NONE)                                                    \
      return 0;                                                                \
    ht__del_slot(s->ctrl, s->cap, idx, &s->growth_left);                    \
    s->len--;                                                                  \
    s->mods++;                                                                 \
    return 1;                                                                  \
  }                                                                            \
  HT__FN int name##_next(const name *s, ht_iter *it, K *k) {      \
    size_t pos;                                                                \
    HT_ASSERT(s != nullptr && it != nullptr);                               \
    if (!ht__next_slot(s->ctrl, s->cap, s->len, s->mods, it, &pos))         \
      return 0;                                                                \
    if (k)                                                                     \
      *k = s->slots[pos];                                                      \
    return 1;                                                                  \
  }                                                                            \
  HT__FN void name##_iter_del(name *s, ht_iter *it) {             \
    HT_ASSERT(s != nullptr && it != nullptr);                               \
    ht__iter_del_slot(s->ctrl, s->cap, &s->len, &s->growth_left, &s->mods,  \
                         it);                                                  \
  }

/* Typed maps: keys hashed and compared by raw bytes. */
#define HT_DEFINE(name, K, V)                                               \
  HT__DEFINE_MAP_IMPL(name, K, V,                                           \
                         ht__hash_fixed(ht__k, sizeof(K), ht__s),     \
                         ht__eq_fixed(ht__a, ht__b, sizeof(K)))

/* Typed maps: NUL-terminated string keys (const char *), compared by content. */
#define HT_DEFINE_STR(name, V)                                              \
  HT__DEFINE_MAP_IMPL(                                                      \
      name, const char *, V,                                                   \
      ht_hash_str(ht__k, sizeof(const char *), ht__s),                \
      ht_eq_str(ht__a, ht__b, sizeof(const char *)))

/* Typed maps: custom hash/eq.
   hashfn: uint64_t (const K *, uint64_t seed)
   eqfn:   int (const K *, const K *) */
#define HT_DEFINE_EX(name, K, V, hashfn, eqfn)                              \
  HT__DEFINE_MAP_IMPL(name, K, V,                                           \
                         ht__mix_custom(hashfn(ht__k, ht__s)),        \
                         eqfn(ht__a, ht__b))

/* Typed sets: keys hashed and compared by raw bytes. */
#define HT_DEFINE_SET(name, K)                                              \
  HT__DEFINE_SET_IMPL(name, K,                                              \
                         ht__hash_fixed(ht__k, sizeof(K), ht__s),     \
                         ht__eq_fixed(ht__a, ht__b, sizeof(K)))

/* Typed sets: NUL-terminated string keys (const char *), compared by content. */
#define HT_DEFINE_STR_SET(name)                                             \
  HT__DEFINE_SET_IMPL(                                                      \
      name, const char *,                                                      \
      ht_hash_str(ht__k, sizeof(const char *), ht__s),                \
      ht_eq_str(ht__a, ht__b, sizeof(const char *)))

/* Typed sets: custom hash/eq.
   hashfn: uint64_t (const K *, uint64_t seed)
   eqfn:   int (const K *, const K *) */
#define HT_DEFINE_SET_EX(name, K, hashfn, eqfn)                             \
  HT__DEFINE_SET_IMPL(name, K,                                              \
                         ht__mix_custom(hashfn(ht__k, ht__s)),        \
                         eqfn(ht__a, ht__b))

/* Iterate map entries. Supports break and continue. Pass nullptr for key_ptr or
   val_ptr if unused. Modifying the map during iteration (other than via
   Name_iter_del with a manual loop) triggers HT_ASSERT. */
#define HT_FOREACH(name, map_ptr, key_ptr, val_ptr)                         \
  for (ht_iter HT__CAT(ht__it_, __LINE__) = {};                   \
       name##_next((map_ptr), &HT__CAT(ht__it_, __LINE__), (key_ptr),    \
                   (val_ptr));)

/* Iterate set keys. Supports break and continue. Pass nullptr for key_ptr if
   unused. */
#define HT_SET_FOREACH(name, set_ptr, key_ptr)                              \
  for (ht_iter HT__CAT(ht__it_, __LINE__) = {};                   \
       name##_next((set_ptr), &HT__CAT(ht__it_, __LINE__), (key_ptr));)

#endif /* HT_H */

/* =================================================== GENERIC IMPLEMENTATION */
#ifdef HT_IMPLEMENTATION
#ifndef HT_IMPLEMENTATION_DONE
#define HT_IMPLEMENTATION_DONE

#define HT__SLOT(t, i) ((t)->slots + (size_t)(i) * (t)->slot_size)

/* Largest power of two (<= 16) dividing size: upper bound on alignment. */
static size_t ht__align(size_t size) {
  size_t a = 1;
  if (size == 0)
    return 1;
  while (a < 16 && size % (a * 2) == 0)
    a *= 2;
  return a;
}

static inline uint64_t ht__hash(const ht *t, const void *key) {
  if (t->hash)
    return ht__mix_custom(t->hash(key, t->key_size, t->seed));
  return ht__hash_fixed(key, t->key_size, t->seed);
}

static inline int ht__eq(const ht *t, const void *a, const void *b) {
  if (t->eq)
    return t->eq(a, b, t->key_size);
  return ht__eq_fixed(a, b, t->key_size);
}

static int ht__owns(const ht *t, const void *p) {
  uintptr_t a = (uintptr_t)p, lo = (uintptr_t)t->slots;
  return t->slots != nullptr && a >= lo && a < lo + t->cap * t->slot_size;
}

static size_t ht__find(const ht *t, const void *key, uint64_t h) {
  size_t mask, pos, step = 0;
  uint8_t h2;
  if (HT__UNLIKELY(t->len == 0))
    return HT__NONE;
  mask = t->cap - 1u;
  pos = (size_t)h & mask;
  h2 = HT__H2(h);
  for (;;) {
    ht__mask_t hm;
    HT__PREFETCH_NTA(HT__SLOT(t, pos));
    hm = ht__match_h2(t->ctrl + pos, h2);
    while (hm) {
      size_t idx = (pos + (size_t)ht__mask_first(hm)) & mask;
      if (HT__LIKELY(ht__eq(t, key, HT__SLOT(t, idx))))
        return idx;
      hm = ht__mask_next(hm);
    }
    if (HT__LIKELY(ht__match_empty(t->ctrl + pos)))
      return HT__NONE;
    step += HT__G;
    pos = (pos + step) & mask;
  }
}

static int ht__rehash(ht *t, size_t ncap) {
  uint8_t *nctrl;
  void *nraw;
  unsigned char *nslots;
  size_t i, ss = t->slot_size;
  if (ht__alloc_table(ncap, ss, &nctrl, &nraw) != HT_OK)
    return HT_ENOMEM;
  nslots = (unsigned char *)nraw;
  if (!(t->flags & HT__SEEDED)) {
    t->seed = ht__auto_seed(t);
    t->flags |= HT__SEEDED;
  }
  for (i = 0; i < t->cap; i++) {
    if (HT__IS_FULL(t->ctrl[i])) {
      unsigned char *old_slot = HT__SLOT(t, i);
      uint64_t h = ht__hash(t, old_slot);
      size_t dst = ht__find_empty(nctrl, ncap, h);
      ht__set_ctrl(nctrl, ncap, dst, HT__H2(h));
      memcpy(nslots + dst * ss, old_slot, ss);
    }
  }
  if (t->slots)
    HT_FREE(t->slots);
  t->ctrl = nctrl;
  t->slots = nslots;
  t->cap = ncap;
  t->max_len = ncap - ncap / 8u;
  t->growth_left = t->max_len - t->len;
  t->mods++;
  return HT_OK;
}

HT_API int ht_init(ht *t, size_t key_size, size_t val_size,
                         ht_hash_fn hash, ht_eq_fn eq) {
  size_t ka, va, al, off, ss;
  HT_ASSERT(t != nullptr);
  memset(t, 0, sizeof *t);
  HT_ASSERT(key_size != 0);
  if (key_size == 0)
    return HT_EINVAL;
  if (key_size > SIZE_MAX / 4u || val_size > SIZE_MAX / 4u)
    return HT_EINVAL;
  ka = ht__align(key_size);
  va = ht__align(val_size);
  al = ka > va ? ka : va;
  off = (key_size + va - 1u) & ~(va - 1u);
  ss = (off + val_size + al - 1u) & ~(al - 1u);
  t->key_size = key_size;
  t->val_size = val_size;
  t->val_off = off;
  t->slot_size = ss;
  t->hash = hash;
  t->eq = eq;
  t->seed = ht__auto_seed(t);
  t->flags = HT__SEEDED;
  return HT_OK;
}

HT_API void ht_free(ht *t) {
  if (!t)
    return;
  if (t->slots)
    HT_FREE(t->slots);
  t->ctrl = nullptr;
  t->slots = nullptr;
  t->cap = 0;
  t->len = 0;
  t->max_len = 0;
  t->growth_left = 0;
  t->mods++;
}

HT_API void ht_seed(ht *t, uint64_t seed) {
  HT_ASSERT(t != nullptr);
  HT_ASSERT(t->len == 0 && "set the seed while the table is empty");
  if (t->len == 0) {
    t->seed = seed;
    t->flags |= HT__SEEDED;
  }
}

HT_API void ht_clear(ht *t) {
  HT_ASSERT(t != nullptr);
  if (t->cap) {
    memset(t->ctrl, (int)HT__EMPTY, t->cap + (size_t)(HT__G - 1u));
    t->growth_left = t->max_len;
  } else {
    t->growth_left = 0;
  }
  t->len = 0;
  t->mods++;
}

HT_API int ht_reserve(ht *t, size_t n) {
  size_t ncap = 0;
  HT_ASSERT(t != nullptr && t->key_size != 0);
  if (ht__reserve_cap(t->cap, t->len, t->growth_left, n, &ncap) != HT_OK)
    return HT_ENOMEM;
  return ncap ? ht__rehash(t, ncap) : HT_OK;
}

HT_API void *ht_get(const ht *t, const void *key) {
  size_t pos;
  HT_ASSERT(t && key && t->key_size);
  if (HT__UNLIKELY(t->len == 0))
    return nullptr;
  pos = ht__find(t, key, ht__hash(t, key));
  return pos == HT__NONE ? nullptr : HT__SLOT(t, pos) + t->val_off;
}

HT_API void *ht_upsert(ht *t, const void *key, int *inserted) {
  uint64_t h;
  uint8_t h2;
  size_t mask, pos, step = 0, first_free = HT__NONE;
  void *keycopy = nullptr;
  unsigned char *dst_slot;
  HT_ASSERT(t && key && t->key_size);
  if (inserted)
    *inserted = 0;
  if (HT__UNLIKELY(t->cap == 0)) {
    if (ht__rehash(t, HT__MINCAP) != HT_OK)
      return nullptr;
  }
  h = ht__hash(t, key);
  h2 = HT__H2(h);
  mask = t->cap - 1u;
  pos = (size_t)h & mask;
  for (;;) {
    ht__mask_t hm, em;
    HT__PREFETCH(HT__SLOT(t, pos));
    hm = ht__match_h2(t->ctrl + pos, h2);
    while (hm) {
      size_t idx = (pos + (size_t)ht__mask_first(hm)) & mask;
      if (HT__LIKELY(ht__eq(t, key, HT__SLOT(t, idx))))
        return HT__SLOT(t, idx) + t->val_off;
      hm = ht__mask_next(hm);
    }
    em = ht__match_empty(t->ctrl + pos);
    if (first_free == HT__NONE) {
      ht__mask_t dm = ht__match_empty_or_deleted(t->ctrl + pos);
      if (dm)
        first_free = (pos + (size_t)ht__mask_first(dm)) & mask;
    }
    if (HT__LIKELY(em))
      break;
    step += HT__G;
    pos = (pos + step) & mask;
  }
  if (t->ctrl[first_free] == HT__EMPTY) {
    if (HT__UNLIKELY(t->growth_left == 0)) {
      size_t ncap = ht__next_cap(t->cap, t->len);
      if (!ncap)
        return nullptr;
      if (ht__owns(t, key)) {
        keycopy = HT_MALLOC(t->key_size);
        if (!keycopy)
          return nullptr;
        memcpy(keycopy, key, t->key_size);
        key = keycopy;
      }
      if (ht__rehash(t, ncap) != HT_OK) {
        HT_FREE(keycopy);
        return nullptr;
      }
      first_free = ht__find_empty(t->ctrl, t->cap, h);
    }
    t->growth_left--;
  }
  dst_slot = HT__SLOT(t, first_free);
  memmove(dst_slot, key, t->key_size);
  memset(dst_slot + t->key_size, 0, t->slot_size - t->key_size);
  HT_FREE(keycopy);
  ht__set_ctrl(t->ctrl, t->cap, first_free, h2);
  t->len++;
  t->mods++;
  if (inserted)
    *inserted = 1;
  return dst_slot + t->val_off;
}

HT_API int ht_put(ht *t, const void *key, const void *val) {
  int ins;
  void *dst, *valcopy = nullptr;
  HT_ASSERT(t && (val || t->val_size == 0));
  if (t->val_size && ht__owns(t, val)) {
    valcopy = HT_MALLOC(t->val_size);
    if (!valcopy)
      return HT_ENOMEM;
    memcpy(valcopy, val, t->val_size);
    val = valcopy;
  }
  dst = ht_upsert(t, key, &ins);
  if (dst && t->val_size)
    memmove(dst, val, t->val_size);
  HT_FREE(valcopy);
  return dst ? ins : HT_ENOMEM;
}

HT_API int ht_del(ht *t, const void *key, void *val_out) {
  size_t pos;
  HT_ASSERT(t && key && t->key_size);
  if (HT__UNLIKELY(t->len == 0))
    return 0;
  pos = ht__find(t, key, ht__hash(t, key));
  if (pos == HT__NONE)
    return 0;
  if (val_out && t->val_size)
    memmove(val_out, HT__SLOT(t, pos) + t->val_off, t->val_size);
  ht__del_slot(t->ctrl, t->cap, pos, &t->growth_left);
  t->len--;
  t->mods++;
  return 1;
}

HT_API int ht_next(const ht *t, ht_iter *it, void **key,
                         void **val) {
  size_t pos;
  unsigned char *s;
  HT_ASSERT(t && it);
  if (!ht__next_slot(t->ctrl, t->cap, t->len, t->mods, it, &pos))
    return 0;
  s = HT__SLOT(t, pos);
  if (key)
    *key = s;
  if (val)
    *val = s + t->val_off;
  return 1;
}

HT_API void ht_iter_del(ht *t, ht_iter *it) {
  HT_ASSERT(t && it);
  ht__iter_del_slot(t->ctrl, t->cap, &t->len, &t->growth_left, &t->mods, it);
}

#endif /* HT_IMPLEMENTATION_DONE */
#endif /* HT_IMPLEMENTATION */
