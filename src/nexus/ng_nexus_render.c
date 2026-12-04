/*
 * ng_nexus_render.c — software renderer (Core de CPU do Nexus Core).
 *
 * Superficie RGBA8888 empacotada em 0xAARRGGBB, blend src-over, recorte por
 * viewport e camera 2d. Todas as primitivas passam pela camera, exceto Limpar
 * (limpa a superficie inteira, como um clear real de quadro).
 *
 * Nao ha dependencias externas aqui: este e o renderizador de fallback garantido
 * em todas as plataformas (Android, Linux, Windows, sem janela).
 */

#include "ng_nexus_internal.h"

#include <math.h>
#include <stdlib.h>

/* Blend src-over sem pre-multiplicacao, em aritmetica inteira exata:
     N = cs*As*255 + cd*Ad*(255-As)
     D = As*255 + Ad*(255-As)          -> canal = (N + D/2) / D
     A = (D + 127) / 255                              */
static NGNexusPixel blend_px(NGNexusPixel dst, NGNexusPixel src) {
    unsigned as = (src >> 24) & 0xFFu;
    if (as == 255u) return src;
    if (as == 0u) return dst;

    unsigned ad = (dst >> 24) & 0xFFu;
    unsigned ia = 255u - as;
    unsigned d = as * 255u + ad * ia;
    if (d == 0) return 0u;

    unsigned ssr = (src >> 16) & 0xFFu, ssg = (src >> 8) & 0xFFu, ssb = src & 0xFFu;
    unsigned dsr = (dst >> 16) & 0xFFu, dsg = (dst >> 8) & 0xFFu, dsb = dst & 0xFFu;

    unsigned nr = ssr * as * 255u + dsr * ad * ia;
    unsigned ng = ssg * as * 255u + dsg * ad * ia;
    unsigned nb = ssb * as * 255u + dsb * ad * ia;
    unsigned a = (d + 127u) / 255u;

    return (a << 24) | (((nr + d / 2) / d) << 16) |
           (((ng + d / 2) / d) << 8) | ((nb + d / 2) / d);
}

void ng_nexus_blend_px(NGNexusCtx* ctx, int x, int y, NGNexusCor c) {
    if (x < ctx->clip_x || y < ctx->clip_y ||
        x >= ctx->clip_x + ctx->clip_l || y >= ctx->clip_y + ctx->clip_a) {
        return;
    }
    if (x < 0 || y < 0 || x >= ctx->fb_l || y >= ctx->fb_a) return;
    size_t i = (size_t)y * (size_t)ctx->fb_l + (size_t)x;
    ctx->fb[i] = blend_px(ctx->fb[i], ng_nexus_pixel_pack(c));
}

/* Camera mundo -> tela: (v - cam) * zoom. */
static inline int cx_(NGNexusCtx* ctx, int x) {
    return (int)lrintf(((float)x - ctx->cam_x) * ctx->cam_zoom);
}
static inline int cy_(NGNexusCtx* ctx, int y) {
    return (int)lrintf(((float)y - ctx->cam_y) * ctx->cam_zoom);
}

void ng_nexus_render_reset(NGNexusCtx* ctx) {
    ctx->clip_x = 0;
    ctx->clip_y = 0;
    ctx->clip_l = ctx->fb_l;
    ctx->clip_a = ctx->fb_a;
    ctx->cam_x = 0.0f;
    ctx->cam_y = 0.0f;
    ctx->cam_zoom = 1.0f;
}

void ng_nexus_render_limpar(NGNexusCtx* ctx, NGNexusCor c) {
    if (!ctx->fb) return;
    NGNexusPixel p = ng_nexus_pixel_pack(c);
    if (c.a == 255) {
        /* Caminho rapido: preenchimento uniforme. */
        for (size_t i = 0, n = (size_t)ctx->fb_l * (size_t)ctx->fb_a; i < n; i++) {
            ctx->fb[i] = p;
        }
        return;
    }
    for (size_t i = 0, n = (size_t)ctx->fb_l * (size_t)ctx->fb_a; i < n; i++) {
        ctx->fb[i] = blend_px(ctx->fb[i], p);
    }
}

void ng_nexus_render_pixel(NGNexusCtx* ctx, int x, int y, NGNexusCor c) {
    ng_nexus_blend_px(ctx, cx_(ctx, x), cy_(ctx, y), c);
}

void ng_nexus_render_linha(NGNexusCtx* ctx, int x1, int y1, int x2, int y2, NGNexusCor c) {
    x1 = cx_(ctx, x1);
    y1 = cy_(ctx, y1);
    x2 = cx_(ctx, x2);
    y2 = cy_(ctx, y2);

    int dx = abs(x2 - x1), sx = x1 < x2 ? 1 : -1;
    int dy = -abs(y2 - y1), sy = y1 < y2 ? 1 : -1;
    int err = dx + dy;
    for (;;) {
        ng_nexus_blend_px(ctx, x1, y1, c);
        if (x1 == x2 && y1 == y2) break;
        int e2 = 2 * err;
        if (e2 >= dy) { err += dy; x1 += sx; }
        if (e2 <= dx) { err += dx; y1 += sy; }
    }
}

void ng_nexus_render_retangulo(NGNexusCtx* ctx, int x, int y, int l, int a,
                               NGNexusCor c, bool preenchido) {
    if (l == 0 || a == 0) return;
    int x0 = cx_(ctx, x), y0 = cy_(ctx, y);
    int x1 = cx_(ctx, x + (l > 0 ? l - 1 : l + 1));
    int y1 = cy_(ctx, y + (a > 0 ? a - 1 : a + 1));
    if (x0 > x1) { int t = x0; x0 = x1; x1 = t; }
    if (y0 > y1) { int t = y0; y0 = y1; y1 = t; }

    if (preenchido) {
        int iy0 = y0 < ctx->clip_y ? ctx->clip_y : y0;
        int iy1 = y1 >= ctx->clip_y + ctx->clip_a ? ctx->clip_y + ctx->clip_a - 1 : y1;
        int ix0 = x0 < ctx->clip_x ? ctx->clip_x : x0;
        int ix1 = x1 >= ctx->clip_x + ctx->clip_l ? ctx->clip_x + ctx->clip_l - 1 : x1;
        for (int yy = iy0; yy <= iy1; yy++) {
            for (int xx = ix0; xx <= ix1; xx++) ng_nexus_blend_px(ctx, xx, yy, c);
        }
        return;
    }
    ng_nexus_render_linha(ctx, x0, y0, x1, y0, c);
    ng_nexus_render_linha(ctx, x1, y0, x1, y1, c);
    ng_nexus_render_linha(ctx, x1, y1, x0, y1, c);
    ng_nexus_render_linha(ctx, x0, y1, x0, y0, c);
}

void ng_nexus_render_circulo(NGNexusCtx* ctx, int cx, int cy, int r,
                             NGNexusCor c, bool preenchido) {
    if (r <= 0) {
        ng_nexus_render_pixel(ctx, cx, cy, c);
        return;
    }
    int sx = cx_(ctx, cx), sy = cy_(ctx, cy);
    int raio = (int)lrintf((float)r * ctx->cam_zoom);
    if (raio < 1) raio = 1;

    if (preenchido) {
        for (int dy = -raio; dy <= raio; dy++) {
            double dentro = (double)(raio * raio - dy * dy);
            if (dentro < 0) continue;
            int dx = (int)floor(sqrt((double)dentro) + 0.5);
            int yy = sy + dy;
            for (int xx = sx - dx; xx <= sx + dx; xx++) {
                ng_nexus_blend_px(ctx, xx, yy, c);
            }
        }
        return;
    }

    /* Contorno: algoritmo do ponto medio (simetria octante). */
    int x = raio, y = 0, erro = 1 - raio;
    while (x >= y) {
        ng_nexus_blend_px(ctx, sx + x, sy + y, c);
        ng_nexus_blend_px(ctx, sx + y, sy + x, c);
        ng_nexus_blend_px(ctx, sx - y, sy + x, c);
        ng_nexus_blend_px(ctx, sx - x, sy + y, c);
        ng_nexus_blend_px(ctx, sx - x, sy - y, c);
        ng_nexus_blend_px(ctx, sx - y, sy - x, c);
        ng_nexus_blend_px(ctx, sx + y, sy - x, c);
        ng_nexus_blend_px(ctx, sx + x, sy - y, c);
        y++;
        if (erro < 0) {
            erro += 2 * y + 1;
        } else {
            x--;
            erro += 2 * (y - x) + 1;
        }
    }
}

/* Preenchimento por funcoes de borda na caixa delimitadora (recortada). */
void ng_nexus_render_triangulo(NGNexusCtx* ctx, int x1, int y1, int x2, int y2,
                               int x3, int y3, NGNexusCor c, bool preenchido) {
    int ax = cx_(ctx, x1), ay = cy_(ctx, y1);
    int bx = cx_(ctx, x2), by = cy_(ctx, y2);
    int cxx = cx_(ctx, x3), cyy = cy_(ctx, y3);

    if (!preenchido) {
        ng_nexus_render_linha(ctx, ax, ay, bx, by, c);
        ng_nexus_render_linha(ctx, bx, by, cxx, cyy, c);
        ng_nexus_render_linha(ctx, cxx, cyy, ax, ay, c);
        return;
    }

    int minx = ax < bx ? ax : bx;
    int maxx = ax > bx ? ax : bx;
    int miny = ay < by ? ay : by;
    int maxy = ay > by ? ay : by;
    if (cxx < minx) minx = cxx;
    if (cxx > maxx) maxx = cxx;
    if (cyy < miny) miny = cyy;
    if (cyy > maxy) maxy = cyy;

    if (minx < ctx->clip_x) minx = ctx->clip_x;
    if (miny < ctx->clip_y) miny = ctx->clip_y;
    if (maxx >= ctx->clip_x + ctx->clip_l) maxx = ctx->clip_x + ctx->clip_l - 1;
    if (maxy >= ctx->clip_y + ctx->clip_a) maxy = ctx->clip_y + ctx->clip_a - 1;

    long area = (long)(bx - ax) * (cyy - ay) - (long)(by - ay) * (cxx - ax);
    if (area == 0) return;
    bool ccw = area > 0;

    for (int y = miny; y <= maxy; y++) {
        for (int x = minx; x <= maxx; x++) {
            long w0 = (long)(bx - ax) * (y - ay) - (long)(by - ay) * (x - ax);
            long w1 = (long)(cxx - bx) * (y - by) - (long)(cyy - by) * (x - bx);
            long w2 = (long)(ax - cxx) * (y - cyy) - (long)(ay - cyy) * (x - cxx);
            bool dentro = ccw ? (w0 >= 0 && w1 >= 0 && w2 >= 0)
                              : (w0 <= 0 && w1 <= 0 && w2 <= 0);
            if (dentro) ng_nexus_blend_px(ctx, x, y, c);
        }
    }
}

void ng_nexus_render_texto(NGNexusCtx* ctx, int x, int y, const char* texto,
                           NGNexusCor c, int escala) {
    if (!texto) return;
    int e = escala > 0 ? escala : 1;
    /* A camera acompanha texto e tamanho (zoom afeta a escala final). */
    int zoom_e = (int)lrintf((float)e * ctx->cam_zoom);
    if (zoom_e < 1) zoom_e = 1;

    int px = cx_(ctx, x);
    int py = cy_(ctx, y);
    int cursor = px;

    for (const unsigned char* s = (const unsigned char*)texto; *s; s++) {
        if (*s == '\n') {
            cursor = px;
            py += (NG_FONTE_ALT + 2) * zoom_e;
            continue;
        }
        if (*s == '\r') continue;
        unsigned char code = *s;
        if (code < NG_FONTE_PRIMEIRO || code > 126) code = '?';
        const unsigned char* glifo = ng_fonte_glifos[code - NG_FONTE_PRIMEIRO];

        for (int gy = 0; gy < NG_FONTE_ALT; gy++) {
            unsigned char linha = glifo[gy];
            if (linha == 0) continue;
            for (int gx = 0; gx < NG_FONTE_LARG; gx++) {
                if (!(linha & (unsigned char)(0x80u >> gx))) continue;
                for (int sy = 0; sy < zoom_e; sy++) {
                    for (int sxx = 0; sxx < zoom_e; sxx++) {
                        ng_nexus_blend_px(ctx, cursor + gx * zoom_e + sxx,
                                          py + gy * zoom_e + sy, c);
                    }
                }
            }
        }
        cursor += NG_FONTE_LARG * zoom_e;
    }
}
