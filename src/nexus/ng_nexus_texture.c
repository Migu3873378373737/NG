/*
 * ng_nexus_texture.c — registro de texturas e desenho de sprites.
 *
 * Slots com handles numericos (0 = invalido, uso >= 1). O gerenciamento e
 * proprio: alocacao, realocacao do vetor de slots, liberacao idempotente.
 * Nao ha dependencia de GPU: texturas vivem na RAM e sao copiadas para o
 * framebuffer (nearest-neighbor) pelo software renderer.
 */

#include "ng_nexus_internal.h"

#include <math.h>
#include <stdlib.h>

/* Dimensoes aceitas para texturas (1..max, com limite de area). */
static bool area_ok_textura(int l, int a) {
    return l >= 1 && a >= 1 && l <= NG_NEXUS_DIM_MAX && a <= NG_NEXUS_DIM_MAX &&
           (int64_t)l * (int64_t)a <= NG_NEXUS_PIXELS_MAX;
}

static NGNexusTextura* slot(NGNexusCtx* ctx, int id) {
    if (id < 1 || id > ctx->texturas_cap) return NULL;
    NGNexusTextura* t = &ctx->texturas[id - 1];
    if (t->id != id || !t->pixels) return NULL;
    return t;
}

static bool guardar(NGNexusCtx* ctx, uint32_t* px, int l, int a, int* out_id) {
    /* Procura slot livre. */
    int livre = -1;
    for (int i = 0; i < ctx->texturas_cap; i++) {
        if (!ctx->texturas[i].pixels) { livre = i; break; }
    }
    if (livre < 0) {
        if (ctx->texturas_cap >= NG_NEXUS_MAX_TEXTURAS) { free(px); return false; }
        int nova = ctx->texturas_cap ? ctx->texturas_cap * 2 : 16;
        if (nova > NG_NEXUS_MAX_TEXTURAS) nova = NG_NEXUS_MAX_TEXTURAS;
        NGNexusTextura* v = (NGNexusTextura*)realloc(ctx->texturas, (size_t)nova * sizeof(NGNexusTextura));
        if (!v) { free(px); return false; }
        for (int i = ctx->texturas_cap; i < nova; i++) {
            v[i].id = 0; v[i].pixels = NULL; v[i].largura = 0; v[i].altura = 0;
        }
        ctx->texturas = v;
        livre = ctx->texturas_cap;
        ctx->texturas_cap = nova;
    }
    NGNexusTextura* t = &ctx->texturas[livre];
    t->id = livre + 1;
    t->pixels = px;
    t->largura = l;
    t->altura = a;
    ctx->texturas_uso++;
    *out_id = t->id;
    return true;
}

int ng_nexus_textura_criar(int largura, int altura) {
    if (!area_ok_textura(largura, altura)) return 0;
    NGNexusCtx* ctx = ng_nexus_ctx();
    ng_nexus_trava_lock(&ctx->trava);
    uint32_t* px = (uint32_t*)calloc((size_t)largura * (size_t)altura, sizeof(uint32_t));
    int id = 0;
    if (px && !guardar(ctx, px, largura, altura, &id)) {
        ng_nexus_definir_erro(ctx, "Limite de texturas atingido ou falha de alocacao.");
        id = 0;
    }
    ng_nexus_trava_unlock(&ctx->trava);
    return id;
}

bool ng_nexus_textura_destruir(int id) {
    NGNexusCtx* ctx = ng_nexus_ctx();
    ng_nexus_trava_lock(&ctx->trava);
    NGNexusTextura* t = slot(ctx, id);
    if (!t) {
        ng_nexus_definir_erro_fmt(ctx, "Textura %d inexistente.", id);
        ng_nexus_trava_unlock(&ctx->trava);
        return false;
    }
    free(t->pixels);
    t->pixels = NULL;
    t->id = 0;
    t->largura = t->altura = 0;
    if (ctx->texturas_uso > 0) ctx->texturas_uso--;
    ng_nexus_trava_unlock(&ctx->trava);
    return true;
}

int ng_nexus_textura_carregar(const char* caminho) {
    if (!caminho) return 0;
    NGNexusCtx* ctx = ng_nexus_ctx();
    ng_nexus_trava_lock(&ctx->trava);
    uint32_t* px = NULL;
    int l = 0, a = 0;
    int id = 0;
    if (!ng_nexus_img_carregar(caminho, &px, &l, &a, ctx->erro, sizeof(ctx->erro))) {
        ng_nexus_trava_unlock(&ctx->trava);
        return 0;
    }
    if (!guardar(ctx, px, l, a, &id)) {
        ng_nexus_definir_erro(ctx, "Limite de texturas atingido ou falha de alocacao.");
        id = 0;
    }
    ng_nexus_trava_unlock(&ctx->trava);
    return id;
}

bool ng_nexus_textura_salvar(int id, const char* caminho) {
    NGNexusCtx* ctx = ng_nexus_ctx();
    ng_nexus_trava_lock(&ctx->trava);
    NGNexusTextura* t = slot(ctx, id);
    if (!t) {
        ng_nexus_definir_erro_fmt(ctx, "Textura %d inexistente.", id);
        ng_nexus_trava_unlock(&ctx->trava);
        return false;
    }
    bool ok = ng_nexus_img_salvar(caminho, t->pixels, t->largura, t->altura,
                                  ctx->erro, sizeof(ctx->erro));
    ng_nexus_trava_unlock(&ctx->trava);
    return ok;
}

bool ng_nexus_textura_dimensoes(int id, int* largura, int* altura) {
    NGNexusCtx* ctx = ng_nexus_ctx();
    ng_nexus_trava_lock(&ctx->trava);
    NGNexusTextura* t = slot(ctx, id);
    if (!t) {
        ng_nexus_trava_unlock(&ctx->trava);
        return false;
    }
    if (largura) *largura = t->largura;
    if (altura) *altura = t->altura;
    ng_nexus_trava_unlock(&ctx->trava);
    return true;
}

bool ng_nexus_textura_pixel(int id, int x, int y, NGNexusCor* out) {
    NGNexusCtx* ctx = ng_nexus_ctx();
    if (!out) return false;
    ng_nexus_trava_lock(&ctx->trava);
    NGNexusTextura* t = slot(ctx, id);
    bool ok = t && x >= 0 && y >= 0 && x < t->largura && y < t->altura;
    if (ok) *out = ng_nexus_pixel_unpack(t->pixels[(size_t)y * (size_t)t->largura + (size_t)x]);
    ng_nexus_trava_unlock(&ctx->trava);
    return ok;
}

bool ng_nexus_textura_definir_pixel(int id, int x, int y, NGNexusCor cor) {
    NGNexusCtx* ctx = ng_nexus_ctx();
    ng_nexus_trava_lock(&ctx->trava);
    NGNexusTextura* t = slot(ctx, id);
    bool ok = t && x >= 0 && y >= 0 && x < t->largura && y < t->altura;
    if (ok) t->pixels[(size_t)y * (size_t)t->largura + (size_t)x] = ng_nexus_pixel_pack(cor);
    else ng_nexus_definir_erro_fmt(ctx, "Pixel (%d,%d) fora da textura %d.", x, y, id);
    ng_nexus_trava_unlock(&ctx->trava);
    return ok;
}

bool ng_nexus_textura_limpar(int id, NGNexusCor cor) {
    NGNexusCtx* ctx = ng_nexus_ctx();
    ng_nexus_trava_lock(&ctx->trava);
    NGNexusTextura* t = slot(ctx, id);
    bool ok = t != NULL;
    if (ok) {
        uint32_t p = ng_nexus_pixel_pack(cor);
        for (size_t i = 0, n = (size_t)t->largura * (size_t)t->altura; i < n; i++) t->pixels[i] = p;
    } else {
        ng_nexus_definir_erro_fmt(ctx, "Textura %d inexistente.", id);
    }
    ng_nexus_trava_unlock(&ctx->trava);
    return ok;
}

/* Copia por regiao com escala (nearest), aplicando recorte e camera. */
static bool desenhar_regiao(NGNexusCtx* ctx, NGNexusTextura* t,
                            int sx, int sy, int sw, int sh,
                            int dx, int dy, int dw, int dh) {
    if (sw <= 0 || sh <= 0) return false;
    /* Texturas 2D escrevem no fb CPU: drena 3D GPU pendente antes. */
    ng_nexus_gpu_flush_pendente(ctx);
    if (sx < 0) { sw += sx; sx = 0; }
    if (sy < 0) { sh += sy; sy = 0; }
    if (sx >= t->largura || sy >= t->altura) return false;
    if (sx + sw > t->largura) sw = t->largura - sx;
    if (sy + sh > t->altura) sh = t->altura - sy;
    if (sw <= 0 || sh <= 0) return false;
    if (dw <= 0) dw = sw;
    if (dh <= 0) dh = sh;

    /* Espaco de tela (camera aplicada nos dois cantos). */
    int x0 = (int)lrintf(((float)dx - ctx->cam_x) * ctx->cam_zoom);
    int y0 = (int)lrintf(((float)dy - ctx->cam_y) * ctx->cam_zoom);
    int x1 = (int)lrintf(((float)(dx + dw) - ctx->cam_x) * ctx->cam_zoom);
    int y1 = (int)lrintf(((float)(dy + dh) - ctx->cam_y) * ctx->cam_zoom);
    if (x0 == x1 || y0 == y1) return true;

    /* Recorte da caixa de destino contra a viewport + superficie
       (dw/dh >= 0 garante x1 >= x0 e y1 >= y0). */
    int cx0 = x0 < ctx->clip_x ? ctx->clip_x : x0;
    int cy0 = y0 < ctx->clip_y ? ctx->clip_y : y0;
    int cx1 = x1 > ctx->clip_x + ctx->clip_l ? ctx->clip_x + ctx->clip_l : x1;
    int cy1 = y1 > ctx->clip_y + ctx->clip_a ? ctx->clip_y + ctx->clip_a : y1;
    if (cx0 < 0) cx0 = 0;
    if (cy0 < 0) cy0 = 0;
    if (cx1 > ctx->fb_l) cx1 = ctx->fb_l;
    if (cy1 > ctx->fb_a) cy1 = ctx->fb_a;
    if (cx0 >= cx1 || cy0 >= cy1) return true;

    int larg_dest = x1 - x0;
    int alt_dest = y1 - y0;
    for (int y = cy0; y < cy1; y++) {
        int64_t syi = sy + (int64_t)(y - y0) * sh / alt_dest;
        if (syi < sy) syi = sy;
        if (syi >= sy + sh) syi = sy + sh - 1;
        for (int x = cx0; x < cx1; x++) {
            int64_t sxi = sx + (int64_t)(x - x0) * sw / larg_dest;
            if (sxi < sx) sxi = sx;
            if (sxi >= sx + sw) sxi = sx + sw - 1;
            uint32_t p = t->pixels[(size_t)syi * (size_t)t->largura + (size_t)sxi];
            NGNexusCor c = ng_nexus_pixel_unpack(p);
            if (c.a == 0) continue;
            ng_nexus_blend_px(ctx, x, y, c);
        }
    }
    return true;
}

bool ng_nexus_textura_desenhar(int id, int x, int y) {
    NGNexusCtx* ctx = ng_nexus_ctx();
    if (!ctx->fb) return false;
    ng_nexus_trava_lock(&ctx->trava);
    NGNexusTextura* t = slot(ctx, id);
    bool ok = t != NULL;
    if (ok) ok = desenhar_regiao(ctx, t, 0, 0, t->largura, t->altura, x, y, 0, 0);
    else ng_nexus_definir_erro_fmt(ctx, "Textura %d inexistente.", id);
    ng_nexus_trava_unlock(&ctx->trava);
    return ok;
}

bool ng_nexus_sprite(int id, int sx, int sy, int sw, int sh,
                     int x, int y, int dw, int dh) {
    NGNexusCtx* ctx = ng_nexus_ctx();
    if (!ctx->fb) return false;
    ng_nexus_trava_lock(&ctx->trava);
    NGNexusTextura* t = slot(ctx, id);
    bool ok = t != NULL;
    if (ok) ok = desenhar_regiao(ctx, t, sx, sy, sw, sh, x, y, dw, dh);
    else ng_nexus_definir_erro_fmt(ctx, "Textura %d inexistente.", id);
    ng_nexus_trava_unlock(&ctx->trava);
    return ok;
}
