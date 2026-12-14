// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Breno Rodrigues Alves
#define _POSIX_C_SOURCE 200809L
#include "smallbox.h"

#include <ctype.h>
#include <errno.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

/* ---------- MD5 ---------- */

struct md5_ctx {
    uint32_t state[4];
    uint64_t bitlen;
    unsigned char data[64];
    uint32_t datalen;
};

#define MD5_ROT(x, n) (((x) << (n)) | ((x) >> (32 - (n))))

static void md5_transform(struct md5_ctx *ctx, const unsigned char block[64])
{
    static const uint32_t K[64] = {
        0xd76aa478u, 0xe8c7b756u, 0x242070dbu, 0xc1bdceeeu, 0xf57c0fafu, 0x4787c62au, 0xa8304613u, 0xfd469501u,
        0x698098d8u, 0x8b44f7afu, 0xffff5bb1u, 0x895cd7beu, 0x6b901122u, 0xfd987193u, 0xa679438eu, 0x49b40821u,
        0xf61e2562u, 0xc040b340u, 0x265e5a51u, 0xe9b6c7aau, 0xd62f105du, 0x02441453u, 0xd8a1e681u, 0xe7d3fbc8u,
        0x21e1cde6u, 0xc33707d6u, 0xf4d50d87u, 0x455a14edu, 0xa9e3e905u, 0xfcefa3f8u, 0x676f02d9u, 0x8d2a4c8au,
        0xfffa3942u, 0x8771f681u, 0x6d9d6122u, 0xfde5380cu, 0xa4beea44u, 0x4bdecfa9u, 0xf6bb4b60u, 0xbebfbc70u,
        0x289b7ec6u, 0xeaa127fau, 0xd4ef3085u, 0x04881d05u, 0xd9d4d039u, 0xe6db99e5u, 0x1fa27cf8u, 0xc4ac5665u,
        0xf4292244u, 0x432aff97u, 0xab9423a7u, 0xfc93a039u, 0x655b59c3u, 0x8f0ccc92u, 0xffeff47du, 0x85845dd1u,
        0x6fa87e4fu, 0xfe2ce6e0u, 0xa3014314u, 0x4e0811a1u, 0xf7537e82u, 0xbd3af235u, 0x2ad7d2bbu, 0xeb86d391u};
    static const uint32_t S[64] = {
        7, 12, 17, 22, 7, 12, 17, 22, 7, 12, 17, 22, 7, 12, 17, 22,
        5, 9, 14, 20, 5, 9, 14, 20, 5, 9, 14, 20, 5, 9, 14, 20,
        4, 11, 16, 23, 4, 11, 16, 23, 4, 11, 16, 23, 4, 11, 16, 23,
        6, 10, 15, 21, 6, 10, 15, 21, 6, 10, 15, 21, 6, 10, 15, 21};
    uint32_t m[16];
    uint32_t a, b, c, d;
    int i;
    for (i = 0; i < 16; i++) {
        m[i] = (uint32_t)block[i * 4] | ((uint32_t)block[i * 4 + 1] << 8) |
               ((uint32_t)block[i * 4 + 2] << 16) | ((uint32_t)block[i * 4 + 3] << 24);
    }
    a = ctx->state[0];
    b = ctx->state[1];
    c = ctx->state[2];
    d = ctx->state[3];
    for (i = 0; i < 64; i++) {
        uint32_t f;
        int g;
        if (i < 16) {
            f = (b & c) | (~b & d);
            g = i;
        } else if (i < 32) {
            f = (d & b) | (~d & c);
            g = (5 * i + 1) % 16;
        } else if (i < 48) {
            f = b ^ c ^ d;
            g = (3 * i + 5) % 16;
        } else {
            f = c ^ (b | ~d);
            g = (7 * i) % 16;
        }
        f = f + a + K[i] + m[g];
        a = d;
        d = c;
        c = b;
        b = b + MD5_ROT(f, S[i]);
    }
    ctx->state[0] += a;
    ctx->state[1] += b;
    ctx->state[2] += c;
    ctx->state[3] += d;
}

static void md5_init(struct md5_ctx *ctx)
{
    ctx->datalen = 0;
    ctx->bitlen = 0;
    ctx->state[0] = 0x67452301u;
    ctx->state[1] = 0xefcdab89u;
    ctx->state[2] = 0x98badcfeu;
    ctx->state[3] = 0x10325476u;
}

static void md5_update(struct md5_ctx *ctx, const unsigned char *data, size_t len)
{
    size_t i;
    for (i = 0; i < len; i++) {
        ctx->data[ctx->datalen] = data[i];
        ctx->datalen++;
        if (ctx->datalen == 64) {
            md5_transform(ctx, ctx->data);
            ctx->bitlen += 512;
            ctx->datalen = 0;
        }
    }
}

static void md5_final(struct md5_ctx *ctx, unsigned char hash[16])
{
    uint32_t i;
    uint32_t orig_len = (uint32_t)(ctx->bitlen + (uint64_t)ctx->datalen * 8);
    uint64_t total_bits = ctx->bitlen + (uint64_t)ctx->datalen * 8;
    /* padding */
    ctx->data[ctx->datalen] = 0x80;
    ctx->datalen++;
    if (ctx->datalen > 56) {
        while (ctx->datalen < 64) {
            ctx->data[ctx->datalen] = 0;
            ctx->datalen++;
        }
        md5_transform(ctx, ctx->data);
        ctx->datalen = 0;
    }
    while (ctx->datalen < 56) {
        ctx->data[ctx->datalen] = 0;
        ctx->datalen++;
    }
    {
        int j;
        for (j = 0; j < 8; j++)
            ctx->data[56 + j] = (unsigned char)((total_bits >> (8 * j)) & 0xff);
    }
    (void)orig_len;
    md5_transform(ctx, ctx->data);
    for (i = 0; i < 4; i++) {
        int j;
        for (j = 0; j < 4; j++)
            hash[i * 4 + j] = (unsigned char)((ctx->state[i] >> (8 * j)) & 0xff);
    }
}

/* ---------- SHA-1 ---------- */

struct sha1_ctx {
    uint32_t state[5];
    uint64_t bitlen;
    unsigned char data[64];
    uint32_t datalen;
};

#define SHA1_ROT(x, n) (((x) << (n)) | ((x) >> (32 - (n))))

static void sha1_transform(struct sha1_ctx *ctx, const unsigned char block[64])
{
    uint32_t w[80];
    uint32_t a, b, c, d, e;
    int i;
    for (i = 0; i < 16; i++) {
        w[i] = ((uint32_t)block[i * 4] << 24) | ((uint32_t)block[i * 4 + 1] << 16) |
               ((uint32_t)block[i * 4 + 2] << 8) | (uint32_t)block[i * 4 + 3];
    }
    for (i = 16; i < 80; i++)
        w[i] = SHA1_ROT(w[i - 3] ^ w[i - 8] ^ w[i - 14] ^ w[i - 16], 1);
    a = ctx->state[0];
    b = ctx->state[1];
    c = ctx->state[2];
    d = ctx->state[3];
    e = ctx->state[4];
    for (i = 0; i < 80; i++) {
        uint32_t f, k, temp;
        if (i < 20) {
            f = (b & c) | ((~b) & d);
            k = 0x5a827999u;
        } else if (i < 40) {
            f = b ^ c ^ d;
            k = 0x6ed9eba1u;
        } else if (i < 60) {
            f = (b & c) | (b & d) | (c & d);
            k = 0x8f1bbcdcu;
        } else {
            f = b ^ c ^ d;
            k = 0xca62c1d6u;
        }
        temp = SHA1_ROT(a, 5) + f + e + k + w[i];
        e = d;
        d = c;
        c = SHA1_ROT(b, 30);
        b = a;
        a = temp;
    }
    ctx->state[0] += a;
    ctx->state[1] += b;
    ctx->state[2] += c;
    ctx->state[3] += d;
    ctx->state[4] += e;
}

static void sha1_init(struct sha1_ctx *ctx)
{
    ctx->datalen = 0;
    ctx->bitlen = 0;
    ctx->state[0] = 0x67452301u;
    ctx->state[1] = 0xefcdab89u;
    ctx->state[2] = 0x98badcfeu;
    ctx->state[3] = 0x10325476u;
    ctx->state[4] = 0xc3d2e1f0u;
}

static void sha1_update(struct sha1_ctx *ctx, const unsigned char *data, size_t len)
{
    size_t i;
    for (i = 0; i < len; i++) {
        ctx->data[ctx->datalen] = data[i];
        ctx->datalen++;
        if (ctx->datalen == 64) {
            sha1_transform(ctx, ctx->data);
            ctx->bitlen += 512;
            ctx->datalen = 0;
        }
    }
}

static void sha1_final(struct sha1_ctx *ctx, unsigned char hash[20])
{
    uint32_t i;
    uint64_t total_bits = ctx->bitlen + (uint64_t)ctx->datalen * 8;
    ctx->data[ctx->datalen] = 0x80;
    ctx->datalen++;
    if (ctx->datalen > 56) {
        while (ctx->datalen < 64) {
            ctx->data[ctx->datalen] = 0;
            ctx->datalen++;
        }
        sha1_transform(ctx, ctx->data);
        ctx->datalen = 0;
    }
    while (ctx->datalen < 56) {
        ctx->data[ctx->datalen] = 0;
        ctx->datalen++;
    }
    {
        int j;
        for (j = 0; j < 8; j++)
            ctx->data[56 + j] = (unsigned char)((total_bits >> (56 - 8 * j)) & 0xff);
    }
    sha1_transform(ctx, ctx->data);
    for (i = 0; i < 5; i++) {
        hash[i * 4] = (unsigned char)((ctx->state[i] >> 24) & 0xff);
        hash[i * 4 + 1] = (unsigned char)((ctx->state[i] >> 16) & 0xff);
        hash[i * 4 + 2] = (unsigned char)((ctx->state[i] >> 8) & 0xff);
        hash[i * 4 + 3] = (unsigned char)(ctx->state[i] & 0xff);
    }
}

/* ---------- SHA-256 ---------- */

struct sha256_ctx {
    uint32_t state[8];
    uint64_t bitlen;
    unsigned char data[64];
    uint32_t datalen;
};

#define SHA256_ROTR(x, n) (((x) >> (n)) | ((x) << (32 - (n))))

static void sha256_transform(struct sha256_ctx *ctx, const unsigned char block[64])
{
    static const uint32_t K[64] = {
        0x428a2f98u, 0x71374491u, 0xb5c0fbcfu, 0xe9b5dba5u, 0x3956c25bu, 0x59f111f1u, 0x923f82a4u, 0xab1c5ed5u,
        0xd807aa98u, 0x12835b01u, 0x243185beu, 0x550c7dc3u, 0x72be5d74u, 0x80deb1feu, 0x9bdc06a7u, 0xc19bf174u,
        0xe49b69c1u, 0xefbe4786u, 0x0fc19dc6u, 0x240ca1ccu, 0x2de92c6fu, 0x4a7484aau, 0x5cb0a9dcu, 0x76f988dau,
        0x983e5152u, 0xa831c66du, 0xb00327c8u, 0xbf597fc7u, 0xc6e00bf3u, 0xd5a79147u, 0x06ca6351u, 0x14292967u,
        0x27b70a85u, 0x2e1b2138u, 0x4d2c6dfcu, 0x53380d13u, 0x650a7354u, 0x766a0abbu, 0x81c2c92eu, 0x92722c85u,
        0xa2bfe8a1u, 0xa81a664bu, 0xc24b8b70u, 0xc76c51a3u, 0xd192e819u, 0xd6990624u, 0xf40e3585u, 0x106aa070u,
        0x19a4c116u, 0x1e376c08u, 0x2748774cu, 0x34b0bcb5u, 0x391c0cb3u, 0x4ed8aa4au, 0x5b9cca4fu, 0x682e6ff3u,
        0x748f82eeu, 0x78a5636fu, 0x84c87814u, 0x8cc70208u, 0x90befffau, 0xa4506cebu, 0xbef9a3f7u, 0xc67178f2u};
    uint32_t m[64];
    uint32_t a, b, c, d, e, f, g, h;
    int i;
    for (i = 0; i < 16; i++) {
        m[i] = ((uint32_t)block[i * 4] << 24) | ((uint32_t)block[i * 4 + 1] << 16) |
               ((uint32_t)block[i * 4 + 2] << 8) | (uint32_t)block[i * 4 + 3];
    }
    for (i = 16; i < 64; i++) {
        uint32_t s0 = SHA256_ROTR(m[i - 15], 7) ^ SHA256_ROTR(m[i - 15], 18) ^ (m[i - 15] >> 3);
        uint32_t s1 = SHA256_ROTR(m[i - 2], 17) ^ SHA256_ROTR(m[i - 2], 19) ^ (m[i - 2] >> 10);
        m[i] = m[i - 16] + s0 + m[i - 7] + s1;
    }
    a = ctx->state[0];
    b = ctx->state[1];
    c = ctx->state[2];
    d = ctx->state[3];
    e = ctx->state[4];
    f = ctx->state[5];
    g = ctx->state[6];
    h = ctx->state[7];
    for (i = 0; i < 64; i++) {
        uint32_t S1 = SHA256_ROTR(e, 6) ^ SHA256_ROTR(e, 11) ^ SHA256_ROTR(e, 25);
        uint32_t ch = (e & f) ^ ((~e) & g);
        uint32_t temp1 = h + S1 + ch + K[i] + m[i];
        uint32_t S0 = SHA256_ROTR(a, 2) ^ SHA256_ROTR(a, 13) ^ SHA256_ROTR(a, 22);
        uint32_t maj = (a & b) ^ (a & c) ^ (b & c);
        uint32_t temp2 = S0 + maj;
        h = g;
        g = f;
        f = e;
        e = d + temp1;
        d = c;
        c = b;
        b = a;
        a = temp1 + temp2;
    }
    ctx->state[0] += a;
    ctx->state[1] += b;
    ctx->state[2] += c;
    ctx->state[3] += d;
    ctx->state[4] += e;
    ctx->state[5] += f;
    ctx->state[6] += g;
    ctx->state[7] += h;
}

static void sha256_init(struct sha256_ctx *ctx)
{
    ctx->datalen = 0;
    ctx->bitlen = 0;
    ctx->state[0] = 0x6a09e667u;
    ctx->state[1] = 0xbb67ae85u;
    ctx->state[2] = 0x3c6ef372u;
    ctx->state[3] = 0xa54ff53au;
    ctx->state[4] = 0x510e527fu;
    ctx->state[5] = 0x9b05688cu;
    ctx->state[6] = 0x1f83d9abu;
    ctx->state[7] = 0x5be0cd19u;
}

static void sha256_update(struct sha256_ctx *ctx, const unsigned char *data, size_t len)
{
    size_t i;
    for (i = 0; i < len; i++) {
        ctx->data[ctx->datalen] = data[i];
        ctx->datalen++;
        if (ctx->datalen == 64) {
            sha256_transform(ctx, ctx->data);
            ctx->bitlen += 512;
            ctx->datalen = 0;
        }
    }
}

static void sha256_final(struct sha256_ctx *ctx, unsigned char hash[32])
{
    uint32_t i;
    uint64_t total_bits = ctx->bitlen + (uint64_t)ctx->datalen * 8;
    ctx->data[ctx->datalen] = 0x80;
    ctx->datalen++;
    if (ctx->datalen > 56) {
        while (ctx->datalen < 64) {
            ctx->data[ctx->datalen] = 0;
            ctx->datalen++;
        }
        sha256_transform(ctx, ctx->data);
        ctx->datalen = 0;
    }
    while (ctx->datalen < 56) {
        ctx->data[ctx->datalen] = 0;
        ctx->datalen++;
    }
    {
        int j;
        for (j = 0; j < 8; j++)
            ctx->data[56 + j] = (unsigned char)((total_bits >> (56 - 8 * j)) & 0xff);
    }
    sha256_transform(ctx, ctx->data);
    for (i = 0; i < 8; i++) {
        hash[i * 4] = (unsigned char)((ctx->state[i] >> 24) & 0xff);
        hash[i * 4 + 1] = (unsigned char)((ctx->state[i] >> 16) & 0xff);
        hash[i * 4 + 2] = (unsigned char)((ctx->state[i] >> 8) & 0xff);
        hash[i * 4 + 3] = (unsigned char)(ctx->state[i] & 0xff);
    }
}

/* ---------- hash dispatch ---------- */

enum hash_alg {
    ALG_MD5 = 0,
    ALG_SHA1 = 1,
    ALG_SHA256 = 2
};

static int hash_digest_len(int alg)
{
    return alg == ALG_MD5 ? 16 : alg == ALG_SHA1 ? 20 : 32;
}

static const char *hash_alg_name(int alg)
{
    return alg == ALG_MD5 ? "md5" : alg == ALG_SHA1 ? "sha1" : "sha256";
}

static void hash_stream_hex(FILE *fp, int alg, char *hex_out)
{
    static const char hexd[] = "0123456789abcdef";
    unsigned char digest[32];
    size_t n;
    int dlen = hash_digest_len(alg);
    int i;
    if (alg == ALG_MD5) {
        struct md5_ctx ctx;
        md5_init(&ctx);
        while ((n = fread(g_buf, 1, sizeof(g_buf), fp)) > 0)
            md5_update(&ctx, (const unsigned char *)g_buf, n);
        md5_final(&ctx, digest);
    } else if (alg == ALG_SHA1) {
        struct sha1_ctx ctx;
        sha1_init(&ctx);
        while ((n = fread(g_buf, 1, sizeof(g_buf), fp)) > 0)
            sha1_update(&ctx, (const unsigned char *)g_buf, n);
        sha1_final(&ctx, digest);
    } else {
        struct sha256_ctx ctx;
        sha256_init(&ctx);
        while ((n = fread(g_buf, 1, sizeof(g_buf), fp)) > 0)
            sha256_update(&ctx, (const unsigned char *)g_buf, n);
        sha256_final(&ctx, digest);
    }
    for (i = 0; i < dlen; i++) {
        hex_out[i * 2] = hexd[(digest[i] >> 4) & 0xf];
        hex_out[i * 2 + 1] = hexd[digest[i] & 0xf];
    }
    hex_out[dlen * 2] = '\0';
}

static int compute_file_hex(const char *path, int alg, char *out, size_t outsz)
{
    FILE *fp;
    (void)outsz;
    if (strcmp(path, "-") == 0) {
        hash_stream_hex(stdin, alg, out);
        return 0;
    }
    fp = fopen(path, "rb");
    if (!fp)
        return -1;
    hash_stream_hex(fp, alg, out);
    fclose(fp);
    return 0;
}

static int parse_alg_name(const char *s)
{
    if (strcmp(s, "md5") == 0)
        return ALG_MD5;
    if (strcmp(s, "sha1") == 0)
        return ALG_SHA1;
    if (strcmp(s, "sha256") == 0 || strcmp(s, "sha-256") == 0)
        return ALG_SHA256;
    return -1;
}

static int hash_check_stream(FILE *fp, int alg, int alg_given, const char *prog, int *improper)
{
    char *line = NULL;
    size_t cap = 0;
    int len;
    int rc = 0;
    int failures = 0;
    while ((len = sb_read_line(fp, &line, &cap)) >= 0) {
        size_t body = (size_t)len;
        char expected[65];
        char actual[65];
        char *fname = NULL;
        int line_alg = alg;
        size_t hexlen;
        int is_tag = 0;
        if (body > 0 && line[body - 1] == '\n')
            body--;
        if (body > 0 && line[body - 1] == '\r')
            body--;
        line[body] = '\0';
        if (body == 0)
            continue;
        /* Tag format: MD5 (file) = hex */
        {
            char *eq = strstr(line, ") = ");
            char *lp = strchr(line, '(');
            if (eq && lp && lp < eq) {
                size_t flen = (size_t)(eq - lp - 1);
                const char *hexpart = eq + 4;
                fname = (char *)malloc(flen + 1);
                if (!fname) {
                    rc = 1;
                    break;
                }
                memcpy(fname, lp + 1, flen);
                fname[flen] = '\0';
                /* algorithm from tag word */
                if (strncmp(line, "MD5", 3) == 0)
                    line_alg = ALG_MD5;
                else if (strncmp(line, "SHA1", 4) == 0)
                    line_alg = ALG_SHA1;
                else if (strncmp(line, "SHA256", 6) == 0)
                    line_alg = ALG_SHA256;
                hexlen = strlen(hexpart);
                if (hexlen > 64)
                    hexlen = 64;
                memcpy(expected, hexpart, hexlen);
                expected[hexlen] = '\0';
                is_tag = 1;
                (void)is_tag;
            }
        }
        if (!fname) {
            size_t i = 0;
            while (i < body && !isspace((unsigned char)line[i]))
                i++;
            if (i == 0) {
                (*improper)++;
                continue;
            }
            hexlen = i;
            if (hexlen != 32 && hexlen != 40 && hexlen != 64) {
                (*improper)++;
                continue;
            }
            if (hexlen > 64)
                hexlen = 64;
            memcpy(expected, line, hexlen);
            expected[hexlen] = '\0';
            i = hexlen;
            while (i < body && (line[i] == ' ' || line[i] == '\t'))
                i++;
            if (i < body && line[i] == '*')
                i++;
            while (i < body && (line[i] == ' ' || line[i] == '\t'))
                i++;
            if (i >= body) {
                (*improper)++;
                continue;
            }
            fname = strdup(line + i);
            if (!fname) {
                rc = 1;
                break;
            }
            if (!alg_given) {
                if (hexlen == 32)
                    line_alg = ALG_MD5;
                else if (hexlen == 40)
                    line_alg = ALG_SHA1;
                else
                    line_alg = ALG_SHA256;
            }
        }
        /* normalize expected to lowercase */
        {
            size_t k;
            for (k = 0; expected[k]; k++)
                expected[k] = (char)tolower((unsigned char)expected[k]);
        }
        if (compute_file_hex(fname, line_alg, actual, sizeof(actual)) != 0) {
            printf("%s: FAILED open or read\n", fname);
            fprintf(stderr, "%s: %s: No such file or directory\n", prog, fname);
            failures++;
            free(fname);
            continue;
        }
        if (strcmp(actual, expected) == 0) {
            printf("%s: OK\n", fname);
        } else {
            printf("%s: FAILED\n", fname);
            failures++;
        }
        free(fname);
    }
    free(line);
    if (failures > 0)
        rc = 1;
    return rc;
}

int cmd_hash(int argc, char **argv)
{
    const char *prog = argc > 0 ? argv[0] : "hash";
    const char *base = sb_base(prog);
    int alg = ALG_SHA256;
    int alg_given = 0;
    int check_mode = 0;
    int binary_mode = 0;
    int tag_mode = 0;
    int i, first = 1, rc = 0;

    if (strncmp(base, "md5sum", 6) == 0) {
        alg = ALG_MD5;
        alg_given = 1;
    } else if (strncmp(base, "sha1sum", 7) == 0) {
        alg = ALG_SHA1;
        alg_given = 1;
    } else if (strncmp(base, "sha256sum", 9) == 0) {
        alg = ALG_SHA256;
        alg_given = 1;
    }

    for (i = 1; i < argc; i++) {
        const char *a = argv[i];
        int j;
        if (a[0] != '-' || a[1] == '\0')
            break;
        if (strcmp(a, "--") == 0) {
            first = i + 1;
            break;
        }
        if (strcmp(a, "--help") == 0) {
            printf("Usage: %s [-a md5|sha1|sha256] [-c] [file...]\n", prog);
            return 0;
        }
        if (a[1] == '-') {
            if (strncmp(a, "--algorithm=", 12) == 0) {
                int v = parse_alg_name(a + 12);
                if (v < 0) {
                    fprintf(stderr, "%s: unknown algorithm '%s'\n", prog, a + 12);
                    return 1;
                }
                alg = v;
                alg_given = 1;
            } else if (strcmp(a, "--algorithm") == 0) {
                if (i + 1 >= argc) {
                    fprintf(stderr, "%s: option requires an argument -- 'a'\n", prog);
                    return 1;
                }
                {
                    int v = parse_alg_name(argv[++i]);
                    if (v < 0) {
                        fprintf(stderr, "%s: unknown algorithm\n", prog);
                        return 1;
                    }
                    alg = v;
                    alg_given = 1;
                }
            } else if (strcmp(a, "--check") == 0)
                check_mode = 1;
            else if (strcmp(a, "--binary") == 0)
                binary_mode = 1;
            else if (strcmp(a, "--text") == 0)
                binary_mode = 0;
            else if (strcmp(a, "--tag") == 0)
                tag_mode = 1;
            else if (strcmp(a, "--warn") == 0)
                ;
            else {
                fprintf(stderr, "%s: unrecognized option '%s'\n", prog, a);
                return 1;
            }
            first = i + 1;
            continue;
        }
        for (j = 1; a[j]; j++) {
            char ch = a[j];
            if (ch == 'a') {
                const char *val = NULL;
                int v;
                if (a[j + 1])
                    val = a + j + 1;
                else if (i + 1 < argc)
                    val = argv[++i];
                if (!val) {
                    fprintf(stderr, "%s: option requires an argument -- 'a'\n", prog);
                    return 1;
                }
                v = parse_alg_name(val);
                if (v < 0) {
                    fprintf(stderr, "%s: unknown algorithm '%s'\n", prog, val);
                    return 1;
                }
                alg = v;
                alg_given = 1;
                break;
            } else if (ch == 'c')
                check_mode = 1;
            else if (ch == 'b')
                binary_mode = 1;
            else if (ch == 't')
                binary_mode = 0;
            else if (ch == 'w')
                ;
            else {
                fprintf(stderr, "%s: invalid option -- '%c'\n", prog, ch);
                return 1;
            }
        }
        first = i + 1;
    }

    /* Positional algorithm: `hash md5 file...` */
    if (!alg_given && first < argc && argc - first >= 2) {
        int v = parse_alg_name(argv[first]);
        if (v >= 0) {
            alg = v;
            alg_given = 1;
            first++;
        }
    }

    if (check_mode) {
        int improper = 0;
        int failures = 0;
        if (first >= argc) {
            failures += hash_check_stream(stdin, alg, alg_given, prog, &improper) != 0;
        } else {
            for (i = first; i < argc; i++) {
                FILE *fp;
                if (strcmp(argv[i], "-") == 0) {
                    failures += hash_check_stream(stdin, alg, alg_given, prog, &improper) != 0;
                    continue;
                }
                fp = fopen(argv[i], "rb");
                if (!fp) {
                    fprintf(stderr, "%s: %s: %s\n", prog, argv[i], strerror(errno));
                    failures++;
                    continue;
                }
                failures += hash_check_stream(fp, alg, alg_given, prog, &improper) != 0;
                fclose(fp);
            }
        }
        if (improper > 0)
            fprintf(stderr, "%s: WARNING: %d line%s is improperly formatted\n", prog, improper, improper == 1 ? "" : "s");
        if (failures > 0)
            fprintf(stderr, "%s: WARNING: %d computed checksum%s did NOT match\n", prog, failures, failures == 1 ? "" : "s");
        return (failures > 0 || improper > 0) ? 1 : 0;
    }

    if (first >= argc) {
        char hex[65];
        hash_stream_hex(stdin, alg, hex);
        if (tag_mode) {
            const char *nm = alg == ALG_MD5 ? "MD5" : alg == ALG_SHA1 ? "SHA1" : "SHA256";
            printf("%s (-standard input-) = %s\n", nm, hex);
        } else {
            printf("%s%s-\n", hex, binary_mode ? " *" : "  ");
        }
        return 0;
    }
    for (i = first; i < argc; i++) {
        char hex[65];
        FILE *fp;
        const char *name = argv[i];
        if (strcmp(name, "-") == 0) {
            hash_stream_hex(stdin, alg, hex);
        } else {
            fp = fopen(name, "rb");
            if (!fp) {
                fprintf(stderr, "%s: %s: %s\n", prog, name, strerror(errno));
                rc = 1;
                continue;
            }
            hash_stream_hex(fp, alg, hex);
            fclose(fp);
        }
        if (tag_mode) {
            const char *nm = alg == ALG_MD5 ? "MD5" : alg == ALG_SHA1 ? "SHA1" : "SHA256";
            printf("%s (%s) = %s\n", nm, name, hex);
        } else {
            printf("%s%s%s\n", hex, binary_mode ? " *" : "  ", name);
        }
        (void)hash_alg_name;
    }
    return rc;
}

/* ---------- encode (base64) ---------- */

static const char b64_table[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";

static int b64_value(unsigned char ch)
{
    if (ch >= 'A' && ch <= 'Z')
        return ch - 'A';
    if (ch >= 'a' && ch <= 'z')
        return ch - 'a' + 26;
    if (ch >= '0' && ch <= '9')
        return ch - '0' + 52;
    if (ch == '+')
        return 62;
    if (ch == '/')
        return 63;
    return -1;
}

struct b64_enc_ctx {
    unsigned long col;
    unsigned long wrap;
    unsigned long total;
};

static void b64_putc(struct b64_enc_ctx *c, char ch)
{
    putchar(ch);
    c->total++;
    c->col++;
    if (c->wrap > 0 && c->col >= c->wrap) {
        putchar('\n');
        c->col = 0;
    }
}

static int encode_stream(FILE *fp, unsigned long wrap, const char *prog)
{
    struct b64_enc_ctx ctx;
    unsigned char group[3];
    int glen = 0;
    size_t n;
    size_t i;
    ctx.col = 0;
    ctx.wrap = wrap;
    ctx.total = 0;
    while ((n = fread(g_buf, 1, sizeof(g_buf), fp)) > 0) {
        for (i = 0; i < n; i++) {
            group[glen++] = (unsigned char)g_buf[i];
            if (glen == 3) {
                b64_putc(&ctx, b64_table[group[0] >> 2]);
                b64_putc(&ctx, b64_table[((group[0] & 3) << 4) | (group[1] >> 4)]);
                b64_putc(&ctx, b64_table[((group[1] & 15) << 2) | (group[2] >> 6)]);
                b64_putc(&ctx, b64_table[group[2] & 63]);
                glen = 0;
            }
        }
    }
    if (ferror(fp)) {
        fprintf(stderr, "%s: read error\n", prog);
        return 1;
    }
    if (glen == 1) {
        b64_putc(&ctx, b64_table[group[0] >> 2]);
        b64_putc(&ctx, b64_table[(group[0] & 3) << 4]);
        b64_putc(&ctx, '=');
        b64_putc(&ctx, '=');
    } else if (glen == 2) {
        b64_putc(&ctx, b64_table[group[0] >> 2]);
        b64_putc(&ctx, b64_table[((group[0] & 3) << 4) | (group[1] >> 4)]);
        b64_putc(&ctx, b64_table[(group[1] & 15) << 2]);
        b64_putc(&ctx, '=');
    }
    if (ctx.total > 0 && ctx.col != 0)
        putchar('\n');
    return 0;
}

static int decode_stream(FILE *fp, int ignore_garbage, const char *prog)
{
    char *clean = NULL;
    size_t clen = 0, ccap = 0;
    size_t n, i;
    int rc = 0;
    while ((n = fread(g_buf, 1, sizeof(g_buf), fp)) > 0) {
        for (i = 0; i < n; i++) {
            unsigned char ch = (unsigned char)g_buf[i];
            if (ch == ' ' || ch == '\t' || ch == '\n' || ch == '\r' || ch == '\v' || ch == '\f')
                continue;
            if (b64_value(ch) >= 0 || ch == '=') {
                if (clen + 1 >= ccap) {
                    size_t nc = ccap ? ccap * 2 : 8192;
                    char *nb = (char *)realloc(clean, nc);
                    if (!nb) {
                        free(clean);
                        return 1;
                    }
                    clean = nb;
                    ccap = nc;
                }
                clean[clen++] = (char)ch;
            } else if (!ignore_garbage) {
                fprintf(stderr, "%s: invalid input\n", prog);
                free(clean);
                return 1;
            }
            /* with -i, garbage bytes are dropped */
        }
    }
    if (ferror(fp)) {
        free(clean);
        return 1;
    }
    if (clen % 4 != 0) {
        fprintf(stderr, "%s: invalid input\n", prog);
        free(clean);
        return 1;
    }
    for (i = 0; i < clen; i += 4) {
        int v0 = b64_value((unsigned char)clean[i]);
        int v1 = b64_value((unsigned char)clean[i + 1]);
        int v2 = clean[i + 2] == '=' ? -2 : b64_value((unsigned char)clean[i + 2]);
        int v3 = clean[i + 3] == '=' ? -2 : b64_value((unsigned char)clean[i + 3]);
        int last = (i + 4 >= clen);
        unsigned char outb[3];
        int outn;
        if (v0 < 0 || v1 < 0) {
            rc = 1;
            break;
        }
        if (v2 == -2 && v3 == -2) {
            if (!last) {
                rc = 1;
                break;
            }
            outb[0] = (unsigned char)((v0 << 2) | (v1 >> 4));
            outn = 1;
        } else if (v2 >= 0 && v3 == -2) {
            if (!last) {
                rc = 1;
                break;
            }
            outb[0] = (unsigned char)((v0 << 2) | (v1 >> 4));
            outb[1] = (unsigned char)(((v1 & 15) << 4) | (v2 >> 2));
            outn = 2;
        } else if (v2 >= 0 && v3 >= 0) {
            outb[0] = (unsigned char)((v0 << 2) | (v1 >> 4));
            outb[1] = (unsigned char)(((v1 & 15) << 4) | (v2 >> 2));
            outb[2] = (unsigned char)(((v2 & 3) << 6) | v3);
            outn = 3;
        } else {
            rc = 1;
            break;
        }
        fwrite(outb, 1, (size_t)outn, stdout);
    }
    if (rc != 0)
        fprintf(stderr, "%s: invalid input\n", prog);
    free(clean);
    return rc;
}

int cmd_encode(int argc, char **argv)
{
    const char *prog = argc > 0 ? argv[0] : "base64";
    int decode = 0, ignore_garbage = 0;
    unsigned long wrap = 76;
    int i, first = 1;
    const char *path = NULL;
    FILE *fp = stdin;
    int rc;
    for (i = 1; i < argc; i++) {
        const char *a = argv[i];
        int j;
        if (a[0] != '-' || a[1] == '\0')
            break;
        if (strcmp(a, "--") == 0) {
            first = i + 1;
            break;
        }
        if (strcmp(a, "--help") == 0) {
            printf("Usage: %s [-d] [-i] [-w cols] [file]\n", prog);
            return 0;
        }
        if (a[1] == '-') {
            if (strcmp(a, "--decode") == 0)
                decode = 1;
            else if (strcmp(a, "--ignore-garbage") == 0)
                ignore_garbage = 1;
            else if (strncmp(a, "--wrap=", 7) == 0) {
                long long v;
                if (sb_parse_ll(a + 7, &v) != 0 || v < 0) {
                    fprintf(stderr, "%s: invalid wrap column '%s'\n", prog, a + 7);
                    return 1;
                }
                wrap = (unsigned long)v;
            } else if (strcmp(a, "--wrap") == 0) {
                long long v;
                if (i + 1 >= argc || sb_parse_ll(argv[i + 1], &v) != 0 || v < 0) {
                    fprintf(stderr, "%s: invalid wrap column\n", prog);
                    return 1;
                }
                wrap = (unsigned long)v;
                i++;
            } else {
                fprintf(stderr, "%s: unrecognized option '%s'\n", prog, a);
                return 1;
            }
            first = i + 1;
            continue;
        }
        for (j = 1; a[j]; j++) {
            char ch = a[j];
            if (ch == 'd')
                decode = 1;
            else if (ch == 'i')
                ignore_garbage = 1;
            else if (ch == 'w') {
                const char *val = NULL;
                long long v;
                if (a[j + 1])
                    val = a + j + 1;
                else if (i + 1 < argc)
                    val = argv[++i];
                if (!val || sb_parse_ll(val, &v) != 0 || v < 0) {
                    fprintf(stderr, "%s: invalid wrap column '%s'\n", prog, val ? val : "");
                    return 1;
                }
                wrap = (unsigned long)v;
                break;
            } else {
                fprintf(stderr, "%s: invalid option -- '%c'\n", prog, ch);
                return 1;
            }
        }
        first = i + 1;
    }
    if (first < argc)
        path = argv[first++];
    if (first < argc) {
        fprintf(stderr, "%s: extra operand '%s'\n", prog, argv[first]);
        return 1;
    }
    if (path && strcmp(path, "-") != 0) {
        fp = fopen(path, "rb");
        if (!fp) {
            fprintf(stderr, "%s: %s: %s\n", prog, path, strerror(errno));
            return 1;
        }
    }
    rc = decode ? decode_stream(fp, ignore_garbage, prog) : encode_stream(fp, wrap, prog);
    if (fp != stdin)
        fclose(fp);
    return rc;
}
