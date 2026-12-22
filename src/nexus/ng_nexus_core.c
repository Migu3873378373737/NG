/*
 * ng_nexus_core.c — Via 3 (Nexus Core): contexto unico, ciclo de vida,
 * configuracao, selecao de backend, loop de quadros, tempo, erros e status.
 *
 * Regras do subsistema:
 *   - Roda exclusivamente na thread do interpretador (Core 0). Backends
 *     graficos (X11/Win32) exigem a thread que criou a janela; por isso o
 *     subsistema nunca cria threads proprias na v1.
 *   - Mutex recursiva protege o contexto mesmo em chamadas reentrantes.
 *   - ng_nexus_shutdown() e idempotente e tambem registrado via atexit, de
 *     modo que janelas/texturas sejam liberadas mesmo sem Graphics.Fechar().
 *   - Programas que nao usam grafica nunca tocam no subsistema (init lazy).
 */

#include "ng_nexus_internal.h"

#include <stdarg.h>
#include <stdlib.h>
#include <time.h>

#ifdef _WIN32
#include "../compat/windows/pthread.h"
#include "../compat/windows/posix_compat.h"
#endif

/* ------------------------------------------------------------------ */
/* Contexto unico                                                      */
/* ------------------------------------------------------------------ */

static NGNexusCtx g_ctx;
static bool g_ctx_trava_ok = false;

NGNexusCtx* ng_nexus_ctx(void) {
    if (!g_ctx_trava_ok) {
        ng_nexus_mutex_init(&g_ctx.trava);
        g_ctx.cam_zoom = 1.0f;
        g_ctx_trava_ok = true;
    }
    return &g_ctx;
}

/* ------------------------------------------------------------------ */
/* Trava recursiva do contexto                                         */
/* ------------------------------------------------------------------ */

void ng_nexus_mutex_init(NGNexusMutex* m) {
    if (!m) return;
#ifdef _WIN32
    InitializeCriticalSection(&m->cs);
    m->owner = NULL;
    m->depth = 0;
#else
    pthread_mutexattr_t attr;
    if (pthread_mutexattr_init(&attr) == 0) {
        pthread_mutexattr_settype(&attr, PTHREAD_MUTEX_RECURSIVE);
        pthread_mutex_init(&m->m, &attr);
        pthread_mutexattr_destroy(&attr);
    } else {
        pthread_mutex_init(&m->m, NULL);
    }
#endif
}

void ng_nexus_trava_lock(NGNexusMutex* m) {
    if (!m) return;
#ifdef _WIN32
    if (m->owner == GetCurrentThreadId()) {
        m->depth++;
        return;
    }
    EnterCriticalSection(&m->cs);
    m->owner = (void*)(intptr_t)GetCurrentThreadId();
    m->depth = 1;
#else
    pthread_mutex_lock(&m->m);
#endif
}

void ng_nexus_trava_unlock(NGNexusMutex* m) {
    if (!m) return;
#ifdef _WIN32
    if (m->owner == GetCurrentThreadId()) {
        if (m->depth > 0) m->depth--;
        if (m->depth == 0) {
            LeaveCriticalSection(&m->cs);
            m->owner = NULL;
        }
        return;
    }
    LeaveCriticalSection(&m->cs);
    m->owner = NULL;
#else
    pthread_mutex_unlock(&m->m);
#endif
}

void ng_nexus_mutex_destroy(NGNexusMutex* m) {
    if (!m) return;
#ifdef _WIN32
    DeleteCriticalSection(&m->cs);
#else
    pthread_mutex_destroy(&m->m);
#endif
}

void ng_nexus_definir_erro(NGNexusCtx* ctx, const char* msg) {
    if (!ctx) return;
    snprintf(ctx->erro, sizeof(ctx->erro), "%s", msg ? msg : "");
}

void ng_nexus_definir_erro_fmt(NGNexusCtx* ctx, const char* fmt, ...) {
    if (!ctx) return;
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(ctx->erro, sizeof(ctx->erro), fmt, ap);
    va_end(ap);
}

static double agora(void) {
    struct timespec ts;
    if (clock_gettime(CLOCK_MONOTONIC, &ts) != 0) return 0.0;
    return (double)ts.tv_sec + (double)ts.tv_nsec / 1e9;
}

static const char* render_nome(NGNexusRenderizador r) {
    switch (r) {
        case NG_NEXUS_RENDER_VULKAN: return "vulkan";
        case NG_NEXUS_RENDER_OPENGL: return "opengl";
        case NG_NEXUS_RENDER_D3D10:  return "d3d10";
        case NG_NEXUS_RENDER_CPU:    return "cpu";
        default:                     return "auto";
    }
}

static bool parse_render_nome(const char* s, NGNexusRenderizador* out) {
    if (!s || !out) return false;
    char buf[32];
    size_t n = strlen(s);
    if (n == 0 || n >= sizeof(buf)) return false;
    for (size_t i = 0; i < n; i++) {
        char c = s[i];
        if (c >= 'A' && c <= 'Z') c = (char)(c - 'A' + 'a');
        buf[i] = c;
    }
    buf[n] = 0;
    if (strcmp(buf, "auto") == 0) { *out = NG_NEXUS_RENDER_AUTO; return true; }
    if (strcmp(buf, "cpu") == 0 || strcmp(buf, "software") == 0) { *out = NG_NEXUS_RENDER_CPU; return true; }
    if (strcmp(buf, "vulkan") == 0 || strcmp(buf, "vk") == 0) { *out = NG_NEXUS_RENDER_VULKAN; return true; }
    if (strcmp(buf, "opengl") == 0 || strcmp(buf, "gl") == 0 || strcmp(buf, "gles") == 0) {
        *out = NG_NEXUS_RENDER_OPENGL; return true;
    }
    if (strcmp(buf, "d3d10") == 0 || strcmp(buf, "dx10") == 0 ||
        strcmp(buf, "directx10") == 0 || strcmp(buf, "direct3d10") == 0) {
        *out = NG_NEXUS_RENDER_D3D10; return true;
    }
    return false;
}

/* NG_NEXUS_RENDERIZADOR tem precedencia sobre Graphics.Configurar(). */
static void aplicar_env_renderizador(NGNexusCtx* ctx, bool avisar_invalido) {
    const char* env = getenv("NG_NEXUS_RENDERIZADOR");
    if (!env || !*env) return;
    NGNexusRenderizador r;
    if (parse_render_nome(env, &r)) {
        ctx->renderizador = r;
        if (ctx->aviso_gpu && r != NG_NEXUS_RENDER_CPU) ctx->aviso_gpu = false;
    } else if (avisar_invalido && ctx->erro[0] == '\0') {
        ng_nexus_definir_erro_fmt(ctx,
            "NG_NEXUS_RENDERIZADOR invalido ('%s'); mantendo renderizador configurado.", env);
    }
}

/* ------------------------------------------------------------------ */
/* Ciclo de vida                                                       */
/* ------------------------------------------------------------------ */

static void ng_nexus_encerrar_interno(NGNexusCtx* ctx);

static void ng_nexus_na_saida(void) {
    ng_nexus_shutdown();
}

bool ng_nexus_init(void) {
    NGNexusCtx* ctx = ng_nexus_ctx();
    ng_nexus_trava_lock(&ctx->trava);
    if (!ctx->inicializado) {
        memset(&ctx->cfg, 0, sizeof(ctx->cfg));
        ctx->cfg.largura = 640;
        ctx->cfg.altura = 480;
        ctx->cfg.titulo = "NG";
        ctx->estado = NG_NEXUS_ESTADO_NULO;
        ctx->cam_zoom = 1.0f;
        ng_nexus_3d_init(ctx);
        ctx->inicializado = true;
        ctx->max_quadros = 0;
        const char* mq = getenv("NG_NEXUS_MAX_QUADROS");
        if (mq && *mq) {
            int v = atoi(mq);
            ctx->max_quadros = v > 0 ? v : 0;
        }
        if (!ctx->registrado_atexit) {
            if (atexit(ng_nexus_na_saida) == 0) ctx->registrado_atexit = true;
        }
    }
    ng_nexus_trava_unlock(&ctx->trava);
    return true;
}

int ng_nexus_max_quadros(void) {
    return g_ctx.max_quadros;
}

bool ng_nexus_configurar(const NGNexusConfig* cfg) {
    if (!cfg) return false;
    NGNexusCtx* ctx = ng_nexus_ctx();
    ng_nexus_init();
    ng_nexus_trava_lock(&ctx->trava);

    if (ctx->estado == NG_NEXUS_ESTADO_ABERTO) {
        ng_nexus_definir_erro(ctx, "Nexus Core ja esta aberto; chame Fechar() antes de reconfigurar.");
        ng_nexus_trava_unlock(&ctx->trava);
        return false;
    }

    int l = cfg->largura > 0 ? cfg->largura : 640;
    int a = cfg->altura > 0 ? cfg->altura : 480;
    if (l < NG_NEXUS_DIM_MIN || a < NG_NEXUS_DIM_MIN ||
        l > NG_NEXUS_DIM_MAX || a > NG_NEXUS_DIM_MAX) {
        ng_nexus_definir_erro_fmt(ctx,
            "Dimensoes invalidas (%dx%d). Minimo %d, maximo %d.",
            l, a, NG_NEXUS_DIM_MIN, NG_NEXUS_DIM_MAX);
        ng_nexus_trava_unlock(&ctx->trava);
        return false;
    }
    if ((int64_t)l * (int64_t)a > NG_NEXUS_PIXELS_MAX) {
        ng_nexus_definir_erro_fmt(ctx, "Area %dx%d excede o limite de %d pixels.",
                                  l, a, NG_NEXUS_PIXELS_MAX);
        ng_nexus_trava_unlock(&ctx->trava);
        return false;
    }

    ctx->cfg = *cfg;
    ctx->cfg.largura = l;
    ctx->cfg.altura = a;
    ctx->cfg.titulo = NULL;              /* titulo vive em ctx->titulo */
    snprintf(ctx->titulo, sizeof(ctx->titulo), "%s",
             cfg->titulo && cfg->titulo[0] ? cfg->titulo : "NG");
    ctx->renderizador = cfg->renderizador;
    ctx->aviso_gpu = false;
    ctx->fps_alvo = cfg->fps_alvo > 0 ? cfg->fps_alvo : 0;
    ctx->estado = NG_NEXUS_ESTADO_CONFIGURADO;
    ng_nexus_definir_erro(ctx, "");
    aplicar_env_renderizador(ctx, true);

    ng_nexus_trava_unlock(&ctx->trava);
    return true;
}

/* Backend escolhido: auto (primeiro real disponivel) ou NG_NEXUS_BACKEND. */
static const NGNexusBackend* escolher_backend(NGNexusCtx* ctx, char* erro, size_t cap) {
    const NGNexusBackend* lista[NG_NEXUS_MAX_BACKENDS_EXT + 8];
    size_t n = ng_nexus_backends_disponiveis(lista, sizeof(lista) / sizeof(lista[0]));
    /* precedencia: NG_NEXUS_BACKEND (env) > ng_nexus_backend_definir (API) */
    const char* forcado = getenv("NG_NEXUS_BACKEND");
    if (!forcado || !*forcado) forcado = ng_nexus_backend_forcado_api();

    if (forcado && *forcado) {
        for (size_t i = 0; i < n; i++) {
            if (strcmp(lista[i]->nome, forcado) == 0) {
                if (!lista[i]->disponivel || lista[i]->disponivel()) return lista[i];
                snprintf(erro, cap, "Backend '%s' compilado, mas indisponivel nesta sessao.",
                         forcado);
                return NULL;
            }
        }
        snprintf(erro, cap, "Backend '%s' nao existe nesta build. Disponiveis: %s.",
                 forcado, ng_nexus_backends());
        return NULL;
    }

    /* Auto: janela real primeiro, depois o headless (sempre presente). */
    for (size_t i = 0; i < n; i++) {
        if (strcmp(lista[i]->nome, "null") == 0) continue;
        if (strcmp(lista[i]->nome, "terminal") == 0) continue;   /* terminal: so por nome */
        if (!lista[i]->disponivel || lista[i]->disponivel()) return lista[i];
    }
    for (size_t i = 0; i < n; i++) {
        if (strcmp(lista[i]->nome, "null") == 0) return lista[i];
    }
    (void)ctx;
    snprintf(erro, cap, "Nenhum backend de janela disponivel nesta build.");
    return NULL;
}

/* Tabela de renderers GPU (Vulkan/OpenGL/D3D10) atras da interface fina acima. */
static const NGNexusGpuOps OPS_VULKAN = { ng_vk_init, ng_vk_process, ng_vk_shutdown, ng_vk_ready, ng_vk_info };
static const NGNexusGpuOps OPS_OPENGL = { ng_gpu_init, ng_gpu_process, ng_gpu_shutdown, ng_gpu_ready, ng_gpu_info };
static const NGNexusGpuOps OPS_D3D10  = { ng_d3d10_init, ng_d3d10_process, ng_d3d10_shutdown, ng_d3d10_ready, ng_d3d10_info };

const NGNexusGpuOps* ng_rend_ops(NGNexusRenderizador r) {
    if (r == NG_NEXUS_RENDER_VULKAN) return &OPS_VULKAN;
    if (r == NG_NEXUS_RENDER_OPENGL) return &OPS_OPENGL;
    if (r == NG_NEXUS_RENDER_D3D10) return &OPS_D3D10;
    return NULL;
}

/* Despacho generico da rasterizacao 3D GPU (OpenGL ES, Vulkan ou D3D10). */
bool ng_gpu_raster_ativo(void) {
    if (g_ctx.renderizador == NG_NEXUS_RENDER_VULKAN) return ng_vk_raster_ativo();
    if (g_ctx.renderizador == NG_NEXUS_RENDER_OPENGL) return ng_gles_raster_ativo();
    if (g_ctx.renderizador == NG_NEXUS_RENDER_D3D10) return ng_d3d10_raster_ativo();
    return false;
}

const char* ng_gpu_raster_motivo(void) {
    if (g_ctx.renderizador == NG_NEXUS_RENDER_VULKAN) return ng_vk_raster_motivo();
    if (g_ctx.renderizador == NG_NEXUS_RENDER_OPENGL) return ng_gles_raster_motivo();
    if (g_ctx.renderizador == NG_NEXUS_RENDER_D3D10) return ng_d3d10_raster_motivo();
    return "nenhum renderizador GPU ativo";
}

bool ng_gpu_raster_malha(int malha_id, const NGNexusVertice3D* verts, size_t n_verts,
                         uintptr_t* out_vbo, size_t* out_n) {
    if (g_ctx.renderizador == NG_NEXUS_RENDER_VULKAN)
        return ng_vk_raster_malha(malha_id, verts, n_verts, out_vbo, out_n);
    if (g_ctx.renderizador == NG_NEXUS_RENDER_OPENGL)
        return ng_gles_raster_malha(malha_id, verts, n_verts, out_vbo, out_n);
    if (g_ctx.renderizador == NG_NEXUS_RENDER_D3D10)
        return ng_d3d10_raster_malha(malha_id, verts, n_verts, out_vbo, out_n);
    return false;
}

bool ng_gpu_raster_enfileirar(const NGNexusGpuRasterCmd* cmd) {
    if (g_ctx.renderizador == NG_NEXUS_RENDER_VULKAN) return ng_vk_raster_enfileirar(cmd);
    if (g_ctx.renderizador == NG_NEXUS_RENDER_OPENGL) return ng_gles_raster_enfileirar(cmd);
    if (g_ctx.renderizador == NG_NEXUS_RENDER_D3D10) return ng_d3d10_raster_enfileirar(cmd);
    return false;
}

bool ng_gpu_raster_pendente(void) {
    if (g_ctx.renderizador == NG_NEXUS_RENDER_VULKAN) return ng_vk_raster_pendente();
    if (g_ctx.renderizador == NG_NEXUS_RENDER_OPENGL) return ng_gles_raster_pendente();
    if (g_ctx.renderizador == NG_NEXUS_RENDER_D3D10) return ng_d3d10_raster_pendente();
    return false;
}

void ng_gpu_raster_limpar_fila(void) {
    if (g_ctx.renderizador == NG_NEXUS_RENDER_VULKAN) { ng_vk_raster_limpar_fila(); return; }
    if (g_ctx.renderizador == NG_NEXUS_RENDER_OPENGL) { ng_gles_raster_limpar_fila(); return; }
    if (g_ctx.renderizador == NG_NEXUS_RENDER_D3D10) { ng_d3d10_raster_limpar_fila(); return; }
}

void ng_gpu_raster_invalidar_malha(int malha_id) {
    /* Apenas o backend ativo tem cache de VBOs; chamar o outro e inofensivo
       (lista vazia), mas evitamos tocar em contexto nao inicializado. */
    if (g_ctx.renderizador == NG_NEXUS_RENDER_VULKAN)
        ng_vk_raster_invalidar_malha(malha_id);
    else if (g_ctx.renderizador == NG_NEXUS_RENDER_OPENGL)
        ng_gles_raster_invalidar_malha(malha_id);
    else if (g_ctx.renderizador == NG_NEXUS_RENDER_D3D10)
        ng_d3d10_raster_invalidar_malha(malha_id);
}

/* Drena a fila de rasterizacao 3D GPU para o framebuffer/z-buffer CPU.
   Em falha registra aviso honesto e desativa a rasterizacao GPU na sessao. */
void ng_nexus_gpu_flush_pendente(NGNexusCtx* ctx) {
    bool ok = true;
    const char* motivo = "";
    if (g_ctx.renderizador == NG_NEXUS_RENDER_VULKAN && ng_vk_raster_pendente()) {
        ok = ng_vk_raster_flush(ctx);
        motivo = ng_vk_raster_motivo();
        if (!ok) ng_vk_raster_limpar_fila();
    } else if (g_ctx.renderizador == NG_NEXUS_RENDER_OPENGL && ng_gles_raster_pendente()) {
        ok = ng_gles_raster_flush(ctx);
        motivo = ng_gles_raster_motivo();
        if (!ok) ng_gles_raster_limpar_fila();
    } else if (g_ctx.renderizador == NG_NEXUS_RENDER_D3D10 && ng_d3d10_raster_pendente()) {
        ok = ng_d3d10_raster_flush(ctx);
        motivo = ng_d3d10_raster_motivo();
        if (!ok) ng_d3d10_raster_limpar_fila();
    } else {
        return;
    }
    if (!ok && ctx) {
        ctx->aviso_gpu = true;
        ng_nexus_definir_erro_fmt(ctx,
            "Falha na rasterizacao 3D GPU (%s); usando o rasterizador CPU.", motivo);
    }
}

bool ng_nexus_abrir(void) {
    NGNexusCtx* ctx = ng_nexus_ctx();
    ng_nexus_init();
    ng_nexus_trava_lock(&ctx->trava);

    if (ctx->estado == NG_NEXUS_ESTADO_ABERTO) {
        ng_nexus_trava_unlock(&ctx->trava);
        return true;
    }
    if (ctx->estado == NG_NEXUS_ESTADO_NULO) {
        ng_nexus_definir_erro(ctx, "Configure o Nexus Core (Graphics.Configurar) antes de Abrir().");
        ng_nexus_trava_unlock(&ctx->trava);
        return false;
    }

    /* Superficie de renderizacao. */
    if (!ctx->fb || ctx->fb_l != ctx->cfg.largura || ctx->fb_a != ctx->cfg.altura) {
        ng_nexus_liberar_superficie(ctx);
        if (!ng_nexus_alocar_superficie(ctx, ctx->cfg.largura, ctx->cfg.altura)) {
            ng_nexus_definir_erro_fmt(ctx, "Falha ao alocar a superficie %dx%d.",
                                      ctx->cfg.largura, ctx->cfg.altura);
            ng_nexus_trava_unlock(&ctx->trava);
            return false;
        }
    }
    ng_nexus_render_reset(ctx);
    ctx->req_l = 0;
    ctx->req_a = 0;

    /* Env pode ter sido definido depois de Configurar(). */
    aplicar_env_renderizador(ctx, false);

    /* GPU: pedido -> renderer (Vulkan/OpenGL/D3D10) via interface ng_rend_ops.
       "auto" tenta Vulkan, depois OpenGL e por fim Direct3D 10; explicito
       Vulkan pode cair para OpenGL, e qualquer GPU sem backend/contexto cai
       para CPU (software), sempre com aviso honesto. Direct3D 10 explicito
       tenta apenas D3D10 (em Windows) e entao CPU. */
    if (ctx->renderizador == NG_NEXUS_RENDER_AUTO ||
        ctx->renderizador == NG_NEXUS_RENDER_VULKAN ||
        ctx->renderizador == NG_NEXUS_RENDER_OPENGL ||
        ctx->renderizador == NG_NEXUS_RENDER_D3D10) {
        NGNexusRenderizador pedido = ctx->renderizador;
        NGNexusRenderizador ordem[3];
        int n_ordem = 0;
        if (pedido == NG_NEXUS_RENDER_OPENGL) {
            ordem[n_ordem++] = NG_NEXUS_RENDER_OPENGL;
        } else if (pedido == NG_NEXUS_RENDER_D3D10) {
            ordem[n_ordem++] = NG_NEXUS_RENDER_D3D10;
        } else if (pedido == NG_NEXUS_RENDER_AUTO || pedido == NG_NEXUS_RENDER_VULKAN) {
            ordem[n_ordem++] = NG_NEXUS_RENDER_VULKAN;
            ordem[n_ordem++] = NG_NEXUS_RENDER_OPENGL;
            if (pedido == NG_NEXUS_RENDER_AUTO)
                ordem[n_ordem++] = NG_NEXUS_RENDER_D3D10;
        }
        bool ok = false;
        for (int i = 0; i < n_ordem && !ok; i++) {
            const NGNexusGpuOps* ops = ng_rend_ops(ordem[i]);
            if (ops && ops->iniciar(ctx->fb_l, ctx->fb_a)) {
                ctx->renderizador = ordem[i];
                ok = true;
            }
        }
        if (!ok) {
            ctx->renderizador = NG_NEXUS_RENDER_CPU;
            if (pedido != NG_NEXUS_RENDER_AUTO) {
                ctx->aviso_gpu = true;
                if (ctx->erro[0] == '\0') {
                    ng_nexus_definir_erro_fmt(ctx,
                        "Renderizador '%s' indisponivel; usando o software renderer (CPU).",
                        render_nome(pedido));
                }
            }
        } else if (pedido != NG_NEXUS_RENDER_AUTO && ctx->renderizador != pedido) {
            ctx->aviso_gpu = true;
            if (ctx->erro[0] == '\0') {
                ng_nexus_definir_erro_fmt(ctx,
                    "Renderizador '%s' indisponivel; usando '%s' (GPU).",
                    render_nome(pedido), render_nome(ctx->renderizador));
            }
        }
        if (ok && ctx->renderizador == NG_NEXUS_RENDER_OPENGL) {
            /* O contexto EGL/GLES2 pode existir so para o passe fullscreen;
               a rasterizacao 3D GPU depende dos shaders/FBO de geometria. */
            if (!ng_gles_raster_ativo()) {
                ctx->aviso_gpu = true;
                if (ctx->erro[0] == '\0') {
                    ng_nexus_definir_erro_fmt(ctx,
                        "Rasterizacao 3D GPU (OpenGL ES) indisponivel (%s); usando CPU para 3D.",
                        ng_gles_raster_motivo());
                }
            }
        } else if (ok && ctx->renderizador == NG_NEXUS_RENDER_VULKAN) {
            if (!ng_vk_raster_ativo()) {
                ctx->aviso_gpu = true;
                if (ctx->erro[0] == '\0') {
                    ng_nexus_definir_erro_fmt(ctx,
                        "Rasterizacao 3D GPU (Vulkan) indisponivel (%s); usando CPU para 3D.",
                        ng_vk_raster_motivo());
                }
            }
        } else if (ok && ctx->renderizador == NG_NEXUS_RENDER_D3D10) {
            if (!ng_d3d10_raster_ativo()) {
                ctx->aviso_gpu = true;
                if (ctx->erro[0] == '\0') {
                    ng_nexus_definir_erro_fmt(ctx,
                        "Rasterizacao 3D GPU (Direct3D 10) indisponivel (%s); usando CPU para 3D.",
                        ng_d3d10_raster_motivo());
                }
            }
        }
    }

    /* Selecao + abertura do backend, com fallback para headless. */
    char erro_backend[NG_NEXUS_ERRO_MAX] = {0};
    const NGNexusBackend* b = escolher_backend(ctx, erro_backend, sizeof(erro_backend));
    bool aberto = false;
    if (b) {
        ctx->backend_dados = NULL;
        aberto = b->abrir(ctx, erro_backend, sizeof(erro_backend));
        if (aberto) ctx->backend = b;
    }

    if (!aberto) {
        const char* motivo = erro_backend[0] ? erro_backend : "falha desconhecida";
        if (b && strcmp(b->nome, "null") != 0) {
            /* Fallback: sem janela real ainda e possivel renderizar (headless). */
            ng_nexus_definir_erro_fmt(ctx,
                "Backend '%s' indisponivel (%s); usando o backend headless 'null'.",
                b->nome, motivo);
        } else {
            ng_nexus_definir_erro_fmt(ctx, "Falha ao abrir o Nexus Core: %s", motivo);
            ng_nexus_trava_unlock(&ctx->trava);
            return false;
        }
        const NGNexusBackend* n = NULL;
        const NGNexusBackend* lista[NG_NEXUS_MAX_BACKENDS_EXT + 8];
        size_t total = ng_nexus_backends_disponiveis(lista, sizeof(lista) / sizeof(lista[0]));
        for (size_t i = 0; i < total; i++) {
            if (strcmp(lista[i]->nome, "null") == 0) { n = lista[i]; break; }
        }
        if (!n || !n->abrir(ctx, erro_backend, sizeof(erro_backend))) {
            ng_nexus_definir_erro_fmt(ctx, "Falha ao abrir o backend 'null': %s", erro_backend);
            ng_nexus_trava_unlock(&ctx->trava);
            return false;
        }
        ctx->backend = n;
    }

    ctx->estado = NG_NEXUS_ESTADO_ABERTO;
    ctx->t_abrir = agora();
    ctx->t_ultimo_quadro = ctx->t_abrir;
    ctx->t_fps_acum = 0.0;
    ctx->fps_janela = 0;
    ctx->fps = 0.0;
    ctx->quadro = 0;
    ctx->fechamento_solicitado = false;
    ng_nexus_evento_limpar();

    ng_nexus_trava_unlock(&ctx->trava);
    return true;
}

bool ng_nexus_aberto(void) {
    return g_ctx.estado == NG_NEXUS_ESTADO_ABERTO;
}

bool ng_nexus_fechar(void) {
    NGNexusCtx* ctx = ng_nexus_ctx();
    ng_nexus_trava_lock(&ctx->trava);
    bool ok = true;
    if (ctx->estado == NG_NEXUS_ESTADO_ABERTO) {
        ng_nexus_encerrar_interno(ctx);
        ctx->estado = NG_NEXUS_ESTADO_FECHADO;
    }
    ng_nexus_trava_unlock(&ctx->trava);
    return ok;
}

/* Encerra backend + recursos de sessao (mantem o contexto alocado). */
static void ng_nexus_encerrar_interno(NGNexusCtx* ctx) {
    ng_nexus_gpu_flush_pendente(ctx);
    ng_vk_shutdown();           /* libera contexto Vulkan (se criado) */
    ng_gpu_shutdown();          /* libera contexto OpenGL ES (se criado) */
    ng_d3d10_shutdown();        /* libera dispositivo Direct3D 10 (se criado) */
    if (ctx->backend) {
        if (ctx->backend->fechar) ctx->backend->fechar(ctx);
        /* O backend libera o proprio estado em backend_dados. */
    }
    ctx->backend = NULL;
    ctx->backend_dados = NULL;
    ng_nexus_fila_limpar(ctx);
    ctx->fechamento_solicitado = false;
    for (int i = 0; i < NG_NEXUS_MAX_TECLAS; i++) ctx->teclas[i] = false;
    ctx->mouse_esq = ctx->mouse_meio = ctx->mouse_dir = false;
    ctx->roda = 0;
}

void ng_nexus_shutdown(void) {
    if (!g_ctx.inicializado && !g_ctx.fb && g_ctx.backend == NULL) return;
    NGNexusCtx* ctx = ng_nexus_ctx();
    ng_nexus_trava_lock(&ctx->trava);
    if (ctx->estado == NG_NEXUS_ESTADO_ABERTO) {
        ng_nexus_encerrar_interno(ctx);
        ctx->estado = NG_NEXUS_ESTADO_FECHADO;
    }
    ng_vk_shutdown();
    ng_gpu_shutdown();
    ng_d3d10_shutdown();
    /* Texturas e superficie: liberados de verdade (maior custo de memoria). */
    for (int i = 0; i < ctx->texturas_cap; i++) {
        free(ctx->texturas[i].pixels);
        ctx->texturas[i].pixels = NULL;
        ctx->texturas[i].id = 0;
        ctx->texturas[i].largura = ctx->texturas[i].altura = 0;
    }
    free(ctx->texturas);
    ctx->texturas = NULL;
    ctx->texturas_cap = 0;
    ctx->texturas_uso = 0;
    ng_nexus_3d_liberar(ctx);          /* malhas 3D + zbuf */
    ng_nexus_liberar_superficie(ctx);
    ctx->estado = NG_NEXUS_ESTADO_NULO;
    ctx->inicializado = false;
    ng_nexus_trava_unlock(&ctx->trava);
    /* A mutex e mantida: destrui-la aqui poderia correr contra uma thread
       remanescente do processo; o sistema operacional a reembe ao sair. */
}

NGNexusEstado ng_nexus_estado(void) {
    return g_ctx.estado;
}

const char* ng_nexus_ultimo_erro(void) {
    return g_ctx.erro;
}

const char* ng_nexus_versao(void) {
    return NG_NEXUS_VERSAO;
}

const char* ng_nexus_backend_atual(void) {
    return g_ctx.backend ? g_ctx.backend->nome : "nenhum";
}

const char* ng_nexus_renderizador_atual(void) {
    if (!g_ctx.inicializado) return "cpu";
    if (g_ctx.renderizador == NG_NEXUS_RENDER_VULKAN) return "vulkan";
    if (g_ctx.renderizador == NG_NEXUS_RENDER_OPENGL) return "opengl";
    if (g_ctx.renderizador == NG_NEXUS_RENDER_D3D10) return "d3d10";
    return "cpu";
}

const char* ng_nexus_gpu_info(void) {
    const NGNexusGpuOps* ops = ng_rend_ops(g_ctx.renderizador);
    return (ops && ops->pronto()) ? ops->info() : "";
}

const char* ng_nexus_status(void) {
    NGNexusCtx* ctx = &g_ctx;
    static const char* estados[] = {"nao inicializado", "configurado", "aberto", "fechado"};
    const char* est = (int)ctx->estado >= 0 && (int)ctx->estado <= 3 ? estados[(int)ctx->estado]
                                                                    : "?";
    snprintf(ctx->status, sizeof(ctx->status),
             "Nexus Core %s | estado: %s | backend: %s | renderizador: %s | %dx%d | quadro: %llu | fps: %.1f%s",
             NG_NEXUS_VERSAO, est, ctx->backend ? ctx->backend->nome : "nenhum",
             ng_nexus_renderizador_atual(), ctx->fb_l, ctx->fb_a,
             (unsigned long long)ctx->quadro, ctx->fps,
             ctx->aviso_gpu ? " | aviso: gpu->cpu" : "");
    return ctx->status;
}

bool ng_nexus_titulo(const char* titulo) {
    if (!titulo) return false;
    NGNexusCtx* ctx = ng_nexus_ctx();
    ng_nexus_trava_lock(&ctx->trava);
    snprintf(ctx->titulo, sizeof(ctx->titulo), "%s", titulo);
    if (ctx->backend && ctx->backend->titulo) ctx->backend->titulo(ctx, ctx->titulo);
    ng_nexus_trava_unlock(&ctx->trava);
    return true;
}

const char* ng_nexus_titulo_atual(void) {
    return g_ctx.titulo[0] ? g_ctx.titulo : "NG";
}

bool ng_nexus_dimensoes(int* largura, int* altura) {
    if (largura) *largura = g_ctx.fb_l;
    if (altura) *altura = g_ctx.fb_a;
    return g_ctx.fb != NULL;
}

/* ------------------------------------------------------------------ */
/* Superficie                                                          */
/* ------------------------------------------------------------------ */

bool ng_nexus_alocar_superficie(NGNexusCtx* ctx, int l, int a) {
    if (l < NG_NEXUS_DIM_MIN || a < NG_NEXUS_DIM_MIN) return false;
    uint32_t* px = (uint32_t*)calloc((size_t)l * (size_t)a, sizeof(uint32_t));
    if (!px) return false;
    ctx->fb = px;
    ctx->fb_l = l;
    ctx->fb_a = a;
    ctx->clip_x = 0;
    ctx->clip_y = 0;
    ctx->clip_l = l;
    ctx->clip_a = a;
    /* buffer de profundidade 3D acompanha a superficie */
    ng_nexus_3d_alocar_zbuf(ctx, l, a);
    return true;
}

void ng_nexus_liberar_superficie(NGNexusCtx* ctx) {
    free(ctx->fb);
    ctx->fb = NULL;
    ctx->fb_l = 0;
    ctx->fb_a = 0;
    ng_nexus_3d_liberar_zbuf(ctx);
}

void ng_nexus_aplicar_redimensionamento(NGNexusCtx* ctx) {
    int l = ctx->req_l, a = ctx->req_a;
    ctx->req_l = 0;
    ctx->req_a = 0;
    if (l < NG_NEXUS_DIM_MIN || a < NG_NEXUS_DIM_MIN) return;
    if (l == ctx->fb_l && a == ctx->fb_a) return;
    ng_nexus_gpu_flush_pendente(ctx);

    uint32_t* novo_fb = (uint32_t*)calloc((size_t)l * (size_t)a, sizeof(uint32_t));
    float* novo_zb = (float*)malloc((size_t)l * (size_t)a * sizeof(float));
    if (!novo_fb || !novo_zb) {
        free(novo_fb);
        free(novo_zb);
        return;   /* mantem a superficie anterior */
    }
    free(ctx->fb);
    free(ctx->zbuf);
    ctx->fb = novo_fb;
    ctx->fb_l = l;
    ctx->fb_a = a;
    ctx->zbuf = novo_zb;
    ctx->zbuf_l = l;
    ctx->zbuf_a = a;
    ng_nexus_3d_limpar_profundidade_ctx(ctx);
    ctx->clip_x = 0;
    ctx->clip_y = 0;
    ctx->clip_l = l;
    ctx->clip_a = a;
    if (ctx->proj3d_auto)
        ng_nexus_projecao3d(ctx->proj3d_fov, 0.0f, ctx->perto3d, ctx->proj3d_longe);
}

/* ------------------------------------------------------------------ */
/* Loop de quadros e tempo                                             */
/* ------------------------------------------------------------------ */

bool ng_nexus_dormir(int ms) {
    if (ms <= 0) return true;
    struct timespec req = {ms / 1000, (long)(ms % 1000) * 1000000L};
    struct timespec rem;
    while (nanosleep(&req, &rem) != 0) {
        req = rem;
        if (req.tv_sec == 0 && req.tv_nsec == 0) break;
    }
    return true;
}

bool ng_nexus_atualizar(void) {
    NGNexusCtx* ctx = ng_nexus_ctx();
    ng_nexus_trava_lock(&ctx->trava);

    if (ctx->estado != NG_NEXUS_ESTADO_ABERTO || !ctx->backend) {
        ng_nexus_trava_unlock(&ctx->trava);
        return false;
    }

    /* 0. Drena desenhos 3D GPU acumulados neste quadro (cor+depth -> CPU). */
    ng_nexus_gpu_flush_pendente(ctx);

    /* 0a. Redimensionamento pedido pelo backend (superficie/zbuf/clip/projecao). */
    ng_nexus_aplicar_redimensionamento(ctx);

    /* 0b. Z-buffer limpo a cada quadro (o desenho do proximo quadro comeca limpo). */
    ng_nexus_3d_limpar_profundidade_ctx(ctx);

    /* 0. Sombras (editor 3D / WorldEnvironment): renderiza mapas de profundidade */
    ng_nexus_sombra_frame(ctx);

    /* 0. GPU: processa o frame no renderer ativo (render-to-texture +
       readback, com resize/recreate interno por tamanho) antes de apresentar. */
    {
        const NGNexusGpuOps* gops = ng_rend_ops(ctx->renderizador);
        if (gops && gops->pronto() && ctx->fb && ctx->fb_l > 0 && ctx->fb_a > 0)
            gops->processar(ctx->fb, ctx->fb_l, ctx->fb_a, ctx->fb);
    }

    /* 1. Apresenta a superficie na janela (no-op no backend headless). */
    if (ctx->backend->presentar) ctx->backend->presentar(ctx);

    /* 2. Coleta eventos do sistema para a fila (nulo: somente injecao manual). */
    if (ctx->backend->pump) ctx->backend->pump(ctx);

    ctx->quadro++;

    /* 3. Tempo/FPS (media movida sobre 30 quadros). */
    double t = agora();
    double dt = t - ctx->t_ultimo_quadro;
    ctx->t_ultimo_quadro = t;
    if (dt > 0.0 && dt < 1.0) {
        ctx->t_fps_acum += dt;
        ctx->fps_janela++;
        if (ctx->fps_janela >= 30) {
            ctx->fps = ctx->fps_janela / ctx->t_fps_acum;
            ctx->t_fps_acum = 0.0;
            ctx->fps_janela = 0;
        }
    }

    /* 4. Encerramento automatico (modo headless/CI). */
    if (ctx->max_quadros > 0 && (int)ctx->quadro >= ctx->max_quadros) {
        ctx->fechamento_solicitado = true;
    }
    if (ctx->fechamento_solicitado) {
        ng_nexus_encerrar_interno(ctx);
        ctx->estado = NG_NEXUS_ESTADO_FECHADO;
        ng_nexus_trava_unlock(&ctx->trava);
        return false;
    }

    /* 5. Limite de FPS (dorme fora da trava para nao travar o backend). */
    int alvo = ctx->fps_alvo;
    double restante = 0.0;
    if (alvo > 0) {
        double por_quadro = 1.0 / (double)alvo;
        restante = por_quadro - dt;
    }
    ng_nexus_trava_unlock(&ctx->trava);

    if (restante > 0.0) {
        int ms = (int)(restante * 1000.0);
        if (ms > 0) ng_nexus_dormir(ms);
    }
    return ng_nexus_aberto();
}

double ng_nexus_tempo(void) {
    if (g_ctx.estado != NG_NEXUS_ESTADO_ABERTO && g_ctx.quadro == 0) return 0.0;
    return agora() - g_ctx.t_abrir;
}

double ng_nexus_fps(void) {
    return g_ctx.fps;
}

uint64_t ng_nexus_quadro(void) {
    return g_ctx.quadro;
}

bool ng_nexus_limitar_fps(int fps) {
    NGNexusCtx* ctx = ng_nexus_ctx();
    ng_nexus_trava_lock(&ctx->trava);
    ctx->fps_alvo = fps > 0 ? fps : 0;
    ng_nexus_trava_unlock(&ctx->trava);
    return true;
}

bool ng_nexus_solicitar_fechamento(void) {
    NGNexusCtx* ctx = ng_nexus_ctx();
    ng_nexus_trava_lock(&ctx->trava);
    ctx->fechamento_solicitado = true;
    NGNexusEvento ev;
    memset(&ev, 0, sizeof(ev));
    ev.tipo = NG_NEXUS_EVT_FECHAR;
    ng_nexus_fila_push(ctx, &ev);
    ng_nexus_trava_unlock(&ctx->trava);
    return true;
}

/* ------------------------------------------------------------------ */
/* Cores                                                               */
/* ------------------------------------------------------------------ */

typedef struct {
    const char* nome;
    NGNexusCor cor;
} NGNexusCorNome;

/* Nomes em portugues (e ingles) usados pela API NG. */
static const NGNexusCorNome g_cores[] = {
    {"preto",        {0,   0,   0,   255}},
    {"branco",       {255, 255, 255, 255}},
    {"vermelho",     {220, 50,  47,  255}},
    {"verde",        {0,   179, 60,  255}},
    {"azul",         {38,  114, 214, 255}},
    {"amarelo",      {230, 190, 0,   255}},
    {"laranja",      {245, 130, 30,  255}},
    {"roxo",         {148, 90,  200, 255}},
    {"rosa",         {240, 120, 170, 255}},
    {"magenta",      {220, 40,  180, 255}},
    {"ciano",        {0,   200, 220, 255}},
    {"cinza",        {128, 128, 128, 255}},
    {"cinzaclaro",   {190, 190, 190, 255}},
    {"cinzaescuro",  {70,  70,  70,  255}},
    {"marrom",       {140, 90,  50,  255}},
    {"azulclaro",    {100, 180, 255, 255}},
    {"azulescuro",   {20,  50,  120, 255}},
    {"verdeclaro",   {120, 220, 120, 255}},
    {"verdescuro",   {20,  90,  40,  255}},
    {"transparente", {0,   0,   0,   0}},
    /* ingles (tolerado) */
    {"black",        {0,   0,   0,   255}},
    {"white",        {255, 255, 255, 255}},
    {"red",          {220, 50,  47,  255}},
    {"green",        {0,   179, 60,  255}},
    {"blue",         {38,  114, 214, 255}},
    {"yellow",       {230, 190, 0,   255}},
    {"gray",         {128, 128, 128, 255}},
    {"grey",         {128, 128, 128, 255}},
    {NULL,           {0,   0,   0,   0}}
};

const char* ng_nexus_cores_conhecidas(void) {
    return "preto branco vermelho verde azul amarelo laranja roxo rosa magenta ciano "
           "cinza cinzaclaro cinzaescuro marrom azulclaro azulescuro verdeclaro verdescuro "
           "transparente (#rrggbb, #rgb ou numero 0xRRGGBB tambem sao aceitos)";
}

static int hex_digito(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

bool ng_nexus_cor_parse(const char* texto, NGNexusCor* out) {
    if (!texto || !out) return false;
    char buf[64];
    snprintf(buf, sizeof(buf), "%s", texto);
    for (char* p = buf; *p; p++) {
        if (*p >= 'A' && *p <= 'Z') *p = (char)(*p - 'A' + 'a');
    }

    for (int i = 0; g_cores[i].nome; i++) {
        if (strcmp(g_cores[i].nome, buf) == 0) {
            *out = g_cores[i].cor;
            return true;
        }
    }

    const char* p = buf;
    if (p[0] == '#') p++;
    else if (p[0] == '0' && (p[1] == 'x' || p[1] == 'X')) p += 2;

    size_t n = strlen(p);
    if (n == 3) {
        int r = hex_digito(p[0]), g = hex_digito(p[1]), b = hex_digito(p[2]);
        if (r < 0 || g < 0 || b < 0) return false;
        out->r = (uint8_t)(r * 17);
        out->g = (uint8_t)(g * 17);
        out->b = (uint8_t)(b * 17);
        out->a = 255;
        return true;
    }
    if (n == 6 || n == 8) {
        long v = 0;
        for (size_t i = 0; i < n; i++) {
            int d = hex_digito(p[i]);
            if (d < 0) return false;
            v = (v << 4) | d;
        }
        if (n == 6) {
            out->r = (uint8_t)((v >> 16) & 0xFF);
            out->g = (uint8_t)((v >> 8) & 0xFF);
            out->b = (uint8_t)(v & 0xFF);
            out->a = 255;
        } else {
            out->a = (uint8_t)((v >> 24) & 0xFF);
            out->r = (uint8_t)((v >> 16) & 0xFF);
            out->g = (uint8_t)((v >> 8) & 0xFF);
            out->b = (uint8_t)(v & 0xFF);
        }
        return true;
    }
    return false;
}

bool ng_nexus_cor_rgb(int r, int g, int b, int a, NGNexusCor* out) {
    if (!out) return false;
    if (r < 0 || r > 255 || g < 0 || g > 255 || b < 0 || b > 255 ||
        a < 0 || a > 255) {
        return false;
    }
    out->r = (uint8_t)r;
    out->g = (uint8_t)g;
    out->b = (uint8_t)b;
    out->a = (uint8_t)a;
    return true;
}

NGNexusPixel ng_nexus_pixel_pack(NGNexusCor c) {
    return ((uint32_t)c.a << 24) | ((uint32_t)c.r << 16) |
           ((uint32_t)c.g << 8) | (uint32_t)c.b;
}

NGNexusCor ng_nexus_pixel_unpack(NGNexusPixel p) {
    NGNexusCor c;
    c.a = (uint8_t)((p >> 24) & 0xFF);
    c.r = (uint8_t)((p >> 16) & 0xFF);
    c.g = (uint8_t)((p >> 8) & 0xFF);
    c.b = (uint8_t)(p & 0xFF);
    return c;
}

NGNexusPixel* ng_nexus_framebuffer(int* largura, int* altura) {
    NGNexusCtx* ctx = ng_nexus_ctx();
    ng_nexus_trava_lock(&ctx->trava);
    ng_nexus_gpu_flush_pendente(ctx);
    if (largura) *largura = g_ctx.fb_l;
    if (altura) *altura = g_ctx.fb_a;
    NGNexusPixel* fb = g_ctx.fb;
    ng_nexus_trava_unlock(&ctx->trava);
    return fb;
}

bool ng_nexus_salvar_frame(const char* caminho) {
    NGNexusCtx* ctx = ng_nexus_ctx();
    ng_nexus_trava_lock(&ctx->trava);
    ng_nexus_gpu_flush_pendente(ctx);
    if (!ctx->fb) {
        ng_nexus_definir_erro(ctx, "Nao ha superficie de renderizacao (chame Abrir()).");
        ng_nexus_trava_unlock(&ctx->trava);
        return false;
    }
    bool ok = ng_nexus_img_salvar(caminho, ctx->fb, ctx->fb_l, ctx->fb_a,
                                  ctx->erro, sizeof(ctx->erro));
    ng_nexus_trava_unlock(&ctx->trava);
    return ok;
}

/* ------------------------------------------------------------------ */
/* Viewport e camera                                                   */
/* ------------------------------------------------------------------ */

bool ng_nexus_viewport(int x, int y, int l, int a) {
    NGNexusCtx* ctx = ng_nexus_ctx();
    if (l <= 0 || a <= 0) return false;
    ng_nexus_trava_lock(&ctx->trava);
    ctx->clip_x = x;
    ctx->clip_y = y;
    ctx->clip_l = l;
    ctx->clip_a = a;
    ng_nexus_trava_unlock(&ctx->trava);
    return true;
}

bool ng_nexus_viewport_resetar(void) {
    NGNexusCtx* ctx = ng_nexus_ctx();
    ng_nexus_trava_lock(&ctx->trava);
    ctx->clip_x = 0;
    ctx->clip_y = 0;
    ctx->clip_l = ctx->fb_l;
    ctx->clip_a = ctx->fb_a;
    ng_nexus_trava_unlock(&ctx->trava);
    return true;
}

bool ng_nexus_camera(float x, float y, float zoom) {
    if (zoom <= 0.0f || zoom > 64.0f) return false;
    NGNexusCtx* ctx = ng_nexus_ctx();
    ng_nexus_trava_lock(&ctx->trava);
    ctx->cam_x = x;
    ctx->cam_y = y;
    ctx->cam_zoom = zoom;
    ng_nexus_trava_unlock(&ctx->trava);
    return true;
}

bool ng_nexus_camera_resetar(void) {
    NGNexusCtx* ctx = ng_nexus_ctx();
    ng_nexus_trava_lock(&ctx->trava);
    ctx->cam_x = 0.0f;
    ctx->cam_y = 0.0f;
    ctx->cam_zoom = 1.0f;
    ng_nexus_trava_unlock(&ctx->trava);
    return true;
}

bool ng_nexus_estado_salvar(void) {
    NGNexusCtx* ctx = ng_nexus_ctx();
    ng_nexus_trava_lock(&ctx->trava);
    if (ctx->estado_pilha_n >= NG_NEXUS_ESTADO_PILHA) {
        ng_nexus_trava_unlock(&ctx->trava);
        return false;
    }
    NGNexusEstadoSalvo* e = &ctx->estado_pilha[ctx->estado_pilha_n++];
    e->clip_x = ctx->clip_x; e->clip_y = ctx->clip_y;
    e->clip_l = ctx->clip_l; e->clip_a = ctx->clip_a;
    e->cam_x = ctx->cam_x; e->cam_y = ctx->cam_y; e->cam_zoom = ctx->cam_zoom;
    e->modo3d = ctx->modo3d; e->culling3d = ctx->culling3d;
    e->proj3d = ctx->proj3d; e->view3d = ctx->view3d;
    e->cam_eye3d = ctx->cam_eye3d; e->perto3d = ctx->perto3d;
    e->proj3d_auto = ctx->proj3d_auto;
    e->proj3d_fov = ctx->proj3d_fov; e->proj3d_longe = ctx->proj3d_longe;
    ng_nexus_trava_unlock(&ctx->trava);
    return true;
}

bool ng_nexus_estado_restaurar(void) {
    NGNexusCtx* ctx = ng_nexus_ctx();
    ng_nexus_trava_lock(&ctx->trava);
    if (ctx->estado_pilha_n <= 0) {
        ng_nexus_trava_unlock(&ctx->trava);
        return false;
    }
    NGNexusEstadoSalvo* e = &ctx->estado_pilha[--ctx->estado_pilha_n];
    ctx->clip_x = e->clip_x; ctx->clip_y = e->clip_y;
    ctx->clip_l = e->clip_l; ctx->clip_a = e->clip_a;
    ctx->cam_x = e->cam_x; ctx->cam_y = e->cam_y; ctx->cam_zoom = e->cam_zoom;
    ctx->modo3d = e->modo3d; ctx->culling3d = e->culling3d;
    ctx->proj3d = e->proj3d; ctx->view3d = e->view3d;
    ctx->cam_eye3d = e->cam_eye3d; ctx->perto3d = e->perto3d;
    ctx->proj3d_auto = e->proj3d_auto;
    ctx->proj3d_fov = e->proj3d_fov; ctx->proj3d_longe = e->proj3d_longe;
    ng_nexus_trava_unlock(&ctx->trava);
    return true;
}

/* Wrappers publicos das primitivas (aplicam camera + recorte no renderizador). */

void ng_nexus_limpar(NGNexusCor cor) {
    NGNexusCtx* ctx = ng_nexus_ctx();
    if (!ctx->fb) return;
    ng_nexus_trava_lock(&ctx->trava);
    ng_nexus_gpu_flush_pendente(ctx);
    ng_nexus_render_limpar(ctx, cor);
    ng_nexus_3d_limpar_profundidade_ctx(ctx);  /* clear de cor+depth (no-op sem zbuf) */
    ng_nexus_trava_unlock(&ctx->trava);
}

void ng_nexus_pixel(int x, int y, NGNexusCor cor) {
    NGNexusCtx* ctx = ng_nexus_ctx();
    if (!ctx->fb) return;
    ng_nexus_trava_lock(&ctx->trava);
    ng_nexus_gpu_flush_pendente(ctx);
    ng_nexus_render_pixel(ctx, x, y, cor);
    ng_nexus_trava_unlock(&ctx->trava);
}

void ng_nexus_linha(int x1, int y1, int x2, int y2, NGNexusCor cor) {
    NGNexusCtx* ctx = ng_nexus_ctx();
    if (!ctx->fb) return;
    ng_nexus_trava_lock(&ctx->trava);
    ng_nexus_gpu_flush_pendente(ctx);
    ng_nexus_render_linha(ctx, x1, y1, x2, y2, cor);
    ng_nexus_trava_unlock(&ctx->trava);
}

void ng_nexus_retangulo(int x, int y, int l, int a, NGNexusCor cor, bool preenchido) {
    NGNexusCtx* ctx = ng_nexus_ctx();
    if (!ctx->fb) return;
    ng_nexus_trava_lock(&ctx->trava);
    ng_nexus_gpu_flush_pendente(ctx);
    ng_nexus_render_retangulo(ctx, x, y, l, a, cor, preenchido);
    ng_nexus_trava_unlock(&ctx->trava);
}

void ng_nexus_circulo(int cx, int cy, int raio, NGNexusCor cor, bool preenchido) {
    NGNexusCtx* ctx = ng_nexus_ctx();
    if (!ctx->fb) return;
    ng_nexus_trava_lock(&ctx->trava);
    ng_nexus_gpu_flush_pendente(ctx);
    ng_nexus_render_circulo(ctx, cx, cy, raio, cor, preenchido);
    ng_nexus_trava_unlock(&ctx->trava);
}

void ng_nexus_triangulo(int x1, int y1, int x2, int y2, int x3, int y3,
                        NGNexusCor cor, bool preenchido) {
    NGNexusCtx* ctx = ng_nexus_ctx();
    if (!ctx->fb) return;
    ng_nexus_trava_lock(&ctx->trava);
    ng_nexus_gpu_flush_pendente(ctx);
    ng_nexus_render_triangulo(ctx, x1, y1, x2, y2, x3, y3, cor, preenchido);
    ng_nexus_trava_unlock(&ctx->trava);
}

void ng_nexus_texto(int x, int y, const char* texto, NGNexusCor cor, int escala) {
    NGNexusCtx* ctx = ng_nexus_ctx();
    if (!ctx->fb || !texto) return;
    ng_nexus_trava_lock(&ctx->trava);
    ng_nexus_gpu_flush_pendente(ctx);
    ng_nexus_render_texto(ctx, x, y, texto, cor, escala);
    ng_nexus_trava_unlock(&ctx->trava);
}
