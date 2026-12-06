#!/bin/bash
# Smoke test do editor.ng: abre headless, roda alguns quadros e encerra sem erro.
# Uso: bash testes/test_editor.sh [binario]
set -u
BIN="${1:-bin/ng}"
DIR="$(cd "$(dirname "$0")" && pwd)"
cd "$DIR/.."
case "$BIN" in /*) ;; *) BIN="$(cd "$(dirname "$BIN")" && pwd)/$(basename "$BIN")" ;; esac
[ -f "$BIN" ] || { echo "FALHOU: binario nao encontrado: $BIN"; exit 1; }

BASE="${TMPDIR:-${PREFIX:-/tmp}/tmp}"; mkdir -p "$BASE" 2>/dev/null || BASE="${PREFIX:-/tmp}/tmp"
TMP="$(mktemp -d "$BASE/ng-editor.XXXXXX" 2>/dev/null)" || { echo "FALHOU: mktemp"; exit 1; }
trap 'rm -rf "$TMP"' EXIT
RUNBIN="$TMP/ng"; cp "$BIN" "$RUNBIN" || { echo "FALHOU: copia"; exit 1; }; chmod +x "$RUNBIN"

OUT="$(NG_NEXUS_BACKEND=null NG_NEXUS_MAX_QUADROS=8 NG_NEXUS_RENDERIZADOR=cpu "$RUNBIN" editor.ng 2>&1)" \
    || { echo "FALHOU: editor nao executou: $OUT"; exit 1; }
printf '%s' "$OUT" | grep -q "NG-" && { echo "FALHOU: erro NG no editor: $OUT"; exit 1; }

echo "== Editor: smoke test passou"
