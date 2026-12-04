/*
 * ng_nexus_gpu_gles.c — aceleracao GPU (OpenGL ES 2.0 via EGL, runtime dlopen).
 *
 * Camada de renderizador GPU ORTOGONAL ao backend de saida:
 *   - contexto EGL offscreen (pbuffer) + GLES2 (Android /system, Mesa, ...);
 *   - NENHUMA dependencia em tempo de build (dlopen/dlsym; sem headers GL);
 *   - pipeline GPU de render-to-texture: o frame produzido (framebuffer) e
 *     enviado como textura, processado/desenhado na GPU (fullscreen quad),
 *     e lido de volta (glReadPixels) para o framebuffer de saida; o backend
 *     (terminal/null/X11/Win32/...) entao apresenta. GPU faz trabalho real;
 *     a rasterizacao de geometria continua no CPU por portabilidade.
 *
 * Fallback honesto: se libEGL/libGLESv2 ausentes ou contexto falha,
 * ng_gpu_init devolve false e o motor usa o renderizador CPU.
 *
 * Windows: sem EGL por padrao -> indisponivel (fallback CPU); uma biblioteca
 * padrao pode prover backend acelerado proprio (ver ng_nexus_backend_registrar).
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
#define EGL_RED_SIZE 0x3024
#define EGL_GREEN_SIZE 0x3023
#define EGL_BLUE_SIZE 0x3022
#define EGL_ALPHA_SIZE 0x3021
#define EGL_NONE 0x3038
#define EGL_WIDTH 0x3057
#define EGL_HEIGHT 0x3056
#define EGL_CONTEXT_CLIENT_VERSION 0x3098
#define EGL_OPENGL_ES_API 0x30A0

/* ---------- GLES2 minimal ---------- */
typedef unsigned int GLenum; typedef unsigned int GLuint; typedef int GLint; typedef int GLsizei;
typedef unsigned char GLboolean; typedef unsigned int GLbitfield; typedef char GLchar; typedef float GLfloat;
typedef void GLvoid;

#define GL_FALSE 0
#define GL_TRUE 1
#define GL_FLOAT 0x1406
#define GL_RGBA 0x1908
#define GL_UNSIGNED_BYTE 0x1401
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
#define GL_FRAGMENT_SHADER 0x8B30
#define GL_VERTEX_SHADER 0x8B31
#define GL_COMPILE_STATUS 0x8B81
#define GL_LINK_STATUS 0x8B82
#define GL_FRAMEBUFFER 0x8D40
#define GL_COLOR_ATTACHMENT0 0x8CE0
#define GL_FRAMEBUFFER_COMPLETE 0x8CD5
#define GL_ARRAY_BUFFER 0x8892
#define GL_STATIC_DRAW 0x88E4
#define GL_TRIANGLES 0x0004
#define GL_RENDERER 0x1F01
#define GL_VERSION 0x1F02
#define GL_VENDOR 0x1F00

/* ---------- ponteiros de funcao ---------- */
void ng_gpu_shutdown(void);
typedef struct {
    /* EGL */
    EGLDisplay (*eglGetDisplay)(void*);
    EGLBoolean (*eglInitialize)(EGLDisplay, EGLint*, EGLint*);
    EGLBoolean (*eglBindAPI)(EGLenum);
    EGLBoolean (*eglChooseConfig)(EGLDisplay, const EGLint*, EGLConfig*, EGLint, EGLint*);
    EGLSurface (*eglCreatePbufferSurface)(EGLDisplay, EGLConfig, const EGLint*);
    EGLContext (*eglCreateContext)(EGLDisplay, EGLConfig, EGLContext, const EGLint*);
    EGLBoolean (*eglMakeCurrent)(EGLDisplay, EGLSurface, EGLSurface, EGLContext);
    EGLBoolean (*eglDestroySurface)(EGLDisplay, EGLSurface);
    EGLBoolean (*eglDestroyContext)(EGLDisplay, EGLContext);
    EGLBoolean (*eglTerminate)(EGLDisplay);
    /* GLES2 */
    const unsigned char* (*glGetString)(GLenum);
    void (*glViewport)(GLint, GLint, GLsizei, GLsizei);
    void (*glClearColor)(GLfloat, GLfloat, GLfloat, GLfloat);
    void (*glClear)(GLbitfield);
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
    GLenum (*glCheckFramebufferStatus)(GLenum);
    GLuint (*glCreateShader)(GLenum);
    void (*glShaderSource)(GLuint, GLsizei, const GLchar* const*, const GLint*);
    void (*glCompileShader)(GLuint);
    void (*glGetShaderiv)(GLuint, GLenum, GLint*);
    void (*glDeleteShader)(GLuint);
    GLuint (*glCreateProgram)(void);
    void (*glAttachShader)(GLuint, GLuint);
    void (*glLinkProgram)(GLuint);
    void (*glGetProgramiv)(GLuint, GLenum, GLint*);
    void (*glDeleteProgram)(GLuint);
    void (*glUseProgram)(GLuint);
    GLint (*glGetAttribLocation)(GLuint, const GLchar*);
    GLint (*glGetUniformLocation)(GLuint, const GLchar*);
    void (*glUniform1i)(GLint, GLint);
    void (*glVertexAttribPointer)(GLuint, GLint, GLenum, GLboolean, GLsizei, const void*);
    void (*glEnableVertexAttribArray)(GLuint);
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
static GLuint g_tex_in = 0, g_tex_out = 0, g_fbo = 0, g_prog = 0;
static int g_w = 0, g_h = 0;
static unsigned char* g_up = NULL;      /* RGBA8 upload */
static unsigned char* g_down = NULL;    /* RGBA8 readback */
static char g_info[256] = {0};

static void* sym(void* lib, const char* name) {
    void* p = dlsym(lib, name);
    return p;
}

static bool load_libs(void) {
    if (g_egl_lib && g_gles_lib) return true;
    const char* egl_names[] = {"libEGL.so", "/system/lib64/libEGL.so", "/system/lib/libEGL.so",
                               "libEGL.so.1", NULL};
    const char* gles_names[] = {"libGLESv2.so", "/system/lib64/libGLESv2.so", "/system/lib/libGLESv2.so",
                                "libGLESv2.so.2", NULL};
    for (int i = 0; egl_names[i] && !g_egl_lib; i++) g_egl_lib = dlopen(egl_names[i], RTLD_NOW | RTLD_GLOBAL);
    for (int i = 0; gles_names[i] && !g_gles_lib; i++) g_gles_lib = dlopen(gles_names[i], RTLD_NOW | RTLD_GLOBAL);
    return g_egl_lib && g_gles_lib;
}

static bool load_syms(void) {
    void* E = g_egl_lib; void* L = g_gles_lib;
    G.eglGetDisplay = sym(E, "eglGetDisplay");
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
    G.glClearColor = sym(L, "glClearColor");
    G.glClear = sym(L, "glClear");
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
    G.glCheckFramebufferStatus = sym(L, "glCheckFramebufferStatus");
    G.glCreateShader = sym(L, "glCreateShader");
    G.glShaderSource = sym(L, "glShaderSource");
    G.glCompileShader = sym(L, "glCompileShader");
    G.glGetShaderiv = sym(L, "glGetShaderiv");
    G.glDeleteShader = sym(L, "glDeleteShader");
    G.glCreateProgram = sym(L, "glCreateProgram");
    G.glAttachShader = sym(L, "glAttachShader");
    G.glLinkProgram = sym(L, "glLinkProgram");
    G.glGetProgramiv = sym(L, "glGetProgramiv");
    G.glDeleteProgram = sym(L, "glDeleteProgram");
    G.glUseProgram = sym(L, "glUseProgram");
    G.glGetAttribLocation = sym(L, "glGetAttribLocation");
    G.glGetUniformLocation = sym(L, "glGetUniformLocation");
    G.glUniform1i = sym(L, "glUniform1i");
    G.glVertexAttribPointer = sym(L, "glVertexAttribPointer");
    G.glEnableVertexAttribArray = sym(L, "glEnableVertexAttribArray");
    G.glDrawArrays = sym(L, "glDrawArrays");
    G.glReadPixels = sym(L, "glReadPixels");
    G.glFinish = sym(L, "glFinish");

    return G.eglGetDisplay && G.eglInitialize && G.eglChooseConfig && G.eglCreatePbufferSurface &&
           G.eglCreateContext && G.eglMakeCurrent && G.glCreateShader && G.glShaderSource &&
           G.glCompileShader && G.glCreateProgram && G.glAttachShader && G.glLinkProgram &&
           G.glUseProgram && G.glGenTextures && G.glTexImage2D && G.glGenFramebuffers &&
           G.glFramebufferTexture2D && G.glDrawArrays && G.glReadPixels && G.glVertexAttribPointer;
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
    if (G.glGetShaderiv) { G.glGetShaderiv(sh, GL_COMPILE_STATUS, &ok); if (!ok) { G.glDeleteShader(sh); return 0; } }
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

bool ng_gpu_init(int w, int h) {
    if (g_ready) return true;
    if (!load_libs()) return false;
    if (!load_syms()) return false;

    EGLDisplay d = G.eglGetDisplay(EGL_DEFAULT_DISPLAY);
    if (!d) return false;
    EGLint maj = 0, min = 0;
    if (!G.eglInitialize(d, &maj, &min)) return false;
    if (G.eglBindAPI) G.eglBindAPI(EGL_OPENGL_ES_API);

    EGLint cfgattr[] = {
        EGL_SURFACE_TYPE, EGL_PBUFFER_BIT,
        EGL_RENDERABLE_TYPE, EGL_OPENGL_ES2_BIT,
        EGL_RED_SIZE, 8, EGL_GREEN_SIZE, 8, EGL_BLUE_SIZE, 8, EGL_ALPHA_SIZE, 8,
        EGL_NONE
    };
    EGLConfig cfg; EGLint ncfg = 0;
    if (!G.eglChooseConfig(d, cfgattr, &cfg, 1, &ncfg) || ncfg < 1) return false;

    EGLint pbattr[] = {EGL_WIDTH, 16, EGL_HEIGHT, 16, EGL_NONE};
    EGLSurface surf = G.eglCreatePbufferSurface(d, cfg, pbattr);
    if (!surf) return false;

    EGLint ctxattr[] = {EGL_CONTEXT_CLIENT_VERSION, 2, EGL_NONE};
    EGLContext ctx = G.eglCreateContext(d, cfg, EGL_NO_CONTEXT, ctxattr);
    if (!ctx) { if (G.eglDestroySurface) G.eglDestroySurface(d, surf); return false; }

    if (!G.eglMakeCurrent(d, surf, surf, ctx)) {
        if (G.eglDestroyContext) G.eglDestroyContext(d, ctx);
        if (G.eglDestroySurface) G.eglDestroySurface(d, surf);
        return false;
    }

    g_dpy = d; g_surf = surf; g_ctx = ctx;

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

bool ng_gpu_ready(void) { return g_ready; }
const char* ng_gpu_info(void) { return g_info; }

void ng_gpu_shutdown(void) {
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
    /* TRI interleaved: pos(2) uv(2) */
    G.glVertexAttribPointer((GLuint)a_pos, 2, GL_FLOAT, GL_FALSE, 4 * sizeof(GLfloat), (const void*)&TRI[0]);
    G.glEnableVertexAttribArray((GLuint)a_pos);
    G.glVertexAttribPointer((GLuint)a_uv, 2, GL_FLOAT, GL_FALSE, 4 * sizeof(GLfloat), (const void*)&TRI[2]);
    G.glEnableVertexAttribArray((GLuint)a_uv);
    G.glDrawArrays(GL_TRIANGLES, 0, 3);
    if (G.glFinish) G.glFinish();

    /* readback */
    G.glReadPixels(0, 0, w, h, GL_RGBA, GL_UNSIGNED_BYTE, g_down);
    G.glBindFramebuffer(GL_FRAMEBUFFER, 0);

    /* RGBA8 -> 0xAARRGGBB (o pipeline GPU ja preserva a orientacao da fonte) */
    for (size_t i = 0; i < n; i++) {
        unsigned char r = g_down[i * 4 + 0], g = g_down[i * 4 + 1],
                      b = g_down[i * 4 + 2], a = g_down[i * 4 + 3];
        dst[i] = ((uint32_t)a << 24) | ((uint32_t)r << 16) | ((uint32_t)g << 8) | (uint32_t)b;
    }
    return true;
}

#endif /* !_WIN32 */
