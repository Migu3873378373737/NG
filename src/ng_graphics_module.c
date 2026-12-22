/*
 * ng_graphics_module.c — API NG do NG-Graphics (@graphics / Nexus Core).
 *
 * Camada fina e segura entre a linguagem NG e o Nexus Core:
 *   - valida tipos/faixas de todos os argumentos antes de chamar o motor;
 *   - usa a tabela nativa "Graphics" registrada no sistema de modulos atual;
 *   - erros usam o formato oficial de diagnostico da NG (NG-701, erro fatal).
 *
 * Uso:
 *   Importar @graphics
 *   Graphics.Configurar(800, 600, "NG Game", "auto")
 *   Graphics.Abrir()
 *   Enquanto Graphics.Aberto() [
 *       Graphics.Limpar("preto")
 *       Graphics.Retangulo(100, 100, 200, 100, "azul")
 *       Graphics.Circulo(400, 300, 50, "vermelho")
 *       Graphics.Atualizar()
 *   ]
 *   Graphics.Fechar()
 */

#include "ng_graphics.h"
#include "ng_nexus.h"
#include "ng_native_module.h"
#include "ng_value.h"
#include "ng_runtime.h"
#include "ng_error.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define ARQ(interp) ((interp) && (interp)->current_file ? (interp)->current_file : "<graphics>")

/* ------------------------------------------------------------------ */
/* Diagnostico e validacao de argumentos                               */
/* ------------------------------------------------------------------ */

static void falha(NGInterpreter* interp, const char* fn, const char* desc, const char* sug) {
    char titulo[128];
    snprintf(titulo, sizeof(titulo), "Erro Fatal (NG-Graphics): %s", fn ? fn : "erro");
    ng_error_print(NG_ERR_FATAL, titulo, ARQ(interp), 0, 0,
                   desc ? desc : "Falha no subsistema grafico.",
                   sug ? sug : "Consulte a documentacao em NG-GRAPHICS.md.");
}

static bool p_num(NGInterpreter* interp, NGValue* args, size_t argc, size_t i,
                  const char* fn, double* out) {
    if (i >= argc || args[i].type != NG_VAL_NUMBER) {
        falha(interp, fn, "Argumento numerico esperado.",
              "Passe um numero valido (ex.: 100 ou 2.5).");
        return false;
    }
    *out = args[i].as.number;
    return true;
}

static bool p_int(NGInterpreter* interp, NGValue* args, size_t argc, size_t i,
                  const char* fn, int* out) {
    double d;
    if (!p_num(interp, args, argc, i, fn, &d)) return false;
    if (d < -2147483647.0 || d > 2147483647.0) {
        falha(interp, fn, "Numero fora da faixa inteira valida.", "Use um inteiro de 32 bits.");
        return false;
    }
    *out = (int)d;
    return true;
}

static bool p_str(NGInterpreter* interp, NGValue* args, size_t argc, size_t i,
                  const char* fn, const char** out) {
    if (i >= argc || args[i].type != NG_VAL_STRING) {
        falha(interp, fn, "Texto esperado.", "Passe uma string entre aspas.");
        return false;
    }
    *out = args[i].as.string;
    return true;
}

static bool p_bool(NGInterpreter* interp, NGValue* args, size_t argc, size_t i,
                   const char* fn, bool padrao, bool* out) {
    if (i >= argc || args[i].type == NG_VAL_NULL) {
        *out = padrao;
        return true;
    }
    if (args[i].type == NG_VAL_BOOL) {
        *out = args[i].as.boolean;
        return true;
    }
    if (args[i].type == NG_VAL_NUMBER) {
        *out = args[i].as.number != 0.0;
        return true;
    }
    falha(interp, fn, "Booleano esperado (verdadeiro/falso).", "Passe true/false ou 0/1.");
    return false;
}

static bool p_cor(NGInterpreter* interp, NGValue* args, size_t argc, size_t i,
                  const char* fn, NGNexusCor* out) {
    if (i >= argc || args[i].type == NG_VAL_NULL) {
        *out = (NGNexusCor){0, 0, 0, 255};
        return true;
    }
    NGValue v = args[i];
    if (v.type == NG_VAL_STRING) {
        if (ng_nexus_cor_parse(v.as.string, out)) return true;
        char desc[320];
        snprintf(desc, sizeof(desc),
                 "Cor '%s' desconhecida. Cores aceitas: %s.",
                 v.as.string ? v.as.string : "", ng_nexus_cores_conhecidas());
        falha(interp, fn, desc, "Use um nome de cor, \"#rrggbb\" ou um numero 0xRRGGBB.");
        return false;
    }
    if (v.type == NG_VAL_NUMBER) {
        double d = v.as.number;
        if (d < 0.0 || d > 4294967295.0) {
            falha(interp, fn, "Cor numerica fora da faixa 0..0xFFFFFFFF.",
                  "Use 0xRRGGBB ou 0xAARRGGBB.");
            return false;
        }
        uint32_t n = (uint32_t)d;
        if (n > 0xFFFFFFu) {
            out->a = (uint8_t)((n >> 24) & 0xFF);
            out->r = (uint8_t)((n >> 16) & 0xFF);
            out->g = (uint8_t)((n >> 8) & 0xFF);
            out->b = (uint8_t)(n & 0xFF);
        } else {
            out->a = 255;
            out->r = (uint8_t)((n >> 16) & 0xFF);
            out->g = (uint8_t)((n >> 8) & 0xFF);
            out->b = (uint8_t)(n & 0xFF);
        }
        return true;
    }
    falha(interp, fn, "Cor invalida: esperado texto ou numero.",
          "Ex.: \"azul\", \"#3366cc\" ou 0x3366CC.");
    return false;
}

static bool exigir_aberto(NGInterpreter* interp, const char* fn) {
    if (ng_nexus_aberto()) return true;
    falha(interp, fn, "Nenhuma janela do Nexus Core esta aberta.",
          "Chame Graphics.Configurar(...) e Graphics.Abrir() antes de desenhar.");
    return false;
}

/* ------------------------------------------------------------------ */
/* Configuracao e janela                                               */
/* ------------------------------------------------------------------ */

static NGValue g_configurar(NGInterpreter* interp, NGValue* args, size_t argc) {
    NGNexusConfig cfg;
    memset(&cfg, 0, sizeof(cfg));
    cfg.largura = 640;
    cfg.altura = 480;
    cfg.titulo = "NG";
    cfg.renderizador = NG_NEXUS_RENDER_AUTO;

    int l = 640, a = 480;
    if (argc >= 1 && !p_int(interp, args, argc, 0, "Configurar", &l)) return ng_val_null();
    if (argc >= 2 && !p_int(interp, args, argc, 1, "Configurar", &a)) return ng_val_null();
    cfg.largura = l;
    cfg.altura = a;

    if (argc >= 3 && args[2].type == NG_VAL_STRING) cfg.titulo = args[2].as.string;
    else if (argc >= 3 && args[2].type != NG_VAL_NULL) {
        falha(interp, "Configurar", "Titulo deve ser texto.", "Ex.: \"NG Game\".");
        return ng_val_null();
    }

    if (argc >= 4) {
        if (args[3].type == NG_VAL_STRING) {
            const char* r = args[3].as.string;
            if (r && (strcmp(r, "auto") == 0)) cfg.renderizador = NG_NEXUS_RENDER_AUTO;
            else if (r && (strcmp(r, "cpu") == 0)) cfg.renderizador = NG_NEXUS_RENDER_CPU;
            else if (r && (strcmp(r, "vulkan") == 0)) cfg.renderizador = NG_NEXUS_RENDER_VULKAN;
            else if (r && (strcmp(r, "opengl") == 0)) cfg.renderizador = NG_NEXUS_RENDER_OPENGL;
            else if (r && (strcmp(r, "d3d10") == 0 || strcmp(r, "dx10") == 0 ||
                           strcmp(r, "directx10") == 0 || strcmp(r, "direct3d10") == 0)) cfg.renderizador = NG_NEXUS_RENDER_D3D10;
            else {
                falha(interp, "Configurar",
                      "Renderizador deve ser \"auto\", \"cpu\", \"vulkan\", \"opengl\", \"d3d10\" ou \"direct3d10\".",
                      "Sem GPU compativel, o pedido cai para o outro renderer ou CPU.");
                return ng_val_null();
            }
        } else if (args[3].type == NG_VAL_NUMBER) {
            int r = (int)args[3].as.number;
            if (r < 0 || r > 4) {
                falha(interp, "Configurar", "Renderizador numerico invalido (0=auto, 1=cpu, 2=vulkan, 3=opengl, 4=d3d10).", NULL);
                return ng_val_null();
            }
            cfg.renderizador = (NGNexusRenderizador)r;
        } else {
            falha(interp, "Configurar", "Renderizador deve ser texto ou numero.", NULL);
            return ng_val_null();
        }
    }

    if (!ng_nexus_configurar(&cfg)) {
        falha(interp, "Configurar", ng_nexus_ultimo_erro(), "Verifique largura/altura (16..4096).");
        return ng_val_bool(false);
    }
    return ng_val_bool(true);
}

static NGValue g_abrir(NGInterpreter* interp, NGValue* args, size_t argc) {
    (void)args; (void)argc;
    if (!ng_nexus_abrir()) {
        falha(interp, "Abrir", ng_nexus_ultimo_erro(),
              "Chame Configurar antes. Sem display, o backend headless 'null' e usado.");
        return ng_val_bool(false);
    }
    return ng_val_bool(true);
}

static NGValue g_fechar(NGInterpreter* interp, NGValue* args, size_t argc) {
    (void)interp; (void)args; (void)argc;
    return ng_val_bool(ng_nexus_fechar());
}

static NGValue g_aberto(NGInterpreter* interp, NGValue* args, size_t argc) {
    (void)interp; (void)args; (void)argc;
    return ng_val_bool(ng_nexus_aberto());
}

static NGValue g_titulo(NGInterpreter* interp, NGValue* args, size_t argc) {
    if (argc == 0) return ng_val_string(ng_nexus_titulo_atual());
    if (argc == 1 && args[0].type == NG_VAL_STRING) {
        if (!ng_nexus_titulo(args[0].as.string)) {
            falha(interp, "Titulo", ng_nexus_ultimo_erro(), NULL);
            return ng_val_bool(false);
        }
        return ng_val_bool(true);
    }
    if (argc == 1 && args[0].type == NG_VAL_NULL) return ng_val_string(ng_nexus_titulo_atual());
    falha(interp, "Titulo", "Uso: Titulo() devolve o titulo; Titulo(\"novo\") altera.", NULL);
    return ng_val_null();
}

static NGValue g_estado(NGInterpreter* interp, NGValue* args, size_t argc) {
    (void)interp; (void)args; (void)argc;
    switch (ng_nexus_estado()) {
        case NG_NEXUS_ESTADO_NULO: return ng_val_string("nulo");
        case NG_NEXUS_ESTADO_CONFIGURADO: return ng_val_string("configurado");
        case NG_NEXUS_ESTADO_ABERTO: return ng_val_string("aberto");
        case NG_NEXUS_ESTADO_FECHADO: return ng_val_string("fechado");
        default: return ng_val_string("?");
    }
}

static NGValue g_erro(NGInterpreter* interp, NGValue* args, size_t argc) {
    (void)interp; (void)args; (void)argc;
    return ng_val_string(ng_nexus_ultimo_erro());
}

static NGValue g_status(NGInterpreter* interp, NGValue* args, size_t argc) {
    (void)interp; (void)args; (void)argc;
    return ng_val_string(ng_nexus_status());
}

static NGValue g_backend(NGInterpreter* interp, NGValue* args, size_t argc) {
    (void)interp; (void)args; (void)argc;
    return ng_val_string(ng_nexus_backend_atual());
}

static NGValue g_backends(NGInterpreter* interp, NGValue* args, size_t argc) {
    (void)interp; (void)args; (void)argc;
    return ng_val_string(ng_nexus_backends());
}

static NGValue g_renderizador(NGInterpreter* interp, NGValue* args, size_t argc) {
    (void)interp; (void)args; (void)argc;
    return ng_val_string(ng_nexus_renderizador_atual());
}

static NGValue g_gpu_info(NGInterpreter* interp, NGValue* args, size_t argc) {
    (void)interp; (void)args; (void)argc;
    return ng_val_string(ng_nexus_gpu_info());
}

static NGValue g_versao(NGInterpreter* interp, NGValue* args, size_t argc) {
    (void)interp; (void)args; (void)argc;
    return ng_val_string(ng_nexus_versao());
}

static NGValue g_dimensoes(NGInterpreter* interp, NGValue* args, size_t argc) {
    (void)interp; (void)args; (void)argc;
    int l = 0, a = 0;
    ng_nexus_dimensoes(&l, &a);
    NGTable* t = ng_table_new(4);
    if (!t) return ng_val_null();
    ng_table_set(t, "largura", ng_val_number(l));
    ng_table_set(t, "altura", ng_val_number(a));
    return ng_val_table(t);
}

static NGValue g_salvar_frame(NGInterpreter* interp, NGValue* args, size_t argc) {
    const char* caminho = NULL;
    if (!p_str(interp, args, argc, 0, "SalvarFrame", &caminho)) return ng_val_null();
    if (!ng_nexus_salvar_frame(caminho)) {
        falha(interp, "SalvarFrame", ng_nexus_ultimo_erro(),
              "Use extensao .png, .bmp, .ppm ou .tga.");
        return ng_val_bool(false);
    }
    return ng_val_bool(true);
}

/* ------------------------------------------------------------------ */
/* Renderizacao                                                        */
/* ------------------------------------------------------------------ */

static NGValue g_limpar(NGInterpreter* interp, NGValue* args, size_t argc) {
    if (!exigir_aberto(interp, "Limpar")) return ng_val_bool(false);
    NGNexusCor cor;
    if (!p_cor(interp, args, argc, 0, "Limpar", &cor)) return ng_val_null();
    ng_nexus_limpar(cor);
    return ng_val_bool(true);
}

static NGValue g_atualizar(NGInterpreter* interp, NGValue* args, size_t argc) {
    (void)interp; (void)args; (void)argc;
    if (!ng_nexus_atualizar()) return ng_val_bool(false);
    return ng_val_bool(true);
}

static NGValue g_pixel(NGInterpreter* interp, NGValue* args, size_t argc) {
    if (!exigir_aberto(interp, "Pixel")) return ng_val_bool(false);
    int x, y;
    NGNexusCor cor;
    if (!p_int(interp, args, argc, 0, "Pixel", &x)) return ng_val_null();
    if (!p_int(interp, args, argc, 1, "Pixel", &y)) return ng_val_null();
    if (!p_cor(interp, args, argc, 2, "Pixel", &cor)) return ng_val_null();
    ng_nexus_pixel(x, y, cor);
    return ng_val_bool(true);
}

static NGValue g_linha(NGInterpreter* interp, NGValue* args, size_t argc) {
    if (!exigir_aberto(interp, "Linha")) return ng_val_bool(false);
    int x1, y1, x2, y2;
    NGNexusCor cor;
    if (!p_int(interp, args, argc, 0, "Linha", &x1)) return ng_val_null();
    if (!p_int(interp, args, argc, 1, "Linha", &y1)) return ng_val_null();
    if (!p_int(interp, args, argc, 2, "Linha", &x2)) return ng_val_null();
    if (!p_int(interp, args, argc, 3, "Linha", &y2)) return ng_val_null();
    if (!p_cor(interp, args, argc, 4, "Linha", &cor)) return ng_val_null();
    ng_nexus_linha(x1, y1, x2, y2, cor);
    return ng_val_bool(true);
}

static NGValue g_retangulo(NGInterpreter* interp, NGValue* args, size_t argc) {
    if (!exigir_aberto(interp, "Retangulo")) return ng_val_bool(false);
    int x, y, l, a;
    NGNexusCor cor;
    bool preenchido = true;
    if (!p_int(interp, args, argc, 0, "Retangulo", &x)) return ng_val_null();
    if (!p_int(interp, args, argc, 1, "Retangulo", &y)) return ng_val_null();
    if (!p_int(interp, args, argc, 2, "Retangulo", &l)) return ng_val_null();
    if (!p_int(interp, args, argc, 3, "Retangulo", &a)) return ng_val_null();
    if (!p_cor(interp, args, argc, 4, "Retangulo", &cor)) return ng_val_null();
    if (!p_bool(interp, args, argc, 5, "Retangulo", true, &preenchido)) return ng_val_null();
    ng_nexus_retangulo(x, y, l, a, cor, preenchido);
    return ng_val_bool(true);
}

static NGValue g_circulo(NGInterpreter* interp, NGValue* args, size_t argc) {
    if (!exigir_aberto(interp, "Circulo")) return ng_val_bool(false);
    int cx, cy, r;
    NGNexusCor cor;
    bool preenchido = true;
    if (!p_int(interp, args, argc, 0, "Circulo", &cx)) return ng_val_null();
    if (!p_int(interp, args, argc, 1, "Circulo", &cy)) return ng_val_null();
    if (!p_int(interp, args, argc, 2, "Circulo", &r)) return ng_val_null();
    if (!p_cor(interp, args, argc, 3, "Circulo", &cor)) return ng_val_null();
    if (!p_bool(interp, args, argc, 4, "Circulo", true, &preenchido)) return ng_val_null();
    ng_nexus_circulo(cx, cy, r, cor, preenchido);
    return ng_val_bool(true);
}

static NGValue g_triangulo(NGInterpreter* interp, NGValue* args, size_t argc) {
    if (!exigir_aberto(interp, "Triangulo")) return ng_val_bool(false);
    int x1, y1, x2, y2, x3, y3;
    NGNexusCor cor;
    bool preenchido = true;
    if (!p_int(interp, args, argc, 0, "Triangulo", &x1)) return ng_val_null();
    if (!p_int(interp, args, argc, 1, "Triangulo", &y1)) return ng_val_null();
    if (!p_int(interp, args, argc, 2, "Triangulo", &x2)) return ng_val_null();
    if (!p_int(interp, args, argc, 3, "Triangulo", &y2)) return ng_val_null();
    if (!p_int(interp, args, argc, 4, "Triangulo", &x3)) return ng_val_null();
    if (!p_int(interp, args, argc, 5, "Triangulo", &y3)) return ng_val_null();
    if (!p_cor(interp, args, argc, 6, "Triangulo", &cor)) return ng_val_null();
    if (!p_bool(interp, args, argc, 7, "Triangulo", true, &preenchido)) return ng_val_null();
    ng_nexus_triangulo(x1, y1, x2, y2, x3, y3, cor, preenchido);
    return ng_val_bool(true);
}

static NGValue g_texto(NGInterpreter* interp, NGValue* args, size_t argc) {
    if (!exigir_aberto(interp, "Texto")) return ng_val_bool(false);
    int x, y, escala = 1;
    const char* texto = NULL;
    NGNexusCor cor;
    if (!p_int(interp, args, argc, 0, "Texto", &x)) return ng_val_null();
    if (!p_int(interp, args, argc, 1, "Texto", &y)) return ng_val_null();
    if (!p_str(interp, args, argc, 2, "Texto", &texto)) return ng_val_null();
    if (!p_cor(interp, args, argc, 3, "Texto", &cor)) return ng_val_null();
    if (argc >= 5 && !p_int(interp, args, argc, 4, "Texto", &escala)) return ng_val_null();
    if (escala < 1) escala = 1;
    if (escala > 16) escala = 16;
    ng_nexus_texto(x, y, texto, cor, escala);
    return ng_val_bool(true);
}

static NGValue g_cores(NGInterpreter* interp, NGValue* args, size_t argc) {
    (void)interp; (void)args; (void)argc;
    return ng_val_string(ng_nexus_cores_conhecidas());
}

static NGValue g_corhex(NGInterpreter* interp, NGValue* args, size_t argc) {
    NGNexusCor cor;
    if (!p_cor(interp, args, argc, 0, "CorHex", &cor)) return ng_val_null();
    char buf[16];
    snprintf(buf, sizeof(buf), "#%02x%02x%02x", cor.r, cor.g, cor.b);
    return ng_val_string(buf);
}

static NGValue g_corrgba(NGInterpreter* interp, NGValue* args, size_t argc) {
    int r, g, b, a = 255;
    if (!p_int(interp, args, argc, 0, "CorRGBA", &r)) return ng_val_null();
    if (!p_int(interp, args, argc, 1, "CorRGBA", &g)) return ng_val_null();
    if (!p_int(interp, args, argc, 2, "CorRGBA", &b)) return ng_val_null();
    if (argc >= 4 && !p_int(interp, args, argc, 3, "CorRGBA", &a)) return ng_val_null();
    NGNexusCor cor;
    if (!ng_nexus_cor_rgb(r, g, b, a, &cor)) {
        falha(interp, "CorRGBA", "Canais RGBA devem estar entre 0 e 255.", NULL);
        return ng_val_null();
    }
    uint32_t n = ((uint32_t)cor.a << 24) | ((uint32_t)cor.r << 16) |
                 ((uint32_t)cor.g << 8) | (uint32_t)cor.b;
    return ng_val_number((double)n);
}

/* ------------------------------------------------------------------ */
/* Texturas e sprites                                                  */
/* ------------------------------------------------------------------ */

static NGValue g_textura(NGInterpreter* interp, NGValue* args, size_t argc) {
    int l, a;
    if (!p_int(interp, args, argc, 0, "Textura", &l)) return ng_val_null();
    if (!p_int(interp, args, argc, 1, "Textura", &a)) return ng_val_null();
    int id = ng_nexus_textura_criar(l, a);
    if (id <= 0) {
        falha(interp, "Textura", ng_nexus_ultimo_erro(),
              "Dimensoes validas: 1..4096 (area total limitada).");
        return ng_val_number(0);
    }
    return ng_val_number(id);
}

static NGValue g_textura_carregar(NGInterpreter* interp, NGValue* args, size_t argc) {
    const char* caminho = NULL;
    if (!p_str(interp, args, argc, 0, "TexturaCarregar", &caminho)) return ng_val_null();
    int id = ng_nexus_textura_carregar(caminho);
    if (id <= 0) {
        falha(interp, "TexturaCarregar", ng_nexus_ultimo_erro(),
              "Formatos: PPM, BMP, TGA e PNG (com zlib).");
        return ng_val_number(0);
    }
    return ng_val_number(id);
}

static NGValue g_textura_salvar(NGInterpreter* interp, NGValue* args, size_t argc) {
    int id;
    const char* caminho = NULL;
    if (!p_int(interp, args, argc, 0, "TexturaSalvar", &id)) return ng_val_null();
    if (!p_str(interp, args, argc, 1, "TexturaSalvar", &caminho)) return ng_val_null();
    if (!ng_nexus_textura_salvar(id, caminho)) {
        falha(interp, "TexturaSalvar", ng_nexus_ultimo_erro(), NULL);
        return ng_val_bool(false);
    }
    return ng_val_bool(true);
}

static NGValue g_textura_destruir(NGInterpreter* interp, NGValue* args, size_t argc) {
    int id;
    if (!p_int(interp, args, argc, 0, "TexturaDestruir", &id)) return ng_val_null();
    if (!ng_nexus_textura_destruir(id)) {
        falha(interp, "TexturaDestruir", ng_nexus_ultimo_erro(), NULL);
        return ng_val_bool(false);
    }
    return ng_val_bool(true);
}

static NGValue g_textura_dimensoes(NGInterpreter* interp, NGValue* args, size_t argc) {
    int id, l = 0, a = 0;
    if (!p_int(interp, args, argc, 0, "TexturaDimensoes", &id)) return ng_val_null();
    if (!ng_nexus_textura_dimensoes(id, &l, &a)) {
        falha(interp, "TexturaDimensoes", "Textura inexistente.", NULL);
        return ng_val_null();
    }
    NGTable* t = ng_table_new(4);
    if (!t) return ng_val_null();
    ng_table_set(t, "largura", ng_val_number(l));
    ng_table_set(t, "altura", ng_val_number(a));
    return ng_val_table(t);
}

static NGValue g_textura_pixel(NGInterpreter* interp, NGValue* args, size_t argc) {
    int id, x, y;
    if (!p_int(interp, args, argc, 0, "TexturaPixel", &id)) return ng_val_null();
    if (!p_int(interp, args, argc, 1, "TexturaPixel", &x)) return ng_val_null();
    if (!p_int(interp, args, argc, 2, "TexturaPixel", &y)) return ng_val_null();
    NGNexusCor cor;
    if (!ng_nexus_textura_pixel(id, x, y, &cor)) {
        falha(interp, "TexturaPixel", "Textura ou coordenada invalida.", NULL);
        return ng_val_null();
    }
    uint32_t n = ((uint32_t)cor.a << 24) | ((uint32_t)cor.r << 16) |
                 ((uint32_t)cor.g << 8) | (uint32_t)cor.b;
    return ng_val_number((double)n);
}

static NGValue g_textura_pixel_definir(NGInterpreter* interp, NGValue* args, size_t argc) {
    int id, x, y;
    NGNexusCor cor;
    if (!p_int(interp, args, argc, 0, "TexturaPixelDefinir", &id)) return ng_val_null();
    if (!p_int(interp, args, argc, 1, "TexturaPixelDefinir", &x)) return ng_val_null();
    if (!p_int(interp, args, argc, 2, "TexturaPixelDefinir", &y)) return ng_val_null();
    if (!p_cor(interp, args, argc, 3, "TexturaPixelDefinir", &cor)) return ng_val_null();
    if (!ng_nexus_textura_definir_pixel(id, x, y, cor)) {
        falha(interp, "TexturaPixelDefinir", ng_nexus_ultimo_erro(), NULL);
        return ng_val_bool(false);
    }
    return ng_val_bool(true);
}

static NGValue g_textura_limpar(NGInterpreter* interp, NGValue* args, size_t argc) {
    int id;
    NGNexusCor cor;
    if (!p_int(interp, args, argc, 0, "TexturaLimpar", &id)) return ng_val_null();
    if (!p_cor(interp, args, argc, 1, "TexturaLimpar", &cor)) return ng_val_null();
    if (!ng_nexus_textura_limpar(id, cor)) {
        falha(interp, "TexturaLimpar", ng_nexus_ultimo_erro(), NULL);
        return ng_val_bool(false);
    }
    return ng_val_bool(true);
}

static NGValue g_desenhar(NGInterpreter* interp, NGValue* args, size_t argc) {
    if (!exigir_aberto(interp, "Desenhar")) return ng_val_bool(false);
    int id, x, y;
    if (!p_int(interp, args, argc, 0, "Desenhar", &id)) return ng_val_null();
    if (!p_int(interp, args, argc, 1, "Desenhar", &x)) return ng_val_null();
    if (!p_int(interp, args, argc, 2, "Desenhar", &y)) return ng_val_null();
    if (!ng_nexus_textura_desenhar(id, x, y)) {
        falha(interp, "Desenhar", ng_nexus_ultimo_erro(), NULL);
        return ng_val_bool(false);
    }
    return ng_val_bool(true);
}

static NGValue g_sprite(NGInterpreter* interp, NGValue* args, size_t argc) {
    if (!exigir_aberto(interp, "Sprite")) return ng_val_bool(false);
    if (argc < 7) {
        falha(interp, "Sprite", "Uso: Sprite(id, sx, sy, sw, sh, x, y[, dw, dh]).", NULL);
        return ng_val_null();
    }
    int v[9] = {0};
    int n = (int)argc < 9 ? (int)argc : 9;
    for (int k = 0; k < n; k++) {
        if (!p_int(interp, args, argc, (size_t)k, "Sprite", &v[k])) return ng_val_null();
    }
    if (!ng_nexus_sprite(v[0], v[1], v[2], v[3], v[4], v[5], v[6], v[7], v[8])) {
        falha(interp, "Sprite", ng_nexus_ultimo_erro(), NULL);
        return ng_val_bool(false);
    }
    return ng_val_bool(true);
}

/* ------------------------------------------------------------------ */
/* Eventos e entrada                                                   */
/* ------------------------------------------------------------------ */

static const char* nome_tipo_evento(NGNexusTipoEvento t) {
    switch (t) {
        case NG_NEXUS_EVT_FECHAR: return "fechar";
        case NG_NEXUS_EVT_TECLA: return "tecla";
        case NG_NEXUS_EVT_MOUSE_MOVER: return "mouse_mover";
        case NG_NEXUS_EVT_MOUSE_BOTAO: return "mouse_botao";
        case NG_NEXUS_EVT_TOQUE: return "toque";
        case NG_NEXUS_EVT_JANELA: return "janela";
        case NG_NEXUS_EVT_GAMEPAD: return "gamepad";
        default: return "nenhum";
    }
}

static NGValue g_evento(NGInterpreter* interp, NGValue* args, size_t argc) {
    (void)interp; (void)args; (void)argc;
    NGNexusEvento ev;
    if (!ng_nexus_evento(&ev)) return ng_val_null();
    NGTable* t = ng_table_new(16);
    if (!t) return ng_val_null();
    ng_table_set(t, "tipo", ng_val_string(nome_tipo_evento(ev.tipo)));
    ng_table_set(t, "tecla", ng_val_number(ev.tecla));
    ng_table_set(t, "botao", ng_val_number(ev.botao));
    ng_table_set(t, "x", ng_val_number(ev.x));
    ng_table_set(t, "y", ng_val_number(ev.y));
    ng_table_set(t, "largura", ng_val_number(ev.largura));
    ng_table_set(t, "altura", ng_val_number(ev.altura));
    ng_table_set(t, "pressionada", ng_val_bool(ev.pressionada));
    ng_table_set(t, "id", ng_val_number(ev.id));
    return ng_val_table(t);
}

static NGValue g_evento_injetar(NGInterpreter* interp, NGValue* args, size_t argc) {
    const char* tipo = NULL;
    if (!p_str(interp, args, argc, 0, "EventoInjetar", &tipo)) return ng_val_null();

    NGNexusEvento ev;
    memset(&ev, 0, sizeof(ev));

    if (strcmp(tipo, "fechar") == 0) {
        ev.tipo = NG_NEXUS_EVT_FECHAR;
    } else if (strcmp(tipo, "tecla") == 0) {
        if (argc >= 3 && args[1].type == NG_VAL_STRING) {
            ev.tecla = ng_nexus_tecla_codigo(args[1].as.string);
            ev.tipo = NG_NEXUS_EVT_TECLA;
            if (!p_bool(interp, args, argc, 2, "EventoInjetar", true, &ev.pressionada)) return ng_val_null();
        } else {
            if (!p_int(interp, args, argc, 1, "EventoInjetar", &ev.tecla)) return ng_val_null();
            ev.tipo = NG_NEXUS_EVT_TECLA;
            if (!p_bool(interp, args, argc, 2, "EventoInjetar", true, &ev.pressionada)) return ng_val_null();
        }
        if (ev.tecla < 0 || ev.tecla >= NG_NEXUS_TECLAS_MAX) {
            falha(interp, "EventoInjetar", "Codigo de tecla fora da faixa.", NULL);
            return ng_val_bool(false);
        }
    } else if (strcmp(tipo, "mover") == 0) {
        ev.tipo = NG_NEXUS_EVT_MOUSE_MOVER;
        if (!p_int(interp, args, argc, 1, "EventoInjetar", &ev.x)) return ng_val_null();
        if (!p_int(interp, args, argc, 2, "EventoInjetar", &ev.y)) return ng_val_null();
    } else if (strcmp(tipo, "botao") == 0) {
        ev.tipo = NG_NEXUS_EVT_MOUSE_BOTAO;
        if (!p_int(interp, args, argc, 1, "EventoInjetar", &ev.botao)) return ng_val_null();
        if (!p_int(interp, args, argc, 2, "EventoInjetar", &ev.x)) return ng_val_null();
        if (!p_int(interp, args, argc, 3, "EventoInjetar", &ev.y)) return ng_val_null();
        if (!p_bool(interp, args, argc, 4, "EventoInjetar", true, &ev.pressionada)) return ng_val_null();
    } else if (strcmp(tipo, "toque") == 0) {
        ev.tipo = NG_NEXUS_EVT_TOQUE;
        if (!p_int(interp, args, argc, 1, "EventoInjetar", &ev.x)) return ng_val_null();
        if (!p_int(interp, args, argc, 2, "EventoInjetar", &ev.y)) return ng_val_null();
        if (!p_bool(interp, args, argc, 3, "EventoInjetar", true, &ev.pressionada)) return ng_val_null();
    } else if (strcmp(tipo, "janela") == 0) {
        ev.tipo = NG_NEXUS_EVT_JANELA;
        if (!p_int(interp, args, argc, 1, "EventoInjetar", &ev.largura)) return ng_val_null();
        if (!p_int(interp, args, argc, 2, "EventoInjetar", &ev.altura)) return ng_val_null();
    } else {
        falha(interp, "EventoInjetar",
              "Tipo invalido. Use \"fechar\", \"tecla\", \"mover\", \"botao\", \"toque\" ou \"janela\".",
              "Ex.: Graphics.EventoInjetar(\"tecla\", \"espaco\", true)");
        return ng_val_bool(false);
    }
    return ng_val_bool(ng_nexus_evento_injetar(&ev));
}

static NGValue g_evento_limpar(NGInterpreter* interp, NGValue* args, size_t argc) {
    (void)interp; (void)args; (void)argc;
    return ng_val_bool(ng_nexus_evento_limpar());
}

static NGValue g_fechar_janela(NGInterpreter* interp, NGValue* args, size_t argc) {
    (void)interp; (void)args; (void)argc;
    return ng_val_bool(ng_nexus_solicitar_fechamento());
}

static NGValue g_tecla_pressionada(NGInterpreter* interp, NGValue* args, size_t argc) {
    if (argc < 1) {
        falha(interp, "TeclaPressionada", "Informe a tecla (codigo ou nome).",
              "Ex.: Graphics.TeclaPressionada(\"espaco\").");
        return ng_val_null();
    }
    int code;
    if (args[0].type == NG_VAL_STRING) {
        code = ng_nexus_tecla_codigo(args[0].as.string);
        if (code == 0) {
            falha(interp, "TeclaPressionada", "Nome de tecla desconhecido.", NULL);
            return ng_val_bool(false);
        }
    } else if (!p_int(interp, args, argc, 0, "TeclaPressionada", &code)) {
        return ng_val_null();
    }
    return ng_val_bool(ng_nexus_tecla_pressionada(code));
}

static NGValue g_tecla_codigo(NGInterpreter* interp, NGValue* args, size_t argc) {
    const char* nome = NULL;
    if (!p_str(interp, args, argc, 0, "TeclaCodigo", &nome)) return ng_val_null();
    int c = ng_nexus_tecla_codigo(nome);
    if (c == 0) {
        falha(interp, "TeclaCodigo", "Nome de tecla desconhecido.",
              "Nomes: esq, dir, cima, baixo, pgup, pgdn, home, end, espaco, enter, esc, tab, shift, ctrl, alt.");
        return ng_val_number(0);
    }
    return ng_val_number(c);
}

static NGValue g_mouse(NGInterpreter* interp, NGValue* args, size_t argc) {
    (void)interp; (void)args; (void)argc;
    int x = 0, y = 0;
    bool esq = false;
    ng_nexus_mouse(&x, &y, &esq);
    NGTable* t = ng_table_new(6);
    if (!t) return ng_val_null();
    ng_table_set(t, "x", ng_val_number(x));
    ng_table_set(t, "y", ng_val_number(y));
    ng_table_set(t, "botao", ng_val_bool(esq));
    ng_table_set(t, "botao_esq", ng_val_bool(esq));
    int xm = 0, ym = 0;
    bool meio = false;
    ng_nexus_mouse_meio(&xm, &ym, &meio);
    ng_table_set(t, "botao_meio", ng_val_bool(meio));
    return ng_val_table(t);
}

/* ------------------------------------------------------------------ */
/* Tempo / FPS / camera                                                */
/* ------------------------------------------------------------------ */

static NGValue g_roda(NGInterpreter* interp, NGValue* args, size_t argc) {
    (void)interp; (void)args; (void)argc;
    return ng_val_number((double)ng_nexus_roda_consumir());
}

static NGValue g_fps(NGInterpreter* interp, NGValue* args, size_t argc) {
    (void)interp; (void)args; (void)argc;
    return ng_val_number(ng_nexus_fps());
}

static NGValue g_tempo(NGInterpreter* interp, NGValue* args, size_t argc) {
    (void)interp; (void)args; (void)argc;
    return ng_val_number(ng_nexus_tempo());
}

static NGValue g_quadro(NGInterpreter* interp, NGValue* args, size_t argc) {
    (void)interp; (void)args; (void)argc;
    return ng_val_number((double)ng_nexus_quadro());
}

static NGValue g_dormir(NGInterpreter* interp, NGValue* args, size_t argc) {
    int ms;
    if (!p_int(interp, args, argc, 0, "Dormir", &ms)) return ng_val_null();
    if (ms < 0) ms = 0;
    return ng_val_bool(ng_nexus_dormir(ms));
}

static NGValue g_limitar_fps(NGInterpreter* interp, NGValue* args, size_t argc) {
    int fps;
    if (!p_int(interp, args, argc, 0, "LimitarFPS", &fps)) return ng_val_null();
    if (fps < 0) fps = 0;
    return ng_val_bool(ng_nexus_limitar_fps(fps));
}

static NGValue g_max_quadros(NGInterpreter* interp, NGValue* args, size_t argc) {
    (void)interp; (void)args; (void)argc;
    return ng_val_number(ng_nexus_max_quadros());
}

static NGValue g_camera(NGInterpreter* interp, NGValue* args, size_t argc) {
    double x, y, zoom = 1.0;
    if (!p_num(interp, args, argc, 0, "Camera", &x)) return ng_val_null();
    if (!p_num(interp, args, argc, 1, "Camera", &y)) return ng_val_null();
    if (argc >= 3 && !p_num(interp, args, argc, 2, "Camera", &zoom)) return ng_val_null();
    if (zoom <= 0.0 || zoom > 64.0) {
        falha(interp, "Camera", "Zoom deve estar entre 0 (exclusivo) e 64.", NULL);
        return ng_val_bool(false);
    }
    return ng_val_bool(ng_nexus_camera((float)x, (float)y, (float)zoom));
}

static NGValue g_camera_resetar(NGInterpreter* interp, NGValue* args, size_t argc) {
    (void)interp; (void)args; (void)argc;
    return ng_val_bool(ng_nexus_camera_resetar());
}

static NGValue g_estado_salvar(NGInterpreter* interp, NGValue* args, size_t argc) {
    (void)interp; (void)args; (void)argc;
    return ng_val_bool(ng_nexus_estado_salvar());
}

static NGValue g_estado_restaurar(NGInterpreter* interp, NGValue* args, size_t argc) {
    (void)interp; (void)args; (void)argc;
    return ng_val_bool(ng_nexus_estado_restaurar());
}

static NGValue g_viewport(NGInterpreter* interp, NGValue* args, size_t argc) {
    int x, y, l, a;
    if (!p_int(interp, args, argc, 0, "Viewport", &x)) return ng_val_null();
    if (!p_int(interp, args, argc, 1, "Viewport", &y)) return ng_val_null();
    if (!p_int(interp, args, argc, 2, "Viewport", &l)) return ng_val_null();
    if (!p_int(interp, args, argc, 3, "Viewport", &a)) return ng_val_null();
    if (l <= 0 || a <= 0) {
        falha(interp, "Viewport", "Largura e altura devem ser positivas.", NULL);
        return ng_val_bool(false);
    }
    return ng_val_bool(ng_nexus_viewport(x, y, l, a));
}

static NGValue g_viewport_resetar(NGInterpreter* interp, NGValue* args, size_t argc) {
    (void)interp; (void)args; (void)argc;
    return ng_val_bool(ng_nexus_viewport_resetar());
}

/* ------------------------------------------------------------------ */
/* Base 3D (motor suporta 2D + 3D no mesmo framebuffer)                */
/* ------------------------------------------------------------------ */

/* --- selecao de backend / renderizador (biblioteca padrao Vulkan) --- */
static NGValue g_usar_backend(NGInterpreter* interp, NGValue* args, size_t argc) {
    const char* nome = NULL;
    if (argc >= 1) {
        if (!p_str(interp, args, argc, 0, "UsarBackend", &nome)) return ng_val_null();
    }
    ng_nexus_backend_definir(nome ? nome : "");
    if (!nome || !*nome) return ng_val_bool(true);          /* automatico */
    return ng_val_bool(ng_nexus_backend_registrado(nome));  /* existe? */
}

static NGValue g_backend_disponivel(NGInterpreter* interp, NGValue* args, size_t argc) {
    const char* nome = NULL;
    if (argc >= 1 && !p_str(interp, args, argc, 0, "BackendDisponivel", &nome)) return ng_val_null();
    return ng_val_bool(ng_nexus_backend_registrado(nome ? nome : ""));
}

/* --- modo 3D --- */
static NGValue g_modo3d(NGInterpreter* interp, NGValue* args, size_t argc) {
    bool ativo = true;
    if (argc >= 1 && !p_bool(interp, args, argc, 0, "Modo3D", true, &ativo)) return ng_val_null();
    return ng_val_bool(ng_nexus_modo3d(ativo));
}

static NGValue g_modo2d(NGInterpreter* interp, NGValue* args, size_t argc) {
    (void)interp; (void)args; (void)argc;
    return ng_val_bool(ng_nexus_modo3d(false));
}

static NGValue g_em3d(NGInterpreter* interp, NGValue* args, size_t argc) {
    (void)interp; (void)args; (void)argc;
    return ng_val_bool(ng_nexus_em_3d());
}

static NGValue g_camera3d(NGInterpreter* interp, NGValue* args, size_t argc) {
    double px, py, pz, ax, ay, az;
    double ux = 0.0, uy = 1.0, uz = 0.0;
    if (!p_num(interp, args, argc, 0, "Camera3D", &px)) return ng_val_null();
    if (!p_num(interp, args, argc, 1, "Camera3D", &py)) return ng_val_null();
    if (!p_num(interp, args, argc, 2, "Camera3D", &pz)) return ng_val_null();
    if (!p_num(interp, args, argc, 3, "Camera3D", &ax)) return ng_val_null();
    if (!p_num(interp, args, argc, 4, "Camera3D", &ay)) return ng_val_null();
    if (!p_num(interp, args, argc, 5, "Camera3D", &az)) return ng_val_null();
    if (argc >= 9) {
        if (!p_num(interp, args, argc, 6, "Camera3D", &ux)) return ng_val_null();
        if (!p_num(interp, args, argc, 7, "Camera3D", &uy)) return ng_val_null();
        if (!p_num(interp, args, argc, 8, "Camera3D", &uz)) return ng_val_null();
    }
    NGNexusVec3 eye = {(float)px, (float)py, (float)pz};
    NGNexusVec3 center = {(float)ax, (float)ay, (float)az};
    NGNexusVec3 up = {(float)ux, (float)uy, (float)uz};
    return ng_val_bool(ng_nexus_camera3d(eye, center, up));
}

static NGValue g_camera3d_resetar(NGInterpreter* interp, NGValue* args, size_t argc) {
    (void)interp; (void)args; (void)argc;
    return ng_val_bool(ng_nexus_camera3d_resetar());
}

static NGValue g_projecao3d(NGInterpreter* interp, NGValue* args, size_t argc) {
    double fov, aspecto = 1.0, perto = 0.1, longe = 100.0;
    if (!p_num(interp, args, argc, 0, "Projecao3D", &fov)) return ng_val_null();
    if (argc >= 2 && !p_num(interp, args, argc, 1, "Projecao3D", &aspecto)) return ng_val_null();
    if (argc >= 3 && !p_num(interp, args, argc, 2, "Projecao3D", &perto)) return ng_val_null();
    if (argc >= 4 && !p_num(interp, args, argc, 3, "Projecao3D", &longe)) return ng_val_null();
    /* aspecto <= 0: o nucleo marca a projecao como automatica e passa a
       acompanhar redimensionamentos da superficie. */
    if (!ng_nexus_projecao3d((float)fov, (float)aspecto, (float)perto, (float)longe)) {
        falha(interp, "Projecao3D", "Parametros invalidos (fov 1..179, perto>0, longe>perto).", NULL);
        return ng_val_bool(false);
    }
    return ng_val_bool(true);
}

static NGValue g_projecao_orto3d(NGInterpreter* interp, NGValue* args, size_t argc) {
    double esq, dir, baixo, cima, perto, longe;
    if (!p_num(interp, args, argc, 0, "ProjecaoOrto3D", &esq)) return ng_val_null();
    if (!p_num(interp, args, argc, 1, "ProjecaoOrto3D", &dir)) return ng_val_null();
    if (!p_num(interp, args, argc, 2, "ProjecaoOrto3D", &baixo)) return ng_val_null();
    if (!p_num(interp, args, argc, 3, "ProjecaoOrto3D", &cima)) return ng_val_null();
    if (!p_num(interp, args, argc, 4, "ProjecaoOrto3D", &perto)) return ng_val_null();
    if (!p_num(interp, args, argc, 5, "ProjecaoOrto3D", &longe)) return ng_val_null();
    return ng_val_bool(ng_nexus_projecao_orto3d((float)esq, (float)dir, (float)baixo,
                                                (float)cima, (float)perto, (float)longe));
}

static NGValue g_luz3d(NGInterpreter* interp, NGValue* args, size_t argc) {
    double dx, dy, dz;
    NGNexusCor cor = {255, 255, 255, 255};
    if (!p_num(interp, args, argc, 0, "Luz3D", &dx)) return ng_val_null();
    if (!p_num(interp, args, argc, 1, "Luz3D", &dy)) return ng_val_null();
    if (!p_num(interp, args, argc, 2, "Luz3D", &dz)) return ng_val_null();
    if (argc >= 4 && !p_cor(interp, args, argc, 3, "Luz3D", &cor)) return ng_val_null();
    NGNexusVec3 dir = {(float)dx, (float)dy, (float)dz};
    return ng_val_bool(ng_nexus_luz3d(dir, cor));
}

/* Luz solar (Directional Light / WorldEnvironment): direcao + cor + intensidade. */
static NGValue g_luz_sol3d(NGInterpreter* interp, NGValue* args, size_t argc) {
    double dx, dy, dz;
    NGNexusCor cor = {255, 255, 255, 255};
    double intensidade = 1.0;
    if (!p_num(interp, args, argc, 0, "LuzSol3D", &dx)) return ng_val_null();
    if (!p_num(interp, args, argc, 1, "LuzSol3D", &dy)) return ng_val_null();
    if (!p_num(interp, args, argc, 2, "LuzSol3D", &dz)) return ng_val_null();
    if (argc >= 4 && !p_cor(interp, args, argc, 3, "LuzSol3D", &cor)) return ng_val_null();
    if (argc >= 5 && !p_num(interp, args, argc, 4, "LuzSol3D", &intensidade)) return ng_val_null();
    NGNexusVec3 dir = {(float)dx, (float)dy, (float)dz};
    return ng_val_bool(ng_nexus_luz_sol3d(dir, cor, (float)intensidade));
}

static NGValue g_ambiente3d(NGInterpreter* interp, NGValue* args, size_t argc) {
    NGNexusCor cor;
    double intensidade = 1.0;
    if (!p_cor(interp, args, argc, 0, "Ambiente3D", &cor)) return ng_val_null();
    if (argc >= 2 && !p_num(interp, args, argc, 1, "Ambiente3D", &intensidade)) return ng_val_null();
    return ng_val_bool(ng_nexus_ambiente3d_intensidade(cor, (float)intensidade));
}

static NGValue g_culling3d(NGInterpreter* interp, NGValue* args, size_t argc) {
    bool ativo = true;
    if (argc >= 1 && !p_bool(interp, args, argc, 0, "Culling3D", true, &ativo)) return ng_val_null();
    return ng_val_bool(ng_nexus_culling3d(ativo));
}

static NGValue g_sombra3d(NGInterpreter* interp, NGValue* args, size_t argc) {
    bool ativo = true;
    int resolucao = 256;
    if (argc >= 1 && !p_bool(interp, args, argc, 0, "Sombra3D", true, &ativo)) return ng_val_null();
    if (argc >= 2 && !p_int(interp, args, argc, 1, "Sombra3D", &resolucao)) return ng_val_null();
    if (!ng_nexus_sombra3d(ativo)) return ng_val_bool(false);
    return ng_val_bool(ng_nexus_sombra3d_qualidade(resolucao));
}

/* Gizmo de transformacao 3D: "mover" | "rotacionar" | "escalar" | "none". */
static NGValue g_gizmo3d(NGInterpreter* interp, NGValue* args, size_t argc) {
    const char* modo = NULL;
    if (argc >= 1 && !p_str(interp, args, argc, 0, "Gizmo3D", &modo)) return ng_val_null();
    NGNexusGizmoModo m = NG_GIZMO_NONE;
    if (modo) {
        if (strcmp(modo, "mover") == 0) m = NG_GIZMO_MOVER;
        else if (strcmp(modo, "rotacionar") == 0) m = NG_GIZMO_ROTACIONAR;
        else if (strcmp(modo, "escalar") == 0) m = NG_GIZMO_ESCALAR;
    }
    double px = 0, py = 0, pz = 0, tamanho = 1.5;
    NGNexusCor cor = {68, 136, 255, 255};
    if (argc >= 2 && !p_num(interp, args, argc, 1, "Gizmo3D", &px)) return ng_val_null();
    if (argc >= 3 && !p_num(interp, args, argc, 2, "Gizmo3D", &py)) return ng_val_null();
    if (argc >= 4 && !p_num(interp, args, argc, 3, "Gizmo3D", &pz)) return ng_val_null();
    if (argc >= 5 && !p_num(interp, args, argc, 4, "Gizmo3D", &tamanho)) return ng_val_null();
    if (argc >= 6 && !p_cor(interp, args, argc, 5, "Gizmo3D", &cor)) return ng_val_null();
    return ng_val_bool(ng_nexus_gizmo3d(m, (NGNexusVec3){(float)px, (float)py, (float)pz},
                                        (float)tamanho, cor));
}

static NGValue g_luz_ponto3d(NGInterpreter* interp, NGValue* args, size_t argc) {
    double x, y, z, intensidade = 1.0, alcance = 8.0;
    NGNexusCor cor = {255, 255, 255, 255};
    if (!p_num(interp, args, argc, 0, "LuzPonto3D", &x)) return ng_val_null();
    if (!p_num(interp, args, argc, 1, "LuzPonto3D", &y)) return ng_val_null();
    if (!p_num(interp, args, argc, 2, "LuzPonto3D", &z)) return ng_val_null();
    if (argc >= 4 && !p_cor(interp, args, argc, 3, "LuzPonto3D", &cor)) return ng_val_null();
    if (argc >= 5 && !p_num(interp, args, argc, 4, "LuzPonto3D", &intensidade)) return ng_val_null();
    if (argc >= 6 && !p_num(interp, args, argc, 5, "LuzPonto3D", &alcance)) return ng_val_null();
    NGNexusVec3 pos = {(float)x, (float)y, (float)z};
    return ng_val_bool(ng_nexus_luz_ponto3d(pos, cor, (float)intensidade, (float)alcance));
}

static NGValue g_luz_spot3d(NGInterpreter* interp, NGValue* args, size_t argc) {
    double x, y, z, dx, dy, dz, intensidade = 1.0, alcance = 8.0, abertura = 45.0;
    NGNexusCor cor = {255, 255, 255, 255};
    if (!p_num(interp, args, argc, 0, "LuzSpot3D", &x)) return ng_val_null();
    if (!p_num(interp, args, argc, 1, "LuzSpot3D", &y)) return ng_val_null();
    if (!p_num(interp, args, argc, 2, "LuzSpot3D", &z)) return ng_val_null();
    if (!p_num(interp, args, argc, 3, "LuzSpot3D", &dx)) return ng_val_null();
    if (!p_num(interp, args, argc, 4, "LuzSpot3D", &dy)) return ng_val_null();
    if (!p_num(interp, args, argc, 5, "LuzSpot3D", &dz)) return ng_val_null();
    if (argc >= 7 && !p_cor(interp, args, argc, 6, "LuzSpot3D", &cor)) return ng_val_null();
    if (argc >= 8 && !p_num(interp, args, argc, 7, "LuzSpot3D", &intensidade)) return ng_val_null();
    if (argc >= 9 && !p_num(interp, args, argc, 8, "LuzSpot3D", &alcance)) return ng_val_null();
    if (argc >= 10 && !p_num(interp, args, argc, 9, "LuzSpot3D", &abertura)) return ng_val_null();
    NGNexusVec3 pos = {(float)x, (float)y, (float)z};
    NGNexusVec3 dir = {(float)dx, (float)dy, (float)dz};
    return ng_val_bool(ng_nexus_luz_spot3d(pos, dir, cor, (float)intensidade,
                                           (float)alcance, (float)abertura));
}

static NGValue g_luzes_limpar3d(NGInterpreter* interp, NGValue* args, size_t argc) {
    (void)interp; (void)args; (void)argc;
    return ng_val_bool(ng_nexus_luzes_limpar3d());
}

/* --- material 3D --- */
static NGValue g_material_definir(NGInterpreter* interp, NGValue* args, size_t argc) {
    const char* tipo = "padrao";
    NGNexusCor cor = {255, 255, 255, 255};
    if (argc >= 1) {
        if (args[0].type == NG_VAL_STRING) tipo = args[0].as.string ? args[0].as.string : "padrao";
        else { falha(interp, "MaterialDefinir", "Tipo deve ser texto (ex.: \"vidro\", \"metal\", \"copo\").", NULL); return ng_val_bool(false); }
    }
    if (argc >= 2 && !p_cor(interp, args, argc, 1, "MaterialDefinir", &cor)) return ng_val_null();
    return ng_val_bool(ng_nexus_material_definir(tipo, cor));
}

static NGValue g_material_cor(NGInterpreter* interp, NGValue* args, size_t argc) {
    NGNexusCor cor;
    if (!p_cor(interp, args, argc, 0, "MaterialCor", &cor)) return ng_val_null();
    return ng_val_bool(ng_nexus_material_cor(cor));
}

static NGValue g_material_limpar(NGInterpreter* interp, NGValue* args, size_t argc) {
    (void)interp; (void)args; (void)argc;
    return ng_val_bool(ng_nexus_material_limpar());
}

static NGValue g_material_ativo(NGInterpreter* interp, NGValue* args, size_t argc) {
    (void)interp; (void)args; (void)argc;
    return ng_val_bool(ng_nexus_material_ativo());
}

static NGValue g_material_tipo(NGInterpreter* interp, NGValue* args, size_t argc) {
    (void)interp; (void)args; (void)argc;
    return ng_val_string(ng_nexus_material_tipo());
}

static NGValue g_material_parametro(NGInterpreter* interp, NGValue* args, size_t argc) {
    const char* nome = NULL;
    double valor = 0.0;
    if (!p_str(interp, args, argc, 0, "MaterialParametro", &nome)) return ng_val_null();
    if (!p_num(interp, args, argc, 1, "MaterialParametro", &valor)) return ng_val_null();
    if (!ng_nexus_material_parametro(nome, (float)valor)) {
        falha(interp, "MaterialParametro",
              "Parametro desconhecido ou fora da faixa.",
              "Use: metalico, rugosidade, ior (1..3), alfa, transmissao, emissao (>=0), subsuperficie, sheen, clearcoat, especular.");
        return ng_val_bool(false);
    }
    return ng_val_bool(true);
}

static NGValue g_material_emissao(NGInterpreter* interp, NGValue* args, size_t argc) {
    NGNexusCor cor = {255, 255, 255, 255};
    double forca = 1.0;
    if (!p_cor(interp, args, argc, 0, "MaterialEmissao", &cor)) return ng_val_null();
    if (argc >= 2 && !p_num(interp, args, argc, 1, "MaterialEmissao", &forca)) return ng_val_null();
    if (forca < 0.0) forca = 0.0;
    return ng_val_bool(ng_nexus_material_emissao(cor, (float)forca));
}

static NGValue g_material_info(NGInterpreter* interp, NGValue* args, size_t argc) {
    (void)interp; (void)args; (void)argc;
    NGNexusMaterialInfo info;
    if (!ng_nexus_material_info(&info)) return ng_val_null();
    NGTable* t = ng_table_new(20);
    if (!t) return ng_val_null();
    char hex[8];
    snprintf(hex, sizeof(hex), "#%02x%02x%02x", info.cor.r, info.cor.g, info.cor.b);
    ng_table_set(t, "tipo", ng_val_string(info.tipo ? info.tipo : "padrao"));
    ng_table_set(t, "ativo", ng_val_bool(info.ativo));
    ng_table_set(t, "cor", ng_val_string(hex));
    ng_table_set(t, "alfa", ng_val_number(info.alfa));
    ng_table_set(t, "metalico", ng_val_number(info.metalico));
    ng_table_set(t, "rugosidade", ng_val_number(info.rugosidade));
    ng_table_set(t, "ior", ng_val_number(info.ior));
    ng_table_set(t, "transmissao", ng_val_number(info.transmissao));
    ng_table_set(t, "emissao", ng_val_number(info.emissao));
    ng_table_set(t, "subsuperficie", ng_val_number(info.subsuperficie));
    ng_table_set(t, "sheen", ng_val_number(info.sheen));
    ng_table_set(t, "clearcoat", ng_val_number(info.clearcoat));
    ng_table_set(t, "especular", ng_val_number(info.especular));
    return ng_val_table(t);
}

static NGValue g_material_tipos(NGInterpreter* interp, NGValue* args, size_t argc) {
    (void)interp; (void)args; (void)argc;
    return ng_val_string(
        "padrao principled difuso brilho vidro glass copo metal metalico plastico "
        "madeira borracha translucido emissivo subsuperficie sss toon sheen veludo "
        "clearcoat verniz refracao");
}

static NGValue g_limpar3d(NGInterpreter* interp, NGValue* args, size_t argc) {
    NGNexusCor cor;
    if (!p_cor(interp, args, argc, 0, "Limpar3D", &cor)) return ng_val_null();
    if (!exigir_aberto(interp, "Limpar3D")) return ng_val_bool(false);
    ng_nexus_limpar(cor);                 /* 3D: tambem limpa z-buffer */
    return ng_val_bool(true);
}

static NGValue g_limpar_profundidade(NGInterpreter* interp, NGValue* args, size_t argc) {
    (void)interp; (void)args; (void)argc;
    ng_nexus_limpar_profundidade();
    return ng_val_bool(true);
}

/* --- malhas --- */

static NGValue g_malha_cubo(NGInterpreter* interp, NGValue* args, size_t argc) {
    double tam = 1.0;
    NGNexusCor cor = {255, 255, 255, 255};
    if (argc >= 1 && !p_num(interp, args, argc, 0, "MalhaCubo", &tam)) return ng_val_null();
    if (argc >= 2 && !p_cor(interp, args, argc, 1, "MalhaCubo", &cor)) return ng_val_null();
    int id = ng_nexus_malha_cubo((float)tam, cor);
    if (!id) { falha(interp, "MalhaCubo", "Falha ao criar malha.", NULL); return ng_val_number(0); }
    return ng_val_number(id);
}

static NGValue g_malha_esfera(NGInterpreter* interp, NGValue* args, size_t argc) {
    double raio = 1.0;
    int fatias = 16, pilhas = 12;
    NGNexusCor cor = {255, 255, 255, 255};
    if (argc >= 1 && !p_num(interp, args, argc, 0, "MalhaEsfera", &raio)) return ng_val_null();
    if (argc >= 2 && !p_int(interp, args, argc, 1, "MalhaEsfera", &fatias)) return ng_val_null();
    if (argc >= 3 && !p_int(interp, args, argc, 2, "MalhaEsfera", &pilhas)) return ng_val_null();
    if (argc >= 4 && !p_cor(interp, args, argc, 3, "MalhaEsfera", &cor)) return ng_val_null();
    int id = ng_nexus_malha_esfera((float)raio, fatias, pilhas, cor);
    if (!id) { falha(interp, "MalhaEsfera", "Falha ao criar malha.", NULL); return ng_val_number(0); }
    return ng_val_number(id);
}

static NGValue g_malha_cilindro(NGInterpreter* interp, NGValue* args, size_t argc) {
    double raio = 1.0, altura = 1.0;
    int fatias = 16;
    NGNexusCor cor = {255, 255, 255, 255};
    if (argc >= 1 && !p_num(interp, args, argc, 0, "MalhaCilindro", &raio)) return ng_val_null();
    if (argc >= 2 && !p_num(interp, args, argc, 1, "MalhaCilindro", &altura)) return ng_val_null();
    if (argc >= 3 && !p_int(interp, args, argc, 2, "MalhaCilindro", &fatias)) return ng_val_null();
    if (argc >= 4 && !p_cor(interp, args, argc, 3, "MalhaCilindro", &cor)) return ng_val_null();
    int id = ng_nexus_malha_cilindro((float)raio, (float)altura, fatias, cor);
    if (!id) { falha(interp, "MalhaCilindro", "Falha ao criar malha.", NULL); return ng_val_number(0); }
    return ng_val_number(id);
}

static NGValue g_malha_plano(NGInterpreter* interp, NGValue* args, size_t argc) {
    double largura = 1.0, profundidade = 1.0;
    NGNexusCor cor = {255, 255, 255, 255};
    if (argc >= 1 && !p_num(interp, args, argc, 0, "MalhaPlano", &largura)) return ng_val_null();
    if (argc >= 2 && !p_num(interp, args, argc, 1, "MalhaPlano", &profundidade)) return ng_val_null();
    if (argc >= 3 && !p_cor(interp, args, argc, 2, "MalhaPlano", &cor)) return ng_val_null();
    int id = ng_nexus_malha_plano((float)largura, (float)profundidade, cor);
    if (!id) { falha(interp, "MalhaPlano", "Falha ao criar malha.", NULL); return ng_val_number(0); }
    return ng_val_number(id);
}

static NGValue g_malha_engrenagem(NGInterpreter* interp, NGValue* args, size_t argc) {
    double raio_interno, raio_externo, largura;
    int dentes;
    double profundidade;
    NGNexusCor cor = {200, 200, 200, 255};
    if (!p_num(interp, args, argc, 0, "MalhaEngrenagem", &raio_interno)) return ng_val_null();
    if (!p_num(interp, args, argc, 1, "MalhaEngrenagem", &raio_externo)) return ng_val_null();
    if (!p_num(interp, args, argc, 2, "MalhaEngrenagem", &largura)) return ng_val_null();
    if (!p_int(interp, args, argc, 3, "MalhaEngrenagem", &dentes)) return ng_val_null();
    if (!p_num(interp, args, argc, 4, "MalhaEngrenagem", &profundidade)) return ng_val_null();
    if (argc >= 6 && !p_cor(interp, args, argc, 5, "MalhaEngrenagem", &cor)) return ng_val_null();
    int id = ng_nexus_malha_engrenagem((float)raio_interno, (float)raio_externo, (float)largura,
                                       dentes, (float)profundidade, cor);
    if (!id) { falha(interp, "MalhaEngrenagem", "Falha ao criar malha.", NULL); return ng_val_number(0); }
    return ng_val_number(id);
}

/* le lista numerica NG (tabela array) em buffer float */
static bool ler_lista_numeros(NGInterpreter* interp, NGValue v, const char* fn,
                              float** out, size_t* n_out) {
    *out = NULL; *n_out = 0;
    if (v.type != NG_VAL_TABLE || !v.as.table) {
        falha(interp, fn, "Esperado um array numerico (ex.: [1, 2, 3]).", NULL);
        return false;
    }
    NGValue len;
    size_t n = 0;
    if (ng_table_get(v.as.table, "length", &len) && len.type == NG_VAL_NUMBER)
        n = (size_t)(len.as.number < 0 ? 0 : len.as.number);
    float* buf = (float*)malloc((n ? n : 1) * sizeof(float));
    if (!buf) { falha(interp, fn, "Sem memoria.", NULL); return false; }
    for (size_t i = 0; i < n; i++) {
        char key[32];
        NGValue item;
        if (!ng_table_get(v.as.table, ng_index_key((long long)i, key, sizeof(key)), &item) ||
            item.type != NG_VAL_NUMBER) {
            free(buf);
            falha(interp, fn, "Array numerico contem elemento nao-numerico ou faltante.", NULL);
            return false;
        }
        buf[i] = (float)item.as.number;
    }
    *out = buf; *n_out = n;
    return true;
}

static NGValue g_malha_criar(NGInterpreter* interp, NGValue* args, size_t argc) {
    if (argc < 1) {
        falha(interp, "MalhaCriar", "Uso: MalhaCriar(vertices [, indices [, cor]]).", NULL);
        return ng_val_number(0);
    }
    NGNexusCor cor = {255, 255, 255, 255};
    float* verts = NULL; size_t n_verts_f = 0;
    float* idx_f = NULL; size_t n_idx_f = 0;

    if (!ler_lista_numeros(interp, args[0], "MalhaCriar", &verts, &n_verts_f)) return ng_val_number(0);
    if (n_verts_f < 9 || (n_verts_f % 3) != 0) {
        free(verts);
        falha(interp, "MalhaCriar", "vertices deve ser array plano [x,y,z,...] com multiplos de 3.", NULL);
        return ng_val_number(0);
    }
    size_t n_verts = n_verts_f / 3;
    uint32_t* idx = NULL; size_t n_idx = 0;
    if (argc >= 2 && args[1].type == NG_VAL_TABLE) {
        if (!ler_lista_numeros(interp, args[1], "MalhaCriar", &idx_f, &n_idx_f)) { free(verts); return ng_val_number(0); }
        n_idx = n_idx_f - (n_idx_f % 3);
        idx = (uint32_t*)malloc((n_idx ? n_idx : 1) * sizeof(uint32_t));
        if (!idx) { free(verts); free(idx_f); falha(interp, "MalhaCriar", "Sem memoria.", NULL); return ng_val_number(0); }
        for (size_t i = 0; i < n_idx; i++) idx[i] = (uint32_t)(idx_f[i] < 0 ? 0 : idx_f[i]);
    }
    if (argc >= 3 && !p_cor(interp, args, argc, 2, "MalhaCriar", &cor)) {
        free(verts); free(idx_f); free(idx); return ng_val_null();
    }

    NGNexusVertice3D* nv = (NGNexusVertice3D*)calloc(n_verts, sizeof(NGNexusVertice3D));
    if (!nv) { free(verts); free(idx_f); free(idx); falha(interp, "MalhaCriar", "Sem memoria.", NULL); return ng_val_number(0); }
    for (size_t i = 0; i < n_verts; i++) {
        nv[i].x = verts[i * 3 + 0]; nv[i].y = verts[i * 3 + 1]; nv[i].z = verts[i * 3 + 2];
        nv[i].nx = 0.0f; nv[i].ny = 0.0f; nv[i].nz = 1.0f;
        nv[i].r = cor.r; nv[i].g = cor.g; nv[i].b = cor.b; nv[i].a = cor.a;
    }

    int id = ng_nexus_malha_criar();
    bool ok = id && ng_nexus_malha_definir(id, nv, n_verts, idx, n_idx);
    if (!ok) { if (id) ng_nexus_malha_destruir(id); id = 0; }

    free(nv); free(verts); free(idx_f); free(idx);
    if (!id) { falha(interp, "MalhaCriar", "Falha ao criar/definir malha.", NULL); return ng_val_number(0); }
    return ng_val_number(id);
}

static NGValue g_malha_destruir(NGInterpreter* interp, NGValue* args, size_t argc) {
    int id;
    if (!p_int(interp, args, argc, 0, "MalhaDestruir", &id)) return ng_val_null();
    return ng_val_bool(ng_nexus_malha_destruir(id));
}

/* --- desenhar malha 3D --- */
static NGValue g_desenhar3d(NGInterpreter* interp, NGValue* args, size_t argc) {
    int id;
    double px = 0, py = 0, pz = 0;
    double rx = 0, ry = 0, rz = 0;
    double sx = 1, sy = 1, sz = 1;
    if (!p_int(interp, args, argc, 0, "Desenhar3D", &id)) return ng_val_null();
    if (argc >= 4) {
        if (!p_num(interp, args, argc, 1, "Desenhar3D", &px)) return ng_val_null();
        if (!p_num(interp, args, argc, 2, "Desenhar3D", &py)) return ng_val_null();
        if (!p_num(interp, args, argc, 3, "Desenhar3D", &pz)) return ng_val_null();
    }
    if (argc >= 7) {
        if (!p_num(interp, args, argc, 4, "Desenhar3D", &rx)) return ng_val_null();
        if (!p_num(interp, args, argc, 5, "Desenhar3D", &ry)) return ng_val_null();
        if (!p_num(interp, args, argc, 6, "Desenhar3D", &rz)) return ng_val_null();
    }
    if (argc >= 8) {
        double esc = 1.0;
        if (!p_num(interp, args, argc, 7, "Desenhar3D", &esc)) return ng_val_null();
        sx = sy = sz = esc;
    }
    if (argc >= 10) {
        /* escala nao-uniforme: args 8,9,10 = escalaY, escalaZ (arg 8 = escalaX) */
        if (!p_num(interp, args, argc, 8, "Desenhar3D", &sy)) return ng_val_null();
        if (!p_num(interp, args, argc, 9, "Desenhar3D", &sz)) return ng_val_null();
    }
    if (!exigir_aberto(interp, "Desenhar3D")) return ng_val_bool(false);
    bool ok = ng_nexus_desenhar3d(id,
                                  (float)px, (float)py, (float)pz,
                                  (float)rx, (float)ry, (float)rz,
                                  (float)sx, (float)sy, (float)sz);
    return ng_val_bool(ok);
}

/* ------------------------------------------------------------------ */
/* Registro do modulo                                                  */
/* ------------------------------------------------------------------ */

static void load_graphics(NGInterpreter* interp) {
    ng_nexus_init();
    NGTable* t = ng_table_new(64);
    if (!t) return;

    /* Ciclo de vida e configuracao */
    ng_table_set(t, "Configurar", ng_val_native_func("Configurar", g_configurar));
    ng_table_set(t, "Abrir", ng_val_native_func("Abrir", g_abrir));
    ng_table_set(t, "Fechar", ng_val_native_func("Fechar", g_fechar));
    ng_table_set(t, "Aberto", ng_val_native_func("Aberto", g_aberto));
    ng_table_set(t, "Titulo", ng_val_native_func("Titulo", g_titulo));
    ng_table_set(t, "Estado", ng_val_native_func("Estado", g_estado));
    ng_table_set(t, "Dimensoes", ng_val_native_func("Dimensoes", g_dimensoes));
    ng_table_set(t, "Erro", ng_val_native_func("Erro", g_erro));
    ng_table_set(t, "Status", ng_val_native_func("Status", g_status));
    ng_table_set(t, "Backend", ng_val_native_func("Backend", g_backend));
    ng_table_set(t, "Backends", ng_val_native_func("Backends", g_backends));
    ng_table_set(t, "Renderizador", ng_val_native_func("Renderizador", g_renderizador));
    ng_table_set(t, "GPU", ng_val_native_func("GPU", g_gpu_info));
    ng_table_set(t, "Versao", ng_val_native_func("Versao", g_versao));

    /* Renderizacao */
    ng_table_set(t, "Limpar", ng_val_native_func("Limpar", g_limpar));
    ng_table_set(t, "Atualizar", ng_val_native_func("Atualizar", g_atualizar));
    ng_table_set(t, "Pixel", ng_val_native_func("Pixel", g_pixel));
    ng_table_set(t, "Linha", ng_val_native_func("Linha", g_linha));
    ng_table_set(t, "Retangulo", ng_val_native_func("Retangulo", g_retangulo));
    ng_table_set(t, "Circulo", ng_val_native_func("Circulo", g_circulo));
    ng_table_set(t, "Triangulo", ng_val_native_func("Triangulo", g_triangulo));
    ng_table_set(t, "Texto", ng_val_native_func("Texto", g_texto));
    ng_table_set(t, "SalvarFrame", ng_val_native_func("SalvarFrame", g_salvar_frame));

    /* Cores */
    ng_table_set(t, "Cores", ng_val_native_func("Cores", g_cores));
    ng_table_set(t, "CorHex", ng_val_native_func("CorHex", g_corhex));
    ng_table_set(t, "CorRGBA", ng_val_native_func("CorRGBA", g_corrgba));

    /* Texturas e sprites */
    ng_table_set(t, "Textura", ng_val_native_func("Textura", g_textura));
    ng_table_set(t, "TexturaCarregar", ng_val_native_func("TexturaCarregar", g_textura_carregar));
    ng_table_set(t, "TexturaSalvar", ng_val_native_func("TexturaSalvar", g_textura_salvar));
    ng_table_set(t, "TexturaDestruir", ng_val_native_func("TexturaDestruir", g_textura_destruir));
    ng_table_set(t, "TexturaDimensoes", ng_val_native_func("TexturaDimensoes", g_textura_dimensoes));
    ng_table_set(t, "TexturaPixel", ng_val_native_func("TexturaPixel", g_textura_pixel));
    ng_table_set(t, "TexturaPixelDefinir", ng_val_native_func("TexturaPixelDefinir", g_textura_pixel_definir));
    ng_table_set(t, "TexturaLimpar", ng_val_native_func("TexturaLimpar", g_textura_limpar));
    ng_table_set(t, "Desenhar", ng_val_native_func("Desenhar", g_desenhar));
    ng_table_set(t, "Sprite", ng_val_native_func("Sprite", g_sprite));

    /* Eventos e entrada */
    ng_table_set(t, "Evento", ng_val_native_func("Evento", g_evento));
    ng_table_set(t, "EventoInjetar", ng_val_native_func("EventoInjetar", g_evento_injetar));
    ng_table_set(t, "EventoLimpar", ng_val_native_func("EventoLimpar", g_evento_limpar));
    ng_table_set(t, "FecharJanela", ng_val_native_func("FecharJanela", g_fechar_janela));
    ng_table_set(t, "TeclaPressionada", ng_val_native_func("TeclaPressionada", g_tecla_pressionada));
    ng_table_set(t, "TeclaCodigo", ng_val_native_func("TeclaCodigo", g_tecla_codigo));
    ng_table_set(t, "Mouse", ng_val_native_func("Mouse", g_mouse));
    ng_table_set(t, "Roda", ng_val_native_func("Roda", g_roda));

    /* Tempo, FPS e camera */
    ng_table_set(t, "FPS", ng_val_native_func("FPS", g_fps));
    ng_table_set(t, "Tempo", ng_val_native_func("Tempo", g_tempo));
    ng_table_set(t, "Quadro", ng_val_native_func("Quadro", g_quadro));
    ng_table_set(t, "Dormir", ng_val_native_func("Dormir", g_dormir));
    ng_table_set(t, "LimitarFPS", ng_val_native_func("LimitarFPS", g_limitar_fps));
    ng_table_set(t, "MaxQuadros", ng_val_native_func("MaxQuadros", g_max_quadros));
    ng_table_set(t, "Camera", ng_val_native_func("Camera", g_camera));
    ng_table_set(t, "CameraResetar", ng_val_native_func("CameraResetar", g_camera_resetar));
    ng_table_set(t, "EstadoSalvar", ng_val_native_func("EstadoSalvar", g_estado_salvar));
    ng_table_set(t, "EstadoRestaurar", ng_val_native_func("EstadoRestaurar", g_estado_restaurar));
    ng_table_set(t, "Viewport", ng_val_native_func("Viewport", g_viewport));
    ng_table_set(t, "ViewportResetar", ng_val_native_func("ViewportResetar", g_viewport_resetar));

    /* Selecao de backend (biblioteca padrao Vulkan/terminal...) */
    ng_table_set(t, "UsarBackend", ng_val_native_func("UsarBackend", g_usar_backend));
    ng_table_set(t, "BackendDisponivel", ng_val_native_func("BackendDisponivel", g_backend_disponivel));

    /* Base 3D: motor suporta 2D + 3D no mesmo framebuffer */
    ng_table_set(t, "Modo3D", ng_val_native_func("Modo3D", g_modo3d));
    ng_table_set(t, "Modo2D", ng_val_native_func("Modo2D", g_modo2d));
    ng_table_set(t, "Em3D", ng_val_native_func("Em3D", g_em3d));
    ng_table_set(t, "Camera3D", ng_val_native_func("Camera3D", g_camera3d));
    ng_table_set(t, "Camera3DResetar", ng_val_native_func("Camera3DResetar", g_camera3d_resetar));
    ng_table_set(t, "Projecao3D", ng_val_native_func("Projecao3D", g_projecao3d));
    ng_table_set(t, "ProjecaoOrto3D", ng_val_native_func("ProjecaoOrto3D", g_projecao_orto3d));
    ng_table_set(t, "Luz3D", ng_val_native_func("Luz3D", g_luz3d));
    ng_table_set(t, "LuzSol3D", ng_val_native_func("LuzSol3D", g_luz_sol3d));
    ng_table_set(t, "Ambiente3D", ng_val_native_func("Ambiente3D", g_ambiente3d));
    ng_table_set(t, "Culling3D", ng_val_native_func("Culling3D", g_culling3d));
    ng_table_set(t, "Sombra3D", ng_val_native_func("Sombra3D", g_sombra3d));
    ng_table_set(t, "LuzPonto3D", ng_val_native_func("LuzPonto3D", g_luz_ponto3d));
    ng_table_set(t, "LuzSpot3D", ng_val_native_func("LuzSpot3D", g_luz_spot3d));
    ng_table_set(t, "LuzesLimpar3D", ng_val_native_func("LuzesLimpar3D", g_luzes_limpar3d));
    ng_table_set(t, "Gizmo3D", ng_val_native_func("Gizmo3D", g_gizmo3d));
    ng_table_set(t, "Limpar3D", ng_val_native_func("Limpar3D", g_limpar3d));
    ng_table_set(t, "LimparProfundidade", ng_val_native_func("LimparProfundidade", g_limpar_profundidade));
    /* Material 3D */
    ng_table_set(t, "MaterialDefinir", ng_val_native_func("MaterialDefinir", g_material_definir));
    ng_table_set(t, "MaterialCor", ng_val_native_func("MaterialCor", g_material_cor));
    ng_table_set(t, "MaterialLimpar", ng_val_native_func("MaterialLimpar", g_material_limpar));
    ng_table_set(t, "MaterialAtivo", ng_val_native_func("MaterialAtivo", g_material_ativo));
    ng_table_set(t, "MaterialTipo", ng_val_native_func("MaterialTipo", g_material_tipo));
    ng_table_set(t, "MaterialParametro", ng_val_native_func("MaterialParametro", g_material_parametro));
    ng_table_set(t, "MaterialEmissao", ng_val_native_func("MaterialEmissao", g_material_emissao));
    ng_table_set(t, "MaterialInfo", ng_val_native_func("MaterialInfo", g_material_info));
    ng_table_set(t, "MaterialTipos", ng_val_native_func("MaterialTipos", g_material_tipos));
    ng_table_set(t, "MalhaCriar", ng_val_native_func("MalhaCriar", g_malha_criar));
    ng_table_set(t, "MalhaCubo", ng_val_native_func("MalhaCubo", g_malha_cubo));
    ng_table_set(t, "MalhaEsfera", ng_val_native_func("MalhaEsfera", g_malha_esfera));
    ng_table_set(t, "MalhaCilindro", ng_val_native_func("MalhaCilindro", g_malha_cilindro));
    ng_table_set(t, "MalhaPlano", ng_val_native_func("MalhaPlano", g_malha_plano));
    ng_table_set(t, "MalhaEngrenagem", ng_val_native_func("MalhaEngrenagem", g_malha_engrenagem));
    ng_table_set(t, "MalhaDestruir", ng_val_native_func("MalhaDestruir", g_malha_destruir));
    ng_table_set(t, "Desenhar3D", ng_val_native_func("Desenhar3D", g_desenhar3d));

    ng_env_set(interp->globals, "Graphics", ng_val_table(t));
}

void ng_graphics_module_register(void) {
    ng_native_module_register("graphics", load_graphics);
    ng_native_module_register("ng-graphics", load_graphics);
    ng_native_module_register("nggraphics", load_graphics);
    ng_native_module_register("nexus", load_graphics);
}
