/*
 * ng_nexus_window_win32.c — backend de janela Win32 (GDI).
 *
 * Compilado apenas em builds _WIN32 (Makefile.windows / mingw). Usa a mesma
 * thread do interpretador (Core 0): CreateWindow, a fila de mensagens e o
 * GDI sao usados apenas nessa thread.
 *
 * Apresentacao: StretchDIBits com BITMAPINFO 32 bpp BI_RGB top-down — o
 * layout em memoria (B,G,R,A little-endian) e identico ao do framebuffer.
 */

#ifdef _WIN32

#include "ng_nexus_internal.h"

#include <windows.h>

typedef struct {
    HWND hwnd;
    int l, a;
} NGNexusWin32;

/* Codigo de tecla NG (mesma tabela de ng_nexus_event.c). */
static int vk_para_codigo(WPARAM vk) {
    if (vk >= 'A' && vk <= 'Z') return (int)(vk - 'A' + 'a');
    if (vk >= '0' && vk <= '9') return (int)vk;
    switch (vk) {
        case VK_SPACE:     return ' ';
        case VK_RETURN:    return '\r';
        case VK_BACK:      return 8;
        case VK_TAB:       return 264;
        case VK_ESCAPE:    return 263;
        case VK_LEFT:      return 256;
        case VK_RIGHT:     return 257;
        case VK_UP:        return 258;
        case VK_DOWN:      return 259;
        case VK_SHIFT:     return 260;
        case VK_CONTROL:   return 261;
        case VK_MENU:      return 262;
        case VK_PRIOR:     return 265;
        case VK_NEXT:      return 266;
        case VK_HOME:      return 267;
        case VK_END:       return 268;
        default:           return 0;
    }
}

static void empurrar(NGNexusCtx* ctx, const NGNexusEvento* ev) {
    ng_nexus_fila_push(ctx, ev);
    ng_nexus_input_atualizar(ctx, ev);
}

static LRESULT CALLBACK wnd_proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    NGNexusCtx* ctx = (NGNexusCtx*)GetWindowLongPtr(hwnd, GWLP_USERDATA);

    switch (msg) {
        case WM_CLOSE: {
            if (ctx) {
                NGNexusEvento ev;
                memset(&ev, 0, sizeof(ev));
                ev.tipo = NG_NEXUS_EVT_FECHAR;
                empurrar(ctx, &ev);
                ctx->fechamento_solicitado = true;
            }
            DestroyWindow(hwnd);
            return 0;
        }
        case WM_DESTROY:
            PostQuitMessage(0);
            return 0;
        case WM_KEYDOWN:
        case WM_KEYUP:
        case WM_SYSKEYDOWN:
        case WM_SYSKEYUP: {
            if (!ctx) break;
            NGNexusEvento ev;
            memset(&ev, 0, sizeof(ev));
            ev.tipo = NG_NEXUS_EVT_TECLA;
            ev.tecla = vk_para_codigo(wp);
            ev.pressionada = (msg == WM_KEYDOWN || msg == WM_SYSKEYDOWN);
            if (ev.tecla != 0) empurrar(ctx, &ev);
            return 0;
        }
        case WM_MOUSEMOVE: {
            if (!ctx) break;
            NGNexusEvento ev;
            memset(&ev, 0, sizeof(ev));
            ev.tipo = NG_NEXUS_EVT_MOUSE_MOVER;
            ev.x = (int)(short)LOWORD(lp);
            ev.y = (int)(short)HIWORD(lp);
            empurrar(ctx, &ev);
            return 0;
        }
        case WM_LBUTTONDOWN:
        case WM_LBUTTONUP:
        case WM_MBUTTONDOWN:
        case WM_MBUTTONUP:
        case WM_RBUTTONDOWN:
        case WM_RBUTTONUP: {
            if (!ctx) break;
            NGNexusEvento ev;
            memset(&ev, 0, sizeof(ev));
            ev.tipo = NG_NEXUS_EVT_MOUSE_BOTAO;
            ev.botao = (msg == WM_RBUTTONDOWN || msg == WM_RBUTTONUP) ? 2
                     : (msg == WM_MBUTTONDOWN || msg == WM_MBUTTONUP) ? 1 : 0;
            ev.x = (int)(short)LOWORD(lp);
            ev.y = (int)(short)HIWORD(lp);
            ev.pressionada = (msg == WM_LBUTTONDOWN || msg == WM_MBUTTONDOWN || msg == WM_RBUTTONDOWN);
            empurrar(ctx, &ev);
            return 0;
        }
        case WM_SIZE: {
            if (!ctx) break;
            NGNexusEvento ev;
            memset(&ev, 0, sizeof(ev));
            ev.tipo = NG_NEXUS_EVT_JANELA;
            ev.largura = (int)LOWORD(lp);
            ev.altura = (int)HIWORD(lp);
            if (ctx->backend_dados) {
                NGNexusWin32* d = (NGNexusWin32*)ctx->backend_dados;
                d->l = ev.largura;
                d->a = ev.altura;
            }
            empurrar(ctx, &ev);
            return 0;
        }
        case WM_PAINT: {
            PAINTSTRUCT ps;
            BeginPaint(hwnd, &ps);
            EndPaint(hwnd, &ps);
            return 0;
        }
        default:
            break;
    }
    return DefWindowProc(hwnd, msg, wp, lp);
}

static bool win32_disponivel(void) {
    /* GDI esta sempre presente em qualquer Windows suportado. */
    return true;
}

static bool win32_abrir(NGNexusCtx* ctx, char* erro, size_t erro_cap) {
    HINSTANCE inst = GetModuleHandle(NULL);
    static const char* classe = "NGNexusJanela";

    WNDCLASSA wc;
    memset(&wc, 0, sizeof(wc));
    wc.lpfnWndProc = wnd_proc;
    wc.hInstance = inst;
    wc.hCursor = LoadCursor(NULL, IDC_ARROW);
    wc.hbrBackground = (HBRUSH)(COLOR_WINDOW + 1);
    wc.lpszClassName = classe;
    if (!RegisterClassA(&wc)) {
        DWORD err = GetLastError();
        if (err != ERROR_CLASS_ALREADY_EXISTS) {
            if (erro && erro_cap) snprintf(erro, erro_cap, "Win32: RegisterClass falhou (%lu).", (unsigned long)err);
            return false;
        }
    }

    int l = ctx->cfg.largura;
    int a = ctx->cfg.altura;

    DWORD estilos = WS_OVERLAPPEDWINDOW;
    RECT rc = {0, 0, l, a};
    AdjustWindowRect(&rc, estilos, FALSE);

    NGNexusWin32* d = (NGNexusWin32*)calloc(1, sizeof(NGNexusWin32));
    if (!d) {
        if (erro && erro_cap) snprintf(erro, erro_cap, "Win32: sem memoria para o backend.");
        return false;
    }
    d->l = l;
    d->a = a;

    HWND hwnd = CreateWindowExA(0, classe, ctx->titulo, estilos,
                                 CW_USEDEFAULT, CW_USEDEFAULT,
                                 rc.right - rc.left, rc.bottom - rc.top,
                                 NULL, NULL, inst, NULL);
    if (!hwnd) {
        if (erro && erro_cap) snprintf(erro, erro_cap, "Win32: CreateWindow falhou (%lu).", (unsigned long)GetLastError());
        free(d);
        return false;
    }
    d->hwnd = hwnd;
    SetWindowLongPtr(hwnd, GWLP_USERDATA, (LONG_PTR)ctx);

    ShowWindow(hwnd, SW_SHOW);
    UpdateWindow(hwnd);
    ctx->backend_dados = d;
    return true;
}

static void win32_fechar(NGNexusCtx* ctx) {
    NGNexusWin32* d = (NGNexusWin32*)ctx->backend_dados;
    if (!d) return;
    if (d->hwnd) {
        SetWindowLongPtr(d->hwnd, GWLP_USERDATA, 0);
        DestroyWindow(d->hwnd);
    }
    free(d);
    ctx->backend_dados = NULL;
    /* Drena as mensagens de destruicao para a janela morrer de fato. */
    MSG msg;
    while (PeekMessage(&msg, NULL, 0, 0, PM_REMOVE)) {
        TranslateMessage(&msg);
        DispatchMessage(&msg);
    }
}

static void win32_presentar(NGNexusCtx* ctx) {
    NGNexusWin32* d = (NGNexusWin32*)ctx->backend_dados;
    if (!d || !d->hwnd || !ctx->fb) return;

    BITMAPINFO bmi;
    memset(&bmi, 0, sizeof(bmi));
    bmi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bmi.bmiHeader.biWidth = ctx->fb_l;
    bmi.bmiHeader.biHeight = -ctx->fb_a;   /* top-down */
    bmi.bmiHeader.biPlanes = 1;
    bmi.bmiHeader.biBitCount = 32;
    bmi.bmiHeader.biCompression = BI_RGB;

    HDC dc = GetDC(d->hwnd);
    if (!dc) return;
    int l = ctx->fb_l < d->l ? ctx->fb_l : d->l;
    int a = ctx->fb_a < d->a ? ctx->fb_a : d->a;
    SetStretchBltMode(dc, COLORONCOLOR);
    StretchDIBits(dc, 0, 0, l, a, 0, 0, l, a,
                  ctx->fb, &bmi, DIB_RGB_COLORS, SRCCOPY);
    ReleaseDC(d->hwnd, dc);
}

static void win32_pump(NGNexusCtx* ctx) {
    (void)ctx;
    MSG msg;
    while (PeekMessage(&msg, NULL, 0, 0, PM_REMOVE)) {
        if (msg.message == WM_QUIT) {
            if (ctx) ctx->fechamento_solicitado = true;
            break;
        }
        TranslateMessage(&msg);
        DispatchMessage(&msg);
    }
}

static void win32_titulo(NGNexusCtx* ctx, const char* texto) {
    NGNexusWin32* d = (NGNexusWin32*)ctx->backend_dados;
    if (!d || !d->hwnd || !texto) return;
    SetWindowTextA(d->hwnd, texto);
}

const NGNexusBackend ng_backend_win32 = {
    "win32",
    win32_disponivel,
    win32_abrir,
    win32_fechar,
    win32_presentar,
    win32_pump,
    win32_titulo
};

#endif /* _WIN32 */
