/*
 * ng_nexus_window_term.c — backend de TERMINAL do Nexus Core.
 *
 * Apresenta o framebuffer (CPU) direto no terminal:
 *   - modo ANSI 24-bit: meio-bloco superior U+2580 com fg/bg por celula,
 *     dois pixels verticais por caractere; cursor oculto; cursor-home por quadro;
 *   - modo ASCII: rampa de densidade (sem escape codes), 1 celula por pixel-quad;
 *   - redimensiona (amostra) o framebuffer para o tamanho do terminal;
 *   - sem dependencias: ioctl TIOCGWINSZ no Unix; 80x24 fallback (_WIN32).
 *
 * Selecao: NG_NEXUS_BACKEND=terminal ou Graphics.UsarBackend("terminal").
 * O backend nunca fica indisponivel; nunca entra no modo "auto" (explicito).
 *
 * Env:
 *   NG_NEXUS_TERM_ASCII=1  -> forca ASCII (sem ANSI)
 *   NG_NEXUS_TERM_ANSI=1   -> forca ANSI colorido (mesmo sem TTY)
 *   NG_NEXUS_TERM_LARGURA / NG_NEXUS_TERM_ALTURA -> tamanho forcado da saida
 *   (padrao: ANSI se isatty(stdout); senao ASCII; sem TTY usa 100x30)
 *
 * Headless/CI: continue usando o backend "null".
 */

#include "ng_nexus_internal.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifndef _WIN32
#include <unistd.h>
#include <sys/ioctl.h>
#include <termios.h>
#include <fcntl.h>
#endif

/* codigos de tecla (espelha ng_nexus_event.c) */
#define NG_TECLA_ESQ_T   256
#define NG_TECLA_DIR_T   257
#define NG_TECLA_CIMA_T  258
#define NG_TECLA_BAIXO_T 259
#define NG_TECLA_SHIFT_T 260
#define NG_TECLA_CTRL_T  261
#define NG_TECLA_ALT_T   262
#define NG_TECLA_ESC_T   263
#define NG_TECLA_TAB_T   264
#define NG_TECLA_PGUP_T  265
#define NG_TECLA_PGDN_T  266
#define NG_TECLA_HOME_T  267
#define NG_TECLA_END_T   268

typedef struct {
    bool ascii;
    int cols;      /* celulas horizontais de saida */
    int rows;      /* celulas verticais de saida (sem contar linha de status) */
    char* buf;
    size_t buf_cap;
    /* entrada raw no terminal (Unix) */
#ifndef _WIN32
    struct termios saved_termios;
    bool raw;
    int saved_stdin_flags;
#endif
    int pressed[96];   /* teclas injetadas no quadro anterior (release automatico) */
    int n_pressed;
} TermDados;

static const char* RAMPA = " .:-=+*#%@";   /* claro -> escuro invertido p/ fundo preto */

/* ---------------- tamanho do terminal ---------------- */

static void term_tamanho(int* cols, int* rows) {
    int c = 0, r = 0;
    const char* env_c = getenv("NG_NEXUS_TERM_LARGURA");
    const char* env_r = getenv("NG_NEXUS_TERM_ALTURA");
    if (env_c && *env_c) c = atoi(env_c);
    if (env_r && *env_r) r = atoi(env_r);

#ifndef _WIN32
    if (c <= 0 || r <= 0) {
        struct winsize ws;
        memset(&ws, 0, sizeof(ws));
        if (ioctl(STDOUT_FILENO, TIOCGWINSZ, &ws) == 0) {
            if (c <= 0 && ws.ws_col > 0) c = ws.ws_col;
            if (r <= 0 && ws.ws_row > 0) r = ws.ws_row;
        }
    }
#endif
    if (c <= 0) { const char* e = getenv("COLUMNS"); if (e && *e) c = atoi(e); }
    if (r <= 0) { const char* e = getenv("LINES");   if (e && *e) r = atoi(e); }
    if (c <= 0) c = 100;
    if (r <= 0) r = 30;
    if (c < 8) c = 8;
    if (r < 4) r = 4;
    *cols = c;
    *rows = r;
}

static bool stdout_is_tty(void) {
#ifndef _WIN32
    return isatty(STDOUT_FILENO) != 0;
#else
    return true;
#endif
}

/* ---------------- amostragem ---------------- */

static uint32_t amostra(NGNexusCtx* ctx, int sx, int sy) {
    if (sx < 0) sx = 0;
    if (sy < 0) sy = 0;
    if (sx >= ctx->fb_l) sx = ctx->fb_l - 1;
    if (sy >= ctx->fb_a) sy = ctx->fb_a - 1;
    return ctx->fb[(size_t)sy * (size_t)ctx->fb_l + (size_t)sx];
}

/* mapeia celula (cx, cy) [0..cols)x[0..rows_px) no framebuffer WxH */
static uint32_t celula_px(NGNexusCtx* ctx, int cx, int cy, int cols, int rows_px) {
    int sx = (int)(((long long)cx * ctx->fb_l) / (cols > 0 ? cols : 1));
    int sy = (int)(((long long)cy * ctx->fb_a) / (rows_px > 0 ? rows_px : 1));
    return amostra(ctx, sx, sy);
}

static int luminancia(uint32_t p) {
    int r = (int)((p >> 16) & 0xFF), g = (int)((p >> 8) & 0xFF), b = (int)(p & 0xFF);
    return (r * 299 + g * 587 + b * 114) / 1000;
}

/* ---------------- buffer de saida ---------------- */

static size_t buf_append(char** buf, size_t* cap, size_t len, const char* s) {
    size_t sl = strlen(s);
    if (len + sl + 1 > *cap) {
        size_t nova = *cap ? *cap : 4096;
        while (nova < len + sl + 1) nova *= 2;
        char* p = (char*)realloc(*buf, nova);
        if (!p) return len;
        *buf = p; *cap = nova;
    }
    memcpy(*buf + len, s, sl + 1);
    return len + sl;
}

/* ---------------- backend ---------------- */

static bool term_disponivel(void) { return true; }

static bool term_abrir(NGNexusCtx* ctx, char* erro, size_t erro_cap) {
    (void)erro; (void)erro_cap;
    TermDados* d = (TermDados*)calloc(1, sizeof(TermDados));
    if (!d) return false;

    const char* force_ascii = getenv("NG_NEXUS_TERM_ASCII");
    const char* force_ansi  = getenv("NG_NEXUS_TERM_ANSI");
    bool ascii;
    if (force_ascii && (force_ascii[0] == '1' || force_ascii[0] == 't' || force_ascii[0] == 'T'))
        ascii = true;
    else if (force_ansi && (force_ansi[0] == '1' || force_ansi[0] == 't' || force_ansi[0] == 'T'))
        ascii = false;
    else
        ascii = !stdout_is_tty();

    d->ascii = ascii;
    term_tamanho(&d->cols, &d->rows);
    /* 1 linha reservada no fim para nao rolar */
    if (d->rows > 4) d->rows -= 1;
    d->buf = NULL;
    d->buf_cap = 0;
    d->n_pressed = 0;
#ifndef _WIN32
    d->raw = false;
    d->saved_stdin_flags = -1;
#endif

    ctx->backend_dados = d;

#ifndef _WIN32
    /* modo raw nao-canonico + nao-bloqueante no stdin (teclado no terminal) */
    if (isatty(STDIN_FILENO)) {
        if (tcgetattr(STDIN_FILENO, &d->saved_termios) == 0) {
            struct termios raw = d->saved_termios;
            /* ISIG: Ctrl+C/Z/\\ chegam como bytes (nao matam/suspendem o editor)
               IXON:  Ctrl+S/Q nao congelam a saida
               ICRNL: Enter continua '\\r'
               IEXTEN: Ctrl+V literal */
            raw.c_lflag &= ~(ICANON | ECHO | ISIG | IEXTEN);
            raw.c_iflag &= ~(IXON | ICRNL);
            raw.c_cc[VMIN] = 0;
            raw.c_cc[VTIME] = 0;
            if (tcsetattr(STDIN_FILENO, TCSANOW, &raw) == 0) d->raw = true;
        }
        d->saved_stdin_flags = fcntl(STDIN_FILENO, F_GETFL, 0);
        if (d->saved_stdin_flags >= 0) fcntl(STDIN_FILENO, F_SETFL, d->saved_stdin_flags | O_NONBLOCK);
    }
#endif

    if (!ascii) {
        /* oculta cursor + limpa tela */
        fputs("\x1b[?25l\x1b[2J\x1b[H", stdout);
        fflush(stdout);
    }
    return true;
}

static void term_presentar(NGNexusCtx* ctx) {
    TermDados* d = (TermDados*)ctx->backend_dados;
    if (!d || !ctx->fb || ctx->fb_l <= 0 || ctx->fb_a <= 0) return;

    int cols = d->cols, rows = d->rows;
    /* reamostra ao tamanho atual do terminal (pode ter redimensionado) */
    term_tamanho(&cols, &rows);
    if (rows > 4) rows -= 1;

    char* out = NULL;
    size_t cap = 0, len = 0;

    if (d->ascii) {
        /* ASCII: grade cols x rows (sem meio-bloco, sem cores).
           Em TTY, reposiciona no topo (sem limpar tela); em pipe, rola. */
        bool tty = stdout_is_tty();
        if (tty) { fputs("\x1b[H", stdout); }   /* reposiciona; escape minimo */
        (void)0;
        for (int y = 0; y < rows; y++) {
            for (int x = 0; x < cols; x++) {
                uint32_t p = celula_px(ctx, x, y, cols, rows);
                int lum = luminancia(p);
                int idx = (lum * 9) / 256;
                char ch[2] = { RAMPA[idx], '\0' };
                len = buf_append(&out, &cap, len, ch);
            }
            len = buf_append(&out, &cap, len, "\n");
        }
    } else {
        len = buf_append(&out, &cap, len, "\x1b[H");   /* cursor home */
        int rows_px = rows * 2;                        /* dois pixels por celula */
        for (int y = 0; y < rows; y++) {
            for (int x = 0; x < cols; x++) {
                uint32_t top = celula_px(ctx, x, y * 2, cols, rows_px);
                uint32_t bot = celula_px(ctx, x, y * 2 + 1, cols, rows_px);
                int tr = (int)((top >> 16) & 0xFF), tg = (int)((top >> 8) & 0xFF), tb = (int)(top & 0xFF);
                int br = (int)((bot >> 16) & 0xFF), bg = (int)((bot >> 8) & 0xFF), bb = (int)(bot & 0xFF);
                char esc[48];
                snprintf(esc, sizeof(esc), "\x1b[38;2;%d;%d;%dm\x1b[48;2;%d;%d;%dm\xE2\x96\x80",
                         tr, tg, tb, br, bg, bb);
                len = buf_append(&out, &cap, len, esc);
            }
            len = buf_append(&out, &cap, len, "\x1b[0m\x1b[K\n");
        }
    }

    if (out) {
        fwrite(out, 1, len, stdout);
        fflush(stdout);
        free(out);
    }
}

static void term_fechar(NGNexusCtx* ctx) {
    TermDados* d = (TermDados*)ctx->backend_dados;
    if (d) {
#ifndef _WIN32
        if (d->raw) tcsetattr(STDIN_FILENO, TCSANOW, &d->saved_termios);
        if (d->saved_stdin_flags >= 0) fcntl(STDIN_FILENO, F_SETFL, d->saved_stdin_flags);
#endif
        if (!d->ascii) {
            fputs("\x1b[0m\x1b[?25h\n", stdout);
            fflush(stdout);
        }
        free(d->buf);
        free(d);
    }
    ctx->backend_dados = NULL;
}

static void term_inject(NGNexusCtx* ctx, TermDados* d, int tecla, bool pressionada) {
    NGNexusEvento ev;
    memset(&ev, 0, sizeof(ev));
    ev.tipo = NG_NEXUS_EVT_TECLA;
    ev.tecla = tecla;
    ev.pressionada = pressionada;
    ng_nexus_input_atualizar(ctx, &ev);
    ng_nexus_fila_push(ctx, &ev);
    if (pressionada && d->n_pressed < 96) d->pressed[d->n_pressed++] = tecla;
}

static void term_pump(NGNexusCtx* ctx) {
    TermDados* d = (TermDados*)ctx->backend_dados;
    if (!d) return;
    /* release automatico do quadro anterior (terminal nao tem keyup) */
    for (int i = 0; i < d->n_pressed; i++) {
        NGNexusEvento up;
        memset(&up, 0, sizeof(up));
        up.tipo = NG_NEXUS_EVT_TECLA; up.tecla = d->pressed[i]; up.pressionada = false;
        ng_nexus_input_atualizar(ctx, &up);
    }
    d->n_pressed = 0;
#ifndef _WIN32
    if (!d->raw) return;
    char buf[64];
    ssize_t n = read(STDIN_FILENO, buf, sizeof(buf));
    if (n <= 0) return;
    for (ssize_t i = 0; i < n; i++) {
        unsigned char c = (unsigned char)buf[i];
        if (c == 0x1b) {
            /* sequencias de escape: setas, Shift+Tab, Home/End/PgUp/PgDn */
            if (i + 3 < n && buf[i + 1] == '[' && buf[i + 3] == '~') {
                int code = 0;
                char dd = buf[i + 2];
                if (dd == '5') code = NG_TECLA_PGUP_T;
                else if (dd == '6') code = NG_TECLA_PGDN_T;
                else if (dd == '1' || dd == '7') code = NG_TECLA_HOME_T;
                else if (dd == '4' || dd == '8') code = NG_TECLA_END_T;
                if (code) { term_inject(ctx, d, code, true); i += 3; continue; }
            }
            if (i + 2 < n && buf[i + 1] == '[') {
                int code = 0;
                char k = buf[i + 2];
                if (k == 'A') code = NG_TECLA_CIMA_T;
                else if (k == 'B') code = NG_TECLA_BAIXO_T;
                else if (k == 'C') code = NG_TECLA_DIR_T;
                else if (k == 'D') code = NG_TECLA_ESQ_T;
                else if (k == 'H') code = NG_TECLA_HOME_T;
                else if (k == 'F') code = NG_TECLA_END_T;
                else if (k == 'Z') {
                    /* Shift+Tab */
                    term_inject(ctx, d, NG_TECLA_SHIFT_T, true);
                    code = NG_TECLA_TAB_T;
                }
                if (code) { term_inject(ctx, d, code, true); i += 2; continue; }
                /* consome a sequencia ate a letra final (ex.: ESC [ 1 ; 5 C) */
                ssize_t j = i + 2;
                while (j < n && !(buf[j] >= 'A' && buf[j] <= 'Z')) j++;
                i = j;
                continue;
            }
            if (i + 1 < n) {
                /* ESC + tecla = Alt+tecla */
                unsigned char c2 = (unsigned char)buf[i + 1];
                term_inject(ctx, d, NG_TECLA_ALT_T, true);
                if (c2 >= 'A' && c2 <= 'Z') {
                    term_inject(ctx, d, NG_TECLA_SHIFT_T, true);
                    term_inject(ctx, d, (int)(c2 - 'A' + 'a'), true);
                } else {
                    term_inject(ctx, d, (int)c2, true);
                }
                i++;
                continue;
            }
            term_inject(ctx, d, NG_TECLA_ESC_T, true);   /* ESC puro */
            continue;
        }
        /* Tab, Enter e Backspace tem codigos especiais no editor. */
        if (c == 0x09) { term_inject(ctx, d, NG_TECLA_TAB_T, true); continue; }
        if (c == 0x0d || c == 0x0a) { term_inject(ctx, d, '\r', true); continue; }
        if (c == 0x7f || c == 0x08) { term_inject(ctx, d, 8, true); continue; }
        /* Bytes de controle 0x01..0x1a = Ctrl+letra. */
        if (c >= 0x01 && c <= 0x1a) {
            term_inject(ctx, d, NG_TECLA_CTRL_T, true);
            term_inject(ctx, d, (int)('a' + (c - 1)), true);
            continue;
        }
        /* Maiuscula = Shift+letra (terminal nao envia modificadores). */
        if (c >= 'A' && c <= 'Z') {
            term_inject(ctx, d, NG_TECLA_SHIFT_T, true);
            term_inject(ctx, d, (int)(c - 'A' + 'a'), true);
            continue;
        }
        term_inject(ctx, d, (int)c, true);
    }
#endif
}
static void term_titulo(NGNexusCtx* ctx, const char* texto) { (void)ctx; (void)texto; }

const NGNexusBackend ng_backend_terminal = {
    /* nome */       "terminal",
    /* disponivel */ term_disponivel,
    /* abrir */      term_abrir,
    /* fechar */     term_fechar,
    /* presentar */  term_presentar,
    /* pump */       term_pump,
    /* titulo */     term_titulo,
};
