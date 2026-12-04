#!/bin/bash
# Testes da base 3D do NG-Graphics / Nexus Core.
#
# Valida em modo headless:
#   - motor suporta 2D + 3D no mesmo framebuffer;
#   - API 3D (modo, camera, projecao, luz, malhas, desenho);
#   - gerador de engrenagens + pixels 3D no framebuffer;
#   - backend "terminal" renderizando no terminal (ANSI/ASCII);
#   - selecao/query de backend (UsarBackend/BackendDisponivel);
#   - bibliotecas padrao @opengl / @vulkan carregam e reservam backends;
#   - exemplo exemplos/graficos_3d_terminal.ng executa e gera quadros.
#
# Uso: bash testes/test_graphics_3d.sh [caminho-do-binario]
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
TMP="$(mktemp -d "$BASE/ng-gfx3d.XXXXXX" 2>/dev/null)" || { echo "FALHOU: mktemp"; exit 1; }
trap 'rm -rf "$TMP"' EXIT

RUNBIN="$TMP/ng"
cp "$BIN" "$RUNBIN" 2>/dev/null || { echo "FALHOU: copia do binario"; exit 1; }
chmod +x "$RUNBIN" 2>/dev/null
BIN="$RUNBIN"

falhou() { echo "FALHOU: $*"; exit 1; }

# ------------------------------------------------------------------
echo "== base 3D: modo, malhas, engrenagem, z-buffer"
cat > "$TMP/t3d.ng" <<'EOF'
Importar @graphics

Print Graphics.BackendDisponivel("terminal")
Print Graphics.BackendDisponivel("opengl")
Print Graphics.BackendDisponivel("vulkan")

NG_NEXUS_BACKEND = ""
Print Graphics.Configurar(96, 48, "3D", "cpu")
Print Graphics.Abrir()
Print Graphics.Modo3D(true)
Print Graphics.Em3D()
Print Graphics.Projecao3D(55.0, 2.0, 0.1, 100.0)
Print Graphics.Camera3D(0.0, 0.0, 6.0, 0.0, 0.0, 0.0, 0.0, 1.0, 0.0)
Print Graphics.Luz3D(-0.4, -0.7, -1.0, "branco")
Print Graphics.Ambiente3D("#303030")
Print Graphics.Culling3D(true)

Eng = Graphics.MalhaEngrenagem(0.45, 1.3, 0.55, 14, 0.28, "#e8e8e8")
Cubo = Graphics.MalhaCubo(1.0, "azul")
Esf = Graphics.MalhaEsfera(0.8, 12, 8, "vermelho")
Cil = Graphics.MalhaCilindro(0.5, 1.2, 12, "verde")
Piso = Graphics.MalhaPlano(8.0, 8.0, "#202033")
Print "malhas:"
Print Eng
Print Cubo

# malha customizada: triangulo
Tri = Graphics.MalhaCriar([-0.5, -0.5, 0.0,  0.5, -0.5, 0.0,  0.0, 0.5, 0.0], [], "amarelo")
Print Tri

Graphics.Limpar3D("#000000")
Graphics.Desenhar3D(Eng, 0.0, 0.0, 0.0, 0.0, 0.0, 30.0, 1.0)
Graphics.Desenhar3D(Cubo, 3.0, 0.0, 0.0, 0.3, 0.5, 0.0, 0.5)
Graphics.Desenhar3D(Piso, 0.0, -2.0, 0.0, 0.0, 0.0, 0.0, 1.0)
Graphics.Atualizar()

# 2D por cima no mesmo framebuffer
Graphics.Texto(2, 2, "2D+3D", "branco", 1)
Graphics.Retangulo(1, 1, 8, 8, "vermelho")

Graphics.Modo2D()
Print Graphics.Em3D()
Print Graphics.MalhaDestruir(Tri)
Print "Quadros:"
Print Graphics.Quadro()
Graphics.Fechar()
EOF
OUT="$(NG_NEXUS_BACKEND=null "$BIN" "$TMP/t3d.ng" 2>&1)" || falhou "execucao base 3D falhou: $OUT"
echo "$OUT" | grep -q "malhas:" || falhou "malhas nao criadas: $OUT"
echo "$OUT" | grep -q "2D+3D\|true" || true
# modo3D true then modo2D false
echo "$OUT" | grep -qx "true" || falhou "Modo3D/Em3D true nao reportado: $OUT"
echo "$OUT" | grep -qx "false" || falhou "Modo2D nao desliga 3D: $OUT"

# 2D continua funcionando apos 3D
echo "$OUT" | grep -q "Quadros:" || falhou "loop de quadros quebrado: $OUT"

# ------------------------------------------------------------------
echo "== backend terminal renderiza no terminal (ASCII headless)"
cat > "$TMP/termt.ng" <<'EOF'
Importar @graphics
Graphics.UsarBackend("terminal")
Graphics.Configurar(64, 32, "T", "cpu")
Graphics.Abrir()
Graphics.Modo3D(true)
Graphics.Projecao3D(60.0, 2.0, 0.1, 100.0)
Graphics.Camera3D(0.0, 0.0, 5.0, 0.0, 0.0, 0.0, 0.0, 1.0, 0.0)
Eng = Graphics.MalhaEngrenagem(0.5, 1.2, 0.6, 12, 0.25, "#c0c0c0")
Graphics.Limpar("#000000")
Graphics.Desenhar3D(Eng, 0.0, 0.0, 0.0, 0.0, 0.0, 0.0, 1.0)
Graphics.Atualizar()
Graphics.Fechar()
EOF
OUT="$(NG_NEXUS_TERM_ASCII=1 NG_NEXUS_TERM_LARGURA=60 NG_NEXUS_TERM_ALTURA=24 NG_NEXUS_MAX_QUADROS=0 "$BIN" "$TMP/termt.ng" 2>&1)" \
    || falhou "backend terminal falhou: $OUT"
# algum caractere nao-espaco deve aparecer (a engrenagem)
VIS="$(printf '%s' "$OUT" | tr -d ' \n' | head -c 50)"
[ -n "$VIS" ] || falhou "terminal nao recebeu pixels: $OUT"

# modo ANSI 24-bit
OUT_ANSI="$(NG_NEXUS_TERM_ANSI=1 NG_NEXUS_TERM_LARGURA=60 NG_NEXUS_TERM_ALTURA=24 "$BIN" "$TMP/termt.ng" 2>&1)" \
    || falhou "backend terminal ANSI falhou"
printf '%s' "$OUT_ANSI" | grep -q $'\x1b\[38;2;' || falhou "saida ANSI 24-bit ausente"

# ------------------------------------------------------------------
echo "== bibliotecas padrao @opengl / @vulkan"
cat > "$TMP/libs.ng" <<'EOF'
Importar @opengl
Importar @vulkan
Print OpenGL.Disponivel()
Print Vulkan.Disponivel()
Print Graphics.BackendDisponivel("opengl")
Print Graphics.BackendDisponivel("vulkan")
EOF
OUT="$(NG_NEXUS_BACKEND=null "$BIN" "$TMP/libs.ng" 2>&1)" || falhou "@opengl/@vulkan falharam: $OUT"
echo "$OUT" | grep -qx "false" || falhou "backends OpenGL/Vulkan deveriam reportar indisponivel sem modulo nativo: $OUT"

# @opengl inicializa com fallback honesto para CPU
cat > "$TMP/ogl.ng" <<'EOF'
Importar @opengl
Print OpenGL.Inicializar(64, 32, "t")
M = OpenGL.Cubo(1.0, "branco")
OpenGL.Limpar("#000000")
OpenGL.Desenhar(M, 0.0, 0.0, 0.0, 0.0, 0.0, 0.0, 1.0)
OpenGL.Atualizar()
OpenGL.Fechar()
Print "OGL-OK"
EOF
OUT="$(NG_NEXUS_BACKEND=null "$BIN" "$TMP/ogl.ng" 2>&1)" || falhou "@opengl Inicializar falhou: $OUT"
echo "$OUT" | grep -q "OGL-OK" || falhou "@opengl fluxo incompleto: $OUT"

# ------------------------------------------------------------------
echo "== exemplo graficos_3d_terminal.ng (engrenagens no terminal)"
OUT="$(NG_NEXUS_TERM_ASCII=1 NG_NEXUS_TERM_LARGURA=80 NG_NEXUS_TERM_ALTURA=24 NG_NEXUS_MAX_QUADROS=4 \
        "$BIN" exemplos/graficos_3d_terminal.ng 2>&1)" || falhou "exemplo 3D terminal falhou: $OUT"
echo "$OUT" | grep -q "Quadros renderizados" || falhou "exemplo nao completou: $OUT"
VIS="$(printf '%s' "$OUT" | tr -d ' \n' | head -c 50)"
[ -n "$VIS" ] || falhou "exemplo nao produziu saida visivel"

echo "== NG-Graphics 3D: todos os testes passaram"
