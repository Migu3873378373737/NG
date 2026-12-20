# VXNQR_STATE

## Tarefa atual: modulo de audio + correcao do print no REPL (concluida)

Pedido do usuario (VXNQR): criar modulo de audio integrado ao audio nativo do
sistema (kernel Linux / Termux) e corrigir o bug de `print` nao imprimir.

### Feito
- [x] Bug do print: `print` minusculo agora e a palavra-chave `Print`
      (`src/lexer.c`). Antes virava identificador -> NG-107 e nada imprimia.
      Verificado no REPL e em arquivos.
- [x] `include/ng_audio.h` e `src/ng_audio.c`: modulo nativo `@audio`
      (aliases `@som`, `@sound`) com:
      Disponivel, Backends, Tocar, GerarWav, Tom, Falar, Parar,
      GravarIniciar, GravarParar, Erro.
- [x] Backends detectados em tempo de execucao:
      termux-media-player, ffplay, mpv, aplay, paplay, play, cvlc;
      TTS: termux-tts-speak, espeak-ng, espeak;
      gravacao: termux-microphone-record.
- [x] Reproducao em segundo plano (fork duplo + setsid, sem zumbis).
      Windows: funcoes retornam falso com mensagem em Audio.Erro().
- [x] WAV PCM 16-bit mono 44100 Hz gerado em C puro (sem dependencias).
- [x] Registro em `ng_native_module.c` e `ng_audio.c` no `SRC` do Makefile.
- [x] `testes/test_audio.sh` + alvo `make test-audio` (incluido em test-all).
- [x] Documentacao: DOCUMENTACAO.md (modulos + secao 10.7), README (4.2).
- [x] Reinstalado em `$PREFIX/bin/ng`.

### Verificacao
- `make -j4`: OK.
- `make test`: OK.
- `make test-audio`: OK (WAV 120 ms = 10628 bytes, 50 ms = 4454 bytes;
  nenhum backend neste Termux -> mensagens honestas em Audio.Erro()).
- REPL: `print "x"` imprime; `Print "x"` continua funcionando.
- `ng versao`: 4.2.

### Observacao
- Neste Termux nao ha tocador/TTS/gravador instalado; para som real:
  `pkg install termux-api` + app Termux:API (ou ffmpeg/mpv num ambiente Linux).
- Gravacao e TTS dependem do Termux:API no Android.
