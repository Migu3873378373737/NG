/*
 * ng_nexus_window_null.c — backend headless (sempre compilado).
 *
 * Renderiza apenas no framebuffer em memoria: usado em servidores, CI,
 * testes e sempre como fallback quando nao ha janela disponivel (sem
 * DISPLAY, sem X11/Win32 compilados, ou quando NG_NEXUS_BACKEND=null).
 *
 * Eventos chegam apenas por injecao manual (ng_nexus_evento_injetar).
 */

#include "ng_nexus_internal.h"

#include <stdlib.h>

typedef struct {
    bool aberto;
} NGNexusNullDados;

static bool null_disponivel(void) { return true; }

static bool null_abrir(NGNexusCtx* ctx, char* erro, size_t erro_cap) {
    (void)erro; (void)erro_cap;
    NGNexusNullDados* d = (NGNexusNullDados*)calloc(1, sizeof(NGNexusNullDados));
    if (!d) {
        if (erro && erro_cap) snprintf(erro, erro_cap, "Sem memoria para o backend null.");
        return false;
    }
    d->aberto = true;
    ctx->backend_dados = d;
    return true;
}

static void null_fechar(NGNexusCtx* ctx) {
    free(ctx->backend_dados);
    ctx->backend_dados = NULL;
}

static void null_presentar(NGNexusCtx* ctx) { (void)ctx; }
static void null_pump(NGNexusCtx* ctx) { (void)ctx; }

const NGNexusBackend ng_backend_null = {
    "null",
    null_disponivel,
    null_abrir,
    null_fechar,
    null_presentar,
    null_pump,
    NULL
};
