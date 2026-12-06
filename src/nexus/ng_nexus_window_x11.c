/*
 * ng_nexus_window_x11.c — backend de janela X11 (Linux/Android com X).
 *
 * Compilado apenas quando NG_HAS_X11 esta definido (o Makefile detecta
 * X11/Xlib.h). A janela e criada na thread do interpretador (Core 0), que
 * tambem coleta eventos e apresenta o framebuffer — exigencia de thread do
 * protocolo X.
 *
 * Pixel: copiamos o framebuffer 0xAARRGGBB para um XImage ZPixmap 32 bits
 * usando os shifts derivados dos masks do visual (funciona em 24 e 32 bpp).
 */

#ifdef NG_HAS_X11

#include "ng_nexus_internal.h"

#include <stdlib.h>

#include <X11/Xlib.h>
#include <X11/Xutil.h>
#include <X11/keysym.h>

typedef struct {
    Display* dpy;
    Window win;
    GC gc;
    XImage* img;
    Atom wm_delete;
    int l, a;
    unsigned r_shift, g_shift, b_shift;   /* derivados dos masks do visual */
} NGNexusX11;

/* Codigo de tecla NG (mesma tabela de ng_nexus_event.c). */
static int keysym_para_codigo(KeySym ks) {
    if (ks >= 0x20 && ks <= 0x7E) return (int)ks;
    switch (ks) {
        case XK_Return:
        case XK_KP_Enter:   return '\r';
        case XK_BackSpace:
        case XK_Delete:     return 8;
        case XK_Tab:        return 264;
        case XK_Escape:     return 263;
        case XK_Left:       return 256;
        case XK_Right:      return 257;
        case XK_Up:         return 258;
        case XK_Down:       return 259;
        case XK_Shift_L:
        case XK_Shift_R:    return 260;
        case XK_Control_L:
        case XK_Control_R:  return 261;
        case XK_Alt_L:
        case XK_Alt_R:      return 262;
        case XK_Page_Up:    return 265;
        case XK_Page_Down:  return 266;
        case XK_Home:       return 267;
        case XK_End:        return 268;
        default:            return 0;
    }
}

static unsigned mascara_shift(unsigned long mascara) {
    if (!mascara) return 0;
    unsigned s = 0;
    while (((mascara >> s) & 1UL) == 0UL && s < 31) s++;
    return s;
}

static bool x11_disponivel(void) {
    const char* d = getenv("DISPLAY");
    return d && *d;
}

static bool x11_abrir(NGNexusCtx* ctx, char* erro, size_t erro_cap) {
    int l = ctx->cfg.largura;
    int a = ctx->cfg.altura;

    Display* dpy = XOpenDisplay(NULL);
    if (!dpy) {
        if (erro && erro_cap)
            snprintf(erro, erro_cap, "X11: nao foi possivel abrir o display (verifique DISPLAY).");
        return false;
    }

    int screen = DefaultScreen(dpy);
    Window win = XCreateSimpleWindow(dpy, RootWindow(dpy, screen), 0, 0,
                                     (unsigned)l, (unsigned)a, 0,
                                     BlackPixel(dpy, screen), WhitePixel(dpy, screen));
    if (win == 0) {
        if (erro && erro_cap) snprintf(erro, erro_cap, "X11: falha ao criar a janela.");
        XCloseDisplay(dpy);
        return false;
    }

    XStoreName(dpy, win, ctx->titulo);
    Atom wm_delete = XInternAtom(dpy, "WM_DELETE_WINDOW", False);
    XSetWMProtocols(dpy, win, &wm_delete, 1);
    XSelectInput(dpy, win,
                 ExposureMask | KeyPressMask | KeyReleaseMask |
                 ButtonPressMask | ButtonReleaseMask | PointerMotionMask |
                 StructureNotifyMask);

    GC gc = XCreateGC(dpy, win, 0, NULL);

    XImage* img = XCreateImage(dpy, DefaultVisual(dpy, screen),
                               (unsigned)DefaultDepth(dpy, screen), ZPixmap, 0,
                               NULL, (unsigned)l, (unsigned)a, 32, 0);
    if (!img || img->bits_per_pixel != 32) {
        if (erro && erro_cap)
            snprintf(erro, erro_cap, "X11: visual sem suporte a 32 bpp (bits/pixel = %d).",
                     img ? img->bits_per_pixel : 0);
        if (img) XDestroyImage(img);
        XFreeGC(dpy, gc);
        XDestroyWindow(dpy, win);
        XCloseDisplay(dpy);
        return false;
    }
    size_t tam = (size_t)img->bytes_per_line * (size_t)a;
    img->data = (char*)calloc(1, tam);
    if (!img->data) {
        if (erro && erro_cap) snprintf(erro, erro_cap, "X11: sem memoria para o XImage.");
        XDestroyImage(img);
        XFreeGC(dpy, gc);
        XDestroyWindow(dpy, win);
        XCloseDisplay(dpy);
        return false;
    }

    NGNexusX11* d = (NGNexusX11*)calloc(1, sizeof(NGNexusX11));
    if (!d) {
        if (erro && erro_cap) snprintf(erro, erro_cap, "X11: sem memoria para o estado do backend.");
        img->data = NULL;   /* ainda nao ha dono dos bytes; XDestroyImage so libera a struct */
        XDestroyImage(img);
        XFreeGC(dpy, gc);
        XDestroyWindow(dpy, win);
        XCloseDisplay(dpy);
        return false;
    }
    d->dpy = dpy;
    d->win = win;
    d->gc = gc;
    d->img = img;
    d->wm_delete = wm_delete;
    d->l = l;
    d->a = a;
    d->r_shift = mascara_shift(img->red_mask);
    d->g_shift = mascara_shift(img->green_mask);
    d->b_shift = mascara_shift(img->blue_mask);

    XMapWindow(dpy, win);
    XFlush(dpy);
    ctx->backend_dados = d;
    return true;
}

static void x11_fechar(NGNexusCtx* ctx) {
    NGNexusX11* d = (NGNexusX11*)ctx->backend_dados;
    if (!d) return;
    if (d->img) XDestroyImage(d->img);      /* tambem libera ->data */
    if (d->gc) XFreeGC(d->dpy, d->gc);
    if (d->win) XDestroyWindow(d->dpy, d->win);
    XCloseDisplay(d->dpy);
    free(d);
    ctx->backend_dados = NULL;
}

static void x11_presentar(NGNexusCtx* ctx) {
    NGNexusX11* d = (NGNexusX11*)ctx->backend_dados;
    if (!d || !ctx->fb) return;
    if (!d->img || d->l != ctx->fb_l || d->a != ctx->fb_a) {
        /* Redimensionou: recria o XImage no tamanho atual da superficie. */
        int screen = DefaultScreen(d->dpy);
        XImage* img = XCreateImage(d->dpy, DefaultVisual(d->dpy, screen),
                                   (unsigned)DefaultDepth(d->dpy, screen), ZPixmap, 0,
                                   NULL, (unsigned)ctx->fb_l, (unsigned)ctx->fb_a, 32, 0);
        if (!img || img->bits_per_pixel != 32) {
            if (img) XDestroyImage(img);
            return;
        }
        img->data = (char*)calloc(1, (size_t)img->bytes_per_line * (size_t)ctx->fb_a);
        if (!img->data) {
            img->data = NULL;
            XDestroyImage(img);
            return;
        }
        if (d->img) XDestroyImage(d->img);
        d->img = img;
        d->l = ctx->fb_l;
        d->a = ctx->fb_a;
    }
    int l = ctx->fb_l < d->l ? ctx->fb_l : d->l;
    int a = ctx->fb_a < d->a ? ctx->fb_a : d->a;

    for (int y = 0; y < a; y++) {
        char* linha = d->img->data + (ptrdiff_t)y * d->img->bytes_per_line;
        uint32_t* dest = (uint32_t*)(void*)linha;
        const uint32_t* orig = ctx->fb + (size_t)y * (size_t)ctx->fb_l;
        for (int x = 0; x < l; x++) {
            uint32_t p = orig[x];
            uint32_t r = (p >> 16) & 0xFFu, g = (p >> 8) & 0xFFu, b = p & 0xFFu;
            dest[x] = (r << d->r_shift) | (g << d->g_shift) | (b << d->b_shift);
        }
        /* Resto da linha permanece com o conteudo anterior (borda). */
    }
    XPutImage(d->dpy, d->win, d->gc, d->img, 0, 0, 0, 0, (unsigned)l, (unsigned)a);
    XFlush(d->dpy);
}

static void x11_pump(NGNexusCtx* ctx) {
    NGNexusX11* d = (NGNexusX11*)ctx->backend_dados;
    if (!d) return;

    while (XPending(d->dpy) > 0) {
        XEvent e;
        XNextEvent(d->dpy, &e);
        NGNexusEvento ev;
        memset(&ev, 0, sizeof(ev));

        switch (e.type) {
            case KeyPress:
            case KeyRelease: {
                /* Auto-repeat do X11 gera Release+Press da mesma tecla:
                   descarta o Release espurio para nao piscar o estado. */
                if (e.type == KeyRelease && XPending(d->dpy) > 0) {
                    XEvent prox;
                    XPeekEvent(d->dpy, &prox);
                    if (prox.type == KeyPress && prox.xkey.keycode == e.xkey.keycode &&
                        prox.xkey.time == e.xkey.time)
                        break;
                }
                KeySym ks = XLookupKeysym(&e.xkey, 0);
                ev.tipo = NG_NEXUS_EVT_TECLA;
                ev.tecla = keysym_para_codigo(ks);
                ev.pressionada = (e.type == KeyPress);
                if (ev.tecla != 0) {
                    ng_nexus_fila_push(ctx, &ev);
                    ng_nexus_input_atualizar(ctx, &ev);
                }
                break;
            }
            case ButtonPress:
            case ButtonRelease: {
                int b = e.xbutton.button;
                bool roda = (b == 4 || b == 5);
                if (roda) {
                    /* Roda: acumula para Graphics.Roda(); NAO mexe no botao
                       esquerdo (o codigo antigo fazia o scroll "clicar"). */
                    ev.tipo = NG_NEXUS_EVT_TOQUE;
                    ev.x = e.xbutton.x;
                    ev.y = e.xbutton.y;
                    ev.id = (b == 4) ? -1 : -2;
                    ev.pressionada = false;
                    if (e.type == ButtonPress) ctx->roda += (b == 4) ? 1 : -1;
                    ctx->mouse_x = ev.x;
                    ctx->mouse_y = ev.y;
                } else {
                    ev.tipo = NG_NEXUS_EVT_MOUSE_BOTAO;
                    ev.botao = (b == 3) ? 2 : (b == 2) ? 1 : 0;
                    ev.x = e.xbutton.x;
                    ev.y = e.xbutton.y;
                    ev.pressionada = (e.type == ButtonPress);
                }
                ng_nexus_fila_push(ctx, &ev);
                if (!roda) ng_nexus_input_atualizar(ctx, &ev);
                break;
            }
            case MotionNotify:
                ev.tipo = NG_NEXUS_EVT_MOUSE_MOVER;
                ev.x = e.xmotion.x;
                ev.y = e.xmotion.y;
                ng_nexus_fila_push(ctx, &ev);
                ng_nexus_input_atualizar(ctx, &ev);
                break;
            case ConfigureNotify: {
                ev.tipo = NG_NEXUS_EVT_JANELA;
                ev.largura = e.xconfigure.width;
                ev.altura = e.xconfigure.height;
                d->l = ev.largura;
                d->a = ev.altura;
                ng_nexus_fila_push(ctx, &ev);
                break;
            }
            case ClientMessage:
                if ((Atom)e.xclient.data.l[0] == d->wm_delete) {
                    ev.tipo = NG_NEXUS_EVT_FECHAR;
                    ng_nexus_fila_push(ctx, &ev);
                    ctx->fechamento_solicitado = true;
                }
                break;
            case Expose:
                x11_presentar(ctx);
                break;
            default:
                break;
        }
    }
}

static void x11_titulo(NGNexusCtx* ctx, const char* texto) {
    NGNexusX11* d = (NGNexusX11*)ctx->backend_dados;
    if (!d || !texto) return;
    XStoreName(d->dpy, d->win, texto);
    XFlush(d->dpy);
}

const NGNexusBackend ng_backend_x11 = {
    "x11",
    x11_disponivel,
    x11_abrir,
    x11_fechar,
    x11_presentar,
    x11_pump,
    x11_titulo
};

#endif /* NG_HAS_X11 */
