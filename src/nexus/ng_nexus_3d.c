/*
 * ng_nexus_3d.c — Base 3D do Nexus Core.
 *
 * Rasterizador de triangulos por software sobre o MESMO framebuffer 2D:
 *   - matrizes 4x4 (column-major), pipeline model -> view -> projecao;
 *   - projecao perspectiva ou ortografica;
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

static void material_preset(NGNexusCtx* ctx, const char* tipo);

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
static NGNexusVec3 v3_add(NGNexusVec3 a, NGNexusVec3 b) { return v3(a.x + b.x, a.y + b.y, a.z + b.z); }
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
    ctx->cam_eye3d = v3(0.0f, 0.0f, 5.0f);
    ctx->perto3d = 0.1f;
    ctx->proj3d_auto = true;
    ctx->proj3d_fov = 60.0f;
    ctx->proj3d_longe = 100.0f;
    ctx->luz_dir = v3_norm(v3(-0.4f, -0.7f, -1.0f));
    ctx->luz_cor = (NGNexusCor){255, 255, 255, 255};
    ctx->luz_intensidade = 1.0f;              /* fator de intensidade do sol */
    ctx->ambiente3d = (NGNexusCor){32, 32, 32, 255};
    ctx->ambiente_intensidade = 1.0f;         /* fator de intensidade ambiental */
    ctx->n_luzes = 0;                  /* nenhuma luz local por padrao */
    ctx->sombra3d = false;             /* campo precisa ser inicializado */
    ctx->culling3d = false;
    ctx->zbuf = NULL;
    ctx->zbuf_l = ctx->zbuf_a = 0;
    ctx->malhas = NULL;
    ctx->malhas_cap = 0;
    ctx->malhas_uso = 0;
    /* material padrao (sem override) */
    memset(&ctx->mat, 0, sizeof(ctx->mat));
    ctx->mat.cor = (NGNexusCor){255, 255, 255, 255};
    ctx->mat.emissao_cor = (NGNexusCor){255, 255, 255, 255};
    material_preset(ctx, "padrao");
    ctx->mat.ativo = false;
    /* editor 3d: sombras + gizmo */
    ctx->sombra_sol.mapa.depth = NULL;
    ctx->sombra_sol.mapa.l = 0;
    ctx->sombra_sol.mapa.a = 0;
    ctx->sombra_sol.mapa.valido = 0;
    ctx->sombra_sol.eye = v3(0, 0, 0);
    ctx->sombra_sol.center = v3(0, 0, 0);
    ctx->sombra_sol.hw = 50.0f;
    ctx->sombra_sol.hh = 50.0f;
    ctx->sombra_sol.view = m4_ident();
    ctx->sombra_sol.proj = m4_ortho(-50.0f, 50.0f, -50.0f, 50.0f, 0.0f, 1.0f);
    for (int i = 0; i < NG_NEXUS_MAX_LUZES; i++) {
        ctx->sombra_luz[i].mapa.depth = NULL;
        ctx->sombra_luz[i].mapa.l = 0;
        ctx->sombra_luz[i].mapa.a = 0;
        ctx->sombra_luz[i].mapa.valido = 0;
    }
    ctx->sombra_n_desenhos = 0;
    ctx->gizmo_modo = 0;                    /* 0=none 1=move 2=rotate 3=scale */
    ctx->gizmo_piv = v3(0, 0, 0);
    ctx->gizmo_tamanho = 1.5f;
    ctx->gizmo_cor = (NGNexusCor){68, 136, 255, 255};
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
    ctx->cam_eye3d = eye;
    ng_nexus_trava_unlock(&ctx->trava);
    return true;
}

bool ng_nexus_projecao3d(float fov_graus, float aspecto, float perto, float longe) {
    NGNexusCtx* ctx = ng_nexus_ctx();
    ng_nexus_init();
    if (!ctx) return false;
    if (fov_graus <= 1.0f || fov_graus >= 179.0f) return false;
    ng_nexus_trava_lock(&ctx->trava);
    ctx->proj3d_auto = aspecto <= 0.0f;
    ctx->proj3d_fov = fov_graus;
    ctx->proj3d_longe = longe;
    if (ctx->proj3d_auto)  /* 0 = automatico: aspecto do framebuffer/viewport */
        aspecto = (ctx->fb_l > 0 && ctx->fb_a > 0) ? (float)ctx->fb_l / (float)ctx->fb_a : 4.0f / 3.0f;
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
    ctx->proj3d_auto = false;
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
    ctx->proj3d_auto = true;
    ctx->proj3d_fov = 60.0f;
    ctx->proj3d_longe = 100.0f;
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
    ctx->ambiente_intensidade = 1.0f;      /* padrao: ambiente cheio */
    ng_nexus_trava_unlock(&ctx->trava);
    return true;
}

bool ng_nexus_luz_sol3d(NGNexusVec3 direcao, NGNexusCor cor, float intensidade) {
    NGNexusCtx* ctx = ng_nexus_ctx();
    ng_nexus_init();
    if (!ctx) return false;
    if (intensidade < 0.0f) intensidade = 0.0f;
    if (intensidade > 16.0f) intensidade = 16.0f;
    ng_nexus_trava_lock(&ctx->trava);
    ctx->luz_dir = v3_norm(direcao);
    ctx->luz_cor = cor;
    ctx->luz_intensidade = intensidade;    /* WorldEnvironment / Sol */
    ng_nexus_trava_unlock(&ctx->trava);
    return true;
}

bool ng_nexus_ambiente3d_intensidade(NGNexusCor cor, float intensidade) {
    NGNexusCtx* ctx = ng_nexus_ctx();
    ng_nexus_init();
    if (!ctx) return false;
    if (intensidade < 0.0f) intensidade = 0.0f;
    if (intensidade > 16.0f) intensidade = 16.0f;
    ng_nexus_trava_lock(&ctx->trava);
    ctx->ambiente3d = cor;
    ctx->ambiente_intensidade = intensidade; /* WorldEnvironment: luz ambiente */
    ng_nexus_trava_unlock(&ctx->trava);
    return true;
}

bool ng_nexus_sombra3d_qualidade(int resolucao) {
    NGNexusCtx* ctx = ng_nexus_ctx();
    ng_nexus_init();
    if (!ctx) return false;
    if (resolucao < 64) resolucao = 64;
    if (resolucao > 1024) resolucao = 1024;
    bool mudou = (ctx->sombra_sol.mapa.l != resolucao) || (ctx->sombra_sol.mapa.a != resolucao);
    ng_nexus_trava_lock(&ctx->trava);
    ctx->sombra_sol.mapa.l = resolucao;
    ctx->sombra_sol.mapa.a = resolucao;
    if (mudou) ctx->sombra_sol.mapa.valido = 0;   /* forca realocacao no proximo frame */
    ng_nexus_trava_unlock(&ctx->trava);
    return true;
}

bool ng_nexus_sombra3d(bool ativo) {
    NGNexusCtx* ctx = ng_nexus_ctx();
    ng_nexus_init();
    if (!ctx) return false;
    ng_nexus_trava_lock(&ctx->trava);
    ctx->sombra3d = ativo;
    ng_nexus_trava_unlock(&ctx->trava);
    return true;
}

bool ng_nexus_luzes_limpar3d(void) {
    NGNexusCtx* ctx = ng_nexus_ctx();
    ng_nexus_init();
    if (!ctx) return false;
    ng_nexus_trava_lock(&ctx->trava);
    ctx->n_luzes = 0;
    ng_nexus_trava_unlock(&ctx->trava);
    return true;
}

bool ng_nexus_luz_ponto3d(NGNexusVec3 pos, NGNexusCor cor, float intensidade, float alcance) {
    NGNexusCtx* ctx = ng_nexus_ctx();
    ng_nexus_init();
    if (!ctx) return false;
    if (intensidade < 0.0f) intensidade = 0.0f;
    if (alcance < 0.001f) alcance = 0.001f;
    ng_nexus_trava_lock(&ctx->trava);
    if (ctx->n_luzes >= NG_NEXUS_MAX_LUZES) {
        ng_nexus_trava_unlock(&ctx->trava);
        return false;
    }
    NGNexusLuzLocal* l = &ctx->luzes[ctx->n_luzes++];
    l->tipo = 0;
    l->pos = pos;
    l->dir = v3(0.0f, -1.0f, 0.0f);
    l->cor = cor;
    l->intensidade = intensidade;
    l->alcance = alcance;
    l->cos_interno = 1.0f;
    l->cos_externo = -1.0f;
    ng_nexus_trava_unlock(&ctx->trava);
    return true;
}

bool ng_nexus_luz_spot3d(NGNexusVec3 pos, NGNexusVec3 dir, NGNexusCor cor,
                        float intensidade, float alcance, float abertura_graus) {
    NGNexusCtx* ctx = ng_nexus_ctx();
    ng_nexus_init();
    if (!ctx) return false;
    if (intensidade < 0.0f) intensidade = 0.0f;
    if (alcance < 0.001f) alcance = 0.001f;
    if (abertura_graus <= 0.0f) abertura_graus = 1.0f;
    if (abertura_graus >= 180.0f) abertura_graus = 179.0f;
    ng_nexus_trava_lock(&ctx->trava);
    if (ctx->n_luzes >= NG_NEXUS_MAX_LUZES) {
        ng_nexus_trava_unlock(&ctx->trava);
        return false;
    }
    NGNexusLuzLocal* l = &ctx->luzes[ctx->n_luzes++];
    l->tipo = 1;
    l->pos = pos;
    l->dir = v3_norm(dir);
    l->cor = cor;
    l->intensidade = intensidade;
    l->alcance = alcance;
    /* cone externo = abertura; interno = 60% da abertura (transicao suave). */
    float ext = abertura_graus * 0.5f * PI_F / 180.0f;
    float in  = ext * 0.6f;
    l->cos_externo = cosf(ext);
    l->cos_interno = cosf(in);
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

/* ======================= Material 3D ======================= */

static float mat_clamp01(float v) { return v < 0.0f ? 0.0f : (v > 1.0f ? 1.0f : v); }
static float mat_mix(float a, float b, float t) { return a + (b - a) * t; }

/* Expoente especular a partir da rugosidade (mais liso = mais brilho). */
static float mat_shininess_from_roughness(float rug) {
    float sh = powf(2.0f, 10.0f * (1.0f - mat_clamp01(rug)));
    if (sh < 2.0f) sh = 2.0f;
    if (sh > 2048.0f) sh = 2048.0f;
    return sh;
}

/* Recalcula os valores derivados usados pelo shading. */
static void material_derivar(NGNexusCtx* ctx) {
    NGNexusMaterial* m = &ctx->mat;
    float cr = m->cor.r / 255.0f, cg = m->cor.g / 255.0f, cb = m->cor.b / 255.0f;

    m->_shininess = mat_shininess_from_roughness(m->rugosidade);
    m->_difusa = 1.0f - 0.8f * mat_clamp01(m->metalico);

    float fresnel = (m->ior - 1.0f) / (m->ior + 1.0f);
    fresnel = fresnel * fresnel;

    m->_spec_k = 0.05f + m->especular * 0.55f + m->metalico * 0.5f +
                 m->clearcoat * 0.4f + mat_clamp01(m->transmissao) * fresnel * 2.0f;
    /* Metal tinge o especular com a cor base; dieletrico reflete branco. */
    m->_spec_r = mat_mix(1.0f, cr, m->metalico);
    m->_spec_g = mat_mix(1.0f, cg, m->metalico);
    m->_spec_b = mat_mix(1.0f, cb, m->metalico);

    m->_alfa_ef = mat_clamp01(m->alfa) * (1.0f - 0.75f * mat_clamp01(m->transmissao));

    m->_emis_r = (m->emissao_cor.r / 255.0f) * m->emissao;
    m->_emis_g = (m->emissao_cor.g / 255.0f) * m->emissao;
    m->_emis_b = (m->emissao_cor.b / 255.0f) * m->emissao;

    m->_rim = m->sheen * 0.5f + m->subsuperficie * 0.3f + m->clearcoat * 0.15f;
}

/* Presets inspirados nos shaders do Blender, mapeados ao rasterizador.
   Nomes antigos ("vidro", "metal", "plastico", "madeira", "borracha",
   "copo", "padrao") continuam validos com o mesmo significado. */
static void material_preset(NGNexusCtx* ctx, const char* tipo) {
    NGNexusMaterial* m = &ctx->mat;
    const char* t = (tipo && *tipo) ? tipo : "padrao";
    strncpy(m->tipo, t, sizeof(m->tipo) - 1);
    m->tipo[sizeof(m->tipo) - 1] = 0;

    /* Principled (padrao do Blender) */
    m->metalico = 0.0f;
    m->rugosidade = 0.5f;
    m->ior = 1.45f;
    m->alfa = 1.0f;
    m->transmissao = 0.0f;
    m->emissao = 0.0f;
    m->emissao_cor = m->cor;
    m->subsuperficie = 0.0f;
    m->sheen = 0.0f;
    m->clearcoat = 0.0f;
    m->especular = 0.5f;

    if (!strcmp(t, "difuso") || !strcmp(t, "diffuse")) {
        m->rugosidade = 0.9f; m->especular = 0.0f;
    } else if (!strcmp(t, "brilho") || !strcmp(t, "glossy")) {
        m->rugosidade = 0.15f; m->especular = 1.0f;
    } else if (!strcmp(t, "vidro") || !strcmp(t, "glass") || !strcmp(t, "copo")) {
        m->transmissao = 0.9f; m->ior = 1.45f; m->rugosidade = 0.05f; m->especular = 0.8f;
    } else if (!strcmp(t, "metal") || !strcmp(t, "metalico") || !strcmp(t, "metallic")) {
        m->metalico = 1.0f; m->rugosidade = 0.25f; m->especular = 0.6f;
    } else if (!strcmp(t, "plastico") || !strcmp(t, "plastic")) {
        m->rugosidade = 0.3f; m->especular = 0.6f;
    } else if (!strcmp(t, "madeira") || !strcmp(t, "wood")) {
        m->rugosidade = 0.8f; m->especular = 0.15f;
    } else if (!strcmp(t, "borracha") || !strcmp(t, "rubber")) {
        m->rugosidade = 0.9f; m->especular = 0.05f;
    } else if (!strcmp(t, "translucido") || !strcmp(t, "translucent")) {
        m->alfa = 0.55f; m->rugosidade = 0.6f; m->sheen = 0.3f;
    } else if (!strcmp(t, "emissivo") || !strcmp(t, "emission")) {
        m->emissao = 1.0f; m->emissao_cor = m->cor; m->rugosidade = 0.6f;
    } else if (!strcmp(t, "subsuperficie") || !strcmp(t, "subsurface") || !strcmp(t, "sss")) {
        m->subsuperficie = 1.0f; m->rugosidade = 0.6f;
    } else if (!strcmp(t, "toon")) {
        m->rugosidade = 0.5f; m->especular = 0.2f;
    } else if (!strcmp(t, "sheen") || !strcmp(t, "veludo")) {
        m->sheen = 1.0f; m->rugosidade = 0.7f;
    } else if (!strcmp(t, "clearcoat") || !strcmp(t, "verniz")) {
        m->clearcoat = 1.0f; m->rugosidade = 0.1f; m->especular = 0.5f;
    } else if (!strcmp(t, "refracao") || !strcmp(t, "refraction")) {
        m->transmissao = 1.0f; m->ior = 1.6f; m->rugosidade = 0.0f; m->especular = 0.9f;
    }
    /* "principled", "padrao" ou desconhecido: Principled padrao */

    material_derivar(ctx);
}

bool ng_nexus_material_definir(const char* tipo, NGNexusCor cor) {
    NGNexusCtx* ctx = ng_nexus_ctx();
    ng_nexus_init();
    if (!ctx) return false;
    ng_nexus_trava_lock(&ctx->trava);
    ctx->mat.ativo = true;
    ctx->mat.cor = cor;
    if (cor.a != 255) ctx->mat.alfa = (float)cor.a / 255.0f;
    material_preset(ctx, tipo);
    ng_nexus_trava_unlock(&ctx->trava);
    return true;
}

bool ng_nexus_material_cor(NGNexusCor cor) {
    NGNexusCtx* ctx = ng_nexus_ctx();
    ng_nexus_init();
    if (!ctx) return false;
    ng_nexus_trava_lock(&ctx->trava);
    if (!ctx->mat.ativo) {
        ctx->mat.ativo = true;
        material_preset(ctx, "padrao");
    }
    ctx->mat.cor = cor;
    if (cor.a != 255) ctx->mat.alfa = (float)cor.a / 255.0f;
    material_derivar(ctx);
    ng_nexus_trava_unlock(&ctx->trava);
    return true;
}

bool ng_nexus_material_parametro(const char* nome, float valor) {
    NGNexusCtx* ctx = ng_nexus_ctx();
    ng_nexus_init();
    if (!ctx || !nome) return false;
    ng_nexus_trava_lock(&ctx->trava);
    if (!ctx->mat.ativo) {
        ctx->mat.ativo = true;
        material_preset(ctx, "padrao");
    }
    NGNexusMaterial* m = &ctx->mat;
    bool ok = true;
    if (!strcmp(nome, "metalico") || !strcmp(nome, "metallic")) {
        m->metalico = mat_clamp01(valor);
    } else if (!strcmp(nome, "rugosidade") || !strcmp(nome, "roughness")) {
        m->rugosidade = mat_clamp01(valor);
    } else if (!strcmp(nome, "ior")) {
        if (valor < 1.0f || valor > 3.0f) ok = false; else m->ior = valor;
    } else if (!strcmp(nome, "alfa") || !strcmp(nome, "alpha")) {
        m->alfa = mat_clamp01(valor);
    } else if (!strcmp(nome, "transmissao") || !strcmp(nome, "transmission")) {
        m->transmissao = mat_clamp01(valor);
    } else if (!strcmp(nome, "emissao") || !strcmp(nome, "emission")) {
        if (valor < 0.0f) ok = false; else m->emissao = valor;
    } else if (!strcmp(nome, "subsuperficie") || !strcmp(nome, "subsurface") || !strcmp(nome, "sss")) {
        m->subsuperficie = mat_clamp01(valor);
    } else if (!strcmp(nome, "sheen")) {
        m->sheen = mat_clamp01(valor);
    } else if (!strcmp(nome, "clearcoat")) {
        m->clearcoat = mat_clamp01(valor);
    } else if (!strcmp(nome, "especular") || !strcmp(nome, "specular")) {
        m->especular = mat_clamp01(valor);
    } else {
        ok = false;
    }
    if (ok) material_derivar(ctx);
    ng_nexus_trava_unlock(&ctx->trava);
    return ok;
}

bool ng_nexus_material_emissao(NGNexusCor cor, float forca) {
    NGNexusCtx* ctx = ng_nexus_ctx();
    ng_nexus_init();
    if (!ctx) return false;
    ng_nexus_trava_lock(&ctx->trava);
    if (!ctx->mat.ativo) {
        ctx->mat.ativo = true;
        material_preset(ctx, "padrao");
    }
    ctx->mat.emissao_cor = cor;
    ctx->mat.emissao = forca < 0.0f ? 0.0f : forca;
    material_derivar(ctx);
    ng_nexus_trava_unlock(&ctx->trava);
    return true;
}

bool ng_nexus_material_limpar(void) {
    NGNexusCtx* ctx = ng_nexus_ctx();
    ng_nexus_init();
    if (!ctx) return false;
    ng_nexus_trava_lock(&ctx->trava);
    memset(&ctx->mat, 0, sizeof(ctx->mat));
    ctx->mat.cor = (NGNexusCor){255, 255, 255, 255};
    ctx->mat.emissao_cor = (NGNexusCor){255, 255, 255, 255};
    material_preset(ctx, "padrao");
    ctx->mat.ativo = false;
    ng_nexus_trava_unlock(&ctx->trava);
    return true;
}

bool ng_nexus_material_ativo(void) {
    NGNexusCtx* ctx = ng_nexus_ctx();
    if (!ctx) return false;
    ng_nexus_trava_lock(&ctx->trava);
    bool a = ctx->mat.ativo;
    ng_nexus_trava_unlock(&ctx->trava);
    return a;
}

const char* ng_nexus_material_tipo(void) {
    NGNexusCtx* ctx = ng_nexus_ctx();
    if (!ctx) return "padrao";
    return ctx->mat.tipo; /* string estatica no ctx */
}

bool ng_nexus_material_info(NGNexusMaterialInfo* out) {
    if (!out) return false;
    NGNexusCtx* ctx = ng_nexus_ctx();
    if (!ctx) return false;
    ng_nexus_trava_lock(&ctx->trava);
    const NGNexusMaterial* m = &ctx->mat;
    out->ativo = m->ativo;
    out->tipo = m->tipo;
    out->cor = m->cor;
    out->metalico = m->metalico;
    out->rugosidade = m->rugosidade;
    out->ior = m->ior;
    out->alfa = m->alfa;
    out->transmissao = m->transmissao;
    out->emissao = m->emissao;
    out->emissao_cor = m->emissao_cor;
    out->subsuperficie = m->subsuperficie;
    out->sheen = m->sheen;
    out->clearcoat = m->clearcoat;
    out->especular = m->especular;
    ng_nexus_trava_unlock(&ctx->trava);
    return true;
}

void ng_nexus_limpar_profundidade(void) {
    NGNexusCtx* ctx = ng_nexus_ctx();
    ng_nexus_init();
    if (!ctx) return;
    ng_nexus_trava_lock(&ctx->trava);
    ng_nexus_gpu_flush_pendente(ctx);      /* desenhos GPU antes do clear de z */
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
    ng_gpu_raster_invalidar_malha(id);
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
    ng_nexus_gpu_flush_pendente(ctx);      /* comandos pendentes usam o VBO */
    ng_gpu_raster_invalidar_malha(id);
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
    ng_nexus_gpu_flush_pendente(ctx);
    ng_gpu_raster_invalidar_malha(id);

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

/* ======================= Iluminacao / Sombras / Gizmo ======================= */

static float edge(float ax, float ay, float bx, float by, float px, float py);

/* Testa o ponto `p` (espaço de mundo, ja transformado pelo modelo) contra o
   mapa de sombra da luz `sl`. Devolve true se estah na sombra (oculto).
   depth_out: profundidade linear na luz (para comparacao). */
static bool sombra_testar(NGNexusCtx* ctx, NGNexusSombraLuz* sl, NGNexusVec3 p, float ndl,
                          float* depth_out, float* px_out, float* py_out) {
    (void)ctx;
    if (!sl || !sl->mapa.valido || !sl->mapa.depth) return false;
    V4 pw = m4_mul_v4(sl->view, (V4){p.x, p.y, p.z, 1.0f});
    float dist = -pw.z;   /* distancia ao longo da direcao da luz (>0 a frente) */
    if (dist <= 0.0f) return false;  /* atras da luz: sem sombra */
    /* coordenadas na camera -> mapa de profundidade */
    float fx = (pw.x / (2.0f * sl->hw) + 0.5f) * (float)(sl->mapa.l - 1);
    float fy = (1.0f - (pw.y / (2.0f * sl->hh) + 0.5f)) * (float)(sl->mapa.a - 1);
    if (px_out) *px_out = fx;
    if (py_out) *py_out = fy;
    if (depth_out) *depth_out = dist;
    if (fx < 0.0f || fy < 0.0f ||
        fx > (float)(sl->mapa.l - 1) || fy > (float)(sl->mapa.a - 1))
        return false;  /* fora do frustum da sombra: sem sombra */
    size_t idx = (size_t)((int)fy * (int)sl->mapa.l + (int)fx);
    float sombra = sl->mapa.depth[idx];
    /* Bias proporcional ao slope: o gradiente de profundidade por texel
       cresce quando a superficie fica rasante a luz (evita acne/faixas). */
    float texel = (2.0f * sl->hw) / (float)(sl->mapa.l > 1 ? sl->mapa.l - 1 : 1);
    float nd = ndl < 0.0f ? 0.0f : (ndl > 1.0f ? 1.0f : ndl);
    float bias = 0.02f + texel * sqrtf(fmaxf(0.0f, 1.0f - nd * nd)) / (nd < 0.05f ? 0.05f : nd);
    if (bias > texel * 2.0f) bias = texel * 2.0f;
    /* fragmento mais longe da luz que o mapa = ha algo mais proximo = sombra */
    return dist > sombra + bias;
}

/* Renderiza o mapa de profundidade da luz `sl` a partir dos desenhos registrados. */
static void sombra_renderizar(NGNexusCtx* ctx, NGNexusSombraLuz* sl) {
    if (!sl || !sl->mapa.valido || !sl->mapa.depth) return;
    float* map = sl->mapa.depth;
    int w = sl->mapa.l;
    int h = sl->mapa.a;
    /* O mapa e reconstruido a cada quadro (senao sobras de quadros antigos
       ficam como oclusores permanentes). */
    for (size_t i = 0, n = (size_t)w * (size_t)h; i < n; i++) map[i] = 1e30f;
    for (int d = 0; d < ctx->sombra_n_desenhos; d++) {
        NGNexusDesenhoSombra* dsc = &ctx->sombra_desenhos[d];
        NGNexusMalha3D* m = malha_por_id(ctx, dsc->malha);
        if (!m || !m->verts || m->n_verts < 3) continue;
        NGNexusMat4 mvp = m4_mul(sl->view, dsc->modelo);
        size_t ntris = m->n_verts / 3;
        for (size_t t = 0; t < ntris; t++) {
            const NGNexusVertice3D* tri = &m->verts[t * 3];
            NGNexusVec3 A = v3(0, 0, 0), B = v3(0, 0, 0), C = v3(0, 0, 0);
            V4 wa = m4_mul_v4(mvp, (V4){tri[0].x, tri[0].y, tri[0].z, 1.0f});
            V4 wb = m4_mul_v4(mvp, (V4){tri[1].x, tri[1].y, tri[1].z, 1.0f});
            V4 wc = m4_mul_v4(mvp, (V4){tri[2].x, tri[2].y, tri[2].z, 1.0f});
            A = v3(wa.x, wa.y, wa.z); B = v3(wb.x, wb.y, wb.z); C = v3(wc.x, wc.y, wc.z);
            /* espaco de vista -> pixels do mapa; profundidade = distancia a luz */
            float ax = (A.x / (2.0f * sl->hw) + 0.5f) * (float)(w - 1);
            float ay = (1.0f - (A.y / (2.0f * sl->hh) + 0.5f)) * (float)(h - 1);
            float az = -A.z;
            float bx = (B.x / (2.0f * sl->hw) + 0.5f) * (float)(w - 1);
            float by = (1.0f - (B.y / (2.0f * sl->hh) + 0.5f)) * (float)(h - 1);
            float bz = -B.z;
            float cx2 = (C.x / (2.0f * sl->hw) + 0.5f) * (float)(w - 1);
            float cy2 = (1.0f - (C.y / (2.0f * sl->hh) + 0.5f)) * (float)(h - 1);
            float cz2 = -C.z;
            float area = edge(ax, ay, bx, by, cx2, cy2);
            if (fabsf(area) < 1e-9f) continue;
            float inv_area = 1.0f / area;
            int minx = (int)floorf(fminf(ax, fminf(bx, cx2)));
            int maxx = (int)ceilf(fmaxf(ax, fmaxf(bx, cx2)));
            int miny = (int)floorf(fminf(ay, fminf(by, cy2)));
            int maxy = (int)ceilf(fmaxf(ay, fmaxf(by, cy2)));
            if (minx < 0) minx = 0;
            if (miny < 0) miny = 0;
            if (maxx > w - 1) maxx = w - 1;
            if (maxy > h - 1) maxy = h - 1;
            if (minx > maxx || miny > maxy) continue;
            for (int y = miny; y <= maxy; y++) {
                float py = (float)y + 0.5f;
                for (int x = minx; x <= maxx; x++) {
                    float px = (float)x + 0.5f;
                    float w0 = edge(bx, by, cx2, cy2, px, py) * inv_area;
                    float w1 = edge(cx2, cy2, ax, ay, px, py) * inv_area;
                    float w2 = edge(ax, ay, bx, by, px, py) * inv_area;
                    bool dentro = (w0 >= 0.0f && w1 >= 0.0f && w2 >= 0.0f);
                    if (!dentro) continue;
                    float depth = w0 * az + w1 * bz + w2 * cz2;
                    if (depth <= 0.0f) continue;  /* atras da luz nao oclui */
                    size_t idx = (size_t)y * (size_t)w + (size_t)x;
                    if (depth < map[idx]) map[idx] = depth;
                }
            }
        }
    }
}

/* Renderiza/valida um quadro de sombras (sol + luzes locais). Chamado por quadro. */
void ng_nexus_sombra_frame(NGNexusCtx* ctx) {
    if (!ctx || !ctx->sombra3d) return;
    NGNexusSombraLuz* sl = &ctx->sombra_sol;
    if (!sl->mapa.valido) {
        int sz = sl->mapa.l > 0 ? sl->mapa.l : 256;
        if (sz < 64) sz = 64;
        if (sz > 1024) sz = 1024;
        sl->mapa.l = sz;
        sl->mapa.a = sz;
        free(sl->mapa.depth);
        sl->mapa.depth = (float*)malloc(sizeof(float) * (size_t)sz * (size_t)sz);
        if (sl->mapa.depth) {
            size_t n = (size_t)sz * (size_t)sz;
            for (size_t i = 0; i < n; i++) sl->mapa.depth[i] = 1e30f;
            sl->mapa.valido = 1;
        }
    }
    if (sl->mapa.valido) {
        NGNexusVec3 sun_eye = v3_scale(ctx->luz_dir, -100.0f);
        NGNexusVec3 sun_center = v3(0.0f, 0.0f, 0.0f);
        sl->eye = sun_eye;
        sl->center = sun_center;
        sl->hw = 50.0f;
        sl->hh = 50.0f;
        sl->view = m4_look_at(sun_eye, sun_center, v3(0, 1, 0));
        sl->proj = m4_ortho(-50.0f, 50.0f, -50.0f, 50.0f, 0.0f, 1.0f);
        sombra_renderizar(ctx, sl);
    }
    for (int i = 0; i < ctx->n_luzes; i++) {
        NGNexusSombraLuz* lsl = &ctx->sombra_luz[i];
        if (lsl->mapa.valido) {
            sombra_renderizar(ctx, lsl);
            continue;
        }
        const NGNexusLuzLocal* l = &ctx->luzes[i];
        lsl->eye = l->pos;
        if (l->tipo == 1) {
            NGNexusVec3 center = v3_add(l->pos, v3_scale(l->dir, 50.0f));
            lsl->center = center;
            lsl->hw = 60.0f;
            lsl->hh = 60.0f;
        } else {
            lsl->center = v3(0, 0, 0);
            lsl->hw = (l->alcance > 2.0f) ? l->alcance : 2.0f;
            lsl->hh = (l->alcance > 2.0f) ? l->alcance : 2.0f;
        }
        NGNexusMat4 view = m4_look_at(lsl->eye, lsl->center, v3(0, 1, 0));
        NGNexusMat4 proj = m4_ortho(-lsl->hw, lsl->hw, -lsl->hh, lsl->hh, 0.0f, 1.0f);
        lsl->view = view;
        lsl->proj = proj;
        if (lsl->mapa.l <= 0) { lsl->mapa.l = 256; lsl->mapa.a = 256; }
        if (lsl->mapa.l < 64) lsl->mapa.l = 64;
        if (lsl->mapa.a < 64) lsl->mapa.a = 64;
        if (!lsl->mapa.valido) {
            free(lsl->mapa.depth);
            lsl->mapa.depth = (float*)malloc(sizeof(float) * (size_t)lsl->mapa.l * (size_t)lsl->mapa.a);
            if (!lsl->mapa.depth) { lsl->mapa.valido = 0; continue; }
            size_t n2 = (size_t)lsl->mapa.l * (size_t)lsl->mapa.a;
            for (size_t q = 0; q < n2; q++) lsl->mapa.depth[q] = 1e30f;
            lsl->mapa.valido = 1;
        }
        sombra_renderizar(ctx, lsl);
    }
    /* O registro e consumido neste frame: desenha novamente no proximo update. */
    ctx->sombra_n_desenhos = 0;
}

/* Prepara o mapa do sol e renderiza (chamado periodicamente). */
typedef struct {
    float sx, sy;        /* posicao em pixels (centro do pixel em .5) */
    float z;             /* ndc z (-1..1) */
    float invw;          /* 1/w para interpolacao perspectiva */
    float z_over_w;
    float r, g, b;       /* cor sombreada 0..1 */
    float cr_w, cg_w, cb_w;  /* cor * invw */
    float wx_w, wy_w, wz_w;  /* posicao de mundo * invw (sombra por pixel) */
    float sr_w, sg_w, sb_w;  /* contribuicao do sol * invw */
    float ndl_w;            /* N.L do sol * invw (bias do mapa) */
} TV;

/* vertice em espaco de visao + cor sombreada (antes da projecao) */
typedef struct {
    float x, y, z;
    float r, g, b;
    float wx, wy, wz;    /* posicao de mundo */
    float sr, sg, sb;    /* contribuicao do sol (para sombra por pixel) */
    float ndl;           /* N.L do sol */
} VV;

static void put3d(NGNexusCtx* ctx, int x, int y, float z, uint8_t r, uint8_t g, uint8_t b) {
    if (!ctx->fb) return;
    /* Fora do volume NDC (inclusive NaN): descarta em vez de gravar no zbuffer. */
    if (!(z >= -1.0f && z <= 1.0f)) return;
    if (x < ctx->clip_x || y < ctx->clip_y ||
        x >= ctx->clip_x + ctx->clip_l || y >= ctx->clip_y + ctx->clip_a) return;
    if (x < 0 || y < 0 || x >= ctx->fb_l || y >= ctx->fb_a) return;
    size_t idx = (size_t)y * (size_t)ctx->fb_l + (size_t)x;
    /* z-test */
    if (ctx->zbuf && (ctx->zbuf_l == ctx->fb_l && ctx->zbuf_a == ctx->fb_a)) {
        if (z >= ctx->zbuf[idx]) return;
        ctx->zbuf[idx] = z;
    }
    /* Alpha do material (transmissao/vidro): blend src-over. Sem material
       ativo, alpha = 255 e o caminho e identico ao anterior. */
    uint32_t alfa = 255;
    if (ctx->mat.ativo) {
        float a = ctx->mat._alfa_ef;
        if (a < 0.0f) a = 0.0f;
        if (a > 1.0f) a = 1.0f;
        alfa = (uint32_t)(a * 255.0f + 0.5f);
    }
    if (alfa == 0) return;
    if (alfa < 255) {
        uint32_t dst = ctx->fb[idx];
        uint32_t dr = (dst >> 16) & 0xFFu, dg = (dst >> 8) & 0xFFu, db = dst & 0xFFu;
        uint32_t nr = ((uint32_t)r * alfa + dr * (255u - alfa)) / 255u;
        uint32_t ng2 = ((uint32_t)g * alfa + dg * (255u - alfa)) / 255u;
        uint32_t nb = ((uint32_t)b * alfa + db * (255u - alfa)) / 255u;
        ctx->fb[idx] = 0xFF000000u | (nr << 16) | (ng2 << 8) | nb;
        return;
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
        /* Frontal CCW em NDC vira area negativa com y de tela invertido. */
        if (area > 0.0f) return;   /* face traseira */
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
        float px = (float)minx + 0.5f;
        /* Edges incrementais: 1 soma por pixel em vez de 3 produtos. */
        float e0 = edge(b.sx, b.sy, c.sx, c.sy, px, py);
        float e1 = edge(c.sx, c.sy, a.sx, a.sy, px, py);
        float e2 = edge(a.sx, a.sy, b.sx, b.sy, px, py);
        float d0 = b.sy - c.sy, d1 = c.sy - a.sy, d2 = a.sy - b.sy;
        for (int x = minx; x < maxx; x++) {
            float w0 = e0 * inv_area;
            float w1 = e1 * inv_area;
            float w2 = e2 * inv_area;
            e0 += d0; e1 += d1; e2 += d2;
            if (w0 < 0.0f || w1 < 0.0f || w2 < 0.0f) continue;

            float invw = w0 * a.invw + w1 * b.invw + w2 * c.invw;
            if (invw <= 0.0f) continue;
            float zw = w0 * a.z_over_w + w1 * b.z_over_w + w2 * c.z_over_w;
            float z = zw / invw;                 /* ndc z perspectiva-correto */

            /* Early-z: fragmento ocluido nao paga interpolacao de cor. */
            if (ctx->zbuf && ctx->zbuf_l == ctx->fb_l && ctx->zbuf_a == ctx->fb_a) {
                size_t zi = (size_t)y * (size_t)ctx->fb_l + (size_t)x;
                if (z >= ctx->zbuf[zi]) continue;
            }

            float crw = w0 * a.cr_w + w1 * b.cr_w + w2 * c.cr_w;
            float cgw = w0 * a.cg_w + w1 * b.cg_w + w2 * c.cg_w;
            float cbw = w0 * a.cb_w + w1 * b.cb_w + w2 * c.cb_w;
            float wsum = invw;
            float r = crw / wsum, g = cgw / wsum, bl = cbw / wsum;

            /* Sombra do sol por pixel (a luz ja foi aplicada por vertice). */
            if (ctx->sombra3d) {
                float wx = (w0 * a.wx_w + w1 * b.wx_w + w2 * c.wx_w) / invw;
                float wy = (w0 * a.wy_w + w1 * b.wy_w + w2 * c.wy_w) / invw;
                float wz = (w0 * a.wz_w + w1 * b.wz_w + w2 * c.wz_w) / invw;
                float ndl = (w0 * a.ndl_w + w1 * b.ndl_w + w2 * c.ndl_w) / invw;
                if (sombra_testar(ctx, &ctx->sombra_sol, v3(wx, wy, wz), ndl, NULL, NULL, NULL)) {
                    r -= (w0 * a.sr_w + w1 * b.sr_w + w2 * c.sr_w) / invw;
                    g -= (w0 * a.sg_w + w1 * b.sg_w + w2 * c.sg_w) / invw;
                    bl -= (w0 * a.sb_w + w1 * b.sb_w + w2 * c.sb_w) / invw;
                    if (r < 0.0f) r = 0.0f;
                    if (g < 0.0f) g = 0.0f;
                    if (bl < 0.0f) bl = 0.0f;
                }
            }

            int ri = (int)(r * 255.0f + 0.5f);
            int gi = (int)(g * 255.0f + 0.5f);
            int bi = (int)(bl * 255.0f + 0.5f);
            if (ri < 0) ri = 0;
            if (ri > 255) ri = 255;
            if (gi < 0) gi = 0;
            if (gi > 255) gi = 255;
            if (bi < 0) bi = 0;
            if (bi > 255) bi = 255;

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
    /* viewport = clip retangulo (tela toda quando nao definido) */
    float ox = ctx->clip_l > 0 ? (float)ctx->clip_x : 0.0f;
    float oy = ctx->clip_l > 0 ? (float)ctx->clip_y : 0.0f;
    float W = ctx->clip_l > 0 ? (float)ctx->clip_l : (float)ctx->fb_l;
    float H = ctx->clip_a > 0 ? (float)ctx->clip_a : (float)ctx->fb_a;
    out->sx = ox + (ndcx * 0.5f + 0.5f) * W;
    out->sy = oy + (1.0f - (ndcy * 0.5f + 0.5f)) * H;
    out->z = ndcz;
    out->invw = invw;
    out->z_over_w = ndcz * invw;
    out->r = v.r; out->g = v.g; out->b = v.b;
    out->cr_w = v.r * invw; out->cg_w = v.g * invw; out->cb_w = v.b * invw;
    out->wx_w = v.wx * invw; out->wy_w = v.wy * invw; out->wz_w = v.wz * invw;
    out->sr_w = v.sr * invw; out->sg_w = v.sg * invw; out->sb_w = v.sb * invw;
    out->ndl_w = v.ndl * invw;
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
            ix.wx = prev.wx + t * (cur.wx - prev.wx);
            ix.wy = prev.wy + t * (cur.wy - prev.wy);
            ix.wz = prev.wz + t * (cur.wz - prev.wz);
            ix.sr = prev.sr + t * (cur.sr - prev.sr);
            ix.sg = prev.sg + t * (cur.sg - prev.sg);
            ix.sb = prev.sb + t * (cur.sb - prev.sb);
            ix.ndl = prev.ndl + t * (cur.ndl - prev.ndl);
            if (n < 4) out[n++] = ix;
        }
        if (cur_in) { if (n < 4) out[n++] = cur; }
    }
    return n;
}

/* Tonemap ACES (aprox.): comprime highlights em vez de clipar em branco. */
static float tomap(float x) {
    if (x <= 0.0f) return 0.0f;
    float r = x * (2.51f * x + 0.03f) / (x * (2.43f * x + 0.59f) + 0.14f);
    return r > 1.0f ? 1.0f : r;
}

/* Iluminacao em espaco de mundo:
   ambiente + direcional (fabs p/ robustez de winding) + luzes locais
   (ponto/spot com atenuacao e cone). Normais e posicao sao transformadas
   pelo modelo do objeto. */
static void shade(NGNexusCtx* ctx, NGNexusMat4 modelo,
                  const NGNexusVertice3D* v, float out_rgb[3],
                  float out_sun[3], float* out_ndl) {
    NGNexusVec3 n = v3_norm(m4_mul_dir3(modelo, v3(v->nx, v->ny, v->nz)));

    /* Posição do vértice em espaço de mundo */
    V4 wp4 = m4_mul_v4(modelo, (V4){v->x, v->y, v->z, 1.0f});
    NGNexusVec3 wp = v3(wp4.x, wp4.y, wp4.z);

    /* Vetor de visão (câmera) */
    NGNexusVec3 V = v3_norm(v3_sub(ctx->cam_eye3d, wp));
    /* Duas faces: normal sempre voltada para o observador. */
    if (v3_dot(n, V) < 0.0f) n = v3_scale(n, -1.0f);

    /* Cor base: material ativo sobrescreve a cor do vertice/gerador. */
    float base_r = v->r / 255.0f;
    float base_g = v->g / 255.0f;
    float base_b = v->b / 255.0f;
    float spec_k = 0.3f;
    float shininess = 32.0f;
    float difusa = 1.0f;
    float spec_r = 1.0f, spec_g = 1.0f, spec_b = 1.0f;
    float emis_r = 0.0f, emis_g = 0.0f, emis_b = 0.0f;
    float rim = 0.0f;
    if (ctx->mat.ativo) {
        base_r = ctx->mat.cor.r / 255.0f;
        base_g = ctx->mat.cor.g / 255.0f;
        base_b = ctx->mat.cor.b / 255.0f;
        spec_k = ctx->mat._spec_k;
        shininess = ctx->mat._shininess;
        difusa = ctx->mat._difusa;
        spec_r = ctx->mat._spec_r;
        spec_g = ctx->mat._spec_g;
        spec_b = ctx->mat._spec_b;
        emis_r = ctx->mat._emis_r;
        emis_g = ctx->mat._emis_g;
        emis_b = ctx->mat._emis_b;
        rim = ctx->mat._rim;
    }

    /* 1. Luz Direcional (Sun Light) — WorldEnvironment / Directional Light */
    NGNexusVec3 L_sun = v3_norm(v3_scale(ctx->luz_dir, -1.0f));
    float ndl_sun = fmaxf(0.0f, v3_dot(n, L_sun));

    /* Iluminacao global (WorldEnvironment): luz ambiente + sol, com intensidades proprias */
    float ar = (ctx->ambiente3d.r / 255.0f) * ctx->ambiente_intensidade;
    float ag = (ctx->ambiente3d.g / 255.0f) * ctx->ambiente_intensidade;
    float ab = (ctx->ambiente3d.b / 255.0f) * ctx->ambiente_intensidade;

    float lr = ar;
    float lg = ag;
    float lb = ab;
    float sr = 0.0f, sg = 0.0f, sb = 0.0f;

    if (ndl_sun > 0.0f) {
        /* Sombras (shadow mapping): sol projeta sombra do occluder mais proximo */
        bool no_sol = false;
        if (ctx->sombra3d) {
            no_sol = sombra_testar(ctx, &ctx->sombra_sol, wp, ndl_sun, NULL, NULL, NULL);
        }
        if (!no_sol) {
            float sun_f = ndl_sun * ctx->luz_intensidade * difusa;
            sr += sun_f * (ctx->luz_cor.r / 255.0f);
            sg += sun_f * (ctx->luz_cor.g / 255.0f);
            sb += sun_f * (ctx->luz_cor.b / 255.0f);

            /* Specular Sun Light (Blinn-Phong) */
            NGNexusVec3 H_sun = v3_norm(v3_add(L_sun, V));
            float spec_sun = powf(fmaxf(0.0f, v3_dot(n, H_sun)), shininess) * spec_k;
            sr += spec_sun * (ctx->luz_cor.r / 255.0f) * spec_r;
            sg += spec_sun * (ctx->luz_cor.g / 255.0f) * spec_g;
            sb += spec_sun * (ctx->luz_cor.b / 255.0f) * spec_b;
            lr += sr;
            lg += sg;
            lb += sb;
        }
    }

    /* 2. Luzes Locais (Point Light e Spot Light) — iluminam tudo ao redor */
    for (int i = 0; i < ctx->n_luzes; i++) {
        const NGNexusLuzLocal* l = &ctx->luzes[i];
        NGNexusVec3 toL = v3_sub(l->pos, wp);
        float dist = sqrtf(v3_dot(toL, toL));
        if (dist > l->alcance) continue;
        NGNexusVec3 L = v3_norm(toL);
        float ndl = v3_dot(n, L);

        /* Wrap lighting: ilumina superficies ao redor mesmo que nao apontem diretamente para a luz */
        float wrap_ndl = fmaxf(0.0f, ndl) * 0.75f + 0.25f;

        /* Atenuação suave e ampla */
        float att = 1.0f - (dist / l->alcance);
        if (att < 0.0f) att = 0.0f;
        att = att * att;

        /* Cone para Spot Light */
        float cone = 1.0f;
        if (l->tipo == 1) {
            float cd = v3_dot(v3_scale(L, -1.0f), l->dir);
            if (cd <= l->cos_externo) continue;
            if (cd < l->cos_interno) {
                cone = (cd - l->cos_externo) / (l->cos_interno - l->cos_externo);
            }
        }

        float f_diff = wrap_ndl * att * cone * l->intensidade * difusa;
        NGNexusVec3 H = v3_norm(v3_add(L, V));
        float f_spec = powf(fmaxf(0.0f, v3_dot(n, H)), shininess) * att * cone * l->intensidade * (spec_k * 1.2f);

        /* Sombras (shadow mapping): luz local nao ilumina o que esta na sombra */
        if (ctx->sombra3d) {
            float dpt = 0, px2 = 0, py2 = 0;
            if (sombra_testar(ctx, &ctx->sombra_luz[i], wp, fmaxf(ndl, 0.0f), &dpt, &px2, &py2)) {
                f_diff = 0.0f;
                f_spec = 0.0f;
            }
        }
        lr += f_diff * (l->cor.r / 255.0f) + f_spec * (l->cor.r / 255.0f) * spec_r;
        lg += f_diff * (l->cor.g / 255.0f) + f_spec * (l->cor.g / 255.0f) * spec_g;
        lb += f_diff * (l->cor.b / 255.0f) + f_spec * (l->cor.b / 255.0f) * spec_b;
    }

    /* Sheen/subsurface: borda de Fresnel suave (aproximacao) */
    if (rim > 0.0f) {
        float f = 1.0f - fabsf(v3_dot(n, V));
        f = f * f * f * rim;
        lr += f;
        lg += f;
        lb += f;
    }

    /* ILUMINAÇÃO AMBIENTE MÍNIMA: nunca luz total 0 (objetos não ficam puros pretos) */
    const float NG_AMB_MIN = 0.1f;
    if (lr < NG_AMB_MIN) lr = NG_AMB_MIN;
    if (lg < NG_AMB_MIN) lg = NG_AMB_MIN;
    if (lb < NG_AMB_MIN) lb = NG_AMB_MIN;

    out_rgb[0] = base_r * lr;
    out_rgb[1] = base_g * lg;
    out_rgb[2] = base_b * lb;

    /* tonemap (comprime highlights: sem blocos brancos estourados) + piso */
    const float NG_OUT_MIN = 0.02f;
    out_rgb[0] = tomap(out_rgb[0]) + emis_r;
    out_rgb[1] = tomap(out_rgb[1]) + emis_g;
    out_rgb[2] = tomap(out_rgb[2]) + emis_b;
    if (out_rgb[0] > 1.0f) out_rgb[0] = 1.0f;
    if (out_rgb[1] > 1.0f) out_rgb[1] = 1.0f;
    if (out_rgb[2] > 1.0f) out_rgb[2] = 1.0f;
    if (out_rgb[0] < NG_OUT_MIN) out_rgb[0] = NG_OUT_MIN;
    if (out_rgb[1] < NG_OUT_MIN) out_rgb[1] = NG_OUT_MIN;
    if (out_rgb[2] < NG_OUT_MIN) out_rgb[2] = NG_OUT_MIN;
    out_sun[0] = sr;
    out_sun[1] = sg;
    out_sun[2] = sb;
    if (out_ndl) *out_ndl = ndl_sun;
}

/* ======================= Gizmo de transformacao ======================= */

static bool gizmo_project(NGNexusCtx* ctx, NGNexusVec3 world, float* sx, float* sy, float* z) {
    V4 w = m4_mul_v4(ctx->view3d, (V4){world.x, world.y, world.z, 1.0f});
    V4 c = m4_mul_v4(ctx->proj3d, w);
    if (c.w <= 1e-9f) return false;
    float invw = 1.0f / c.w;
    float ndcx = c.x * invw;
    float ndcy = c.y * invw;
    float ndcz = c.z * invw;
    float gox = ctx->clip_l > 0 ? (float)ctx->clip_x : 0.0f;
    float goy = ctx->clip_l > 0 ? (float)ctx->clip_y : 0.0f;
    float gw = ctx->clip_l > 0 ? (float)ctx->clip_l : (float)ctx->fb_l;
    float gh = ctx->clip_a > 0 ? (float)ctx->clip_a : (float)ctx->fb_a;
    *sx = gox + (ndcx * 0.5f + 0.5f) * gw;
    *sy = goy + (1.0f - (ndcy * 0.5f + 0.5f)) * gh;
    *z = ndcz;
    return true;
}

static void gizmo_px(NGNexusCtx* ctx, float x, float y, NGNexusCor c) {
    if (x < ctx->clip_x || y < ctx->clip_y ||
        x >= ctx->clip_x + ctx->clip_l || y >= ctx->clip_y + ctx->clip_a) return;
    if (x < 0.0f || y < 0.0f || x >= (float)ctx->fb_l || y >= (float)ctx->fb_a) return;
    ng_nexus_blend_px(ctx, (int)(x + 0.5f), (int)(y + 0.5f), c);
}

static void gizmo_linha(NGNexusCtx* ctx, float x1, float y1, float x2, float y2, NGNexusCor c) {
    float dx = x2 - x1;
    float dy = y2 - y1;
    float dist = sqrtf(dx * dx + dy * dy);
    if (dist < 0.0001f) { gizmo_px(ctx, x1, y1, c); return; }
    int steps = (int)(dist + 0.999f);
    for (int i = 0; i <= steps; i++) {
        float t = (float)i / (float)steps;
        gizmo_px(ctx, x1 + dx * t, y1 + dy * t, c);
    }
}

static void gizmo_circ(NGNexusCtx* ctx, NGNexusVec3 piv, NGNexusVec3 axis, float raio,
                       NGNexusCor c, int n) {
    NGNexusVec3 ref = (fabsf(v3_dot(axis, v3(0, 1, 0))) > 0.9f) ? v3(1, 0, 0) : v3(0, 1, 0);
    NGNexusVec3 u = v3_norm(v3_cross(axis, ref));
    NGNexusVec3 v = v3_cross(axis, u);
    float f1x = 0, f1y = 0, lastx = 0, lasty = 0;
    bool tem = false;
    for (int i = 0; i < n; i++) {
        float ang = (float)i / (float)n * 2.0f * PI_F;
        NGNexusVec3 p = v3(piv.x + (cosf(ang) * u.x + sinf(ang) * v.x) * raio,
                          piv.y + (cosf(ang) * u.y + sinf(ang) * v.y) * raio,
                          piv.z + (cosf(ang) * u.z + sinf(ang) * v.z) * raio);
        float sx, sy, z;
        if (!gizmo_project(ctx, p, &sx, &sy, &z)) break;
        if (!tem) { f1x = sx; f1y = sy; tem = true; }
        gizmo_linha(ctx, f1x, f1y, sx, sy, c);
        lastx = sx; lasty = sy;
    }
    if (tem) gizmo_linha(ctx, lastx, lasty, f1x, f1y, c);
}

static void gizmo_cor_eixo(int eixo, NGNexusCor* c) {
    if (eixo == 0)      { c->r = 255; c->g = 80;  c->b = 70;  c->a = 255; }
    else if (eixo == 1) { c->r = 80;  c->g = 220; c->b = 120; c->a = 255; }
    else                { c->r = 70;  c->g = 140; c->b = 255; c->a = 255; }
}

bool ng_nexus_gizmo3d(NGNexusGizmoModo modo, NGNexusVec3 piv, float tamanho, NGNexusCor cor) {
    NGNexusCtx* ctx = ng_nexus_ctx();
    ng_nexus_init();
    if (!ctx) return false;
    ng_nexus_trava_lock(&ctx->trava);
    if (modo != NG_GIZMO_NONE) ng_nexus_gpu_flush_pendente(ctx);
    ctx->gizmo_modo = modo;
    ctx->gizmo_piv = piv;
    ctx->gizmo_tamanho = tamanho;
    ctx->gizmo_cor = cor;
    if (modo == NG_GIZMO_NONE) { ng_nexus_trava_unlock(&ctx->trava); return true; }
    NGNexusVec3 v[3];
    NGNexusVec3* eixos[3];
    NGNexusVec3 e0 = v3(1, 0, 0);
    NGNexusVec3 e1 = v3(0, 1, 0);
    NGNexusVec3 e2 = v3(0, 0, 1);
    v[0] = e0; v[1] = e1; v[2] = e2;
    eixos[0] = &v[0]; eixos[1] = &v[1]; eixos[2] = &v[2];
    for (int ax = 0; ax < 3; ax++) {
        NGNexusCor c;
        gizmo_cor_eixo(ax, &c);
        NGNexusVec3 tip = v3(piv.x + eixos[ax]->x * tamanho,
                             piv.y + eixos[ax]->y * tamanho,
                             piv.z + eixos[ax]->z * tamanho);
        float sbx, sby, stb;
        if (!gizmo_project(ctx, piv, &sbx, &sby, &stb)) continue;
        float stx, sty;
        if (!gizmo_project(ctx, tip, &stx, &sty, &stb)) continue;
        if (modo == NG_GIZMO_MOVER) {
            gizmo_linha(ctx, sbx, sby, stx, sty, c);
            gizmo_px(ctx, stx, sty, c);
        } else if (modo == NG_GIZMO_ROTACIONAR) {
            gizmo_circ(ctx, piv, *eixos[ax], tamanho, c, 24);
        } else { /* NG_GIZMO_ESCALAR */
            gizmo_linha(ctx, sbx, sby, stx, sty, c);
            gizmo_px(ctx, stx, sty, c);
        }
    }
    ng_nexus_trava_unlock(&ctx->trava);
    return true;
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

    /* registra desenho para o render do mapa de sombra (shadow mapping) */
    if (ctx->sombra3d) {
        if (ctx->sombra_n_desenhos < NG_NEXUS_MAX_SOMBRA_DESENHOS) {
            NGNexusDesenhoSombra* d = &ctx->sombra_desenhos[ctx->sombra_n_desenhos++];
            d->malha = malha;
            d->modelo = modelo;
        }
    }

    /* Caminho GPU (OpenGL ES / Vulkan): shaders cobrem sol direcional +
       ambiente + material/principled (Lambert), toon e emissivo. Recursos
       que os shaders nao modelam (luzes locais, sombras, transparencia)
       caem honestamente para o rasterizador CPU deste mesmo desenho. */
    bool gpu_elegivel = ng_gpu_raster_ativo();
    if (gpu_elegivel && ctx->n_luzes > 0) gpu_elegivel = false;
    if (gpu_elegivel && ctx->sombra3d) gpu_elegivel = false;
    if (gpu_elegivel && ctx->mat.ativo && ctx->mat._alfa_ef < 0.999f) gpu_elegivel = false;
    if (gpu_elegivel) {
        uintptr_t vbo = 0;
        size_t nv = 0;
        if (ng_gpu_raster_malha(malha, m->verts, m->n_verts, &vbo, &nv)) {
            NGNexusGpuRasterCmd cmd;
            memset(&cmd, 0, sizeof(cmd));
            cmd.vbo = vbo;
            cmd.n_verts = nv;
            cmd.mvp = m4_mul(ctx->proj3d, m4_mul(ctx->view3d, modelo));
            cmd.modelo = modelo;
            cmd.eye = ctx->cam_eye3d;
            cmd.luz_dir = ctx->luz_dir;
            cmd.luz_cor = ctx->luz_cor;
            cmd.luz_intensidade = ctx->luz_intensidade;
            cmd.ambiente = ctx->ambiente3d;
            cmd.ambiente_intensidade = ctx->ambiente_intensidade;
            cmd.mat_ativo = ctx->mat.ativo;
            cmd.mat_cor = ctx->mat.cor;
            cmd.mat_shader = 0;   /* Lambert (demais materiais) */
            if (ctx->mat.ativo) {
                if (strcmp(ctx->mat.tipo, "toon") == 0) {
                    cmd.mat_shader = 1;
                } else if (strcmp(ctx->mat.tipo, "emissivo") == 0 ||
                           strcmp(ctx->mat.tipo, "emission") == 0) {
                    cmd.mat_shader = 2;
                }
                cmd.difusa = ctx->mat._difusa;
                cmd.spec_k = ctx->mat._spec_k;
                cmd.shininess = ctx->mat._shininess;
                cmd.spec_r = ctx->mat._spec_r;
                cmd.spec_g = ctx->mat._spec_g;
                cmd.spec_b = ctx->mat._spec_b;
                cmd.emis_r = ctx->mat._emis_r;
                cmd.emis_g = ctx->mat._emis_g;
                cmd.emis_b = ctx->mat._emis_b;
                cmd.emis_cor = ctx->mat.emissao_cor;
                cmd.emis_forca = ctx->mat.emissao;
                cmd.rim = ctx->mat._rim;
            } else {
                /* defaults do shade() CPU quando nao ha material ativo */
                cmd.difusa = 1.0f;
                cmd.spec_k = 0.3f;
                cmd.shininess = 32.0f;
                cmd.spec_r = cmd.spec_g = cmd.spec_b = 1.0f;
            }
            cmd.clip_x = ctx->clip_x;
            cmd.clip_y = ctx->clip_y;
            cmd.clip_l = ctx->clip_l;
            cmd.clip_a = ctx->clip_a;
            cmd.culling = ctx->culling3d;
            if (ng_gpu_raster_enfileirar(&cmd)) {
                ng_nexus_trava_unlock(&ctx->trava);
                return true;
            }
        }
        /* Falha ao preparar/enfileirar: garante ordem e cai para CPU. */
        ng_nexus_gpu_flush_pendente(ctx);
    } else {
        ng_nexus_gpu_flush_pendente(ctx);  /* GPU pendente antes do desenho CPU */
    }

    size_t ntris = m->n_verts / 3;
    for (size_t t = 0; t < ntris; t++) {
        const NGNexusVertice3D* tri = &m->verts[t * 3];
        VV in[3];
        for (int k = 0; k < 3; k++) {
            /* posicao em espaco de visao */
            V4 world = m4_mul_v4(modelo, (V4){tri[k].x, tri[k].y, tri[k].z, 1.0f});
            V4 view = m4_mul_v4(ctx->view3d, world);
            in[k].x = view.x; in[k].y = view.y; in[k].z = view.z;
            in[k].wx = world.x; in[k].wy = world.y; in[k].wz = world.z;
            /* iluminacao em espaco de mundo */
            float rgb[3], sun[3], ndl = 0.0f;
            shade(ctx, modelo, &tri[k], rgb, sun, &ndl);
            in[k].r = rgb[0]; in[k].g = rgb[1]; in[k].b = rgb[2];
            in[k].sr = sun[0]; in[k].sg = sun[1]; in[k].sb = sun[2];
            in[k].ndl = ndl;
        }

        VV clipped[4];
        int nclip = clip_near(in, clipped, ctx->perto3d);
        if (nclip < 3) continue;
        /* triangula em leque (indices preservados: falha de projecao descarta o triangulo) */
        TV tv[4];
        bool proj_ok = true;
        for (int k = 0; k < nclip; k++) {
            if (!project(ctx, clipped[k], &tv[k])) proj_ok = false;
        }
        if (!proj_ok) continue;
        for (int k = 1; k + 1 < nclip; k++) raster_tri(ctx, tv[0], tv[k], tv[k + 1]);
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
