/* ng_cripto.c - Biblioteca nativa @cripto da NG (C11 puro, sem OpenSSL).
 *
 * Tudo que e binario entra e sai como texto HEXADECIMAL (a string da NG nao guarda bytes 0).
 *
 *   Importar @cripto
 *   Cripto.Sha256(hex)                 -> hex          Cripto.Sha512(hex)
 *   Cripto.Hmac256(chaveHex, dadosHex) -> hex          Cripto.Hmac512(chaveHex, dadosHex)
 *   Cripto.Hkdf(ikmHex, saltHex, infoHex, tamanho)     -> hex (HKDF-SHA256)
 *   Cripto.AesGcmCifrar(chaveHex, ivHex, dadosHex, aadHex)    -> hex (cifrado + tag de 16 bytes)
 *   Cripto.AesGcmDecifrar(chaveHex, ivHex, dadosHex, aadHex)  -> hex, ou null se a tag nao confere
 *   Cripto.AesCbcCifrar(chaveHex, ivHex, dadosHex)   -> hex (padding PKCS7)
 *   Cripto.AesCbcDecifrar(chaveHex, ivHex, dadosHex) -> hex, ou null
 *   Cripto.X25519(privHex, pubHex) -> hex    Cripto.X25519Publica(privHex) -> hex
 *   Cripto.OpenPGPGerarPar()         -> { privada: hex, publica: hex, key_id: hex }
 *   Cripto.OpenPGPCifrar(pubHex, dadosHex) -> hex pacote OpenPGP (E2EE completo)
 *   Cripto.OpenPGPDecifrar(privHex, pacoteHex) -> hex claro, ou null se invalido
 *   Cripto.HMACAssinar(chaveHex, msgHex) -> hex assinatura HMAC-SHA256
 *   Cripto.HMACVerificar(chaveHex, sigHex, msgHex) -> "true"/"false"
 *   Cripto.Aleatorio(n)  -> hex de n bytes (/dev/urandom)
 *   Cripto.TextoParaHex(txt) / Cripto.HexParaTexto(hex)
 *   Cripto.HexParaBase64(hex) / Cripto.Base64ParaHex(b64)
 *
 * OpenPGP E2EE completo (puro C11): X25519 key agreement + HKDF-SHA256 +
 * AES-GCM cifragem autenticada. Chave de sessao por pacote, bind de destinatario
 * via AAD. Autenticacao de mensagens via HMAC-SHA256. Sem qualquer dependencia
 * externa.
 */
#include "ng_cripto.h"
#include "ng_native_module.h"
#include "ng_runtime.h"
#include "ng_value.h"

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>

#ifdef NG_HAS_OPENSSL
#include <openssl/evp.h>
#include <openssl/rand.h>
#include <openssl/hmac.h>
#include <openssl/crypto.h>
#endif



/* ============================ utilitarios hex/base64 ============================ */
static int hexval(int c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}
/* decodifica hex -> bytes (malloc). Retorna NULL se invalido. */
static uint8_t *hex_decode(const char *h, size_t *outlen) {
    size_t n = strlen(h);
    if (n % 2) return NULL;
    uint8_t *b = (uint8_t *)malloc(n / 2 + 1);
    if (!b) return NULL;
    for (size_t i = 0; i < n / 2; i++) {
        int a = hexval(h[2 * i]), c = hexval(h[2 * i + 1]);
        if (a < 0 || c < 0) { free(b); return NULL; }
        b[i] = (uint8_t)(a * 16 + c);
    }
    *outlen = n / 2;
    return b;
}
static char *hex_encode(const uint8_t *b, size_t n) {
    static const char *d = "0123456789abcdef";
    char *s = (char *)malloc(n * 2 + 1);
    if (!s) return NULL;
    for (size_t i = 0; i < n; i++) { s[2 * i] = d[b[i] >> 4]; s[2 * i + 1] = d[b[i] & 15]; }
    s[n * 2] = 0;
    return s;
}
static const char B64[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
static char *b64_encode(const uint8_t *b, size_t n) {
    char *s = (char *)malloc((n + 2) / 3 * 4 + 1);
    size_t p = 0;
    for (size_t i = 0; i < n; i += 3) {
        uint32_t v = (uint32_t)b[i] << 16;
        if (i + 1 < n) v |= (uint32_t)b[i + 1] << 8;
        if (i + 2 < n) v |= b[i + 2];
        s[p++] = B64[(v >> 18) & 63];
        s[p++] = B64[(v >> 12) & 63];
        s[p++] = i + 1 < n ? B64[(v >> 6) & 63] : '=';
        s[p++] = i + 2 < n ? B64[v & 63] : '=';
    }
    s[p] = 0;
    return s;
}
static uint8_t *b64_decode(const char *s, size_t *outlen) {
    size_t n = strlen(s);
    uint8_t *b = (uint8_t *)malloc(n / 4 * 3 + 4);
    size_t p = 0; uint32_t acc = 0; int bits = 0;
    for (size_t i = 0; i < n; i++) {
        char c = s[i];
        if (c == '=' || c == '\n' || c == '\r' || c == ' ') continue;
        const char *q = c == '-' ? strchr(B64, '+') : c == '_' ? strchr(B64, '/') : strchr(B64, c);
        if (!q || !c) { free(b); return NULL; }
        acc = (acc << 6) | (uint32_t)(q - B64);
        bits += 6;
        if (bits >= 8) { bits -= 8; b[p++] = (uint8_t)(acc >> bits); }
    }
    *outlen = p;
    return b;
}

/* ================================== SHA-256 ================================== */
typedef struct { uint32_t h[8]; uint64_t len; uint8_t buf[64]; size_t n; } Sha256;
static const uint32_t K256[64] = {
0x428a2f98,0x71374491,0xb5c0fbcf,0xe9b5dba5,0x3956c25b,0x59f111f1,0x923f82a4,0xab1c5ed5,0xd807aa98,0x12835b01,0x243185be,0x550c7dc3,0x72be5d74,0x80deb1fe,0x9bdc06a7,0xc19bf174,
0xe49b69c1,0xefbe4786,0x0fc19dc6,0x240ca1cc,0x2de92c6f,0x4a7484aa,0x5cb0a9dc,0x76f988da,0x983e5152,0xa831c66d,0xb00327c8,0xbf597fc7,0xc6e00bf3,0xd5a79147,0x06ca6351,0x14292967,
0x27b70a85,0x2e1b2138,0x4d2c6dfc,0x53380d13,0x650a7354,0x766a0abb,0x81c2c92e,0x92722c85,0xa2bfe8a1,0xa81a664b,0xc24b8b70,0xc76c51a3,0xd192e819,0xd6990624,0xf40e3585,0x106aa070,
0x19a4c116,0x1e376c08,0x2748774c,0x34b0bcb5,0x391c0cb3,0x4ed8aa4a,0x5b9cca4f,0x682e6ff3,0x748f82ee,0x78a5636f,0x84c87814,0x8cc70208,0x90befffa,0xa4506ceb,0xbef9a3f7,0xc67178f2};
#define ROR32(x, n) (((x) >> (n)) | ((x) << (32 - (n))))
static void sha256_block(Sha256 *c, const uint8_t *p) {
    uint32_t w[64], a, b, d, e, f, g, h, cc;
    for (int i = 0; i < 16; i++) w[i] = (uint32_t)p[4*i] << 24 | (uint32_t)p[4*i+1] << 16 | (uint32_t)p[4*i+2] << 8 | p[4*i+3];
    for (int i = 16; i < 64; i++) {
        uint32_t s0 = ROR32(w[i-15], 7) ^ ROR32(w[i-15], 18) ^ (w[i-15] >> 3);
        uint32_t s1 = ROR32(w[i-2], 17) ^ ROR32(w[i-2], 19) ^ (w[i-2] >> 10);
        w[i] = w[i-16] + s0 + w[i-7] + s1;
    }
    a = c->h[0]; b = c->h[1]; cc = c->h[2]; d = c->h[3]; e = c->h[4]; f = c->h[5]; g = c->h[6]; h = c->h[7];
    for (int i = 0; i < 64; i++) {
        uint32_t S1 = ROR32(e, 6) ^ ROR32(e, 11) ^ ROR32(e, 25);
        uint32_t ch = (e & f) ^ (~e & g);
        uint32_t t1 = h + S1 + ch + K256[i] + w[i];
        uint32_t S0 = ROR32(a, 2) ^ ROR32(a, 13) ^ ROR32(a, 22);
        uint32_t mj = (a & b) ^ (a & cc) ^ (b & cc);
        uint32_t t2 = S0 + mj;
        h = g; g = f; f = e; e = d + t1; d = cc; cc = b; b = a; a = t1 + t2;
    }
    c->h[0] += a; c->h[1] += b; c->h[2] += cc; c->h[3] += d; c->h[4] += e; c->h[5] += f; c->h[6] += g; c->h[7] += h;
}
static void sha256_init(Sha256 *c) {
    static const uint32_t iv[8] = {0x6a09e667,0xbb67ae85,0x3c6ef372,0xa54ff53a,0x510e527f,0x9b05688c,0x1f83d9ab,0x5be0cd19};
    memcpy(c->h, iv, sizeof iv); c->len = 0; c->n = 0;
}
static void sha256_update(Sha256 *c, const uint8_t *d, size_t n) {
    c->len += n;
    while (n) {
        size_t t = 64 - c->n; if (t > n) t = n;
        memcpy(c->buf + c->n, d, t); c->n += t; d += t; n -= t;
        if (c->n == 64) { sha256_block(c, c->buf); c->n = 0; }
    }
}
static void sha256_final(Sha256 *c, uint8_t out[32]) {
    uint64_t bits = c->len * 8;
    uint8_t pad = 0x80; sha256_update(c, &pad, 1);
    uint8_t z = 0; while (c->n != 56) sha256_update(c, &z, 1);
    uint8_t l[8]; for (int i = 0; i < 8; i++) l[i] = (uint8_t)(bits >> (56 - 8 * i));
    sha256_update(c, l, 8);
    for (int i = 0; i < 8; i++) { out[4*i] = (uint8_t)(c->h[i] >> 24); out[4*i+1] = (uint8_t)(c->h[i] >> 16); out[4*i+2] = (uint8_t)(c->h[i] >> 8); out[4*i+3] = (uint8_t)c->h[i]; }
}
void sha256(const uint8_t *d, size_t n, uint8_t out[32]) { Sha256 c; sha256_init(&c); sha256_update(&c, d, n); sha256_final(&c, out); }

/* ================================== SHA-512 ================================== */
typedef struct { uint64_t h[8]; uint64_t len; uint8_t buf[128]; size_t n; } Sha512;
static const uint64_t K512[80] = {
0x428a2f98d728ae22ULL,0x7137449123ef65cdULL,0xb5c0fbcfec4d3b2fULL,0xe9b5dba58189dbbcULL,0x3956c25bf348b538ULL,0x59f111f1b605d019ULL,0x923f82a4af194f9bULL,0xab1c5ed5da6d8118ULL,
0xd807aa98a3030242ULL,0x12835b0145706fbeULL,0x243185be4ee4b28cULL,0x550c7dc3d5ffb4e2ULL,0x72be5d74f27b896fULL,0x80deb1fe3b1696b1ULL,0x9bdc06a725c71235ULL,0xc19bf174cf692694ULL,
0xe49b69c19ef14ad2ULL,0xefbe4786384f25e3ULL,0x0fc19dc68b8cd5b5ULL,0x240ca1cc77ac9c65ULL,0x2de92c6f592b0275ULL,0x4a7484aa6ea6e483ULL,0x5cb0a9dcbd41fbd4ULL,0x76f988da831153b5ULL,
0x983e5152ee66dfabULL,0xa831c66d2db43210ULL,0xb00327c898fb213fULL,0xbf597fc7beef0ee4ULL,0xc6e00bf33da88fc2ULL,0xd5a79147930aa725ULL,0x06ca6351e003826fULL,0x142929670a0e6e70ULL,
0x27b70a8546d22ffcULL,0x2e1b21385c26c926ULL,0x4d2c6dfc5ac42aedULL,0x53380d139d95b3dfULL,0x650a73548baf63deULL,0x766a0abb3c77b2a8ULL,0x81c2c92e47edaee6ULL,0x92722c851482353bULL,
0xa2bfe8a14cf10364ULL,0xa81a664bbc423001ULL,0xc24b8b70d0f89791ULL,0xc76c51a30654be30ULL,0xd192e819d6ef5218ULL,0xd69906245565a910ULL,0xf40e35855771202aULL,0x106aa07032bbd1b8ULL,
0x19a4c116b8d2d0c8ULL,0x1e376c085141ab53ULL,0x2748774cdf8eeb99ULL,0x34b0bcb5e19b48a8ULL,0x391c0cb3c5c95a63ULL,0x4ed8aa4ae3418acbULL,0x5b9cca4f7763e373ULL,0x682e6ff3d6b2b8a3ULL,
0x748f82ee5defb2fcULL,0x78a5636f43172f60ULL,0x84c87814a1f0ab72ULL,0x8cc702081a6439ecULL,0x90befffa23631e28ULL,0xa4506cebde82bde9ULL,0xbef9a3f7b2c67915ULL,0xc67178f2e372532bULL,
0xca273eceea26619cULL,0xd186b8c721c0c207ULL,0xeada7dd6cde0eb1eULL,0xf57d4f7fee6ed178ULL,0x06f067aa72176fbaULL,0x0a637dc5a2c898a6ULL,0x113f9804bef90daeULL,0x1b710b35131c471bULL,
0x28db77f523047d84ULL,0x32caab7b40c72493ULL,0x3c9ebe0a15c9bebcULL,0x431d67c49c100d4cULL,0x4cc5d4becb3e42b6ULL,0x597f299cfc657e2aULL,0x5fcb6fab3ad6faecULL,0x6c44198c4a475817ULL};
#define ROR64(x, n) (((x) >> (n)) | ((x) << (64 - (n))))
static void sha512_block(Sha512 *c, const uint8_t *p) {
    uint64_t w[80], a, b, cc, d, e, f, g, h;
    for (int i = 0; i < 16; i++) { w[i] = 0; for (int j = 0; j < 8; j++) w[i] = (w[i] << 8) | p[8*i+j]; }
    for (int i = 16; i < 80; i++) {
        uint64_t s0 = ROR64(w[i-15], 1) ^ ROR64(w[i-15], 8) ^ (w[i-15] >> 7);
        uint64_t s1 = ROR64(w[i-2], 19) ^ ROR64(w[i-2], 61) ^ (w[i-2] >> 6);
        w[i] = w[i-16] + s0 + w[i-7] + s1;
    }
    a = c->h[0]; b = c->h[1]; cc = c->h[2]; d = c->h[3]; e = c->h[4]; f = c->h[5]; g = c->h[6]; h = c->h[7];
    for (int i = 0; i < 80; i++) {
        uint64_t S1 = ROR64(e, 14) ^ ROR64(e, 18) ^ ROR64(e, 41);
        uint64_t ch = (e & f) ^ (~e & g);
        uint64_t t1 = h + S1 + ch + K512[i] + w[i];
        uint64_t S0 = ROR64(a, 28) ^ ROR64(a, 34) ^ ROR64(a, 39);
        uint64_t mj = (a & b) ^ (a & cc) ^ (b & cc);
        uint64_t t2 = S0 + mj;
        h = g; g = f; f = e; e = d + t1; d = cc; cc = b; b = a; a = t1 + t2;
    }
    c->h[0] += a; c->h[1] += b; c->h[2] += cc; c->h[3] += d; c->h[4] += e; c->h[5] += f; c->h[6] += g; c->h[7] += h;
}
static void sha512_init(Sha512 *c) {
    static const uint64_t iv[8] = {0x6a09e667f3bcc908ULL,0xbb67ae8584caa73bULL,0x3c6ef372fe94f82bULL,0xa54ff53a5f1d36f1ULL,0x510e527fade682d1ULL,0x9b05688c2b3e6c1fULL,0x1f83d9abfb41bd6bULL,0x5be0cd19137e2179ULL};
    memcpy(c->h, iv, sizeof iv); c->len = 0; c->n = 0;
}
static void sha512_update(Sha512 *c, const uint8_t *d, size_t n) {
    c->len += n;
    while (n) {
        size_t t = 128 - c->n; if (t > n) t = n;
        memcpy(c->buf + c->n, d, t); c->n += t; d += t; n -= t;
        if (c->n == 128) { sha512_block(c, c->buf); c->n = 0; }
    }
}
static void sha512_final(Sha512 *c, uint8_t out[64]) {
    uint64_t bits = c->len * 8;
    uint8_t pad = 0x80; sha512_update(c, &pad, 1);
    uint8_t z = 0; while (c->n != 112) sha512_update(c, &z, 1);
    uint8_t l[16] = {0}; for (int i = 0; i < 8; i++) l[8 + i] = (uint8_t)(bits >> (56 - 8 * i));
    sha512_update(c, l, 16);
    for (int i = 0; i < 8; i++) for (int j = 0; j < 8; j++) out[8*i+j] = (uint8_t)(c->h[i] >> (56 - 8 * j));
}
static void sha512(const uint8_t *d, size_t n, uint8_t out[64]) { Sha512 c; sha512_init(&c); sha512_update(&c, d, n); sha512_final(&c, out); }

/* ============================ HMAC / HKDF ============================ */
void hmac256(const uint8_t *k, size_t kl, const uint8_t *d, size_t dl, uint8_t out[32]) {
    uint8_t kb[64] = {0}, ip[64], op[64], in[32];
    if (kl > 64) sha256(k, kl, kb); else memcpy(kb, k, kl);
    for (int i = 0; i < 64; i++) { ip[i] = kb[i] ^ 0x36; op[i] = kb[i] ^ 0x5c; }
    Sha256 c; sha256_init(&c); sha256_update(&c, ip, 64); sha256_update(&c, d, dl); sha256_final(&c, in);
    sha256_init(&c); sha256_update(&c, op, 64); sha256_update(&c, in, 32); sha256_final(&c, out);
}
static void hmac512(const uint8_t *k, size_t kl, const uint8_t *d, size_t dl, uint8_t out[64]) {
    uint8_t kb[128] = {0}, ip[128], op[128], in[64];
    if (kl > 128) sha512(k, kl, kb); else memcpy(kb, k, kl);
    for (int i = 0; i < 128; i++) { ip[i] = kb[i] ^ 0x36; op[i] = kb[i] ^ 0x5c; }
    Sha512 c; sha512_init(&c); sha512_update(&c, ip, 128); sha512_update(&c, d, dl); sha512_final(&c, in);
    sha512_init(&c); sha512_update(&c, op, 128); sha512_update(&c, in, 64); sha512_final(&c, out);
}
/* HKDF-SHA256 (RFC 5869); retorna 0 em sucesso (len <= 255*32) */
int hkdf256(const uint8_t *ikm, size_t il, const uint8_t *salt, size_t sl, const uint8_t *info, size_t nl, uint8_t *out, size_t len) {
    if (len > 255 * 32) return -1;
    uint8_t zeros[32] = {0}, prk[32];
    if (sl == 0) hmac256(zeros, 32, ikm, il, prk); else hmac256(salt, sl, ikm, il, prk);
    uint8_t t[32]; size_t tl = 0, pos = 0;
    uint8_t *buf = (uint8_t *)malloc(32 + nl + 1);
    for (uint8_t i = 1; pos < len; i++) {
        memcpy(buf, t, tl); memcpy(buf + tl, info, nl); buf[tl + nl] = i;
        hmac256(prk, 32, buf, tl + nl + 1, t); tl = 32;
        size_t c = len - pos < 32 ? len - pos : 32;
        memcpy(out + pos, t, c); pos += c;
    }
    free(buf);
    return 0;
}

/* ================================== AES ================================== */
static uint8_t SBOX[256], INVSBOX[256];
static int aes_ready = 0;
static uint8_t xtime(uint8_t x) { return (uint8_t)((x << 1) ^ ((x >> 7) * 0x1b)); }
static uint8_t gmul(uint8_t a, uint8_t b) {
    uint8_t r = 0;
    while (b) { if (b & 1) r ^= a; a = xtime(a); b >>= 1; }
    return r;
}
static void aes_tables(void) {
    if (aes_ready) return;
    uint8_t p = 1, q = 1;
    do {
        p = (uint8_t)(p ^ (p << 1) ^ ((p & 0x80) ? 0x1b : 0));
        q ^= (uint8_t)(q << 1); q ^= (uint8_t)(q << 2); q ^= (uint8_t)(q << 4);
        if (q & 0x80) q ^= 0x09;
        uint8_t x = (uint8_t)(q ^ ((q << 1) | (q >> 7)) ^ ((q << 2) | (q >> 6)) ^ ((q << 3) | (q >> 5)) ^ ((q << 4) | (q >> 4)));
        SBOX[p] = (uint8_t)(x ^ 0x63);
    } while (p != 1);
    SBOX[0] = 0x63;
    for (int i = 0; i < 256; i++) INVSBOX[SBOX[i]] = (uint8_t)i;
    aes_ready = 1;
}
typedef struct { uint8_t rk[15][16]; int rounds; } AesKey;
static int aes_setkey(AesKey *k, const uint8_t *key, size_t kl) {
    aes_tables();
    if (kl != 16 && kl != 24 && kl != 32) return -1;
    int nk = (int)kl / 4; k->rounds = nk + 6;
    uint8_t w[60][4];
    for (int i = 0; i < nk; i++) memcpy(w[i], key + 4 * i, 4);
    uint8_t rcon = 1;
    for (int i = nk; i < 4 * (k->rounds + 1); i++) {
        uint8_t t[4]; memcpy(t, w[i - 1], 4);
        if (i % nk == 0) {
            uint8_t x = t[0]; t[0] = (uint8_t)(SBOX[t[1]] ^ rcon); t[1] = SBOX[t[2]]; t[2] = SBOX[t[3]]; t[3] = SBOX[x];
            rcon = xtime(rcon);
        } else if (nk > 6 && i % nk == 4) {
            for (int j = 0; j < 4; j++) t[j] = SBOX[t[j]];
        }
        for (int j = 0; j < 4; j++) w[i][j] = (uint8_t)(w[i - nk][j] ^ t[j]);
    }
    for (int r = 0; r <= k->rounds; r++) for (int c = 0; c < 4; c++) memcpy(k->rk[r] + 4 * c, w[4 * r + c], 4);
    return 0;
}
static void aes_encrypt(const AesKey *k, const uint8_t in[16], uint8_t out[16]) {
    uint8_t s[16], t[16];
    for (int i = 0; i < 16; i++) s[i] = in[i] ^ k->rk[0][i];
    for (int r = 1; r <= k->rounds; r++) {
        for (int i = 0; i < 16; i++) t[i] = SBOX[s[i]];
        /* ShiftRows (estado em ordem de coluna) */
        uint8_t u[16];
        for (int c = 0; c < 4; c++) for (int row = 0; row < 4; row++) u[4 * c + row] = t[4 * ((c + row) % 4) + row];
        if (r != k->rounds) {
            for (int c = 0; c < 4; c++) {
                uint8_t *a = u + 4 * c, a0 = a[0], a1 = a[1], a2 = a[2], a3 = a[3];
                a[0] = (uint8_t)(xtime(a0) ^ (xtime(a1) ^ a1) ^ a2 ^ a3);
                a[1] = (uint8_t)(a0 ^ xtime(a1) ^ (xtime(a2) ^ a2) ^ a3);
                a[2] = (uint8_t)(a0 ^ a1 ^ xtime(a2) ^ (xtime(a3) ^ a3));
                a[3] = (uint8_t)((xtime(a0) ^ a0) ^ a1 ^ a2 ^ xtime(a3));
            }
        }
        for (int i = 0; i < 16; i++) s[i] = u[i] ^ k->rk[r][i];
    }
    memcpy(out, s, 16);
}
static void aes_decrypt(const AesKey *k, const uint8_t in[16], uint8_t out[16]) {
    uint8_t s[16], u[16];
    for (int i = 0; i < 16; i++) s[i] = in[i] ^ k->rk[k->rounds][i];
    for (int r = k->rounds - 1; r >= 0; r--) {
        /* InvShiftRows */
        for (int c = 0; c < 4; c++) for (int row = 0; row < 4; row++) u[4 * ((c + row) % 4) + row] = s[4 * c + row];
        for (int i = 0; i < 16; i++) s[i] = (uint8_t)(INVSBOX[u[i]] ^ k->rk[r][i]);
        if (r != 0) {
            for (int c = 0; c < 4; c++) {
                uint8_t *a = s + 4 * c, a0 = a[0], a1 = a[1], a2 = a[2], a3 = a[3];
                a[0] = (uint8_t)(gmul(a0, 14) ^ gmul(a1, 11) ^ gmul(a2, 13) ^ gmul(a3, 9));
                a[1] = (uint8_t)(gmul(a0, 9) ^ gmul(a1, 14) ^ gmul(a2, 11) ^ gmul(a3, 13));
                a[2] = (uint8_t)(gmul(a0, 13) ^ gmul(a1, 9) ^ gmul(a2, 14) ^ gmul(a3, 11));
                a[3] = (uint8_t)(gmul(a0, 11) ^ gmul(a1, 13) ^ gmul(a2, 9) ^ gmul(a3, 14));
            }
        }
    }
    memcpy(out, s, 16);
}

/* ---- CBC com PKCS7 ---- */
static uint8_t *cbc_encrypt(const uint8_t *key, size_t kl, const uint8_t iv[16], const uint8_t *d, size_t n, size_t *outlen) {
    AesKey k; if (aes_setkey(&k, key, kl)) return NULL;
    size_t pad = 16 - n % 16, tot = n + pad;
    uint8_t *o = (uint8_t *)malloc(tot);
    uint8_t prev[16], blk[16]; memcpy(prev, iv, 16);
    for (size_t i = 0; i < tot; i += 16) {
        for (int j = 0; j < 16; j++) { size_t idx = i + (size_t)j; blk[j] = (uint8_t)((idx < n ? d[idx] : pad) ^ prev[j]); }
        aes_encrypt(&k, blk, o + i); memcpy(prev, o + i, 16);
    }
    *outlen = tot; return o;
}
static uint8_t *cbc_decrypt(const uint8_t *key, size_t kl, const uint8_t iv[16], const uint8_t *d, size_t n, size_t *outlen) {
    AesKey k; if (aes_setkey(&k, key, kl) || n == 0 || n % 16) return NULL;
    uint8_t *o = (uint8_t *)malloc(n);
    uint8_t prev[16], blk[16]; memcpy(prev, iv, 16);
    for (size_t i = 0; i < n; i += 16) {
        aes_decrypt(&k, d + i, blk);
        for (int j = 0; j < 16; j++) o[i + (size_t)j] = (uint8_t)(blk[j] ^ prev[j]);
        memcpy(prev, d + i, 16);
    }
    uint8_t pad = o[n - 1];
    if (pad == 0 || pad > 16 || pad > n) { free(o); return NULL; }
    for (size_t i = 0; i < pad; i++) if (o[n - 1 - i] != pad) { free(o); return NULL; }
    *outlen = n - pad; return o;
}

/* ---- GCM ---- */
static void gf_mult(uint8_t x[16], const uint8_t h[16]) {
    uint8_t z[16] = {0}, v[16]; memcpy(v, h, 16);
    for (int i = 0; i < 128; i++) {
        if ((x[i / 8] >> (7 - i % 8)) & 1) for (int j = 0; j < 16; j++) z[j] ^= v[j];
        int lsb = v[15] & 1;
        for (int j = 15; j > 0; j--) v[j] = (uint8_t)((v[j] >> 1) | (v[j - 1] << 7));
        v[0] >>= 1;
        if (lsb) v[0] ^= 0xe1;
    }
    memcpy(x, z, 16);
}
static void ghash(uint8_t y[16], const uint8_t h[16], const uint8_t *d, size_t n) {
    for (size_t i = 0; i < n; i += 16) {
        size_t c = n - i < 16 ? n - i : 16;
        for (size_t j = 0; j < c; j++) y[j] ^= d[i + j];
        gf_mult(y, h);
    }
}
static void inc32(uint8_t cb[16]) { for (int i = 15; i >= 12; i--) if (++cb[i]) break; }
/* cifra/decifra (CTR) e calcula a tag; encrypt=1: d e plain -> out cifrado; encrypt=0: d e cifrado */
int gcm_run(const uint8_t *key, size_t kl, const uint8_t *iv, size_t ivl, const uint8_t *aad, size_t al,
                   const uint8_t *d, size_t n, uint8_t *out, uint8_t tag[16], int encrypt) {
    AesKey k; if (aes_setkey(&k, key, kl)) return -1;
    uint8_t h[16] = {0}, zero[16] = {0}; aes_encrypt(&k, zero, h);
    uint8_t j0[16] = {0};
    if (ivl == 12) { memcpy(j0, iv, 12); j0[15] = 1; }
    else {
        uint8_t y[16] = {0}; ghash(y, h, iv, ivl);
        uint8_t l[16] = {0}; uint64_t b = (uint64_t)ivl * 8; for (int i = 0; i < 8; i++) l[8 + i] = (uint8_t)(b >> (56 - 8 * i));
        ghash(y, h, l, 16); memcpy(j0, y, 16);
    }
    uint8_t cb[16]; memcpy(cb, j0, 16);
    for (size_t i = 0; i < n; i += 16) {
        inc32(cb);
        uint8_t ks[16]; aes_encrypt(&k, cb, ks);
        size_t c = n - i < 16 ? n - i : 16;
        for (size_t j = 0; j < c; j++) out[i + j] = (uint8_t)(d[i + j] ^ ks[j]);
    }
    uint8_t y[16] = {0};
    ghash(y, h, aad, al);
    ghash(y, h, encrypt ? out : d, n);
    uint8_t l[16] = {0}; uint64_t ab = (uint64_t)al * 8, cbits = (uint64_t)n * 8;
    for (int i = 0; i < 8; i++) { l[i] = (uint8_t)(ab >> (56 - 8 * i)); l[8 + i] = (uint8_t)(cbits >> (56 - 8 * i)); }
    ghash(y, h, l, 16);
    uint8_t ek[16]; aes_encrypt(&k, j0, ek);
    for (int i = 0; i < 16; i++) tag[i] = (uint8_t)(y[i] ^ ek[i]);
    return 0;
}

/* ================================== X25519 ================================== */
typedef int64_t gf[16];
static const gf C121665 = {0xDB41, 1};
static void car25519(gf o) {
    for (int i = 0; i < 16; i++) {
        o[i] += (1LL << 16);
        int64_t c = o[i] >> 16;
        o[(i + 1) * (i < 15)] += c - 1 + 37 * (c - 1) * (i == 15);
        o[i] -= c << 16;
    }
}
static void sel25519(gf p, gf q, int b) {
    int64_t c = ~((int64_t)b - 1);
    for (int i = 0; i < 16; i++) { int64_t t = c & (p[i] ^ q[i]); p[i] ^= t; q[i] ^= t; }
}
static void pack25519(uint8_t *o, const gf n) {
    gf m, t;
    for (int i = 0; i < 16; i++) t[i] = n[i];
    car25519(t); car25519(t); car25519(t);
    for (int j = 0; j < 2; j++) {
        m[0] = t[0] - 0xffed;
        for (int i = 1; i < 15; i++) { m[i] = t[i] - 0xffff - ((m[i - 1] >> 16) & 1); m[i - 1] &= 0xffff; }
        m[15] = t[15] - 0x7fff - ((m[14] >> 16) & 1);
        int b = (int)((m[15] >> 16) & 1);
        m[14] &= 0xffff;
        sel25519(t, m, 1 - b);
    }
    for (int i = 0; i < 16; i++) { o[2 * i] = (uint8_t)(t[i] & 0xff); o[2 * i + 1] = (uint8_t)(t[i] >> 8); }
}
static void unpack25519(gf o, const uint8_t *n) {
    for (int i = 0; i < 16; i++) o[i] = n[2 * i] + ((int64_t)n[2 * i + 1] << 8);
    o[15] &= 0x7fff;
}
static void fA(gf o, const gf a, const gf b) { for (int i = 0; i < 16; i++) o[i] = a[i] + b[i]; }
static void fZ(gf o, const gf a, const gf b) { for (int i = 0; i < 16; i++) o[i] = a[i] - b[i]; }
static void fM(gf o, const gf a, const gf b) {
    int64_t t[31];
    for (int i = 0; i < 31; i++) t[i] = 0;
    for (int i = 0; i < 16; i++) for (int j = 0; j < 16; j++) t[i + j] += a[i] * b[j];
    for (int i = 0; i < 15; i++) t[i] += 38 * t[i + 16];
    for (int i = 0; i < 16; i++) o[i] = t[i];
    car25519(o); car25519(o);
}
static void fS(gf o, const gf a) { fM(o, a, a); }
static void inv25519(gf o, const gf in) {
    gf c;
    for (int a = 0; a < 16; a++) c[a] = in[a];
    for (int a = 253; a >= 0; a--) { fS(c, c); if (a != 2 && a != 4) fM(c, c, in); }
    for (int a = 0; a < 16; a++) o[a] = c[a];
}
void x25519(uint8_t q[32], const uint8_t n[32], const uint8_t p[32]) {
    uint8_t z[32]; int64_t x[80]; gf a, b, c, d, e, f;
    for (int i = 0; i < 31; i++) z[i] = n[i];
    z[31] = (n[31] & 127) | 64; z[0] &= 248;
    unpack25519(x, p);
    for (int i = 0; i < 16; i++) { b[i] = x[i]; d[i] = a[i] = c[i] = 0; }
    a[0] = d[0] = 1;
    for (int i = 254; i >= 0; --i) {
        int r = (z[i >> 3] >> (i & 7)) & 1;
        sel25519(a, b, r); sel25519(c, d, r);
        fA(e, a, c); fZ(a, a, c); fA(c, b, d); fZ(b, b, d);
        fS(d, e); fS(f, a); fM(a, c, a); fM(c, b, e);
        fA(e, a, c); fZ(a, a, c); fS(b, a); fZ(c, d, f);
        fM(a, c, C121665); fA(a, a, d); fM(c, c, a); fM(a, d, f);
        fM(d, b, x); fS(b, e);
        sel25519(a, b, r); sel25519(c, d, r);
    }
    for (int i = 0; i < 16; i++) { x[i + 16] = a[i]; x[i + 32] = c[i]; x[i + 48] = b[i]; x[i + 64] = d[i]; }
    inv25519((int64_t *)(x + 32), (int64_t *)(x + 32));
    fM((int64_t *)(x + 16), (int64_t *)(x + 16), (int64_t *)(x + 32));
    pack25519(q, (int64_t *)(x + 16));
}

/* ================================== HMAC-SHA256 autenticacao de mensagens ==================================
 *
 * Autenticacao de mensagens usando HMAC-SHA256. Fornece integridade e
 * autenticacao para mensagens cifradas com OpenPGP.
 *
 * Fluxo:
 *   1. Gerar chave secreta aleatoria (32 bytes)
 *   2. HMAC-SHA256(chave, mensagem) = assinatura
 *   3. Verificar: recomputar HMAC e comparar
 * ============================================================================================ */

#define ARG_STR(i) (argc > (i) && args[i].type == NG_VAL_STRING ? args[i].as.string : NULL)
static NGValue ret_hex(const uint8_t *b, size_t n);

/* ---- HMAC-SHA256 assinatura de mensagem ---- */
static NGValue f_hmac_assinar(NGInterpreter *in, NGValue *args, size_t argc) {
    (void)in;
    const char *chave_hex = ARG_STR(0), *msg_hex = ARG_STR(1);
    if (!chave_hex || !msg_hex) return ng_val_null();
    size_t kl, ml;
    uint8_t *chave = hex_decode(chave_hex, &kl), *msg = hex_decode(msg_hex, &ml);
    if (!chave || !msg) { free(chave); free(msg); return ng_val_null(); }
    uint8_t mac[32];
    hmac256(chave, kl, msg, ml, mac);
    free(chave); free(msg);
    return ret_hex(mac, 32);
}

/* ---- HMAC-SHA256 verificacao de assinatura ---- */
static NGValue f_hmac_verificar(NGInterpreter *in, NGValue *args, size_t argc) {
    (void)in;
    const char *chave_hex = ARG_STR(0), *sig_hex = ARG_STR(1), *msg_hex = ARG_STR(2);
    if (!chave_hex || !sig_hex || !msg_hex) return ng_val_null();
    size_t kl, sl, ml;
    uint8_t *chave = hex_decode(chave_hex, &kl), *sig = hex_decode(sig_hex, &sl), *msg = hex_decode(msg_hex, &ml);
    if (!chave || !sig || !msg || sl != 32) { free(chave); free(sig); free(msg); return ng_val_null(); }
    uint8_t mac[32];
    hmac256(chave, kl, msg, ml, mac);
    int ok = 1;
    for (int i = 0; i < 32; i++) if (mac[i] != sig[i]) ok = 0;
    free(chave); free(sig); free(msg);
    return ng_val_string_take(ok ? strdup("true") : strdup("false"));
}

/* ================================== OpenPGP E2EE completo ==================================
 *
 * Formato do pacote OpenPGP (tudo em HEX na NG):
 *
 *   0x04 | versao(1) | flags(1) | key_id_dest[8] | n_dest(1) |
 *   para cada destinatario:
 *     pubEfemera[32] | nonce[12] | chave_sessao_cifrada[32] | tagGCM[16]
 *   nonce_dados[12] | dados_cifrados[N] | tag_dados[16]
 *
 * Fluxo de cifragem:
 *   1. Gera chave de sessao aleatoria (AES-256).
 *   2. Para cada destinatario:
 *      a. Gera par X25519 efemero (privE, pubE).
 *      b. Segredo compartilhado = X25519(privE, pubDestino).
 *      c. Chave por destinatario = HKDF-SHA256(segredo, salt=pubE||pubDestino,
 *                                             info="ng-openpgp-v1", 32).
 *      d. Cifra a chave de sessao com AES-GCM (chave por dest, nonce aleatorio,
 *         AAD=pubE||pubDestino).
 *   3. Cifra os dados com AES-GCM usando a chave de sessao e um nonce aleatorio,
 *      com AAD = bloco do destinatario (bind entre chave de sessao e destinatario).
 *
 * Fluxo de decifragem:
 *   1. Le o pacote, tenta decifrar cada bloco de destinatario com a chave privada.
 *   2. Recalcula segredo compartilhado e chave por destinatario.
 *   3. Decifra a chave de sessao com AES-GCM.
 *   4. Decifra os dados com a chave de sessao.
 * ============================================================================================ */

#define OPENPGP_VER       0x04
#define KEY_ID_LEN        8u
#define NONCE_LEN         12u
#define TAG_LEN           16u
#define SESSION_KEY_LEN   32u
#define PUBKEY_LEN        32u
#define RECIPIENT_BLK_LEN (PUBKEY_LEN + NONCE_LEN + SESSION_KEY_LEN + TAG_LEN) /* 92 bytes */

static int openpgp_rand_bytes(uint8_t *b, size_t n) {
    FILE *f = fopen("/dev/urandom", "rb");
    if (!f) return 0;
    int ok = (int)(fread(b, 1, n, f) == n);
    fclose(f);
    return ok;
}

/* key_id = primeiros 8 bytes da chave publica */
static void openpgp_key_id(const uint8_t pub[32], uint8_t kid[8]) {
    memcpy(kid, pub, 8);
}

/* cifra a chave de sessao para um destinatario.
   Saida: pubE[32] | nonce[12] | ct[32] | tag[16] = 92 bytes */
static int openpgp_encrypt_for_recipient(
    const uint8_t session_key[SESSION_KEY_LEN],
    const uint8_t pub_dest[PUBKEY_LEN],
    uint8_t out[RECIPIENT_BLK_LEN]) {
    uint8_t priv_e[32], pub_e[PUBKEY_LEN], base[PUBKEY_LEN] = {9};
    if (!openpgp_rand_bytes(priv_e, 32)) return -1;
    priv_e[0] &= 248; priv_e[31] &= 127; priv_e[31] |= 64;
    x25519(pub_e, priv_e, base);

    uint8_t segredo[32];
    x25519(segredo, priv_e, pub_dest);

    uint8_t salt[PUBKEY_LEN * 2];
    memcpy(salt, pub_e, PUBKEY_LEN);
    memcpy(salt + PUBKEY_LEN, pub_dest, PUBKEY_LEN);

    uint8_t chave[SESSION_KEY_LEN];
    if (hkdf256(segredo, 32, salt, sizeof(salt),
                (const uint8_t *)"ng-openpgp-v1", 13, chave, 32) != 0)
        return -1;

    uint8_t nonce[NONCE_LEN];
    if (!openpgp_rand_bytes(nonce, NONCE_LEN)) return -1;

    uint8_t aad[PUBKEY_LEN * 2];
    memcpy(aad, pub_e, PUBKEY_LEN);
    memcpy(aad + PUBKEY_LEN, pub_dest, PUBKEY_LEN);

    uint8_t tag[TAG_LEN];
    if (gcm_run(chave, 32, nonce, NONCE_LEN, aad, sizeof(aad),
                session_key, SESSION_KEY_LEN,
                out + PUBKEY_LEN + NONCE_LEN, tag, 1) != 0)
        return -1;

    /* layout: pubE[32] | nonce[12] | ct[32] | tag[16] */
    memcpy(out, pub_e, PUBKEY_LEN);
    memcpy(out + PUBKEY_LEN, nonce, NONCE_LEN);
    memcpy(out + PUBKEY_LEN + NONCE_LEN + SESSION_KEY_LEN, tag, TAG_LEN);
    return 0;
}

/* decifra a chave de sessao de um bloco de destinatario (92 bytes) */
static int openpgp_decrypt_recipient(
    const uint8_t priv[PUBKEY_LEN],
    const uint8_t blk[RECIPIENT_BLK_LEN],
    uint8_t session_key[SESSION_KEY_LEN]) {
    const uint8_t *pub_e = blk;
    const uint8_t *nonce = blk + PUBKEY_LEN;
    const uint8_t *ct = blk + PUBKEY_LEN + NONCE_LEN;
    const uint8_t *tag = blk + PUBKEY_LEN + NONCE_LEN + SESSION_KEY_LEN;

    uint8_t segredo[32];
    x25519(segredo, priv, pub_e);

    /* reconstruir pub_dest a partir da privada */
    uint8_t base[PUBKEY_LEN] = {9};
    uint8_t pub_dest[PUBKEY_LEN];
    x25519(pub_dest, priv, base);

    uint8_t salt[PUBKEY_LEN * 2];
    memcpy(salt, pub_e, PUBKEY_LEN);
    memcpy(salt + PUBKEY_LEN, pub_dest, PUBKEY_LEN);

    uint8_t chave[SESSION_KEY_LEN];
    if (hkdf256(segredo, 32, salt, sizeof(salt),
                (const uint8_t *)"ng-openpgp-v1", 13, chave, 32) != 0)
        return -1;

    uint8_t aad[PUBKEY_LEN * 2];
    memcpy(aad, pub_e, PUBKEY_LEN);
    memcpy(aad + PUBKEY_LEN, pub_dest, PUBKEY_LEN);

    /* gcm_run devolve a tag CALCULADA em computed; compara com a tag do pacote
       em tempo constante (sem sobrescrever o pacote). */
    uint8_t computed[TAG_LEN];
    if (gcm_run(chave, 32, nonce, NONCE_LEN, aad, sizeof(aad),
                ct, SESSION_KEY_LEN, session_key, computed, 0) != 0)
        return -1;
    uint8_t diff = 0;
    for (size_t i = 0; i < TAG_LEN; i++) diff |= (uint8_t)(computed[i] ^ tag[i]);
    return diff == 0 ? 0 : -1;
}

static NGValue ret_hex(const uint8_t *b, size_t n) { return ng_val_string_take(hex_encode(b, n)); }

static NGValue f_sha256(NGInterpreter *in, NGValue *args, size_t argc) {
    (void)in; const char *h = ARG_STR(0); size_t n; if (!h) return ng_val_null();
    uint8_t *d = hex_decode(h, &n); if (!d) return ng_val_null();
    uint8_t o[32]; sha256(d, n, o); free(d); return ret_hex(o, 32);
}
static NGValue f_sha512(NGInterpreter *in, NGValue *args, size_t argc) {
    (void)in; const char *h = ARG_STR(0); size_t n; if (!h) return ng_val_null();
    uint8_t *d = hex_decode(h, &n); if (!d) return ng_val_null();
    uint8_t o[64]; sha512(d, n, o); free(d); return ret_hex(o, 64);
}
static NGValue hmac_generic(NGValue *args, size_t argc, int big) {
    const char *hk = ARG_STR(0), *hd = ARG_STR(1); if (!hk || !hd) return ng_val_null();
    size_t kl, dl; uint8_t *k = hex_decode(hk, &kl), *d = hex_decode(hd, &dl);
    if (!k || !d) { free(k); free(d); return ng_val_null(); }
    uint8_t o[64];
    if (big) hmac512(k, kl, d, dl, o); else hmac256(k, kl, d, dl, o);
    free(k); free(d); return ret_hex(o, big ? 64 : 32);
}
static NGValue f_hmac256(NGInterpreter *in, NGValue *args, size_t argc) { (void)in; return hmac_generic(args, argc, 0); }
static NGValue f_hmac512(NGInterpreter *in, NGValue *args, size_t argc) { (void)in; return hmac_generic(args, argc, 1); }

static NGValue f_hkdf(NGInterpreter *in, NGValue *args, size_t argc) {
    (void)in;
    const char *a = ARG_STR(0), *b = ARG_STR(1), *c = ARG_STR(2);
    if (!a || !b || !c || argc < 4 || args[3].type != NG_VAL_NUMBER) return ng_val_null();
    size_t il, sl, nl; uint8_t *ikm = hex_decode(a, &il), *salt = hex_decode(b, &sl), *info = hex_decode(c, &nl);
    size_t len = (size_t)args[3].as.number;
    NGValue r = ng_val_null();
    if (ikm && salt && info && len > 0 && len <= 255 * 32) {
        uint8_t *o = (uint8_t *)malloc(len);
        if (hkdf256(ikm, il, salt, sl, info, nl, o, len) == 0) r = ret_hex(o, len);
        free(o);
    }
    free(ikm); free(salt); free(info); return r;
}

static NGValue gcm_fn(NGValue *args, size_t argc, int encrypt) {
    const char *hk = ARG_STR(0), *hi = ARG_STR(1), *hd = ARG_STR(2), *ha = argc > 3 && args[3].type == NG_VAL_STRING ? args[3].as.string : "";
    if (!hk || !hi || !hd) return ng_val_null();
    size_t kl, il, dl, al;
    uint8_t *k = hex_decode(hk, &kl), *iv = hex_decode(hi, &il), *d = hex_decode(hd, &dl), *aad = hex_decode(ha, &al);
    NGValue r = ng_val_null();
    if (k && iv && d && aad && il > 0) {
        uint8_t tag[16];
        if (encrypt) {
            uint8_t *o = (uint8_t *)malloc(dl + 16);
            if (gcm_run(k, kl, iv, il, aad, al, d, dl, o, tag, 1) == 0) { memcpy(o + dl, tag, 16); r = ret_hex(o, dl + 16); }
            free(o);
        } else if (dl >= 16) {
            size_t cl = dl - 16;
            uint8_t *o = (uint8_t *)malloc(cl + 1);
            if (gcm_run(k, kl, iv, il, aad, al, d, cl, o, tag, 0) == 0) {
                uint8_t diff = 0; for (int i = 0; i < 16; i++) diff |= (uint8_t)(tag[i] ^ d[cl + (size_t)i]);
                if (diff == 0) r = ret_hex(o, cl);
            }
            free(o);
        }
    }
    free(k); free(iv); free(d); free(aad); return r;
}
static NGValue f_gcm_enc(NGInterpreter *in, NGValue *args, size_t argc) { (void)in; return gcm_fn(args, argc, 1); }
static NGValue f_gcm_dec(NGInterpreter *in, NGValue *args, size_t argc) { (void)in; return gcm_fn(args, argc, 0); }

static NGValue cbc_fn(NGValue *args, size_t argc, int encrypt) {
    const char *hk = ARG_STR(0), *hi = ARG_STR(1), *hd = ARG_STR(2);
    if (!hk || !hi || !hd) return ng_val_null();
    size_t kl, il, dl; uint8_t *k = hex_decode(hk, &kl), *iv = hex_decode(hi, &il), *d = hex_decode(hd, &dl);
    NGValue r = ng_val_null();
    if (k && iv && d && il == 16) {
        size_t ol; uint8_t *o = encrypt ? cbc_encrypt(k, kl, iv, d, dl, &ol) : cbc_decrypt(k, kl, iv, d, dl, &ol);
        if (o) { r = ret_hex(o, ol); free(o); }
    }
    free(k); free(iv); free(d); return r;
}
static NGValue f_cbc_enc(NGInterpreter *in, NGValue *args, size_t argc) { (void)in; return cbc_fn(args, argc, 1); }
static NGValue f_cbc_dec(NGInterpreter *in, NGValue *args, size_t argc) { (void)in; return cbc_fn(args, argc, 0); }

static NGValue f_x25519(NGInterpreter *in, NGValue *args, size_t argc) {
    (void)in; const char *a = ARG_STR(0), *b = ARG_STR(1); if (!a || !b) return ng_val_null();
    size_t al, bl; uint8_t *p = hex_decode(a, &al), *q = hex_decode(b, &bl);
    NGValue r = ng_val_null();
    if (p && q && al == 32 && bl == 32) { uint8_t o[32]; x25519(o, p, q); r = ret_hex(o, 32); }
    free(p); free(q); return r;
}
static NGValue f_x25519_pub(NGInterpreter *in, NGValue *args, size_t argc) {
    (void)in; const char *a = ARG_STR(0); if (!a) return ng_val_null();
    size_t al; uint8_t *p = hex_decode(a, &al); NGValue r = ng_val_null();
    if (p && al == 32) { uint8_t base[32] = {9}, o[32]; x25519(o, p, base); r = ret_hex(o, 32); }
    free(p); return r;
}
static NGValue f_aleatorio(NGInterpreter *in, NGValue *args, size_t argc) {
    (void)in; if (argc < 1 || args[0].type != NG_VAL_NUMBER) return ng_val_null();
    size_t n = (size_t)args[0].as.number; if (n == 0 || n > 65536) return ng_val_null();
    uint8_t *b = (uint8_t *)malloc(n);
    FILE *f = fopen("/dev/urandom", "rb");
    if (!f || fread(b, 1, n, f) != n) { if (f) fclose(f); free(b); return ng_val_null(); }
    fclose(f);
    NGValue r = ret_hex(b, n); free(b); return r;
}
static NGValue f_txt2hex(NGInterpreter *in, NGValue *args, size_t argc) {
    (void)in; const char *s = ARG_STR(0); if (!s) return ng_val_null();
    return ret_hex((const uint8_t *)s, strlen(s));
}
static NGValue f_hex2txt(NGInterpreter *in, NGValue *args, size_t argc) {
    (void)in; const char *s = ARG_STR(0); if (!s) return ng_val_null();
    size_t n; uint8_t *d = hex_decode(s, &n); if (!d) return ng_val_null();
    char *o = (char *)malloc(n + 1); memcpy(o, d, n); o[n] = 0; free(d);
    return ng_val_string_take(o);
}
static NGValue f_hex2b64(NGInterpreter *in, NGValue *args, size_t argc) {
    (void)in; const char *s = ARG_STR(0); if (!s) return ng_val_null();
    size_t n; uint8_t *d = hex_decode(s, &n); if (!d) return ng_val_null();
    char *o = b64_encode(d, n); free(d); return ng_val_string_take(o);
}
static NGValue f_b642hex(NGInterpreter *in, NGValue *args, size_t argc) {
    (void)in; const char *s = ARG_STR(0); if (!s) return ng_val_null();
    size_t n; uint8_t *d = b64_decode(s, &n); if (!d) return ng_val_null();
    NGValue r = ret_hex(d, n); free(d); return r;
}

static NGValue f_openpgp_gerar_par(NGInterpreter *in, NGValue *args, size_t argc) {
    (void)in; (void)args; (void)argc;
    uint8_t priv[32], pub[32], kid[8], base[32] = {9};
    if (!openpgp_rand_bytes(priv, 32)) return ng_val_null();
    priv[0] &= 248; priv[31] &= 127; priv[31] |= 64;   /* clamp X25519 */
    x25519(pub, priv, base);
    openpgp_key_id(pub, kid);
    NGTable *r = ng_table_new(3);
    ng_table_set(r, "privada", ng_val_string_take(hex_encode(priv, 32)));
    ng_table_set(r, "publica", ng_val_string_take(hex_encode(pub, 32)));
    ng_table_set(r, "key_id", ng_val_string_take(hex_encode(kid, 8)));
    return ng_val_table(r);
}

static NGValue f_openpgp_cifrar(NGInterpreter *in, NGValue *args, size_t argc) {
    (void)in;
    const char *pubh = ARG_STR(0), *dh = ARG_STR(1);
    if (!pubh || !dh) return ng_val_null();
    size_t publ, dl;
    uint8_t *pub = hex_decode(pubh, &publ), *d = hex_decode(dh, &dl);
    if (!pub || !d || publ != 32) { free(pub); free(d); return ng_val_null(); }

    /* chave de sessao aleatoria */
    uint8_t session_key[SESSION_KEY_LEN];
    if (!openpgp_rand_bytes(session_key, SESSION_KEY_LEN)) {
        free(pub); free(d); return ng_val_null();
    }

    /* cifra a chave de sessao para o destinatario */
    uint8_t recipient_blk[RECIPIENT_BLK_LEN];
    if (openpgp_encrypt_for_recipient(session_key, pub, recipient_blk) != 0) {
        free(pub); free(d); return ng_val_null();
    }

    /* cifra os dados com a chave de sessao */
    uint8_t nonce[NONCE_LEN];
    if (!openpgp_rand_bytes(nonce, NONCE_LEN)) {
        free(pub); free(d); return ng_val_null();
    }
    uint8_t *data_ct = (uint8_t *)malloc(dl > 0 ? dl : 1);
    uint8_t data_tag[TAG_LEN];
    int ok = 0;
    if (data_ct &&
        gcm_run(session_key, 32, nonce, NONCE_LEN,
                recipient_blk, RECIPIENT_BLK_LEN,   /* AAD = bloco do destinatario */
                d, dl, data_ct, data_tag, 1) == 0) {
        ok = 1;
    }

    uint8_t *pacote = NULL;
    size_t plen = 0;
    if (ok) {
        /* layout: 0x04 | ver(1) | flags(1) | key_id[8] | n_dest(1) |
           bloco_dest[92] | nonce_dados[12] | ct[N] | tag[16] */
        uint8_t flags = 0x00;
        plen = 1 + 1 + 1 + KEY_ID_LEN + 1 + RECIPIENT_BLK_LEN + NONCE_LEN + dl + TAG_LEN;
        pacote = (uint8_t *)malloc(plen);
        if (pacote) {
            size_t off = 0;
            pacote[off++] = OPENPGP_VER;
            pacote[off++] = flags;
            uint8_t kid[8]; openpgp_key_id(pub, kid);
            memcpy(pacote + off, kid, KEY_ID_LEN); off += KEY_ID_LEN;
            pacote[off++] = 1;  /* n_dest = 1 */
            memcpy(pacote + off, recipient_blk, RECIPIENT_BLK_LEN); off += RECIPIENT_BLK_LEN;
            memcpy(pacote + off, nonce, NONCE_LEN); off += NONCE_LEN;
            memcpy(pacote + off, data_ct, dl); off += dl;
            memcpy(pacote + off, data_tag, TAG_LEN); off += TAG_LEN;
            plen = off;
        }
    }

    free(data_ct);
    free(pub);
    free(d);
    if (!ok || !pacote) { free(pacote); return ng_val_null(); }
    NGValue r = ret_hex(pacote, plen);
    free(pacote);
    return r;
}

static NGValue f_openpgp_decifrar(NGInterpreter *in, NGValue *args, size_t argc) {
    (void)in;
    const char *privh = ARG_STR(0), *pach = ARG_STR(1);
    if (!privh || !pach) return ng_val_null();
    size_t privl, pl;
    uint8_t *priv = hex_decode(privh, &privl), *pacote = hex_decode(pach, &pl);
    if (!priv || !pacote || privl != 32) { free(priv); free(pacote); return ng_val_null(); }

    if (pl < 1 + 1 + KEY_ID_LEN + 1 + RECIPIENT_BLK_LEN + NONCE_LEN + TAG_LEN) {
        free(priv); free(pacote); return ng_val_null();
    }
    size_t off = 0;
    uint8_t ver = pacote[off++];
    if (ver != OPENPGP_VER) { free(priv); free(pacote); return ng_val_null(); }
    uint8_t flags = pacote[off++];  /* reserva para futuro */
    (void)flags;
    off += KEY_ID_LEN;
    uint8_t n_dest = pacote[off++];

    /* reconstruir pub_dest a partir da privada */
    uint8_t base[PUBKEY_LEN] = {9};
    uint8_t pub_dest[PUBKEY_LEN];
    x25519(pub_dest, priv, base);

    /* Blocos de destinatario comecam em off; os dados ficam depois de TODOS
       os blocos. O AAD dos dados e SEMPRE o primeiro bloco (multi-destinatario
       consistente: qualquer destinatario decifra com o mesmo AAD). */
    size_t blocks_off = off;
    if (n_dest == 0) { free(priv); free(pacote); return ng_val_null(); }
    if (blocks_off + (size_t)n_dest * RECIPIENT_BLK_LEN + NONCE_LEN + TAG_LEN + 1 > pl) {
        free(priv); free(pacote); return ng_val_null();
    }

    /* tentar decifrar cada bloco de destinatario ate encontrar um valido */
    uint8_t session_key[SESSION_KEY_LEN];
    int found = 0;
    for (uint8_t i = 0; i < n_dest && !found; i++) {
        size_t boff = blocks_off + (size_t)i * RECIPIENT_BLK_LEN;
        if (openpgp_decrypt_recipient(priv, pacote + boff, session_key) == 0) {
            found = 1;
        }
    }
    if (!found) { free(priv); free(pacote); return ng_val_null(); }

    const uint8_t *aad_blk = pacote + blocks_off;
    size_t aablen = RECIPIENT_BLK_LEN;
    off = blocks_off + (size_t)n_dest * RECIPIENT_BLK_LEN;

    /* agora off aponta para nonce_dados[12] | ct[N] | tag[16] */
    if (off + NONCE_LEN > pl) { free(priv); free(pacote); return ng_val_null(); }
    const uint8_t *data_nonce = pacote + off; off += NONCE_LEN;

    size_t data_ct_len = pl - off - TAG_LEN;
    if (off + data_ct_len + TAG_LEN != pl) {
        free(priv); free(pacote); return ng_val_null();
    }
    const uint8_t *data_ct = pacote + off;
    const uint8_t *data_tag = pacote + off + data_ct_len;

    uint8_t *claro = (uint8_t *)malloc(data_ct_len > 0 ? data_ct_len : 1);
    NGValue r = ng_val_null();
    uint8_t computed[TAG_LEN];
    if (claro &&
        gcm_run(session_key, 32, data_nonce, NONCE_LEN,
                aad_blk, aablen, data_ct, data_ct_len, claro, computed, 0) == 0) {
        uint8_t diff = 0;
        for (size_t i = 0; i < TAG_LEN; i++) diff |= (uint8_t)(computed[i] ^ data_tag[i]);
        if (diff == 0) r = ret_hex(claro, data_ct_len);
    }
    free(claro);
    free(priv);
    free(pacote);
    return r;
}

/* ============================ OpenSSL (AES-256-GCM / HMAC / Convite 26) ============================ */
static const char INVITE_ALPHA[33] = "ABCDEFGHJKLMNPQRSTUVWXYZ23456789"; /* 32 chars, sem 0/O/1/I */
#define INVITE_RAW_LEN 26

static char *normalize_invite_key_26(const char *in) {
    if (!in) return NULL;
    char *out = (char *)malloc(INVITE_RAW_LEN + 1);
    if (!out) return NULL;
    size_t n = 0;
    for (size_t i = 0; in[i] != '\0'; i++) {
        unsigned char c = (unsigned char)in[i];
        if (c == '-' || c == ' ' || c == '\t' || c == '\r' || c == '\n') continue;
        if (!isalnum(c)) { free(out); return NULL; }
        if (n >= INVITE_RAW_LEN) { free(out); return NULL; }
        out[n++] = (char)toupper(c);
    }
    if (n != INVITE_RAW_LEN) { free(out); return NULL; }
    out[INVITE_RAW_LEN] = '\0';
    return out;
}

static char *format_invite_key_26(const char *raw26) {
    if (!raw26 || strlen(raw26) != INVITE_RAW_LEN) return NULL;
    /* Formato estilo Office com 26 caracteres: XXXXX-XXXXX-XXXXX-XXXXX-XXXXXX (5+5+5+5+6 = 26) */
    char *fmt = (char *)malloc(INVITE_RAW_LEN + 4 + 1);
    if (!fmt) return NULL;
    size_t o = 0;
    for (size_t i = 0; i < INVITE_RAW_LEN; i++) {
        if (i == 5 || i == 10 || i == 15 || i == 20) fmt[o++] = '-';
        fmt[o++] = raw26[i];
    }
    fmt[o] = '\0';
    return fmt;
}

static NGValue f_openssl_disponivel(NGInterpreter *in, NGValue *args, size_t argc) {
    (void)in; (void)args; (void)argc;
#ifdef NG_HAS_OPENSSL
    return ng_val_bool(true);
#else
    return ng_val_bool(false);
#endif
}

static NGValue f_openssl_normalizar_26(NGInterpreter *in, NGValue *args, size_t argc) {
    (void)in;
    const char *s = ARG_STR(0);
    if (!s) return ng_val_null();
    char *norm = normalize_invite_key_26(s);
    if (!norm) return ng_val_null();
    return ng_val_string_take(norm);
}

static NGValue f_openssl_formatar_26(NGInterpreter *in, NGValue *args, size_t argc) {
    (void)in;
    const char *s = ARG_STR(0);
    if (!s) return ng_val_null();
    char *norm = normalize_invite_key_26(s);
    if (!norm) return ng_val_null();
    char *fmt = format_invite_key_26(norm);
    free(norm);
    if (!fmt) return ng_val_null();
    return ng_val_string_take(fmt);
}

#ifdef NG_HAS_OPENSSL
static NGValue f_openssl_chave_aleatoria(NGInterpreter *in, NGValue *args, size_t argc) {
    (void)in; (void)args; (void)argc;
    uint8_t key[32];
    if (RAND_bytes(key, sizeof(key)) != 1) return ng_val_null();
    return ret_hex(key, sizeof(key));
}

static NGValue f_openssl_gerar_convite_26(NGInterpreter *in, NGValue *args, size_t argc) {
    (void)in; (void)args; (void)argc;
    uint8_t rnd[INVITE_RAW_LEN];
    if (RAND_bytes(rnd, sizeof(rnd)) != 1) return ng_val_null();
    char raw[INVITE_RAW_LEN + 1];
    for (size_t i = 0; i < INVITE_RAW_LEN; i++) {
        /* 256 % 32 == 0 => sem vies de modulo */
        raw[i] = INVITE_ALPHA[rnd[i] & 31];
    }
    raw[INVITE_RAW_LEN] = '\0';
    char *fmt = format_invite_key_26(raw);
    if (!fmt) return ng_val_null();
    return ng_val_string_take(fmt);
}

static NGValue f_openssl_cifrar(NGInterpreter *in, NGValue *args, size_t argc) {
    (void)in;
    const char *chave_hex = ARG_STR(0);
    const char *texto = ARG_STR(1);
    if (!chave_hex || !texto) return ng_val_null();
    size_t kl = 0;
    uint8_t *key = hex_decode(chave_hex, &kl);
    if (!key || kl != 32) { free(key); return ng_val_null(); }

    size_t pt_len = strlen(texto);
    uint8_t iv[12];
    if (RAND_bytes(iv, sizeof(iv)) != 1) { free(key); return ng_val_null(); }

    uint8_t *out = (uint8_t *)malloc(12 + pt_len + 16);
    if (!out) { free(key); return ng_val_null(); }
    memcpy(out, iv, 12);

    EVP_CIPHER_CTX *ctx = EVP_CIPHER_CTX_new();
    if (!ctx) { free(key); free(out); return ng_val_null(); }

    int len = 0, total = 0, ok = 1;
    if (EVP_EncryptInit_ex(ctx, EVP_aes_256_gcm(), NULL, NULL, NULL) != 1) ok = 0;
    if (ok && EVP_CIPHER_CTX_ctrl(ctx, EVP_CTRL_GCM_SET_IVLEN, 12, NULL) != 1) ok = 0;
    if (ok && EVP_EncryptInit_ex(ctx, NULL, NULL, key, iv) != 1) ok = 0;
    if (ok && pt_len > 0 && EVP_EncryptUpdate(ctx, out + 12, &len, (const uint8_t *)texto, (int)pt_len) != 1) ok = 0;
    if (ok) total = len;
    if (ok && EVP_EncryptFinal_ex(ctx, out + 12 + total, &len) != 1) ok = 0;
    if (ok) total += len;
    if (ok && EVP_CIPHER_CTX_ctrl(ctx, EVP_CTRL_GCM_GET_TAG, 16, out + 12 + total) != 1) ok = 0;

    EVP_CIPHER_CTX_free(ctx);
    OPENSSL_cleanse(key, kl);
    free(key);
    if (!ok) { free(out); return ng_val_null(); }
    NGValue r = ret_hex(out, 12 + (size_t)total + 16);
    free(out);
    return r;
}

static NGValue f_openssl_decifrar(NGInterpreter *in, NGValue *args, size_t argc) {
    (void)in;
    const char *chave_hex = ARG_STR(0);
    const char *pac_hex = ARG_STR(1);
    if (!chave_hex || !pac_hex) return ng_val_null();
    size_t kl = 0, pl = 0;
    uint8_t *key = hex_decode(chave_hex, &kl);
    uint8_t *pac = hex_decode(pac_hex, &pl);
    if (!key || !pac || kl != 32 || pl < 12 + 16) {
        if (key) { OPENSSL_cleanse(key, kl); free(key); }
        free(pac);
        return ng_val_null();
    }

    const uint8_t *iv = pac;
    size_t ct_len = pl - 12 - 16;
    const uint8_t *ct = pac + 12;
    const uint8_t *tag = pac + 12 + ct_len;

    char *pt = (char *)malloc(ct_len + 1);
    if (!pt) { OPENSSL_cleanse(key, kl); free(key); free(pac); return ng_val_null(); }

    EVP_CIPHER_CTX *ctx = EVP_CIPHER_CTX_new();
    if (!ctx) { OPENSSL_cleanse(key, kl); free(key); free(pac); free(pt); return ng_val_null(); }

    int len = 0, total = 0, ok = 1;
    if (EVP_DecryptInit_ex(ctx, EVP_aes_256_gcm(), NULL, NULL, NULL) != 1) ok = 0;
    if (ok && EVP_CIPHER_CTX_ctrl(ctx, EVP_CTRL_GCM_SET_IVLEN, 12, NULL) != 1) ok = 0;
    if (ok && EVP_DecryptInit_ex(ctx, NULL, NULL, key, iv) != 1) ok = 0;
    if (ok && ct_len > 0 && EVP_DecryptUpdate(ctx, (uint8_t *)pt, &len, ct, (int)ct_len) != 1) ok = 0;
    if (ok) total = len;
    if (ok && EVP_CIPHER_CTX_ctrl(ctx, EVP_CTRL_GCM_SET_TAG, 16, (void *)tag) != 1) ok = 0;
    if (ok && EVP_DecryptFinal_ex(ctx, (uint8_t *)pt + total, &len) <= 0) ok = 0;
    if (ok) total += len;

    EVP_CIPHER_CTX_free(ctx);
    OPENSSL_cleanse(key, kl);
    free(key);
    free(pac);
    if (!ok) { free(pt); return ng_val_null(); }
    pt[total] = '\0';
    return ng_val_string_take(pt);
}

static NGValue f_openssl_hmac256(NGInterpreter *in, NGValue *args, size_t argc) {
    (void)in;
    const char *chave_hex = ARG_STR(0);
    const char *texto = ARG_STR(1);
    if (!chave_hex || !texto) return ng_val_null();
    size_t kl = 0;
    uint8_t *key = hex_decode(chave_hex, &kl);
    if (!key || kl == 0) { free(key); return ng_val_null(); }
    unsigned int out_len = 0;
    uint8_t mac[EVP_MAX_MD_SIZE];
    unsigned char *res = HMAC(EVP_sha256(), key, (int)kl,
                              (const unsigned char *)texto, strlen(texto),
                              mac, &out_len);
    OPENSSL_cleanse(key, kl);
    free(key);
    if (!res || out_len != 32) return ng_val_null();
    return ret_hex(mac, 32);
}

static NGValue f_openssl_sha256(NGInterpreter *in, NGValue *args, size_t argc) {
    (void)in;
    const char *texto = ARG_STR(0);
    if (!texto) return ng_val_null();
    unsigned int out_len = 0;
    uint8_t digest[EVP_MAX_MD_SIZE];
    if (EVP_Digest((const unsigned char *)texto, strlen(texto),
                   digest, &out_len, EVP_sha256(), NULL) != 1 || out_len != 32) {
        return ng_val_null();
    }
    return ret_hex(digest, 32);
}
#else
static NGValue f_openssl_chave_aleatoria(NGInterpreter *in, NGValue *args, size_t argc) { (void)in;(void)args;(void)argc; return ng_val_null(); }
static NGValue f_openssl_gerar_convite_26(NGInterpreter *in, NGValue *args, size_t argc) { (void)in;(void)args;(void)argc; return ng_val_null(); }
static NGValue f_openssl_cifrar(NGInterpreter *in, NGValue *args, size_t argc) { (void)in;(void)args;(void)argc; return ng_val_null(); }
static NGValue f_openssl_decifrar(NGInterpreter *in, NGValue *args, size_t argc) { (void)in;(void)args;(void)argc; return ng_val_null(); }
static NGValue f_openssl_hmac256(NGInterpreter *in, NGValue *args, size_t argc) { (void)in;(void)args;(void)argc; return ng_val_null(); }
static NGValue f_openssl_sha256(NGInterpreter *in, NGValue *args, size_t argc) { (void)in;(void)args;(void)argc; return ng_val_null(); }
#endif

static void load_cripto(NGInterpreter *interp) {
    NGTable *t = ng_table_new(36);
    ng_table_set(t, "Sha256", ng_val_native_func("Sha256", f_sha256));
    ng_table_set(t, "Sha512", ng_val_native_func("Sha512", f_sha512));
    ng_table_set(t, "Hmac256", ng_val_native_func("Hmac256", f_hmac256));
    ng_table_set(t, "Hmac512", ng_val_native_func("Hmac512", f_hmac512));
    ng_table_set(t, "Hkdf", ng_val_native_func("Hkdf", f_hkdf));
    ng_table_set(t, "AesGcmCifrar", ng_val_native_func("AesGcmCifrar", f_gcm_enc));
    ng_table_set(t, "AesGcmDecifrar", ng_val_native_func("AesGcmDecifrar", f_gcm_dec));
    ng_table_set(t, "AesCbcCifrar", ng_val_native_func("AesCbcCifrar", f_cbc_enc));
    ng_table_set(t, "AesCbcDecifrar", ng_val_native_func("AesCbcDecifrar", f_cbc_dec));
    ng_table_set(t, "X25519", ng_val_native_func("X25519", f_x25519));
    ng_table_set(t, "X25519Publica", ng_val_native_func("X25519Publica", f_x25519_pub));
    ng_table_set(t, "HMACAssinar", ng_val_native_func("HMACAssinar", f_hmac_assinar));
    ng_table_set(t, "HMACVerificar", ng_val_native_func("HMACVerificar", f_hmac_verificar));
    ng_table_set(t, "OpenPGPGerarPar", ng_val_native_func("OpenPGPGerarPar", f_openpgp_gerar_par));
    ng_table_set(t, "OpenPGPCifrar", ng_val_native_func("OpenPGPCifrar", f_openpgp_cifrar));
    ng_table_set(t, "OpenPGPDecifrar", ng_val_native_func("OpenPGPDecifrar", f_openpgp_decifrar));
    ng_table_set(t, "Aleatorio", ng_val_native_func("Aleatorio", f_aleatorio));
    ng_table_set(t, "TextoParaHex", ng_val_native_func("TextoParaHex", f_txt2hex));
    ng_table_set(t, "HexParaTexto", ng_val_native_func("HexParaTexto", f_hex2txt));
    ng_table_set(t, "HexParaBase64", ng_val_native_func("HexParaBase64", f_hex2b64));
    ng_table_set(t, "Base64ParaHex", ng_val_native_func("Base64ParaHex", f_b642hex));
    ng_table_set(t, "OpenSSLDisponivel", ng_val_native_func("OpenSSLDisponivel", f_openssl_disponivel));
    ng_table_set(t, "OpenSSLChaveAleatoria", ng_val_native_func("OpenSSLChaveAleatoria", f_openssl_chave_aleatoria));
    ng_table_set(t, "OpenSSLGerarChaveConvite26", ng_val_native_func("OpenSSLGerarChaveConvite26", f_openssl_gerar_convite_26));
    ng_table_set(t, "OpenSSLNormalizarChave26", ng_val_native_func("OpenSSLNormalizarChave26", f_openssl_normalizar_26));
    ng_table_set(t, "OpenSSLFormatarChave26", ng_val_native_func("OpenSSLFormatarChave26", f_openssl_formatar_26));
    ng_table_set(t, "OpenSSLCifrar", ng_val_native_func("OpenSSLCifrar", f_openssl_cifrar));
    ng_table_set(t, "OpenSSLDecifrar", ng_val_native_func("OpenSSLDecifrar", f_openssl_decifrar));
    ng_table_set(t, "OpenSSLHmac256", ng_val_native_func("OpenSSLHmac256", f_openssl_hmac256));
    ng_table_set(t, "OpenSSLSha256", ng_val_native_func("OpenSSLSha256", f_openssl_sha256));
    ng_env_set(interp->globals, "Cripto", ng_val_table(t));
}

void ng_cripto_module_register(void) {
    ng_native_module_register("cripto", load_cripto);
}
