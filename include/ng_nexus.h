#ifndef NG_NEXUS_H
#define NG_NEXUS_H

/*
 * ng_nexus.h — Nexus Core: motor grafico nativo da NG (Via 3 do Dynamic V).
 *
 * O Nexus Core e um subsistema especializado de processamento grafico/
 * multimedia. Ele NAO substitui o Core 0 (execucao) nem o Core 1 (otimizacao):
 * roda na thread do interpretador (Core 0), com proprio ciclo de vida,
 * sincronizacao, tratamento de erros e encerramento garantido.
 *
 * Politica de threads: toda a API deve ser chamada pela thread que executa o
 * programa NG. Backends graficos (X11/Win32) tem restricoes de thread; por
 * isso o subsistema e movido pela thread do interpretador e protegido por uma
 * mutex recursiva (uso defensivo, inclusive se um modulo nativo secundario
 * chamar a API).
 *
 * Pixel: uint32 empacotado 0xAARRGGBB (na memoria little-endian: B,G,R,A),
 * formato comum a GDI (BI_RGB), X11 TrueColor e ao software renderer.
 *
 * Nenhum arquivo aqui depende de Python/Pygame/SDL: o renderizador de CPU e
 * proprio; os backends de janela sao opcionais e detectados em tempo de build.
 */

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define NG_NEXUS_VERSAO "4.3"

/* Limites de superficie (protecao de alocacao). */
#define NG_NEXUS_DIM_MIN 16
#define NG_NEXUS_DIM_MAX 4096
#define NG_NEXUS_PIXELS_MAX (16 * 1024 * 1024)
#define NG_NEXUS_TECLAS_MAX 512   /* faixa de codigos de tecla rastreados */

typedef uint32_t NGNexusPixel;      /* 0xAARRGGBB */

typedef struct {
    uint8_t r, g, b, a;
} NGNexusCor;

typedef enum {
    NG_NEXUS_ESTADO_NULO = 0,       /* subsistema nao configurado */
    NG_NEXUS_ESTADO_CONFIGURADO,    /* Configurar() aplicado, janela fechada */
    NG_NEXUS_ESTADO_ABERTO,         /* janela/display ativo, renderizando */
    NG_NEXUS_ESTADO_FECHADO         /* Fechar() concluido (pode reabrir) */
} NGNexusEstado;

typedef enum {
    NG_NEXUS_RENDER_AUTO = 0,       /* melhor disponivel na plataforma */
    NG_NEXUS_RENDER_CPU,           /* software renderer (sempre disponivel) */
    NG_NEXUS_RENDER_VULKAN,        /* Vulkan (GPU); cai p/ CPU se indisponivel */
    NG_NEXUS_RENDER_OPENGL,        /* OpenGL ES (GPU); cai p/ CPU se indisponivel */
    NG_NEXUS_RENDER_D3D10          /* DirectX 10 (Windows); cai p/ CPU se indisponivel */
} NGNexusRenderizador;

typedef struct {
    int largura;                    /* pixels; 0 = padrao 640 */
    int altura;                     /* pixels; 0 = padrao 480 */
    const char* titulo;             /* copiado pelo subsistema */
    NGNexusRenderizador renderizador;
    int fps_alvo;                   /* 0 = sem limite de quadros */
} NGNexusConfig;

typedef enum {
    NG_NEXUS_EVT_NENHUM = 0,
    NG_NEXUS_EVT_FECHAR,            /* pedido de fechamento da janela */
    NG_NEXUS_EVT_TECLA,             /* tecla / teclado virtual */
    NG_NEXUS_EVT_MOUSE_MOVER,
    NG_NEXUS_EVT_MOUSE_BOTAO,
    NG_NEXUS_EVT_TOQUE,             /* touchscreen (pressionada, x, y) */
    NG_NEXUS_EVT_JANELA,            /* redimensionamento */
    NG_NEXUS_EVT_GAMEPAD            /* joystick/gamepad, se suportado */
} NGNexusTipoEvento;

typedef struct {
    NGNexusTipoEvento tipo;
    int tecla;                      /* codigo da tecla (ASCII quando possivel) */
    int botao;                      /* 0=esq 1=meio 2=dir */
    int x, y;
    int largura, altura;
    bool pressionada;
    int id;                         /* gamepad/toque */
} NGNexusEvento;

/* ------------------------------------------------------------------ */
/* Ciclo de vida                                                       */
/* ------------------------------------------------------------------ */

/* Inicializa (lazily) e registra encerramento garantido. */
bool ng_nexus_init(void);
bool ng_nexus_configurar(const NGNexusConfig* cfg);
bool ng_nexus_abrir(void);
bool ng_nexus_aberto(void);
bool ng_nexus_fechar(void);
/* Encerra subsistema: janelas, texturas, filas e threads. Idempotente. */
void ng_nexus_shutdown(void);

NGNexusEstado ng_nexus_estado(void);
/* Ultima mensagem de erro do subsistema (string estavel ate a proxima chamada). */
const char* ng_nexus_ultimo_erro(void);
/* Resumo legivel: estado, backend, renderizador, dimensoes, quadro, FPS. */
const char* ng_nexus_status(void);
/* Lista de backends compilados neste binario ("null x11 ..."). */
const char* ng_nexus_backends(void);
const char* ng_nexus_backend_atual(void);        /* "null" | "x11" | "win32" */
const char* ng_nexus_renderizador_atual(void);   /* "cpu" | "vulkan" | "opengl" | "d3d10" */
/* Info da GPU ativa (Vulkan device/API ou OpenGL ES renderer/version); "" se CPU. */
const char* ng_nexus_gpu_info(void);
const char* ng_nexus_versao(void);

/* Troca o titulo da janela (sem janela aberta: apenas registra). */
bool ng_nexus_titulo(const char* titulo);
const char* ng_nexus_titulo_atual(void);
bool ng_nexus_dimensoes(int* largura, int* altura);

/* ------------------------------------------------------------------ */
/* Extensao de backends (bibliotecas padrao nativas: Vulkan...) */
/* ------------------------------------------------------------------ */

struct NGNexusCtx;

/* Contrato dos backends de janela/display.
   Todos os callbacks sao executados na thread do interpretador (Core 0).
   Um backend so precisa fornecer `nome` e `abrir`; os demais sao opcionais.
   O pixel e uint32 0xAARRGGBB no framebuffer ctx->fb (ctx->fb_l x ctx->fb_a);
   `presentar` deve exibi-lo. Para backends acelerados (Vulkan), o
   backend pode ignorar o framebuffer de CPU e renderizar por conta propria,
   contanto que apresente o resultado. */
typedef struct NGNexusBackend {
    const char* nome;
    /* Disponibilidade em tempo de execucao (ex.: DISPLAY, libGL, libvulkan). */
    bool (*disponivel)(void);
    /* Abre a janela/contexto; em falha preenche `erro` e devolve false. */
    bool (*abrir)(struct NGNexusCtx* ctx, char* erro, size_t erro_cap);
    void (*fechar)(struct NGNexusCtx* ctx);
    /* Apresenta o frame atual. */
    void (*presentar)(struct NGNexusCtx* ctx);
    /* Coleta eventos do sistema e injeta na fila do contexto. */
    void (*pump)(struct NGNexusCtx* ctx);
    /* Atualiza o titulo (pode ser NULL se o backend nao suportar). */
    void (*titulo)(struct NGNexusCtx* ctx, const char* texto);
} NGNexusBackend;

/* Registra um backend externo (biblioteca padrao / modulo nativo).
   O ponteiro deve permanecer valido ate ng_nexus_shutdown. Copia a struct.
   Backends registrados entram na selecao "auto" (depois dos embutidos) e
   podem ser forcados por nome. Devolve false se `backend`/`nome` invalidos. */
bool ng_nexus_backend_registrar(const NGNexusBackend* backend);

/* Verdadeiro se um backend com este nome existe (embutido ou registrado). */
bool ng_nexus_backend_registrado(const char* nome);

/* Forca o backend pelo nome na proxima abertura ("" = automatico).
   Tem precedencia menor que a variavel NG_NEXUS_BACKEND. */
bool ng_nexus_backend_definir(const char* nome);

/* ------------------------------------------------------------------ */
/* Base 3D (software rasterizer sobre o mesmo framebuffer)             */
/* ------------------------------------------------------------------ */

/* Motor 3D: projecao + view + z-buffer + iluminacao simples (Lambert).
   2D e 3D coexistem no mesmo framebuffer; primitivas 2D continuam
   disponiveis (desenhadas em espaco de tela, sem z-test). */

#define NG_NEXUS_MAX_MALHAS 1024   /* malhas 3D simultaneas */
#define NG_NEXUS_MAX_DENTES 512    /* dentes por engrenagem  */

typedef struct { float x, y, z; } NGNexusVec3;
typedef struct { float m[16]; } NGNexusMat4;   /* column-major */

/* Vertice 3D: posicao + normal + cor base. */
typedef struct {
    float x, y, z;
    float nx, ny, nz;
    uint8_t r, g, b, a;
} NGNexusVertice3D;

/* Liga/desliga o modo 3D. Em 3D, Graphics.Limpar tambem limpa a profundidade. */
bool ng_nexus_modo3d(bool ativo);
bool ng_nexus_em_3d(void);

/* Camera 3D: posicao (eye), alvo (center) e vetor "cima" (up). */
bool ng_nexus_camera3d(NGNexusVec3 eye, NGNexusVec3 center, NGNexusVec3 up);
/* Projecao perspectiva: fov vertical em graus, aspecto, planos perto/longe. */
bool ng_nexus_projecao3d(float fov_graus, float aspecto, float perto, float longe);
/* Projecao ortografica. */
bool ng_nexus_projecao_orto3d(float esq, float dir, float baixo, float cima,
                              float perto, float longe);
/* Restaura camera padrao (0,0,5 -> origem) + perspectiva 60 graus. */
bool ng_nexus_camera3d_resetar(void);

/* Iluminacao simples: direcional + ambiente. `direcao` = para onde a luz vai. */
bool ng_nexus_luz3d(NGNexusVec3 direcao, NGNexusCor cor);
bool ng_nexus_ambiente3d(NGNexusCor cor);
/* Editor 3D: iluminacao global (WorldEnvironment) com intensidade independente:
   intensidade = fator de brilho da luz (sol) ou da luz ambiente. */
bool ng_nexus_luz_sol3d(NGNexusVec3 direcao, NGNexusCor cor, float intensidade);
bool ng_nexus_ambiente3d_intensidade(NGNexusCor cor, float intensidade);
/* Editor 3D: qualidade/resolucao do mapa de sombra. Devolve false se invalido. */
bool ng_nexus_sombra3d_qualidade(int resolucao);
/* Renderiza mapas de sombra (sol + luzes locais) a partir dos desenhos registrados. */
void ng_nexus_sombra_frame(struct NGNexusCtx* ctx);

/* Editor 3D: gizmo de transformacao (move/rotate/scale). */
typedef enum {
    NG_GIZMO_NONE = 0,
    NG_GIZMO_MOVER = 1,
    NG_GIZMO_ROTACIONAR = 2,
    NG_GIZMO_ESCALAR = 3
} NGNexusGizmoModo;
bool ng_nexus_gizmo3d(NGNexusGizmoModo modo, NGNexusVec3 piv, float tamanho, NGNexusCor cor);

/* Culling de face traseira (default false). */
bool ng_nexus_culling3d(bool ativo);
/* Sombra simples no chao (plano Y=0) usando a luz direcional. */
bool ng_nexus_sombra3d(bool ativo);

/* Luzes locais (somam-se a direcional + ambiente), ate NG_NEXUS_MAX_LUZES.
   Ponto: posicao, cor, intensidade e alcance (atenuacao ate `alcance`).
   Spot:  posicao, direcao (para onde aponta), cor, intensidade, alcance e
          abertura do cone em graus (0..180). Limpar antes de reenviar por quadro. */
#define NG_NEXUS_MAX_LUZES 16
bool ng_nexus_luz_ponto3d(NGNexusVec3 pos, NGNexusCor cor, float intensidade, float alcance);
bool ng_nexus_luz_spot3d(NGNexusVec3 pos, NGNexusVec3 dir, NGNexusCor cor,
                        float intensidade, float alcance, float abertura_graus);
bool ng_nexus_luzes_limpar3d(void);

/* Buffer de profundidade. */
void ng_nexus_limpar_profundidade(void);

/* Malhas 3D (triangulos). id 0 = invalido. */
int  ng_nexus_malha_criar(void);
bool ng_nexus_malha_definir(int id, const NGNexusVertice3D* verts, size_t n_verts,
                            const uint32_t* idx, size_t n_idx);  /* idx NULL => sopa de triangulos */
bool ng_nexus_malha_destruir(int id);
/* Geradores de malha (triangulos com normais planas). */
int  ng_nexus_malha_cubo(float tamanho, NGNexusCor cor);
int  ng_nexus_malha_esfera(float raio, int fatias, int pilhas, NGNexusCor cor);
int  ng_nexus_malha_cilindro(float raio, float altura, int fatias, NGNexusCor cor);
int  ng_nexus_malha_plano(float largura, float profundidade, NGNexusCor cor);
/* Engrenagem (estilo GLUT): raio interno, raio externo, largura, dentes, profundidade do dente. */
int  ng_nexus_malha_engrenagem(float raio_interno, float raio_externo, float largura,
                               int dentes, float profundidade_dente, NGNexusCor cor);

/* Desenha uma malha com transformacao local: posicao, rotacao (graus XYZ), escala. */
bool ng_nexus_desenhar3d(int malha,
                         float px, float py, float pz,
                         float rx, float ry, float rz,
                         float sx, float sy, float sz);

/* Transformacao manual (extra): constroi matrix TRS. */
NGNexusMat4 ng_nexus_mat4_trs(NGNexusVec3 pos, NGNexusVec3 rot_graus, NGNexusVec3 escala);
bool ng_nexus_desenhar3d_matriz(int malha, NGNexusMat4 modelo);

/* Material 3D (estado ativo aplicado ao desenhar), inspirado nos shaders do
   Blender. Tipos: "principled"/"padrao", "difuso", "brilho" (glossy),
   "vidro"/"glass"/"copo", "metal"/"metalico", "plastico", "madeira",
   "borracha", "translucido", "emissivo", "subsuperficie"/"sss", "toon",
   "sheen"/"veludo", "clearcoat"/"verniz", "refracao". Nomes desconhecidos
   caem no Principled padrao (compatibilidade com versoes anteriores).
   Cor define a cor base do objeto; alfa 0..255 (255=opaco). */
bool ng_nexus_material_definir(const char* tipo, NGNexusCor cor);
bool ng_nexus_material_cor(NGNexusCor cor);
bool ng_nexus_material_limpar(void);
bool ng_nexus_material_ativo(void);
const char* ng_nexus_material_tipo(void);

/* Parametros do Principled BSDF (0..1 salvo indicado):
   "metalico", "rugosidade", "ior" (1..3), "alfa", "transmissao",
   "emissao" (>=0), "subsuperficie", "sheen", "clearcoat", "especular". */
bool ng_nexus_material_parametro(const char* nome, float valor);
/* Cor + forca da emissao (Emission Color / Emission Strength). */
bool ng_nexus_material_emissao(NGNexusCor cor, float forca);

typedef struct {
    bool ativo;
    const char* tipo;
    NGNexusCor cor;
    float metalico, rugosidade, ior, alfa, transmissao, emissao;
    NGNexusCor emissao_cor;
    float subsuperficie, sheen, clearcoat, especular;
} NGNexusMaterialInfo;
bool ng_nexus_material_info(NGNexusMaterialInfo* out);

/* ------------------------------------------------------------------ */
/* Renderizador (CPU)                                                  */
/* ------------------------------------------------------------------ */

NGNexusPixel ng_nexus_pixel_pack(NGNexusCor c);
NGNexusCor   ng_nexus_pixel_unpack(NGNexusPixel p);

/* Cores: "preto"/"azul", "#rrggbb", "#rgb", "0xrrggbb", numero 0xRRGGBB. */
bool ng_nexus_cor_parse(const char* texto, NGNexusCor* out);
bool ng_nexus_cor_rgb(int r, int g, int b, int a, NGNexusCor* out);
const char* ng_nexus_cores_conhecidas(void);      /* nomes aceitos (lista) */

NGNexusPixel* ng_nexus_framebuffer(int* largura, int* altura);

void ng_nexus_limpar(NGNexusCor cor);
void ng_nexus_pixel(int x, int y, NGNexusCor cor);
void ng_nexus_linha(int x1, int y1, int x2, int y2, NGNexusCor cor);
void ng_nexus_retangulo(int x, int y, int l, int a, NGNexusCor cor, bool preenchido);
void ng_nexus_circulo(int cx, int cy, int raio, NGNexusCor cor, bool preenchido);
void ng_nexus_triangulo(int x1, int y1, int x2, int y2, int x3, int y3,
                        NGNexusCor cor, bool preenchido);
void ng_nexus_texto(int x, int y, const char* texto, NGNexusCor cor, int escala);

/* Regiao de recorte ativa (em coordenadas de tela). */
bool ng_nexus_viewport(int x, int y, int l, int a);
bool ng_nexus_viewport_resetar(void);

/* Camera 2d: tela = (mundo - cam) * zoom. */
bool ng_nexus_camera(float x, float y, float zoom);
bool ng_nexus_camera_resetar(void);

/* Push/pop do estado de quadro (recorte, camera 2D, modo 3D, camera/projecao 3D).
   Uso tipico: salvar antes da cena 3D, restaurar antes de desenhar a UI. */
bool ng_nexus_estado_salvar(void);
bool ng_nexus_estado_restaurar(void);

/* Grava o framebuffer atual (.png, .ppm, .bmp, .tga conforme extensao). */
bool ng_nexus_salvar_frame(const char* caminho);

/* ------------------------------------------------------------------ */
/* Texturas e sprites                                                  */
/* ------------------------------------------------------------------ */

int  ng_nexus_textura_criar(int largura, int altura);          /* 0 = falhou */
bool ng_nexus_textura_destruir(int id);
int  ng_nexus_textura_carregar(const char* caminho);           /* 0 = falhou */
bool ng_nexus_textura_salvar(int id, const char* caminho);
bool ng_nexus_textura_dimensoes(int id, int* largura, int* altura);
bool ng_nexus_textura_pixel(int id, int x, int y, NGNexusCor* out);
bool ng_nexus_textura_definir_pixel(int id, int x, int y, NGNexusCor cor);
bool ng_nexus_textura_limpar(int id, NGNexusCor cor);
/* Desenha a textura inteira em (x,y). */
bool ng_nexus_textura_desenhar(int id, int x, int y);
/* Desenha regiao (sx,sy,sw,sh) em (x,y) com destino opcional (dw,dh<=0: nativo). */
bool ng_nexus_sprite(int id, int sx, int sy, int sw, int sh,
                     int x, int y, int dw, int dh);

/* ------------------------------------------------------------------ */
/* Eventos e entrada                                                   */
/* ------------------------------------------------------------------ */

/* Retira o proximo evento; false quando a fila esta vazia. */
bool ng_nexus_evento(NGNexusEvento* out);
/* Insere um evento (fila de teste/input sintetico; usado pelo backend null). */
bool ng_nexus_evento_injetar(const NGNexusEvento* ev);
bool ng_nexus_evento_limpar(void);

bool ng_nexus_tecla_pressionada(int tecla);       /* codigo ou ASCII */
int  ng_nexus_tecla_codigo(const char* nome);     /* "espaco", "esq", ... */
bool ng_nexus_mouse(int* x, int* y, bool* botao_esq);
/* Mouse: botao do meio (MMB). */
bool ng_nexus_mouse_meio(int* x, int* y, bool* botao_meio);
/* Consome o acumulado da roda do mouse (positivo = para cima). 0 se nao houver. */
int  ng_nexus_roda_consumir(void);

/* Encerra a janela (equivalente a um pedido de fechar). */
bool ng_nexus_solicitar_fechamento(void);

/* ------------------------------------------------------------------ */
/* Loop de quadros e temporizacao                                      */
/* ------------------------------------------------------------------ */

/* Present + coleta de eventos + contabilidade de FPS. false = janela fechada. */
bool ng_nexus_atualizar(void);
double ng_nexus_tempo(void);        /* segundos desde Abrir() */
double ng_nexus_fps(void);           /* media movida */
uint64_t ng_nexus_quadro(void);
bool ng_nexus_limitar_fps(int fps); /* 0 = sem limite */
bool ng_nexus_dormir(int ms);

/* Quantidade de quadros antes de fechar automaticamente (0 = desativado).
   Definida pela variavel NG_NEXUS_MAX_QUADROS (modo headless/CI). */
int ng_nexus_max_quadros(void);

#ifdef __cplusplus
}
#endif

#endif /* NG_NEXUS_H */
