/*
 * ng_nexus_3d.c — Base 3D do Nexus Core.
 *
 * Rasterizador de triangulos por software sobre o MESMO framebuffer 2D:
 *   - matrizes 4x4 (column-major), pipeline model -> view -> projecao;
 *   - projecao perspectiva (OpenGL) ou ortografica;
 *   - z-buffer de profundidade (float);
 *   - clipping de triangulos contra o plano "perto" (near);
 *   - interpolacao perspectiva-correta de cor e profundidade;
 *   - iluminacao simples Lambert: ambiente + direcional (fabs(dot));
 *   - culling de face traseira (opcional);
 *   - pool de malhas (triangle soup com normais + cor por vertice);
 *   - geradores de malha: cubo, esfera, cilindro, plano, engrenagem (GLUT-style).
 *
 * 2D e 3D coexistem: primitivas 2D continuam desenhando em espaco de tela
 * (sem z-test); malhas 3D respeitam o z-buffer. Thread: Core 0, com a trava
 * recursiva do contexto (mesma politica da API 2D).
 */

#include "ng_nexus_internal.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

#define PI_F 3.14159265358979323846f
#define Z_INF 1.0e30f

/* ======================= Malha ======================= */

typedef struct NGNexusMalha3D {
    int id;                 /* slot+1; 0 = livre */
    NGNexusVertice3D* verts;
    size_t n_verts;         /* sempre sopa de triangulos (n_verts % 3 == 0) */
    bool usada;
} NGNexusMalha3D;

/* ======================= Matrizes ======================= */

static NGNexusMat4 m4_ident(void) {
    NGNexusMat4 r;
    memset(&r, 0, sizeof(r));
    r.m[0] = r.m[5] = r.m[10] = r.m[15] = 1.0f;
    return r;
}

static NGNexusMat4 m4_mul(NGNexusMat4 a, NGNexusMat4 b) {
    /* a * b (column-major) */
    NGNexusMat4 r;
    for (int col = 0; col < 4; col++) {
        for (int row = 0; row < 4; row++) {
            float s = 0.0f;
            for (int k = 0; k < 4; k++) s += a.m[k * 4 + row] * b.m[col * 4 + k];
            r.m[col * 4 + row] = s;
        }
    }
    return r;
}

typedef struct { float x, y, z, w; } V4;

static V4 m4_mul_v4(NGNexusMat4 m, V4 v) {
    V4 r;
    r.x = m.m[0] * v.x + m.m[4] * v.y + m.m[8]  * v.z + m.m[12] * v.w;
    r.y = m.m[1] * v.x + m.m[5] * v.y + m.m[9]  * v.z + m.m[13] * v.w;
    r.z = m.m[2] * v.x + m.m[6] * v.y + m.m[10] * v.z + m.m[14] * v.w;
    r.w = m.m[3] * v.x + m.m[7] * v.y + m.m[11] * v.z + m.m[15] * v.w;
    return r;
}

static NGNexusVec3 v3(float x, float y, float z) { NGNexusVec3 r = {x, y, z}; return r; }
static NGNexusVec3 v3_sub(NGNexusVec3 a, NGNexusVec3 b) { return v3(a.x - b.x, a.y - b.y, a.z - b.z); }
static NGNexusVec3 v3_scale(NGNexusVec3 a, float s) { return v3(a.x * s, a.y * s, a.z * s); }
static float v3_dot(NGNexusVec3 a, NGNexusVec3 b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
static NGNexusVec3 v3_cross(NGNexusVec3 a, NGNexusVec3 b) {
    return v3(a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x);
}
static NGNexusVec3 v3_norm(NGNexusVec3 a) {
    float l = sqrtf(v3_dot(a, a));
    if (l < 1e-12f) return v3(0.0f, 0.0f, 1.0f);
    return v3_scale(a, 1.0f / l);
}

/* transformar ponto (w=1) por matriz 3x3 superior (normals, sem translacao) */
static NGNexusVec3 m4_mul_dir3(NGNexusMat4 m, NGNexusVec3 v) {
    NGNexusVec3 r;
    r.x = m.m[0] * v.x + m.m[4] * v.y + m.m[8]  * v.z;
    r.y = m.m[1] * v.x + m.m[5] * v.y + m.m[9]  * v.z;
    r.z = m.m[2] * v.x + m.m[6] * v.y + m.m[10] * v.z;
    return r;
}

static NGNexusMat4 m4_translate(NGNexusVec3 t) {
    NGNexusMat4 r = m4_ident();
    r.m[12] = t.x; r.m[13] = t.y; r.m[14] = t.z;
    return r;
}
static NGNexusMat4 m4_scale(NGNexusVec3 s) {
    NGNexusMat4 r = m4_ident();
    r.m[0] = s.x; r.m[5] = s.y; r.m[10] = s.z;
    return r;
}
static NGNexusMat4 m4_rot_x(float a) {
    NGNexusMat4 r = m4_ident();
    float c = cosf(a), s = sinf(a);
    r.m[5] = c; r.m[9] = -s; r.m[6] = s; r.m[10] = c;
    return r;
}
static NGNexusMat4 m4_rot_y(float a) {
    NGNexusMat4 r = m4_ident();
    float c = cosf(a), s = sinf(a);
    r.m[0] = c; r.m[8] = s; r.m[2] = -s; r.m[10] = c;
    return r;
}
static NGNexusMat4 m4_rot_z(float a) {
    NGNexusMat4 r = m4_ident();
    float c = cosf(a), s = sinf(a);
    r.m[0] = c; r.m[4] = -s; r.m[1] = s; r.m[5] = c;
    return r;
}

NGNexusMat4 ng_nexus_mat4_trs(NGNexusVec3 pos, NGNexusVec3 rot_graus, NGNexusVec3 escala) {
    const float d2r = PI_F / 180.0f;
    NGNexusMat4 t = m4_translate(pos);
    NGNexusMat4 rx = m4_rot_x(rot_graus.x * d2r);
    NGNexusMat4 ry = m4_rot_y(rot_graus.y * d2r);
    NGNexusMat4 rz = m4_rot_z(rot_graus.z * d2r);
    NGNexusMat4 s = m4_scale(escala);
    /* T * Rz * Ry * Rx * S */
    return m4_mul(t, m4_mul(rz, m4_mul(ry, m4_mul(rx, s))));
}

static NGNexusMat4 m4_look_at(NGNexusVec3 eye, NGNexusVec3 center, NGNexusVec3 up) {
    NGNexusVec3 f = v3_norm(v3_sub(center, eye));        /* forward */
    NGNexusVec3 s = v3_norm(v3_cross(f, up));            /* right */
    NGNexusVec3 u = v3_cross(s, f);                      /* true up */
    NGNexusMat4 r = m4_ident();
    r.m[0] = s.x;  r.m[4] = s.y;  r.m[8]  = s.z;  r.m[12] = -v3_dot(s, eye);
    r.m[1] = u.x;  r.m[5] = u.y;  r.m[9]  = u.z;  r.m[13] = -v3_dot(u, eye);
    r.m[2] = -f.x; r.m[6] = -f.y; r.m[10] = -f.z; r.m[14] = v3_dot(f, eye);
    r.m[3] = 0.0f; r.m[7] = 0.0f; r.m[11] = 0.0f; r.m[15] = 1.0f;
    return r;
}

static NGNexusMat4 m4_perspective(float fovy_rad, float aspect, float znear, float zfar) {
    NGNexusMat4 r;
    memset(&r, 0, sizeof(r));
    float f = 1.0f / tanf(fovy_rad * 0.5f);
    if (aspect <= 0.0f) aspect = 1.0f;
    if (znear < 1e-4f) znear = 1e-4f;
    if (zfar <= znear) zfar = znear + 1.0f;
    r.m[0] = f / aspect;
    r.m[5] = f;
    r.m[10] = (zfar + znear) / (znear - zfar);
    r.m[11] = -1.0f;
    r.m[14] = 2.0f * zfar * znear / (znear - zfar);
    r.m[15] = 0.0f;
    return r;
}

static NGNexusMat4 m4_ortho(float l, float rr, float b, float t, float zn, float zf) {
    NGNexusMat4 r = m4_ident();
    if (rr == l) rr = l + 1e-4f;
    if (t == b) t = b + 1e-4f;
    if (zf == zn) zf = zn + 1e-4f;
    r.m[0] = 2.0f / (rr - l);
    r.m[5] = 2.0f / (t - b);
    r.m[10] = -2.0f / (zf - zn);
    r.m[12] = -(rr + l) / (rr - l);
    r.m[13] = -(t + b) / (t - b);
    r.m[14] = -(zf + zn) / (zf - zn);
    return r;
}

/* ======================= Init / cleanup ======================= */

void ng_nexus_3d_init(NGNexusCtx* ctx) {
    ctx->modo3d = false;
    ctx->proj3d = m4_perspective(60.0f * PI_F / 180.0f, 4.0f / 3.0f, 0.1f, 100.0f);
    ctx->view3d = m4_look_at(v3(0.0f, 0.0f, 5.0f), v3(0.0f, 0.0f, 0.0f), v3(0.0f, 1.0f, 0.0f));
    ctx->perto3d = 0.1f;
    ctx->luz_dir = v3_norm(v3(-0.4f, -0.7f, -1.0f));
    ctx->luz_cor = (NGNexusCor){255, 255, 255, 255};
    ctx->ambiente3d = (NGNexusCor){32, 32, 32, 255};
    ctx->culling3d = false;
    ctx->zbuf = NULL;
    ctx->zbuf_l = ctx->zbuf_a = 0;
    ctx->malhas = NULL;
    ctx->malhas_cap = 0;
    ctx->malhas_uso = 0;
}

void ng_nexus_3d_liberar_zbuf(NGNexusCtx* ctx) {
    free(ctx->zbuf);
    ctx->zbuf = NULL;
    ctx->zbuf_l = ctx->zbuf_a = 0;
}

bool ng_nexus_3d_alocar_zbuf(NGNexusCtx* ctx, int l, int a) {
    ng_nexus_3d_liberar_zbuf(ctx);
    if (l <= 0 || a <= 0) return false;
    ctx->zbuf = (float*)malloc((size_t)l * (size_t)a * sizeof(float));
    if (!ctx->zbuf) return false;
    ctx->zbuf_l = l;
    ctx->zbuf_a = a;
    ng_nexus_3d_limpar_profundidade_ctx(ctx);
    return true;
}

void ng_nexus_3d_limpar_profundidade_ctx(NGNexusCtx* ctx) {
    if (!ctx->zbuf) return;
    size_t n = (size_t)ctx->zbuf_l * (size_t)ctx->zbuf_a;
    for (size_t i = 0; i < n; i++) ctx->zbuf[i] = Z_INF;
}

static void malha_liberar(NGNexusMalha3D* m) {
    free(m->verts);
    m->verts = NULL;
    m->n_verts = 0;
    m->usada = false;
    m->id = 0;
}

void ng_nexus_3d_liberar(NGNexusCtx* ctx) {
    if (ctx->malhas) {
        for (int i = 0; i < ctx->malhas_cap; i++) malha_liberar(&ctx->malhas[i]);
        free(ctx->malhas);
    }
    ctx->malhas = NULL;
    ctx->malhas_cap = 0;
    ctx->malhas_uso = 0;
    ng_nexus_3d_liberar_zbuf(ctx);
}

/* ======================= Modo 3D ======================= */

bool ng_nexus_modo3d(bool ativo) {
    NGNexusCtx* ctx = ng_nexus_ctx();
    ng_nexus_init();
    if (!ctx) return false;
    ng_nexus_trava_lock(&ctx->trava);
    ctx->modo3d = ativo;
    if (ativo && ctx->zbuf && (ctx->zbuf_l != ctx->fb_l || ctx->zbuf_a != ctx->fb_a))
        ng_nexus_3d_alocar_zbuf(ctx, ctx->fb_l, ctx->fb_a);
    ng_nexus_trava_unlock(&ctx->trava);
    return true;
}

bool ng_nexus_em_3d(void) {
    NGNexusCtx* ctx = ng_nexus_ctx();
    return ctx ? ctx->modo3d : false;
}

bool ng_nexus_camera3d(NGNexusVec3 eye, NGNexusVec3 center, NGNexusVec3 up) {
    NGNexusCtx* ctx = ng_nexus_ctx();
    ng_nexus_init();
    if (!ctx) return false;
    ng_nexus_trava_lock(&ctx->trava);
    ctx->view3d = m4_look_at(eye, center, up);
    ng_nexus_trava_unlock(&ctx->trava);
    return true;
}

bool ng_nexus_projecao3d(float fov_graus, float aspecto, float perto, float longe) {
    NGNexusCtx* ctx = ng_nexus_ctx();
    ng_nexus_init();
    if (!ctx) return false;
    if (fov_graus <= 1.0f || fov_graus >= 179.0f) return false;
    ng_nexus_trava_lock(&ctx->trava);
    ctx->proj3d = m4_perspective(fov_graus * PI_F / 180.0f, aspecto, perto, longe);
    ctx->perto3d = perto < 1e-4f ? 1e-4f : perto;
    ng_nexus_trava_unlock(&ctx->trava);
    return true;
}

bool ng_nexus_projecao_orto3d(float esq, float dir, float baixo, float cima,
                              float perto, float longe) {
    NGNexusCtx* ctx = ng_nexus_ctx();
    ng_nexus_init();
    if (!ctx) return false;
    ng_nexus_trava_lock(&ctx->trava);
    ctx->proj3d = m4_ortho(esq, dir, baixo, cima, perto, longe);
    ctx->perto3d = perto < 1e-4f ? 1e-4f : perto;
    ng_nexus_trava_unlock(&ctx->trava);
    return true;
}

bool ng_nexus_camera3d_resetar(void) {
    NGNexusCtx* ctx = ng_nexus_ctx();
    ng_nexus_init();
    if (!ctx) return false;
    ng_nexus_trava_lock(&ctx->trava);
    ctx->view3d = m4_look_at(v3(0.0f, 0.0f, 5.0f), v3(0.0f, 0.0f, 0.0f), v3(0.0f, 1.0f, 0.0f));
    int l = ctx->fb_l > 0 ? ctx->fb_l : 640;
    int a = ctx->fb_a > 0 ? ctx->fb_a : 480;
    ctx->proj3d = m4_perspective(60.0f * PI_F / 180.0f, (float)l / (float)a, 0.1f, 100.0f);
    ctx->perto3d = 0.1f;
    ng_nexus_trava_unlock(&ctx->trava);
    return true;
}

bool ng_nexus_luz3d(NGNexusVec3 direcao, NGNexusCor cor) {
    NGNexusCtx* ctx = ng_nexus_ctx();
    ng_nexus_init();
    if (!ctx) return false;
    ng_nexus_trava_lock(&ctx->trava);
    ctx->luz_dir = v3_norm(direcao);
    ctx->luz_cor = cor;
    ng_nexus_trava_unlock(&ctx->trava);
    return true;
}

bool ng_nexus_ambiente3d(NGNexusCor cor) {
    NGNexusCtx* ctx = ng_nexus_ctx();
    ng_nexus_init();
    if (!ctx) return false;
    ng_nexus_trava_lock(&ctx->trava);
    ctx->ambiente3d = cor;
    ng_nexus_trava_unlock(&ctx->trava);
    return true;
}

bool ng_nexus_culling3d(bool ativo) {
    NGNexusCtx* ctx = ng_nexus_ctx();
    ng_nexus_init();
    if (!ctx) return false;
    ng_nexus_trava_lock(&ctx->trava);
    ctx->culling3d = ativo;
    ng_nexus_trava_unlock(&ctx->trava);
    return true;
}

void ng_nexus_limpar_profundidade(void) {
    NGNexusCtx* ctx = ng_nexus_ctx();
    ng_nexus_init();
    if (!ctx) return;
    ng_nexus_trava_lock(&ctx->trava);
    ng_nexus_3d_limpar_profundidade_ctx(ctx);
    ng_nexus_trava_unlock(&ctx->trava);
}

/* ======================= Malhas ======================= */

static NGNexusMalha3D* malha_por_id(NGNexusCtx* ctx, int id) {
    if (!ctx->malhas || id <= 0 || id > ctx->malhas_cap) return NULL;
    NGNexusMalha3D* m = &ctx->malhas[id - 1];
    return m->usada ? m : NULL;
}

int ng_nexus_malha_criar(void) {
    NGNexusCtx* ctx = ng_nexus_ctx();
    ng_nexus_init();
    if (!ctx) return 0;
    ng_nexus_trava_lock(&ctx->trava);
    int slot = -1;
    for (int i = 0; i < ctx->malhas_cap; i++) {
        if (!ctx->malhas[i].usada) { slot = i; break; }
    }
    if (slot < 0) {
        if (ctx->malhas_cap >= NG_NEXUS_MAX_MALHAS) {
            ng_nexus_trava_unlock(&ctx->trava);
            return 0;
        }
        int nova_cap = ctx->malhas_cap ? ctx->malhas_cap * 2 : 16;
        if (nova_cap > NG_NEXUS_MAX_MALHAS) nova_cap = NG_NEXUS_MAX_MALHAS;
        NGNexusMalha3D* p = (NGNexusMalha3D*)realloc(ctx->malhas, (size_t)nova_cap * sizeof(NGNexusMalha3D));
        if (!p) { ng_nexus_trava_unlock(&ctx->trava); return 0; }
        for (int i = ctx->malhas_cap; i < nova_cap; i++) {
            p[i].id = 0; p[i].verts = NULL; p[i].n_verts = 0; p[i].usada = false;
        }
        ctx->malhas = p;
        slot = ctx->malhas_cap;
        ctx->malhas_cap = nova_cap;
    }
    ctx->malhas[slot].usada = true;
    ctx->malhas[slot].id = slot + 1;
    ctx->malhas[slot].verts = NULL;
    ctx->malhas[slot].n_verts = 0;
    ctx->malhas_uso++;
    int id = slot + 1;
    ng_nexus_trava_unlock(&ctx->trava);
    return id;
}

bool ng_nexus_malha_destruir(int id) {
    NGNexusCtx* ctx = ng_nexus_ctx();
    ng_nexus_init();
    if (!ctx) return false;
    ng_nexus_trava_lock(&ctx->trava);
    NGNexusMalha3D* m = malha_por_id(ctx, id);
    if (!m) { ng_nexus_trava_unlock(&ctx->trava); return false; }
    malha_liberar(m);
    if (ctx->malhas_uso > 0) ctx->malhas_uso--;
    ng_nexus_trava_unlock(&ctx->trava);
    return true;
}

/* ---- geracao de sopa de triangulos ---- */

typedef struct { NGNexusVertice3D* v; size_t n, cap; NGNexusCor cor; } Soup;

static void soup_init(Soup* s, NGNexusCor cor) { s->v = NULL; s->n = 0; s->cap = 0; s->cor = cor; }

static bool soup_reserve(Soup* s, size_t extra) {
    if (s->n + extra <= s->cap) return true;
    size_t nova = s->cap ? s->cap * 2 : 256;
    while (nova < s->n + extra) nova *= 2;
    NGNexusVertice3D* p = (NGNexusVertice3D*)realloc(s->v, nova * sizeof(NGNexusVertice3D));
    if (!p) return false;
    s->v = p; s->cap = nova;
    return true;
}

/* emite triangulo com normal plana (calculada por produto vetorial) */
static void emit_tri(Soup* s,
                     float ax, float ay, float az,
                     float bx, float by, float bz,
                     float cx, float cy, float cz) {
    NGNexusVec3 a = v3(ax, ay, az), b = v3(bx, by, bz), c = v3(cx, cy, cz);
    NGNexusVec3 n = v3_norm(v3_cross(v3_sub(b, a), v3_sub(c, a)));
    if (!soup_reserve(s, 3)) return;
    NGNexusVertice3D* o = &s->v[s->n];
    uint8_t cr = s->cor.r, cg = s->cor.g, cb = s->cor.b, ca = s->cor.a;
    o[0] = (NGNexusVertice3D){a.x, a.y, a.z, n.x, n.y, n.z, cr, cg, cb, ca};
    o[1] = (NGNexusVertice3D){b.x, b.y, b.z, n.x, n.y, n.z, cr, cg, cb, ca};
    o[2] = (NGNexusVertice3D){c.x, c.y, c.z, n.x, n.y, n.z, cr, cg, cb, ca};
    s->n += 3;
}

/* quad a->b->c->d (CCW) = 2 triangulos */
static void emit_quad(Soup* s,
                      float ax, float ay, float az, float bx, float by, float bz,
                      float cx, float cy, float cz, float dx, float dy, float dz) {
    emit_tri(s, ax, ay, az, bx, by, bz, cx, cy, cz);
    emit_tri(s, ax, ay, az, cx, cy, cz, dx, dy, dz);
}

/* constroi triangulos com normais suaves para malhas indexadas do usuario:
   convertemos para sopa com normal plana (simples e robusto). */
static int malha_definir_soup(int id, const NGNexusVertice3D* verts, size_t n_verts,
                              const uint32_t* idx, size_t n_idx) {
    NGNexusCtx* ctx = ng_nexus_ctx();
    ng_nexus_init();
    if (!ctx || !verts) return 0;
    ng_nexus_trava_lock(&ctx->trava);
    NGNexusMalha3D* m = malha_por_id(ctx, id);
    if (!m) { ng_nexus_trava_unlock(&ctx->trava); return 0; }

    size_t n_tris = idx ? (n_idx / 3) : (n_verts / 3);
    NGNexusVertice3D* out = (NGNexusVertice3D*)calloc(n_tris ? n_tris * 3 : 1, sizeof(NGNexusVertice3D));
    if (!out) { ng_nexus_trava_unlock(&ctx->trava); return 0; }

    size_t k = 0;
    for (size_t t = 0; t < n_tris; t++) {
        const NGNexusVertice3D *a, *b, *c;
        if (idx) {
            uint32_t ia = idx[t * 3 + 0], ib = idx[t * 3 + 1], ic = idx[t * 3 + 2];
            if (ia >= n_verts || ib >= n_verts || ic >= n_verts) continue;
            a = &verts[ia]; b = &verts[ib]; c = &verts[ic];
        } else {
            a = &verts[t * 3 + 0]; b = &verts[t * 3 + 1]; c = &verts[t * 3 + 2];
        }
        /* normal plana recalculada; se o vertice ja trouxer normal, ela e ignorada
           na sopa (shading por face e mais robusto). */
        NGNexusVec3 va = v3(a->x, a->y, a->z), vb = v3(b->x, b->y, b->z), vc = v3(c->x, c->y, c->z);
        NGNexusVec3 n = v3_norm(v3_cross(v3_sub(vb, va), v3_sub(vc, va)));
        out[k]     = *a; out[k].nx = n.x; out[k].ny = n.y; out[k].nz = n.z;
        out[k + 1] = *b; out[k + 1].nx = n.x; out[k + 1].ny = n.y; out[k + 1].nz = n.z;
        out[k + 2] = *c; out[k + 2].nx = n.x; out[k + 2].ny = n.y; out[k + 2].nz = n.z;
        k += 3;
    }

    free(m->verts);
    m->verts = out;
    m->n_verts = k;
    ng_nexus_trava_unlock(&ctx->trava);
    return id;
}

bool ng_nexus_malha_definir(int id, const NGNexusVertice3D* verts, size_t n_verts,
                            const uint32_t* idx, size_t n_idx) {
    return malha_definir_soup(id, verts, n_verts, idx, n_idx) != 0;
}

static int malha_registrar_soup(Soup* s) {
    int id = ng_nexus_malha_criar();
    if (!id) { free(s->v); s->v = NULL; return 0; }
    NGNexusCtx* ctx = ng_nexus_ctx();
    ng_nexus_trava_lock(&ctx->trava);
    NGNexusMalha3D* m = malha_por_id(ctx, id);
    if (m) { m->verts = s->v; m->n_verts = s->n; }
    else free(s->v);
    s->v = NULL; s->n = 0; s->cap = 0;
    ng_nexus_trava_unlock(&ctx->trava);
    return id;
}

int ng_nexus_malha_cubo(float tamanho, NGNexusCor cor) {
    if (tamanho <= 0.0f) tamanho = 1.0f;
    float h = tamanho * 0.5f;
    Soup s; soup_init(&s, cor);
    /* +z */ emit_quad(&s, -h,-h, h,  h,-h, h,  h, h, h,  -h, h, h);
    /* -z */ emit_quad(&s,  h,-h,-h, -h,-h,-h, -h, h,-h,   h, h,-h);
    /* +x */ emit_quad(&s,  h,-h, h,  h,-h,-h,  h, h,-h,   h, h, h);
    /* -x */ emit_quad(&s, -h,-h,-h, -h,-h, h, -h, h, h,  -h, h,-h);
    /* +y */ emit_quad(&s, -h, h, h,  h, h, h,  h, h,-h,  -h, h,-h);
    /* -y */ emit_quad(&s, -h,-h,-h,  h,-h,-h,  h,-h, h,  -h,-h, h);
    return malha_registrar_soup(&s);
}

int ng_nexus_malha_esfera(float raio, int fatias, int pilhas, NGNexusCor cor) {
    if (raio <= 0.0f) raio = 1.0f;
    if (fatias < 3) fatias = 3;
    if (pilhas < 2) pilhas = 2;
    if (fatias > 256) fatias = 256;
    if (pilhas > 256) pilhas = 256;
    Soup s; soup_init(&s, cor);
    for (int i = 0; i < pilhas; i++) {
        float v0 = (float)i / pilhas, v1 = (float)(i + 1) / pilhas;
        float th0 = v0 * PI_F, th1 = v1 * PI_F;         /* 0..pi */
        for (int j = 0; j < fatias; j++) {
            float u0 = (float)j / fatias, u1 = (float)(j + 1) / fatias;
            float ph0 = u0 * 2.0f * PI_F, ph1 = u1 * 2.0f * PI_F;
            float s0 = sinf(th0), s1 = sinf(th1);
            float c0 = cosf(th0), c1 = cosf(th1);
            float a0 = sinf(ph0), a1 = sinf(ph1);
            float b0 = cosf(ph0), b1 = cosf(ph1);
            float p00x = raio * s0 * b0, p00y = raio * c0, p00z = raio * s0 * a0;
            float p01x = raio * s0 * b1, p01y = raio * c0, p01z = raio * s0 * a1;
            float p10x = raio * s1 * b0, p10y = raio * c1, p10z = raio * s1 * a0;
            float p11x = raio * s1 * b1, p11y = raio * c1, p11z = raio * s1 * a1;
            emit_tri(&s, p00x, p00y, p00z, p10x, p10y, p10z, p11x, p11y, p11z);
            emit_tri(&s, p00x, p00y, p00z, p11x, p11y, p11z, p01x, p01y, p01z);
        }
    }
    return malha_registrar_soup(&s);
}

int ng_nexus_malha_cilindro(float raio, float altura, int fatias, NGNexusCor cor) {
    if (raio <= 0.0f) raio = 1.0f;
    if (altura <= 0.0f) altura = 1.0f;
    if (fatias < 3) fatias = 3;
    if (fatias > 256) fatias = 256;
    Soup s; soup_init(&s, cor);
    float hy = altura * 0.5f;
    for (int j = 0; j < fatias; j++) {
        float u0 = (float)j / fatias, u1 = (float)(j + 1) / fatias;
        float a0 = u0 * 2.0f * PI_F, a1 = u1 * 2.0f * PI_F;
        float c0 = cosf(a0) * raio, s0 = sinf(a0) * raio;
        float c1 = cosf(a1) * raio, s1 = sinf(a1) * raio;
        /* lateral */
        emit_quad(&s, c0, -hy, s0,  c1, -hy, s1,  c1, hy, s1,  c0, hy, s0);
        /* topo (+y) */   emit_tri(&s, 0.0f, hy, 0.0f,  c0, hy, s0,  c1, hy, s1);
        /* base (-y) */   emit_tri(&s, 0.0f, -hy, 0.0f, c1, -hy, s1, c0, -hy, s0);
    }
    return malha_registrar_soup(&s);
}

int ng_nexus_malha_plano(float largura, float profundidade, NGNexusCor cor) {
    if (largura <= 0.0f) largura = 1.0f;
    if (profundidade <= 0.0f) profundidade = 1.0f;
    float hx = largura * 0.5f, hz = profundidade * 0.5f;
    Soup s; soup_init(&s, cor);
    emit_quad(&s, -hx, 0.0f, hz,  hx, 0.0f, hz,  hx, 0.0f, -hz,  -hx, 0.0f, -hz);
    return malha_registrar_soup(&s);
}

/* Engrenagem estilo GLUT: perfil externo com dentes + anel interno + laterais. */
int ng_nexus_malha_engrenagem(float raio_interno, float raio_externo, float largura,
                              int dentes, float profundidade_dente, NGNexusCor cor) {
    if (raio_interno <= 0.0f) raio_interno = 0.1f;
    if (raio_externo <= raio_interno) raio_externo = raio_interno + 0.1f;
    if (largura <= 0.0f) largura = 0.2f;
    if (dentes < 3) dentes = 3;
    if (dentes > NG_NEXUS_MAX_DENTES) dentes = NG_NEXUS_MAX_DENTES;
    if (profundidade_dente <= 0.0f) profundidade_dente = raio_externo * 0.1f;

    int T = dentes;
    int P = 4 * T;                       /* pontos do perfil externo */
    float da = (2.0f * PI_F) / (float)P;
    float r0 = raio_interno;
    float r1 = raio_externo - profundidade_dente * 0.5f;
    float r2 = raio_externo + profundidade_dente * 0.5f;
    float hw = largura * 0.5f;
    if (r1 <= r0) r1 = r0 + profundidade_dente * 0.5f;

    /* perfil externo (CCW visto de +z) */
    float* px = (float*)malloc((size_t)P * sizeof(float));
    float* py = (float*)malloc((size_t)P * sizeof(float));
    /* anel interno */
    float* ix = (float*)malloc((size_t)P * sizeof(float));
    float* iy = (float*)malloc((size_t)P * sizeof(float));
    if (!px || !py || !ix || !iy) { free(px); free(py); free(ix); free(iy); return 0; }

    for (int i = 0; i < T; i++) {
        float a = (float)i * 4.0f * da;
        float rr[4] = {r1, r2, r2, r1};
        float aa[4] = {a, a + da, a + 2.0f * da, a + 3.0f * da};
        for (int k = 0; k < 4; k++) {
            int idx = i * 4 + k;
            px[idx] = cosf(aa[k]) * rr[k];
            py[idx] = sinf(aa[k]) * rr[k];
        }
    }
    for (int j = 0; j < P; j++) {
        float a = (float)j * da;
        ix[j] = cosf(a) * r0;
        iy[j] = sinf(a) * r0;
    }

    Soup s; soup_init(&s, cor);
    /* segmentos do perfil (k -> k+1 mod P) */
    for (int k = 0; k < P; k++) {
        int k1 = (k + 1) % P;
        float fx0 = px[k],  fy0 = py[k];
        float fx1 = px[k1], fy1 = py[k1];
        float ix0 = ix[k],  iy0 = iy[k];
        float ix1 = ix[k1], iy1 = iy[k1];
        /* frente (+hw) */  emit_quad(&s, ix0, iy0, hw,  fx0, fy0, hw,  fx1, fy1, hw,  ix1, iy1, hw);
        /* tras (-hw) */    emit_quad(&s, ix0, iy0, -hw, ix1, iy1, -hw, fx1, fy1, -hw, fx0, fy0, -hw);
        /* flanco externo */emit_quad(&s, fx0, fy0, hw,  fx0, fy0, -hw, fx1, fy1, -hw, fx1, fy1, hw);
        /* flanco interno */emit_quad(&s, ix0, iy0, hw,  ix1, iy1, hw,  ix1, iy1, -hw, ix0, iy0, -hw);
    }
    free(px); free(py); free(ix); free(iy);
    return malha_registrar_soup(&s);
}

/* ======================= Rasterizacao 3D ======================= */

typedef struct {
    float sx, sy;        /* posicao em pixels (centro do pixel em .5) */
    float z;             /* ndc z (-1..1) */
    float invw;          /* 1/w para interpolacao perspectiva */
    float z_over_w;
    float r, g, b;       /* cor sombreada 0..1 */
    float cr_w, cg_w, cb_w;  /* cor * invw */
} TV;

/* vertice em espaco de visao + cor sombreada (antes da projecao) */
typedef struct {
    float x, y, z;
    float r, g, b;
} VV;

static void put3d(NGNexusCtx* ctx, int x, int y, float z, uint8_t r, uint8_t g, uint8_t b) {
    if (!ctx->fb) return;
    if (x < ctx->clip_x || y < ctx->clip_y ||
        x >= ctx->clip_x + ctx->clip_l || y >= ctx->clip_y + ctx->clip_a) return;
    if (x < 0 || y < 0 || x >= ctx->fb_l || y >= ctx->fb_a) return;
    size_t idx = (size_t)y * (size_t)ctx->fb_l + (size_t)x;
    /* z-test */
    if (ctx->zbuf && (ctx->zbuf_l == ctx->fb_l && ctx->zbuf_a == ctx->fb_a)) {
        if (z >= ctx->zbuf[idx]) return;
        ctx->zbuf[idx] = z;
    }
    /* pacote 0xAARRGGBB */
    ctx->fb[idx] = 0xFF000000u | ((uint32_t)r << 16) | ((uint32_t)g << 8) | (uint32_t)b;
}

static float edge(float ax, float ay, float bx, float by, float px, float py) {
    return (bx - ax) * (py - ay) - (by - ay) * (px - ax);
}

static void raster_tri(NGNexusCtx* ctx, TV a, TV b, TV c) {
    float area = edge(a.sx, a.sy, b.sx, b.sy, c.sx, c.sy);
    if (fabsf(area) < 1e-9f) return;

    if (ctx->culling3d) {
        /* CCW frontal em NDC; em tela y invertido => sinal invertido */
        if (area < 0.0f) return;   /* face traseira (CW na tela) */
    }

    int minx = (int)floorf(fminf(a.sx, fminf(b.sx, c.sx)));
    int maxx = (int)ceilf(fmaxf(a.sx, fmaxf(b.sx, c.sx)));
    int miny = (int)floorf(fminf(a.sy, fminf(b.sy, c.sy)));
    int maxy = (int)ceilf(fmaxf(a.sy, fmaxf(b.sy, c.sy)));
    if (minx < ctx->clip_x) minx = ctx->clip_x;
    if (miny < ctx->clip_y) miny = ctx->clip_y;
    if (maxx > ctx->clip_x + ctx->clip_l) maxx = ctx->clip_x + ctx->clip_l;
    if (maxy > ctx->clip_y + ctx->clip_a) maxy = ctx->clip_y + ctx->clip_a;
    if (minx < 0) minx = 0;
    if (miny < 0) miny = 0;
    if (maxx > ctx->fb_l) maxx = ctx->fb_l;
    if (maxy > ctx->fb_a) maxy = ctx->fb_a;

    float inv_area = 1.0f / area;

    for (int y = miny; y < maxy; y++) {
        float py = (float)y + 0.5f;
        for (int x = minx; x < maxx; x++) {
            float px = (float)x + 0.5f;
            float w0 = edge(b.sx, b.sy, c.sx, c.sy, px, py) * inv_area;
            float w1 = edge(c.sx, c.sy, a.sx, a.sy, px, py) * inv_area;
            float w2 = edge(a.sx, a.sy, b.sx, b.sy, px, py) * inv_area;
            if (w0 < 0.0f || w1 < 0.0f || w2 < 0.0f) continue;

            float invw = w0 * a.invw + w1 * b.invw + w2 * c.invw;
            if (invw <= 0.0f) continue;
            float zw = w0 * a.z_over_w + w1 * b.z_over_w + w2 * c.z_over_w;
            float z = zw / invw;                 /* ndc z perspectiva-correto */

            float crw = w0 * a.cr_w + w1 * b.cr_w + w2 * c.cr_w;
            float cgw = w0 * a.cg_w + w1 * b.cg_w + w2 * c.cg_w;
            float cbw = w0 * a.cb_w + w1 * b.cb_w + w2 * c.cb_w;
            float wsum = invw;
            float r = crw / wsum, g = cgw / wsum, bl = cbw / wsum;

            int ri = (int)(r * 255.0f + 0.5f);
            int gi = (int)(g * 255.0f + 0.5f);
            int bi = (int)(bl * 255.0f + 0.5f);
            if (ri < 0) ri = 0; if (ri > 255) ri = 255;
            if (gi < 0) gi = 0; if (gi > 255) gi = 255;
            if (bi < 0) bi = 0; if (bi > 255) bi = 255;

            put3d(ctx, x, y, z, (uint8_t)ri, (uint8_t)gi, (uint8_t)bi);
        }
    }
}

/* projecta vertice em espaco de visao -> tela */
static bool project(NGNexusCtx* ctx, VV v, TV* out) {
    V4 clip = m4_mul_v4(ctx->proj3d, (V4){v.x, v.y, v.z, 1.0f});
    if (clip.w <= 1e-9f) return false;       /* atras da camera */
    float invw = 1.0f / clip.w;
    float ndcx = clip.x * invw;
    float ndcy = clip.y * invw;
    float ndcz = clip.z * invw;
    float W = (float)ctx->fb_l, H = (float)ctx->fb_a;
    out->sx = (ndcx * 0.5f + 0.5f) * W;
    out->sy = (1.0f - (ndcy * 0.5f + 0.5f)) * H;
    out->z = ndcz;
    out->invw = invw;
    out->z_over_w = ndcz * invw;
    out->r = v.r; out->g = v.g; out->b = v.b;
    out->cr_w = v.r * invw; out->cg_w = v.g * invw; out->cb_w = v.b * invw;
    return true;
}

/* clip de triangulo em espaco de visao contra plano z <= -perto (near).
   Sutherland-Hodgman de 1 plano; saida ate 4 vertices. */
static int clip_near(VV in[3], VV* out, float znear_limite) {
    int n = 0;
    for (int i = 0; i < 3; i++) {
        VV cur = in[i];
        VV prev = in[(i + 2) % 3];
        bool cur_in = cur.z <= -znear_limite;
        bool prev_in = prev.z <= -znear_limite;
        if (cur_in != prev_in) {
            /* interseccao com z = -znear_limite */
            float t = (-znear_limite - prev.z) / (cur.z - prev.z);
            VV ix;
            ix.x = prev.x + t * (cur.x - prev.x);
            ix.y = prev.y + t * (cur.y - prev.y);
            ix.z = -znear_limite;
            ix.r = prev.r + t * (cur.r - prev.r);
            ix.g = prev.g + t * (cur.g - prev.g);
            ix.b = prev.b + t * (cur.b - prev.b);
            if (n < 4) out[n++] = ix;
        }
        if (cur_in) { if (n < 4) out[n++] = cur; }
    }
    return n;
}

/* Lambert simples em espaco de mundo:
   shade = ambiente + luz_dir * max-dot (usa fabs p/ robustez de winding). */
static void shade(NGNexusCtx* ctx, NGNexusMat4 modelo,
                  const NGNexusVertice3D* v, float out_rgb[3]) {
    NGNexusVec3 n = v3_norm(m4_mul_dir3(modelo, v3(v->nx, v->ny, v->nz)));
    float d = fabsf(v3_dot(n, v3_scale(ctx->luz_dir, -1.0f)));
    float lr = ctx->ambiente3d.r / 255.0f + d * (ctx->luz_cor.r / 255.0f);
    float lg = ctx->ambiente3d.g / 255.0f + d * (ctx->luz_cor.g / 255.0f);
    float lb = ctx->ambiente3d.b / 255.0f + d * (ctx->luz_cor.b / 255.0f);
    out_rgb[0] = (v->r / 255.0f) * lr;
    out_rgb[1] = (v->g / 255.0f) * lg;
    out_rgb[2] = (v->b / 255.0f) * lb;
    if (out_rgb[0] > 1.0f) out_rgb[0] = 1.0f;
    if (out_rgb[1] > 1.0f) out_rgb[1] = 1.0f;
    if (out_rgb[2] > 1.0f) out_rgb[2] = 1.0f;
    if (out_rgb[0] < 0.0f) out_rgb[0] = 0.0f;
    if (out_rgb[1] < 0.0f) out_rgb[1] = 0.0f;
    if (out_rgb[2] < 0.0f) out_rgb[2] = 0.0f;
}

bool ng_nexus_desenhar3d_matriz(int malha, NGNexusMat4 modelo) {
    NGNexusCtx* ctx = ng_nexus_ctx();
    ng_nexus_init();
    if (!ctx || !ctx->fb) return false;
    ng_nexus_trava_lock(&ctx->trava);

    NGNexusMalha3D* m = malha_por_id(ctx, malha);
    if (!m || !m->verts || m->n_verts < 3) {
        ng_nexus_trava_unlock(&ctx->trava);
        return false;
    }
    /* garante zbuf no tamanho certo */
    if (!ctx->zbuf || ctx->zbuf_l != ctx->fb_l || ctx->zbuf_a != ctx->fb_a)
        ng_nexus_3d_alocar_zbuf(ctx, ctx->fb_l, ctx->fb_a);

    size_t ntris = m->n_verts / 3;
    for (size_t t = 0; t < ntris; t++) {
        const NGNexusVertice3D* tri = &m->verts[t * 3];
        VV in[3];
        for (int k = 0; k < 3; k++) {
            /* posicao em espaco de visao */
            V4 world = m4_mul_v4(modelo, (V4){tri[k].x, tri[k].y, tri[k].z, 1.0f});
            V4 view = m4_mul_v4(ctx->view3d, world);
            in[k].x = view.x; in[k].y = view.y; in[k].z = view.z;
            /* iluminacao em espaco de mundo */
            float rgb[3];
            shade(ctx, modelo, &tri[k], rgb);
            in[k].r = rgb[0]; in[k].g = rgb[1]; in[k].b = rgb[2];
        }

        VV clipped[4];
        int nclip = clip_near(in, clipped, ctx->perto3d);
        if (nclip < 3) continue;
        /* triangula em leque */
        TV tv[4];
        int ntv = 0;
        for (int k = 0; k < nclip; k++) {
            if (project(ctx, clipped[k], &tv[ntv])) ntv++;
        }
        for (int k = 1; k + 1 < ntv; k++) raster_tri(ctx, tv[0], tv[k], tv[k + 1]);
    }

    ng_nexus_trava_unlock(&ctx->trava);
    return true;
}

bool ng_nexus_desenhar3d(int malha,
                         float px, float py, float pz,
                         float rx, float ry, float rz,
                         float sx, float sy, float sz) {
    if (sx == 0.0f && sy == 0.0f && sz == 0.0f) { sx = sy = sz = 1.0f; }
    NGNexusMat4 model = ng_nexus_mat4_trs(v3(px, py, pz), v3(rx, ry, rz), v3(sx, sy, sz));
    return ng_nexus_desenhar3d_matriz(malha, model);
}
