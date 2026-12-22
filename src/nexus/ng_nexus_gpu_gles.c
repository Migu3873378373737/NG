/*
 * ng_nexus_gpu_gles.c — aceleracao GPU (OpenGL ES 2.0/3.0 via EGL, runtime dlopen).
 *
 * Camada de renderizador GPU ORTOGONAL ao backend de saida:
 *   - contexto EGL offscreen (pbuffer; tenta display padrao e tambem
 *     EGL_PLATFORM_SURFACELESS_MESA para Termux/Android sem janela);
 *   - NENHUMA dependencia em tempo de build (dlopen/dlsym; sem headers GL);
 *   - rasterizacao 3D real na GPU: shaders (Lambert/Toon/Emissivo), VBOs
 *     por malha (upload unico), FBO cor+depth, fila de desenhos acumulada
 *     durante o quadro e executada no fim do frame (ou antes de qualquer
 *     primitiva 2D, preservando a ordem de composicao);
 *   - readback (glReadPixels) da cor e da profundidade para o framebuffer/
 *     z-buffer do CPU, de modo que X11/Win32/terminal/null continuem
 *     apresentando e que 2D + 3D possam coexistir;
 *   - passe fullscreen de processamento do framebuffer (ng_gpu_process)
 *     preservado para compatibilidade.
 *
 * Limitacao honesta: a sincronizacao de profundidade CPU<->GPU usa textura
 * de profundidade + glReadPixels. Em ES 3.0 usa-se GL_DEPTH_COMPONENT32F
 * (GL_FLOAT); em ES 2.0 exige-se GL_OES_depth_texture (GL_DEPTH_COMPONENT16
 * + GL_UNSIGNED_SHORT). Se nenhuma das duas estiver disponivel, a
 * rasterizacao GPU e desativada com aviso em Graphics.Erro() e o 3D cai
 * para a CPU (cenas mistas GPU/CPU nunca ficam erradas silenciosamente).
 *
 * Fallback honesto: se libEGL/libGLESv2 ausentes, contexto falha, ou
 * shaders/FBO nao iniciam, ng_gpu_init devolve false (ou a rasterizacao 3D
 * e desativada com aviso) e o motor usa o rasterizador CPU.
 *
 * Windows: sem EGL por padrao -> indisponivel (fallback CPU); DirectX 10
 * nao e implementado nesta build (fallback honesto com aviso).
 */

#include "ng_nexus_internal.h"

#include <stdlib.h>
#include <string.h>
#include <stdio.h>

#ifdef _WIN32

bool ng_gpu_init(int w, int h) { (void)w; (void)h; return false; }
bool ng_gpu_ready(void) { return false; }
void ng_gpu_shutdown(void) {}
bool ng_gpu_process(const uint32_t* src, int w, int h, uint32_t* dst) {
    (void)src; (void)w; (void)h; (void)dst; return false;
}
const char* ng_gpu_info(void) { return ""; }
bool ng_gles_raster_ativo(void) { return false; }
const char* ng_gles_raster_motivo(void) { return "OpenGL ES indisponivel no Windows"; }
bool ng_gles_raster_malha(int malha_id, const NGNexusVertice3D* verts, size_t n_verts,
                          uintptr_t* out_vbo, size_t* out_n) {
    (void)malha_id; (void)verts; (void)n_verts; (void)out_vbo; (void)out_n;
    return false;
}
bool ng_gles_raster_enfileirar(const NGNexusGpuRasterCmd* cmd) { (void)cmd; return false; }
bool ng_gles_raster_flush(NGNexusCtx* ctx) { (void)ctx; return false; }
bool ng_gles_raster_pendente(void) { return false; }
void ng_gles_raster_limpar_fila(void) {}
void ng_gles_raster_limpar_profundidade(void) {}
void ng_gles_raster_invalidar_malha(int malha_id) { (void)malha_id; }

#else /* !_WIN32 */

#include <dlfcn.h>

/* ---------- EGL minimal ---------- */
typedef void* EGLDisplay; typedef void* EGLContext; typedef void* EGLSurface; typedef void* EGLConfig;
typedef int EGLint; typedef unsigned int EGLBoolean; typedef unsigned int EGLenum;

#define EGL_DEFAULT_DISPLAY ((void*)0)
#define EGL_NO_CONTEXT ((EGLContext)0)
#define EGL_SURFACE_TYPE 0x3033
#define EGL_PBUFFER_BIT 0x0001
#define EGL_RENDERABLE_TYPE 0x3040
#define EGL_OPENGL_ES2_BIT 0x0004
#define EGL_OPENGL_ES3_BIT 0x0040
#define EGL_RED_SIZE 0x3024
#define EGL_GREEN_SIZE 0x3023
#define EGL_BLUE_SIZE 0x3022
#define EGL_ALPHA_SIZE 0x3021
#define EGL_NONE 0x3038
#define EGL_WIDTH 0x3057
#define EGL_HEIGHT 0x3056
#define EGL_CONTEXT_CLIENT_VERSION 0x3098
#define EGL_OPENGL_ES_API 0x30A0
#define EGL_PLATFORM_SURFACELESS_MESA 0x31DD

/* ---------- GLES2/3 minimal ---------- */
typedef unsigned int GLenum; typedef unsigned int GLuint; typedef int GLint; typedef int GLsizei;
typedef unsigned char GLboolean; typedef unsigned int GLbitfield; typedef char GLchar; typedef float GLfloat;
typedef void GLvoid; typedef ptrdiff_t GLsizeiptr;

#define GL_FALSE 0
#define GL_TRUE 1
#define GL_FLOAT 0x1406
#define GL_RGBA 0x1908
#define GL_RGBA8 0x8058
#define GL_UNSIGNED_BYTE 0x1401
#define GL_UNSIGNED_SHORT 0x1403
#define GL_TEXTURE_2D 0x0DE1
#define GL_TEXTURE0 0x84C0
#define GL_TEXTURE_MIN_FILTER 0x2801
#define GL_TEXTURE_MAG_FILTER 0x2800
#define GL_TEXTURE_WRAP_S 0x2802
#define GL_TEXTURE_WRAP_T 0x2803
#define GL_NEAREST 0x2600
#define GL_LINEAR 0x2601
#define GL_CLAMP_TO_EDGE 0x812F
#define GL_COLOR_BUFFER_BIT 0x4000
#define GL_DEPTH_BUFFER_BIT 0x0100
#define GL_FRAGMENT_SHADER 0x8B30
#define GL_VERTEX_SHADER 0x8B31
#define GL_COMPILE_STATUS 0x8B81
#define GL_LINK_STATUS 0x8B82
#define GL_FRAMEBUFFER 0x8D40
#define GL_COLOR_ATTACHMENT0 0x8CE0
#define GL_DEPTH_ATTACHMENT 0x8D00
#define GL_RENDERBUFFER 0x8D41
#define GL_FRAMEBUFFER_COMPLETE 0x8CD5
#define GL_ARRAY_BUFFER 0x8892
#define GL_STATIC_DRAW 0x88E4
#define GL_TRIANGLES 0x0004
#define GL_RENDERER 0x1F01
#define GL_VERSION 0x1F02
#define GL_VENDOR 0x1F00
#define GL_EXTENSIONS 0x1F03
#define GL_DEPTH_TEST 0x0B71
#define GL_LESS 0x0201
#define GL_SCISSOR_TEST 0x0C11
#define GL_CULL_FACE 0x0B44
#define GL_BACK 0x0405
#define GL_CCW 0x0901
#define GL_BLEND 0x0BE2
#define GL_DEPTH_COMPONENT 0x1902
#define GL_DEPTH_COMPONENT16 0x81A5
#define GL_DEPTH_COMPONENT24 0x81A6
#define GL_DEPTH_COMPONENT32F 0x8CAC
#define GL_NO_ERROR 0

/* ---------- ponteiros de funcao ---------- */
void ng_gpu_shutdown(void);
typedef struct {
    /* EGL */
    EGLDisplay (*eglGetDisplay)(void*);
    EGLDisplay (*eglGetPlatformDisplay)(EGLenum, void*, const EGLint*);
    EGLBoolean (*eglInitialize)(EGLDisplay, EGLint*, EGLint*);
    EGLBoolean (*eglBindAPI)(EGLenum);
    EGLBoolean (*eglChooseConfig)(EGLDisplay, const EGLint*, EGLConfig*, EGLint, EGLint*);
    EGLSurface (*eglCreatePbufferSurface)(EGLDisplay, EGLConfig, const EGLint*);
    EGLContext (*eglCreateContext)(EGLDisplay, EGLConfig, EGLContext, const EGLint*);
    EGLBoolean (*eglMakeCurrent)(EGLDisplay, EGLSurface, EGLSurface, EGLContext);
    EGLBoolean (*eglDestroySurface)(EGLDisplay, EGLSurface);
    EGLBoolean (*eglDestroyContext)(EGLDisplay, EGLContext);
    EGLBoolean (*eglTerminate)(EGLDisplay);
    /* GLES2/3 */
    const unsigned char* (*glGetString)(GLenum);
    void (*glViewport)(GLint, GLint, GLsizei, GLsizei);
    void (*glScissor)(GLint, GLint, GLsizei, GLsizei);
    void (*glClearColor)(GLfloat, GLfloat, GLfloat, GLfloat);
    void (*glClearDepthf)(GLfloat);
    void (*glClear)(GLbitfield);
    void (*glEnable)(GLenum);
    void (*glDisable)(GLenum);
    void (*glDepthFunc)(GLenum);
    void (*glDepthMask)(GLboolean);
    void (*glCullFace)(GLenum);
    void (*glFrontFace)(GLenum);
    void (*glBlendFunc)(GLenum, GLenum);
    GLenum (*glGetError)(void);
    void (*glGenTextures)(GLsizei, GLuint*);
    void (*glDeleteTextures)(GLsizei, const GLuint*);
    void (*glBindTexture)(GLenum, GLuint);
    void (*glTexImage2D)(GLenum, GLint, GLint, GLsizei, GLsizei, GLint, GLenum, GLenum, const void*);
    void (*glTexParameteri)(GLenum, GLenum, GLint);
    void (*glActiveTexture)(GLenum);
    void (*glGenFramebuffers)(GLsizei, GLuint*);
    void (*glDeleteFramebuffers)(GLsizei, const GLuint*);
    void (*glBindFramebuffer)(GLenum, GLuint);
    void (*glFramebufferTexture2D)(GLenum, GLenum, GLenum, GLuint, GLint);
    void (*glGenRenderbuffers)(GLsizei, GLuint*);
    void (*glDeleteRenderbuffers)(GLsizei, const GLuint*);
    void (*glBindRenderbuffer)(GLenum, GLuint);
    void (*glRenderbufferStorage)(GLenum, GLenum, GLsizei, GLsizei);
    void (*glFramebufferRenderbuffer)(GLenum, GLenum, GLenum, GLuint);
    GLenum (*glCheckFramebufferStatus)(GLenum);
    GLuint (*glCreateShader)(GLenum);
    void (*glShaderSource)(GLuint, GLsizei, const GLchar* const*, const GLint*);
    void (*glCompileShader)(GLuint);
    void (*glGetShaderiv)(GLuint, GLenum, GLint*);
    void (*glGetShaderInfoLog)(GLuint, GLsizei, GLsizei*, GLchar*);
    void (*glDeleteShader)(GLuint);
    GLuint (*glCreateProgram)(void);
    void (*glAttachShader)(GLuint, GLuint);
    void (*glBindAttribLocation)(GLuint, GLuint, const GLchar*);
    void (*glLinkProgram)(GLuint);
    void (*glGetProgramiv)(GLuint, GLenum, GLint*);
    void (*glGetProgramInfoLog)(GLuint, GLsizei, GLsizei*, GLchar*);
    void (*glDeleteProgram)(GLuint);
    void (*glUseProgram)(GLuint);
    GLint (*glGetAttribLocation)(GLuint, const GLchar*);
    GLint (*glGetUniformLocation)(GLuint, const GLchar*);
    void (*glUniform1f)(GLint, GLfloat);
    void (*glUniform1i)(GLint, GLint);
    void (*glUniform3f)(GLint, GLfloat, GLfloat, GLfloat);
    void (*glUniformMatrix4fv)(GLint, GLsizei, GLboolean, const GLfloat*);
    void (*glGenBuffers)(GLsizei, GLuint*);
    void (*glDeleteBuffers)(GLsizei, const GLuint*);
    void (*glBindBuffer)(GLenum, GLuint);
    void (*glBufferData)(GLenum, GLsizeiptr, const void*, GLenum);
    void (*glVertexAttribPointer)(GLuint, GLint, GLenum, GLboolean, GLsizei, const void*);
    void (*glEnableVertexAttribArray)(GLuint);
    void (*glDisableVertexAttribArray)(GLuint);
    void (*glDrawArrays)(GLenum, GLint, GLsizei);
    void (*glReadPixels)(GLint, GLint, GLsizei, GLsizei, GLenum, GLenum, void*);
    void (*glFinish)(void);
} GPUFns;

static GPUFns G;
static void* g_egl_lib = NULL;
static void* g_gles_lib = NULL;
static EGLDisplay g_dpy = NULL;
static EGLSurface g_surf = NULL;
static EGLContext g_ctx = NULL;
static bool g_ready = false;
static bool g_es3 = false;
static GLuint g_tex_in = 0, g_tex_out = 0, g_fbo = 0, g_prog = 0;
static int g_w = 0, g_h = 0;
static unsigned char* g_up = NULL;      /* RGBA8 upload */
static unsigned char* g_down = NULL;    /* RGBA8 readback */
static char g_info[256] = {0};

/* ---------- estado da rasterizacao 3D GPU ---------- */
typedef struct {
    GLint u_mvp, u_model, u_eye, u_luz_dir, u_luz_cor, u_luz_int;
    GLint u_amb, u_amb_int, u_base, u_mat_ativo;
    GLint u_difusa, u_spec_k, u_shininess, u_rim, u_spec_rgb, u_emis;
} RasterUniforms;

typedef struct {
    GLuint prog;
    RasterUniforms u;
} RasterProgram;

typedef struct {
    int malha_id;
    GLuint vbo;
    size_t n_verts;
} RasterVbo;

static RasterProgram g_rprog[3];
static bool g_raster_tried = false;
static bool g_raster_ok = false;
static bool g_raster_failed = false;
static char g_raster_msg[192] = "nao inicializado";
static GLuint g_rfbo = 0, g_rcolor = 0, g_rdepth_tex = 0, g_rdepth_rb = 0;
static int g_rw = 0, g_rh = 0;
/* Modo de profundidade: 0 = indisponivel, 1 = ES3 (32F/FLOAT), 2 = ES2 (GL_OES_depth_texture, 16/UNSIGNED_SHORT) */
static int g_rdepth_mode = 0;
static unsigned char* g_r_up = NULL;
static unsigned char* g_r_down = NULL;
static float* g_r_depth_up = NULL;
static float* g_r_depth_down = NULL;
static unsigned short* g_r_depth16_up = NULL;
static unsigned short* g_r_depth16_down = NULL;
static NGNexusGpuRasterCmd* g_q = NULL;
static size_t g_q_n = 0, g_q_cap = 0;
static RasterVbo* g_vbos = NULL;
static size_t g_vbos_n = 0, g_vbos_cap = 0;

static void* sym(void* lib, const char* name) {
    void* p = dlsym(lib, name);
    return p;
}

static bool load_libs(void) {
    if (g_egl_lib && g_gles_lib) return true;
    const char* egl_names[] = {"libEGL.so", "/system/lib64/libEGL.so", "/system/lib/libEGL.so",
                               "libEGL.so.1", NULL};
    const char* gles_names[] = {"libGLESv2.so", "/system/lib64/libGLESv2.so", "/system/lib/libGLESv2.so",
                                "libGLESv2.so.2", "libGLESv2.so.2", NULL};
    for (int i = 0; egl_names[i] && !g_egl_lib; i++) g_egl_lib = dlopen(egl_names[i], RTLD_NOW | RTLD_GLOBAL);
    for (int i = 0; gles_names[i] && !g_gles_lib; i++) g_gles_lib = dlopen(gles_names[i], RTLD_NOW | RTLD_GLOBAL);
    return g_egl_lib && g_gles_lib;
}

static bool load_syms(void) {
    void* E = g_egl_lib; void* L = g_gles_lib;
    G.eglGetDisplay = sym(E, "eglGetDisplay");
    G.eglGetPlatformDisplay = sym(E, "eglGetPlatformDisplay");
    G.eglInitialize = sym(E, "eglInitialize");
    G.eglBindAPI = sym(E, "eglBindAPI");
    G.eglChooseConfig = sym(E, "eglChooseConfig");
    G.eglCreatePbufferSurface = sym(E, "eglCreatePbufferSurface");
    G.eglCreateContext = sym(E, "eglCreateContext");
    G.eglMakeCurrent = sym(E, "eglMakeCurrent");
    G.eglDestroySurface = sym(E, "eglDestroySurface");
    G.eglDestroyContext = sym(E, "eglDestroyContext");
    G.eglTerminate = sym(E, "eglTerminate");
    G.glGetString = sym(L, "glGetString");
    G.glViewport = sym(L, "glViewport");
    G.glScissor = sym(L, "glScissor");
    G.glClearColor = sym(L, "glClearColor");
    G.glClearDepthf = sym(L, "glClearDepthf");
    G.glClear = sym(L, "glClear");
    G.glEnable = sym(L, "glEnable");
    G.glDisable = sym(L, "glDisable");
    G.glDepthFunc = sym(L, "glDepthFunc");
    G.glDepthMask = sym(L, "glDepthMask");
    G.glCullFace = sym(L, "glCullFace");
    G.glFrontFace = sym(L, "glFrontFace");
    G.glBlendFunc = sym(L, "glBlendFunc");
    G.glGetError = sym(L, "glGetError");
    G.glGenTextures = sym(L, "glGenTextures");
    G.glDeleteTextures = sym(L, "glDeleteTextures");
    G.glBindTexture = sym(L, "glBindTexture");
    G.glTexImage2D = sym(L, "glTexImage2D");
    G.glTexParameteri = sym(L, "glTexParameteri");
    G.glActiveTexture = sym(L, "glActiveTexture");
    G.glGenFramebuffers = sym(L, "glGenFramebuffers");
    G.glDeleteFramebuffers = sym(L, "glDeleteFramebuffers");
    G.glBindFramebuffer = sym(L, "glBindFramebuffer");
    G.glFramebufferTexture2D = sym(L, "glFramebufferTexture2D");
    G.glGenRenderbuffers = sym(L, "glGenRenderbuffers");
    G.glDeleteRenderbuffers = sym(L, "glDeleteRenderbuffers");
    G.glBindRenderbuffer = sym(L, "glBindRenderbuffer");
    G.glRenderbufferStorage = sym(L, "glRenderbufferStorage");
    G.glFramebufferRenderbuffer = sym(L, "glFramebufferRenderbuffer");
    G.glCheckFramebufferStatus = sym(L, "glCheckFramebufferStatus");
    G.glCreateShader = sym(L, "glCreateShader");
    G.glShaderSource = sym(L, "glShaderSource");
    G.glCompileShader = sym(L, "glCompileShader");
    G.glGetShaderiv = sym(L, "glGetShaderiv");
    G.glGetShaderInfoLog = sym(L, "glGetShaderInfoLog");
    G.glDeleteShader = sym(L, "glDeleteShader");
    G.glCreateProgram = sym(L, "glCreateProgram");
    G.glAttachShader = sym(L, "glAttachShader");
    G.glBindAttribLocation = sym(L, "glBindAttribLocation");
    G.glLinkProgram = sym(L, "glLinkProgram");
    G.glGetProgramiv = sym(L, "glGetProgramiv");
    G.glGetProgramInfoLog = sym(L, "glGetProgramInfoLog");
    G.glDeleteProgram = sym(L, "glDeleteProgram");
    G.glUseProgram = sym(L, "glUseProgram");
    G.glGetAttribLocation = sym(L, "glGetAttribLocation");
    G.glGetUniformLocation = sym(L, "glGetUniformLocation");
    G.glUniform1f = sym(L, "glUniform1f");
    G.glUniform1i = sym(L, "glUniform1i");
    G.glUniform3f = sym(L, "glUniform3f");
    G.glUniformMatrix4fv = sym(L, "glUniformMatrix4fv");
    G.glGenBuffers = sym(L, "glGenBuffers");
    G.glDeleteBuffers = sym(L, "glDeleteBuffers");
    G.glBindBuffer = sym(L, "glBindBuffer");
    G.glBufferData = sym(L, "glBufferData");
    G.glVertexAttribPointer = sym(L, "glVertexAttribPointer");
    G.glEnableVertexAttribArray = sym(L, "glEnableVertexAttribArray");
    G.glDisableVertexAttribArray = sym(L, "glDisableVertexAttribArray");
    G.glDrawArrays = sym(L, "glDrawArrays");
    G.glReadPixels = sym(L, "glReadPixels");
    G.glFinish = sym(L, "glFinish");

    /* simbolos minimos do passe de compatibilidade */
    bool base = G.eglGetDisplay && G.eglInitialize && G.eglChooseConfig && G.eglCreatePbufferSurface &&
           G.eglCreateContext && G.eglMakeCurrent && G.glCreateShader && G.glShaderSource &&
           G.glCompileShader && G.glCreateProgram && G.glAttachShader && G.glLinkProgram &&
           G.glUseProgram && G.glGenTextures && G.glTexImage2D && G.glGenFramebuffers &&
           G.glFramebufferTexture2D && G.glDrawArrays && G.glReadPixels && G.glVertexAttribPointer;
    if (!base) return false;
    return true;
}

/* fullscreen quad passthrough */
static const char* VS =
    "attribute vec2 a_pos;\n"
    "attribute vec2 a_uv;\n"
    "varying vec2 v_uv;\n"
    "void main(){ v_uv = a_uv; gl_Position = vec4(a_pos, 0.0, 1.0); }\n";
static const char* FS =
    "precision mediump float;\n"
    "varying vec2 v_uv;\n"
    "uniform sampler2D u_tex;\n"
    "void main(){ gl_FragColor = texture2D(u_tex, v_uv); }\n";

/* triangulo fullscreen (3 vertices cobrem a tela) */
static const GLfloat TRI[12] = {
    -1.0f, -1.0f,  0.0f, 0.0f,
     3.0f, -1.0f,  2.0f, 0.0f,
    -1.0f,  3.0f,  0.0f, 2.0f
};

static GLuint compile_shader(GLenum type, const char* src) {
    GLuint sh = G.glCreateShader(type);
    G.glShaderSource(sh, 1, (const GLchar* const*)&src, NULL);
    G.glCompileShader(sh);
    GLint ok = 0;
    if (G.glGetShaderiv) { G.glGetShaderiv(sh, GL_COMPILE_STATUS, &ok); if (!ok) { if (G.glDeleteShader) G.glDeleteShader(sh); return 0; } }
    return sh;
}

static bool gpu_setup_program(void) {
    GLuint vs = compile_shader(GL_VERTEX_SHADER, VS);
    GLuint fs = compile_shader(GL_FRAGMENT_SHADER, FS);
    if (!vs || !fs) { if (vs) G.glDeleteShader(vs); if (fs) G.glDeleteShader(fs); return false; }
    g_prog = G.glCreateProgram();
    G.glAttachShader(g_prog, vs);
    G.glAttachShader(g_prog, fs);
    G.glLinkProgram(g_prog);
    GLint ok = 0;
    if (G.glGetProgramiv) { G.glGetProgramiv(g_prog, GL_LINK_STATUS, &ok); if (!ok) return false; }
    G.glDeleteShader(vs);
    G.glDeleteShader(fs);
    return g_prog != 0;
}

static bool gpu_alloc_target(int w, int h) {
    if (w == g_w && h == g_h && g_tex_in && g_tex_out && g_fbo) return true;
    /* textura de entrada */
    if (!g_tex_in) G.glGenTextures(1, &g_tex_in);
    if (!g_tex_out) G.glGenTextures(1, &g_tex_out);
    if (!g_fbo) G.glGenFramebuffers(1, &g_fbo);

    G.glBindTexture(GL_TEXTURE_2D, g_tex_in);
    G.glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    G.glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    G.glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    G.glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    G.glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, w, h, 0, GL_RGBA, GL_UNSIGNED_BYTE, NULL);

    G.glBindTexture(GL_TEXTURE_2D, g_tex_out);
    G.glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    G.glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    G.glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    G.glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    G.glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, w, h, 0, GL_RGBA, GL_UNSIGNED_BYTE, NULL);

    G.glBindFramebuffer(GL_FRAMEBUFFER, g_fbo);
    G.glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, g_tex_out, 0);
    bool complete = G.glCheckFramebufferStatus
                    ? G.glCheckFramebufferStatus(GL_FRAMEBUFFER) == GL_FRAMEBUFFER_COMPLETE
                    : true;
    G.glBindFramebuffer(GL_FRAMEBUFFER, 0);

    free(g_up);   g_up = NULL;
    free(g_down); g_down = NULL;
    g_up   = (unsigned char*)malloc((size_t)w * (size_t)h * 4);
    g_down = (unsigned char*)malloc((size_t)w * (size_t)h * 4);
    if (!g_up || !g_down) return false;
    if (!complete) return false;

    g_w = w; g_h = h;
    return true;
}

/* NG_NEXUS_GLES_VERSION=2|3 forca a versao do contexto (testes) */
static int g_force_gles = 0;

/* tenta criar contexto EGL+GLES num display (ES3 primeiro, depois ES2) */
static bool try_egl_display(EGLDisplay d) {
    if (!d || !G.eglInitialize(d, NULL, NULL)) return false;
    if (G.eglBindAPI) G.eglBindAPI(EGL_OPENGL_ES_API);
    for (int ver = 3; ver >= 2; ver--) {
        if (g_force_gles && ver != g_force_gles) continue;
        EGLint cfgattr[] = {
            EGL_SURFACE_TYPE, EGL_PBUFFER_BIT,
            EGL_RENDERABLE_TYPE, ver >= 3 ? EGL_OPENGL_ES3_BIT : EGL_OPENGL_ES2_BIT,
            EGL_RED_SIZE, 8, EGL_GREEN_SIZE, 8, EGL_BLUE_SIZE, 8, EGL_ALPHA_SIZE, 8,
            EGL_NONE
        };
        EGLConfig cfg; EGLint ncfg = 0;
        if (!G.eglChooseConfig(d, cfgattr, &cfg, 1, &ncfg) || ncfg < 1) continue;
        EGLint pbattr[] = {EGL_WIDTH, 16, EGL_HEIGHT, 16, EGL_NONE};
        EGLSurface surf = G.eglCreatePbufferSurface(d, cfg, pbattr);
        if (!surf) continue;
        EGLint ctxattr[] = {EGL_CONTEXT_CLIENT_VERSION, ver, EGL_NONE};
        EGLContext ctx = G.eglCreateContext(d, cfg, EGL_NO_CONTEXT, ctxattr);
        if (!ctx) { if (G.eglDestroySurface) G.eglDestroySurface(d, surf); continue; }
        if (!G.eglMakeCurrent(d, surf, surf, ctx)) {
            if (G.eglDestroyContext) G.eglDestroyContext(d, ctx);
            if (G.eglDestroySurface) G.eglDestroySurface(d, surf);
            continue;
        }
        g_dpy = d; g_surf = surf; g_ctx = ctx;
        g_es3 = (ver >= 3);
        return true;
    }
    if (G.eglTerminate) G.eglTerminate(d);
    return false;
}

bool ng_gpu_init(int w, int h) {
    if (g_ready) return true;
    if (!load_libs()) return false;
    if (!load_syms()) return false;

    const char* fv = getenv("NG_NEXUS_GLES_VERSION");
    g_force_gles = (fv && (fv[0] == '2' || fv[0] == '3')) ? (fv[0] - '0') : 0;
    bool ok = false;
    /* No Termux/Android o display padrao as vezes falha (glvnd sem janela);
       EGL_PLATFORM_SURFACELESS_MESA funciona sem servidor grafico. */
    if (G.eglGetPlatformDisplay) {
        EGLDisplay p = G.eglGetPlatformDisplay(EGL_PLATFORM_SURFACELESS_MESA, NULL, NULL);
        if (p) ok = try_egl_display(p);
    }
    if (!ok) {
        EGLDisplay d = G.eglGetDisplay(EGL_DEFAULT_DISPLAY);
        if (d) ok = try_egl_display(d);
    }
    if (!ok) return false;

    if (G.glGetError) while (G.glGetError() != GL_NO_ERROR) {}

    /* info */
    const unsigned char* rend = G.glGetString ? G.glGetString(GL_RENDERER) : (const unsigned char*)"";
    const unsigned char* ver  = G.glGetString ? G.glGetString(GL_VERSION) : (const unsigned char*)"";
    snprintf(g_info, sizeof(g_info), "OpenGL ES: %s | %s",
             rend ? (const char*)rend : "?", ver ? (const char*)ver : "?");

    if (!gpu_setup_program()) { ng_gpu_shutdown(); return false; }
    if (w > 0 && h > 0 && !gpu_alloc_target(w, h)) { /* retentaremos no process */ }

    g_ready = true;
    return true;
}

/* ================================================================== */
/* Shaders de rasterizacao 3D (GLSL ES 1.00: roda em ES2 e ES3)       */
/* ================================================================== */

static const char* RVS =
    "precision highp float;\n"
    "attribute vec3 a_pos;\n"
    "attribute vec3 a_nrm;\n"
    "attribute vec4 a_col;\n"
    "uniform mat4 u_mvp;\n"
    "uniform mat4 u_model;\n"
    "uniform vec3 u_eye;\n"
    "uniform vec3 u_luz_dir;\n"
    "uniform vec3 u_luz_cor;\n"
    "uniform float u_luz_int;\n"
    "uniform vec3 u_amb;\n"
    "uniform float u_amb_int;\n"
    "uniform vec3 u_base;\n"
    "uniform float u_mat_ativo;\n"
    "uniform float u_difusa;\n"
    "uniform float u_spec_k;\n"
    "uniform float u_shininess;\n"
    "uniform float u_rim;\n"
    "uniform vec3 u_spec_rgb;\n"
    "varying vec4 v_base;\n"
    "varying vec3 v_light;\n"
    "varying vec4 v_extra;\n"
    "void main(){\n"
    "  vec3 wp = (u_model * vec4(a_pos, 1.0)).xyz;\n"
    "  vec3 n = normalize((u_model * vec4(a_nrm, 0.0)).xyz);\n"
    "  vec3 V = normalize(u_eye - wp);\n"
    "  if (dot(n, V) < 0.0) n = -n;\n"
    "  vec3 base = mix(a_col.rgb, u_base, u_mat_ativo);\n"
    "  vec3 L = normalize(-u_luz_dir);\n"
    "  float ndl = max(dot(n, L), 0.0);\n"
    "  vec3 lr = u_amb * u_amb_int;\n"
    "  if (ndl > 0.0) {\n"
    "    float sun_f = ndl * u_luz_int * u_difusa;\n"
    "    vec3 sr = sun_f * u_luz_cor;\n"
    "    vec3 H = normalize(L + V);\n"
    "    float spec = pow(max(dot(n, H), 0.0), u_shininess) * u_spec_k;\n"
    "    sr += spec * u_luz_cor * u_spec_rgb;\n"
    "    lr += sr;\n"
    "  }\n"
    "  if (u_rim > 0.0) {\n"
    "    float f = 1.0 - abs(dot(n, V));\n"
    "    f = f * f * f * u_rim;\n"
    "    lr += vec3(f);\n"
    "  }\n"
    "  lr = max(lr, vec3(0.1));\n"
    "  v_base = vec4(base, 1.0);\n"
    "  v_light = lr;\n"
    "  v_extra = vec4(ndl, 0.0, 0.0, 1.0);\n"
    "  gl_Position = u_mvp * vec4(a_pos, 1.0);\n"
    "}\n";

static const char* RFS_LAMBERT =
    "#ifdef GL_FRAGMENT_PRECISION_HIGH\n"
    "precision highp float;\n"
    "#else\n"
    "precision mediump float;\n"
    "#endif\n"
    "varying vec4 v_base;\n"
    "varying vec3 v_light;\n"
    "varying vec4 v_extra;\n"
    "uniform vec3 u_emis;\n"
    "vec3 tomap(vec3 x){\n"
    "  vec3 r = x * (2.51 * x + 0.03) / (x * (2.43 * x + 0.59) + 0.14);\n"
    "  return clamp(r, 0.0, 1.0);\n"
    "}\n"
    "void main(){\n"
    "  vec3 c = tomap(v_base.rgb * v_light) + u_emis;\n"
    "  c = clamp(c, 0.0, 1.0);\n"
    "  c = max(c, vec3(0.02));\n"
    "  gl_FragColor = vec4(c, 1.0);\n"
    "}\n";

static const char* RFS_TOON =
    "#ifdef GL_FRAGMENT_PRECISION_HIGH\n"
    "precision highp float;\n"
    "#else\n"
    "precision mediump float;\n"
    "#endif\n"
    "varying vec4 v_base;\n"
    "varying vec3 v_light;\n"
    "varying vec4 v_extra;\n"
    "uniform vec3 u_amb;\n"
    "uniform float u_amb_int;\n"
    "uniform vec3 u_luz_cor;\n"
    "uniform float u_luz_int;\n"
    "uniform vec3 u_emis;\n"
    "void main(){\n"
    "  float ndl = v_extra.x;\n"
    "  float band = ndl > 0.6 ? 1.0 : (ndl > 0.25 ? 0.65 : 0.35);\n"
    "  vec3 lit = u_amb * u_amb_int + vec3(band) * u_luz_cor * u_luz_int;\n"
    "  lit = max(lit, vec3(0.1));\n"
    "  vec3 c = v_base.rgb * lit + u_emis;\n"
    "  c = clamp(c, 0.0, 1.0);\n"
    "  c = max(c, vec3(0.02));\n"
    "  gl_FragColor = vec4(c, 1.0);\n"
    "}\n";

static const char* RFS_EMISSIVE =
    "#ifdef GL_FRAGMENT_PRECISION_HIGH\n"
    "precision highp float;\n"
    "#else\n"
    "precision mediump float;\n"
    "#endif\n"
    "varying vec4 v_base;\n"
    "varying vec3 v_light;\n"
    "varying vec4 v_extra;\n"
    "uniform vec3 u_amb;\n"
    "uniform float u_amb_int;\n"
    "uniform vec3 u_emis;\n"
    "void main(){\n"
    "  vec3 amb = max(u_amb * u_amb_int, vec3(0.1));\n"
    "  vec3 c = u_emis + v_base.rgb * amb;\n"
    "  c = clamp(c, 0.0, 1.0);\n"
    "  c = max(c, vec3(0.02));\n"
    "  gl_FragColor = vec4(c, 1.0);\n"
    "}\n";

static void raster_query_uniforms(RasterProgram* p) {
    GLuint pr = p->prog;
    p->u.u_mvp = G.glGetUniformLocation(pr, "u_mvp");
    p->u.u_model = G.glGetUniformLocation(pr, "u_model");
    p->u.u_eye = G.glGetUniformLocation(pr, "u_eye");
    p->u.u_luz_dir = G.glGetUniformLocation(pr, "u_luz_dir");
    p->u.u_luz_cor = G.glGetUniformLocation(pr, "u_luz_cor");
    p->u.u_luz_int = G.glGetUniformLocation(pr, "u_luz_int");
    p->u.u_amb = G.glGetUniformLocation(pr, "u_amb");
    p->u.u_amb_int = G.glGetUniformLocation(pr, "u_amb_int");
    p->u.u_base = G.glGetUniformLocation(pr, "u_base");
    p->u.u_mat_ativo = G.glGetUniformLocation(pr, "u_mat_ativo");
    p->u.u_difusa = G.glGetUniformLocation(pr, "u_difusa");
    p->u.u_spec_k = G.glGetUniformLocation(pr, "u_spec_k");
    p->u.u_shininess = G.glGetUniformLocation(pr, "u_shininess");
    p->u.u_rim = G.glGetUniformLocation(pr, "u_rim");
    p->u.u_spec_rgb = G.glGetUniformLocation(pr, "u_spec_rgb");
    p->u.u_emis = G.glGetUniformLocation(pr, "u_emis");
}

static bool raster_build_program(int idx, const char* fs_src) {
    GLuint vs = compile_shader(GL_VERTEX_SHADER, RVS);
    GLuint fs = compile_shader(GL_FRAGMENT_SHADER, fs_src);
    if (!vs || !fs) {
        if (vs && G.glDeleteShader) G.glDeleteShader(vs);
        if (fs && G.glDeleteShader) G.glDeleteShader(fs);
        snprintf(g_raster_msg, sizeof(g_raster_msg), "falha ao compilar shader %d", idx);
        return false;
    }
    GLuint pr = G.glCreateProgram();
    if (!pr) { G.glDeleteShader(vs); G.glDeleteShader(fs); return false; }
    G.glAttachShader(pr, vs);
    G.glAttachShader(pr, fs);
    if (G.glBindAttribLocation) {
        G.glBindAttribLocation(pr, 0, "a_pos");
        G.glBindAttribLocation(pr, 1, "a_nrm");
        G.glBindAttribLocation(pr, 2, "a_col");
    }
    G.glLinkProgram(pr);
    GLint ok = 0;
    if (G.glGetProgramiv) G.glGetProgramiv(pr, GL_LINK_STATUS, &ok);
    G.glDeleteShader(vs);
    G.glDeleteShader(fs);
    if (!ok) {
        if (G.glGetProgramInfoLog) {
            char log[160] = {0};
            G.glGetProgramInfoLog(pr, sizeof(log) - 1, NULL, log);
            snprintf(g_raster_msg, sizeof(g_raster_msg), "falha ao linkar shader %d: %.90s", idx, log);
        } else {
            snprintf(g_raster_msg, sizeof(g_raster_msg), "falha ao linkar shader %d", idx);
        }
        if (G.glDeleteProgram) G.glDeleteProgram(pr);
        return false;
    }
    g_rprog[idx].prog = pr;
    raster_query_uniforms(&g_rprog[idx]);
    return true;
}

static void raster_release_target(void) {
    if (g_rfbo && G.glDeleteFramebuffers) G.glDeleteFramebuffers(1, &g_rfbo);
    if (g_rcolor && G.glDeleteTextures) G.glDeleteTextures(1, &g_rcolor);
    if (g_rdepth_tex && G.glDeleteTextures) G.glDeleteTextures(1, &g_rdepth_tex);
    if (g_rdepth_rb && G.glDeleteRenderbuffers) G.glDeleteRenderbuffers(1, &g_rdepth_rb);
    g_rfbo = g_rcolor = g_rdepth_tex = g_rdepth_rb = 0;
    g_rw = g_rh = 0;
    free(g_r_up); g_r_up = NULL;
    free(g_r_down); g_r_down = NULL;
    free(g_r_depth_up); g_r_depth_up = NULL;
    free(g_r_depth_down); g_r_depth_down = NULL;
    free(g_r_depth16_up); g_r_depth16_up = NULL;
    free(g_r_depth16_down); g_r_depth16_down = NULL;
}

static void raster_release_vbos(void) {
    if (g_vbos && G.glDeleteBuffers) {
        for (size_t i = 0; i < g_vbos_n; i++)
            if (g_vbos[i].vbo) G.glDeleteBuffers(1, &g_vbos[i].vbo);
    }
    free(g_vbos); g_vbos = NULL;
    g_vbos_n = g_vbos_cap = 0;
}

static void raster_cleanup(void) {
    if (g_ready) {
        raster_release_target();
        raster_release_vbos();
        for (int i = 0; i < 3; i++) {
            if (g_rprog[i].prog && G.glDeleteProgram) G.glDeleteProgram(g_rprog[i].prog);
            g_rprog[i].prog = 0;
        }
    } else {
        free(g_r_up); g_r_up = NULL;
        free(g_r_down); g_r_down = NULL;
        free(g_r_depth_up); g_r_depth_up = NULL;
        free(g_r_depth_down); g_r_depth_down = NULL;
        free(g_r_depth16_up); g_r_depth16_up = NULL;
        free(g_r_depth16_down); g_r_depth16_down = NULL;
        free(g_vbos); g_vbos = NULL;
        g_vbos_n = g_vbos_cap = 0;
    }
    free(g_q); g_q = NULL;
    g_q_n = g_q_cap = 0;
    g_raster_tried = false;
    g_raster_ok = false;
    g_raster_failed = false;
    snprintf(g_raster_msg, sizeof(g_raster_msg), "nao inicializado");
}

static bool raster_init(void) {
    if (g_raster_tried) return g_raster_ok;
    g_raster_tried = true;
    if (!g_ready) { snprintf(g_raster_msg, sizeof(g_raster_msg), "contexto OpenGL ES ausente"); return false; }
    bool need = G.glEnable && G.glDisable && G.glDepthFunc && G.glDepthMask && G.glScissor &&
                G.glGenBuffers && G.glBindBuffer && G.glBufferData && G.glDeleteBuffers &&
                G.glEnableVertexAttribArray && G.glDisableVertexAttribArray &&
                G.glUniformMatrix4fv && G.glUniform1f && G.glUniform3f &&
                G.glGetUniformLocation && G.glUseProgram && G.glGetError;
    if (!need) {
        snprintf(g_raster_msg, sizeof(g_raster_msg), "funcoes GLES de rasterizacao ausentes no loader");
        return false;
    }
    if (G.glGetError) while (G.glGetError() != GL_NO_ERROR) {}
    if (!raster_build_program(0, RFS_LAMBERT) ||
        !raster_build_program(1, RFS_TOON) ||
        !raster_build_program(2, RFS_EMISSIVE)) {
        for (int i = 0; i < 3; i++) {
            if (g_rprog[i].prog && G.glDeleteProgram) G.glDeleteProgram(g_rprog[i].prog);
            g_rprog[i].prog = 0;
        }
        return false;
    }
    const unsigned char* exts = G.glGetString ? G.glGetString(GL_EXTENSIONS) : NULL;
    /* Confia na versao realmente negociada no EGL (Mesa reporta o maior
       suportado em GL_VERSION mesmo para contexto ES 2.0). */
    bool is_es3 = g_es3;
    bool has_depth_tex = exts && strstr((const char*)exts, "GL_OES_depth_texture") != NULL;
    /* Textura de profundidade obrigatoria: sem ela a sincronizacao z CPU<->GPU
       nao e possivel e os desenhos GPU poderiam cobrir os da CPU de forma
       errada, entao desativamos a rasterizacao GPU honestamente. */
    if (is_es3) {
        g_rdepth_mode = 1;
    } else if (has_depth_tex) {
        g_rdepth_mode = 2;
    } else {
        snprintf(g_raster_msg, sizeof(g_raster_msg),
                 "OpenGL ES 2 sem GL_OES_depth_texture: sincronizacao de profundidade indisponivel; usando CPU");
        return false;
    }
    g_raster_ok = true;
    snprintf(g_raster_msg, sizeof(g_raster_msg), "ok");
    return true;
}

const char* ng_gles_raster_motivo(void) { return g_raster_msg; }

bool ng_gles_raster_ativo(void) {
    if (!g_ready) return false;
    if (!raster_init()) return false;
    return g_raster_ok && !g_raster_failed;
}

bool ng_gles_raster_pendente(void) { return g_q_n > 0; }

void ng_gles_raster_limpar_fila(void) { g_q_n = 0; }
void ng_gles_raster_limpar_profundidade(void) { /* o alvo e re-sincronizado a cada flush */ }

bool ng_gles_raster_malha(int malha_id, const NGNexusVertice3D* verts, size_t n_verts,
                          uintptr_t* out_vbo, size_t* out_n) {
    if (!ng_gles_raster_ativo() || !verts || n_verts < 3 || !out_vbo || !out_n) return false;
    if (malha_id <= 0) return false;
    for (size_t i = 0; i < g_vbos_n; i++) {
        if (g_vbos[i].malha_id == malha_id) {
            if (g_vbos[i].vbo && g_vbos[i].n_verts == n_verts) {
                *out_vbo = (uintptr_t)g_vbos[i].vbo;
                *out_n = n_verts;
                return true;
            }
            /* malha mudou de tamanho: recria o buffer */
            if (g_vbos[i].vbo && G.glDeleteBuffers) G.glDeleteBuffers(1, &g_vbos[i].vbo);
            g_vbos[i].vbo = 0;
            break;
        }
    }
    GLuint vbo = 0;
    G.glGenBuffers(1, &vbo);
    if (!vbo) return false;
    if (G.glGetError) while (G.glGetError() != GL_NO_ERROR) {}
    G.glBindBuffer(GL_ARRAY_BUFFER, vbo);
    G.glBufferData(GL_ARRAY_BUFFER, (GLsizeiptr)(n_verts * sizeof(NGNexusVertice3D)),
                   verts, GL_STATIC_DRAW);
    G.glBindBuffer(GL_ARRAY_BUFFER, 0);
    if (G.glGetError && G.glGetError() != GL_NO_ERROR) {
        if (G.glDeleteBuffers) G.glDeleteBuffers(1, &vbo);
        return false;
    }
    for (size_t i = 0; i < g_vbos_n; i++) {
        if (g_vbos[i].malha_id == malha_id) {
            g_vbos[i].vbo = vbo;
            g_vbos[i].n_verts = n_verts;
            *out_vbo = (uintptr_t)vbo;
            *out_n = n_verts;
            return true;
        }
    }
    if (g_vbos_n == g_vbos_cap) {
        size_t nc = g_vbos_cap ? g_vbos_cap * 2 : 16;
        RasterVbo* p = (RasterVbo*)realloc(g_vbos, nc * sizeof(RasterVbo));
        if (!p) { if (G.glDeleteBuffers) G.glDeleteBuffers(1, &vbo); return false; }
        g_vbos = p;
        g_vbos_cap = nc;
    }
    g_vbos[g_vbos_n].malha_id = malha_id;
    g_vbos[g_vbos_n].vbo = vbo;
    g_vbos[g_vbos_n].n_verts = n_verts;
    g_vbos_n++;
    *out_vbo = (uintptr_t)vbo;
    *out_n = n_verts;
    return true;
}

void ng_gles_raster_invalidar_malha(int malha_id) {
    for (size_t i = 0; i < g_vbos_n; i++) {
        if (g_vbos[i].malha_id == malha_id) {
            if (g_vbos[i].vbo && G.glDeleteBuffers) G.glDeleteBuffers(1, &g_vbos[i].vbo);
            g_vbos[i] = g_vbos[g_vbos_n - 1];
            g_vbos_n--;
            return;
        }
    }
}

bool ng_gles_raster_enfileirar(const NGNexusGpuRasterCmd* cmd) {
    if (!cmd || !ng_gles_raster_ativo()) return false;
    if (g_q_n == g_q_cap) {
        size_t nc = g_q_cap ? g_q_cap * 2 : 32;
        NGNexusGpuRasterCmd* p = (NGNexusGpuRasterCmd*)realloc(g_q, nc * sizeof(NGNexusGpuRasterCmd));
        if (!p) return false;
        g_q = p;
        g_q_cap = nc;
    }
    g_q[g_q_n++] = *cmd;
    return true;
}

static bool raster_ensure_target(int w, int h) {
    if (w <= 0 || h <= 0) return false;
    if (g_rfbo && g_rcolor && w == g_rw && h == g_rh) return true;
    raster_release_target();
    if (G.glGetError) while (G.glGetError() != GL_NO_ERROR) {}

    G.glGenTextures(1, &g_rcolor);
    if (!g_rcolor) return false;
    G.glBindTexture(GL_TEXTURE_2D, g_rcolor);
    G.glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    G.glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    G.glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    G.glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    G.glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, w, h, 0, GL_RGBA, GL_UNSIGNED_BYTE, NULL);

    if (g_rdepth_mode == 1) {
        G.glGenTextures(1, &g_rdepth_tex);
        if (!g_rdepth_tex) { raster_release_target(); return false; }
        G.glBindTexture(GL_TEXTURE_2D, g_rdepth_tex);
        G.glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
        G.glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
        G.glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        G.glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
        G.glTexImage2D(GL_TEXTURE_2D, 0, GL_DEPTH_COMPONENT32F, w, h, 0,
                       GL_DEPTH_COMPONENT, GL_FLOAT, NULL);
    } else { /* modo 2: ES2 + GL_OES_depth_texture */
        G.glGenTextures(1, &g_rdepth_tex);
        if (!g_rdepth_tex) { raster_release_target(); return false; }
        G.glBindTexture(GL_TEXTURE_2D, g_rdepth_tex);
        G.glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
        G.glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
        G.glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        G.glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
        G.glTexImage2D(GL_TEXTURE_2D, 0, GL_DEPTH_COMPONENT16, w, h, 0,
                       GL_DEPTH_COMPONENT, GL_UNSIGNED_SHORT, NULL);
    }

    G.glGenFramebuffers(1, &g_rfbo);
    if (!g_rfbo) { raster_release_target(); return false; }
    G.glBindFramebuffer(GL_FRAMEBUFFER, g_rfbo);
    G.glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, g_rcolor, 0);
    G.glFramebufferTexture2D(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_TEXTURE_2D, g_rdepth_tex, 0);
    bool complete = G.glCheckFramebufferStatus
                    ? G.glCheckFramebufferStatus(GL_FRAMEBUFFER) == GL_FRAMEBUFFER_COMPLETE
                    : true;
    G.glBindFramebuffer(GL_FRAMEBUFFER, 0);
    if (!complete) {
        snprintf(g_raster_msg, sizeof(g_raster_msg), "FBO incompleto (0x%x)",
                 (unsigned)(G.glCheckFramebufferStatus ? G.glCheckFramebufferStatus(GL_FRAMEBUFFER) : 0));
        raster_release_target();
        return false;
    }

    size_t n = (size_t)w * (size_t)h;
    g_r_up = (unsigned char*)malloc(n * 4);
    g_r_down = (unsigned char*)malloc(n * 4);
    if (g_rdepth_mode == 1) {
        g_r_depth_up = (float*)malloc(n * sizeof(float));
        g_r_depth_down = (float*)malloc(n * sizeof(float));
        if (!g_r_depth_up || !g_r_depth_down) { raster_release_target(); return false; }
    } else if (g_rdepth_mode == 2) {
        g_r_depth16_up = (unsigned short*)malloc(n * sizeof(unsigned short));
        g_r_depth16_down = (unsigned short*)malloc(n * sizeof(unsigned short));
        if (!g_r_depth16_up || !g_r_depth16_down) { raster_release_target(); return false; }
    } else {
        raster_release_target();
        snprintf(g_raster_msg, sizeof(g_raster_msg), "profundidade GPU indisponivel");
        return false;
    }
    if (!g_r_up || !g_r_down) {
        raster_release_target();
        return false;
    }
    g_rw = w; g_rh = h;
    return true;
}

static void set_u1(RasterUniforms* u, GLint loc, GLfloat v) {
    (void)u; if (loc >= 0) G.glUniform1f(loc, v);
}
static void set_u3(RasterUniforms* u, GLint loc, float x, float y, float z) {
    (void)u; if (loc >= 0) G.glUniform3f(loc, x, y, z);
}
static void set_m4(RasterUniforms* u, GLint loc, const NGNexusMat4* m) {
    (void)u; if (loc >= 0) G.glUniformMatrix4fv(loc, 1, GL_FALSE, m->m);
}

bool ng_gles_raster_flush(NGNexusCtx* ctx) {
    if (g_q_n == 0) return true;
    if (!ctx || !ctx->fb || ctx->fb_l <= 0 || ctx->fb_a <= 0) {
        g_q_n = 0;
        return false;
    }
    if (!g_raster_ok || g_raster_failed || !g_ready) {
        g_q_n = 0;
        return false;
    }
    const int w = ctx->fb_l, h = ctx->fb_a;
    size_t npix = (size_t)w * (size_t)h;
    if (!raster_ensure_target(w, h)) {
        snprintf(g_raster_msg, sizeof(g_raster_msg), "alvo GPU indisponivel %dx%d", w, h);
        g_raster_failed = true;
        g_q_n = 0;
        return false;
    }
    if (G.glGetError) while (G.glGetError() != GL_NO_ERROR) {}

    /* 1. Sincroniza cor (fb) e profundidade (zbuf) do CPU -> texturas GPU. */
    for (size_t i = 0; i < npix; i++) {
        uint32_t p = ctx->fb[i];
        g_r_up[i * 4 + 0] = (unsigned char)((p >> 16) & 0xFF);
        g_r_up[i * 4 + 1] = (unsigned char)((p >> 8) & 0xFF);
        g_r_up[i * 4 + 2] = (unsigned char)(p & 0xFF);
        g_r_up[i * 4 + 3] = (unsigned char)((p >> 24) & 0xFF);
    }
    G.glBindTexture(GL_TEXTURE_2D, g_rcolor);
    G.glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, w, h, 0, GL_RGBA, GL_UNSIGNED_BYTE, g_r_up);
    {
        bool zdim = ctx->zbuf && ctx->zbuf_l == w && ctx->zbuf_a == h;
        if (g_rdepth_mode == 1) {
            for (size_t i = 0; i < npix; i++) {
                float z = zdim ? ctx->zbuf[i] : 1.0e30f;
                float d = (z > 1.0f) ? 1.0f : ((z + 1.0f) * 0.5f);
                if (d < 0.0f) d = 0.0f;
                if (d > 1.0f) d = 1.0f;
                g_r_depth_up[i] = d;
            }
            G.glBindTexture(GL_TEXTURE_2D, g_rdepth_tex);
            G.glTexImage2D(GL_TEXTURE_2D, 0, GL_DEPTH_COMPONENT32F, w, h, 0,
                           GL_DEPTH_COMPONENT, GL_FLOAT, g_r_depth_up);
        } else {
            for (size_t i = 0; i < npix; i++) {
                float z = zdim ? ctx->zbuf[i] : 1.0e30f;
                float d = (z > 1.0f) ? 1.0f : ((z + 1.0f) * 0.5f);
                if (d < 0.0f) d = 0.0f;
                if (d > 1.0f) d = 1.0f;
                g_r_depth16_up[i] = (unsigned short)(d * 65535.0f + 0.5f);
            }
            G.glBindTexture(GL_TEXTURE_2D, g_rdepth_tex);
            G.glTexImage2D(GL_TEXTURE_2D, 0, GL_DEPTH_COMPONENT16, w, h, 0,
                           GL_DEPTH_COMPONENT, GL_UNSIGNED_SHORT, g_r_depth16_up);
        }
    }

    G.glBindFramebuffer(GL_FRAMEBUFFER, g_rfbo);
    G.glViewport(0, 0, w, h);
    G.glDisable(GL_SCISSOR_TEST);
    G.glDisable(GL_CULL_FACE);
    G.glDisable(GL_BLEND);
    G.glEnable(GL_DEPTH_TEST);
    G.glDepthFunc(GL_LESS);
    G.glDepthMask(GL_TRUE);
    /* o conteudo de profundidade ja e carregado pelo upload acima; limpar so se faltar */
    if (g_rdepth_mode == 0) {
        if (G.glClearDepthf) G.glClearDepthf(1.0f);
        G.glClear(GL_DEPTH_BUFFER_BIT);
    }

    /* 2. Executa os comandos acumulados. */
    for (size_t ci = 0; ci < g_q_n; ci++) {
        const NGNexusGpuRasterCmd* c = &g_q[ci];
        if (!c->vbo || c->n_verts < 3) continue;
        int x0 = c->clip_x, y0 = c->clip_y;
        int x1 = c->clip_x + c->clip_l, y1 = c->clip_y + c->clip_a;
        if (c->clip_l <= 0 || c->clip_a <= 0) continue;
        if (x0 < 0) x0 = 0;
        if (y0 < 0) y0 = 0;
        if (x1 > w) x1 = w;
        if (y1 > h) y1 = h;
        if (x0 >= x1 || y0 >= y1) continue;
        G.glViewport(x0, h - y1, x1 - x0, y1 - y0);
        G.glEnable(GL_SCISSOR_TEST);
        G.glScissor(x0, h - y1, x1 - x0, y1 - y0);
        if (c->culling) {
            G.glEnable(GL_CULL_FACE);
            G.glCullFace(GL_BACK);
            G.glFrontFace(GL_CCW);
        } else {
            G.glDisable(GL_CULL_FACE);
        }

        int si = c->mat_shader;
        if (si < 0 || si > 2) si = 0;
        RasterProgram* p = &g_rprog[si];
        RasterUniforms* u = &p->u;
        G.glUseProgram(p->prog);
        set_m4(u, u->u_mvp, &c->mvp);
        set_m4(u, u->u_model, &c->modelo);
        set_u3(u, u->u_eye, c->eye.x, c->eye.y, c->eye.z);
        set_u3(u, u->u_luz_dir, c->luz_dir.x, c->luz_dir.y, c->luz_dir.z);
        set_u3(u, u->u_luz_cor, c->luz_cor.r / 255.0f, c->luz_cor.g / 255.0f, c->luz_cor.b / 255.0f);
        set_u1(u, u->u_luz_int, c->luz_intensidade);
        set_u3(u, u->u_amb, c->ambiente.r / 255.0f, c->ambiente.g / 255.0f, c->ambiente.b / 255.0f);
        set_u1(u, u->u_amb_int, c->ambiente_intensidade);
        set_u3(u, u->u_base, c->mat_cor.r / 255.0f, c->mat_cor.g / 255.0f, c->mat_cor.b / 255.0f);
        set_u1(u, u->u_mat_ativo, c->mat_ativo ? 1.0f : 0.0f);
        set_u1(u, u->u_difusa, c->difusa);
        set_u1(u, u->u_spec_k, c->spec_k);
        set_u1(u, u->u_shininess, c->shininess > 0.0f ? c->shininess : 1.0f);
        set_u1(u, u->u_rim, c->rim);
        set_u3(u, u->u_spec_rgb, c->spec_r, c->spec_g, c->spec_b);
        set_u3(u, u->u_emis, c->emis_r, c->emis_g, c->emis_b);

        G.glBindBuffer(GL_ARRAY_BUFFER, (GLuint)c->vbo);
        G.glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, (GLsizei)sizeof(NGNexusVertice3D),
                                (const void*)offsetof(NGNexusVertice3D, x));
        G.glEnableVertexAttribArray(0);
        G.glVertexAttribPointer(1, 3, GL_FLOAT, GL_FALSE, (GLsizei)sizeof(NGNexusVertice3D),
                                (const void*)offsetof(NGNexusVertice3D, nx));
        G.glEnableVertexAttribArray(1);
        G.glVertexAttribPointer(2, 4, GL_UNSIGNED_BYTE, GL_TRUE, (GLsizei)sizeof(NGNexusVertice3D),
                                (const void*)offsetof(NGNexusVertice3D, r));
        G.glEnableVertexAttribArray(2);
        G.glDrawArrays(GL_TRIANGLES, 0, (GLsizei)c->n_verts);
    }

    /* 3. Readback: cor (com flip vertical: linha 0 do FBO = base) e depth. */
    if (G.glFinish) G.glFinish();
    G.glReadPixels(0, 0, w, h, GL_RGBA, GL_UNSIGNED_BYTE, g_r_down);
    if (g_rdepth_mode == 1) {
        G.glReadPixels(0, 0, w, h, GL_DEPTH_COMPONENT, GL_FLOAT, g_r_depth_down);
    } else if (g_rdepth_mode == 2) {
        G.glReadPixels(0, 0, w, h, GL_DEPTH_COMPONENT, GL_UNSIGNED_SHORT, g_r_depth16_down);
    }
    GLenum gerr = G.glGetError ? G.glGetError() : GL_NO_ERROR;
    G.glDisableVertexAttribArray(0);
    G.glDisableVertexAttribArray(1);
    G.glDisableVertexAttribArray(2);
    G.glBindBuffer(GL_ARRAY_BUFFER, 0);
    G.glDisable(GL_SCISSOR_TEST);
    G.glDisable(GL_CULL_FACE);
    G.glDisable(GL_DEPTH_TEST);
    G.glDisable(GL_BLEND);
    G.glBindFramebuffer(GL_FRAMEBUFFER, 0);

    if (gerr != GL_NO_ERROR) {
        g_q_n = 0;
        snprintf(g_raster_msg, sizeof(g_raster_msg), "erro GLES 0x%x na rasterizacao GPU", (unsigned)gerr);
        g_raster_failed = true;
        return false;
    }

    for (int y = 0; y < h; y++) {
        size_t srcrow = (size_t)(h - 1 - y) * (size_t)w;
        size_t dstrow = (size_t)y * (size_t)w;
        for (int x = 0; x < w; x++) {
            const unsigned char* q = &g_r_down[(srcrow + (size_t)x) * 4];
            ctx->fb[dstrow + (size_t)x] =
                ((uint32_t)q[3] << 24) | ((uint32_t)q[0] << 16) |
                ((uint32_t)q[1] << 8) | (uint32_t)q[2];
        }
    }
    if (g_rdepth_mode != 0 && ctx->zbuf && ctx->zbuf_l == w && ctx->zbuf_a == h) {
        for (int y = 0; y < h; y++) {
            size_t srcrow = (size_t)(h - 1 - y) * (size_t)w;
            size_t dstrow = (size_t)y * (size_t)w;
            for (int x = 0; x < w; x++) {
                float d;
                if (g_rdepth_mode == 1) {
                    d = g_r_depth_down[srcrow + (size_t)x];
                } else {
                    d = (float)g_r_depth16_down[srcrow + (size_t)x] / 65535.0f;
                }
                ctx->zbuf[dstrow + (size_t)x] = (d >= 0.99999f) ? 1.0e30f : (d * 2.0f - 1.0f);
            }
        }
    }

    g_q_n = 0;
    return true;
}

bool ng_gpu_ready(void) { return g_ready; }
const char* ng_gpu_info(void) { return g_info; }

void ng_gpu_shutdown(void) {
    raster_cleanup();
    if (g_ready) {
        if (g_tex_in && G.glDeleteTextures) G.glDeleteTextures(1, &g_tex_in);
        if (g_tex_out && G.glDeleteTextures) G.glDeleteTextures(1, &g_tex_out);
        if (g_fbo && G.glDeleteFramebuffers) G.glDeleteFramebuffers(1, &g_fbo);
        if (g_prog && G.glDeleteProgram) G.glDeleteProgram(g_prog);
    }
    g_tex_in = g_tex_out = g_fbo = g_prog = 0;
    g_w = g_h = 0;
    free(g_up); g_up = NULL;
    free(g_down); g_down = NULL;
    if (g_dpy) {
        if (G.eglMakeCurrent) G.eglMakeCurrent(g_dpy, NULL, NULL, NULL);
        if (g_ctx && G.eglDestroyContext) G.eglDestroyContext(g_dpy, g_ctx);
        if (g_surf && G.eglDestroySurface) G.eglDestroySurface(g_dpy, g_surf);
        if (G.eglTerminate) G.eglTerminate(g_dpy);
    }
    g_dpy = NULL; g_surf = NULL; g_ctx = NULL;
    g_es3 = false;
    g_ready = false;
}

bool ng_gpu_process(const uint32_t* src, int w, int h, uint32_t* dst) {
    if (!g_ready || !src || !dst || w <= 0 || h <= 0) return false;
    if (!gpu_alloc_target(w, h)) return false;

    size_t n = (size_t)w * (size_t)h;
    /* 0xAARRGGBB -> RGBA8 (memoria) */
    for (size_t i = 0; i < n; i++) {
        uint32_t p = src[i];
        g_up[i * 4 + 0] = (unsigned char)((p >> 16) & 0xFF);  /* R */
        g_up[i * 4 + 1] = (unsigned char)((p >> 8) & 0xFF);   /* G */
        g_up[i * 4 + 2] = (unsigned char)(p & 0xFF);          /* B */
        g_up[i * 4 + 3] = (unsigned char)((p >> 24) & 0xFF);  /* A */
    }

    /* upload */
    G.glBindTexture(GL_TEXTURE_2D, g_tex_in);
    G.glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, w, h, 0, GL_RGBA, GL_UNSIGNED_BYTE, g_up);

    /* render-to-texture na GPU */
    G.glBindFramebuffer(GL_FRAMEBUFFER, g_fbo);
    if (G.glDisable) {
        G.glDisable(GL_SCISSOR_TEST);
        G.glDisable(GL_CULL_FACE);
        G.glDisable(GL_DEPTH_TEST);
        G.glDisable(GL_BLEND);
    }
    G.glViewport(0, 0, w, h);
    if (G.glClearColor) G.glClearColor(0.0f, 0.0f, 0.0f, 0.0f);
    if (G.glClear) G.glClear(GL_COLOR_BUFFER_BIT);
    G.glUseProgram(g_prog);
    if (G.glActiveTexture) G.glActiveTexture(GL_TEXTURE0);
    G.glBindTexture(GL_TEXTURE_2D, g_tex_in);
    GLint u_tex = G.glGetUniformLocation ? G.glGetUniformLocation(g_prog, "u_tex") : -1;
    if (u_tex >= 0 && G.glUniform1i) G.glUniform1i(u_tex, 0);

    GLint a_pos = G.glGetAttribLocation(g_prog, "a_pos");
    GLint a_uv  = G.glGetAttribLocation(g_prog, "a_uv");
    /* TRI interleaved: pos(2) uv(2); garante buffer 0 ligado para ponteiro cliente */
    if (G.glBindBuffer) G.glBindBuffer(GL_ARRAY_BUFFER, 0);
    G.glVertexAttribPointer((GLuint)a_pos, 2, GL_FLOAT, GL_FALSE, 4 * sizeof(GLfloat), (const void*)&TRI[0]);
    G.glEnableVertexAttribArray((GLuint)a_pos);
    G.glVertexAttribPointer((GLuint)a_uv, 2, GL_FLOAT, GL_FALSE, 4 * sizeof(GLfloat), (const void*)&TRI[2]);
    G.glEnableVertexAttribArray((GLuint)a_uv);
    G.glDrawArrays(GL_TRIANGLES, 0, 3);
    if (G.glFinish) G.glFinish();

    /* readback */
    G.glReadPixels(0, 0, w, h, GL_RGBA, GL_UNSIGNED_BYTE, g_down);
    G.glBindFramebuffer(GL_FRAMEBUFFER, 0);
    if (G.glDisableVertexAttribArray) {
        if (a_pos >= 0) G.glDisableVertexAttribArray((GLuint)a_pos);
        if (a_uv >= 0) G.glDisableVertexAttribArray((GLuint)a_uv);
    }

    /* RGBA8 -> 0xAARRGGBB (o pipeline GPU ja preserva a orientacao da fonte) */
    for (size_t i = 0; i < n; i++) {
        unsigned char r = g_down[i * 4 + 0], g = g_down[i * 4 + 1],
                      b = g_down[i * 4 + 2], a = g_down[i * 4 + 3];
        dst[i] = ((uint32_t)a << 24) | ((uint32_t)r << 16) | ((uint32_t)g << 8) | (uint32_t)b;
    }
    return true;
}

#endif /* !_WIN32 */
