// Locks and unlocks files: ChaCha20 with Poly1305, as in RFC 8439. Whoever changes a single bit of a locked
// file makes it unreadable.
//
// The key of a finished game has to be somewhere in that game, or it could not read its own files. So this
// keeps files from being opened, copied and changed with any usual tool, but not from someone who takes the
// program itself apart.
//
// `render/seal.h` and `ship/seal.h` are the same file, because a package cannot use C files of another one.
// A test compares them.
#ifndef SHONIT_SEAL_H
#define SHONIT_SEAL_H

#include <stdint.h>
#include <stddef.h>

#define SEAL_KEY 32
#define SEAL_TAG 16
#define SEAL_SALT 16

static inline uint32_t seal_get(const uint8_t *p) { return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24; }
static inline void seal_put(uint8_t *p, uint32_t v) { p[0] = (uint8_t)v, p[1] = (uint8_t)(v >> 8), p[2] = (uint8_t)(v >> 16), p[3] = (uint8_t)(v >> 24); }

static inline void seal_start(uint32_t s[16], const uint8_t key[32], uint32_t counter, const uint8_t nonce[12]) {
    s[0] = 0x61707865u, s[1] = 0x3320646eu, s[2] = 0x79622d32u, s[3] = 0x6b206574u;
    for (int i = 0; i < 8; i++) s[4 + i] = seal_get(key + i * 4);
    s[12] = counter;
    for (int i = 0; i < 3; i++) s[13 + i] = seal_get(nonce + i * 4);
}

// Eight blocks side by side, which the compiler turns into wide instructions.
#define SEAL_WIDE 8
static inline void seal_blocks(const uint32_t s[16], uint32_t x[16][SEAL_WIDE]) {
    for (int i = 0; i < 16; i++) for (int k = 0; k < SEAL_WIDE; k++) x[i][k] = s[i] + (i == 12 ? (uint32_t)k : 0);
#define SEAL_MIX(a, b, r) for (int k = 0; k < SEAL_WIDE; k++) { x[a][k] ^= x[b][k]; x[a][k] = x[a][k] << r | x[a][k] >> (32 - r); }
#define SEAL_ADD(a, b) for (int k = 0; k < SEAL_WIDE; k++) x[a][k] += x[b][k];
#define SEAL_QUARTER(a, b, c, d) SEAL_ADD(a, b) SEAL_MIX(d, a, 16) SEAL_ADD(c, d) SEAL_MIX(b, c, 12) SEAL_ADD(a, b) SEAL_MIX(d, a, 8) SEAL_ADD(c, d) SEAL_MIX(b, c, 7)
    for (int round = 0; round < 10; round++) {
        SEAL_QUARTER(0, 4, 8, 12) SEAL_QUARTER(1, 5, 9, 13) SEAL_QUARTER(2, 6, 10, 14) SEAL_QUARTER(3, 7, 11, 15)
        SEAL_QUARTER(0, 5, 10, 15) SEAL_QUARTER(1, 6, 11, 12) SEAL_QUARTER(2, 7, 8, 13) SEAL_QUARTER(3, 4, 9, 14)
    }
    for (int i = 0; i < 16; i++) for (int k = 0; k < SEAL_WIDE; k++) x[i][k] += s[i] + (i == 12 ? (uint32_t)k : 0);
#undef SEAL_QUARTER
#undef SEAL_ADD
#undef SEAL_MIX
}

// Turns plain into locked and back.
static inline void seal_stream(const uint8_t key[32], uint32_t counter, const uint8_t nonce[12], uint8_t *data, size_t size) {
    uint32_t s[16], x[16][SEAL_WIDE];
    seal_start(s, key, counter, nonce);
    while (size > 0) {
        uint8_t pad[64 * SEAL_WIDE];
        seal_blocks(s, x);
        for (int k = 0; k < SEAL_WIDE; k++) for (int i = 0; i < 16; i++) seal_put(pad + k * 64 + i * 4, x[i][k]);
        size_t n = size < sizeof pad ? size : sizeof pad;
        for (size_t i = 0; i < n; i++) data[i] ^= pad[i];
        data += n, size -= n;
        s[12] += SEAL_WIDE;
    }
}

typedef struct { uint64_t r0, r1, h0, h1, h2, pad0, pad1; uint8_t left[16]; size_t held; } SealSum;

// 64 by 64 bits, as two halves, without a type that some compilers lack.
static inline void seal_mul(uint64_t a, uint64_t b, uint64_t *lo, uint64_t *hi) {
    uint64_t al = (uint32_t)a, ah = a >> 32, bl = (uint32_t)b, bh = b >> 32;
    uint64_t ll = al * bl, lh = al * bh, hl = ah * bl, hh = ah * bh;
    uint64_t mid = (ll >> 32) + (uint32_t)lh + (uint32_t)hl;
    *lo = mid << 32 | (uint32_t)ll;
    *hi = hh + (lh >> 32) + (hl >> 32) + (mid >> 32);
}

static inline uint64_t seal_get64(const uint8_t *p) { return (uint64_t)seal_get(p) | (uint64_t)seal_get(p + 4) << 32; }
static inline void seal_put64(uint8_t *p, uint64_t v) { seal_put(p, (uint32_t)v), seal_put(p + 4, (uint32_t)(v >> 32)); }

static inline void seal_sum_block(SealSum *s, const uint8_t *p, uint64_t top) {
    uint64_t t0 = seal_get64(p), t1 = seal_get64(p + 8), c;
    s->h0 += t0, c = s->h0 < t0;
    uint64_t h1 = s->h1 + c;
    c = h1 < c;
    h1 += t1, c += h1 < t1;
    s->h1 = h1, s->h2 += c + top;
    uint64_t a0, a1, b0, b1, c0, c1, d0, d1;
    seal_mul(s->h0, s->r0, &a0, &a1);
    seal_mul(s->h1, s->r0, &b0, &b1);
    seal_mul(s->h0, s->r1, &c0, &c1);
    seal_mul(s->h1, s->r1, &d0, &d1);
    uint64_t e0 = s->h2 * s->r0, e1 = s->h2 * s->r1;
    // m0 + m1 * 2^64 + m2 * 2^128 + m3 * 2^192
    uint64_t m0 = a0, m1 = a1 + b0, m2 = b1, m3 = d1;
    c = m1 < b0;
    m1 += c0, c += m1 < c0;
    m2 += c, c = m2 < c;
    m2 += c1, c += m2 < c1;
    m2 += d0, c += m2 < d0;
    m2 += e0, c += m2 < e0;
    m3 += c + e1;
    // What is above 2^130 comes back five times.
    s->h0 = m0, s->h1 = m1, s->h2 = m2 & 3;
    uint64_t q0 = m2 & ~(uint64_t)3, q1 = m3;
    s->h0 += q0, c = s->h0 < q0;
    s->h1 += c, c = s->h1 < c;
    s->h1 += q1, c += s->h1 < q1;
    s->h2 += c;
    q0 = m2 >> 2 | m3 << 62, q1 = m3 >> 2;
    s->h0 += q0, c = s->h0 < q0;
    s->h1 += c, c = s->h1 < c;
    s->h1 += q1, c += s->h1 < q1;
    s->h2 += c;
}

static inline void seal_sum_start(SealSum *s, const uint8_t key[32]) {
    s->r0 = seal_get64(key) & 0x0ffffffc0fffffffull, s->r1 = seal_get64(key + 8) & 0x0ffffffc0ffffffcull;
    s->pad0 = seal_get64(key + 16), s->pad1 = seal_get64(key + 24);
    s->h0 = s->h1 = s->h2 = 0, s->held = 0;
}

// Adds data and fills it up with zeros to whole blocks, which is how both parts of a message go in.
static inline void seal_sum_add(SealSum *s, const uint8_t *data, size_t size) {
    while (size >= 16) seal_sum_block(s, data, 1), data += 16, size -= 16;
    if (size == 0) return;
    uint8_t last[16] = { 0 };
    for (size_t i = 0; i < size; i++) last[i] = data[i];
    seal_sum_block(s, last, 1);
}

static inline void seal_sum_end(SealSum *s, uint8_t tag[16]) {
    uint64_t c, g0, g1, g2;
    // The smaller of h and h - (2^130 - 5).
    g0 = s->h0 + 5, c = g0 < 5;
    g1 = s->h1 + c, c = g1 < c;
    g2 = s->h2 + c;
    if (g2 >> 2) s->h0 = g0, s->h1 = g1;
    s->h0 += s->pad0, c = s->h0 < s->pad0;
    s->h1 += s->pad1 + c;
    seal_put64(tag, s->h0), seal_put64(tag + 8, s->h1);
}

static inline void seal_tag(const uint8_t key[32], const uint8_t nonce[12], const uint8_t *about, size_t about_size, const uint8_t *data, size_t size, uint8_t tag[16]) {
    uint8_t once[64] = { 0 }, sizes[16];
    seal_stream(key, 0, nonce, once, sizeof once);
    SealSum s;
    seal_sum_start(&s, once);
    seal_sum_add(&s, about, about_size);
    seal_sum_add(&s, data, size);
    seal_put64(sizes, about_size), seal_put64(sizes + 8, size);
    seal_sum_add(&s, sizes, 16);
    seal_sum_end(&s, tag);
}

// Locks `data` where it is. `tag` proves later that nothing changed.
static inline void seal_close(const uint8_t key[32], const uint8_t nonce[12], uint8_t *data, size_t size, uint8_t tag[16]) {
    seal_stream(key, 1, nonce, data, size);
    seal_tag(key, nonce, NULL, 0, data, size, tag);
}

// Unlocks it again, or returns false and leaves it as it is.
static inline bool seal_open(const uint8_t key[32], const uint8_t nonce[12], uint8_t *data, size_t size, const uint8_t tag[16]) {
    uint8_t real[16], off = 0;
    seal_tag(key, nonce, NULL, 0, data, size, real);
    for (int i = 0; i < 16; i++) off |= real[i] ^ tag[i];
    if (off) return false;
    seal_stream(key, 1, nonce, data, size);
    return true;
}

// A key for one purpose out of another key.
static inline void seal_derive(const uint8_t key[32], const uint8_t salt[SEAL_SALT], uint8_t out[32]) {
    uint8_t block[64] = { 0 };
    seal_stream(key, seal_get(salt + 12), salt, block, sizeof block);
    for (int i = 0; i < 32; i++) out[i] = block[i];
}

static inline void seal_nonce(uint64_t n, uint8_t nonce[12]) { seal_put(nonce, 0), seal_put64(nonce + 4, n); }

// ---- The key inside a finished program ----
//
// Its last 64 bytes: a salt, the game's key under a mask, and a tag. Without the tag it is an ordinary program.

#define TAIL_SIZE 64

static const uint8_t TAIL_MASK[32] = { 0x5a, 0xc1, 0x0e, 0x97, 0x33, 0xf8, 0x62, 0xbd, 0x14, 0x7f, 0xe0, 0x49, 0xa6, 0x2b, 0xd5, 0x88,
    0x91, 0x3c, 0x6e, 0xf2, 0x07, 0xda, 0x45, 0xb0, 0xcc, 0x18, 0x7b, 0xe9, 0x20, 0x56, 0x9d, 0x04 };

static inline void tail_make(const uint8_t key[32], const uint8_t salt[SEAL_SALT], uint8_t out[TAIL_SIZE]) {
    uint8_t mask[32], nonce[12] = { 0 };
    seal_derive(TAIL_MASK, salt, mask);
    for (int i = 0; i < 16; i++) out[i] = salt[i];
    for (int i = 0; i < 32; i++) out[16 + i] = key[i];
    seal_close(mask, nonce, out + 16, 32, out + 48);
}

static inline bool tail_read(uint8_t tail[TAIL_SIZE], uint8_t key[32]) {
    uint8_t mask[32], nonce[12] = { 0 };
    seal_derive(TAIL_MASK, tail, mask);
    if (!seal_open(mask, nonce, tail + 16, 32, tail + 48)) return false;
    for (int i = 0; i < 32; i++) key[i] = tail[16 + i];
    return true;
}

// Where in a Windows program the signature starts, or `size`. Signing puts itself behind the tail.
static inline uint64_t tail_end(const uint8_t *head, size_t head_size, uint64_t size) {
    if (head_size < 64 || head[0] != 'M' || head[1] != 'Z') return size;
    uint32_t pe = seal_get(head + 60);
    if ((uint64_t)pe + 24 + 112 + 40 > head_size || seal_get(head + pe) != 0x4550u) return size;
    uint32_t at = seal_get(head + pe + 24 + 112 + 32), cert = seal_get(head + pe + 24 + 112 + 36);
    return at != 0 && cert != 0 && at < size ? at : size;
}

// ---- The file with everything a game needs ----
//
// A salt, then 16 locked bytes with the size of the list, the locked list, and the locked files one behind the
// other. Each lock has a number of its own, and none of it can be told from noise without the key.

#define PACK_HEAD (SEAL_SALT + 16 + SEAL_TAG)
static const char PACK_MARK[9] = "SHONIT 1";

#endif
