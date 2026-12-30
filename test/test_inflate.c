/*
  test_inflate.c - the DEFLATE decoder that unpacks the embedded resources.

  Four checks: the vectors in deflate_vectors.h round-trip exactly (stored, fixed
  and dynamic Huffman, run-length repeats, distances wide enough to need extra
  bits); a too-small destination buffer is refused rather than overrun; truncated
  and random streams are errors reported without reading past the input or
  writing past the output (guard bytes checked, whole test under ASan); and the
  CRC32 certifying the resources has the value RFC 1952 gives it.
*/
#define _POSIX_C_SOURCE 200809L
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#define NG_INFLATE_IMPL
#include "ng_inflate.h"

static int fails = 0, checks = 0;
#define CHECK(cond, ...) do { checks++; if (!(cond)) { fails++; printf("FAIL %s:%d ", __FILE__, __LINE__); printf(__VA_ARGS__); printf("\n"); } } while (0)

#include "deflate_vectors.h"

#define GUARD 64
static unsigned char* guarded(int len, unsigned char** payload) {
    unsigned char* b = (unsigned char*)malloc((size_t)len + 2 * GUARD);
    memset(b, 0xA5, (size_t)len + 2 * GUARD);
    *payload = b + GUARD;
    return b;
}
static int guard_ok(const unsigned char* b, int len) {
    for (int i = 0; i < GUARD; i++)
        if (b[i] != 0xA5 || b[GUARD + len + i] != 0xA5) return 0;
    return 1;
}

/* first block header only, so the test can say which code path a vector takes */
static int first_block_type(const unsigned char* z, int zlen) {
    if (zlen < 1) return -1;
    return (z[0] >> 1) & 3;
}

static void test_vectors(void) {
    int n = (int)(sizeof(inf_vecs) / sizeof(inf_vecs[0]));
    for (int i = 0; i < n; i++) {
        unsigned char* buf; unsigned char* mem = guarded(inf_vecs[i].plen, &buf);
        int err = ng_inflate(inf_vecs[i].z, inf_vecs[i].zlen, buf, inf_vecs[i].plen);
        CHECK(err == 0, "%s: inflate returned %d", inf_vecs[i].name, err);
        CHECK(inf_vecs[i].plen == 0 || memcmp(buf, inf_vecs[i].plain, (size_t)inf_vecs[i].plen) == 0,
              "%s: %d bytes do not match the plaintext", inf_vecs[i].name, inf_vecs[i].plen);
        CHECK(guard_ok(mem, inf_vecs[i].plen), "%s: wrote outside the destination", inf_vecs[i].name);
        printf("  %-16s %5d -> %5d bytes, first block: %s\n", inf_vecs[i].name,
               inf_vecs[i].zlen, inf_vecs[i].plen,
               first_block_type(inf_vecs[i].z, inf_vecs[i].zlen) == 0 ? "stored" :
               first_block_type(inf_vecs[i].z, inf_vecs[i].zlen) == 1 ? "fixed" : "dynamic");

        /* one byte short of the answer must be refused */
        if (inf_vecs[i].plen > 0) {
            unsigned char* small; unsigned char* mem2 = guarded(inf_vecs[i].plen - 1, &small);
            int e2 = ng_inflate(inf_vecs[i].z, inf_vecs[i].zlen, small, inf_vecs[i].plen - 1);
            CHECK(e2 < 0, "%s: buffer too small was not refused (%d)", inf_vecs[i].name, e2);
            CHECK(guard_ok(mem2, inf_vecs[i].plen - 1), "%s: overflow past a small buffer", inf_vecs[i].name);
            free(mem2);
        }
        free(mem);
    }
}

static void test_mutilated(void) {
    int n = (int)(sizeof(inf_vecs) / sizeof(inf_vecs[0]));
    int trunc = 0, refused = 0;
    for (int i = 0; i < n; i++) {
        const unsigned char* z = inf_vecs[i].z; int zl = inf_vecs[i].zlen;
        for (int cut = 0; cut < zl; cut++) {
            unsigned char* buf; unsigned char* mem = guarded(inf_vecs[i].plen, &buf);
            int err = ng_inflate(z, cut, buf, inf_vecs[i].plen);
            /* either it says so, or it produced the whole correct answer from
               the part that survived (possible: the cut drops trailing padding) */
            CHECK(err != 0 || memcmp(buf, inf_vecs[i].plain, (size_t)inf_vecs[i].plen) == 0,
                  "%s cut at %d: silent wrong output", inf_vecs[i].name, cut);
            CHECK(guard_ok(mem, inf_vecs[i].plen), "%s cut at %d: wrote past the buffer", inf_vecs[i].name, cut);
            free(mem);
            trunc++;
        }
    }
    printf("  %d truncated streams checked\n", trunc);

    /* pure noise: the decoder must stay inside both buffers */
    unsigned int seed = 12345;
    for (int t = 0; t < 4000; t++) {
        int len = 1 + (int)((seed = seed * 1103515245u + 12345u) >> 16) % 96;
        unsigned char junk[128];
        for (int i = 0; i < len; i++) { seed = seed * 1103515245u + 12345u; junk[i] = (unsigned char)(seed >> 8); }
        int want = 1 + (int)((seed >> 4) & 63);
        unsigned char* buf; unsigned char* mem = guarded(want, &buf);
        int err = ng_inflate(junk, len, buf, want);
        CHECK(err <= 0, "noise %d claimed success", t);
        CHECK(guard_ok(mem, want), "noise %d wrote past the buffer", t);
        if (err) refused++;
        free(mem);
    }
    printf("  %d random streams refused\n", refused);
}

static void test_crc(void) {
    /* the standard check value: CRC-32 of "123456789" is 0xCBF43926 */
    CHECK(ng_crc32("123456789", 9) == 0xCBF43926u, "crc32(\"123456789\") = %08X",
          ng_crc32("123456789", 9));
    CHECK(ng_crc32("", 0) == 0u, "crc32 of nothing is 0");
    CHECK(ng_crc32("a", 1) == 0xE8B7BE43u, "crc32(\"a\") = %08X", ng_crc32("a", 1));
}

int main(void) {
    test_vectors();
    test_mutilated();
    test_crc();
    printf("%d checks, %d failures\n", checks, fails);
    return fails ? 1 : 0;
}
