#!/bin/bash
# Harness deterministico de imagens do Nexus Core.
#
# Renderiza as mesmas cenas com backend "null" em cada renderizador
# (cpu, opengl, vulkan), salva PPM e compara contra a CPU.
# NG_RENDER_TOL (default 0) e a tolerancia por canal; NG_RENDER_EDGE_PCT
# (default 2) permite uma pequena fracao de pixels de borda divergentes
# (regra de preenchimento inclusiva da CPU x top-left da GPU).
# Uso: bash testes/test_render_harness.sh [binario] [dir-de-saida]
set -u

BIN="${1:-bin/ng}"
DIR="$(cd "$(dirname "$0")" && pwd)"
cd "$DIR/.."

case "$BIN" in /*) ;; *) BIN="$(cd "$(dirname "$BIN")" && pwd)/$(basename "$BIN")" ;; esac
[ -f "$BIN" ] || { echo "FALHOU: binario nao encontrado: $BIN"; exit 1; }

BASE="${TMPDIR:-${PREFIX:-/tmp}/tmp}"
mkdir -p "$BASE" 2>/dev/null || BASE="${PREFIX:-/tmp}/tmp"
TMP="$(mktemp -d "$BASE/ng-render.XXXXXX")" || { echo "FALHOU: mktemp"; exit 1; }
trap 'rm -rf "$TMP"' EXIT

RUNBIN="$TMP/ng"
cp "$BIN" "$RUNBIN" || { echo "FALHOU: copia do binario"; exit 1; }
chmod +x "$RUNBIN"

OUTDIR="${2:-$TMP/out}"
mkdir -p "$OUTDIR"
RENDERERS="${NG_RENDERERS:-cpu opengl vulkan}"
TOL="${NG_RENDER_TOL:-0}"
EDGE_PCT="${NG_RENDER_EDGE_PCT:-2}"

# cena <nome> <corpo NG com @P@ no lugar do prefixo dos PPM>
cena() {
    local nome="$1" corpo="$2"
    for r in $RENDERERS; do
        local prefixo="$OUTDIR/${nome}_${r}"
        printf '%s\n' "Importar @graphics" > "$TMP/$nome.$r.ng"
        printf '%s\n' "$corpo" | sed "s|@P@|$prefixo|g" >> "$TMP/$nome.$r.ng"
        if ! NG_NEXUS_BACKEND=null NG_NEXUS_RENDERIZADOR="$r" "$RUNBIN" "$TMP/$nome.$r.ng" >"$TMP/$nome.$r.log" 2>&1; then
            echo "FALHOU: cena $nome no renderizador $r"
            sed -n '1,20p' "$TMP/$nome.$r.log"
            exit 1
        fi
    done
    echo "ok: $nome"
}

# ------------------------------------------------------------------
cena prims '
Graphics.Configurar(96, 72, "h", "cpu")
Graphics.Abrir()
Graphics.Modo3D(true)
Graphics.Projecao3D(55.0, 0.0, 0.1, 100.0)
Graphics.Camera3D(2.5, 2.0, 6.0, 0.0, 0.0, 0.0, 0.0, 1.0, 0.0)
Graphics.Luz3D(-0.4, -0.7, -1.0, "branco")
Graphics.Ambiente3D("#303030")
Cubo = Graphics.MalhaCubo(1.0, "azul")
Esf = Graphics.MalhaEsfera(0.8, 12, 8, "vermelho")
Cil = Graphics.MalhaCilindro(0.5, 1.2, 12, "verde")
Piso = Graphics.MalhaPlano(8.0, 8.0, "#202033")
Graphics.Culling3D(true)
Graphics.Limpar3D("#000000")
Graphics.Desenhar3D(Cubo, -1.5, 0.0, 0.0, 0.3, 0.5, 0.0, 1.0)
Graphics.Desenhar3D(Esf, 0.0, 0.0, 0.0, 0.0, 0.0, 0.0, 1.0)
Graphics.Desenhar3D(Cil, 1.5, 0.0, 0.0, 0.0, 0.0, 0.0, 1.0)
Graphics.Desenhar3D(Piso, 0.0, -1.5, 0.0, 0.0, 0.0, 0.0, 1.0)
Print Graphics.SalvarFrame("@P@_cull.ppm")
Graphics.Culling3D(false)
Graphics.Limpar3D("#000000")
Graphics.Desenhar3D(Cubo, -1.5, 0.0, 0.0, 0.3, 0.5, 0.0, 1.0)
Graphics.Desenhar3D(Esf, 0.0, 0.0, 0.0, 0.0, 0.0, 0.0, 1.0)
Graphics.Desenhar3D(Cil, 1.5, 0.0, 0.0, 0.0, 0.0, 0.0, 1.0)
Graphics.Desenhar3D(Piso, 0.0, -1.5, 0.0, 0.0, 0.0, 0.0, 1.0)
Print Graphics.SalvarFrame("@P@_nocull.ppm")
Graphics.Fechar()'

cena depthclip '
Graphics.Configurar(80, 60, "h", "cpu")
Graphics.Abrir()
Graphics.Modo3D(true)
Graphics.Projecao3D(60.0, 0.0, 0.2, 50.0)
Graphics.Camera3D(0.0, 0.0, 3.0, 0.0, 0.0, 0.0, 0.0, 1.0, 0.0)
Graphics.Luz3D(-0.4, -0.7, -1.0, "branco")
Graphics.Ambiente3D("#404040")
A = Graphics.MalhaCubo(1.4, "vermelho")
B = Graphics.MalhaCubo(1.4, "azul")
Graphics.Culling3D(false)
Graphics.Limpar3D("#000000")
Graphics.Desenhar3D(A, -0.4, 0.0, 0.0, 20.0, 30.0, 0.0, 1.0)
Graphics.Desenhar3D(B, 0.4, 0.0, 0.0, -20.0, -30.0, 0.0, 1.0)
Tri = Graphics.MalhaCriar([-40.0, -3.0, -0.5,  40.0, -3.0, -0.5,  0.0, 40.0, -0.5], [], "verde")
Graphics.Desenhar3D(Tri, 0.0, 0.0, 0.0, 0.0, 0.0, 0.0, 1.0)
Graphics.MalhaDestruir(Tri)
Print Graphics.SalvarFrame("@P@.ppm")
Graphics.Fechar()'

cena lights '
Graphics.Configurar(96, 72, "h", "cpu")
Graphics.Abrir()
Graphics.Modo3D(true)
Graphics.Projecao3D(60.0, 0.0, 0.1, 100.0)
Graphics.Camera3D(2.0, 2.5, 5.0, 0.0, 0.0, 0.0, 0.0, 1.0, 0.0)
Graphics.Luz3D(-0.4, -1.0, -0.3, "#ffffff")
Graphics.Ambiente3D("#202020")
Graphics.LuzPonto3D(1.0, 1.0, 1.0, "amarelo", 1.5, 10.0)
Graphics.LuzSpot3D(0.0, 3.0, 2.0, 0.0, -1.0, -0.5, "azul", 2.0, 15.0, 45.0)
Print Graphics.LuzSol3D(-0.4, -1.0, -0.3, "#ffffff", 3.0)
Print Graphics.Sombra3D(true, 256)
Cubo = Graphics.MalhaCubo(1.0, "branco")
Piso = Graphics.MalhaPlano(6.0, 6.0, "#808080")
Graphics.Limpar3D("#0b0b16")
Graphics.Desenhar3D(Cubo, 0.0, 1.2, 0.0, 0.0, 0.0, 0.0, 1.0)
Graphics.Desenhar3D(Piso, 0.0, 0.0, 0.0, 0.0, 0.0, 0.0, 1.0)
Graphics.Atualizar()
Graphics.Limpar3D("#0b0b16")
Graphics.Desenhar3D(Cubo, 0.0, 1.2, 0.0, 0.0, 0.0, 0.0, 1.0)
Graphics.Desenhar3D(Piso, 0.0, 0.0, 0.0, 0.0, 0.0, 0.0, 1.0)
Print Graphics.SalvarFrame("@P@.ppm")
Graphics.Fechar()'

cena ui '
Graphics.Configurar(96, 64, "h", "cpu")
Graphics.Abrir()
Graphics.Retangulo(2, 2, 30, 10, "#ff000080")
Graphics.Texto(4, 16, "UI antes", "amarelo", 1)
Graphics.EstadoSalvar()
Graphics.Modo3D(true)
Graphics.Projecao3D(60.0, 0.0, 0.1, 100.0)
Graphics.Camera3D(0.0, 0.0, 5.0, 0.0, 0.0, 0.0, 0.0, 1.0, 0.0)
Graphics.Luz3D(-0.4, -0.7, -1.0, "branco")
Graphics.Ambiente3D("#303030")
Cubo = Graphics.MalhaCubo(1.0, "azul")
Graphics.Viewport(0, 0, 64, 64)
Graphics.Camera(2.0, 2.0, 1.5)
Graphics.Limpar3D("#000000")
Graphics.Desenhar3D(Cubo, 0.0, 0.0, 0.0, 20.0, 30.0, 0.0, 1.0)
Graphics.EstadoRestaurar()
Graphics.Retangulo(60, 2, 30, 10, "#00ff0080")
Graphics.Texto(60, 16, "UI depois", "branco", 1)
Print Graphics.SalvarFrame("@P@.ppm")
Graphics.Fechar()'

cena resize '
Graphics.Configurar(64, 48, "h", "cpu")
Graphics.Abrir()
Graphics.Modo3D(true)
Graphics.Projecao3D(60.0, 0.0, 0.1, 100.0)
Graphics.Camera3D(0.0, 0.0, 5.0, 0.0, 0.0, 0.0, 0.0, 1.0, 0.0)
Esf = Graphics.MalhaEsfera(1.0, 16, 12, "branco")
Graphics.EventoInjetar("janela", 100, 30)
Graphics.Atualizar()
Graphics.Limpar3D("#000000")
Graphics.Desenhar3D(Esf, 0.0, 0.0, 0.0, 0.0, 0.0, 0.0, 1.0)
Print Graphics.SalvarFrame("@P@_100x30.ppm")
Graphics.EventoInjetar("janela", 33, 77)
Graphics.Atualizar()
Graphics.Limpar3D("#000000")
Graphics.Desenhar3D(Esf, 0.0, 0.0, 0.0, 0.0, 0.0, 0.0, 1.0)
Print Graphics.SalvarFrame("@P@_33x77.ppm")
Graphics.EventoInjetar("janela", 97, 61)
Graphics.Atualizar()
Graphics.Limpar3D("#000000")
Graphics.Desenhar3D(Esf, 0.0, 0.0, 0.0, 0.0, 0.0, 0.0, 1.0)
Print Graphics.SalvarFrame("@P@_97x61.ppm")
Graphics.Fechar()'

# ------------------------------------------------------------------
# Comparacao CPU x cada renderizador + criterios visuais basicos.
echo "== comparacao (tolerancia $TOL por canal, borda ate $EDGE_PCT%)"
for r in $RENDERERS; do
    [ "$r" = cpu ] && continue
    for ref in "$OUTDIR"/*_cpu*.ppm; do
        alvo="${ref/_cpu/_$r}"
        [ -f "$alvo" ] || { echo "FALHOU: falta $alvo"; exit 1; }
        python3 - "$ref" "$alvo" "$TOL" "$EDGE_PCT" <<'PY' || exit 1
import sys
def parse(p):
    f = open(p, 'rb')
    if f.readline().strip() != b'P6': raise SystemExit('formato inesperado: ' + p)
    dims = f.readline().split()
    while dims and dims[0].startswith(b'#'):
        dims = f.readline().split()
    w, h = int(dims[0]), int(dims[1])
    f.readline()  # maxval
    return w, h, f.read()
a, b, tol, edge_pct = sys.argv[1], sys.argv[2], int(sys.argv[3]), int(sys.argv[4])
wa, ha, pa = parse(a); wb, hb, pb = parse(b)
if (wa, ha) != (wb, hb): raise SystemExit(f'dimensoes diferentes: {a} {wa}x{ha} != {b} {wb}x{hb}')
diff = maior = 0
bad_px = 0
for i in range(0, len(pa), 3):
    px_bad = False
    for k in range(3):
        d = abs(pa[i+k] - pb[i+k])
        if d: diff += 1
        if d > maior: maior = d
        if d > tol: px_bad = True
    if px_bad: bad_px += 1
allowed = max(4, (wa * ha * edge_pct) // 100)
if bad_px > allowed:
    raise SystemExit(f'diff {a} x {b}: {diff} canais, max {maior} > tol {tol}; {bad_px} pixels acima da tolerancia > limite {allowed} ({edge_pct}%)')
print(f'  ok: {a.split("/")[-1]} == {b.split("/")[-1]} ({bad_px} px de borda, max {maior})')
PY
    done
done

# Culling true != false (se igual, o culling nao seleciona faces).
if cmp -s "$OUTDIR/prims_cpu_cull.ppm" "$OUTDIR/prims_cpu_nocull.ppm"; then
    echo "FALHOU: Culling3D nao alterou a imagem"
    exit 1
fi
# Nenhuma cena pode ser totalmente branca (estouro).
python3 - "$OUTDIR" <<'PY' || exit 1
import sys, glob
for p in sorted(glob.glob(sys.argv[1] + '/*.ppm')):
    f = open(p, 'rb')
    f.readline(); f.readline(); f.readline()
    px = f.read()
    if px and all(v >= 250 for v in px):
        raise SystemExit('imagem totalmente branca: ' + p)
print('  sem estouro total branco')
PY

echo "== harness OK ($OUTDIR)"
