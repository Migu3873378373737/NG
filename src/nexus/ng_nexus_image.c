/*
 * ng_nexus_image.c — codecs de imagem do Nexus Core (C11 puro).
 *
 * Escrita (sempre disponivel):
 *   .png  — writer proprio (deflate "stored", mesmo estilo de ng_qr.c)
 *   .ppm  — P6 (PPM binario RGB)
 *   .bmp  — BMP 24 bits (BI_RGB), legivel por qualquer visualizador
 *   .tga  — TGA 32 bits (tipo 2, sem compressao)
 *
 * Leitura:
 *   .ppm  — P6/P3, .bmp — 24/32 BI_RGB, .tga — tipo 2 e 10 (RLE)
 *   .png  — quando compilado com zlib (-DNG_NO_ZLIB desativa); sem zlib a
 *           leitura devolve erro claro em vez de falhar em silencio.
 *
 * Nenhuma dependencia obrigatoria: a escrita PNG nao usa libpng.
 */

#include "ng_nexus_internal.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* ------------------------------------------------------------------ */
/* Utilidades                                                          */
/* ------------------------------------------------------------------ */

static const char* ext_de(const char* caminho) {
    const char* ponto = NULL;
    for (const char* p = caminho; *p; p++) {
        if (*p == '/' || *p == '\\') ponto = NULL;   /* separador zera a busca */
        else if (*p == '.') ponto = p;
    }
    return ponto ? ponto : "";
}

static bool ext_igual(const char* caminho, const char* ext) {
    const char* p = ext_de(caminho);
    while (*p && *ext) {
        char a = *p, b = *ext;
        if (a >= 'A' && a <= 'Z') a = (char)(a - 'A' + 'a');
        if (a != b) return false;
        p++; ext++;
    }
    return *p == '\0' && *ext == '\0';
}

static void seterr(char* erro, size_t cap, const char* msg) {
    if (erro && cap) snprintf(erro, cap, "%s", msg ? msg : "");
}

/* ------------------------------------------------------------------ */
/* PNG writer proprio                                                  */
/* ------------------------------------------------------------------ */

static uint32_t g_crc_tab[256];
static bool g_crc_ok = false;

static void crc_init(void) {
    if (g_crc_ok) return;
    for (uint32_t n = 0; n < 256; n++) {
        uint32_t c = n;
        for (int k = 0; k < 8; k++) c = (c & 1u) ? (0xEDB88320u ^ (c >> 1)) : (c >> 1);
        g_crc_tab[n] = c;
    }
    g_crc_ok = true;
}

static uint32_t crc_bytes(uint32_t c, const uint8_t* b, size_t n) {
    for (size_t i = 0; i < n; i++) c = g_crc_tab[(c ^ b[i]) & 0xFFu] ^ (c >> 8);
    return c;
}

static uint32_t adler32_buf(const uint8_t* b, size_t n) {
    uint32_t a = 1, bb = 0;
    for (size_t i = 0; i < n; i++) {
        a = (a + b[i]) % 65521u;
        bb = (bb + a) % 65521u;
    }
    return (bb << 16) | a;
}

static void put32be(FILE* f, uint32_t v) {
    uint8_t b[4] = {(uint8_t)(v >> 24), (uint8_t)(v >> 16), (uint8_t)(v >> 8), (uint8_t)v};
    fwrite(b, 1, 4, f);
}

static void png_chunk(FILE* f, const char* tipo, const uint8_t* dados, size_t len) {
    put32be(f, (uint32_t)len);
    fwrite(tipo, 1, 4, f);
    if (len) fwrite(dados, 1, len, f);
    uint32_t c = crc_bytes(0xFFFFFFFFu, (const uint8_t*)tipo, 4);
    c = crc_bytes(c, dados, len) ^ 0xFFFFFFFFu;
    put32be(f, c);
}

static bool salvar_png(const uint32_t* px, int l, int a, FILE* f, char* erro, size_t cap) {
    crc_init();
    size_t row = (size_t)l * 4u;
    size_t raw_len = (size_t)a * (row + 1u);
    uint8_t* raw = (uint8_t*)malloc(raw_len);
    if (!raw) { seterr(erro, cap, "Sem memoria para gravar PNG."); return false; }

    /* Empacota 0xAARRGGBB -> RGBA (byte order do arquivo). */
    for (int y = 0; y < a; y++) {
        uint8_t* linha = raw + (size_t)y * (row + 1u);
        linha[0] = 0; /* filtro: none */
        for (int x = 0; x < l; x++) {
            uint32_t p = px[(size_t)y * (size_t)l + (size_t)x];
            linha[1 + (size_t)x * 4 + 0] = (uint8_t)((p >> 16) & 0xFF); /* R */
            linha[1 + (size_t)x * 4 + 1] = (uint8_t)((p >> 8) & 0xFF);  /* G */
            linha[1 + (size_t)x * 4 + 2] = (uint8_t)(p & 0xFF);         /* B */
            linha[1 + (size_t)x * 4 + 3] = (uint8_t)((p >> 24) & 0xFF); /* A */
        }
    }

    /* Stream zlib: cabecalho + blocos deflate "stored" (sem compressao) + adler32. */
    size_t max_blocos = raw_len / 65535u + 2;
    size_t z_len = 2 + max_blocos * 5 + raw_len + 4;
    uint8_t* z = (uint8_t*)malloc(z_len);
    if (!z) { free(raw); seterr(erro, cap, "Sem memoria para gravar PNG."); return false; }

    size_t zp = 0;
    z[zp++] = 0x78; z[zp++] = 0x01; /* CMF/FLG: deflate, janela 32k, sem dict */
    size_t off = 0;
    while (off < raw_len) {
        size_t bloco = raw_len - off;
        if (bloco > 65535u) bloco = 65535u;
        bool ultimo = (off + bloco >= raw_len);
        z[zp++] = ultimo ? 0x01 : 0x00;
        z[zp++] = (uint8_t)(bloco & 0xFF);
        z[zp++] = (uint8_t)((bloco >> 8) & 0xFF);
        z[zp++] = (uint8_t)(~bloco & 0xFF);
        z[zp++] = (uint8_t)((~bloco >> 8) & 0xFF);
        memcpy(z + zp, raw + off, bloco);
        zp += bloco;
        off += bloco;
    }
    uint32_t ad = adler32_buf(raw, raw_len);
    z[zp++] = (uint8_t)((ad >> 24) & 0xFF);
    z[zp++] = (uint8_t)((ad >> 16) & 0xFF);
    z[zp++] = (uint8_t)((ad >> 8) & 0xFF);
    z[zp++] = (uint8_t)(ad & 0xFF);

    static const uint8_t sig[8] = {137, 80, 78, 71, 13, 10, 26, 10};
    fwrite(sig, 1, 8, f);

    uint8_t ihdr[13];
    ihdr[0] = (uint8_t)((l >> 24) & 0xFF); ihdr[1] = (uint8_t)((l >> 16) & 0xFF);
    ihdr[2] = (uint8_t)((l >> 8) & 0xFF);  ihdr[3] = (uint8_t)(l & 0xFF);
    ihdr[4] = (uint8_t)((a >> 24) & 0xFF); ihdr[5] = (uint8_t)((a >> 16) & 0xFF);
    ihdr[6] = (uint8_t)((a >> 8) & 0xFF);  ihdr[7] = (uint8_t)(a & 0xFF);
    ihdr[8] = 8;  /* bit depth */
    ihdr[9] = 6;  /* truecolor + alpha */
    ihdr[10] = 0; ihdr[11] = 0; ihdr[12] = 0;
    png_chunk(f, "IHDR", ihdr, 13);
    png_chunk(f, "IDAT", z, zp);
    png_chunk(f, "IEND", NULL, 0);

    free(z);
    free(raw);
    return true;
}

/* ------------------------------------------------------------------ */
/* Escritores PPM / BMP / TGA                                          */
/* ------------------------------------------------------------------ */

static bool salvar_ppm(const uint32_t* px, int l, int a, FILE* f, char* erro, size_t cap) {
    fprintf(f, "P6\n%d %d\n255\n", l, a);
    uint8_t* linha = (uint8_t*)malloc((size_t)l * 3u);
    if (!linha) { seterr(erro, cap, "Sem memoria para gravar PPM."); return false; }
    for (int y = 0; y < a; y++) {
        for (int x = 0; x < l; x++) {
            uint32_t p = px[(size_t)y * (size_t)l + (size_t)x];
            linha[(size_t)x * 3 + 0] = (uint8_t)((p >> 16) & 0xFF);
            linha[(size_t)x * 3 + 1] = (uint8_t)((p >> 8) & 0xFF);
            linha[(size_t)x * 3 + 2] = (uint8_t)(p & 0xFF);
        }
        fwrite(linha, 1, (size_t)l * 3u, f);
    }
    free(linha);
    return true;
}

static bool salvar_bmp(const uint32_t* px, int l, int a, FILE* f, char* erro, size_t cap) {
    int linha_raw = ((l * 3 + 3) / 4) * 4;
    size_t img = (size_t)linha_raw * (size_t)a;
    size_t offset = 14 + 40;
    uint8_t* buf = (uint8_t*)calloc(1, offset + img);
    if (!buf) { seterr(erro, cap, "Sem memoria para gravar BMP."); return false; }

    buf[0] = 'B'; buf[1] = 'M';
    uint32_t sz = (uint32_t)(offset + img);
    buf[2] = (uint8_t)(sz & 0xFF); buf[3] = (uint8_t)((sz >> 8) & 0xFF);
    buf[4] = (uint8_t)((sz >> 16) & 0xFF); buf[5] = (uint8_t)((sz >> 24) & 0xFF);
    buf[10] = (uint8_t)(offset & 0xFF); buf[11] = (uint8_t)((offset >> 8) & 0xFF);
    buf[14] = 40; /* BITMAPINFOHEADER */
    buf[18] = (uint8_t)(l & 0xFF); buf[19] = (uint8_t)((l >> 8) & 0xFF);
    buf[20] = (uint8_t)((l >> 16) & 0xFF); buf[21] = (uint8_t)((l >> 24) & 0xFF);
    int neg_a = -a;
    buf[22] = (uint8_t)(neg_a & 0xFF); buf[23] = (uint8_t)((neg_a >> 8) & 0xFF);
    buf[24] = (uint8_t)((neg_a >> 16) & 0xFF); buf[25] = (uint8_t)((neg_a >> 24) & 0xFF);
    buf[26] = 1; buf[28] = 24; /* 1 plano, 24 bpp */
    /* comprimento da imagem ja escrito (little endian em buf[34..37]) */
    buf[34] = (uint8_t)(img & 0xFF); buf[35] = (uint8_t)((img >> 8) & 0xFF);
    buf[36] = (uint8_t)((img >> 16) & 0xFF); buf[37] = (uint8_t)((img >> 24) & 0xFF);

    for (int y = 0; y < a; y++) {
        uint8_t* linha = buf + offset + (size_t)y * (size_t)linha_raw;
        for (int x = 0; x < l; x++) {
            uint32_t p = px[(size_t)y * (size_t)l + (size_t)x];
            linha[(size_t)x * 3 + 0] = (uint8_t)(p & 0xFF);         /* B */
            linha[(size_t)x * 3 + 1] = (uint8_t)((p >> 8) & 0xFF);  /* G */
            linha[(size_t)x * 3 + 2] = (uint8_t)((p >> 16) & 0xFF); /* R */
        }
    }
    fwrite(buf, 1, offset + img, f);
    free(buf);
    return true;
}

static bool salvar_tga(const uint32_t* px, int l, int a, FILE* f, char* erro, size_t cap) {
    uint8_t hdr[18] = {0};
    hdr[2] = 2;                       /* truecolor sem compressao */
    hdr[12] = (uint8_t)(l & 0xFF); hdr[13] = (uint8_t)((l >> 8) & 0xFF);
    hdr[14] = (uint8_t)(a & 0xFF); hdr[15] = (uint8_t)((a >> 8) & 0xFF);
    hdr[16] = 32;                     /* bpp */
    hdr[17] = 0x28;                   /* top-left, 8 bits de alpha */
    if (fwrite(hdr, 1, 18, f) != 18) { seterr(erro, cap, "Falha ao gravar cabecalho TGA."); return false; }

    uint8_t* linha = (uint8_t*)malloc((size_t)l * 4u);
    if (!linha) { seterr(erro, cap, "Sem memoria para gravar TGA."); return false; }
    for (int y = 0; y < a; y++) {
        for (int x = 0; x < l; x++) {
            uint32_t p = px[(size_t)y * (size_t)l + (size_t)x];
            linha[(size_t)x * 4 + 0] = (uint8_t)(p & 0xFF);
            linha[(size_t)x * 4 + 1] = (uint8_t)((p >> 8) & 0xFF);
            linha[(size_t)x * 4 + 2] = (uint8_t)((p >> 16) & 0xFF);
            linha[(size_t)x * 4 + 3] = (uint8_t)((p >> 24) & 0xFF);
        }
        if (fwrite(linha, 1, (size_t)l * 4u, f) != (size_t)l * 4u) {
            free(linha);
            seterr(erro, cap, "Falha ao gravar pixels TGA.");
            return false;
        }
    }
    free(linha);
    return true;
}

bool ng_nexus_img_salvar(const char* caminho, const uint32_t* px, int l, int a,
                         char* erro, size_t erro_cap) {
    if (!caminho || !px || l <= 0 || a <= 0) {
        seterr(erro, erro_cap, "Parametros invalidos para salvar imagem.");
        return false;
    }
    FILE* f = fopen(caminho, "wb");
    if (!f) {
        if (erro && erro_cap) snprintf(erro, erro_cap, "Nao foi possivel criar '%s'.", caminho);
        return false;
    }
    bool ok;
    if (ext_igual(caminho, ".png")) {
        ok = salvar_png(px, l, a, f, erro, erro_cap);
    } else if (ext_igual(caminho, ".ppm") || ext_igual(caminho, ".pnm")) {
        ok = salvar_ppm(px, l, a, f, erro, erro_cap);
    } else if (ext_igual(caminho, ".bmp")) {
        ok = salvar_bmp(px, l, a, f, erro, erro_cap);
    } else if (ext_igual(caminho, ".tga")) {
        ok = salvar_tga(px, l, a, f, erro, erro_cap);
    } else {
        /* Formato nao reconhecido: grava PNG (o mais portavel). */
        ok = salvar_png(px, l, a, f, erro, erro_cap);
    }
    if (fclose(f) != 0) ok = false;
    if (!ok && erro && erro_cap && !erro[0]) snprintf(erro, erro_cap, "Falha ao gravar '%s'.", caminho);
    return ok;
}

/* ------------------------------------------------------------------ */
/* Leitores                                                            */
/* ------------------------------------------------------------------ */

static bool ler_todos(FILE* f, uint8_t** out, size_t* out_len) {
    if (fseek(f, 0, SEEK_END) != 0) return false;
    long sz = ftell(f);
    if (sz < 0 || sz > 256L * 1024 * 1024) return false;
    if (fseek(f, 0, SEEK_SET) != 0) return false;
    uint8_t* b = (uint8_t*)malloc((size_t)sz + 1);
    if (!b) return false;
    size_t n = fread(b, 1, (size_t)sz, f);
    b[n] = 0;
    *out = b;
    *out_len = n;
    return true;
}

static bool area_valida(int l, int a) {
    return l > 0 && a > 0 && l <= NG_NEXUS_DIM_MAX && a <= NG_NEXUS_DIM_MAX &&
           (int64_t)l * (int64_t)a <= NG_NEXUS_PIXELS_MAX;
}

/* ---- PPM (P6 binario e P3 ascii) ---- */
static bool carregar_ppm(const uint8_t* d, size_t n, uint32_t** out, int* ol, int* oa,
                         char* erro, size_t cap) {
    size_t i = 0;
    if (n < 2 || d[0] != 'P' || (d[1] != '6' && d[1] != '3')) {
        seterr(erro, cap, "PPM invalido (esperado P6 ou P3).");
        return false;
    }
    bool ascii = (d[1] == '3');
    i = 2;

    int vals[3];
    for (int k = 0; k < 3;) {
        while (i < n && (d[i] == ' ' || d[i] == '\t' || d[i] == '\n' || d[i] == '\r')) i++;
        if (i < n && d[i] == '#') { while (i < n && d[i] != '\n') i++; continue; }
        if (i >= n) { seterr(erro, cap, "PPM truncado no cabecalho."); return false; }
        char* fim = NULL;
        long v = strtol((const char*)d + i, &fim, 10);
        if (fim == (const char*)d + i) { seterr(erro, cap, "PPM com cabecalho invalido."); return false; }
        i = (size_t)(fim - (const char*)d);
        if (k < 3) vals[k++] = (int)v;
    }
    int l = vals[0], a = vals[1], maxv = vals[2];
    if (!area_valida(l, a) || maxv <= 0 || maxv > 255) {
        seterr(erro, cap, "PPM com dimensoes ou maxval invalidos.");
        return false;
    }
    if (ascii) {
        i++;
        uint32_t* px = (uint32_t*)malloc((size_t)l * (size_t)a * sizeof(uint32_t));
        if (!px) { seterr(erro, cap, "Sem memoria para a imagem PPM."); return false; }
        for (size_t p = 0; p < (size_t)l * (size_t)a; p++) {
            int rgb[3];
            for (int k = 0; k < 3; k++) {
                while (i < n && (d[i] == ' ' || d[i] == '\t' || d[i] == '\n' || d[i] == '\r')) i++;
                if (i >= n) { free(px); seterr(erro, cap, "PPM ASCII truncado."); return false; }
                rgb[k] = (int)strtol((const char*)d + i, NULL, 10);
                while (i < n && d[i] >= '0' && d[i] <= '9') i++;
            }
            px[p] = 0xFF000000u | ((uint32_t)(rgb[0] & 0xFF) << 16) |
                    ((uint32_t)(rgb[1] & 0xFF) << 8) | (uint32_t)(rgb[2] & 0xFF);
        }
        *out = px; *ol = l; *oa = a;
        return true;
    }
    /* binario: um byte de separacao apos o cabecalho */
    while (i < n && (d[i] == ' ' || d[i] == '\t' || d[i] == '\n' || d[i] == '\r')) i++;
    size_t preciso = (size_t)l * (size_t)a * 3u;
    if (n - i < preciso) { seterr(erro, cap, "PPM sem dados suficientes."); return false; }
    uint32_t* px = (uint32_t*)malloc((size_t)l * (size_t)a * sizeof(uint32_t));
    if (!px) { seterr(erro, cap, "Sem memoria para a imagem PPM."); return false; }
    for (size_t p = 0; p < (size_t)l * (size_t)a; p++) {
        px[p] = 0xFF000000u | ((uint32_t)d[i + p * 3] << 16) |
                ((uint32_t)d[i + p * 3 + 1] << 8) | (uint32_t)d[i + p * 3 + 2];
    }
    *out = px; *ol = l; *oa = a;
    return true;
}

/* ---- BMP 24/32 BI_RGB ---- */
static bool carregar_bmp(const uint8_t* d, size_t n, uint32_t** out, int* ol, int* oa,
                         char* erro, size_t cap) {
    if (n < 54 || d[0] != 'B' || d[1] != 'M') { seterr(erro, cap, "BMP invalido."); return false; }
    uint32_t offset = (uint32_t)d[10] | ((uint32_t)d[11] << 8) |
                      ((uint32_t)d[12] << 16) | ((uint32_t)d[13] << 24);
    int32_t l = (int32_t)((uint32_t)d[18] | ((uint32_t)d[19] << 8) |
                          ((uint32_t)d[20] << 16) | ((uint32_t)d[21] << 24));
    int32_t a = (int32_t)((uint32_t)d[22] | ((uint32_t)d[23] << 8) |
                          ((uint32_t)d[24] << 16) | ((uint32_t)d[25] << 24));
    uint16_t bpp = (uint16_t)(d[28] | (d[29] << 8));
    uint32_t comp = (uint32_t)d[30] | ((uint32_t)d[31] << 8) |
                    ((uint32_t)d[32] << 16) | ((uint32_t)d[33] << 24);
    bool top_down = false;
    if (a < 0) { top_down = true; a = -a; }
    if (!area_valida((int)l, (int)a) || (bpp != 24 && bpp != 32) || comp != 0) {
        seterr(erro, cap, "BMP nao suportado (use 24/32 bits, sem compressao).");
        return false;
    }
    int canais = bpp / 8;
    int linha_raw = (((int)l * canais) + 3) / 4 * 4;
    if (n < (size_t)offset + (size_t)linha_raw * (size_t)a) {
        seterr(erro, cap, "BMP truncado."); return false;
    }
    uint32_t* px = (uint32_t*)malloc((size_t)l * (size_t)a * sizeof(uint32_t));
    if (!px) { seterr(erro, cap, "Sem memoria para a imagem BMP."); return false; }
    for (int y = 0; y < a; y++) {
        int sy = top_down ? y : (a - 1 - y);
        const uint8_t* linha = d + offset + (size_t)sy * (size_t)linha_raw;
        for (int x = 0; x < l; x++) {
            const uint8_t* q = linha + (size_t)x * (size_t)canais;
            uint8_t al = (canais == 4) ? q[3] : 255;
            px[(size_t)y * (size_t)l + (size_t)x] =
                ((uint32_t)al << 24) | ((uint32_t)q[2] << 16) |
                ((uint32_t)q[1] << 8) | (uint32_t)q[0];
        }
    }
    *out = px; *ol = (int)l; *oa = (int)a;
    return true;
}

/* ---- TGA tipo 2 (raw) e 10 (RLE), 24/32 bits ---- */
static bool carregar_tga(const uint8_t* d, size_t n, uint32_t** out, int* ol, int* oa,
                         char* erro, size_t cap) {
    if (n < 18) { seterr(erro, cap, "TGA truncado."); return false; }
    uint8_t tipo = d[2];
    int l = d[12] | (d[13] << 8);
    int a = d[14] | (d[15] << 8);
    int bpp = d[16];
    int origem = d[17] & 0x30; /* 0x20 = top-left */
    if (!area_valida(l, a) || (bpp != 24 && bpp != 32) || (tipo != 2 && tipo != 10)) {
        seterr(erro, cap, "TGA nao suportado (use truecolor 24/32, tipo 2 ou 10).");
        return false;
    }
    int canais = bpp / 8;
    size_t i = 18 + d[0]; /* pula o campo de ID */
    uint32_t* px = (uint32_t*)malloc((size_t)l * (size_t)a * sizeof(uint32_t));
    if (!px) { seterr(erro, cap, "Sem memoria para a imagem TGA."); return false; }

    size_t total = (size_t)l * (size_t)a;
    size_t p = 0;
    if (tipo == 2) {
        if (n < i + total * (size_t)canais) { free(px); seterr(erro, cap, "TGA sem dados suficientes."); return false; }
        for (size_t k = 0; k < total; k++, i += (size_t)canais) {
            uint8_t al = (canais == 4) ? d[i + 3] : 255;
            px[k] = ((uint32_t)al << 24) | ((uint32_t)d[i + 2] << 16) |
                    ((uint32_t)d[i + 1] << 8) | (uint32_t)d[i];
        }
        p = total;
    } else {
        /* RLE: pacotes de 1..128 pixels */
        while (p < total && i < n) {
            uint8_t hdrb = d[i++];
            int conta = (hdrb & 0x7F) + 1;
            if (hdrb & 0x80) {
                if (i + (size_t)canais > n) break;
                uint8_t al = (canais == 4) ? d[i + 3] : 255;
                uint32_t cor = ((uint32_t)al << 24) | ((uint32_t)d[i + 2] << 16) |
                               ((uint32_t)d[i + 1] << 8) | (uint32_t)d[i];
                i += (size_t)canais;
                for (int k = 0; k < conta && p < total; k++) px[p++] = cor;
            } else {
                for (int k = 0; k < conta && p < total; k++) {
                    if (i + (size_t)canais > n) { p = total; break; }
                    uint8_t al = (canais == 4) ? d[i + 3] : 255;
                    px[p++] = ((uint32_t)al << 24) | ((uint32_t)d[i + 2] << 16) |
                              ((uint32_t)d[i + 1] << 8) | (uint32_t)d[i];
                    i += (size_t)canais;
                }
            }
        }
        if (p < total) { free(px); seterr(erro, cap, "TGA RLE truncado."); return false; }
    }

    if ((origem & 0x20) == 0) {
        /* origem bottom-left: espelha verticalmente */
        for (int y = 0; y < a / 2; y++) {
            uint32_t* topo = px + (size_t)y * (size_t)l;
            uint32_t* base = px + (size_t)(a - 1 - y) * (size_t)l;
            for (int x = 0; x < l; x++) { uint32_t t = topo[x]; topo[x] = base[x]; base[x] = t; }
        }
    }
    *out = px; *ol = l; *oa = a;
    return true;
}

/* ---- PNG (zlib opcional) ---- */
#ifndef NG_NO_ZLIB
#  if defined(__has_include)
#    if __has_include(<zlib.h>)
#      define NG_NEXUS_PNG_LOAD 1
#    endif
#  endif
#endif

#ifdef NG_NEXUS_PNG_LOAD
#include <zlib.h>

static uint32_t paeth(int a, int b, int c) {
    int p = a + b - c;
    int pa = abs(p - a), pb = abs(p - b), pc = abs(p - c);
    if (pa <= pb && pa <= pc) return (uint32_t)a;
    if (pb <= pc) return (uint32_t)b;
    return (uint32_t)c;
}

static bool carregar_png(const uint8_t* d, size_t n, uint32_t** out, int* ol, int* oa,
                         char* erro, size_t cap) {
    static const uint8_t sig[8] = {137, 80, 78, 71, 13, 10, 26, 10};
    if (n < 8 || memcmp(d, sig, 8) != 0) { seterr(erro, cap, "PNG invalido."); return false; }

    size_t i = 8;
    int l = 0, a = 0;
    uint8_t tipo_cor = 0, bit_depth = 0, interlace = 0;
    uint8_t* idat = NULL;
    size_t idat_len = 0;
    bool achou_ihdr = false;

    while (i + 8 <= n) {
        uint32_t len = ((uint32_t)d[i] << 24) | ((uint32_t)d[i + 1] << 16) |
                       ((uint32_t)d[i + 2] << 8) | (uint32_t)d[i + 3];
        const uint8_t* tipo = d + i + 4;
        if ((uint64_t)i + 12 + len > n) { free(idat); seterr(erro, cap, "PNG truncado."); return false; }
        const uint8_t* corpo = d + i + 8;
        if (memcmp(tipo, "IHDR", 4) == 0 && len >= 13) {
            l = (int)(((uint32_t)corpo[0] << 24) | ((uint32_t)corpo[1] << 16) |
                      ((uint32_t)corpo[2] << 8) | corpo[3]);
            a = (int)(((uint32_t)corpo[4] << 24) | ((uint32_t)corpo[5] << 16) |
                      ((uint32_t)corpo[6] << 8) | corpo[7]);
            bit_depth = corpo[8];
            tipo_cor = corpo[9];
            interlace = corpo[12];
            achou_ihdr = true;
        } else if (memcmp(tipo, "IDAT", 4) == 0) {
            uint8_t* novo = (uint8_t*)realloc(idat, idat_len + len);
            if (!novo) { free(idat); seterr(erro, cap, "Sem memoria para o PNG."); return false; }
            idat = novo;
            memcpy(idat + idat_len, corpo, len);
            idat_len += len;
        } else if (memcmp(tipo, "IEND", 4) == 0) {
            break;
        }
        i += 12 + len;
    }

    if (!achou_ihdr || !idat || idat_len == 0) {
        free(idat); seterr(erro, cap, "PNG sem IHDR/IDAT.");
        return false;
    }
    int canais;
    switch (tipo_cor) {
        case 0: canais = 1; break;
        case 2: canais = 3; break;
        case 4: canais = 2; break;
        case 6: canais = 4; break;
        default:
            free(idat); seterr(erro, cap, "PNG com cor paleta/indices nao suportado.");
            return false;
    }
    if (bit_depth != 8 || interlace != 0 || !area_valida(l, a)) {
        free(idat); seterr(erro, cap, "PNG nao suportado (use 8 bits, sem entrelacamento).");
        return false;
    }

    size_t stride = (size_t)l * (size_t)canais;
    size_t bruto_len = ((size_t)stride + 1u) * (size_t)a;
    uint8_t* bruto = (uint8_t*)malloc(bruto_len);
    if (!bruto) { free(idat); seterr(erro, cap, "Sem memoria para descomprimir PNG."); return false; }

    z_stream zs;
    memset(&zs, 0, sizeof(zs));
    zs.next_in = idat;
    zs.avail_in = (uInt)idat_len;
    zs.next_out = bruto;
    zs.avail_out = (uInt)bruto_len;
    int zr = inflateInit(&zs);
    if (zr == Z_OK) {
        zr = inflate(&zs, Z_FINISH);
        inflateEnd(&zs);
    }
    size_t obtido = bruto_len - zs.avail_out;
    free(idat);
    if (zr != Z_STREAM_END && obtido < bruto_len) {
        free(bruto);
        seterr(erro, cap, "PNG com dados deflate corrompidos ou incompletos.");
        return false;
    }

    /* Filtros de linha (PNG spec). */
    size_t bpp = (size_t)canais;
    for (size_t y = 0; y < (size_t)a; y++) {
        uint8_t filtro = bruto[y * (stride + 1)];
        uint8_t* linha = bruto + y * (stride + 1) + 1;
        uint8_t* anterior = (y > 0) ? bruto + (y - 1) * (stride + 1) + 1 : NULL;
        for (size_t x = 0; x < stride; x++) {
            uint8_t esq = (x >= bpp) ? linha[x - bpp] : 0;
            uint8_t acima = anterior ? anterior[x] : 0;
            uint8_t sup_esq = (anterior && x >= bpp) ? anterior[x - bpp] : 0;
            uint8_t v = linha[x];
            switch (filtro) {
                case 0: break;
                case 1: linha[x] = (uint8_t)(v + esq); break;
                case 2: linha[x] = (uint8_t)(v + acima); break;
                case 3: linha[x] = (uint8_t)(v + ((unsigned)esq + acima) / 2); break;
                case 4: linha[x] = (uint8_t)(v + paeth(esq, acima, sup_esq)); break;
                default: free(bruto); seterr(erro, cap, "PNG com filtro de linha desconhecido."); return false;
            }
        }
    }

    uint32_t* px = (uint32_t*)malloc((size_t)l * (size_t)a * sizeof(uint32_t));
    if (!px) { free(bruto); seterr(erro, cap, "Sem memoria para a imagem PNG."); return false; }
    for (int y = 0; y < a; y++) {
        const uint8_t* linha = bruto + (size_t)y * (stride + 1) + 1;
        for (int x = 0; x < l; x++) {
            uint8_t r, g, b, al;
            const uint8_t* q = linha + (size_t)x * bpp;
            switch (tipo_cor) {
                case 0: r = g = b = q[0]; al = 255; break;
                case 2: r = q[0]; g = q[1]; b = q[2]; al = 255; break;
                case 4: r = g = b = q[0]; al = q[1]; break;
                default: r = q[0]; g = q[1]; b = q[2]; al = q[3]; break;
            }
            px[(size_t)y * (size_t)l + (size_t)x] =
                ((uint32_t)al << 24) | ((uint32_t)r << 16) | ((uint32_t)g << 8) | b;
        }
    }
    free(bruto);
    *out = px; *ol = l; *oa = a;
    return true;
}
#endif /* NG_NEXUS_PNG_LOAD */

bool ng_nexus_img_carregar(const char* caminho, uint32_t** px, int* l, int* a,
                           char* erro, size_t erro_cap) {
    if (!caminho || !px || !l || !a) { seterr(erro, erro_cap, "Parametros invalidos."); return false; }
    FILE* f = fopen(caminho, "rb");
    if (!f) {
        if (erro && erro_cap) snprintf(erro, erro_cap, "Imagem '%s' nao encontrada.", caminho);
        return false;
    }
    uint8_t* dados = NULL;
    size_t n = 0;
    if (!ler_todos(f, &dados, &n)) {
        fclose(f);
        seterr(erro, erro_cap, "Nao foi possivel ler o arquivo de imagem.");
        return false;
    }
    fclose(f);

    bool ok = false;
    if (n >= 8 && dados[0] == 137 && dados[1] == 'P') {
#ifdef NG_NEXUS_PNG_LOAD
        ok = carregar_png(dados, n, px, l, a, erro, erro_cap);
#else
        seterr(erro, erro_cap,
               "Leitura de PNG requer zlib; compile com zlib16/libpng dev ou use .bmp/.ppm/.tga.");
#endif
    } else if (n >= 2 && dados[0] == 'P' && (dados[1] == '6' || dados[1] == '3')) {
        ok = carregar_ppm(dados, n, px, l, a, erro, erro_cap);
    } else if (n >= 2 && dados[0] == 'B' && dados[1] == 'M') {
        ok = carregar_bmp(dados, n, px, l, a, erro, erro_cap);
    } else if (n > 18) {
        ok = carregar_tga(dados, n, px, l, a, erro, erro_cap);
    } else {
        seterr(erro, erro_cap, "Formato de imagem nao reconhecido.");
    }
    free(dados);
    return ok;
}
