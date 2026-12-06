#!/bin/bash
# Benchmark do renderizador (quadros/s) do Nexus Core.
# Uso: bash testes/bench_render.sh [binario] [largura] [altura] [quadros] [renderizador]
set -u
BIN="${1:-bin/ng}"
W="${2:-640}"
H="${3:-480}"
N="${4:-60}"
R="${5:-cpu}"
DIR="$(cd "$(dirname "$0")" && pwd)"
cd "$DIR/.."

BASE="${TMPDIR:-${PREFIX:-/tmp}/tmp}"
mkdir -p "$BASE" 2>/dev/null || BASE="${PREFIX:-/tmp}/tmp"
TMP="$(mktemp -d "$BASE/ng-bench.XXXXXX")" || exit 1
trap 'rm -rf "$TMP"' EXIT
cp "$BIN" "$TMP/ng" && chmod +x "$TMP/ng" || exit 1

cat > "$TMP/bench.ng" <<EOF
Importar @graphics
Graphics.Configurar($W, $H, "bench", "cpu")
Graphics.Abrir()
Graphics.Modo3D(true)
Graphics.Projecao3D(55.0, 0.0, 0.1, 100.0)
Graphics.Camera3D(3.0, 2.0, 6.0, 0.0, 0.0, 0.0, 0.0, 1.0, 0.0)
Graphics.Luz3D(-0.4, -0.7, -1.0, "branco")
Graphics.Ambiente3D("#303030")
A = Graphics.MalhaCubo(1.0, "azul")
B = Graphics.MalhaEsfera(0.8, 16, 12, "vermelho")
C = Graphics.MalhaCilindro(0.5, 1.2, 16, "verde")
D = Graphics.MalhaPlano(10.0, 10.0, "#202033")
i = 0
Enquanto i < $N [
  Graphics.Limpar3D("#000000")
  Graphics.Desenhar3D(A, -2.0, 0.5, 0.0, 0.0, i * 7.0, 0.0, 1.0)
  Graphics.Desenhar3D(B, 0.0, 0.5, 0.0, 0.0, 0.0, 0.0, 1.0)
  Graphics.Desenhar3D(C, 2.0, 0.5, 0.0, 0.0, 0.0, 0.0, 1.0)
  Graphics.Desenhar3D(D, 0.0, -1.0, 0.0, 0.0, 0.0, 0.0, 1.0)
  Graphics.Atualizar()
  i = i + 1
]
Graphics.Fechar()
EOF

t0=$(date +%s%N)
NG_NEXUS_BACKEND=null NG_NEXUS_RENDERIZADOR="$R" "$TMP/ng" "$TMP/bench.ng" >/dev/null 2>&1 || exit 1
t1=$(date +%s%N)
ms=$(( (t1 - t0) / 1000000 ))
[ "$ms" -lt 1 ] && ms=1
fps=$(( N * 1000 / ms ))
echo "${W}x${H} $R: ${ms} ms, ${fps} fps (${N} quadros)"
