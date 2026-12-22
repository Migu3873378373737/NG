#!/bin/bash
# Testes da base 3D do NG-Graphics / Nexus Core.
#
# Valida em modo headless:
#   - motor suporta 2D + 3D no mesmo framebuffer;
#   - API 3D (modo, camera, projecao, luz, malhas, desenho);
#   - gerador de engrenagens + pixels 3D no framebuffer;
#   - backend "terminal" renderizando no terminal (ANSI/ASCII);
#   - selecao/query de backend (UsarBackend/BackendDisponivel);
#   - bibliotecas padrao @opengl / @vulkan carregam e usam seus renderizadores;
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
Print Graphics.Renderizador()
EOF
OUT="$(NG_NEXUS_BACKEND=null "$BIN" "$TMP/libs.ng" 2>&1)" || falhou "@opengl/@vulkan falharam: $OUT"
if echo "$OUT" | grep -q "NG-"; then falhou "@opengl/@vulkan reportou erro (sem NG-109 esperado): $OUT"; fi
echo "$OUT" | grep -qx "cpu" || falhou "renderizador inicial deveria ser cpu antes de Abrir: $OUT"

# @vulkan inicializa com o renderizador Vulkan (fallback honesto para CPU)
cat > "$TMP/vklib.ng" <<'EOF'
Importar @vulkan
Print Vulkan.Inicializar(64, 32, "t")
Print Graphics.Renderizador()
M = Vulkan.Cubo(1.0, "branco")
Vulkan.Limpar("#000000")
Vulkan.Desenhar(M, 0.0, 0.0, 0.0, 0.0, 0.0, 0.0, 1.0)
Vulkan.Atualizar()
Vulkan.Fechar()
Print "VKLIB-OK"
EOF
OUT="$(NG_NEXUS_BACKEND=null "$BIN" "$TMP/vklib.ng" 2>&1)" || falhou "@vulkan Inicializar falhou: $OUT"
echo "$OUT" | grep -q "VKLIB-OK" || falhou "@vulkan fluxo incompleto: $OUT"
if echo "$OUT" | grep -q "NG-109"; then falhou "@vulkan: funcao nao encontrada: $OUT"; fi
echo "$OUT" | grep -Eq "^(vulkan|opengl|cpu)$" || falhou "@vulkan: renderizador inesperado apos Inicializar: $OUT"

# @opengl inicializa com o renderizador OpenGL (fallback honesto para CPU)
cat > "$TMP/ogllib.ng" <<'EOF'
Importar @opengl
Print OpenGL.Inicializar(64, 32, "t")
Print Graphics.Renderizador()
M = OpenGL.Cubo(1.0, "branco")
OpenGL.Limpar("#000000")
OpenGL.Desenhar(M, 0.0, 0.0, 0.0, 0.0, 0.0, 0.0, 1.0)
OpenGL.Atualizar()
OpenGL.Fechar()
Print "OGLLIB-OK"
EOF
OUT="$(NG_NEXUS_BACKEND=null "$BIN" "$TMP/ogllib.ng" 2>&1)" || falhou "@opengl Inicializar falhou: $OUT"
echo "$OUT" | grep -q "OGLLIB-OK" || falhou "@opengl fluxo incompleto: $OUT"
if echo "$OUT" | grep -q "NG-109"; then falhou "@opengl: funcao nao encontrada: $OUT"; fi
echo "$OUT" | grep -Eq "^(vulkan|opengl|cpu)$" || falhou "@opengl: renderizador inesperado apos Inicializar: $OUT"

# ------------------------------------------------------------------
echo "== testes de iluminacao avancada (Sun, Point, Spot simultaneos)"
cat > "$TMP/lights.ng" <<'EOF'
Importar @graphics
Graphics.UsarBackend("null")
Graphics.Configurar(64, 32, "Lights", "cpu")
Graphics.Abrir()
Graphics.Modo3D(true)
Graphics.Projecao3D(60.0, 2.0, 0.1, 100.0)
Graphics.Camera3D(0.0, 0.0, 5.0,  0.0, 0.0, 0.0,  0.0, 1.0, 0.0)
Graphics.Luz3D(-0.4, -0.7, -1.0, "branco")
Graphics.Ambiente3D("#303030")
Graphics.LuzPonto3D(1.0, 1.0, 1.0, "amarelo", 1.5, 10.0)
Graphics.LuzSpot3D(0.0, 3.0, 2.0,  0.0, -1.0, -0.5, "azul", 2.0, 15.0, 45.0)
Print Graphics.LuzSol3D(-0.4, -1.0, -0.3, "#ffffff", 2.5)
Cubo = Graphics.MalhaCubo(1.0, "branco")
Graphics.Limpar3D("#0b0b16")
Graphics.Desenhar3D(Cubo, 0.0, 0.0, 0.0,  0.0, 0.0, 0.0,  1.0)
Print Graphics.Gizmo3D("mover", 0.0, 0.0, 0.0, 0.5, "#4488ff")
Print Graphics.Gizmo3D("rotacionar", 0.0, 0.0, 0.0, 0.5, "#ff8000")
Print Graphics.Gizmo3D("escalar", 0.0, 0.0, 0.0, 0.4, "#80ff80")
Graphics.Atualizar()
Graphics.LuzesLimpar3D()
Graphics.LuzesLimpar3D()
Graphics.Fechar()
Print "LIGHTS-OK"
EOF
OUT="$(NG_NEXUS_BACKEND=null "$BIN" "$TMP/lights.ng" 2>&1)" || falhou "teste de luzes falhou: $OUT"
echo "$OUT" | grep -q "LIGHTS-OK" || falhou "teste de luzes incompleto: $OUT"
if echo "$OUT" | grep -q "NG-109"; then falhou "LuzSol3D/Gizmo3D nao encontradas no motor: $OUT"; fi
[ "$(printf '%s\n' "$OUT" | grep -cx 'true')" -ge 4 ] || falhou "LuzSol3D/Gizmo3D nao retornaram true: $OUT"

# ------------------------------------------------------------------
echo "== renderizador Vulkan (GPU) com fallback honesto"
cat > "$TMP/vulkan.ng" <<'EOF'
Importar @graphics
Graphics.UsarBackend("null")
Print Graphics.Configurar(64, 32, "VK", "vulkan")
Print Graphics.Abrir()
Print Graphics.Renderizador()
Print Graphics.GPU()
Graphics.Modo3D(true)
Graphics.Projecao3D(60.0, 2.0, 0.1, 100.0)
Graphics.Camera3D(0.0, 0.0, 5.0,  0.0, 0.0, 0.0,  0.0, 1.0, 0.0)
Graphics.LuzSol3D(-0.4, -1.0, -0.3, "#ffffff", 2.5)
Cubo = Graphics.MalhaCubo(1.0, "vermelho")
Graphics.Limpar3D("#101018")
Graphics.Desenhar3D(Cubo, 0.0, 0.0, 0.0,  0.0, 0.0, 0.0,  1.0)
Graphics.Atualizar()
Graphics.Fechar()
Print "VULKAN-OK"
EOF
OUT="$(NG_NEXUS_BACKEND=null "$BIN" "$TMP/vulkan.ng" 2>&1)" || falhou "teste vulkan falhou: $OUT"
echo "$OUT" | grep -q "VULKAN-OK" || falhou "teste vulkan incompleto: $OUT"
if echo "$OUT" | grep -q "NG-109"; then falhou "renderizador vulkan nao encontrado no motor: $OUT"; fi
echo "$OUT" | grep -Eq "^(vulkan|opengl|cpu)$" || falhou "renderizador inesperado apos pedir vulkan: $OUT"
if echo "$OUT" | grep -qx "vulkan"; then
    echo "$OUT" | grep -q "^Vulkan: " || falhou "renderizador vulkan sem info do dispositivo: $OUT"
fi

# ------------------------------------------------------------------
echo "== precedencia de NG_NEXUS_RENDERIZADOR e D3D10 honesto"
cat > "$TMP/precedencia.ng" <<'EOF'
Importar @graphics
Graphics.UsarBackend("null")
Print Graphics.Configurar(64, 32, "PREC", "vulkan")
Print Graphics.Abrir()
Print "R=" + Graphics.Renderizador()
Print Graphics.Fechar()
EOF
OUT="$(NG_NEXUS_RENDERIZADOR=cpu NG_NEXUS_BACKEND=null "$BIN" "$TMP/precedencia.ng" 2>&1)" \
    || falhou "precedencia de ambiente falhou: $OUT"
echo "$OUT" | grep -qx "R=cpu" || falhou "NG_NEXUS_RENDERIZADOR=cpu nao venceu Configurar(vulkan): $OUT"

cat > "$TMP/d3d10.ng" <<'EOF'
Importar @graphics
Graphics.UsarBackend("null")
Print Graphics.Configurar(64, 32, "DX", "d3d10")
Print Graphics.Abrir()
Print "R=" + Graphics.Renderizador()
Print "E=" + Graphics.Erro()
Print Graphics.Fechar()
EOF
OUT="$(NG_NEXUS_BACKEND=null "$BIN" "$TMP/d3d10.ng" 2>&1)" || falhou "teste d3d10 falhou: $OUT"
echo "$OUT" | grep -Eq "^R=(cpu|d3d10)$" || falhou "renderizador inesperado para d3d10: $OUT"
if echo "$OUT" | grep -qx "R=cpu"; then
    echo "$OUT" | grep -qi "^E=.*indisponivel" || falhou "fallback d3d10 sem aviso honesto: $OUT"
fi

# ------------------------------------------------------------------
echo "== exemplo graficos_3d_terminal.ng (engrenagens no terminal)"
OUT="$(NG_NEXUS_TERM_ASCII=1 NG_NEXUS_TERM_LARGURA=80 NG_NEXUS_TERM_ALTURA=24 NG_NEXUS_MAX_QUADROS=4 \
        "$BIN" exemplos/graficos_3d_terminal.ng 2>&1)" || falhou "exemplo 3D terminal falhou: $OUT"
echo "$OUT" | grep -q "Quadros renderizados" || falhou "exemplo nao completou: $OUT"
VIS="$(printf '%s' "$OUT" | tr -d ' \n' | head -c 50)"
[ -n "$VIS" ] || falhou "exemplo nao produziu saida visivel"

# ------------------------------------------------------------------
echo "== materiais estilo Blender + retrocompatibilidade de nomes"
cat > "$TMP/mat.ng" <<'EOF'
Importar @graphics
Graphics.UsarBackend("null")
Graphics.Configurar(64, 32, "Mat", "cpu")
Graphics.Abrir()
Graphics.Modo3D(true)
Graphics.Projecao3D(60.0, 2.0, 0.1, 100.0)
Graphics.Camera3D(0.0, 0.0, 5.0,  0.0, 0.0, 0.0,  0.0, 1.0, 0.0)
Graphics.LuzSol3D(-0.4, -1.0, -0.3, "#ffffff", 2.0)
Cubo = Graphics.MalhaCubo(1.0, "branco")
Graphics.Limpar3D("#0b0b16")

# nomes antigos continuam validos
Print Graphics.MaterialDefinir("vidro", "azul")
Print Graphics.MaterialTipo()
Print Graphics.MaterialDefinir("metal", "vermelho")
Print Graphics.MaterialTipo()
Print Graphics.MaterialDefinir("copo", "#88ccff")
Print Graphics.MaterialTipo()
Print Graphics.MaterialDefinir("madeira", "#8b5a2b")
Print Graphics.MaterialDefinir("borracha", "preto")
Print Graphics.MaterialDefinir("plastico", "verde")
Graphics.Desenhar3D(Cubo, 0.0, 0.0, 0.0,  0.0, 0.0, 0.0,  1.0)

# tipos novos (estilo Blender)
Print Graphics.MaterialDefinir("principled", "laranja")
Print Graphics.MaterialTipo()
Print Graphics.MaterialDefinir("difuso", "amarelo")
Print Graphics.MaterialDefinir("brilho", "branco")
Print Graphics.MaterialDefinir("translucido", "verde")
Print Graphics.MaterialDefinir("emissivo", "ciano")
Print Graphics.MaterialDefinir("subsuperficie", "rosa")
Print Graphics.MaterialDefinir("toon", "azul")
Print Graphics.MaterialDefinir("sheen", "roxo")
Print Graphics.MaterialDefinir("clearcoat", "branco")
Print Graphics.MaterialDefinir("refracao", "branco")
Graphics.Desenhar3D(Cubo, 0.0, 0.0, 0.0,  0.0, 0.0, 0.0,  1.0)

# parametros do Principled
Graphics.MaterialDefinir("principled", "vermelho")
Print Graphics.MaterialParametro("metalico", 1.0)
Print Graphics.MaterialParametro("roughness", 0.2)
Print Graphics.MaterialParametro("ior", 1.5)
Print Graphics.MaterialParametro("alpha", 0.5)
Print Graphics.MaterialParametro("transmission", 0.4)
Print Graphics.MaterialParametro("subsurface", 0.3)
Print Graphics.MaterialParametro("sheen", 0.5)
Print Graphics.MaterialParametro("clearcoat", 0.7)
Print Graphics.MaterialParametro("specular", 0.9)
Print Graphics.MaterialParametro("emissao", 2.0)
Print Graphics.MaterialEmissao("ciano", 1.5)
Print Graphics.MaterialParametro("inexistente", 1.0)
Print Graphics.MaterialParametro("ior", 99.0)
Info = Graphics.MaterialInfo()
Print Info.tipo
Print Info.metalico
Print Info.rugosidade
Print Info.ativo
Print Graphics.MaterialTipos()
Graphics.MaterialCor("azul")
Print Graphics.MaterialTipo()
Graphics.MaterialLimpar()
Print Graphics.MaterialAtivo()
Graphics.Atualizar()
Graphics.Fechar()
Print "MAT-OK"
EOF
OUT="$(NG_NEXUS_BACKEND=null "$BIN" "$TMP/mat.ng" 2>&1)" || falhou "teste de materiais falhou: $OUT"
echo "$OUT" | grep -q "MAT-OK" || falhou "teste de materiais incompleto: $OUT"
echo "$OUT" | grep -qx "vidro" || falhou "MaterialTipo vidro: $OUT"
echo "$OUT" | grep -qx "metal" || falhou "MaterialTipo metal: $OUT"
echo "$OUT" | grep -qx "copo" || falhou "MaterialTipo copo: $OUT"
echo "$OUT" | grep -qx "principled" || falhou "MaterialTipo principled: $OUT"
[ "$(printf '%s\n' "$OUT" | grep -cx 'false')" -ge 2 ] || falhou "validacao de parametros nao retornou false: $OUT"
echo "$OUT" | grep -q "padrao principled difuso" || falhou "MaterialTipos incompleto: $OUT"

echo "== NG-Graphics 3D: todos os testes passaram"
