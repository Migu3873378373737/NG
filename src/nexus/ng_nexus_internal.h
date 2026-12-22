#ifndef NG_NEXUS_INTERNAL_H
#define NG_NEXUS_INTERNAL_H

/*
 * ng_nexus_internal.h — estado compartilhado do Nexus Core entre os modulos
 * internos (nucleo, renderizador, texturas, eventos, backends).
 * Nao e instalado em include/: faz parte da implementacao.
 */

#include "ng_nexus.h"

#include <pthread.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#ifdef _WIN32
#include "../compat/windows/pthread.h"
#endif

#define NG_NEXUS_FILA_EVENTOS 512
#define NG_NEXUS_MAX_TEXTURAS 4096
#define NG_NEXUS_TITULO_MAX 128
#define NG_NEXUS_ERRO_MAX 256
#define NG_NEXUS_MAX_TECLAS 512
#define NG_NEXUS_MAX_BACKENDS_EXT 32
#define NG_NEXUS_MAX_SOMBRA_DESENHOS 64

typedef struct NGNexusTextura {
    int id;                 /* 0 = slot livre */
    int largura, altura;
    uint32_t* pixels;       /* NULL quando livre */
} NGNexusTextura;

/* Trava reentrante (recursiva) do contexto. Implementacao:
   - POSIX: pthread_mutex_t com atributo recursivo;
   - Windows: CRITICAL_SECTION + dono/depth (thread-local). */
typedef struct NGNexusMutex NGNexusMutex;
typedef struct NGNexusMutex {
#ifdef _WIN32
    CRITICAL_SECTION cs;
    void* owner;
    unsigned long depth;
#else
    pthread_mutex_t m;
#endif
} NGNexusMutex;

void ng_nexus_mutex_init(NGNexusMutex* m);
void ng_nexus_trava_lock(NGNexusMutex* m);
void ng_nexus_trava_unlock(NGNexusMutex* m);
void ng_nexus_mutex_destroy(NGNexusMutex* m);

typedef struct NGNexusCtx NGNexusCtx;

/* Luz local do rasterizador 3D (ponto ou spot). */
typedef struct {
    int tipo;                 /* 0 = ponto, 1 = spot */
    NGNexusVec3 pos;
    NGNexusVec3 dir;          /* spot: direcao para onde aponta (normalizada) */
    NGNexusCor cor;
    float intensidade;
    float alcance;
    float cos_interno;        /* spot: cosseno do cone interno */
    float cos_externo;        /* spot: cosseno do cone externo */
} NGNexusLuzLocal;

/* Mapa de sombra (depth buffer por luz). */
typedef struct {
    float* depth;             /* w*h floats (ndc/depth linear); NULL = livre */
    int l, a;                 /* largura x altura em pixels */
    int valido;               /* 1 = profundidade preenchida e em uso */
} NGNexusSombraMapa;

/* Configuracao de uma luz para sombras (camera do mapa). */
typedef struct {
    NGNexusVec3 eye;          /* posicao da camera do mapa */
    NGNexusVec3 center;       /* alvo do mapa */
    float hw, hh;             /* half-extent do mapa (camera ortografica) */
    NGNexusMat4 view;         /* view (look_at) */
    NGNexusMat4 proj;         /* projecao (ortografica) */
    NGNexusSombraMapa mapa;  /* depth buffer do mapa */
} NGNexusSombraLuz;

/* Material de superficie (estilo Blender/Principled BSDF) adaptado ao
   rasterizador por software: os campos alimentam Lambert + Blinn-Phong,
   emissao, sheen/clearcoat aproximados e transparencia por alpha.
   Campos com prefixo '_' sao derivados (recalculados em material_derivar). */
typedef struct {
    bool ativo;
    char tipo[32];
    NGNexusCor cor;         /* cor base (Base Color) */
    float metalico;         /* Metallic 0..1 */
    float rugosidade;       /* Roughness 0..1 */
    float ior;              /* Indice de refracao 1..3 */
    float alfa;             /* Alpha 0..1 */
    float transmissao;      /* Transmission 0..1 */
    float emissao;          /* Emission Strength */
    NGNexusCor emissao_cor;  /* Emission Color */
    float subsuperficie;    /* Subsurface 0..1 */
    float sheen;            /* Sheen 0..1 */
    float clearcoat;        /* Clearcoat 0..1 */
    float especular;        /* Specular 0..1 */
    /* Derivados */
    float _alfa_ef;
    float _shininess;
    float _spec_k;
    float _spec_r, _spec_g, _spec_b;
    float _emis_r, _emis_g, _emis_b;
    float _rim;
    float _difusa;
} NGNexusMaterial;

/* Snapshot de estado de quadro (push/pop para UI e passadas). */
typedef struct {
    int clip_x, clip_y, clip_l, clip_a;
    float cam_x, cam_y, cam_zoom;
    bool modo3d, culling3d;
    NGNexusMat4 proj3d, view3d;
    NGNexusVec3 cam_eye3d;
    float perto3d;
    bool proj3d_auto;
    float proj3d_fov, proj3d_longe;
} NGNexusEstadoSalvo;
#define NG_NEXUS_ESTADO_PILHA 8

/* Desenho 3D pendente (para render do mapa de sombra). */
typedef struct {
    int malha;
    NGNexusMat4 modelo;
} NGNexusDesenhoSombra;
/* NGNexusBackend agora e publico (ng_nexus.h) — bibliotecas padrao externas
   podem registrar backends (Vulkan...) com ng_nexus_backend_registrar. */

struct NGNexusCtx {
    NGNexusMutex trava;                /* recursiva: API publica e reentrante */
    bool inicializado;
    bool registrado_atexit;

    NGNexusEstado estado;
    NGNexusConfig cfg;
    char titulo[NG_NEXUS_TITULO_MAX];

    const NGNexusBackend* backend;      /* backend ativo */
    void* backend_dados;                /* estado por instancia (do proprio backend) */
    NGNexusRenderizador renderizador;   /* escolhido apos deteccao ("vulkan" -> "cpu") */
    bool aviso_gpu;                     /* pedido de GPU caiu para CPU */

    /* Superficie de renderizacao (CPU). */
    uint32_t* fb;
    int fb_l, fb_a;

    /* Recorte e camera. */
    int clip_x, clip_y, clip_l, clip_a;
    float cam_x, cam_y, cam_zoom;

    /* Pedido de redimensionamento vindo do backend (0 = nenhum). */
    int req_l, req_a;

    /* Pilha de estado (clip/camera/3D) para UI e passadas. */
    NGNexusEstadoSalvo estado_pilha[NG_NEXUS_ESTADO_PILHA];
    int estado_pilha_n;

    /* ---- Base 3D ---- */
    bool modo3d;
    NGNexusMat4 proj3d;                /* projecao (perspectiva/orto) */
    NGNexusMat4 view3d;                /* view (camera) */
    NGNexusVec3 cam_eye3d;             /* posicao da camera em espaco de mundo */
    float perto3d;                     /* plano perto (clip near) */
    bool proj3d_auto;                  /* aspecto acompanha a superficie */
    float proj3d_fov, proj3d_longe;     /* parametros para recompor a auto */
    NGNexusVec3 luz_dir;               /* direcao da luz direcional (mundo) */
    bool sombra3d;                     /* sombra simples no chao (Y=0) */
    NGNexusCor luz_cor;
    float luz_intensidade;            /* intensidade do sol (direcional), 0..~8 */
    NGNexusCor ambiente3d;
    float ambiente_intensidade;       /* intensidade ambiental global, 0..~8 */
    NGNexusLuzLocal luzes[NG_NEXUS_MAX_LUZES]; /* luzes locais (ponto/spot) */
    int n_luzes;
    bool culling3d;
    float* zbuf;                       /* buffer de profundidade (fb_l*fb_a) */
    int zbuf_l, zbuf_a;
    struct NGNexusMalha3D* malhas;     /* pool de malhas */
    int malhas_cap;
    int malhas_uso;

    /* ---- Material 3D (estado ativo, estilo Blender/Principled) ---- */
    NGNexusMaterial mat;

    /* ---- Editor 3D: sombras por mapa (shadow mapping) + gizmo ---- */
    NGNexusSombraLuz sombra_sol;       /* mapa/luz solar */
    NGNexusSombraLuz sombra_luz[NG_NEXUS_MAX_LUZES]; /* mapas das luzes locais */
    int sombra_n_desenhos;             /* desenhos registrados (render do mapa) */
    NGNexusDesenhoSombra sombra_desenhos[NG_NEXUS_MAX_SOMBRA_DESENHOS];
    int gizmo_modo;                    /* 0=none 1=move 2=rotate 3=scale */
    NGNexusVec3 gizmo_piv;
    float gizmo_tamanho;
    NGNexusCor gizmo_cor;

    /* Entrada. */
    NGNexusEvento fila[NG_NEXUS_FILA_EVENTOS];
    int fila_head, fila_count;
    bool teclas[NG_NEXUS_MAX_TECLAS];
    int mouse_x, mouse_y;
    bool mouse_esq, mouse_meio, mouse_dir;
    int roda;                          /* acumulado da roda do mouse */
    bool fechamento_solicitado;

    /* Recursos. */
    NGNexusTextura* texturas;
    int texturas_cap;
    int texturas_uso;

    /* Loop/tempo. */
    double t_abrir;
    double t_ultimo_quadro;
    double t_fps_acum;
    int fps_janela;
    double fps;
    uint64_t quadro;
    int fps_alvo;
    int max_quadros;

    char erro[NG_NEXUS_ERRO_MAX];
    char status[512];
};

/* Contexto unico do subsistema (NULL antes de ng_nexus_init). */
NGNexusCtx* ng_nexus_ctx(void);

/* Caminhos internos: assumem a trava do contexto ja tomada. */
void ng_nexus_definir_erro(NGNexusCtx* ctx, const char* msg);
void ng_nexus_definir_erro_fmt(NGNexusCtx* ctx, const char* fmt, ...);

/* Nucleo: reserva/realoca a superficie de renderizacao. */
bool ng_nexus_alocar_superficie(NGNexusCtx* ctx, int l, int a);
void ng_nexus_liberar_superficie(NGNexusCtx* ctx);
/* Aplica um pedido de redimensionamento do backend (superficie/zbuf/clip/projecao). */
void ng_nexus_aplicar_redimensionamento(NGNexusCtx* ctx);
/* Push/pop do estado de quadro (recorte, camera 2D, modo 3D e projecao/camera 3D). */
bool ng_nexus_estado_salvar(void);
bool ng_nexus_estado_restaurar(void);

/* Renderizador (CPU). */
void ng_nexus_render_reset(NGNexusCtx* ctx);          /* clip total + camera padrao */
void ng_nexus_render_limpar(NGNexusCtx* ctx, NGNexusCor c);
void ng_nexus_render_pixel(NGNexusCtx* ctx, int x, int y, NGNexusCor c);
void ng_nexus_render_linha(NGNexusCtx* ctx, int x1, int y1, int x2, int y2, NGNexusCor c);
void ng_nexus_render_retangulo(NGNexusCtx* ctx, int x, int y, int l, int a,
                               NGNexusCor c, bool preenchido);
void ng_nexus_render_circulo(NGNexusCtx* ctx, int cx, int cy, int r,
                             NGNexusCor c, bool preenchido);
void ng_nexus_render_triangulo(NGNexusCtx* ctx, int x1, int y1, int x2, int y2,
                               int x3, int y3, NGNexusCor c, bool preenchido);
void ng_nexus_render_texto(NGNexusCtx* ctx, int x, int y, const char* texto,
                           NGNexusCor c, int escala);

/* Blend src-over (usado por primitivas, texturas e texto). */
void ng_nexus_blend_px(NGNexusCtx* ctx, int x, int y, NGNexusCor c);

/* Fonte (ng_nexus_font_data.c gerado por tools/gerar_fonte.py). */
extern const unsigned char ng_fonte_glifos[95][16];
#define NG_FONTE_LARG 8
#define NG_FONTE_ALT 16
#define NG_FONTE_PRIMEIRO 32

/* Imagens (PPM/TGA/BMP/PNG) — codecs proprios, sem dependencias obrigatorias. */
bool ng_nexus_img_carregar(const char* caminho, uint32_t** px, int* l, int* a,
                           char* erro, size_t erro_cap);
bool ng_nexus_img_salvar(const char* caminho, const uint32_t* px, int l, int a,
                         char* erro, size_t erro_cap);

/* Fila de eventos (compartilhada entre backends e injecao manual). */
bool ng_nexus_fila_push(NGNexusCtx* ctx, const NGNexusEvento* ev);
bool ng_nexus_fila_pop(NGNexusCtx* ctx, NGNexusEvento* out);
void ng_nexus_fila_limpar(NGNexusCtx* ctx);
void ng_nexus_input_atualizar(NGNexusCtx* ctx, const NGNexusEvento* ev);

/* Backends: retornam a lista compilada nesta build. */
size_t ng_nexus_backends_disponiveis(const NGNexusBackend** out, size_t max);
extern const NGNexusBackend ng_backend_null;
extern const NGNexusBackend ng_backend_terminal;   /* backend terminal (ANSI/ASCII) */
#ifdef NG_HAS_X11
extern const NGNexusBackend ng_backend_x11;
#endif
#ifdef _WIN32
extern const NGNexusBackend ng_backend_win32;
#endif

/* Encerramento de backends registrado via atexit (seguranca extra). */
void ng_nexus_shutdown_seguro(void);

/* Nome forcado pela API ng_nexus_backend_definir (menor precedencia que env). */
const char* ng_nexus_backend_forcado_api(void);

/* ---- GPU renderer Vulkan (ng_nexus_gpu_vulkan.c) ---- */
bool ng_vk_init(int w, int h);
bool ng_vk_ready(void);
void ng_vk_shutdown(void);
bool ng_vk_process(const uint32_t* src, int w, int h, uint32_t* dst);
const char* ng_vk_info(void);

/* ---- GPU renderer OpenGL ES (ng_nexus_gpu_gles.c) ---- */
bool ng_gpu_init(int w, int h);
bool ng_gpu_ready(void);
void ng_gpu_shutdown(void);
bool ng_gpu_process(const uint32_t* src, int w, int h, uint32_t* dst);
const char* ng_gpu_info(void);

/* ---- GPU renderer Direct3D 10 (ng_nexus_gpu_d3d10.c) ----
   Runtime dinamico em Windows (d3d10.dll/d3dcompiler_47.dll); fora do
   Windows os stubs devolvem indisponibilidade. */
bool ng_d3d10_init(int w, int h);
bool ng_d3d10_ready(void);
void ng_d3d10_shutdown(void);
bool ng_d3d10_process(const uint32_t* src, int w, int h, uint32_t* dst);
const char* ng_d3d10_info(void);

/* ---- Rasterizacao 3D na GPU (OpenGL ES) ----
   Comandos de desenho acumulados por ng_nexus_desenhar3d_matriz e executados
   no fim do frame (ou antes de qualquer primitiva 2D, para preservar a ordem
   de sobreposicao). O resultado e lido de volta para ctx->fb. Quando o shader
   nao cobre algum recurso (luzes locais, sombras, transparencia) o desenho
   especifico cai para o rasterizador CPU. */
typedef struct {
    uintptr_t vbo;              /* buffer GPU da malha (upload unico) */
    size_t n_verts;
    NGNexusMat4 mvp;            /* proj * view * modelo */
    NGNexusMat4 modelo;
    NGNexusVec3 eye;            /* posicao da camera em mundo */
    NGNexusVec3 luz_dir;        /* direcao para onde a luz direcional vai */
    NGNexusCor luz_cor;
    float luz_intensidade;
    NGNexusCor ambiente;
    float ambiente_intensidade;
    bool mat_ativo;
    int mat_shader;             /* 0 = Lambert, 1 = Toon, 2 = Emissivo */
    NGNexusCor mat_cor;
    float difusa, spec_k, shininess;
    float spec_r, spec_g, spec_b;
    float emis_r, emis_g, emis_b;
    NGNexusCor emis_cor;
    float emis_forca;
    float rim;
    int clip_x, clip_y, clip_l, clip_a;
    bool culling;
} NGNexusGpuRasterCmd;

bool ng_gles_raster_ativo(void);
const char* ng_gles_raster_motivo(void);
bool ng_gles_raster_malha(int malha_id, const NGNexusVertice3D* verts, size_t n_verts,
                          uintptr_t* out_vbo, size_t* out_n);
bool ng_gles_raster_enfileirar(const NGNexusGpuRasterCmd* cmd);
bool ng_gles_raster_flush(NGNexusCtx* ctx);
bool ng_gles_raster_pendente(void);
void ng_gles_raster_limpar_fila(void);
void ng_gles_raster_limpar_profundidade(void);
void ng_gles_raster_invalidar_malha(int malha_id);

/* ---- Rasterizacao 3D na GPU (Vulkan) — mesma fila/comandos acima ---- */
bool ng_vk_raster_ativo(void);
const char* ng_vk_raster_motivo(void);
bool ng_vk_raster_malha(int malha_id, const NGNexusVertice3D* verts, size_t n_verts,
                        uintptr_t* out_vbo, size_t* out_n);
bool ng_vk_raster_enfileirar(const NGNexusGpuRasterCmd* cmd);
bool ng_vk_raster_flush(NGNexusCtx* ctx);
bool ng_vk_raster_pendente(void);
void ng_vk_raster_limpar_fila(void);
void ng_vk_raster_limpar_profundidade(void);
void ng_vk_raster_invalidar_malha(int malha_id);

/* ---- Rasterizacao 3D na GPU (Direct3D 10) — mesma fila/comandos ---- */
bool ng_d3d10_raster_ativo(void);
const char* ng_d3d10_raster_motivo(void);
bool ng_d3d10_raster_malha(int malha_id, const NGNexusVertice3D* verts, size_t n_verts,
                           uintptr_t* out_vbo, size_t* out_n);
bool ng_d3d10_raster_enfileirar(const NGNexusGpuRasterCmd* cmd);
bool ng_d3d10_raster_flush(NGNexusCtx* ctx);
bool ng_d3d10_raster_pendente(void);
void ng_d3d10_raster_limpar_fila(void);
void ng_d3d10_raster_limpar_profundidade(void);
void ng_d3d10_raster_invalidar_malha(int malha_id);

/* Despacho generico para o backend GPU ativo (OpenGL ES, Vulkan ou D3D10). */
bool ng_gpu_raster_ativo(void);
const char* ng_gpu_raster_motivo(void);
bool ng_gpu_raster_malha(int malha_id, const NGNexusVertice3D* verts, size_t n_verts,
                         uintptr_t* out_vbo, size_t* out_n);
bool ng_gpu_raster_enfileirar(const NGNexusGpuRasterCmd* cmd);
bool ng_gpu_raster_pendente(void);
void ng_gpu_raster_limpar_fila(void);
void ng_gpu_raster_invalidar_malha(int malha_id);

/* Drena a fila GPU para o framebuffer CPU (no-op se nao houver nada pendente).
   Deve ser chamado com a trava do contexto tomada. Em falha registra aviso em
   ctx->erro e desativa a rasterizacao GPU para o restante da sessao. */
void ng_nexus_gpu_flush_pendente(NGNexusCtx* ctx);

/* Interface fina de renderer GPU (Vulkan/OpenGL/D3D10): despacho unico do nucleo
   (abrir/atualizar/encerrar/info), sem duplicar logica de cena/UI. */
typedef struct NGNexusGpuOps {
    bool (*iniciar)(int, int);
    bool (*processar)(const uint32_t*, int, int, uint32_t*);
    void (*encerrar)(void);
    bool (*pronto)(void);
    const char* (*info)(void);
} NGNexusGpuOps;
const NGNexusGpuOps* ng_rend_ops(NGNexusRenderizador r);

/* ---- 3D interno (ng_nexus_3d.c) ---- */
struct NGNexusMalha3D;
void ng_nexus_3d_init(NGNexusCtx* ctx);            /* defaults (chamado por init) */
void ng_nexus_3d_liberar(NGNexusCtx* ctx);         /* libera malhas + zbuf */
bool ng_nexus_3d_alocar_zbuf(NGNexusCtx* ctx, int l, int a);
void ng_nexus_3d_liberar_zbuf(NGNexusCtx* ctx);
void ng_nexus_3d_limpar_profundidade_ctx(NGNexusCtx* ctx);

/* Iluminacao do editor (WorldEnvironment / Sol / Ambiente intensidade). */
bool ng_nexus_luz_sol3d(NGNexusVec3 direcao, NGNexusCor cor, float intensidade);
bool ng_nexus_ambiente3d_intensidade(NGNexusCor cor, float intensidade);
bool ng_nexus_sombra3d_qualidade(int resolucao);
void ng_nexus_sombra_frame(NGNexusCtx* ctx);
bool ng_nexus_gizmo3d(NGNexusGizmoModo modo, NGNexusVec3 piv, float tamanho, NGNexusCor cor);

#endif /* NG_NEXUS_INTERNAL_H */
