/*
 * ng_nexus_gpu_d3d10.c — aceleracao GPU via Direct3D 10 (runtime dynamic load).
 *
 * Camada de renderizador GPU ORTOGONAL ao backend de saida:
 *   - carrega d3d10.dll e d3dcompiler_47.dll em runtime (LoadLibraryA /
 *     GetProcAddress); os headers MinGW servem so para declaracoes e nao
 *     geram dependencia de import lib no link;
 *   - dispositivo HARDWARE com fallback para WARP (software rasterizer D3D10);
 *   - rasterizacao 3D real na GPU: HLSL SM4.0 (MVP+normal+cor no vertex;
 *     Lambert/Toon/Emissivo no fragment), VBO por malha (upload unico),
 *     fila de desenhos acumulada no quadro e flush com readback de cor +
 *     profundidade para o framebuffer/z-buffer CPU;
 *   - passe fullscreen de processamento (ng_d3d10_process) para preservar
 *     a interface de render-to-texture usada pelo Nucleo;
 *   - estado GPU equivalente ao backend OpenGL ES/Vulkan: shaders com o
 *     mesmo modelo de iluminacao, recorte por scissor, culling opcional e
 *     z-test LESS sincronizado com o z-buffer CPU antes de cada flush.
 *
 * Detalhes de coordenadas (Direct3D 10):
 *   - NDC x/y iguais aos da CPU (y para cima); o viewport D3D10 mapeia y=+1
 *     para a linha 0 do render target, entao NAO invertemos Y no shader.
 *   - clip z em [0,w]: p.z = p.z*0.5 + 0.5*p.w.
 *   - face frontal: a CPU adota frente CCW (a mesma convencao do OpenGL).
 *     Sem flip de Y, o triangulo CCW em NDC aparece CCW no render target;
 *     Direct3D 10 usa CW como frente por padrao, entao pedimos
 *     FrontCounterClockwise = TRUE para casar com CPU/GLES/Vulkan.
 *
 * Profundidade: D3D10 base nao permite CopyResource/UpdateSubresource em
 * recursos depth-stencil. Usamos:
 *   1) um DSV D32_FLOAT real para o teste/escrita de profundidade; antes
 *      dos desenhos, um passe fullscreen com SV_Depth inicializa o DSV a
 *      partir do z-buffer CPU convertido para [0,1];
 *   2) um segundo render target R32_FLOAT (SV_Target1) que recebe
 *      SV_Position.z do fragmento — copiado por CopyResource para uma
 *      staging R32_FLOAT e lido no CPU (d>=1 => profundidade infinita;
 *      caso contrario z_ndc = d*2-1).
 *   O render target de cor RGBA8 e inicializado com o framebuffer CPU via
 *   UpdateSubresource; ambos sao ligados em MRT no passe de geometria.
 *
 * Limitacoes honestas: sem d3d10.dll/d3dcompiler_47.dll, sem dispositivo
 * (nem WARP), ou se os shaders/estados falharem, ng_d3d10_init devolve false
 * (ou a rasterizacao 3D e desativada com motivo reportado por
 * ng_d3d10_raster_motivo) e o Nucleo usa o renderizador CPU com aviso em
 * Graphics.Erro(). Fora de _WIN32 os stubs devolvem indisponibilidade.
 */

#include "ng_nexus_internal.h"

#include <stdlib.h>
#include <string.h>
#include <stdio.h>

#ifdef _WIN32

#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#define COBJMACROS
#include <d3d10.h>
#include <d3d10misc.h>
#include <d3dcompiler.h>

#ifndef SUCCEEDED
#define SUCCEEDED(hr) (((HRESULT)(hr)) >= 0)
#endif
#ifndef FAILED
#define FAILED(hr) (((HRESULT)(hr)) < 0)
#endif

/* ================================================================== */
/* Loader dinamico                                                     */
/* ================================================================== */

typedef HRESULT (WINAPI *NG_PFN_D3D10CreateDevice)(
    IDXGIAdapter *adapter, D3D10_DRIVER_TYPE driver_type, HMODULE software,
    UINT flags, UINT sdk_version, ID3D10Device **device);

static HMODULE g_lib_d3d10 = NULL;
static HMODULE g_lib_d3dcomp = NULL;
static NG_PFN_D3D10CreateDevice g_pCreateDevice = NULL;
static pD3DCompile g_pCompile = NULL;
static ID3D10Device *g_dev = NULL;
static bool g_ready = false;
static char g_info[256] = {0};
static char g_init_msg[160] = "Direct3D 10 nao inicializado";

#define D3D_REL(p, releaser) do { if (p) { releaser(p); (p) = NULL; } } while (0)

static void d3d10_unload_libs(void) {
    g_pCreateDevice = NULL;
    g_pCompile = NULL;
    if (g_lib_d3dcomp) { FreeLibrary(g_lib_d3dcomp); g_lib_d3dcomp = NULL; }
    if (g_lib_d3d10) { FreeLibrary(g_lib_d3d10); g_lib_d3d10 = NULL; }
}

static bool d3d10_load_libs(void) {
    if (g_lib_d3d10 && g_lib_d3dcomp && g_pCreateDevice && g_pCompile) return true;
    d3d10_unload_libs();
    g_lib_d3d10 = LoadLibraryA("d3d10.dll");
    if (!g_lib_d3d10) {
        snprintf(g_init_msg, sizeof(g_init_msg), "d3d10.dll ausente");
        return false;
    }
    g_pCreateDevice = (NG_PFN_D3D10CreateDevice)GetProcAddress(g_lib_d3d10, "D3D10CreateDevice");
    if (!g_pCreateDevice) {
        snprintf(g_init_msg, sizeof(g_init_msg), "D3D10CreateDevice ausente em d3d10.dll");
        d3d10_unload_libs();
        return false;
    }
    g_lib_d3dcomp = LoadLibraryA("d3dcompiler_47.dll");
    if (!g_lib_d3dcomp) {
        snprintf(g_init_msg, sizeof(g_init_msg), "d3dcompiler_47.dll ausente");
        d3d10_unload_libs();
        return false;
    }
    g_pCompile = (pD3DCompile)GetProcAddress(g_lib_d3dcomp, "D3DCompile");
    if (!g_pCompile) {
        snprintf(g_init_msg, sizeof(g_init_msg), "D3DCompile ausente em d3dcompiler_47.dll");
        d3d10_unload_libs();
        return false;
    }
    return true;
}

/* ================================================================== */
/* Compilacao HLSL e criacao de shaders                                */
/* ================================================================== */

static void d3d10_limpar_texto(char *dst, size_t cap, const char *src) {
    size_t n = 0;
    if (!dst || cap == 0) return;
    if (src) {
        for (; *src && n + 1 < cap; src++) {
            char c = *src;
            if (c == '\r' || c == '\n' || c == '\t') c = ' ';
            dst[n++] = c;
        }
    }
    dst[n] = '\0';
}

static bool d3d10_compile_blob(const char *src, const char *entry, const char *target,
                               ID3D10Blob **out_blob, char *err, size_t err_cap) {
    ID3D10Blob *blob = NULL;
    ID3D10Blob *msgs = NULL;
    if (!g_pCompile) {
        snprintf(err, err_cap, "D3DCompile indisponivel");
        return false;
    }
    HRESULT hr = g_pCompile(src, strlen(src), "ng_nexus", NULL, NULL,
                            entry, target, 0, 0, &blob, &msgs);
    if (FAILED(hr) || !blob) {
        if (msgs) {
            const char *p = (const char *)ID3D10Blob_GetBufferPointer(msgs);
            SIZE_T n = ID3D10Blob_GetBufferSize(msgs);
            char tmp[192];
            size_t cn = n < sizeof(tmp) - 1 ? (size_t)n : sizeof(tmp) - 1;
            if (p && cn > 0) memcpy(tmp, p, cn);
            else cn = 0;
            tmp[cn] = '\0';
            d3d10_limpar_texto(err, err_cap, tmp[0] ? tmp : "falha ao compilar HLSL");
            ID3D10Blob_Release(msgs);
        } else {
            snprintf(err, err_cap, "falha ao compilar HLSL (0x%08lx)", (unsigned long)hr);
        }
        if (blob) ID3D10Blob_Release(blob);
        return false;
    }
    if (msgs) ID3D10Blob_Release(msgs);
    *out_blob = blob;
    return true;
}

static bool d3d10_make_vs(const char *src, ID3D10VertexShader **out, ID3D10Blob **out_blob,
                          char *err, size_t err_cap) {
    ID3D10Blob *blob = NULL;
    if (!d3d10_compile_blob(src, "main", "vs_4_0", &blob, err, err_cap)) return false;
    HRESULT hr = ID3D10Device_CreateVertexShader(g_dev,
        ID3D10Blob_GetBufferPointer(blob), ID3D10Blob_GetBufferSize(blob), out);
    if (FAILED(hr)) {
        snprintf(err, err_cap, "CreateVertexShader falhou (0x%08lx)", (unsigned long)hr);
        ID3D10Blob_Release(blob);
        *out = NULL;
        return false;
    }
    if (out_blob) *out_blob = blob;
    else ID3D10Blob_Release(blob);
    return true;
}

static bool d3d10_make_ps(const char *src, ID3D10PixelShader **out,
                          char *err, size_t err_cap) {
    ID3D10Blob *blob = NULL;
    if (!d3d10_compile_blob(src, "main", "ps_4_0", &blob, err, err_cap)) return false;
    HRESULT hr = ID3D10Device_CreatePixelShader(g_dev,
        ID3D10Blob_GetBufferPointer(blob), ID3D10Blob_GetBufferSize(blob), out);
    if (FAILED(hr)) {
        snprintf(err, err_cap, "CreatePixelShader falhou (0x%08lx)", (unsigned long)hr);
        ID3D10Blob_Release(blob);
        *out = NULL;
        return false;
    }
    ID3D10Blob_Release(blob);
    return true;
}

/* ================================================================== */
/* Shaders HLSL (SM 4.0) — mesmo modelo de iluminacao do Vulkan/GLES   */
/* ================================================================== */

/* cbuffer = 16 float4 = 256 bytes, o mesmo layout do UBO Vulkan:
   U[0..3]  = mvp (colunas)       U[4..7]  = model (colunas)
   U[8]     = eye                 U[9]     = luz_dir
   U[10]    = luz_cor             U[11]    = amb
   U[12]    = base                U[13]    = p0
   U[14]    = spec_rgb            U[15]    = emis
   O acesso por U[i] evita qualquer ambiguidade de empacotamento do
   compilador HLSL para matrizes. */
static const char *const D3D10_VS_RASTER =
    "cbuffer RasterUbo : register(b0) { float4 U[16]; };\n"
    "struct VSIn {\n"
    "  float3 a_pos : POSITION;\n"
    "  float3 a_nrm : NORMAL;\n"
    "  float4 a_col : COLOR;\n"
    "};\n"
    "struct VSOut {\n"
    "  float4 pos : SV_Position;\n"
    "  float4 v_base : COLOR0;\n"
    "  float3 v_light : TEXCOORD0;\n"
    "  float4 v_extra : TEXCOORD1;\n"
    "};\n"
    "VSOut main(VSIn v) {\n"
    "  float3 wp = U[4].xyz*v.a_pos.x + U[5].xyz*v.a_pos.y + U[6].xyz*v.a_pos.z + U[7].xyz;\n"
    "  float3 n = normalize(U[4].xyz*v.a_nrm.x + U[5].xyz*v.a_nrm.y + U[6].xyz*v.a_nrm.z);\n"
    "  float3 V = normalize(U[8].xyz - wp);\n"
    "  if (dot(n, V) < 0.0) n = -n;\n"
    "  float3 base = lerp(v.a_col.rgb, U[12].rgb, U[12].w);\n"
    "  float3 L = normalize(-U[9].xyz);\n"
    "  float ndl = max(dot(n, L), 0.0);\n"
    "  float3 lr = U[11].rgb * U[11].w;\n"
    "  if (ndl > 0.0) {\n"
    "    float sun_f = ndl * U[10].w * U[13].x;\n"
    "    float3 sr = sun_f * U[10].rgb;\n"
    "    float3 H = normalize(L + V);\n"
    "    float spec = pow(max(dot(n, H), 0.0), U[13].z) * U[13].y;\n"
    "    sr += spec * U[10].rgb * U[14].rgb;\n"
    "    lr += sr;\n"
    "  }\n"
    "  if (U[13].w > 0.0) {\n"
    "    float f = 1.0 - abs(dot(n, V));\n"
    "    f = f * f * f * U[13].w;\n"
    "    lr += float3(f, f, f);\n"
    "  }\n"
    "  lr = max(lr, float3(0.1, 0.1, 0.1));\n"
    "  VSOut o;\n"
    "  float4 p = U[0]*v.a_pos.x + U[1]*v.a_pos.y + U[2]*v.a_pos.z + U[3];\n"
    "  p.z = p.z * 0.5 + 0.5 * p.w;\n"
    "  o.pos = p;\n"
    "  o.v_base = float4(base, 1.0);\n"
    "  o.v_light = lr;\n"
    "  o.v_extra = float4(ndl, 0.0, 0.0, 1.0);\n"
    "  return o;\n"
    "}\n";

static const char *const D3D10_PS_LAMBERT =
    "cbuffer RasterUbo : register(b0) { float4 U[16]; };\n"
    "struct PSIn {\n"
    "  float4 pos : SV_Position;\n"
    "  float4 v_base : COLOR0;\n"
    "  float3 v_light : TEXCOORD0;\n"
    "  float4 v_extra : TEXCOORD1;\n"
    "};\n"
    "struct PSOut {\n"
    "  float4 color : SV_Target0;\n"
    "  float4 depth : SV_Target1;\n"
    "};\n"
    "float3 tomap(float3 x) {\n"
    "  float3 r = x * (2.51 * x + 0.03) / (x * (2.43 * x + 0.59) + 0.14);\n"
    "  return clamp(r, float3(0.0,0.0,0.0), float3(1.0,1.0,1.0));\n"
    "}\n"
    "PSOut main(PSIn i) {\n"
    "  float3 c = tomap(i.v_base.rgb * i.v_light) + U[15].rgb;\n"
    "  c = clamp(c, float3(0.0,0.0,0.0), float3(1.0,1.0,1.0));\n"
    "  c = max(c, float3(0.02,0.02,0.02));\n"
    "  PSOut o;\n"
    "  o.color = float4(c, 1.0);\n"
    "  o.depth = float4(i.pos.z, 0.0, 0.0, 0.0);\n"
    "  return o;\n"
    "}\n";

static const char *const D3D10_PS_TOON =
    "cbuffer RasterUbo : register(b0) { float4 U[16]; };\n"
    "struct PSIn {\n"
    "  float4 pos : SV_Position;\n"
    "  float4 v_base : COLOR0;\n"
    "  float3 v_light : TEXCOORD0;\n"
    "  float4 v_extra : TEXCOORD1;\n"
    "};\n"
    "struct PSOut {\n"
    "  float4 color : SV_Target0;\n"
    "  float4 depth : SV_Target1;\n"
    "};\n"
    "PSOut main(PSIn i) {\n"
    "  float ndl = i.v_extra.x;\n"
    "  float band = ndl > 0.6 ? 1.0 : (ndl > 0.25 ? 0.65 : 0.35);\n"
    "  float3 lit = U[11].rgb * U[11].w + float3(band,band,band) * U[10].rgb * U[10].w;\n"
    "  lit = max(lit, float3(0.1,0.1,0.1));\n"
    "  float3 c = i.v_base.rgb * lit + U[15].rgb;\n"
    "  c = clamp(c, float3(0.0,0.0,0.0), float3(1.0,1.0,1.0));\n"
    "  c = max(c, float3(0.02,0.02,0.02));\n"
    "  PSOut o;\n"
    "  o.color = float4(c, 1.0);\n"
    "  o.depth = float4(i.pos.z, 0.0, 0.0, 0.0);\n"
    "  return o;\n"
    "}\n";

static const char *const D3D10_PS_EMISSIVE =
    "cbuffer RasterUbo : register(b0) { float4 U[16]; };\n"
    "struct PSIn {\n"
    "  float4 pos : SV_Position;\n"
    "  float4 v_base : COLOR0;\n"
    "  float3 v_light : TEXCOORD0;\n"
    "  float4 v_extra : TEXCOORD1;\n"
    "};\n"
    "struct PSOut {\n"
    "  float4 color : SV_Target0;\n"
    "  float4 depth : SV_Target1;\n"
    "};\n"
    "PSOut main(PSIn i) {\n"
    "  float3 amb = max(U[11].rgb * U[11].w, float3(0.1,0.1,0.1));\n"
    "  float3 c = U[15].rgb + i.v_base.rgb * amb;\n"
    "  c = clamp(c, float3(0.0,0.0,0.0), float3(1.0,1.0,1.0));\n"
    "  c = max(c, float3(0.02,0.02,0.02));\n"
    "  PSOut o;\n"
    "  o.color = float4(c, 1.0);\n"
    "  o.depth = float4(i.pos.z, 0.0, 0.0, 0.0);\n"
    "  return o;\n"
    "}\n";

/* triangulo fullscreen (SV_VertexID); (0,0) no topo-esquerdo do render target */
static const char *const D3D10_VS_FULLSCREEN =
    "struct VSOut { float4 pos : SV_Position; float2 uv : TEXCOORD0; };\n"
    "VSOut main(uint vid : SV_VertexID) {\n"
    "  float2 uv = float2(vid == 1 ? 2.0 : 0.0, vid == 2 ? 2.0 : 0.0);\n"
    "  VSOut o;\n"
    "  o.uv = uv;\n"
    "  o.pos = float4(uv.x * 2.0 - 1.0, 1.0 - uv.y * 2.0, 0.5, 1.0);\n"
    "  return o;\n"
    "}\n";

/* inicializa o DSV com o z-buffer CPU (amostra textura R32_FLOAT e escreve SV_Depth) */
static const char *const D3D10_PS_DEPTH_INIT =
    "Texture2D tDepth : register(t0);\n"
    "SamplerState sDepth : register(s0);\n"
    "struct PSIn { float4 pos : SV_Position; float2 uv : TEXCOORD0; };\n"
    "struct PSOut { float depth : SV_Depth; };\n"
    "PSOut main(PSIn i) {\n"
    "  PSOut o;\n"
    "  o.depth = tDepth.Sample(sDepth, i.uv).r;\n"
    "  return o;\n"
    "}\n";

/* passe de compatibilidade: copia textura fonte RGBA8 para alvo RGBA8 */
static const char *const D3D10_PS_PASSTHROUGH =
    "Texture2D tSrc : register(t0);\n"
    "SamplerState sSrc : register(s0);\n"
    "struct PSIn { float4 pos : SV_Position; float2 uv : TEXCOORD0; };\n"
    "float4 main(PSIn i) : SV_Target0 {\n"
    "  return tSrc.Sample(sSrc, i.uv);\n"
    "}\n";

/* ================================================================== */
/* Estado da rasterizacao 3D                                           */
/* ================================================================== */

typedef struct {
    float mvp[16];
    float model[16];
    float eye[4];
    float luz_dir[4];
    float luz_cor[4];
    float amb[4];
    float base[4];
    float p0[4];
    float spec_rgb[4];
    float emis[4];
} D3D10RasterUbo;
_Static_assert(sizeof(D3D10RasterUbo) == 256, "cbuffer da rasterizacao D3D10 deve ter 256 bytes");

typedef struct {
    int malha_id;
    ID3D10Buffer *vb;
    size_t n_verts;
} D3D10RasterVbo;

static bool g_r_tried = false, g_r_ok = false, g_r_failed = false;
static char g_r_msg[224] = "nao inicializado";

static ID3D10VertexShader *g_r_vs = NULL;
static ID3D10PixelShader *g_r_ps[3] = {NULL, NULL, NULL};
static ID3D10InputLayout *g_r_il = NULL;
static ID3D10RasterizerState *g_r_rs[2] = {NULL, NULL}; /* [0]=sem cull [1]=back */
static ID3D10DepthStencilState *g_r_ds_draw = NULL;
static ID3D10DepthStencilState *g_r_ds_init = NULL;
static ID3D10DepthStencilState *g_r_ds_off = NULL;
static ID3D10BlendState *g_r_bs = NULL;
static ID3D10Buffer *g_r_cb = NULL;
static ID3D10SamplerState *g_r_sampler = NULL;
static ID3D10VertexShader *g_r_vs_full = NULL;
static ID3D10PixelShader *g_r_ps_depthinit = NULL;

/* alvo por tamanho */
static ID3D10Texture2D *g_r_rt0 = NULL;    /* cor RGBA8 */
static ID3D10Texture2D *g_r_rt1 = NULL;    /* profundidade R32_FLOAT */
static ID3D10Texture2D *g_r_ds = NULL;     /* depth-stencil D32_FLOAT */
static ID3D10Texture2D *g_r_din = NULL;    /* entrada R32_FLOAT p/ inicializar DSV */
static ID3D10Texture2D *g_r_stg0 = NULL;   /* staging cor */
static ID3D10Texture2D *g_r_stg1 = NULL;   /* staging profundidade */
static ID3D10RenderTargetView *g_r_rtv0 = NULL;
static ID3D10RenderTargetView *g_r_rtv1 = NULL;
static ID3D10DepthStencilView *g_r_dsv = NULL;
static ID3D10ShaderResourceView *g_r_din_srv = NULL;
static int g_rw = 0, g_rh = 0;
static unsigned char *g_r_color_up = NULL;
static float *g_r_depth_up = NULL;

/* fila e cache de VBOs */
static NGNexusGpuRasterCmd *g_rq = NULL;
static size_t g_rq_n = 0, g_rq_cap = 0;
static D3D10RasterVbo *g_rvbos = NULL;
static size_t g_rvbos_n = 0, g_rvbos_cap = 0;

/* ================================================================== */
/* Estado do passe fullscreen (ng_d3d10_process)                       */
/* ================================================================== */

static bool g_pt_tried = false, g_pt_ok = false;
static ID3D10VertexShader *g_pt_vs = NULL;
static ID3D10PixelShader *g_pt_ps = NULL;
static ID3D10SamplerState *g_pt_sampler = NULL;
static ID3D10RasterizerState *g_pt_rs = NULL;
static ID3D10DepthStencilState *g_pt_ds = NULL;
static ID3D10BlendState *g_pt_bs = NULL;
static ID3D10Texture2D *g_pt_rt = NULL;
static ID3D10Texture2D *g_pt_src = NULL;
static ID3D10Texture2D *g_pt_stg = NULL;
static ID3D10RenderTargetView *g_pt_rtv = NULL;
static ID3D10ShaderResourceView *g_pt_srcv = NULL;
static int g_pt_w = 0, g_pt_h = 0;
static unsigned char *g_pt_up = NULL;

/* ================================================================== */
/* Criacao de estados/recursos auxiliares                              */
/* ================================================================== */

static bool d3d10_make_tex2d(int w, int h, DXGI_FORMAT fmt, D3D10_USAGE usage,
                             UINT bind, UINT cpu, ID3D10Texture2D **out) {
    D3D10_TEXTURE2D_DESC td;
    memset(&td, 0, sizeof(td));
    td.Width = (UINT)w;
    td.Height = (UINT)h;
    td.MipLevels = 1;
    td.ArraySize = 1;
    td.Format = fmt;
    td.SampleDesc.Count = 1;
    td.SampleDesc.Quality = 0;
    td.Usage = usage;
    td.BindFlags = bind;
    td.CPUAccessFlags = cpu;
    td.MiscFlags = 0;
    *out = NULL;
    HRESULT hr = ID3D10Device_CreateTexture2D(g_dev, &td, NULL, out);
    return SUCCEEDED(hr) && *out != NULL;
}

static ID3D10RasterizerState *d3d10_make_rasterizer(D3D10_CULL_MODE cull, bool scissor) {
    D3D10_RASTERIZER_DESC rd;
    memset(&rd, 0, sizeof(rd));
    rd.FillMode = D3D10_FILL_SOLID;
    rd.CullMode = cull;
    /* A face frontal da CPU e CCW em NDC (area negativa em coordenadas de
       tela y-para-baixo). Sem flip de Y no shader, ela permanece CCW no
       render target; D3D10 usa CW por padrao, entao habilitamos CCW. */
    rd.FrontCounterClockwise = TRUE;
    rd.DepthBias = 0;
    rd.DepthBiasClamp = 0.0f;
    rd.SlopeScaledDepthBias = 0.0f;
    rd.DepthClipEnable = TRUE;
    rd.ScissorEnable = scissor ? TRUE : FALSE;
    rd.MultisampleEnable = FALSE;
    rd.AntialiasedLineEnable = FALSE;
    ID3D10RasterizerState *st = NULL;
    if (FAILED(ID3D10Device_CreateRasterizerState(g_dev, &rd, &st))) return NULL;
    return st;
}

static ID3D10DepthStencilState *d3d10_make_depth_state(bool enable, bool write,
                                                      D3D10_COMPARISON_FUNC func) {
    D3D10_DEPTH_STENCIL_DESC dd;
    memset(&dd, 0, sizeof(dd));
    dd.DepthEnable = enable ? TRUE : FALSE;
    dd.DepthWriteMask = write ? D3D10_DEPTH_WRITE_MASK_ALL : D3D10_DEPTH_WRITE_MASK_ZERO;
    dd.DepthFunc = func;
    dd.StencilEnable = FALSE;
    dd.StencilReadMask = 0;
    dd.StencilWriteMask = 0;
    dd.FrontFace.StencilFailOp = D3D10_STENCIL_OP_KEEP;
    dd.FrontFace.StencilDepthFailOp = D3D10_STENCIL_OP_KEEP;
    dd.FrontFace.StencilPassOp = D3D10_STENCIL_OP_KEEP;
    dd.FrontFace.StencilFunc = D3D10_COMPARISON_ALWAYS;
    dd.BackFace = dd.FrontFace;
    ID3D10DepthStencilState *st = NULL;
    if (FAILED(ID3D10Device_CreateDepthStencilState(g_dev, &dd, &st))) return NULL;
    return st;
}

static ID3D10BlendState *d3d10_make_blend_state(void) {
    D3D10_BLEND_DESC bd;
    memset(&bd, 0, sizeof(bd));
    bd.AlphaToCoverageEnable = FALSE;
    for (int i = 0; i < 8; i++) bd.BlendEnable[i] = FALSE;
    bd.SrcBlend = D3D10_BLEND_ONE;
    bd.DestBlend = D3D10_BLEND_ZERO;
    bd.BlendOp = D3D10_BLEND_OP_ADD;
    bd.SrcBlendAlpha = D3D10_BLEND_ONE;
    bd.DestBlendAlpha = D3D10_BLEND_ZERO;
    bd.BlendOpAlpha = D3D10_BLEND_OP_ADD;
    bd.RenderTargetWriteMask[0] = D3D10_COLOR_WRITE_ENABLE_ALL;
    bd.RenderTargetWriteMask[1] = D3D10_COLOR_WRITE_ENABLE_ALL;
    for (int i = 2; i < 8; i++) bd.RenderTargetWriteMask[i] = 0;
    ID3D10BlendState *st = NULL;
    if (FAILED(ID3D10Device_CreateBlendState(g_dev, &bd, &st))) return NULL;
    return st;
}

static ID3D10SamplerState *d3d10_make_sampler(void) {
    D3D10_SAMPLER_DESC sd;
    memset(&sd, 0, sizeof(sd));
    sd.Filter = D3D10_FILTER_MIN_MAG_MIP_POINT;
    sd.AddressU = D3D10_TEXTURE_ADDRESS_CLAMP;
    sd.AddressV = D3D10_TEXTURE_ADDRESS_CLAMP;
    sd.AddressW = D3D10_TEXTURE_ADDRESS_CLAMP;
    sd.MipLODBias = 0.0f;
    sd.MaxAnisotropy = 1;
    sd.ComparisonFunc = D3D10_COMPARISON_ALWAYS;
    sd.BorderColor[0] = sd.BorderColor[1] = sd.BorderColor[2] = sd.BorderColor[3] = 0.0f;
    sd.MinLOD = 0.0f;
    sd.MaxLOD = D3D10_FLOAT32_MAX;
    ID3D10SamplerState *st = NULL;
    if (FAILED(ID3D10Device_CreateSamplerState(g_dev, &sd, &st))) return NULL;
    return st;
}

/* ================================================================== */
/* Rasterizacao 3D: liberacao e inicializacao                          */
/* ================================================================== */

static void d3d10_raster_release_target(void) {
    D3D_REL(g_r_rtv0, ID3D10RenderTargetView_Release);
    D3D_REL(g_r_rtv1, ID3D10RenderTargetView_Release);
    D3D_REL(g_r_dsv, ID3D10DepthStencilView_Release);
    D3D_REL(g_r_din_srv, ID3D10ShaderResourceView_Release);
    D3D_REL(g_r_stg0, ID3D10Texture2D_Release);
    D3D_REL(g_r_stg1, ID3D10Texture2D_Release);
    D3D_REL(g_r_din, ID3D10Texture2D_Release);
    D3D_REL(g_r_rt0, ID3D10Texture2D_Release);
    D3D_REL(g_r_rt1, ID3D10Texture2D_Release);
    D3D_REL(g_r_ds, ID3D10Texture2D_Release);
    free(g_r_color_up); g_r_color_up = NULL;
    free(g_r_depth_up); g_r_depth_up = NULL;
    g_rw = g_rh = 0;
}

static void d3d10_raster_release_vbos(void) {
    if (g_rvbos) {
        for (size_t i = 0; i < g_rvbos_n; i++)
            D3D_REL(g_rvbos[i].vb, ID3D10Buffer_Release);
        free(g_rvbos);
    }
    g_rvbos = NULL;
    g_rvbos_n = g_rvbos_cap = 0;
}

static void d3d10_raster_release_pipeline(void) {
    for (int i = 0; i < 3; i++)
        D3D_REL(g_r_ps[i], ID3D10PixelShader_Release);
    D3D_REL(g_r_vs, ID3D10VertexShader_Release);
    D3D_REL(g_r_vs_full, ID3D10VertexShader_Release);
    D3D_REL(g_r_ps_depthinit, ID3D10PixelShader_Release);
    D3D_REL(g_r_il, ID3D10InputLayout_Release);
    D3D_REL(g_r_rs[0], ID3D10RasterizerState_Release);
    D3D_REL(g_r_rs[1], ID3D10RasterizerState_Release);
    D3D_REL(g_r_ds_draw, ID3D10DepthStencilState_Release);
    D3D_REL(g_r_ds_init, ID3D10DepthStencilState_Release);
    D3D_REL(g_r_ds_off, ID3D10DepthStencilState_Release);
    D3D_REL(g_r_bs, ID3D10BlendState_Release);
    D3D_REL(g_r_sampler, ID3D10SamplerState_Release);
    D3D_REL(g_r_cb, ID3D10Buffer_Release);
}

static void d3d10_raster_cleanup(void) {
    d3d10_raster_release_target();
    d3d10_raster_release_vbos();
    d3d10_raster_release_pipeline();
    free(g_rq);
    g_rq = NULL;
    g_rq_n = g_rq_cap = 0;
    g_r_tried = false;
    g_r_ok = false;
    g_r_failed = false;
    snprintf(g_r_msg, sizeof(g_r_msg), "nao inicializado");
}

static bool d3d10_raster_setup(void) {
    if (g_r_tried) return g_r_ok;
    g_r_tried = true;
    g_r_ok = false;
    if (!g_ready || !g_dev) {
        snprintf(g_r_msg, sizeof(g_r_msg), "dispositivo Direct3D 10 ausente");
        return false;
    }
    if (sizeof(NGNexusVertice3D) != 28) {
        snprintf(g_r_msg, sizeof(g_r_msg), "layout de vertice 3D inesperado");
        return false;
    }

    char err[192] = {0};
    ID3D10Blob *vs_blob = NULL;
    if (!d3d10_make_vs(D3D10_VS_RASTER, &g_r_vs, &vs_blob, err, sizeof(err))) {
        snprintf(g_r_msg, sizeof(g_r_msg), "vertex shader D3D10: %s", err);
        goto fail;
    }
    D3D10_INPUT_ELEMENT_DESC il[3] = {
        {"POSITION", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0,
         (UINT)offsetof(NGNexusVertice3D, x), D3D10_INPUT_PER_VERTEX_DATA, 0},
        {"NORMAL", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0,
         (UINT)offsetof(NGNexusVertice3D, nx), D3D10_INPUT_PER_VERTEX_DATA, 0},
        {"COLOR", 0, DXGI_FORMAT_R8G8B8A8_UNORM, 0,
         (UINT)offsetof(NGNexusVertice3D, r), D3D10_INPUT_PER_VERTEX_DATA, 0},
    };
    HRESULT hr = ID3D10Device_CreateInputLayout(g_dev, il, 3,
        ID3D10Blob_GetBufferPointer(vs_blob), ID3D10Blob_GetBufferSize(vs_blob), &g_r_il);
    ID3D10Blob_Release(vs_blob);
    vs_blob = NULL;
    if (FAILED(hr) || !g_r_il) {
        snprintf(g_r_msg, sizeof(g_r_msg), "input layout D3D10 falhou (0x%08lx)", (unsigned long)hr);
        goto fail;
    }

    const char *ps_src[3] = { D3D10_PS_LAMBERT, D3D10_PS_TOON, D3D10_PS_EMISSIVE };
    for (int i = 0; i < 3; i++) {
        if (!d3d10_make_ps(ps_src[i], &g_r_ps[i], err, sizeof(err))) {
            snprintf(g_r_msg, sizeof(g_r_msg), "pixel shader %d D3D10: %s", i, err);
            goto fail;
        }
    }
    if (!d3d10_make_vs(D3D10_VS_FULLSCREEN, &g_r_vs_full, NULL, err, sizeof(err))) {
        snprintf(g_r_msg, sizeof(g_r_msg), "fullscreen VS D3D10: %s", err);
        goto fail;
    }
    if (!d3d10_make_ps(D3D10_PS_DEPTH_INIT, &g_r_ps_depthinit, err, sizeof(err))) {
        snprintf(g_r_msg, sizeof(g_r_msg), "depth init PS D3D10: %s", err);
        goto fail;
    }

    g_r_rs[0] = d3d10_make_rasterizer(D3D10_CULL_NONE, true);
    g_r_rs[1] = d3d10_make_rasterizer(D3D10_CULL_BACK, true);
    g_r_ds_draw = d3d10_make_depth_state(true, true, D3D10_COMPARISON_LESS);
    g_r_ds_init = d3d10_make_depth_state(true, true, D3D10_COMPARISON_ALWAYS);
    g_r_ds_off = d3d10_make_depth_state(false, false, D3D10_COMPARISON_ALWAYS);
    g_r_bs = d3d10_make_blend_state();
    g_r_sampler = d3d10_make_sampler();
    if (!g_r_rs[0] || !g_r_rs[1] || !g_r_ds_draw || !g_r_ds_init || !g_r_ds_off ||
        !g_r_bs || !g_r_sampler) {
        snprintf(g_r_msg, sizeof(g_r_msg), "falha ao criar estados D3D10");
        goto fail;
    }

    D3D10_BUFFER_DESC cb;
    memset(&cb, 0, sizeof(cb));
    cb.ByteWidth = (UINT)sizeof(D3D10RasterUbo);
    cb.Usage = D3D10_USAGE_DYNAMIC;
    cb.BindFlags = D3D10_BIND_CONSTANT_BUFFER;
    cb.CPUAccessFlags = D3D10_CPU_ACCESS_WRITE;
    cb.MiscFlags = 0;
    hr = ID3D10Device_CreateBuffer(g_dev, &cb, NULL, &g_r_cb);
    if (FAILED(hr) || !g_r_cb) {
        snprintf(g_r_msg, sizeof(g_r_msg), "constant buffer D3D10 falhou (0x%08lx)", (unsigned long)hr);
        goto fail;
    }

    g_r_ok = true;
    snprintf(g_r_msg, sizeof(g_r_msg), "ok");
    return true;

fail:
    if (vs_blob) ID3D10Blob_Release(vs_blob);
    d3d10_raster_release_pipeline();
    return false;
}

const char *ng_d3d10_raster_motivo(void) {
    if (!g_ready) return g_init_msg;
    return g_r_msg;
}

bool ng_d3d10_raster_ativo(void) {
    if (!g_ready) return false;
    if (!g_r_tried) d3d10_raster_setup();
    return g_r_ok && !g_r_failed;
}

bool ng_d3d10_raster_pendente(void) { return g_rq_n > 0; }
void ng_d3d10_raster_limpar_fila(void) { g_rq_n = 0; }
void ng_d3d10_raster_limpar_profundidade(void) { /* alvo re-sincronizado a cada flush */ }

void ng_d3d10_raster_invalidar_malha(int malha_id) {
    for (size_t i = 0; i < g_rvbos_n; i++) {
        if (g_rvbos[i].malha_id == malha_id) {
            D3D_REL(g_rvbos[i].vb, ID3D10Buffer_Release);
            g_rvbos[i] = g_rvbos[g_rvbos_n - 1];
            g_rvbos_n--;
            return;
        }
    }
}

bool ng_d3d10_raster_malha(int malha_id, const NGNexusVertice3D *verts, size_t n_verts,
                           uintptr_t *out_vbo, size_t *out_n) {
    if (!ng_d3d10_raster_ativo() || !verts || n_verts < 3 || malha_id <= 0 ||
        !out_vbo || !out_n)
        return false;
    for (size_t i = 0; i < g_rvbos_n; i++) {
        if (g_rvbos[i].malha_id == malha_id) {
            if (g_rvbos[i].vb && g_rvbos[i].n_verts == n_verts) {
                *out_vbo = (uintptr_t)g_rvbos[i].vb;
                *out_n = n_verts;
                return true;
            }
            break;
        }
    }
    size_t bytes = n_verts * sizeof(NGNexusVertice3D);
    if (bytes > 0xFFFFFFFFu) return false;
    D3D10_BUFFER_DESC bd;
    memset(&bd, 0, sizeof(bd));
    bd.ByteWidth = (UINT)bytes;
    bd.Usage = D3D10_USAGE_DEFAULT;
    bd.BindFlags = D3D10_BIND_VERTEX_BUFFER;
    bd.CPUAccessFlags = 0;
    bd.MiscFlags = 0;
    D3D10_SUBRESOURCE_DATA init;
    memset(&init, 0, sizeof(init));
    init.pSysMem = verts;
    init.SysMemPitch = 0;
    init.SysMemSlicePitch = 0;
    ID3D10Buffer *vb = NULL;
    HRESULT hr = ID3D10Device_CreateBuffer(g_dev, &bd, &init, &vb);
    if (FAILED(hr) || !vb) return false;

    for (size_t i = 0; i < g_rvbos_n; i++) {
        if (g_rvbos[i].malha_id == malha_id) {
            D3D_REL(g_rvbos[i].vb, ID3D10Buffer_Release);
            g_rvbos[i].vb = vb;
            g_rvbos[i].n_verts = n_verts;
            *out_vbo = (uintptr_t)vb;
            *out_n = n_verts;
            return true;
        }
    }
    if (g_rvbos_n == g_rvbos_cap) {
        size_t nc = g_rvbos_cap ? g_rvbos_cap * 2 : 16;
        D3D10RasterVbo *p = (D3D10RasterVbo *)realloc(g_rvbos, nc * sizeof(D3D10RasterVbo));
        if (!p) {
            ID3D10Buffer_Release(vb);
            return false;
        }
        g_rvbos = p;
        g_rvbos_cap = nc;
    }
    g_rvbos[g_rvbos_n].malha_id = malha_id;
    g_rvbos[g_rvbos_n].vb = vb;
    g_rvbos[g_rvbos_n].n_verts = n_verts;
    g_rvbos_n++;
    *out_vbo = (uintptr_t)vb;
    *out_n = n_verts;
    return true;
}

bool ng_d3d10_raster_enfileirar(const NGNexusGpuRasterCmd *cmd) {
    if (!cmd || !ng_d3d10_raster_ativo()) return false;
    if (g_rq_n == g_rq_cap) {
        size_t nc = g_rq_cap ? g_rq_cap * 2 : 32;
        NGNexusGpuRasterCmd *p = (NGNexusGpuRasterCmd *)realloc(g_rq, nc * sizeof(NGNexusGpuRasterCmd));
        if (!p) return false;
        g_rq = p;
        g_rq_cap = nc;
    }
    g_rq[g_rq_n++] = *cmd;
    return true;
}

static bool d3d10_raster_ensure_target(int w, int h) {
    if (w <= 0 || h <= 0) return false;
    if (g_r_rt0 && g_r_rt1 && g_r_ds && g_r_din && g_r_stg0 && g_r_stg1 &&
        g_r_rtv0 && g_r_rtv1 && g_r_dsv && g_r_din_srv &&
        g_r_color_up && g_r_depth_up && g_rw == w && g_rh == h)
        return true;
    d3d10_raster_release_target();

    if (!d3d10_make_tex2d(w, h, DXGI_FORMAT_R8G8B8A8_UNORM, D3D10_USAGE_DEFAULT,
                          D3D10_BIND_RENDER_TARGET, 0, &g_r_rt0)) goto fail;
    if (!d3d10_make_tex2d(w, h, DXGI_FORMAT_R32_FLOAT, D3D10_USAGE_DEFAULT,
                          D3D10_BIND_RENDER_TARGET, 0, &g_r_rt1)) goto fail;
    if (!d3d10_make_tex2d(w, h, DXGI_FORMAT_D32_FLOAT, D3D10_USAGE_DEFAULT,
                          D3D10_BIND_DEPTH_STENCIL, 0, &g_r_ds)) goto fail;
    if (!d3d10_make_tex2d(w, h, DXGI_FORMAT_R32_FLOAT, D3D10_USAGE_DEFAULT,
                          D3D10_BIND_SHADER_RESOURCE, 0, &g_r_din)) goto fail;
    if (!d3d10_make_tex2d(w, h, DXGI_FORMAT_R8G8B8A8_UNORM, D3D10_USAGE_STAGING,
                          0, D3D10_CPU_ACCESS_READ, &g_r_stg0)) goto fail;
    if (!d3d10_make_tex2d(w, h, DXGI_FORMAT_R32_FLOAT, D3D10_USAGE_STAGING,
                          0, D3D10_CPU_ACCESS_READ, &g_r_stg1)) goto fail;

    if (FAILED(ID3D10Device_CreateRenderTargetView(g_dev, (ID3D10Resource *)g_r_rt0,
                                                   NULL, &g_r_rtv0)) || !g_r_rtv0)
        goto fail;
    if (FAILED(ID3D10Device_CreateRenderTargetView(g_dev, (ID3D10Resource *)g_r_rt1,
                                                   NULL, &g_r_rtv1)) || !g_r_rtv1)
        goto fail;
    if (FAILED(ID3D10Device_CreateDepthStencilView(g_dev, (ID3D10Resource *)g_r_ds,
                                                   NULL, &g_r_dsv)) || !g_r_dsv)
        goto fail;
    if (FAILED(ID3D10Device_CreateShaderResourceView(g_dev, (ID3D10Resource *)g_r_din,
                                                     NULL, &g_r_din_srv)) || !g_r_din_srv)
        goto fail;

    size_t npix = (size_t)w * (size_t)h;
    g_r_color_up = (unsigned char *)malloc(npix * 4);
    g_r_depth_up = (float *)malloc(npix * sizeof(float));
    if (!g_r_color_up || !g_r_depth_up) goto fail;
    g_rw = w;
    g_rh = h;
    return true;

fail:
    d3d10_raster_release_target();
    return false;
}

static void d3d10_raster_fill_ubo(D3D10RasterUbo *u, const NGNexusGpuRasterCmd *c) {
    memset(u, 0, sizeof(*u));
    memcpy(u->mvp, c->mvp.m, sizeof(u->mvp));
    memcpy(u->model, c->modelo.m, sizeof(u->model));
    u->eye[0] = c->eye.x; u->eye[1] = c->eye.y; u->eye[2] = c->eye.z; u->eye[3] = 1.0f;
    u->luz_dir[0] = c->luz_dir.x; u->luz_dir[1] = c->luz_dir.y;
    u->luz_dir[2] = c->luz_dir.z; u->luz_dir[3] = 1.0f;
    u->luz_cor[0] = c->luz_cor.r / 255.0f;
    u->luz_cor[1] = c->luz_cor.g / 255.0f;
    u->luz_cor[2] = c->luz_cor.b / 255.0f;
    u->luz_cor[3] = c->luz_intensidade;
    u->amb[0] = c->ambiente.r / 255.0f;
    u->amb[1] = c->ambiente.g / 255.0f;
    u->amb[2] = c->ambiente.b / 255.0f;
    u->amb[3] = c->ambiente_intensidade;
    u->base[0] = c->mat_cor.r / 255.0f;
    u->base[1] = c->mat_cor.g / 255.0f;
    u->base[2] = c->mat_cor.b / 255.0f;
    u->base[3] = c->mat_ativo ? 1.0f : 0.0f;
    u->p0[0] = c->difusa;
    u->p0[1] = c->spec_k;
    u->p0[2] = c->shininess > 0.0f ? c->shininess : 1.0f;
    u->p0[3] = c->rim;
    u->spec_rgb[0] = c->spec_r;
    u->spec_rgb[1] = c->spec_g;
    u->spec_rgb[2] = c->spec_b;
    u->emis[0] = c->emis_r;
    u->emis[1] = c->emis_g;
    u->emis[2] = c->emis_b;
}

static bool d3d10_raster_falhou(const char *msg) {
    snprintf(g_r_msg, sizeof(g_r_msg), "%s", msg ? msg : "falha na rasterizacao D3D10");
    g_r_failed = true;
    g_rq_n = 0;
    return false;
}

bool ng_d3d10_raster_flush(NGNexusCtx *ctx) {
    if (g_rq_n == 0) return true;
    if (!ctx || !ctx->fb || ctx->fb_l <= 0 || ctx->fb_a <= 0) {
        g_rq_n = 0;
        return false;
    }
    if (!g_r_ok || g_r_failed || !g_ready || !g_dev) {
        g_rq_n = 0;
        return false;
    }
    const int w = ctx->fb_l, h = ctx->fb_a;
    const size_t npix = (size_t)w * (size_t)h;
    if (!d3d10_raster_ensure_target(w, h)) {
        char msg[96];
        snprintf(msg, sizeof(msg), "alvo Direct3D 10 indisponivel %dx%d", w, h);
        return d3d10_raster_falhou(msg);
    }

    /* 1. Sincroniza cor (fb) e profundidade (zbuf) do CPU -> texturas. */
    for (int y = 0; y < h; y++) {
        for (int x = 0; x < w; x++) {
            size_t idx = (size_t)y * (size_t)w + (size_t)x;
            uint32_t p = ctx->fb[idx];
            g_r_color_up[idx * 4 + 0] = (unsigned char)((p >> 16) & 0xFF);
            g_r_color_up[idx * 4 + 1] = (unsigned char)((p >> 8) & 0xFF);
            g_r_color_up[idx * 4 + 2] = (unsigned char)(p & 0xFF);
            g_r_color_up[idx * 4 + 3] = (unsigned char)((p >> 24) & 0xFF);
        }
    }
    bool zdim = ctx->zbuf && ctx->zbuf_l == w && ctx->zbuf_a == h;
    for (size_t i = 0; i < npix; i++) {
        float z = zdim ? ctx->zbuf[i] : 1.0e30f;
        float d = (z > 1.0f) ? 1.0f : ((z + 1.0f) * 0.5f);
        if (d < 0.0f) d = 0.0f;
        if (d > 1.0f) d = 1.0f;
        g_r_depth_up[i] = d;
    }

    UINT rowpitch = (UINT)w * 4u;
    UINT slicepitch = (UINT)(npix * 4u);
    ID3D10Device_UpdateSubresource(g_dev, (ID3D10Resource *)g_r_rt0, 0, NULL,
                                   g_r_color_up, rowpitch, slicepitch);
    ID3D10Device_UpdateSubresource(g_dev, (ID3D10Resource *)g_r_rt1, 0, NULL,
                                   g_r_depth_up, rowpitch, slicepitch);
    ID3D10Device_UpdateSubresource(g_dev, (ID3D10Resource *)g_r_din, 0, NULL,
                                   g_r_depth_up, rowpitch, slicepitch);

    D3D10_VIEWPORT vp;
    vp.TopLeftX = 0;
    vp.TopLeftY = 0;
    vp.Width = (UINT)w;
    vp.Height = (UINT)h;
    vp.MinDepth = 0.0f;
    vp.MaxDepth = 1.0f;
    D3D10_RECT full_rc;
    full_rc.left = 0;
    full_rc.top = 0;
    full_rc.right = w;
    full_rc.bottom = h;
    static const float blend_factor[4] = {1.0f, 1.0f, 1.0f, 1.0f};

    /* 2. Inicializa o DSV real com SV_Depth a partir da textura de profundidade. */
    ID3D10Device_OMSetRenderTargets(g_dev, 0, NULL, g_r_dsv);
    ID3D10Device_OMSetBlendState(g_dev, g_r_bs, blend_factor, 0xFFFFFFFFu);
    ID3D10Device_OMSetDepthStencilState(g_dev, g_r_ds_init, 0);
    ID3D10Device_RSSetState(g_dev, g_r_rs[0]);
    ID3D10Device_RSSetViewports(g_dev, 1, &vp);
    ID3D10Device_RSSetScissorRects(g_dev, 1, &full_rc);
    ID3D10Device_IASetInputLayout(g_dev, NULL);
    ID3D10Device_IASetPrimitiveTopology(g_dev, D3D10_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    ID3D10Device_VSSetShader(g_dev, g_r_vs_full);
    ID3D10Device_PSSetShader(g_dev, g_r_ps_depthinit);
    ID3D10Device_PSSetShaderResources(g_dev, 0, 1, &g_r_din_srv);
    ID3D10Device_PSSetSamplers(g_dev, 0, 1, &g_r_sampler);
    ID3D10Device_Draw(g_dev, 3, 0);

    /* 3. Passe de geometria: MRT cor RGBA8 + profundidade R32_FLOAT + DSV. */
    ID3D10RenderTargetView *rtvs[2] = { g_r_rtv0, g_r_rtv1 };
    ID3D10Device_OMSetRenderTargets(g_dev, 2, rtvs, g_r_dsv);
    ID3D10Device_OMSetDepthStencilState(g_dev, g_r_ds_draw, 0);
    ID3D10Device_IASetInputLayout(g_dev, g_r_il);
    ID3D10Device_VSSetShader(g_dev, g_r_vs);
    ID3D10Device_VSSetConstantBuffers(g_dev, 0, 1, &g_r_cb);
    ID3D10Device_PSSetConstantBuffers(g_dev, 0, 1, &g_r_cb);

    for (size_t ci = 0; ci < g_rq_n; ci++) {
        const NGNexusGpuRasterCmd *c = &g_rq[ci];
        if (!c->vbo || c->n_verts < 3 || c->clip_l <= 0 || c->clip_a <= 0) continue;
        int x0 = c->clip_x, y0 = c->clip_y;
        int x1 = x0 + c->clip_l, y1 = y0 + c->clip_a;
        if (x0 < 0) x0 = 0;
        if (y0 < 0) y0 = 0;
        if (x1 > w) x1 = w;
        if (y1 > h) y1 = h;
        if (x0 >= x1 || y0 >= y1) continue;
        D3D10_VIEWPORT cvp;
        cvp.TopLeftX = x0;
        cvp.TopLeftY = y0;
        cvp.Width = (UINT)(x1 - x0);
        cvp.Height = (UINT)(y1 - y0);
        cvp.MinDepth = 0.0f;
        cvp.MaxDepth = 1.0f;
        D3D10_RECT sc;
        sc.left = x0;
        sc.top = y0;
        sc.right = x1;
        sc.bottom = y1;
        ID3D10Device_RSSetViewports(g_dev, 1, &cvp);
        ID3D10Device_RSSetScissorRects(g_dev, 1, &sc);
        ID3D10Device_RSSetState(g_dev, g_r_rs[c->culling ? 1 : 0]);

        int si = c->mat_shader;
        if (si < 0 || si > 2) si = 0;
        ID3D10Device_PSSetShader(g_dev, g_r_ps[si]);

        void *cbp = NULL;
        HRESULT hr = ID3D10Buffer_Map(g_r_cb, D3D10_MAP_WRITE_DISCARD, 0, &cbp);
        if (FAILED(hr) || !cbp)
            return d3d10_raster_falhou("falha ao mapear constant buffer D3D10");
        d3d10_raster_fill_ubo((D3D10RasterUbo *)cbp, c);
        ID3D10Buffer_Unmap(g_r_cb);

        ID3D10Buffer *vb = (ID3D10Buffer *)c->vbo;
        UINT stride = (UINT)sizeof(NGNexusVertice3D);
        UINT offset = 0;
        ID3D10Device_IASetVertexBuffers(g_dev, 0, 1, &vb, &stride, &offset);
        ID3D10Device_Draw(g_dev, (UINT)c->n_verts, 0);
    }

    /* 4. Readback: desliga RTs, copia para staging e mapeia. */
    ID3D10ShaderResourceView *null_srv = NULL;
    ID3D10Device_PSSetShaderResources(g_dev, 0, 1, &null_srv);
    ID3D10Device_OMSetRenderTargets(g_dev, 0, NULL, NULL);
    ID3D10Device_CopyResource(g_dev, (ID3D10Resource *)g_r_stg0, (ID3D10Resource *)g_r_rt0);
    ID3D10Device_CopyResource(g_dev, (ID3D10Resource *)g_r_stg1, (ID3D10Resource *)g_r_rt1);
    ID3D10Device_Flush(g_dev);
    HRESULT dr = ID3D10Device_GetDeviceRemovedReason(g_dev);
    if (FAILED(dr))
        return d3d10_raster_falhou("dispositivo Direct3D 10 removido durante o flush");

    D3D10_MAPPED_TEXTURE2D mc;
    memset(&mc, 0, sizeof(mc));
    HRESULT hr = ID3D10Texture2D_Map(g_r_stg0, 0, D3D10_MAP_READ, 0, &mc);
    if (FAILED(hr) || !mc.pData)
        return d3d10_raster_falhou("falha ao ler cor do Direct3D 10");
    for (int y = 0; y < h; y++) {
        const unsigned char *row = (const unsigned char *)mc.pData + (size_t)y * mc.RowPitch;
        for (int x = 0; x < w; x++) {
            size_t idx = (size_t)y * (size_t)w + (size_t)x;
            const unsigned char *q = row + (size_t)x * 4;
            ctx->fb[idx] = ((uint32_t)q[3] << 24) | ((uint32_t)q[0] << 16) |
                           ((uint32_t)q[1] << 8) | (uint32_t)q[2];
        }
    }
    ID3D10Texture2D_Unmap(g_r_stg0, 0);

    if (zdim) {
        D3D10_MAPPED_TEXTURE2D md;
        memset(&md, 0, sizeof(md));
        hr = ID3D10Texture2D_Map(g_r_stg1, 0, D3D10_MAP_READ, 0, &md);
        if (FAILED(hr) || !md.pData)
            return d3d10_raster_falhou("falha ao ler profundidade do Direct3D 10");
        for (int y = 0; y < h; y++) {
            const float *row = (const float *)((const unsigned char *)md.pData +
                                                (size_t)y * md.RowPitch);
            for (int x = 0; x < w; x++) {
                float d = row[x];
                size_t idx = (size_t)y * (size_t)w + (size_t)x;
                ctx->zbuf[idx] = (d >= 1.0f) ? 1.0e30f : (d * 2.0f - 1.0f);
            }
        }
        ID3D10Texture2D_Unmap(g_r_stg1, 0);
    }

    g_rq_n = 0;
    return true;
}

/* ================================================================== */
/* Passe fullscreen de compatibilidade (ng_d3d10_process)              */
/* ================================================================== */

static void d3d10_pass_release_target(void) {
    D3D_REL(g_pt_rtv, ID3D10RenderTargetView_Release);
    D3D_REL(g_pt_srcv, ID3D10ShaderResourceView_Release);
    D3D_REL(g_pt_stg, ID3D10Texture2D_Release);
    D3D_REL(g_pt_src, ID3D10Texture2D_Release);
    D3D_REL(g_pt_rt, ID3D10Texture2D_Release);
    free(g_pt_up);
    g_pt_up = NULL;
    g_pt_w = g_pt_h = 0;
}

static void d3d10_pass_cleanup(void) {
    d3d10_pass_release_target();
    D3D_REL(g_pt_vs, ID3D10VertexShader_Release);
    D3D_REL(g_pt_ps, ID3D10PixelShader_Release);
    D3D_REL(g_pt_sampler, ID3D10SamplerState_Release);
    D3D_REL(g_pt_rs, ID3D10RasterizerState_Release);
    D3D_REL(g_pt_ds, ID3D10DepthStencilState_Release);
    D3D_REL(g_pt_bs, ID3D10BlendState_Release);
    g_pt_tried = false;
    g_pt_ok = false;
}

static bool d3d10_pass_init(void) {
    if (g_pt_tried) return g_pt_ok;
    g_pt_tried = true;
    g_pt_ok = false;
    if (!g_ready || !g_dev) return false;
    char err[192] = {0};
    if (!d3d10_make_vs(D3D10_VS_FULLSCREEN, &g_pt_vs, NULL, err, sizeof(err))) goto fail;
    if (!d3d10_make_ps(D3D10_PS_PASSTHROUGH, &g_pt_ps, err, sizeof(err))) goto fail;
    g_pt_sampler = d3d10_make_sampler();
    g_pt_rs = d3d10_make_rasterizer(D3D10_CULL_NONE, true);
    g_pt_ds = d3d10_make_depth_state(false, false, D3D10_COMPARISON_ALWAYS);
    g_pt_bs = d3d10_make_blend_state();
    if (!g_pt_sampler || !g_pt_rs || !g_pt_ds || !g_pt_bs) goto fail;
    g_pt_ok = true;
    return true;
fail:
    d3d10_pass_cleanup();
    g_pt_tried = true;
    g_pt_ok = false;
    return false;
}

static bool d3d10_pass_ensure_target(int w, int h) {
    if (w <= 0 || h <= 0) return false;
    if (g_pt_rt && g_pt_src && g_pt_stg && g_pt_rtv && g_pt_srcv && g_pt_up &&
        g_pt_w == w && g_pt_h == h)
        return true;
    d3d10_pass_release_target();
    if (!d3d10_make_tex2d(w, h, DXGI_FORMAT_R8G8B8A8_UNORM, D3D10_USAGE_DEFAULT,
                          D3D10_BIND_RENDER_TARGET, 0, &g_pt_rt)) goto fail;
    if (!d3d10_make_tex2d(w, h, DXGI_FORMAT_R8G8B8A8_UNORM, D3D10_USAGE_DEFAULT,
                          D3D10_BIND_SHADER_RESOURCE, 0, &g_pt_src)) goto fail;
    if (!d3d10_make_tex2d(w, h, DXGI_FORMAT_R8G8B8A8_UNORM, D3D10_USAGE_STAGING,
                          0, D3D10_CPU_ACCESS_READ, &g_pt_stg)) goto fail;
    if (FAILED(ID3D10Device_CreateRenderTargetView(g_dev, (ID3D10Resource *)g_pt_rt,
                                                   NULL, &g_pt_rtv)) || !g_pt_rtv)
        goto fail;
    if (FAILED(ID3D10Device_CreateShaderResourceView(g_dev, (ID3D10Resource *)g_pt_src,
                                                     NULL, &g_pt_srcv)) || !g_pt_srcv)
        goto fail;
    g_pt_up = (unsigned char *)malloc((size_t)w * (size_t)h * 4);
    if (!g_pt_up) goto fail;
    g_pt_w = w;
    g_pt_h = h;
    return true;
fail:
    d3d10_pass_release_target();
    return false;
}

/* ================================================================== */
/* API publica do renderer D3D10                                       */
/* ================================================================== */

const char *ng_d3d10_info(void) { return g_info; }
bool ng_d3d10_ready(void) { return g_ready; }

bool ng_d3d10_init(int w, int h) {
    (void)w;
    (void)h;
    if (g_ready) return true;
    if (!d3d10_load_libs()) return false;

    HRESULT hr = g_pCreateDevice(NULL, D3D10_DRIVER_TYPE_HARDWARE, NULL, 0,
                                 D3D10_SDK_VERSION, &g_dev);
    const char *driver = "hardware";
    if (FAILED(hr) || !g_dev) {
        g_dev = NULL;
        hr = g_pCreateDevice(NULL, D3D10_DRIVER_TYPE_WARP, NULL, 0,
                             D3D10_SDK_VERSION, &g_dev);
        driver = "WARP";
    }
    if (FAILED(hr) || !g_dev) {
        g_dev = NULL;
        snprintf(g_init_msg, sizeof(g_init_msg),
                 "D3D10CreateDevice falhou (hardware/WARP, 0x%08lx)", (unsigned long)hr);
        d3d10_unload_libs();
        return false;
    }

    snprintf(g_info, sizeof(g_info), "Direct3D 10: %s", driver);
    g_r_tried = false;
    g_r_ok = false;
    g_r_failed = false;
    snprintf(g_r_msg, sizeof(g_r_msg), "nao inicializado");
    g_ready = true;
    return true;
}

void ng_d3d10_shutdown(void) {
    d3d10_raster_cleanup();
    d3d10_pass_cleanup();
    if (g_dev) {
        ID3D10Device_ClearState(g_dev);
        ID3D10Device_Release(g_dev);
        g_dev = NULL;
    }
    d3d10_unload_libs();
    g_ready = false;
    g_info[0] = '\0';
    snprintf(g_init_msg, sizeof(g_init_msg), "Direct3D 10 nao inicializado");
    snprintf(g_r_msg, sizeof(g_r_msg), "nao inicializado");
}

bool ng_d3d10_process(const uint32_t *src, int w, int h, uint32_t *dst) {
    if (!g_ready || !g_dev || !src || !dst || w <= 0 || h <= 0) return false;
    if (!d3d10_pass_init()) return false;
    if (!d3d10_pass_ensure_target(w, h)) return false;

    size_t npix = (size_t)w * (size_t)h;
    for (size_t i = 0; i < npix; i++) {
        uint32_t p = src[i];
        g_pt_up[i * 4 + 0] = (unsigned char)((p >> 16) & 0xFF);
        g_pt_up[i * 4 + 1] = (unsigned char)((p >> 8) & 0xFF);
        g_pt_up[i * 4 + 2] = (unsigned char)(p & 0xFF);
        g_pt_up[i * 4 + 3] = (unsigned char)((p >> 24) & 0xFF);
    }
    UINT rowpitch = (UINT)w * 4u;
    UINT slicepitch = (UINT)(npix * 4u);
    ID3D10Device_UpdateSubresource(g_dev, (ID3D10Resource *)g_pt_src, 0, NULL,
                                   g_pt_up, rowpitch, slicepitch);

    D3D10_VIEWPORT vp;
    vp.TopLeftX = 0;
    vp.TopLeftY = 0;
    vp.Width = (UINT)w;
    vp.Height = (UINT)h;
    vp.MinDepth = 0.0f;
    vp.MaxDepth = 1.0f;
    D3D10_RECT rc;
    rc.left = 0;
    rc.top = 0;
    rc.right = w;
    rc.bottom = h;
    static const float blend_factor[4] = {1.0f, 1.0f, 0.5f, 1.0f};

    ID3D10Device_OMSetRenderTargets(g_dev, 1, &g_pt_rtv, NULL);
    ID3D10Device_OMSetBlendState(g_dev, g_pt_bs, blend_factor, 0xFFFFFFFFu);
    ID3D10Device_OMSetDepthStencilState(g_dev, g_pt_ds, 0);
    ID3D10Device_RSSetState(g_dev, g_pt_rs);
    ID3D10Device_RSSetViewports(g_dev, 1, &vp);
    ID3D10Device_RSSetScissorRects(g_dev, 1, &rc);
    ID3D10Device_IASetInputLayout(g_dev, NULL);
    ID3D10Device_IASetPrimitiveTopology(g_dev, D3D10_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    ID3D10Device_VSSetShader(g_dev, g_pt_vs);
    ID3D10Device_PSSetShader(g_dev, g_pt_ps);
    ID3D10Device_PSSetShaderResources(g_dev, 0, 1, &g_pt_srcv);
    ID3D10Device_PSSetSamplers(g_dev, 0, 1, &g_pt_sampler);
    ID3D10Device_Draw(g_dev, 3, 0);

    ID3D10ShaderResourceView *null_srv = NULL;
    ID3D10Device_PSSetShaderResources(g_dev, 0, 1, &null_srv);
    ID3D10Device_OMSetRenderTargets(g_dev, 0, NULL, NULL);
    ID3D10Device_CopyResource(g_dev, (ID3D10Resource *)g_pt_stg, (ID3D10Resource *)g_pt_rt);
    ID3D10Device_Flush(g_dev);

    D3D10_MAPPED_TEXTURE2D m;
    memset(&m, 0, sizeof(m));
    HRESULT hr = ID3D10Texture2D_Map(g_pt_stg, 0, D3D10_MAP_READ, 0, &m);
    if (FAILED(hr) || !m.pData) return false;
    for (int y = 0; y < h; y++) {
        const unsigned char *row = (const unsigned char *)m.pData + (size_t)y * m.RowPitch;
        for (int x = 0; x < w; x++) {
            const unsigned char *q = row + (size_t)x * 4;
            dst[(size_t)y * (size_t)w + (size_t)x] =
                ((uint32_t)q[3] << 24) | ((uint32_t)q[0] << 16) |
                ((uint32_t)q[1] << 8) | (uint32_t)q[2];
        }
    }
    ID3D10Texture2D_Unmap(g_pt_stg, 0);
    return true;
}

#undef D3D_REL

#else /* !_WIN32 */

/* Stubs honestos fora do Windows: D3D10 indisponivel, CPU assume. */
bool ng_d3d10_init(int w, int h) { (void)w; (void)h; return false; }
bool ng_d3d10_ready(void) { return false; }
void ng_d3d10_shutdown(void) {}
bool ng_d3d10_process(const uint32_t *src, int w, int h, uint32_t *dst) {
    (void)src; (void)w; (void)h; (void)dst;
    return false;
}
const char *ng_d3d10_info(void) { return ""; }
bool ng_d3d10_raster_ativo(void) { return false; }
const char *ng_d3d10_raster_motivo(void) { return "Direct3D 10 indisponivel fora do Windows"; }
bool ng_d3d10_raster_malha(int malha_id, const NGNexusVertice3D *verts, size_t n_verts,
                           uintptr_t *out_vbo, size_t *out_n) {
    (void)malha_id; (void)verts; (void)n_verts; (void)out_vbo; (void)out_n;
    return false;
}
bool ng_d3d10_raster_enfileirar(const NGNexusGpuRasterCmd *cmd) {
    (void)cmd;
    return false;
}
bool ng_d3d10_raster_flush(NGNexusCtx *ctx) { (void)ctx; return false; }
bool ng_d3d10_raster_pendente(void) { return false; }
void ng_d3d10_raster_limpar_fila(void) {}
void ng_d3d10_raster_limpar_profundidade(void) {}
void ng_d3d10_raster_invalidar_malha(int malha_id) { (void)malha_id; }

#endif /* _WIN32 */
