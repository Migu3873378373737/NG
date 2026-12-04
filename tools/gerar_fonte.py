#!/usr/bin/env python3
"""
tools/gerar_fonte.py — gera src/nexus/ng_nexus_font_data.c (fonte bitmap embutida).

Uso:  python3 tools/gerar_fonte.py [fonte.ttf] [largura] [altura] [ponto]

A fonte rasterizada precisa ser MONOESPAÇADA. O script renderiza cada glifo
ASCII 32..126 em uma célula LxA usando ImageMagick, limiariza para 1 bit e emite
um array C constante (1 byte por linha do glifo, bit 7 = pixel mais à esquerda).

Dependências: ImageMagick (magick/convert). O arquivo gerado é versionado; o
script existe para documentar a proveniência e permitir regeneração:
    python3 tools/gerar_fonte.py /system/fonts/DroidSansMono.ttf 8 16 13
"""
import os
import subprocess
import sys

DEFAULT_FONT = "/system/fonts/DroidSansMono.ttf"
CELL_W = 8
CELL_H = 16
POINTSIZE = 13
BASELINE = 13  # linha de base dentro da célula (y do -annotate)

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
OUT = os.path.join(ROOT, "src", "nexus", "ng_nexus_font_data.c")

MAGICK = "magick" if any(
    os.access(os.path.join(p, "magick"), os.X_OK)
    for p in os.environ.get("PATH", "").split(os.pathsep)
) else "convert"


def mvg_escape(ch: str) -> str:
    # Escape para o primitivo "text" do MVG (string entre aspas simples).
    return ch.replace("\\", "\\\\").replace("'", "\\'")


def render_cell(font: str, ch: str, w: int, h: int, pointsize: int) -> bytes:
    """Renderiza um caractere em célula w x h e devolve w*h bytes (0 ou 255)."""
    draw = "text 0,%d '%s'" % (BASELINE, mvg_escape(ch))
    cmd = [
        MAGICK, "-size", "%dx%d" % (w, h), "xc:black",
        "-fill", "white", "-font", font,
        "-pointsize", str(pointsize),
        "-draw", draw,
        "-depth", "8",
        "gray:-",
    ]
    proc = subprocess.run(cmd, capture_output=True)
    data = proc.stdout
    if proc.returncode != 0 or len(data) != w * h:
        sys.stderr.write("falha ao rasterizar %r: %s\n"
                         % (ch, proc.stderr.decode("utf-8", "replace")))
        sys.exit(1)
    return data


def pack_cell(gray: bytes, w: int, h: int, threshold: int = 100) -> list:
    rows = []
    for y in range(h):
        byte = 0
        for x in range(w):
            byte <<= 1
            if gray[y * w + x] >= threshold:
                byte |= 1
        # w < 8: alinha à esquerda (bit mais significativo)
        byte <<= (8 - w)
        rows.append(byte)
    return rows


def main() -> None:
    font = sys.argv[1] if len(sys.argv) > 1 else DEFAULT_FONT
    if len(sys.argv) > 2:
        global CELL_W
        CELL_W = int(sys.argv[2])
    if len(sys.argv) > 3:
        global CELL_H
        CELL_H = int(sys.argv[3])
    if len(sys.argv) > 4:
        global POINTSIZE
        POINTSIZE = int(sys.argv[4])

    if not os.path.exists(font):
        sys.stderr.write("fonte nao encontrada: %s\n" % font)
        sys.exit(1)

    cells = []
    for code in range(32, 127):
        gray = render_cell(font, chr(code), CELL_W, CELL_H, POINTSIZE)
        cells.append(pack_cell(gray, CELL_W, CELL_H))

    os.makedirs(os.path.dirname(OUT), exist_ok=True)
    with open(OUT, "w", encoding="utf-8") as f:
        f.write(
            "/* ng_nexus_font_data.c — gerado por tools/gerar_fonte.py (nao editar a mao).\n"
            " *\n"
            " * Fonte rasterizada: %s (Apache License 2.0),\n"
            " * célula %dx%d, %d px, glifos ASCII 32..126, 1 bit por pixel.\n"
            " * Bit 7 de cada linha = pixel mais à esquerda; bits ausentes = 0.\n"
            " * Regenerar: python3 tools/gerar_fonte.py %s %d %d %d\n"
            " */\n"
            "#include <stddef.h>\n\n"
            "#define NG_FONTE_LARG %d\n"
            "#define NG_FONTE_ALT %d\n"
            "#define NG_FONTE_PRIMEIRO 32\n"
            "#define NG_FONTE_ULTIMO 126\n\n"
            "const unsigned char ng_fonte_glifos[95][%d] = {\n"
            % (font, CELL_W, CELL_H, POINTSIZE, font, CELL_W, CELL_H,
               POINTSIZE, CELL_W, CELL_H, CELL_H)
        )
        for i, rows in enumerate(cells):
            code = 32 + i
            ch = chr(code)
            label = repr(ch) if ch != "'" else "'\\''"
            f.write("    {")
            f.write(", ".join("0x%02X" % b for b in rows))
            f.write("},  /* %d %s */\n" % (code, label))
        f.write("};\n")
    print("gerado: %s (%d glifos, célula %dx%d)"
          % (OUT, len(cells), CELL_W, CELL_H))


if __name__ == "__main__":
    main()
