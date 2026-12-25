/* ng_social.c - Biblioteca nativa @social da NG (C11 puro, sem dependencias externas).
 *
 * Funcionalidades para rede social:
 *
 *   Importar @social
 *
 *   --- Identidade e Seguranca ---
 *   Social.GerarId()           -> ID aleatorio seguro (32 bytes, hex)
 *   Social.GerarToken(n)       -> token aleatorio de n bytes (hex)
 *   Social.HashSenha(senha)    -> hash HMAC-SHA256 com salt (formato "salt:hash")
 *   Social.VerificarSenha(senha, hash_armazenado) -> true/false
 *
 *   --- Tempo ---
 *   Social.TimeIsso()          -> data/hora atual ISO-8601 (YYYY-MM-DDTHH:MM:SS)
 *   Social.TimeIssoMs()        -> timestamp em milissegundos
 *
 *   --- Sessao / Cookie ---
 *   Social.SessaoIniciar(res, id_usuario) -> { token, id_usuario } + Set-Cookie
 *   Social.SessaoObter(req)               -> { id_usuario, criado_em } ou null
 *   Social.SessaoDestruir(req, res)       -> true/false + limpa cookie
 *   Social.SessaoLimpar()                 -> remove sessoes expiradas (24h)
 *
 *   --- WebSocket API Global (WS.*) ---
 *   WS.Enviar(fd, texto)          -> envia texto para conexao fd
 *   WS.EnviarBinario(fd, hex)     -> envia dados binarios (hex)
 *   WS.Fechar(fd)                 -> fecha conexao
 *   WS.Aberto(fd)                 -> true/false
 *   WS.Broadcast(fd_remetente, texto) -> envia para todos exceto remetente
 *   WS.Ids()                      -> tabela de IDs conectados
 *
 *   req.Multipart()               -> parseia multipart/form-data (metodo do Request)
 *
 * Escrito do zero em C11. Sem dependencias externas (apenas libc, pthread).
 */

#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif

#include "ng_social.h"
#include "ng_native_module.h"
#include "ng_runtime.h"
#include "ng_value.h"
#include "ng_http.h"
#include "ng_json.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdbool.h>
#include <stdint.h>
#include <ctype.h>
#include <time.h>
#include <sys/types.h>
#include <sys/stat.h>
#include <unistd.h>
#include <fcntl.h>
#include <pthread.h>

#ifdef _WIN32
#include "../compat/windows/net_compat.h"
#include "../compat/windows/poll_compat.h"
#include "../compat/windows/unistd_ext_compat.h>
#include <winsock2.h>
#include <ws2tcpip.h>
#else
#include <sys/socket.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <netdb.h>
#include <poll.h>
#endif

/* ========================================================================= */
/* Utilitarios: aleatorio seguro, hash, hex                                  */
/* ========================================================================= */

static int ng_social_hexval(int c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

static uint8_t* ng_social_hex_decode(const char* h, size_t* outlen) {
    size_t n = strlen(h);
    if (n % 2) return NULL;
    uint8_t* b = (uint8_t*)malloc(n / 2 + 1);
    if (!b) return NULL;
    for (size_t i = 0; i < n / 2; i++) {
        int a = ng_social_hexval(h[2 * i]);
        int c = ng_social_hexval(h[2 * i + 1]);
        if (a < 0 || c < 0) { free(b); return NULL; }
        b[i] = (uint8_t)(a * 16 + c);
    }
    *outlen = n / 2;
    return b;
}

char* ng_social_hex_encode(const uint8_t* d, size_t n) {
    char* out = (char*)malloc(n * 2 + 1);
    if (!out) return NULL;
    for (size_t i = 0; i < n; i++) sprintf(out + i * 2, "%02x", d[i]);
    out[n * 2] = '\0';
    return out;
}

static bool ng_social_random_bytes(unsigned char* out, size_t n) {
#ifdef _WIN32
    for (size_t i = 0; i < n; i++) out[i] = (unsigned char)(rand() % 256);
    return true;
#else
    FILE* f = fopen("/dev/urandom", "rb");
    if (!f) return false;
    size_t lido = fread(out, 1, n, f);
    fclose(f);
    return lido == n;
#endif
}

/* SHA-256 */
#define SHA256_BLOCK_SIZE 64
#define SHA256_DIGEST_SIZE 32

typedef struct {
    uint32_t h[8];
    uint64_t len;
    uint8_t buf[SHA256_BLOCK_SIZE];
    size_t buflen;
} Sha256Ctx;

static uint32_t rotr32(uint32_t x, uint32_t n) { return (x >> n) | (x << (32 - n)); }

static const uint32_t k[64] = {
    0x428a2f98,0x71374491,0xb5c0fbcf,0xe9b5dba5,0x3956c25b,0x59f111f1,0x923f82a4,0xab1c5ed5,
    0xd807aa98,0x12835b01,0x243185be,0x550c7dc3,0x72be5d74,0x80deb1fe,0x9bdc06a7,0xc19bf174,
    0xe49b69c1,0xefbe4786,0x0fc19dc6,0x240ca1cc,0x2de92c6f,0x4a7484aa,0x5cb0a9dc,0x76f988da,
    0x983e5152,0xa831c66d,0xb00327c8,0xbf597fc7,0xc6e00bf3,0xd5a79147,0x06ca6351,0x14292967,
    0x27b70a85,0x2e1b2138,0x4d2c6dfc,0x53380d13,0x650a7354,0x766a0abb,0x81c2c92e,0x92722c85,
    0xa2bfe8a1,0xa81a664b,0xc24b8b70,0xc76c51a3,0xd192e819,0xd6990624,0xf40e3585,0x106aa070,
    0x19a4c116,0x1e376c08,0x2748774c,0x34b0bcb5,0x391c0cb3,0x4ed8aa4a,0x5b9cca4f,0x682e6ff3,
    0x748f82ee,0x78a5636f,0x84c87814,0x8cc70208,0x90befffa,0xa4506ceb,0xbef9a3f7,0xc67178f2
};

static void sha256_transform(Sha256Ctx* ctx, const uint8_t* data) {
    uint32_t va, vb, vc, vd, ve, vf, vg, vh;
    uint32_t m[64];
    for (int i = 0; i < 16; i++) {
        m[i] = ((uint32_t)data[i*4] << 24) | ((uint32_t)data[i*4+1] << 16) |
               ((uint32_t)data[i*4+2] << 8) | ((uint32_t)data[i*4+3]);
    }
    for (int i = 16; i < 64; i++) {
        uint32_t s0 = rotr32(m[i-15], 7) ^ rotr32(m[i-15], 18) ^ (m[i-15] >> 3);
        uint32_t s1 = rotr32(m[i-2], 17) ^ rotr32(m[i-2], 19) ^ (m[i-2] >> 10);
        m[i] = m[i-16] + s0 + m[i-7] + s1;
    }
    va = ctx->h[0]; vb = ctx->h[1]; vc = ctx->h[2]; vd = ctx->h[3];
    ve = ctx->h[4]; vf = ctx->h[5]; vg = ctx->h[6]; vh = ctx->h[7];
    for (int i = 0; i < 64; i++) {
        uint32_t S1 = rotr32(ve, 6) ^ rotr32(ve, 11) ^ rotr32(ve, 25);
        uint32_t ch = (ve & vf) ^ (~ve & vg);
        uint32_t temp1 = vh + S1 + ch + k[i] + m[i];
        uint32_t S0 = rotr32(va, 2) ^ rotr32(va, 13) ^ rotr32(va, 22);
        uint32_t maj = (va & vb) ^ (va & vc) ^ (vb & vc);
        uint32_t temp2 = S0 + maj;
        vh = vg; vg = vf; vf = ve; ve = vd + temp1;
        vd = vc; vc = vb; vb = va; va = temp1 + temp2;
    }
    ctx->h[0] += va; ctx->h[1] += vb; ctx->h[2] += vc; ctx->h[3] += vd;
    ctx->h[4] += ve; ctx->h[5] += vf; ctx->h[6] += vg; ctx->h[7] += vh;
}

void ng_social_sha256(const uint8_t* data, size_t len, uint8_t out[32]) {
    Sha256Ctx c;
    c.h[0]=0x6a09e667; c.h[1]=0xbb67ae85; c.h[2]=0x3c6ef372; c.h[3]=0xa54ff53a;
    c.h[4]=0x510e527f; c.h[5]=0x9b05688c; c.h[6]=0x1f83d9ab; c.h[7]=0x5be0cd19;
    c.len = 0; c.buflen = 0;
    size_t i = 0;
    while (len >= SHA256_BLOCK_SIZE) {
        sha256_transform(&c, data + i);
        c.len += SHA256_BLOCK_SIZE * 8;
        i += SHA256_BLOCK_SIZE; len -= SHA256_BLOCK_SIZE;
    }
    memcpy(c.buf + c.buflen, data + i, len);
    c.buflen += len;
    c.len += len * 8;
    c.buf[c.buflen++] = 0x80;
    if (c.buflen > 56) {
        while (c.buflen < 64) c.buf[c.buflen++] = 0;
        sha256_transform(&c, c.buf);
        c.buflen = 0;
    }
    while (c.buflen < 56) c.buf[c.buflen++] = 0;
    for (int j = 7; j >= 0; j--) c.buf[c.buflen++] = (uint8_t)((c.len >> (j * 8)) & 0xFF);
    sha256_transform(&c, c.buf);
    for (int j = 0; j < 8; j++) {
        out[j*4] = (uint8_t)((c.h[j] >> 24) & 0xFF);
        out[j*4+1] = (uint8_t)((c.h[j] >> 16) & 0xFF);
        out[j*4+2] = (uint8_t)((c.h[j] >> 8) & 0xFF);
        out[j*4+3] = (uint8_t)(c.h[j] & 0xFF);
    }
}

static void ng_social_hmac256(const uint8_t* key, size_t kl, const uint8_t* data, size_t dl, uint8_t out[32]) {
    uint8_t k[SHA256_BLOCK_SIZE];
    memset(k, 0, SHA256_BLOCK_SIZE);
    if (kl > SHA256_BLOCK_SIZE) {
        ng_social_sha256(key, kl, k);
        kl = SHA256_DIGEST_SIZE;
    } else {
        memcpy(k, key, kl);
    }
    uint8_t ipad[SHA256_BLOCK_SIZE], opad[SHA256_BLOCK_SIZE];
    for (size_t i = 0; i < SHA256_BLOCK_SIZE; i++) { ipad[i] = k[i] ^ 0x36; opad[i] = k[i] ^ 0x5c; }
    uint8_t inner[SHA256_BLOCK_SIZE + 256];
    memcpy(inner, ipad, SHA256_BLOCK_SIZE);
    memcpy(inner + SHA256_BLOCK_SIZE, data, dl);
    uint8_t hash[32];
    ng_social_sha256(inner, SHA256_BLOCK_SIZE + dl, hash);
    uint8_t outer[SHA256_BLOCK_SIZE + 32];
    memcpy(outer, opad, SHA256_BLOCK_SIZE);
    memcpy(outer + SHA256_BLOCK_SIZE, hash, 32);
    ng_social_sha256(outer, SHA256_BLOCK_SIZE + 32, out);
}

/* ========================================================================= */
/* Sessao em memoria                                                         */
/* ========================================================================= */

#define MAX_SECOES 1024
#define SECAO_EXPIRA_SEGUNDOS (24 * 60 * 60)

typedef struct {
    bool usado;
    char token[129];
    char id_usuario[256];
    time_t criado_em;
    time_t expira_em;
} Sessao;

static Sessao g_sessoes[MAX_SECOES];
pthread_mutex_t g_social_mutex = PTHREAD_MUTEX_INITIALIZER;

static int ng_social_sessao_novo_slot(void) {
    for (int i = 0; i < MAX_SECOES; i++) {
        if (!g_sessoes[i].usado) return i;
    }
    return -1;
}

static int ng_social_sessao_buscar_por_token(const char* token) {
    for (int i = 0; i < MAX_SECOES; i++) {
        if (g_sessoes[i].usado && strcmp(g_sessoes[i].token, token) == 0) return i;
    }
    return -1;
}

static void ng_social_sessao_limpar_expiradas(void) {
    time_t agora = time(NULL);
    for (int i = 0; i < MAX_SECOES; i++) {
        if (g_sessoes[i].usado && agora >= g_sessoes[i].expira_em) {
            memset(&g_sessoes[i], 0, sizeof(Sessao));
        }
    }
}

/* ========================================================================= */
/* WebSocket variaveis globais (declaradas em ng_social.h)                   */
/* ========================================================================= */

WSServerConn g_ws_conns[WS_MAX_CONN];
int g_ws_count = 0;

/* ========================================================================= */
/* WebSocket quadro                                                          */
/* ========================================================================= */

static const char* ng_social_ws_guid = "258EAFA5-E914-47DA-95CA-C5AB0DC85B11";

static bool ng_social_ws_enviar_quadro(int fd, const uint8_t* dados, size_t len, bool texto, bool final) {
    uint8_t cabecalho[10];
    int hlen = 0;
    uint8_t b0 = (final ? 0x80 : 0x00) | (texto ? 0x01 : 0x02);
    cabecalho[hlen++] = b0;
    if (len <= 125) {
        cabecalho[hlen++] = (uint8_t)len | (final ? 0x80 : 0x00);
    } else if (len <= 65535) {
        cabecalho[hlen++] = 126 | (final ? 0x80 : 0x00);
        cabecalho[hlen++] = (uint8_t)(len >> 8);
        cabecalho[hlen++] = (uint8_t)(len & 0xFF);
    } else {
        cabecalho[hlen++] = 127 | (final ? 0x80 : 0x00);
        for (int i = 7; i >= 0; i--) cabecalho[hlen++] = (uint8_t)((len >> (i * 8)) & 0xFF);
    }
    ssize_t w = send(fd, cabecalho, hlen, 0);
    if (w <= 0) return false;
    if (len > 0) {
        w = send(fd, (const char*)dados, len, 0);
        if (w <= 0) return false;
    }
    return true;
}

static bool ng_social_ws_enviar_texto(int fd, const char* texto) {
    return ng_social_ws_enviar_quadro(fd, (const uint8_t*)texto, strlen(texto), true, true);
}

/* ========================================================================= */
/* Parser multipart/form-data                                                */
/* ========================================================================= */

static char* ng_social_multipart_boundary(const char* content_type) {
    const char* b = strstr(content_type, "boundary=");
    if (!b) return NULL;
    b += 9;
    size_t len = 0;
    while (b[len] && b[len] != ';' && b[len] != ' ' && b[len] != '\r' && b[len] != '\n') len++;
    char* out = (char*)malloc(len + 1);
    if (!out) return NULL;
    memcpy(out, b, len);
    out[len] = '\0';
    return out;
}

static NGTable* ng_social_multipart_parse(const char* body, size_t body_len, const char* boundary) {
    NGTable* resultado = ng_table_new(16);
    if (!boundary || !body) return resultado;
    size_t blen = strlen(boundary);
    char* sep = (char*)malloc(blen + 4);
    sprintf(sep, "--%s", boundary);
    char* copia = (char*)malloc(body_len + 1);
    memcpy(copia, body, body_len);
    copia[body_len] = '\0';
    char* parte = strstr(copia, sep);
    while (parte) {
        parte += strlen(sep);
        if (*parte == '\r') parte++;
        if (*parte == '\n') parte++;
        if (*parte == '\0') break;
        char* fim_headers = strstr(parte, "\r\n\r\n");
        if (!fim_headers) break;
        *fim_headers = '\0';
        char* conteudo_inicio = fim_headers + 4;
        char* proximo = strstr(conteudo_inicio, sep);
        size_t conteudo_len = 0;
        if (proximo) {
            char* fim = proximo;
            if (fim > conteudo_inicio && fim[-1] == '\n') fim--;
            if (fim > conteudo_inicio && fim[-1] == '\r') fim--;
            conteudo_len = fim - conteudo_inicio;
        } else {
            conteudo_len = strlen(conteudo_inicio);
        }
        char* nome_campo = NULL;
        char* nome_arquivo = NULL;
        char* tipo_conteudo = NULL;
        char* linha = parte;
        while (linha < fim_headers) {
            char* fim_linha = strchr(linha, '\n');
            if (fim_linha) *fim_linha = '\0';
            while (*linha == ' ' || *linha == '\t') linha++;
            if (strncasecmp(linha, "Content-Disposition:", 20) == 0) {
                char* val = linha + 20;
                while (*val == ' ') val++;
                char* n = strstr(val, "name=\"");
                if (n) {
                    n += 6;
                    char* fim_n = strchr(n, '"');
                    if (fim_n) { *fim_n = '\0'; nome_campo = n; }
                }
                char* f = strstr(val, "filename=\"");
                if (f) {
                    f += 10;
                    char* fim_f = strchr(f, '"');
                    if (fim_f) { *fim_f = '\0'; nome_arquivo = f; }
                }
            } else if (strncasecmp(linha, "Content-Type:", 13) == 0) {
                tipo_conteudo = linha + 13;
                while (*tipo_conteudo == ' ') tipo_conteudo++;
            }
            if (fim_linha) {
                linha = fim_linha + 1;
                if (linha > fim_headers) break;
            } else break;
        }
        if (nome_campo) {
            if (nome_arquivo) {
                NGTable* arquivo = ng_table_new(8);
                ng_table_set(arquivo, "nome", ng_val_string(nome_arquivo));
                ng_table_set(arquivo, "tipo", ng_val_string(tipo_conteudo ? tipo_conteudo : "application/octet-stream"));
                char* dados_hex = ng_social_hex_encode((const uint8_t*)conteudo_inicio, conteudo_len);
                ng_table_set(arquivo, "dados", ng_val_string(dados_hex ? dados_hex : ""));
                free(dados_hex);
                ng_table_set(resultado, nome_campo, ng_val_table(arquivo));
            } else {
                char* valor = (char*)malloc(conteudo_len + 1);
                memcpy(valor, conteudo_inicio, conteudo_len);
                valor[conteudo_len] = '\0';
                size_t vl = strlen(valor);
                while (vl > 0 && (valor[vl-1] == '\r' || valor[vl-1] == '\n')) { valor[--vl] = '\0'; }
                ng_table_set(resultado, nome_campo, ng_val_string(valor));
                free(valor);
            }
        }
        if (proximo) {
            parte = proximo;
        } else {
            break;
        }
    }
    free(sep);
    free(copia);
    return resultado;
}

/* ========================================================================= */
/* Funcoes Nativas expostas para o interpretador NG                          */
/* ========================================================================= */

static NGValue ng_social_gerar_id(NGInterpreter* interp, NGValue* args, size_t argc) {
    (void)interp; (void)args; (void)argc;
    unsigned char buf[32];
    if (!ng_social_random_bytes(buf, 32)) return ng_val_null();
    char* hex = ng_social_hex_encode(buf, 32);
    return ng_val_string_take(hex);
}

static NGValue ng_social_gerar_token(NGInterpreter* interp, NGValue* args, size_t argc) {
    (void)interp;
    int n = 32;
    if (argc >= 1 && args[0].type == NG_VAL_NUMBER) n = (int)args[0].as.number;
    if (n < 1) n = 1;
    if (n > 128) n = 128;
    unsigned char* buf = (unsigned char*)malloc(n);
    if (!buf) return ng_val_null();
    if (!ng_social_random_bytes(buf, n)) { free(buf); return ng_val_null(); }
    char* hex = ng_social_hex_encode(buf, n);
    free(buf);
    return ng_val_string_take(hex);
}

static NGValue ng_social_hash_senha(NGInterpreter* interp, NGValue* args, size_t argc) {
    (void)interp;
    if (argc < 1 || args[0].type != NG_VAL_STRING) return ng_val_null();
    const char* senha = args[0].as.string;
    unsigned char salt[16];
    if (!ng_social_random_bytes(salt, 16)) return ng_val_null();
    unsigned char chave[32];
    ng_social_hmac256((const uint8_t*)senha, strlen(senha), salt, 16, chave);
    char* salt_hex = ng_social_hex_encode(salt, 16);
    char* chave_hex = ng_social_hex_encode(chave, 32);
    size_t total = strlen(salt_hex) + 1 + strlen(chave_hex) + 1;
    char* resultado = (char*)malloc(total);
    sprintf(resultado, "%s:%s", salt_hex, chave_hex);
    free(salt_hex);
    free(chave_hex);
    return ng_val_string_take(resultado);
}

static NGValue ng_social_verificar_senha(NGInterpreter* interp, NGValue* args, size_t argc) {
    (void)interp;
    if (argc < 2 || args[0].type != NG_VAL_STRING || args[1].type != NG_VAL_STRING) return ng_val_bool(false);
    const char* senha = args[0].as.string;
    const char* armazenado = args[1].as.string;
    char* dois_pontos = strchr(armazenado, ':');
    if (!dois_pontos) return ng_val_bool(false);
    *dois_pontos = '\0';
    const char* salt_hex = armazenado;
    const char* chave_hex = dois_pontos + 1;
    size_t salt_len, chave_len;
    uint8_t* salt = ng_social_hex_decode(salt_hex, &salt_len);
    uint8_t* chave_esperada = ng_social_hex_decode(chave_hex, &chave_len);
    bool resultado = false;
    if (salt && chave_esperada && salt_len == 16 && chave_len == 32) {
        unsigned char chave_calc[32];
        ng_social_hmac256((const uint8_t*)senha, strlen(senha), salt, salt_len, chave_calc);
        resultado = (memcmp(chave_calc, chave_esperada, 32) == 0);
    }
    free(salt);
    free(chave_esperada);
    return ng_val_bool(resultado);
}

static NGValue ng_social_time_isso(NGInterpreter* interp, NGValue* args, size_t argc) {
    (void)interp; (void)args; (void)argc;
    time_t agora = time(NULL);
    struct tm tm;
#ifdef _WIN32
    localtime_s(&tm, &agora);
#else
    localtime_r(&agora, &tm);
#endif
    char buf[32];
    snprintf(buf, sizeof(buf), "%04d-%02d-%02dT%02d:%02d:%02d",
             tm.tm_year + 1900, tm.tm_mon + 1, tm.tm_mday,
             tm.tm_hour, tm.tm_min, tm.tm_sec);
    return ng_val_string(buf);
}

static NGValue ng_social_time_issoms(NGInterpreter* interp, NGValue* args, size_t argc) {
    (void)interp; (void)args; (void)argc;
    struct timespec ts;
    if (clock_gettime(CLOCK_REALTIME, &ts) != 0) return ng_val_number((double)time(NULL) * 1000.0);
    return ng_val_number((double)ts.tv_sec * 1000.0 + (double)ts.tv_nsec / 1000000.0);
}

static NGValue ng_social_sessao_iniciar(NGInterpreter* interp, NGValue* args, size_t argc) {
    (void)interp;
    if (argc < 2 || args[0].type != NG_VAL_TABLE || args[1].type != NG_VAL_STRING) return ng_val_null();
    const char* id_usuario = args[1].as.string;
    unsigned char token_buf[32];
    if (!ng_social_random_bytes(token_buf, 32)) return ng_val_null();
    char* token_hex = ng_social_hex_encode(token_buf, 32);
    int slot = -1;
    for (int i = 0; i < MAX_SECOES; i++) {
        if (!g_sessoes[i].usado) { slot = i; break; }
    }
    if (slot < 0) { free(token_hex); return ng_val_null(); }
    g_sessoes[slot].usado = true;
    strncpy(g_sessoes[slot].token, token_hex, sizeof(g_sessoes[slot].token) - 1);
    g_sessoes[slot].token[sizeof(g_sessoes[slot].token) - 1] = '\0';
    strncpy(g_sessoes[slot].id_usuario, id_usuario, sizeof(g_sessoes[slot].id_usuario) - 1);
    g_sessoes[slot].id_usuario[sizeof(g_sessoes[slot].id_usuario) - 1] = '\0';
    g_sessoes[slot].criado_em = time(NULL);
    g_sessoes[slot].expira_em = g_sessoes[slot].criado_em + SECAO_EXPIRA_SEGUNDOS;
    NGValue hdr_val;
    if (ng_table_get(args[0].as.table, "Headers", &hdr_val) && hdr_val.type == NG_VAL_TABLE) {
        char cookie[512];
        snprintf(cookie, sizeof(cookie), "nexosid=%s; Path=/; HttpOnly; Max-Age=%d", token_hex, SECAO_EXPIRA_SEGUNDOS);
        ng_table_set(hdr_val.as.table, "Set-Cookie", ng_val_string(cookie));
    }
    NGTable* t = ng_table_new(4);
    ng_table_set(t, "token", ng_val_string(token_hex));
    ng_table_set(t, "id_usuario", ng_val_string(id_usuario));
    free(token_hex);
    return ng_val_table(t);
}

static NGValue ng_social_sessao_obter(NGInterpreter* interp, NGValue* args, size_t argc) {
    (void)interp;
    if (argc < 1 || args[0].type != NG_VAL_TABLE) return ng_val_null();
    NGValue hdr_val;
    if (!ng_table_get(args[0].as.table, "Headers", &hdr_val) || hdr_val.type != NG_VAL_TABLE) return ng_val_null();
    NGValue cookie_val;
    if (!ng_table_get(hdr_val.as.table, "cookie", &cookie_val) && !ng_table_get(hdr_val.as.table, "Cookie", &cookie_val)) return ng_val_null();
    const char* cookie = cookie_val.as.string;
    const char* nexosid = strstr(cookie, "nexosid=");
    if (!nexosid) return ng_val_null();
    nexosid += 8;
    char token[129];
    size_t tl = 0;
    while (*nexosid && *nexosid != ';' && *nexosid != ' ' && *nexosid != ',' && tl < 128) {
        token[tl++] = *nexosid++;
    }
    token[tl] = '\0';
    int slot = ng_social_sessao_buscar_por_token(token);
    if (slot < 0 || time(NULL) >= g_sessoes[slot].expira_em) return ng_val_null();
    NGTable* resultado = ng_table_new(4);
    ng_table_set(resultado, "id_usuario", ng_val_string(g_sessoes[slot].id_usuario));
    char ts[32];
    snprintf(ts, sizeof(ts), "%ld", (long)g_sessoes[slot].criado_em);
    ng_table_set(resultado, "criado_em", ng_val_string(ts));
    return ng_val_table(resultado);
}

static NGValue ng_social_sessao_destruir(NGInterpreter* interp, NGValue* args, size_t argc) {
    (void)interp;
    if (argc < 1 || args[0].type != NG_VAL_TABLE) return ng_val_bool(false);
    NGValue hdr_val;
    if (!ng_table_get(args[0].as.table, "Headers", &hdr_val) || hdr_val.type != NG_VAL_TABLE) return ng_val_bool(false);
    NGValue cookie_val;
    if (!ng_table_get(hdr_val.as.table, "cookie", &cookie_val) && !ng_table_get(hdr_val.as.table, "Cookie", &cookie_val)) return ng_val_bool(false);
    const char* cookie = cookie_val.as.string;
    const char* nexosid = strstr(cookie, "nexosid=");
    if (!nexosid) return ng_val_bool(false);
    nexosid += 8;
    char token[129];
    size_t tl = 0;
    while (*nexosid && *nexosid != ';' && *nexosid != ' ' && *nexosid != ',' && tl < 128) {
        token[tl++] = *nexosid++;
    }
    token[tl] = '\0';
    bool encontrado = false;
    for (int i = 0; i < MAX_SECOES; i++) {
        if (g_sessoes[i].usado && strcmp(g_sessoes[i].token, token) == 0) {
            memset(&g_sessoes[i], 0, sizeof(Sessao));
            encontrado = true;
            break;
        }
    }
    if (ng_table_get(args[0].as.table, "Headers", &hdr_val) && hdr_val.type == NG_VAL_TABLE) {
        ng_table_set(hdr_val.as.table, "Set-Cookie", ng_val_string("nexosid=; Path=/; HttpOnly; Max-Age=0"));
    }
    return ng_val_bool(encontrado);
}

static NGValue ng_social_sessao_limpar(NGInterpreter* interp, NGValue* args, size_t argc) {
    (void)interp; (void)args; (void)argc;
    ng_social_sessao_limpar_expiradas();
    return ng_val_null();
}

static NGValue ng_social_req_multipart(NGInterpreter* interp, NGValue* args, size_t argc) {
    (void)interp; (void)args; (void)argc;
    NGTable* req_tbl = interp->receiver_table;
    if (!req_tbl) return ng_val_null();
    NGValue ct_val;
    if (!ng_table_get(req_tbl, "Headers", &ct_val) || ct_val.type != NG_VAL_TABLE) return ng_val_null();
    NGValue content_type_val;
    if (!ng_table_get(ct_val.as.table, "content-type", &content_type_val) &&
        !ng_table_get(ct_val.as.table, "Content-Type", &content_type_val)) return ng_val_null();
    const char* content_type = content_type_val.as.string;
    if (strncasecmp(content_type, "multipart/form-data", 19) != 0) return ng_val_null();
    NGValue body_val;
    if (!ng_table_get(req_tbl, "Body", &body_val) || body_val.type != NG_VAL_STRING) return ng_val_null();
    const char* body = body_val.as.string;
    char* boundary = ng_social_multipart_boundary(content_type);
    if (!boundary) return ng_val_null();
    NGTable* resultado = ng_social_multipart_parse(body, strlen(body), boundary);
    free(boundary);
    return ng_val_table(resultado);
}

/* --- WebSocket API Global (WS.*) --- */

static NGValue ng_ws_enviar(NGInterpreter* interp, NGValue* args, size_t argc) {
    (void)interp;
    if (argc < 2 || args[0].type != NG_VAL_NUMBER || args[1].type != NG_VAL_STRING) return ng_val_bool(false);
    int fd = (int)args[0].as.number;
    const char* texto = args[1].as.string;
    return ng_val_bool(ng_social_ws_enviar_texto(fd, texto));
}

static NGValue ng_ws_enviar_binario(NGInterpreter* interp, NGValue* args, size_t argc) {
    (void)interp;
    if (argc < 2 || args[0].type != NG_VAL_NUMBER || args[1].type != NG_VAL_STRING) return ng_val_bool(false);
    int fd = (int)args[0].as.number;
    size_t hlen;
    uint8_t* dados = ng_social_hex_decode(args[1].as.string, &hlen);
    if (!dados) return ng_val_bool(false);
    bool ok = ng_social_ws_enviar_quadro(fd, dados, hlen, false, true);
    free(dados);
    return ng_val_bool(ok);
}

static NGValue ng_ws_fechar(NGInterpreter* interp, NGValue* args, size_t argc) {
    (void)interp;
    if (argc < 1 || args[0].type != NG_VAL_NUMBER) return ng_val_bool(false);
    int fd = (int)args[0].as.number;
    close(fd);
    for (int i = 0; i < WS_MAX_CONN; i++) {
        if (g_ws_conns[i].usado && g_ws_conns[i].fd == fd) {
            memset(&g_ws_conns[i], 0, sizeof(WSServerConn));
            break;
        }
    }
    return ng_val_bool(true);
}

static NGValue ng_ws_aberto(NGInterpreter* interp, NGValue* args, size_t argc) {
    (void)interp;
    if (argc < 1 || args[0].type != NG_VAL_NUMBER) return ng_val_bool(false);
    int fd = (int)args[0].as.number;
    for (int i = 0; i < WS_MAX_CONN; i++) {
        if (g_ws_conns[i].usado && g_ws_conns[i].fd == fd) return ng_val_bool(true);
    }
    return ng_val_bool(false);
}

static NGValue ng_ws_broadcast(NGInterpreter* interp, NGValue* args, size_t argc) {
    (void)interp;
    if (argc < 2 || args[0].type != NG_VAL_NUMBER || args[1].type != NG_VAL_STRING) return ng_val_bool(false);
    int fd_remetente = (int)args[0].as.number;
    const char* texto = args[1].as.string;
    int enviados = 0;
    for (int i = 0; i < WS_MAX_CONN; i++) {
        if (g_ws_conns[i].usado && g_ws_conns[i].fd != fd_remetente) {
            if (ng_social_ws_enviar_texto(g_ws_conns[i].fd, texto)) enviados++;
        }
    }
    return ng_val_number((double)enviados);
}

static NGValue ng_ws_ids(NGInterpreter* interp, NGValue* args, size_t argc) {
    (void)interp; (void)args; (void)argc;
    NGTable* ids = ng_table_new(16);
    int idx = 0;
    char k[16];
    for (int i = 0; i < WS_MAX_CONN; i++) {
        if (g_ws_conns[i].usado) {
            snprintf(k, sizeof(k), "%d", idx++);
            ng_table_set(ids, k, ng_val_number((double)g_ws_conns[i].fd));
        }
    }
    return ng_val_table(ids);
}

/* Registra o modulo @social */
void ng_social_module_load(NGInterpreter* interp) {
    if (!interp || !interp->globals) return;

    NGTable* social = ng_table_new(32);
    ng_table_set(social, "GerarId", ng_val_native_func("GerarId", ng_social_gerar_id));
    ng_table_set(social, "GerarToken", ng_val_native_func("GerarToken", ng_social_gerar_token));
    ng_table_set(social, "HashSenha", ng_val_native_func("HashSenha", ng_social_hash_senha));
    ng_table_set(social, "VerificarSenha", ng_val_native_func("VerificarSenha", ng_social_verificar_senha));
    ng_table_set(social, "TimeIsso", ng_val_native_func("TimeIsso", ng_social_time_isso));
    ng_table_set(social, "TimeIssoMs", ng_val_native_func("TimeIssoMs", ng_social_time_issoms));
    ng_table_set(social, "SessaoIniciar", ng_val_native_func("SessaoIniciar", ng_social_sessao_iniciar));
    ng_table_set(social, "SessaoObter", ng_val_native_func("SessaoObter", ng_social_sessao_obter));
    ng_table_set(social, "SessaoDestruir", ng_val_native_func("SessaoDestruir", ng_social_sessao_destruir));
    ng_table_set(social, "SessaoLimpar", ng_val_native_func("SessaoLimpar", ng_social_sessao_limpar));
    ng_env_set(interp->globals, "Social", ng_val_table(social));

    NGTable* ws_tbl = ng_table_new(16);
    ng_table_set(ws_tbl, "Enviar", ng_val_native_func("Enviar", ng_ws_enviar));
    ng_table_set(ws_tbl, "EnviarBinario", ng_val_native_func("EnviarBinario", ng_ws_enviar_binario));
    ng_table_set(ws_tbl, "Fechar", ng_val_native_func("Fechar", ng_ws_fechar));
    ng_table_set(ws_tbl, "Aberto", ng_val_native_func("Aberto", ng_ws_aberto));
    ng_table_set(ws_tbl, "Broadcast", ng_val_native_func("Broadcast", ng_ws_broadcast));
    ng_table_set(ws_tbl, "Ids", ng_val_native_func("Ids", ng_ws_ids));
    ng_env_set(interp->globals, "WS", ng_val_table(ws_tbl));
}
