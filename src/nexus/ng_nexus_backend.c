/*
 * ng_nexus_backend.c — registro e selecao de backends do Nexus Core.
 *
 * A lista reflete o que foi compilado neste binario MAIS os backends
 * registrados em tempo de execucao por bibliotecas padrao nativas
 * (ng_nexus_backend_registrar — ex.: uma biblioteca @opengl ou @vulkan
 * registrando um backend acelerado); a disponibilidade em tempo de execucao
 * e consultada antes de abrir.
 *
 * Ordem: backends de janela/embutidos primeiro (escolha "auto"), depois os
 * registrados, headless por ultimo. O backend "terminal" nunca entra no modo
 * "auto" (apenas explicito por nome). O backend "null" e sempre compilado.
 *
 * Backends registrados sao mantidos pelo chamador e por este registro; o
 * registro nao e desfeito por ng_nexus_shutdown (vida util do processo).
 */

#include "ng_nexus_internal.h"

#include <stdlib.h>
#include <string.h>

static NGNexusBackend g_ext[NG_NEXUS_MAX_BACKENDS_EXT];
static char g_ext_nome[NG_NEXUS_MAX_BACKENDS_EXT][64];
static size_t g_ext_count = 0;

bool ng_nexus_backend_registrar(const NGNexusBackend* backend) {
    if (!backend || !backend->nome || !backend->nome[0] || !backend->abrir) return false;
    /* atualiza registro existente com mesmo nome */
    for (size_t i = 0; i < g_ext_count; i++) {
        if (strcmp(g_ext_nome[i], backend->nome) == 0) {
            g_ext[i] = *backend;
            g_ext[i].nome = g_ext_nome[i];
            return true;
        }
    }
    if (g_ext_count >= NG_NEXUS_MAX_BACKENDS_EXT) return false;
    size_t i = g_ext_count++;
    g_ext[i] = *backend;
    snprintf(g_ext_nome[i], sizeof(g_ext_nome[i]), "%s", backend->nome);
    g_ext[i].nome = g_ext_nome[i];
    return true;
}

bool ng_nexus_backend_registrado(const char* nome) {
    if (!nome || !*nome) return false;
    const NGNexusBackend* lista[NG_NEXUS_MAX_BACKENDS_EXT + 8];
    size_t n = ng_nexus_backends_disponiveis(lista, sizeof(lista) / sizeof(lista[0]));
    for (size_t i = 0; i < n; i++)
        if (strcmp(lista[i]->nome, nome) == 0) return true;
    return false;
}

/* Nome forcado pela API (menor precedencia que NG_NEXUS_BACKEND). */
static char g_forcado_api[64] = {0};

bool ng_nexus_backend_definir(const char* nome) {
    if (!nome) { g_forcado_api[0] = '\0'; return true; }
    snprintf(g_forcado_api, sizeof(g_forcado_api), "%s", nome);
    return true;
}

const char* ng_nexus_backend_forcado_api(void) { return g_forcado_api; }

size_t ng_nexus_backends_disponiveis(const NGNexusBackend** out, size_t max) {
    size_t n = 0;
#ifdef _WIN32
    if (n < max && out) out[n++] = &ng_backend_win32;
#endif
#ifdef NG_HAS_X11
    if (n < max && out) out[n++] = &ng_backend_x11;
#endif
    if (n < max && out) out[n++] = &ng_backend_terminal;
    for (size_t i = 0; i < g_ext_count; i++) {
        if (n < max && out) out[n++] = &g_ext[i];
    }
    if (n < max && out) out[n++] = &ng_backend_null;
    return n;
}

const char* ng_nexus_backends(void) {
    static char lista[256] = {0};
    lista[0] = '\0';
    const NGNexusBackend* b[NG_NEXUS_MAX_BACKENDS_EXT + 8];
    size_t n = ng_nexus_backends_disponiveis(b, sizeof(b) / sizeof(b[0]));
    size_t off = 0;
    for (size_t i = 0; i < n && off + 16 < sizeof(lista); i++) {
        off += (size_t)snprintf(lista + off, sizeof(lista) - off, "%s%s",
                                i ? " " : "", b[i]->nome);
    }
    return lista;
}
