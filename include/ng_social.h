#ifndef NG_SOCIAL_H
#define NG_SOCIAL_H

#include <stddef.h>
#include <stdint.h>
#include <pthread.h>
#include "ng_interpreter.h"

/* Registra o modulo nativo @social (WebSocket servidor, sessao, upload, identidade). */
void ng_social_module_load(NGInterpreter* interp);

/* Funcoes auxiliares usadas pelo servidor HTTP (ng_http.c) para WebSocket handshake */
void ng_social_sha256(const uint8_t* data, size_t len, uint8_t out[32]);
char* ng_social_hex_encode(const uint8_t* d, size_t n);

/* Sincronizacao de sessoes e WebSocket (compartilhada com ng_http.c) */
#define ng_social_lock() pthread_mutex_lock(&g_social_mutex)
#define ng_social_unlock() pthread_mutex_unlock(&g_social_mutex)
extern pthread_mutex_t g_social_mutex;

/* Estruturas globais WebSocket (compartilhadas com ng_http.c) */
#define WS_MAX_CONN 256

typedef struct {
    bool usado;
    int fd;
    void* ssl;
    time_t ultimo_ativo;
} WSServerConn;

extern WSServerConn g_ws_conns[WS_MAX_CONN];
extern int g_ws_count;

#endif /* NG_SOCIAL_H */
