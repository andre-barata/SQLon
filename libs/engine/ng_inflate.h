/*
  ng_inflate.h - a small raw DEFLATE (RFC 1951) decoder for the embedded resources.

  The resources in ng_res_data.h are stored deflated by tools/bin2c.py; this is the
  only decoder in the program, deliberately allocation-free: the caller hands over
  the source range and an exactly-sized destination, and the decoder refuses to run
  off either end. It handles all three block types (stored, fixed and dynamic
  Huffman), so it reads anything zlib emits raw; no zlib/gzip wrappers - the
  resource table keeps the stream length and plaintext CRC, so a truncated or
  corrupt resource is reported at startup instead of drawn.

  Single header: define NG_INFLATE_IMPL in exactly one translation unit.
  License: zlib/libpng. (c) 2026 André Barata.
*/
#ifndef NG_INFLATE_H
#define NG_INFLATE_H

/* 0 = ok. negative = malformed stream or output would not fit:
     -1 truncated input      -2 corrupt block header
     -3 corrupt Huffman table -4 invalid symbol / length-distance pair
     -5 output buffer too small
   dstLen must be the exact uncompressed size: inflate returns -5 if fewer bytes
   were produced (checked by the caller against the table) or more were needed. */
int ng_inflate(const unsigned char* src, int srcLen, unsigned char* dst, int dstLen);

/* the CRC-32 (ISO 3309 / zlib's, polynomial 0xEDB88320, init and final inverted)
   of a buffer: the resource table stores it next to every deflated resource so a
   corrupt stream is caught rather than handed to the font engine. No lookup
   table: a few hundred KB of fonts is nothing, and .rodata stays smaller. */
unsigned int ng_crc32(const void* data, int len);

#endif /* NG_INFLATE_H */

/* ---- impl ---- */
#ifdef NG_INFLATE_IMPL
#ifndef NG_INFLATE_IMPL_DONE
#define NG_INFLATE_IMPL_DONE

#define INF_MAXBITS 15

typedef struct { const unsigned char* p; int n, pos; unsigned int bits; int nbits; } inf_src;

/* make sure at least `need` bits are buffered (lsb first), 0 = ok */
static int inf_peek(inf_src* s, int need) {
    while (s->nbits < need) {
        if (s->pos >= s->n) return -1;
        s->bits |= (unsigned int)s->p[s->pos++] << s->nbits;
        s->nbits += 8;
    }
    return 0;
}

static int inf_take(inf_src* s, int need) {      /* consume `need` bits */
    unsigned int v = s->bits & ((1u << need) - 1u);
    s->bits >>= need;
    s->nbits -= need;
    return (int)v;
}

typedef struct { short count[INF_MAXBITS + 1]; short symbol[288]; } inf_huff;

/* canonical Huffman: counts per length, then the symbols in code order */
static int inf_build(inf_huff* h, const unsigned char* len, int n) {
    short offs[INF_MAXBITS + 2];
    for (int i = 0; i <= INF_MAXBITS; i++) h->count[i] = 0;
    for (int i = 0; i < n; i++) h->count[len[i]]++;
    if (h->count[0] == n) return 0;                 /* no codes at all (empty dist tree) */
    /* Over-subscribed lengths are not a code at all, so they are an error.
       Incomplete ones are legal here (zlib emits a partly filled code-length
       code all the time), so left > 0 is fine: a code that is really missing
       will fail to decode later. Zero-length symbols are unused, not codes, so
       they stay out of the Kraft sum. */
    int left = 1;
    for (int bitlen = 1; bitlen <= INF_MAXBITS; bitlen++) {
        left <<= 1;
        left -= h->count[bitlen];
        if (left < 0) return -3;
    }
    offs[1] = 0;
    for (int i = 1; i < INF_MAXBITS; i++) offs[i + 1] = offs[i] + h->count[i];
    if (offs[INF_MAXBITS] + h->count[INF_MAXBITS] > 288) return -3;
    for (int i = 0; i < n; i++) if (len[i]) h->symbol[offs[len[i]]++] = (short)i;
    return 0;
}

/* one code, bit by bit - no lookup table, these run a few million times at
   startup at most and the branches stay in cache. Deflate emits a code with its
   most significant bit first, so the running value is (code<<1)|bit and the
   canonical code of each length starts at (previous start + previous count)<<1. */
static int inf_decode(inf_src* s, const inf_huff* h, int* sym) {
    int code = 0, start = 0, index = 0;
    for (int len = 1; len <= INF_MAXBITS; len++) {
        if (inf_peek(s, 1)) return -1;
        code = (code << 1) | inf_take(s, 1);
        int cnt = h->count[len];
        if (code - start < cnt) { *sym = h->symbol[index + (code - start)]; return 0; }
        index += cnt;
        start = (start + cnt) << 1;
    }
    return -4;
}

static const short inf_lbase[29] = { 3,4,5,6,7,8,9,10,11,13,15,17,19,23,27,31,35,43,51,59,
                                     67,83,99,115,131,163,195,227,258 };
static const short inf_lext[29]  = { 0,0,0,0,0,0,0,0,1,1,1,1,2,2,2,2,3,3,3,3,4,4,4,4,5,5,5,5,0 };
static const short inf_dbase[30] = { 1,2,3,4,5,7,9,13,17,25,33,49,65,97,129,193,257,385,513,769,
                                     1025,1537,2049,3073,4097,6145,8193,12289,16385,24577 };
static const short inf_dext[30]  = { 0,0,0,0,1,1,2,2,3,3,4,4,5,5,6,6,7,7,8,8,9,9,10,10,11,11,12,12,13,13 };
static const unsigned char inf_clenOrder[19] = { 16,17,18,0,8,7,9,6,10,5,11,4,12,3,13,2,14,1,15 };

static int inf_block(inf_src* s, const inf_huff* lc, const inf_huff* dc,
                     unsigned char* dst, int* out, int dstLen) {
    for (;;) {
        if (inf_peek(s, 1)) return -1;
        int sym;
        if (inf_decode(s, lc, &sym)) return -4;
        if (sym < 256) {
            if (*out >= dstLen) return -5;
            dst[(*out)++] = (unsigned char)sym;
        } else if (sym == 256) {
            return 0;                                 /* end of block */
        } else {
            sym -= 257;
            if (sym >= 29) return -4;
            if (inf_peek(s, inf_lext[sym])) return -1;
            int len = inf_lbase[sym] + inf_take(s, inf_lext[sym]);
            if (inf_decode(s, dc, &sym)) return -4;
            if (sym >= 30) return -4;
            if (inf_peek(s, inf_dext[sym])) return -1;
            int dist = inf_dbase[sym] + inf_take(s, inf_dext[sym]);
            if (dist > *out) return -4;               /* distance before start of output */
            if (*out + len > dstLen) return -5;
            int from = *out - dist;
            for (int i = 0; i < len; i++) dst[(*out)++] = dst[from + i];
        }
    }
}

static int inf_stored(inf_src* s, unsigned char* dst, int* out, int dstLen) {
    s->bits >>= (s->nbits & 7);                        /* skip to a byte boundary */
    s->nbits -= (s->nbits & 7);
    if (inf_peek(s, 32)) return -1;
    int len = inf_take(s, 16), nlen = inf_take(s, 16);
    if ((len ^ 0xFFFF) != nlen) return -2;
    if (s->n - s->pos < len) return -1;
    if (*out + len > dstLen) return -5;
    for (int i = 0; i < len; i++) dst[(*out)++] = s->p[s->pos++];
    return 0;
}

/* fixed Huffman block: the tables RFC 1951 section 3.2.6 pins down */
static int inf_fixed(inf_src* s, unsigned char* dst, int* out, int dstLen) {
    unsigned char ll[288], dl[32];
    inf_huff lc, dc;
    for (int i = 0; i < 144; i++) ll[i] = 8;
    for (int i = 144; i < 256; i++) ll[i] = 9;
    for (int i = 256; i < 280; i++) ll[i] = 7;
    for (int i = 280; i < 288; i++) ll[i] = 8;
    for (int i = 0; i < 32; i++) dl[i] = 5;
    if (inf_build(&lc, ll, 288)) return -3;
    if (inf_build(&dc, dl, 30)) return -3;
    return inf_block(s, &lc, &dc, dst, out, dstLen);
}

static int inf_dynamic(inf_src* s, unsigned char* dst, int* out, int dstLen) {
    if (inf_peek(s, 14)) return -1;
    int nlen = inf_take(s, 5) + 257, ndist = inf_take(s, 5) + 1, nclen = inf_take(s, 4) + 4;
    if (nlen > 286 || ndist > 30) return -2;
    unsigned char clen[19];
    for (int i = 0; i < 19; i++) clen[i] = 0;
    for (int i = 0; i < nclen; i++) {
        if (inf_peek(s, 3)) return -1;
        clen[inf_clenOrder[i]] = (unsigned char)inf_take(s, 3);
    }
    inf_huff clh;
    if (inf_build(&clh, clen, 19)) return -3;

    unsigned char lengths[288 + 32];
    int i = 0;
    while (i < nlen + ndist) {
        int sym;
        if (inf_decode(s, &clh, &sym)) return -4;
        if (sym < 16) { lengths[i++] = (unsigned char)sym; }
        else {
            /* code 16 repeats the previous length; a stream that starts with it
               is broken, and reading lengths[-1] is how a broken one becomes a
               memory error */
            if (sym == 16 && i == 0) return -2;
            int base = (sym == 16) ? lengths[i - 1] : 0, rep;
            if (sym == 16) { if (inf_peek(s, 2)) return -1; rep = 3 + inf_take(s, 2); }
            else if (sym == 17) { if (inf_peek(s, 3)) return -1; rep = 3 + inf_take(s, 3); }
            else { if (inf_peek(s, 7)) return -1; rep = 11 + inf_take(s, 7); }
            if (i + rep > nlen + ndist) return -2;
            while (rep--) lengths[i++] = (unsigned char)base;
        }
    }
    inf_huff lc, dc;
    if (inf_build(&lc, lengths, nlen)) return -3;
    if (inf_build(&dc, lengths + nlen, ndist)) return -3;
    return inf_block(s, &lc, &dc, dst, out, dstLen);
}

int ng_inflate(const unsigned char* src, int srcLen, unsigned char* dst, int dstLen) {
    inf_src s;
    s.p = src; s.n = srcLen; s.pos = 0; s.bits = 0; s.nbits = 0;
    int out = 0;
    for (;;) {
        if (inf_peek(&s, 3)) return out == dstLen ? 0 : -5;
        int last = inf_take(&s, 1), type = inf_take(&s, 2);
        if (type > 2) return -2;
        int err = (type == 0) ? inf_stored(&s, dst, &out, dstLen)
                : (type == 1) ? inf_fixed(&s, dst, &out, dstLen)
                              : inf_dynamic(&s, dst, &out, dstLen);
        if (err) return err;
        if (last) break;
    }
    /* trailing garbage in the buffer is tolerated; the table's CRC is what says
       the plaintext is the one that was shipped */
    return out == dstLen ? 0 : -5;
}

unsigned int ng_crc32(const void* data, int len) {
    const unsigned char* p = (const unsigned char*)data;
    unsigned int crc = 0xFFFFFFFFu;
    for (int i = 0; i < len; i++) {
        crc ^= p[i];
        for (int b = 0; b < 8; b++)
            crc = (crc >> 1) ^ (0xEDB88320u & (unsigned int)(-(int)(crc & 1u)));
    }
    return crc ^ 0xFFFFFFFFu;
}

#endif /* NG_INFLATE_IMPL_DONE */
#endif /* NG_INFLATE_IMPL */
