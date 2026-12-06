#!/bin/bash
# Teste do JOGO DA COBRINHA (Nokia) em NG-Graphics com aceleracao GPU.
#
# Headless (backend null, sem teclado): valida que o jogo executa,
# usa renderizador "vulkan" (com fallback honesto para "cpu"), renderiza
# e termina sem erros. Uso: bash testes/test_cobrinha.sh [binario]
set -u

BIN="${1:-bin/ng}"
DIR="$(cd "$(dirname "$0")" && pwd)"
cd "$DIR/.."
case "$BIN" in /*) ;; *) BIN="$(cd "$(dirname "$BIN")" && pwd)/$(basename "$BIN")" ;; esac
[ -f "$BIN" ] || { echo "FALHOU: binario nao encontrado: $BIN"; exit 1; }

BASE="${TMPDIR:-${PREFIX:-/tmp}/tmp}"; mkdir -p "$BASE" 2>/dev/null || BASE="${PREFIX:-/tmp}/tmp"
TMP="$(mktemp -d "$BASE/ng-snake.XXXXXX" 2>/dev/null)" || { echo "FALHOU: mktemp"; exit 1; }
trap 'rm -rf "$TMP"' EXIT
RUNBIN="$TMP/ng"; cp "$BIN" "$RUNBIN" 2>/dev/null || { echo "FALHOU: copia"; exit 1; }; chmod +x "$RUNBIN" 2>/dev/null; BIN="$RUNBIN"

OUT="$(NG_NEXUS_BACKEND=null NG_NEXUS_MAX_QUADROS=24 "$BIN" exemplos/jogo_cobrinha.ng 2>&1)" \
    || { echo "FALHOU: jogo nao executou: $OUT"; exit 1; }

# Vulkan pedido; renderizador reporta vulkan OU cpu honestamente
if ! printf '%s' "$OUT" | grep -qxE "vulkan|cpu"; then
    echo "FALHOU: renderizador nao reportado"; echo "$OUT"; exit 1
fi
printf '%s' "$OUT" | grep -qx "vulkan" && echo "Vulkan ativo" || echo "CPU (fallback honesto)"

# completou (mensagem final)
printf '%s' "$OUT" | grep -q "Pontos finais" || { echo "FALHOU: nao completou"; echo "$OUT"; exit 1; }

echo "== Cobrinha: testes passaram"
