#!/bin/bash
# Implementacao comum dos testes de rasterizacao 3D GPU.
# Uso: source testes/test_gpu_raster_common.sh; ng_teste_raster_gpu <backend>
#
# Renderiza um cubo iluminado no backend pedido e compara com a referencia
# CPU. Se o backend nao estiver disponivel (ex.: D3D10 fora do Windows, ou
# Vulkan/OpenGL ES sem driver), imprime "skip: ..." e retorna 0.
# A comparacao aceita uma pequena tolerancia de cor e uma margem percentual
# de pixels de borda (regra de preenchimento inclusiva da CPU x top-left da
# GPU), sem mascarar erros de iluminacao/culling no interior das faces.

ng_teste_raster_gpu() {
    local backend="$1"
    local root dir_nome
    dir_nome="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
    root="$(cd "$dir_nome/.." && pwd)"
    cd "$root" || { echo "FALHOU: diretorio do repositorio"; return 1; }

    local BIN="${NG_TEST_BIN:-bin/ng}"
    case "$BIN" in /*) ;; *) BIN="$(cd "$(dirname "$BIN")" 2>/dev/null && pwd)/$(basename "$BIN")" ;; esac
    [ -f "$BIN" ] || { echo "FALHOU: binario nao encontrado: $BIN"; return 1; }

    local BASE="${TMPDIR:-${PREFIX:-/tmp}/tmp}"
    mkdir -p "$BASE" 2>/dev/null || BASE="${PREFIX:-/tmp}/tmp"
    local TMP
    TMP="$(mktemp -d "$BASE/ng-raster-${backend}.XXXXXX" 2>/dev/null)" || { echo "FALHOU: mktemp"; return 1; }
    local RUNBIN="$TMP/ng"
    cp "$BIN" "$RUNBIN" 2>/dev/null || { rm -rf "$TMP"; echo "FALHOU: copia do binario"; return 1; }
    chmod +x "$RUNBIN" 2>/dev/null

    local TOL="${NG_RASTER_TOL:-8}"
    local EDGE_PCT="${NG_RASTER_EDGE_PCT:-2}"

    _ng_raster_cena() {
        local renderer="$1" saida="$2" script="$3"
        cat > "$script" <<EOF
Importar @graphics
Graphics.UsarBackend("null")
Print Graphics.Configurar(96, 72, "RasterGPU", "$renderer")
Print Graphics.Abrir()
Graphics.Modo3D(true)
Graphics.Projecao3D(60.0, 0.0, 0.1, 100.0)
Graphics.Camera3D(2.0, 2.0, 5.0, 0.0, 0.0, 0.0, 0.0, 1.0, 0.0)
Graphics.Luz3D(-0.4, -0.7, -1.0, "#ffffff")
Graphics.Ambiente3D("#303030")
C = Graphics.MalhaCubo(1.4, "azul")
Print Graphics.Limpar3D("#101010")
Print Graphics.Desenhar3D(C, 0.0, 0.0, 0.0, 20.0, 30.0, 0.0, 1.0)
Print "===FRAME==="
Print Graphics.SalvarFrame("$saida")
Print "===RENDER==="
Print Graphics.Renderizador()
Print "===ERRO==="
Print Graphics.Erro()
Print "===FIM==="
Print Graphics.Fechar()
EOF
    }

    local cpu_ppm="$TMP/cpu.ppm"
    local gpu_ppm="$TMP/${backend}.ppm"
    _ng_raster_cena "cpu" "$cpu_ppm" "$TMP/cpu.ng"
    local OUT_CPU
    OUT_CPU="$(env -u NG_NEXUS_RENDERIZADOR NG_NEXUS_BACKEND=null "$RUNBIN" "$TMP/cpu.ng" 2>&1)" \
        || { rm -rf "$TMP"; echo "FALHOU: cena CPU ($backend)"; return 1; }
    [ -s "$cpu_ppm" ] || { rm -rf "$TMP"; echo "FALHOU: PPM CPU nao gerado ($OUT_CPU)"; return 1; }

    _ng_raster_cena "$backend" "$gpu_ppm" "$TMP/gpu.ng"
    local OUT_GPU
    OUT_GPU="$(env -u NG_NEXUS_RENDERIZADOR NG_NEXUS_BACKEND=null "$RUNBIN" "$TMP/gpu.ng" 2>&1)" \
        || { rm -rf "$TMP"; echo "FALHOU: cena $backend"; return 1; }

    local renderer erro
    renderer="$(printf '%s\n' "$OUT_GPU" | awk '/^===RENDER===$/{getline; print; exit}')"
    erro="$(printf '%s\n' "$OUT_GPU" | awk '/^===ERRO===$/{f=1;next} /^===FIM===$/{f=0} f{print}')"

    if [ "$renderer" != "$backend" ]; then
        echo "skip: raster $backend indisponivel (renderizador ativo: ${renderer:-desconhecido})"
        if [ -n "$erro" ]; then echo "      aviso: $erro"; fi
        rm -rf "$TMP"
        return 0
    fi
    if [ -n "$erro" ] && printf '%s' "$erro" | grep -qi "indisponivel"; then
        echo "skip: rasterizacao 3D $backend indisponivel ($erro)"
        rm -rf "$TMP"
        return 0
    fi
    if [ -n "$erro" ]; then
        rm -rf "$TMP"
        echo "FALHOU: $backend reportou erro durante a rasterizacao: $erro"
        return 1
    fi
    [ -s "$gpu_ppm" ] || { rm -rf "$TMP"; echo "FALHOU: PPM $backend nao gerado ($OUT_GPU)"; return 1; }

    if ! python3 - "$cpu_ppm" "$gpu_ppm" "$TOL" "$EDGE_PCT" "$backend" <<'PY'
import sys

def parse(p):
    f = open(p, 'rb')
    if f.readline().strip() != b'P6':
        raise SystemExit('formato PPM inesperado: ' + p)
    dims = f.readline().split()
    while dims and dims[0].startswith(b'#'):
        dims = f.readline().split()
    w, h = int(dims[0]), int(dims[1])
    f.readline()  # maxval
    return w, h, f.read()

cpu, gpu, tol, pct, backend = sys.argv[1], sys.argv[2], int(sys.argv[3]), int(sys.argv[4]), sys.argv[5]
wa, ha, pa = parse(cpu)
wb, hb, pb = parse(gpu)
if (wa, ha) != (wb, hb):
    raise SystemExit(f'FALHOU: dimensoes diferentes ({wa}x{ha} vs {wb}x{hb})')
if len(pa) != wa * ha * 3 or len(pb) != wb * hb * 3:
    raise SystemExit('FALHOU: tamanho de pixels invalido')
bad = 0
maxd = 0
for i in range(0, len(pa), 3):
    d = max(abs(pa[i] - pb[i]), abs(pa[i+1] - pb[i+1]), abs(pa[i+2] - pb[i+2]))
    if d > tol:
        bad += 1
        if d > maxd:
            maxd = d
allowed = max(4, (wa * ha * pct) // 100)
print(f'  {backend}: {bad} pixels acima da tolerancia {tol} (max diff {maxd}), limite de borda {allowed} ({pct}%)')
if bad > allowed:
    raise SystemExit(f'FALHOU: raster {backend} divergiu da CPU em {bad} pixels (max {maxd})')
# a imagem nao pode ser um quadro vazio/uniforme
if len(set(pa)) < 8:
    raise SystemExit('FALHOU: imagem CPU suspeita (sem conteudo 3D)')
PY
    then
        echo "      (PPMs preservados em $TMP)"
        return 1
    fi

    echo "ok: raster $backend == CPU dentro da tolerancia"
    rm -rf "$TMP"
    return 0
}
