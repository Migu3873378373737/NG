/*
 * ng_nexus_event.c — fila de eventos e estado de entrada do Nexus Core.
 *
 * A fila e circular (drop do mais antigo quando cheia) e e preenchida por:
 *   - backends de janela (X11/Win32) durante ng_nexus_atualizar()/pump;
 *   - injecao manual (testes e modo headless).
 *
 * Todo o acesso passa pela trava recursiva do contexto: a API e chamada
 * pela thread do interpretador, mas o backend pode injetar durante o pump.
 */

#include "ng_nexus_internal.h"

#include <stdlib.h>

bool ng_nexus_fila_push(NGNexusCtx* ctx, const NGNexusEvento* ev) {
    if (!ctx || !ev) return false;
    if (ctx->fila_count >= NG_NEXUS_FILA_EVENTOS) {
        /* Fila cheia: descarta o mais antigo para nunca perder o fechamento. */
        ctx->fila_head = (ctx->fila_head + 1) % NG_NEXUS_FILA_EVENTOS;
        ctx->fila_count--;
    }
    int tail = (ctx->fila_head + ctx->fila_count) % NG_NEXUS_FILA_EVENTOS;
    ctx->fila[tail] = *ev;
    ctx->fila_count++;
    return true;
}

bool ng_nexus_fila_pop(NGNexusCtx* ctx, NGNexusEvento* out) {
    if (!ctx || !out || ctx->fila_count <= 0) return false;
    *out = ctx->fila[ctx->fila_head];
    ctx->fila_head = (ctx->fila_head + 1) % NG_NEXUS_FILA_EVENTOS;
    ctx->fila_count--;
    return true;
}

void ng_nexus_fila_limpar(NGNexusCtx* ctx) {
    if (!ctx) return;
    ctx->fila_head = 0;
    ctx->fila_count = 0;
}

/* Atualiza o estado instantaneo (teclas, mouse) a partir de um evento. */
void ng_nexus_input_atualizar(NGNexusCtx* ctx, const NGNexusEvento* ev) {
    if (!ctx || !ev) return;
    switch (ev->tipo) {
        case NG_NEXUS_EVT_TECLA:
            if (ev->tecla >= 0 && ev->tecla < NG_NEXUS_MAX_TECLAS) {
                ctx->teclas[ev->tecla] = ev->pressionada;
            }
            break;
        case NG_NEXUS_EVT_MOUSE_MOVER:
        case NG_NEXUS_EVT_TOQUE:
            ctx->mouse_x = ev->x;
            ctx->mouse_y = ev->y;
            if (ev->tipo == NG_NEXUS_EVT_TOQUE) ctx->mouse_esq = ev->pressionada;
            break;
        case NG_NEXUS_EVT_MOUSE_BOTAO:
            ctx->mouse_x = ev->x;
            ctx->mouse_y = ev->y;
            if (ev->botao == 0) ctx->mouse_esq = ev->pressionada;
            else if (ev->botao == 1) ctx->mouse_meio = ev->pressionada;
            else if (ev->botao == 2) ctx->mouse_dir = ev->pressionada;
            break;
        case NG_NEXUS_EVT_JANELA:
            if (ev->largura > 0 && ev->altura > 0) {
                ctx->req_l = ev->largura;
                ctx->req_a = ev->altura;
            }
            break;
        default:
            break;
    }
}

bool ng_nexus_evento(NGNexusEvento* out) {
    if (!out) return false;
    NGNexusCtx* ctx = ng_nexus_ctx();
    ng_nexus_trava_lock(&ctx->trava);
    bool ok = ng_nexus_fila_pop(ctx, out);
    if (ok) {
        ng_nexus_input_atualizar(ctx, out);
        if (out->tipo == NG_NEXUS_EVT_FECHAR) ctx->fechamento_solicitado = true;
    }
    ng_nexus_trava_unlock(&ctx->trava);
    return ok;
}

bool ng_nexus_evento_injetar(const NGNexusEvento* ev) {
    if (!ev) return false;
    NGNexusCtx* ctx = ng_nexus_ctx();
    ng_nexus_trava_lock(&ctx->trava);
    bool ok = ng_nexus_fila_push(ctx, ev);
    ng_nexus_input_atualizar(ctx, ev);
    if (ev->tipo == NG_NEXUS_EVT_FECHAR) ctx->fechamento_solicitado = true;
    ng_nexus_trava_unlock(&ctx->trava);
    return ok;
}

bool ng_nexus_evento_limpar(void) {
    NGNexusCtx* ctx = ng_nexus_ctx();
    ng_nexus_trava_lock(&ctx->trava);
    ng_nexus_fila_limpar(ctx);
    ng_nexus_trava_unlock(&ctx->trava);
    return true;
}

bool ng_nexus_tecla_pressionada(int tecla) {
    if (tecla < 0 || tecla >= NG_NEXUS_MAX_TECLAS) return false;
    NGNexusCtx* ctx = ng_nexus_ctx();
    ng_nexus_trava_lock(&ctx->trava);
    bool ok = ctx->teclas[tecla];
    ng_nexus_trava_unlock(&ctx->trava);
    return ok;
}

/* Codigos de teclas especiais (fora da faixa ASCII). */
#define NG_TECLA_ESQ    256
#define NG_TECLA_DIR    257
#define NG_TECLA_CIMA   258
#define NG_TECLA_BAIXO  259
#define NG_TECLA_SHIFT  260
#define NG_TECLA_CTRL   261
#define NG_TECLA_ALT    262
#define NG_TECLA_ESC    263
#define NG_TECLA_TAB    264
#define NG_TECLA_PGUP   265
#define NG_TECLA_PGDN   266
#define NG_TECLA_HOME   267
#define NG_TECLA_END    268

int ng_nexus_tecla_codigo(const char* nome) {
    if (!nome || !*nome) return 0;
    /* ASCII simples (uma letra/digito) mapeia direto. */
    if (nome[1] == '\0') return (unsigned char)nome[0];

    static const struct { const char* nome; int codigo; } mapa[] = {
        {"esq", NG_TECLA_ESQ}, {"esquerda", NG_TECLA_ESQ}, {"left", NG_TECLA_ESQ},
        {"dir", NG_TECLA_DIR}, {"direita", NG_TECLA_DIR}, {"right", NG_TECLA_DIR},
        {"cima", NG_TECLA_CIMA}, {"up", NG_TECLA_CIMA},
        {"baixo", NG_TECLA_BAIXO}, {"down", NG_TECLA_BAIXO},
        {"shift", NG_TECLA_SHIFT}, {"ctrl", NG_TECLA_CTRL}, {"alt", NG_TECLA_ALT},
        {"esc", NG_TECLA_ESC}, {"escape", NG_TECLA_ESC},
        {"tab", NG_TECLA_TAB},
        {"pgup", NG_TECLA_PGUP}, {"pageup", NG_TECLA_PGUP}, {"page_up", NG_TECLA_PGUP},
        {"pgdn", NG_TECLA_PGDN}, {"pagedown", NG_TECLA_PGDN}, {"page_down", NG_TECLA_PGDN},
        {"home", NG_TECLA_HOME}, {"inicio", NG_TECLA_HOME},
        {"end", NG_TECLA_END}, {"fim", NG_TECLA_END},
        {"espaco", ' '}, {"space", ' '},
        {"enter", '\r'}, {"return", '\r'},
        {"backspace", 8},
        {NULL, 0}
    };
    for (int i = 0; mapa[i].nome; i++) {
        if (strcmp(mapa[i].nome, nome) == 0) return mapa[i].codigo;
    }
    return 0;
}

int ng_nexus_roda_consumir(void) {
    NGNexusCtx* ctx = ng_nexus_ctx();
    ng_nexus_trava_lock(&ctx->trava);
    int r = ctx->roda;
    ctx->roda = 0;
    ng_nexus_trava_unlock(&ctx->trava);
    return r;
}


bool ng_nexus_mouse_meio(int* x, int* y, bool* botao_meio) {
    NGNexusCtx* ctx = ng_nexus_ctx();
    ng_nexus_trava_lock(&ctx->trava);
    if (x) *x = ctx->mouse_x;
    if (y) *y = ctx->mouse_y;
    if (botao_meio) *botao_meio = ctx->mouse_meio;
    ng_nexus_trava_unlock(&ctx->trava);
    return true;
}

bool ng_nexus_mouse(int* x, int* y, bool* botao_esq) {
    NGNexusCtx* ctx = ng_nexus_ctx();
    ng_nexus_trava_lock(&ctx->trava);
    if (x) *x = ctx->mouse_x;
    if (y) *y = ctx->mouse_y;
    if (botao_esq) *botao_esq = ctx->mouse_esq;
    ng_nexus_trava_unlock(&ctx->trava);
    return true;
}
