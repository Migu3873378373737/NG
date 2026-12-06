#!/bin/bash
# Testes do NG-Graphics / Nexus Core (@graphics).
#
# Roda em modo headless (backend "null", sem display) e valida:
#   - importacao e API basica (configurar/abrir/estado/backend);
#   - primitivas, cores, texto, camera e viewport;
#   - texturas/sprites e roundtrip de imagem (PNG/BMP/TGA);
#   - eventos/entrada e o loop de quadros (NG_NEXUS_MAX_QUADROS);
#   - erros de uso com o codigo oficial NG-701.
#
# Uso: bash testes/test_graphics.sh [caminho-do-binario]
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
TMP="$(mktemp -d "$BASE/ng-gfx.XXXXXX" 2>/dev/null)" || { echo "FALHOU: mktemp"; exit 1; }
trap 'rm -rf "$TMP"' EXIT

# Copia para um diretorio temporario executavel (o /storage pode nao ter +x em writes).
RUNBIN="$TMP/ng"
cp "$BIN" "$RUNBIN" 2>/dev/null || { echo "FALHOU: copia do binario"; exit 1; }
chmod +x "$RUNBIN" 2>/dev/null
BIN="$RUNBIN"

falhou() { echo "FALHOU: $*"; exit 1; }

rodar() {
    # roda um script NG headless e devolve a saida
    NG_NEXUS_BACKEND=null NG_NEXUS_MAX_QUADROS="${MAXQ:-0}" "$BIN" "$1" 2>&1
}

# ------------------------------------------------------------------
echo "== API basica, primitivas e arquivos de imagem"
cat > "$TMP/basico.ng" <<EOF
Importar @graphics

Print Graphics.Versao()
Print Graphics.Configurar(160, 100, "Teste", "cpu")
Print Graphics.Abrir()
Print Graphics.Aberto()
Print Graphics.Backend()
Print Graphics.Renderizador()
Print Graphics.Dimensoes().largura
Print Graphics.Dimensoes().altura
Print Graphics.CorHex("azul")
Graphics.Limpar("preto")
Graphics.Retangulo(10, 10, 40, 20, "azul")
Graphics.Circulo(100, 50, 15, "vermelho")
Graphics.Triangulo(10, 80, 50, 80, 30, 60, "#00ff00")
Graphics.Linha(0, 0, 159, 99, "branco")
Graphics.Texto(10, 5, "NG", "amarelo", 2)
Graphics.Pixel(0, 0, "branco")
Print Graphics.SalvarFrame("$TMP/frame.png")
Print Graphics.SalvarFrame("$TMP/frame.bmp")
Print Graphics.SalvarFrame("$TMP/frame.tga")
Print Graphics.Atualizar()
Print Graphics.Fechar()
Print Graphics.Estado()
EOF

OUT="$(rodar "$TMP/basico.ng")" || falhou "basico.ng (exit $?)"
echo "$OUT" | grep -qx "4.0" || falhou "versao ($OUT)"
echo "$OUT" | grep -q "^true$" || falhou "configurar/abrir"
echo "$OUT" | grep -qx "null" || falhou "backend headless"
echo "$OUT" | grep -qx "cpu" || falhou "renderizador cpu"
echo "$OUT" | grep -qx "160" || falhou "largura"
echo "$OUT" | grep -qx "100" || falhou "altura"
echo "$OUT" | grep -qx "#2672d6" || falhou "CorHex(azul)"
echo "$OUT" | grep -qx "fechado" || falhou "estado apos fechar"

for f in frame.png frame.bmp frame.tga; do
    [ -s "$TMP/$f" ] || falhou "$f nao gerado"
done
[ "$(head -c 8 "$TMP/frame.png" | od -An -tu1 | tr -s ' ')" = " 137 80 78 71 13 10 26 10" ] \
    || falhou "assinatura PNG"
[ "$(head -c 2 "$TMP/frame.bmp")" = "BM" ] || falhou "assinatura BMP"
W="$(od -An -tu1 -j16 -N4 "$TMP/frame.png" | tr -s ' ')"
[ "$W" = " 0 0 0 160" ] || falhou "largura no IHDR do PNG ($W)"

# ------------------------------------------------------------------
echo "== Texturas, sprites e recarga de PNG"
cat > "$TMP/texturas.ng" <<EOF
Importar @graphics
Print Graphics.Configurar(80, 60, "Tex", "cpu")
Print Graphics.Abrir()
T = Graphics.Textura(4, 4)
Print T
Print Graphics.TexturaLimpar(T, "azul")
Print Graphics.TexturaPixelDefinir(T, 0, 0, "vermelho")
Print Graphics.CorHex(Graphics.TexturaPixel(T, 0, 0))
Print Graphics.Desenhar(T, 10, 10)
Print Graphics.Sprite(T, 0, 0, 2, 2, 30, 10, 16, 16)
Print Graphics.TexturaSalvar(T, "$TMP/tex.png")
U = Graphics.TexturaCarregar("$TMP/tex.png")
Print U
Print Graphics.TexturaDimensoes(U).largura
Print Graphics.TexturaDimensoes(U).altura
Print Graphics.CorHex(Graphics.TexturaPixel(U, 0, 0))
Print Graphics.TexturaDestruir(U)
Print Graphics.TexturaDestruir(T)
Print Graphics.SalvarFrame("$TMP/texframe.png")
Print Graphics.Fechar()
EOF

OUT="$(rodar "$TMP/texturas.ng")" || falhou "texturas.ng (exit $?)"
echo "$OUT" | grep -qx "1" || falhou "id da textura"
echo "$OUT" | grep -qx "#dc322f" || falhou "pixel da textura"
echo "$OUT" | grep -qx "2" || falhou "textura recarregada"
echo "$OUT" | grep -qx "4" || falhou "dimensoes da textura"
[ -s "$TMP/tex.png" ] && [ -s "$TMP/texframe.png" ] || falhou "PNG de textura"

# ------------------------------------------------------------------
echo "== Camera, viewport, eventos e loop de quadros"
cat > "$TMP/loop.ng" <<EOF
Importar @graphics
Print Graphics.Configurar(64, 48, "Loop", "cpu")
Print Graphics.Abrir()
Graphics.Camera(8.0, 8.0, 2.0)
Graphics.Retangulo(0, 0, 8, 8, "verde")
Graphics.CameraResetar()
Graphics.Viewport(0, 0, 32, 32)
Graphics.Retangulo(0, 0, 64, 64, "amarelo")
Graphics.ViewportResetar()
Print Graphics.EventoInjetar("tecla", "espaco", true)
Print Graphics.TeclaPressionada("espaco")
E = Graphics.Evento()
Print E.tipo
Print E.tecla
Print Graphics.EventoInjetar("mover", 12, 34)
M = Graphics.Mouse()
Print M.x
Print M.y
Graphics.EventoLimpar()
N = 0
Enquanto Graphics.Aberto() [
    Graphics.Limpar("preto")
    Graphics.Circulo(32, 24, 10, "ciano")
    N = N + 1
    Graphics.Atualizar()
]
Print N
Print Graphics.Quadro()
Print Graphics.Estado()
EOF

MAXQ=3
OUT="$(rodar "$TMP/loop.ng")" || falhou "loop.ng (exit $?)"
MAXQ=0
echo "$OUT" | grep -qx "tecla" || falhou "evento de tecla"
echo "$OUT" | grep -qx "32" || falhou "codigo da tecla espaco"
echo "$OUT" | grep -qx "12" || falhou "mouse x"
echo "$OUT" | grep -qx "34" || falhou "mouse y"
echo "$OUT" | grep -qx "3" || falhou "max_quadros (3 iteracoes)"
echo "$OUT" | grep -qx "fechado" || falhou "loop encerrado"

# ------------------------------------------------------------------
echo "== Erros oficiais (NG-701) e validacao de argumentos"
cat > "$TMP/erros.ng" <<EOF
Importar @graphics
Print Graphics.Limpar("azul")
Print Graphics.Configurar(10, 10, "X", "cpu")
Print Graphics.Configurar(64, 64, "X", "invalido")
Print Graphics.Configurar(64, 64, "X", "cpu")
Print Graphics.Abrir()
Graphics.Retangulo(0, 0, 4, 4, "corinexistente")
Print Graphics.Textura(0, 0)
Print Graphics.Sprite(99, 0, 0, 1, 1, 0, 0)
Print Graphics.Fechar()
EOF

OUT="$(rodar "$TMP/erros.ng")" || falhou "erros.ng (exit $?)"
echo "$OUT" | grep -c "NG-701" | grep -qx "6" || falhou "seis erros NG-701 esperados"
echo "$OUT" | grep -q "Nenhuma janela do Nexus Core esta aberta" || falhou "erro de janela fechada"
echo "$OUT" | grep -q "Dimensoes invalidas" || falhou "erro de dimensoes"
echo "$OUT" | grep -q "Renderizador deve ser" || falhou "erro de renderizador"
echo "$OUT" | grep -q "Cor 'corinexistente' desconhecida" || falhou "erro de cor"
echo "$OUT" | grep -q "Textura 99 inexistente" || falhou "erro de textura"

# ------------------------------------------------------------------
echo "== Dynamic V: Via 3 aparece no status"
OUT="$("$BIN" dynamicv status 2>&1)" || falhou "dynamicv status"
echo "$OUT" | grep -q "Via 3 (Nexus Core)" || falhou "status sem Via 3"

echo "== NG-Graphics: todos os testes passaram"
