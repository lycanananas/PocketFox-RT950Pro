/* SPDX-FileCopyrightText: 2026 Adrian Grzeca SQ5FOX (Lycanananas)
 * SPDX-License-Identifier: GPL-3.0-only */
#include "wsprcode.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

/* The Layland-Lushbaugh K=32 rate 1/2 code WSPR uses */
#define POLY1 0xf2d05351u
#define POLY2 0xe4613c47u

const uint8_t wspr_sync[WSPR_SYMBOLS] = {
    1, 1, 0, 0, 0, 0, 0, 0, 1, 0, 0, 0, 1, 1, 1, 0, 0, 0, 1, 0, 0, 1, 0, 1, 1, 1, 1, 0, 0, 0, 0, 0, 0, 0, 1, 0, 0,
    1, 0, 1, 0, 0, 0, 0, 0, 0, 1, 0, 1, 1, 0, 0, 1, 1, 0, 1, 0, 0, 0, 1, 1, 0, 1, 0, 0, 0, 0, 1, 1, 0, 1, 0, 1, 0,
    1, 0, 1, 0, 0, 1, 0, 0, 1, 0, 1, 1, 0, 0, 0, 1, 1, 0, 1, 0, 1, 0, 0, 0, 1, 0, 0, 0, 0, 0, 1, 0, 0, 1, 0, 0, 1,
    1, 1, 0, 1, 1, 0, 0, 1, 1, 0, 1, 0, 0, 0, 1, 1, 1, 0, 0, 0, 0, 0, 1, 0, 1, 0, 0, 1, 1, 0, 0, 0, 0, 0, 0, 0, 1,
    1, 0, 1, 0, 1, 1, 0, 0, 0, 1, 1, 0, 0, 0};

static inline unsigned parity(uint32_t x)
{
    x ^= x >> 16;
    x ^= x >> 8;
    x ^= x >> 4;
    x ^= x >> 2;
    x ^= x >> 1;
    return x & 1u;
}

static inline unsigned rev8(unsigned i)
{
    unsigned r = 0;
    for (int b = 0; b < 8; b++) {
        r = (r << 1) | ((i >> b) & 1u);
    }
    return r;
}

/* the 162 code bits in channel order: bit k of the code stream goes to position rev8(i) of the i-th index whose
 * reversal is below 162 */
static uint8_t perm[WSPR_SYMBOLS] __attribute__((section(".ram2")));
static bool perm_ok;

static void make_perm(void)
{
    if (perm_ok) {
        return;
    }
    for (unsigned i = 0, p = 0; p < WSPR_SYMBOLS; i++) {
        unsigned j = rev8(i & 255u);
        if (j < WSPR_SYMBOLS) {
            perm[p++] = (uint8_t)j;
        }
    }
    perm_ok = true;
}

void wspr_encode_bits(const uint8_t data[11], uint8_t sym[WSPR_SYMBOLS])
{
    make_perm();
    uint8_t code[WSPR_SYMBOLS];
    uint32_t reg = 0;
    for (int i = 0; i < WSPR_BITS; i++) {
        unsigned bit = (data[i >> 3] >> (7 - (i & 7))) & 1u;
        reg = (reg << 1) | bit;
        code[2 * i] = (uint8_t)parity(reg & POLY1);
        code[2 * i + 1] = (uint8_t)parity(reg & POLY2);
    }
    for (int k = 0; k < WSPR_SYMBOLS; k++) {
        sym[perm[k]] = (uint8_t)(wspr_sync[perm[k]] + 2u * code[k]);
    }
}

void wspr_deinterleave(const int8_t in[WSPR_SYMBOLS], int8_t out[WSPR_SYMBOLS])
{
    make_perm();
    for (int k = 0; k < WSPR_SYMBOLS; k++) {
        out[k] = in[perm[k]];
    }
}

/* ---- source encoding ---- */
static int chr_code(char c) /* 0-9, A-Z: 0..35, space 36 */
{
    return c >= '0' && c <= '9' ? c - '0' : c >= 'A' && c <= 'Z' ? c - 'A' + 10 : c == ' ' ? 36 : -1;
}

static bool pack_call(const char *call, uint32_t *n)
{
    char c[7] = "      ";
    size_t l = strlen(call);
    if (l < 3 || l > 6) {
        return false;
    }
    /* the digit of the call in the third place: "K1ABC" -> " K1ABC" */
    if (call[2] >= '0' && call[2] <= '9') {
        memcpy(c, call, l);
    } else if (call[1] >= '0' && call[1] <= '9' && l <= 5) {
        memcpy(c + 1, call, l);
    } else {
        return false;
    }
    int v[6];
    for (int i = 0; i < 6; i++) {
        v[i] = chr_code(c[i]);
        if (v[i] < 0) {
            return false;
        }
    }
    if (v[1] == 36 || v[2] > 9) {
        return false;
    }
    uint32_t x = (uint32_t)v[0];
    x = x * 36u + (uint32_t)v[1];
    x = x * 10u + (uint32_t)v[2];
    for (int i = 3; i < 6; i++) {
        if (v[i] < 10 && v[i] != 36) {
            return false; /* letters or space after the digit */
        }
        x = x * 27u + (uint32_t)(v[i] == 36 ? 26 : v[i] - 10);
    }
    *n = x;
    return true;
}

bool wspr_encode(const char *text, uint8_t sym[WSPR_SYMBOLS])
{
    char call[8], grid[8];
    int dbm;
    if (sscanf(text, "%7s %7s %d", call, grid, &dbm) != 3 || strlen(grid) != 4 || dbm < 0 || dbm > 60) {
        return false;
    }
    int u = dbm % 10;
    if (u != 0 && u != 3 && u != 7) {
        return false;
    }
    if (grid[0] < 'A' || grid[0] > 'R' || grid[1] < 'A' || grid[1] > 'R' || grid[2] < '0' || grid[2] > '9' ||
        grid[3] < '0' || grid[3] > '9') {
        return false;
    }
    uint32_t n;
    if (!pack_call(call, &n)) {
        return false;
    }
    uint32_t loc = (uint32_t)((179 - 10 * (grid[0] - 'A') - (grid[2] - '0')) * 180 + 10 * (grid[1] - 'A') + (grid[3] - '0'));
    uint32_t m = loc * 128u + (uint32_t)dbm + 64u;
    uint8_t d[11] = {0};
    d[0] = (uint8_t)(n >> 20);
    d[1] = (uint8_t)(n >> 12);
    d[2] = (uint8_t)(n >> 4);
    d[3] = (uint8_t)(((n & 15u) << 4) | ((m >> 18) & 15u));
    d[4] = (uint8_t)(m >> 10);
    d[5] = (uint8_t)(m >> 2);
    d[6] = (uint8_t)((m & 3u) << 6);
    wspr_encode_bits(d, sym);
    return true;
}

/* ---- the call hash (Bob Jenkins' lookup3 hashlittle, public domain, byte by byte) ---- */
#define ROT(x, k) (((x) << (k)) | ((x) >> (32 - (k))))

uint32_t wspr_hash(const char *call)
{
    const uint8_t *k = (const uint8_t *)call;
    uint32_t len = (uint32_t)strlen(call);
    uint32_t a, b, c;
    a = b = c = 0xdeadbeefu + len + 146u;
    while (len > 12) {
        a += k[0] + ((uint32_t)k[1] << 8) + ((uint32_t)k[2] << 16) + ((uint32_t)k[3] << 24);
        b += k[4] + ((uint32_t)k[5] << 8) + ((uint32_t)k[6] << 16) + ((uint32_t)k[7] << 24);
        c += k[8] + ((uint32_t)k[9] << 8) + ((uint32_t)k[10] << 16) + ((uint32_t)k[11] << 24);
        a -= c; a ^= ROT(c, 4);  c += b;
        b -= a; b ^= ROT(a, 6);  a += c;
        c -= b; c ^= ROT(b, 8);  b += a;
        a -= c; a ^= ROT(c, 16); c += b;
        b -= a; b ^= ROT(a, 19); a += c;
        c -= b; c ^= ROT(b, 4);  b += a;
        len -= 12;
        k += 12;
    }
    switch (len) {
    case 12: c += (uint32_t)k[11] << 24; /* fall through */
    case 11: c += (uint32_t)k[10] << 16; /* fall through */
    case 10: c += (uint32_t)k[9] << 8;   /* fall through */
    case 9:  c += k[8];                   /* fall through */
    case 8:  b += (uint32_t)k[7] << 24;  /* fall through */
    case 7:  b += (uint32_t)k[6] << 16;  /* fall through */
    case 6:  b += (uint32_t)k[5] << 8;   /* fall through */
    case 5:  b += k[4];                   /* fall through */
    case 4:  a += (uint32_t)k[3] << 24;  /* fall through */
    case 3:  a += (uint32_t)k[2] << 16;  /* fall through */
    case 2:  a += (uint32_t)k[1] << 8;   /* fall through */
    case 1:  a += k[0]; break;
    case 0:  return c & 32767u;
    }
    c ^= b; c -= ROT(b, 14);
    a ^= c; a -= ROT(c, 11);
    b ^= a; b -= ROT(a, 25);
    c ^= b; c -= ROT(b, 16);
    a ^= c; a -= ROT(c, 4);
    b ^= a; b -= ROT(a, 14);
    c ^= b; c -= ROT(b, 24);
    return c & 32767u;
}

/* calls seen in type 1 and 2 messages, for type 3 (least recently used replaced) */
#define HASH_N 32
static struct {
    char call[12];
    uint16_t hash;
    uint32_t used;
} htab[HASH_N] __attribute__((section(".ram2")));
static uint32_t hclock;

void wspr_hash_clear(void) { memset(htab, 0, sizeof htab); }

static void hash_save(const char *call)
{
    uint32_t h = wspr_hash(call);
    int old = 0;
    for (int i = 0; i < HASH_N; i++) {
        if (htab[i].used && htab[i].hash == h && !strcmp(htab[i].call, call)) {
            htab[i].used = ++hclock;
            return;
        }
        if (htab[i].used < htab[old].used) {
            old = i;
        }
    }
    snprintf(htab[old].call, sizeof htab[old].call, "%s", call);
    htab[old].hash = (uint16_t)h;
    htab[old].used = ++hclock;
}

static const char *hash_find(uint32_t h)
{
    for (int i = 0; i < HASH_N; i++) {
        if (htab[i].used && htab[i].hash == h) {
            return htab[i].call;
        }
    }
    return NULL;
}

/* ---- source decoding ---- */
static const char CH[] = "0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZ ";

static bool unpack_call(uint32_t n, char out[7])
{
    if (n >= 262177560u) {
        return false;
    }
    char t[7];
    for (int i = 5; i >= 3; i--) {
        t[i] = CH[n % 27u + 10u];
        n /= 27u;
    }
    t[2] = CH[n % 10u];
    n /= 10u;
    t[1] = CH[n % 36u];
    n /= 36u;
    if (n > 36u) {
        return false;
    }
    t[0] = CH[n];
    t[6] = 0;
    /* letters and spaces after the digit: spaces only at the end */
    int i = 0;
    while (t[i] == ' ') {
        i++;
    }
    int e = 6;
    while (e > i && t[e - 1] == ' ') {
        e--;
    }
    for (int k = i; k < e; k++) {
        if (t[k] == ' ') {
            return false;
        }
    }
    memcpy(out, t + i, (size_t)(e - i));
    out[e - i] = 0;
    return e - i >= 3;
}

static bool valid_dbm(int d)
{
    int u = d % 10;
    return d >= 0 && d <= 60 && (u == 0 || u == 3 || u == 7);
}

bool wspr_unpack(const uint8_t d[11], char text[32])
{
    uint32_t n = ((uint32_t)d[0] << 20) | ((uint32_t)d[1] << 12) | ((uint32_t)d[2] << 4) | (d[3] >> 4);
    uint32_t m = ((uint32_t)(d[3] & 15u) << 18) | ((uint32_t)d[4] << 10) | ((uint32_t)d[5] << 2) | (d[6] >> 6);
    char call[7];
    if (!unpack_call(n, call)) {
        return false;
    }
    int ntype = (int)(m & 127u) - 64;
    uint32_t ng = m >> 7;
    if (ntype >= 0 && ntype <= 62) {
        int nu = ntype % 10;
        if (nu == 0 || nu == 3 || nu == 7) {
            /* type 1: call, grid, power */
            if (ng >= 32400u) {
                return false;
            }
            uint32_t lon = 179u - ng / 180u, lat = ng % 180u;
            char g[5] = {(char)('A' + lon / 10u), (char)('A' + lat / 10u), (char)('0' + lon % 10u),
                         (char)('0' + lat % 10u), 0};
            if (g[0] > 'R' || g[1] > 'R') {
                return false;
            }
            snprintf(text, 32, "%s %s %d", call, g, ntype);
            hash_save(call);
            return true;
        }
        /* type 2: a prefix or suffix, power */
        int nadd = nu > 7 ? nu - 7 : nu > 3 ? nu - 3 : nu;
        uint32_t n3 = ng + 32768u * (uint32_t)(nadd - 1);
        int dbm = ntype - nadd;
        if (!valid_dbm(dbm)) {
            return false;
        }
        char full[16];
        if (n3 < 60000u) {
            char p[4];
            uint32_t x = n3;
            for (int i = 2; i >= 0; i--) {
                p[i] = CH[x % 37u];
                x /= 37u;
            }
            p[3] = 0;
            const char *s = p;
            while (*s == ' ') {
                s++;
            }
            if (!*s || strchr(s, ' ')) {
                return false;
            }
            snprintf(full, sizeof full, "%s/%s", s, call);
        } else {
            uint32_t c = n3 - 60000u;
            if (c <= 35u) {
                snprintf(full, sizeof full, "%s/%c", call, CH[c]);
            } else if (c <= 125u) {
                snprintf(full, sizeof full, "%s/%u%u", call, (unsigned)((c - 26u) / 10u), (unsigned)((c - 26u) % 10u));
            } else {
                return false;
            }
        }
        snprintf(text, 32, "%s %d", full, dbm);
        hash_save(full);
        return true;
    }
    /* type 3: the call's hash, a 6-character grid (sent in the call field, rotated), power */
    int dbm = -(ntype + 1);
    if (!valid_dbm(dbm)) {
        return false;
    }
    char t[7];
    {
        /* the call field as six characters, spaces kept */
        uint32_t x = n;
        for (int i = 5; i >= 3; i--) {
            t[i] = CH[x % 27u + 10u];
            x /= 27u;
        }
        t[2] = CH[x % 10u];
        x /= 10u;
        t[1] = CH[x % 36u];
        x /= 36u;
        t[0] = CH[x];
    }
    char g6[7] = {t[5], t[0], t[1], t[2], t[3], t[4], 0};
    if (g6[0] < 'A' || g6[0] > 'R' || g6[1] < 'A' || g6[1] > 'R' || g6[2] < '0' || g6[2] > '9' || g6[3] < '0' ||
        g6[3] > '9') {
        return false;
    }
    if (g6[4] == ' ') {
        g6[4] = 0; /* a 4-character grid */
    }
    const char *who = hash_find(ng);
    snprintf(text, 32, "<%s> %s %d", who ? who : "...", g6, dbm);
    return true;
}

/* ---- the Fano decoder ---- */
/* metric (x METRIC_ONE per bit) of a received soft value for a sent 0 and a sent 1: log2(2 P(b | s)) - 1/2, with the
 * soft value s scaled to a log-likelihood ratio by wspr_metric_scale */
#define METRIC_ONE 16
#define DELTA      (3 * METRIC_ONE) /* threshold step */
float wspr_metric_scale = 0.05f;    /* LLR per soft unit */
static int16_t met[256][2] __attribute__((section(".ram2")));
static float met_for = -1;

static void make_metric(void)
{
    if (met_for == wspr_metric_scale) {
        return;
    }
    for (int s = -128; s < 128; s++) {
        double l = (double)s * (double)wspr_metric_scale; /* ln P(1)/P(0) */
        double p1 = 1.0 / (1.0 + exp(-l)), p0 = 1.0 - p1;
        double m0 = log2(2.0 * p0 + 1e-12) - 0.5, m1 = log2(2.0 * p1 + 1e-12) - 0.5;
        met[s + 128][0] = (int16_t)lrint(m0 * METRIC_ONE);
        met[s + 128][1] = (int16_t)lrint(m1 * METRIC_ONE);
    }
    met_for = wspr_metric_scale;
}

typedef struct {
    uint32_t enc;   /* encoder state after this node's bit */
    int32_t gamma;  /* path metric up to this node */
    int16_t m[4];   /* branch metrics of the 4 possible output pairs */
    int16_t tm[2];  /* the two branches' metrics, best first */
    uint8_t i;      /* branch being tried */
} fnode_t;

static fnode_t nodes[WSPR_BITS + 1] __attribute__((section(".ram2")));

bool wspr_fano(const int8_t soft[WSPR_SYMBOLS], uint8_t data[11], uint32_t max_cycles, int32_t *metric)
{
    make_metric();
    const int nb = WSPR_BITS, tail = WSPR_BITS - 31;
    for (int k = 0; k < nb; k++) {
        const int16_t *a = met[soft[2 * k] + 128], *b = met[soft[2 * k + 1] + 128];
        nodes[k].m[0] = (int16_t)(a[0] + b[0]);
        nodes[k].m[1] = (int16_t)(a[0] + b[1]);
        nodes[k].m[2] = (int16_t)(a[1] + b[0]);
        nodes[k].m[3] = (int16_t)(a[1] + b[1]);
    }
    /* the output pair of a node: bit 1 from POLY1, bit 0 from POLY2 (the m[] index); both polynomials are odd, so
     * the 1-branch's pair is the 0-branch's complemented */
#define PAIR(s) ((parity((s) & POLY1) << 1) | parity((s) & POLY2))
    fnode_t *np = nodes;
    np->enc = 0;
    {
        unsigned l = PAIR(0u);
        int m0 = np->m[l], m1 = np->m[3u ^ l];
        if (m0 >= m1) {
            np->tm[0] = (int16_t)m0;
            np->tm[1] = (int16_t)m1;
        } else {
            np->tm[0] = (int16_t)m1;
            np->tm[1] = (int16_t)m0;
            np->enc = 1;
        }
    }
    np->i = 0;
    np->gamma = 0;
    int32_t t = 0;
    uint32_t cycles = max_cycles * (uint32_t)nb, c;
    bool done = false;
    for (c = 0; c < cycles; c++) {
        int32_t ng = np->gamma + np->tm[np->i];
        if (ng >= t) {
            if (np->gamma < t + DELTA) {
                while (ng >= t + DELTA) {
                    t += DELTA;
                }
            }
            np[1].gamma = ng;
            np[1].enc = np->enc << 1;
            if (++np == nodes + nb) {
                done = true;
                break;
            }
            unsigned l = PAIR(np->enc);
            if (np - nodes >= tail) {
                np->tm[0] = np->m[l]; /* the tail: zeros only */
            } else {
                int m0 = np->m[l], m1 = np->m[3u ^ l];
                if (m0 >= m1) {
                    np->tm[0] = (int16_t)m0;
                    np->tm[1] = (int16_t)m1;
                } else {
                    np->tm[0] = (int16_t)m1;
                    np->tm[1] = (int16_t)m0;
                    np->enc++;
                }
            }
            np->i = 0;
            continue;
        }
        for (;;) {
            if (np == nodes || np[-1].gamma < t) {
                t -= DELTA;
                if (np->i != 0) {
                    np->i = 0;
                    np->enc ^= 1u;
                }
                break;
            }
            if (--np - nodes < tail && np->i != 1) {
                np->i++;
                np->enc ^= 1u;
                break;
            }
        }
    }
#undef PAIR
    if (metric) {
        *metric = np->gamma;
    }
    if (!done) {
        return false;
    }
    /* the bits: each node's encoder state ends in its own bit; every 8th node holds a whole byte */
    for (int i = 0; i < 11; i++) {
        int k = 8 * i + 7;
        data[i] = k < nb ? (uint8_t)nodes[k].enc : (uint8_t)(nodes[nb - 1].enc << (k - (nb - 1)));
    }
    data[10] = 0;
    return true;
}
