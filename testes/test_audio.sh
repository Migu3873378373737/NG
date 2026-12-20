#!/bin/bash
# Testes do modulo nativo de audio (@audio).
#
# Valida sem depender de hardware de som:
#   - geracao de WAV (PCM 16-bit mono) com tamanho e cabecalho corretos;
#   - deteccao de backends (pode estar vazia em ambientes sem audio);
#   - fluxo Tocar/Tom/Parar/Falar/Gravar sem travar e com erro honesto;
#   - retrocompatibilidade: o modulo carrega e a tabela Audio existe.
#
# Uso: bash testes/test_audio.sh [caminho-do-binario]
set -u

BIN="${1:-bin/ng}"
DIR="$(cd "$(dirname "$0")" && pwd)"
cd "$DIR/.."

case "$BIN" in
    /*) ;;
    *) BIN="$(cd "$(dirname "$BIN")" 2>/dev/null && pwd)/$(basename "$BIN")" ;;
esac

[ -f "$BIN" ] || { echo "FALHOU: binario nao encontrado: $BIN"; exit 1; }

BASE="${TMPDIR:-${PREFIX:-/tmp}/tmp}"
mkdir -p "$BASE" 2>/dev/null || BASE="${PREFIX:-/tmp}/tmp"
TMP="$(mktemp -d "$BASE/ng-audio.XXXXXX" 2>/dev/null)" || { echo "FALHOU: mktemp"; exit 1; }
trap 'rm -rf "$TMP"' EXIT

RUNBIN="$TMP/ng"
cp "$BIN" "$RUNBIN" 2>/dev/null || { echo "FALHOU: copia do binario"; exit 1; }
chmod +x "$RUNBIN" 2>/dev/null
BIN="$RUNBIN"

falhou() { echo "FALHOU: $*"; exit 1; }

# ------------------------------------------------------------------
echo "== @audio: geracao de WAV, deteccao de backend e fluxo"
cat > "$TMP/audio.ng" <<EOF
Importar @audio
Print Audio.GerarWav("$TMP/tom.wav", 440, 120, 0.4)
Print Audio.GerarWav("$TMP/tom2.wav", 100, 50)
Print Audio.Disponivel()
Print Audio.Backends()
Print Audio.Tom(880, 60, 0.2)
Print Audio.Erro()
Print Audio.Parar()
Print Audio.Falar("teste")
Print Audio.GravarIniciar("$TMP/voz.m4a")
Print Audio.GravarParar()
Print "AUDIO-OK"
EOF

OUT="$("$BIN" "$TMP/audio.ng" 2>&1)" || falhou "execucao do modulo de audio falhou: $OUT"
echo "$OUT" | grep -q "AUDIO-OK" || falhou "fluxo incompleto: $OUT"
echo "$OUT" | grep -q "NG-" && falhou "erro inesperado do modulo: $OUT"

# As duas primeiras linhas sao os GerarWav (devem ser true).
PRIMEIRAS="$(printf '%s\n' "$OUT" | head -2 | grep -cx 'true')"
[ "$PRIMEIRAS" -eq 2 ] || falhou "GerarWav nao retornou true: $OUT"

# WAV valido: cabecalho RIFF/WAVE e tamanho exato (44100 Hz, 16-bit, mono).
[ -f "$TMP/tom.wav" ] || falhou "tom.wav nao foi criado"
head -c 4 "$TMP/tom.wav" | grep -q "RIFF" || falhou "tom.wav sem cabecalho RIFF"
head -c 12 "$TMP/tom.wav" | tail -c 4 | grep -q "WAVE" || falhou "tom.wav sem marcador WAVE"
ESPERADO=$((44 + 44100 * 120 / 1000 * 2))
TAM="$(wc -c < "$TMP/tom.wav" | tr -d ' ')"
[ "$TAM" -eq "$ESPERADO" ] || falhou "tom.wav com $TAM bytes; esperado $ESPERADO"

ESPERADO2=$((44 + 44100 * 50 / 1000 * 2))
TAM2="$(wc -c < "$TMP/tom2.wav" | tr -d ' ')"
[ "$TAM2" -eq "$ESPERADO2" ] || falhou "tom2.wav com $TAM2 bytes; esperado $ESPERADO2"

# Argumentos invalidos continuam seguros (sem crash).
cat > "$TMP/audio_invalido.ng" <<'EOF'
Importar @audio
Print Audio.Tocar("nao/existe.wav")
Print Audio.GerarWav("", 440, 100)
Print "INVALIDO-OK"
EOF
OUT="$("$BIN" "$TMP/audio_invalido.ng" 2>&1)" || falhou "casos invalidos quebraram: $OUT"
echo "$OUT" | grep -q "INVALIDO-OK" || falhou "casos invalidos incompletos: $OUT"

echo "== @audio: todos os testes passaram"
