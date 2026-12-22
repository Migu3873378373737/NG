#!/bin/bash
# Teste de rasterizacao 3D GPU no backend OpenGL ES (via EGL, dlopen).
# Renderiza um cubo iluminado, compara com a CPU com tolerancia e reporta
# "skip" se o renderizador OpenGL ES nao estiver disponivel.
# Uso: bash testes/test_opengl_raster.sh [binario]
set -u
NG_TEST_BIN="${1:-bin/ng}"
source "$(cd "$(dirname "$0")" && pwd)/test_gpu_raster_common.sh"
ng_teste_raster_gpu opengl
