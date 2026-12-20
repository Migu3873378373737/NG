/*
 * ng_audio.c - modulo nativo @audio: reproducao de som do sistema.
 *
 * Integracao com o audio nativo:
 *   - Linux (desktop): ALSA via `aplay`, PulseAudio via `paplay`, PipeWire
 *     via `paplay`/`pw-play`, ou `ffplay`/`mpv`/`play`/`cvlc`. Esses
 *     programas falam com o subsistema de audio do kernel.
 *   - Termux/Android: o kernel nao expoe /dev/snd ao Termux; o caminho
 *     nativo e o Termux:API (`termux-media-player`, `termux-tts-speak`,
 *     `termux-microphone-record`), que conversa com o servico de audio
 *     do Android.
 *
 * Nenhuma dependencia de build: os backends sao detectados em tempo de
 * execucao pelo PATH. A reproducao roda em segundo plano (fork duplo),
 * sem travar o programa NG.
 */

#include "ng_audio.h"
#include "ng_native_module.h"
#include "ng_interpreter.h"
#include "ng_runtime.h"
#include "ng_value.h"
#include "ng_error.h"

#include <errno.h>
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifndef _WIN32
#include <fcntl.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <unistd.h>
#endif

#define AUDIO_ARQ(interp) ((interp) && (interp)->current_file ? (interp)->current_file : "<audio>")

/* Ultimo erro do subsistema de audio (Audio.Erro()). */
static char g_erro[256];

static void audio_erro(const char* msg) {
    snprintf(g_erro, sizeof(g_erro), "%s", msg ? msg : "");
}

static void audio_erro_fmt(const char* fmt, const char* a, const char* b) {
    snprintf(g_erro, sizeof(g_erro), fmt, a ? a : "", b ? b : "");
}

/* ------------------------------------------------------------------ */
/* Processos e deteccao de backends                                     */
/* ------------------------------------------------------------------ */

static bool comando_existe(const char* cmd) {
#ifdef _WIN32
    (void)cmd;
    return false;
#else
    if (!cmd || !*cmd) return false;
    if (strchr(cmd, '/')) return access(cmd, X_OK) == 0;
    const char* path = getenv("PATH");
    if (!path) return false;
    char buf[1024];
    while (*path) {
        const char* sep = strchr(path, ':');
        size_t len = sep ? (size_t)(sep - path) : strlen(path);
        if (len + strlen(cmd) + 2 <= sizeof(buf)) {
            memcpy(buf, path, len);
            buf[len] = '/';
            strcpy(buf + len + 1, cmd);
            if (access(buf, X_OK) == 0) return true;
        }
        if (!sep) break;
        path = sep + 1;
    }
    return false;
#endif
}

/* Executa em segundo plano sem deixar zumbis (fork duplo + setsid).
   Devolve true se o processo foi disparado. */
static bool executar_fundo(const char* const argv[]) {
#ifdef _WIN32
    (void)argv;
    return false;
#else
    if (!argv || !argv[0]) return false;
    pid_t pid = fork();
    if (pid < 0) return false;
    if (pid == 0) {
        pid_t pid2 = fork();
        if (pid2 == 0) {
            setsid();
            int fd = open("/dev/null", O_RDWR);
            if (fd >= 0) {
                dup2(fd, 0);
                dup2(fd, 1);
                dup2(fd, 2);
                if (fd > 2) close(fd);
            }
            execvp(argv[0], (char* const*)argv);
            _exit(127);
        }
        _exit(pid2 < 0 ? 1 : 0);
    }
    int status = 0;
    while (waitpid(pid, &status, 0) < 0) {
        if (errno != EINTR) break;
    }
    return WIFEXITED(status) && WEXITSTATUS(status) == 0;
#endif
}

typedef struct {
    const char* id;        /* nome exibido em Audio.Backends() */
    const char* argv0;     /* comando */
    const char* args[5];    /* argumentos fixos antes do arquivo/texto */
    int n_args;
} AudioBackend;

/* Tocadores de arquivo, em ordem de preferencia (Termux primeiro). */
static const AudioBackend g_players[] = {
    { "termux-media-player", "termux-media-player", { "play" }, 1 },
    { "ffplay", "ffplay", { "-nodisp", "-autoexit", "-loglevel", "quiet" }, 4 },
    { "mpv", "mpv", { "--no-video", "--really-quiet" }, 2 },
    { "aplay", "aplay", { "-q" }, 1 },
    { "paplay", "paplay", { NULL }, 0 },
    { "play", "play", { "-q" }, 1 },
    { "cvlc", "cvlc", { "--play-and-exit", "--quiet" }, 2 },
};

static const AudioBackend g_tts[] = {
    { "termux-tts-speak", "termux-tts-speak", { NULL }, 0 },
    { "espeak-ng", "espeak-ng", { NULL }, 0 },
    { "espeak", "espeak", { NULL }, 0 },
};

static const AudioBackend* achar_backend(const AudioBackend* lista, size_t n) {
    for (size_t i = 0; i < n; i++) {
        if (comando_existe(lista[i].argv0)) return &lista[i];
    }
    return NULL;
}

static const AudioBackend* achar_player(void) {
    return achar_backend(g_players, sizeof(g_players) / sizeof(g_players[0]));
}

/* ------------------------------------------------------------------ */
/* WAV (PCM 16-bit mono) - geracao pura em C                            */
/* ------------------------------------------------------------------ */

static void w_u32(unsigned char* p, uint32_t v) {
    p[0] = (unsigned char)(v & 0xFF);
    p[1] = (unsigned char)((v >> 8) & 0xFF);
    p[2] = (unsigned char)((v >> 16) & 0xFF);
    p[3] = (unsigned char)((v >> 24) & 0xFF);
}

static void w_u16(unsigned char* p, uint16_t v) {
    p[0] = (unsigned char)(v & 0xFF);
    p[1] = (unsigned char)((v >> 8) & 0xFF);
}

static bool escrever_wav(const char* caminho, double freq, int ms, double volume) {
    if (!caminho || !*caminho || ms <= 0) return false;
    if (freq < 20.0) freq = 20.0;
    if (freq > 20000.0) freq = 20000.0;
    if (volume < 0.0) volume = 0.0;
    if (volume > 1.0) volume = 1.0;
    if (ms > 60000) ms = 60000;              /* limite de memoria/tempo */

    const uint32_t taxa = 44100;
    uint32_t amostras = (uint32_t)((uint64_t)taxa * (uint32_t)ms / 1000u);
    uint32_t bytes_dados = amostras * 2u;

    FILE* f = fopen(caminho, "wb");
    if (!f) return false;

    unsigned char h[44];
    memcpy(h, "RIFF", 4);
    w_u32(h + 4, 36u + bytes_dados);
    memcpy(h + 8, "WAVE", 4);
    memcpy(h + 12, "fmt ", 4);
    w_u32(h + 16, 16);
    w_u16(h + 20, 1);              /* PCM */
    w_u16(h + 22, 1);              /* mono */
    w_u32(h + 24, taxa);
    w_u32(h + 28, taxa * 2u);      /* byte rate */
    w_u16(h + 32, 2);              /* block align */
    w_u16(h + 34, 16);             /* bits */
    memcpy(h + 36, "data", 4);
    w_u32(h + 40, bytes_dados);

    bool ok = fwrite(h, 1, sizeof(h), f) == sizeof(h);
    uint32_t fade = taxa / 100u;   /* 10 ms */
    if (fade < 1) fade = 1;
    const double dois_pi = 6.283185307179586;
    for (uint32_t i = 0; ok && i < amostras; i++) {
        double t = (double)i / (double)taxa;
        double env = 1.0;
        if (i < fade) env = (double)i / (double)fade;
        else if (amostras - i < fade) env = (double)(amostras - i) / (double)fade;
        int16_t s = (int16_t)(sin(dois_pi * freq * t) * env * volume * 32767.0);
        unsigned char b[2];
        w_u16(b, (uint16_t)s);
        ok = fwrite(b, 1, 2, f) == 2;
    }
    if (fclose(f) != 0) ok = false;
    return ok;
}

/* Caminho de arquivo temporario estavel para o tom gerado. */
static void caminho_tom(char* buf, size_t n) {
    const char* base = getenv("TMPDIR");
    if (!base || !*base) base = getenv("PREFIX");
    if (!base || !*base) base = "/tmp";
    snprintf(buf, n, "%s/ng-tom.wav", base);
}

/* ------------------------------------------------------------------ */
/* Funcoes NG                                                          */
/* ------------------------------------------------------------------ */

static NGValue a_disponivel(NGInterpreter* interp, NGValue* args, size_t argc) {
    (void)interp; (void)args; (void)argc;
    return ng_val_bool(achar_player() != NULL);
}

static NGValue a_backends(NGInterpreter* interp, NGValue* args, size_t argc) {
    (void)interp; (void)args; (void)argc;
    char buf[512];
    size_t len = 0;
    buf[0] = 0;
    size_t total = sizeof(g_players) / sizeof(g_players[0]) +
                   sizeof(g_tts) / sizeof(g_tts[0]);
    const AudioBackend* listas[2] = { g_players, g_tts };
    size_t tamanhos[2] = { sizeof(g_players) / sizeof(g_players[0]),
                          sizeof(g_tts) / sizeof(g_tts[0]) };
    (void)total;
    for (int l = 0; l < 2; l++) {
        for (size_t i = 0; i < tamanhos[l]; i++) {
            if (!comando_existe(listas[l][i].argv0)) continue;
            int w = snprintf(buf + len, sizeof(buf) - len, "%s%s",
                             len ? " " : "", listas[l][i].id);
            if (w < 0 || (size_t)w >= sizeof(buf) - len) break;
            len += (size_t)w;
        }
    }
    if (comando_existe("termux-microphone-record")) {
        snprintf(buf + len, sizeof(buf) - len, "%stermux-microphone-record",
                 len ? " " : "");
    }
    return ng_val_string(buf);
}

static NGValue a_erro(NGInterpreter* interp, NGValue* args, size_t argc) {
    (void)interp; (void)args; (void)argc;
    return ng_val_string(g_erro);
}

static NGValue a_tocar(NGInterpreter* interp, NGValue* args, size_t argc) {
    if (argc < 1 || args[0].type != NG_VAL_STRING || !args[0].as.string) {
        ng_error_print(NG_ERR_INVALID_ARGS, "Argumento Invalido", AUDIO_ARQ(interp), 0, 0,
                       "Audio.Tocar espera o caminho de um arquivo de audio.",
                       "Ex.: Audio.Tocar(\"musica.wav\")");
        return ng_val_bool(false);
    }
    const char* caminho = args[0].as.string;
    FILE* f = fopen(caminho, "rb");
    if (!f) {
        ng_error_print(NG_ERR_FILE_NOT_FOUND, "Arquivo Nao Encontrado", AUDIO_ARQ(interp), 0, 0,
                       "Nao foi possivel abrir o arquivo de audio informado.",
                       "Verifique o caminho do arquivo.");
        audio_erro_fmt("arquivo nao encontrado: %s", caminho, "");
        return ng_val_bool(false);
    }
    fclose(f);

    const AudioBackend* pl = achar_player();
    if (!pl) {
        audio_erro("nenhum tocador encontrado (termux-media-player, aplay, paplay, ffplay, mpv, play, cvlc)");
        return ng_val_bool(false);
    }
    const char* argv[8];
    int k = 0;
    argv[k++] = pl->argv0;
    for (int i = 0; i < pl->n_args && k < 7; i++) {
        if (pl->args[i]) argv[k++] = pl->args[i];
    }
    argv[k++] = caminho;
    argv[k] = NULL;
    bool ok = executar_fundo(argv);
    if (!ok) audio_erro_fmt("falha ao executar ", pl->id, "");
    else audio_erro("");
    return ng_val_bool(ok);
}

static NGValue a_gerar_wav(NGInterpreter* interp, NGValue* args, size_t argc) {
    if (argc < 3 || args[0].type != NG_VAL_STRING || args[1].type != NG_VAL_NUMBER ||
        args[2].type != NG_VAL_NUMBER) {
        ng_error_print(NG_ERR_INVALID_ARGS, "Argumento Invalido", AUDIO_ARQ(interp), 0, 0,
                       "Audio.GerarWav(caminho, frequencia, milissegundos [, volume]).",
                       "Ex.: Audio.GerarWav(\"tom.wav\", 440, 500, 0.5)");
        return ng_val_bool(false);
    }
    double volume = 0.5;
    if (argc >= 4 && args[3].type == NG_VAL_NUMBER) volume = args[3].as.number;
    const char* caminho = args[0].as.string;
    bool ok = escrever_wav(caminho, args[1].as.number, (int)args[2].as.number, volume);
    if (!ok) audio_erro_fmt("nao foi possivel gravar o WAV em %s", caminho, "");
    else audio_erro("");
    return ng_val_bool(ok);
}

static NGValue a_tom(NGInterpreter* interp, NGValue* args, size_t argc) {
    if (argc < 2 || args[0].type != NG_VAL_NUMBER || args[1].type != NG_VAL_NUMBER) {
        ng_error_print(NG_ERR_INVALID_ARGS, "Argumento Invalido", AUDIO_ARQ(interp), 0, 0,
                       "Audio.Tom(frequencia, milissegundos [, volume]).",
                       "Ex.: Audio.Tom(440, 300, 0.5)");
        return ng_val_bool(false);
    }
    double volume = 0.5;
    if (argc >= 3 && args[2].type == NG_VAL_NUMBER) volume = args[2].as.number;
    char wav[512];
    caminho_tom(wav, sizeof(wav));
    if (!escrever_wav(wav, args[0].as.number, (int)args[1].as.number, volume)) {
        audio_erro_fmt("nao foi possivel gerar o tom em %s", wav, "");
        return ng_val_bool(false);
    }
    const AudioBackend* pl = achar_player();
    if (!pl) {
        audio_erro("nenhum tocador encontrado; o tom foi gerado mas nao pode ser reproduzido");
        return ng_val_bool(false);
    }
    const char* argv[8];
    int k = 0;
    argv[k++] = pl->argv0;
    for (int i = 0; i < pl->n_args && k < 7; i++) {
        if (pl->args[i]) argv[k++] = pl->args[i];
    }
    argv[k++] = wav;
    argv[k] = NULL;
    bool ok = executar_fundo(argv);
    audio_erro(ok ? "" : "falha ao iniciar o tocador");
    return ng_val_bool(ok);
}

static NGValue a_falar(NGInterpreter* interp, NGValue* args, size_t argc) {
    if (argc < 1 || args[0].type != NG_VAL_STRING || !args[0].as.string) {
        ng_error_print(NG_ERR_INVALID_ARGS, "Argumento Invalido", AUDIO_ARQ(interp), 0, 0,
                       "Audio.Falar espera um texto.",
                       "Ex.: Audio.Falar(\"Ola, mundo\")");
        return ng_val_bool(false);
    }
    const AudioBackend* tts = achar_backend(g_tts, sizeof(g_tts) / sizeof(g_tts[0]));
    if (!tts) {
        audio_erro("nenhum sintetizador de voz encontrado (termux-tts-speak, espeak-ng, espeak)");
        return ng_val_bool(false);
    }
    const char* argv[4];
    int k = 0;
    argv[k++] = tts->argv0;
    for (int i = 0; i < tts->n_args && k < 3; i++) {
        if (tts->args[i]) argv[k++] = tts->args[i];
    }
    argv[k++] = args[0].as.string;
    argv[k] = NULL;
    bool ok = executar_fundo(argv);
    audio_erro(ok ? "" : "falha ao iniciar o sintetizador de voz");
    return ng_val_bool(ok);
}

static NGValue a_parar(NGInterpreter* interp, NGValue* args, size_t argc) {
    (void)interp; (void)args; (void)argc;
    if (comando_existe("termux-media-player")) {
        const char* argv[] = { "termux-media-player", "stop", NULL };
        bool ok = executar_fundo(argv);
        audio_erro(ok ? "" : "falha ao parar o termux-media-player");
        return ng_val_bool(ok);
    }
    audio_erro("parada disponivel apenas com termux-media-player");
    return ng_val_bool(false);
}

static NGValue a_gravar_iniciar(NGInterpreter* interp, NGValue* args, size_t argc) {
    if (argc < 1 || args[0].type != NG_VAL_STRING || !args[0].as.string) {
        ng_error_print(NG_ERR_INVALID_ARGS, "Argumento Invalido", AUDIO_ARQ(interp), 0, 0,
                       "Audio.GravarIniciar espera o caminho do arquivo de saida.",
                       "Ex.: Audio.GravarIniciar(\"voz.m4a\")");
        return ng_val_bool(false);
    }
    if (!comando_existe("termux-microphone-record")) {
        audio_erro("gravacao disponivel apenas com termux-microphone-record (Termux:API)");
        return ng_val_bool(false);
    }
    const char* argv[] = { "termux-microphone-record", "-f", args[0].as.string, NULL };
    bool ok = executar_fundo(argv);
    audio_erro(ok ? "" : "falha ao iniciar a gravacao");
    return ng_val_bool(ok);
}

static NGValue a_gravar_parar(NGInterpreter* interp, NGValue* args, size_t argc) {
    (void)interp; (void)args; (void)argc;
    if (!comando_existe("termux-microphone-record")) {
        audio_erro("gravacao disponivel apenas com termux-microphone-record (Termux:API)");
        return ng_val_bool(false);
    }
    const char* argv[] = { "termux-microphone-record", "-q", NULL };
    bool ok = executar_fundo(argv);
    audio_erro(ok ? "" : "falha ao parar a gravacao");
    return ng_val_bool(ok);
}

/* ------------------------------------------------------------------ */
/* Registro do modulo                                                  */
/* ------------------------------------------------------------------ */

static void load_audio(NGInterpreter* interp) {
    NGTable* t = ng_table_new(16);
    if (!t) return;
    ng_table_set(t, "Disponivel", ng_val_native_func("Disponivel", a_disponivel));
    ng_table_set(t, "Backends", ng_val_native_func("Backends", a_backends));
    ng_table_set(t, "Tocar", ng_val_native_func("Tocar", a_tocar));
    ng_table_set(t, "GerarWav", ng_val_native_func("GerarWav", a_gerar_wav));
    ng_table_set(t, "Tom", ng_val_native_func("Tom", a_tom));
    ng_table_set(t, "Falar", ng_val_native_func("Falar", a_falar));
    ng_table_set(t, "Parar", ng_val_native_func("Parar", a_parar));
    ng_table_set(t, "GravarIniciar", ng_val_native_func("GravarIniciar", a_gravar_iniciar));
    ng_table_set(t, "GravarParar", ng_val_native_func("GravarParar", a_gravar_parar));
    ng_table_set(t, "Erro", ng_val_native_func("Erro", a_erro));
    ng_env_set(interp->globals, "Audio", ng_val_table(t));
}

void ng_audio_module_register(void) {
    ng_native_module_register("audio", load_audio);
    ng_native_module_register("som", load_audio);
    ng_native_module_register("sound", load_audio);
}
