#!/bin/bash
# Teste de rasterizacao 3D GPU no backend DirectX 10 (D3D10).
# Em Windows o backend Direct3D 10 e selecionado e comparado contra a CPU;
# em outras plataformas o stub sinaliza indisponibilidade e o teste reporta
# "skip" (sem fingir aceleracao).
# Uso: bash testes/test_d3d10_raster.sh [binario]
set -u
NG_TEST_BIN="${1:-bin/ng}"
source "$(cd "$(dirname "$0")" && pwd)/test_gpu_raster_common.sh"
ng_teste_raster_gpu d3d10
