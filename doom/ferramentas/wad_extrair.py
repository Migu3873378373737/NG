#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""
wad_extrair.py — converte um WAD de DOOM (shareware) em assets para o port NG.

Gera:
  assets/texturas/<NOME>.png   paredes (TEXTURE1/2 + PATCHES)
  assets/flats/<NOME>.png      pisos/tetos (F_START..F_END, 64x64)
  assets/sprites/<NOME>.png    sprites (coisas) com alfa
  assets/hud/...               barra de status, arma, fonte
  assets/mapa.json             geometria + setores + coisas do E1M1

Uso: python3 wad_extrair.py DOOM1.WAD assets [E1M1]
"""
import json
import os
import struct
import sys
import zlib

# ------------------------------------------------------------------ WAD
class Wad:
    def __init__(self, path):
        self.d = open(path, 'rb').read()
        magic, n, off = struct.unpack_from('<4sii', self.d, 0)
        assert magic in (b'IWAD', b'PWAD'), magic
        self.lumps = []
        for i in range(n):
            o, sz, nome = struct.unpack_from('<ii8s', self.d, off + i * 16)
            self.lumps.append((nome.split(b'\0')[0].decode('latin1'), o, sz))
        self.idx = {}
        for i, (nm, o, sz) in enumerate(self.lumps):
            self.idx.setdefault(nm.upper(), i)

    def nome(self, i): return self.lumps[i][0]
    def dados(self, i): _, o, sz = self.lumps[i]; return self.d[o:o + sz]
    def lump(self, nome):
        i = self.idx.get(nome.upper())
        return None if i is None else self.dados(i)
    def acha(self, nome):
        """primeiro lump com esse nome (case-insensitive)"""
        alvo = nome.upper()
        for i, (nm, _, _) in enumerate(self.lumps):
            if nm.upper() == alvo: return i
        return None

# ------------------------------------------------------------------ PNG
def salvar_png(path, w, h, rgba):
    """rgba: bytearray w*h*4"""
    def chunk(tipo, dados):
        c = struct.pack('>I', len(dados)) + tipo + dados
        return c + struct.pack('>I', zlib.crc32(tipo + dados) & 0xffffffff)
    raw = bytearray()
    stride = w * 4
    for y in range(h):
        raw.append(0)
        raw += rgba[y * stride:(y + 1) * stride]
    comp = zlib.compress(bytes(raw), 9)
    png = b'\x89PNG\r\n\x1a\n'
    png += chunk(b'IHDR', struct.pack('>IIBBBBB', w, h, 8, 6, 0, 0, 0))
    png += chunk(b'IDAT', comp)
    png += chunk(b'IEND', b'')
    os.makedirs(os.path.dirname(path), exist_ok=True)
    open(path, 'wb').write(png)

# ------------------------------------------------------------------ PLAYPAL
def ler_palette(wad):
    d = wad.lump('PLAYPAL')
    pal = []
    for i in range(256):
        r, g, b = d[i * 3], d[i * 3 + 1], d[i * 3 + 2]
        pal.append((r, g, b))
    return pal

# ------------------------------------------------------------------ PNAMES / TEXTURE
def ler_pnames(wad):
    d = wad.lump('PNAMES')
    n = struct.unpack_from('<i', d, 0)[0]
    out = []
    for i in range(n):
        out.append(d[4 + i * 8:4 + i * 8 + 8].split(b'\0')[0].decode('latin1'))
    return out

def ler_texturas(wad):
    """retorna {nome: {w,h,patches:[(ox,oy,patch_idx)]}}"""
    pnames = ler_pnames(wad)
    n = struct.unpack_from('<i', wad.lump('PNAMES'), 0)[0]
    # PNAMES patch lumps ficam logo apos PNAMES? nao: busca por nome no wad.
    result = {}
    for lumpname in ('TEXTURE1', 'TEXTURE2'):
        d = wad.lump(lumpname)
        if not d: continue
        ntex = struct.unpack_from('<i', d, 0)[0]
        offs = struct.unpack_from('<%di' % ntex, d, 4)
        for off in offs:
            nome = d[off:off + 8].split(b'\0')[0].decode('latin1')
            masked, w, h = struct.unpack_from('<ihi', d, off + 8)[0], *struct.unpack_from('<hh', d, off + 12)
            np = struct.unpack_from('<h', d, off + 20)[0]
            patches = []
            for k in range(np):
                o = off + 22 + k * 10
                ox, oy, pi = struct.unpack_from('<hhh', d, o)
                patches.append((ox, oy, pi))
            result[nome.upper()] = dict(w=w, h=h, patches=patches, pnames=pnames)
    return result

def render_patch(wad, lumpname, pal, w=None, h=None):
    i = wad.acha(lumpname)
    if i is None: return None
    d = wad.dados(i)
    pw, ph, lx, ly = struct.unpack_from('<hhhh', d, 0)
    W = pw if w is None else w
    H = ph if h is None else h
    img = bytearray(W * H * 4)  # transparente
    colofs = struct.unpack_from('<%di' % pw, d, 8)
    for x in range(min(pw, W)):
        pos = colofs[x]
        while True:
            top = d[pos]; pos += 1
            if top == 0xFF: break
            ln = d[pos]; pos += 1
            _ = d[pos]; pos += 1
            for y in range(ln):
                yy = top + y
                if 0 <= yy < H:
                    pi = d[pos + y]
                    r, g, b = pal[pi]
                    o = (yy * W + x) * 4
                    img[o:o + 4] = bytes((r, g, b, 255))
            pos += ln
            pos += 1  # unused
    return W, H, img

def compor_textura(wad, tex, pal):
    W, H = tex['w'], tex['h']
    img = bytearray(W * H * 4)
    pnames = tex['pnames']
    for ox, oy, pi in tex['patches']:
        if pi < 0 or pi >= len(pnames): continue
        p = render_patch(wad, pnames[pi], pal)
        if not p: continue
        pw, ph, px = p
        for y in range(ph):
            yy = oy + y
            if yy < 0 or yy >= H: continue
            for x in range(pw):
                xx = ox + x
                if xx < 0 or xx >= W: continue
                o = (y * pw + x) * 4
                if px[o + 3]:
                    d = (yy * W + xx) * 4
                    img[d:d + 4] = px[o:o + 4]
    return W, H, img

def salvar_textura(wad, texs, nome, pal, outdir):
    t = texs.get(nome.upper())
    if not t: return None
    W, H, img = compor_textura(wad, t, pal)
    salvar_png(os.path.join(outdir, 'texturas', nome + '.png'), W, H, img)
    return dict(nome=nome, w=W, h=H)

def salvar_flat(wad, nome, pal, outdir):
    i = wad.acha(nome)
    if i is None: return None
    d = wad.dados(i)
    if len(d) < 4096: return None
    img = bytearray(64 * 64 * 4)
    sr = sg = sb = 0
    for y in range(64):
        for x in range(64):
            pi = d[y * 64 + x]
            r, g, b = pal[pi]
            sr += r; sg += g; sb += b
            o = (y * 64 + x) * 4
            img[o:o + 4] = bytes((r, g, b, 255))
    salvar_png(os.path.join(outdir, 'flats', nome + '.png'), 64, 64, img)
    return dict(nome=nome, w=64, h=64, cor=[sr // 4096, sg // 4096, sb // 4096])

def salvar_lump_sprite(wad, nome, pal, outdir):
    p = render_patch(wad, nome, pal)
    if not p: return None
    W, H, img = p
    salvar_png(os.path.join(outdir, 'sprites', nome + '.png'), W, H, img)
    return dict(nome=nome, w=W, h=H)

# ------------------------------------------------------------------ MAPA
def ler_map(wad, mapa):
    i = wad.acha(mapa)
    if i is None: raise SystemExit('mapa %s nao encontrado' % mapa)
    lumps = {}
    j = i + 1
    while j < len(wad.lumps) and wad.nome(j).upper() not in ('THINGS',):
        j += 1
    # coleta ate o proximo marcador de mapa (E?M?/MAP??) ou fim
    nomes = {}
    while j < len(wad.lumps):
        nm = wad.nome(j).upper()
        if nm in ('VERTEXES', 'LINEDEFS', 'SIDEDEFS', 'SECTORS', 'SEGS', 'SSECTORS',
                  'NODES', 'REJECT', 'BLOCKMAP', 'THINGS'):
            lumps[nm] = wad.dados(j)
            j += 1
        else:
            break
    def ints(nm, fmt):
        d = lumps[nm]; n = len(d) // struct.calcsize(fmt)
        return list(struct.iter_unpack(fmt, d[:n * struct.calcsize(fmt)]))
    verts = [(x, y) for x, y in ints('VERTEXES', '<hh')]
    ldefs = [dict(v1=a, v2=b, flags=f, special=s, tag=t, right=r, left=l)
             for a, b, f, s, t, r, l in ints('LINEDEFS', '<hhhhhhh')]
    sdefs = []
    # sidedefs com nomes (30 bytes cada)
    d = lumps['SIDEDEFS']
    for k in range(len(d) // 30):
        o = k * 30
        xo, yo = struct.unpack_from('<hh', d, o)
        top = d[o + 4:o + 12].split(b'\0')[0].decode('latin1')
        bot = d[o + 12:o + 20].split(b'\0')[0].decode('latin1')
        mid = d[o + 20:o + 28].split(b'\0')[0].decode('latin1')
        se = struct.unpack_from('<h', d, o + 28)[0]
        sdefs.append(dict(xo=xo, yo=yo, top=top, bot=bot, mid=mid, sec=se))
    secs = []
    d = lumps['SECTORS']
    for k in range(len(d) // 26):
        o = k * 26
        f, c = struct.unpack_from('<hh', d, o)
        ft = d[o + 4:o + 12].split(b'\0')[0].decode('latin1')
        ct = d[o + 12:o + 20].split(b'\0')[0].decode('latin1')
        li, sp, tg = struct.unpack_from('<hhh', d, o + 20)
        secs.append(dict(fh=f, ch=c, ft=ft, ct=ct, light=li, special=sp, tag=tg))
    things = [dict(x=x, y=y, ang=a, tipo=t, flags=f)
              for x, y, a, t, f in ints('THINGS', '<hhhhh')]
    nodes = [(x, y, dx, dy, c0, c1) for (x, y, dx, dy, b0, b1, b2, b3, b4, b5, b6, b7, c0, c1)
             in ints('NODES', '<hhhhhhhhhhhhHH')]
    ssect = [(n, f) for n, f in ints('SSECTORS', '<HH')]
    segs = [(a, b, ang, line, side, off)
            for a, b, ang, line, side, off in ints('SEGS', '<hhhhhh')]
    return dict(verts=verts, ldefs=ldefs, sdefs=sdefs, secs=secs, things=things,
                nodes=nodes, ssect=ssect, segs=segs)

def setor_do_ponto(x, y, m):
    """BSP: retorna indice do setor que contem (x,y)."""
    nodes, ssect, segs = m['nodes'], m['ssect'], m['segs']
    if not nodes: return -1
    node = len(nodes) - 1
    for _ in range(64):
        if node & 0x8000:
            ssi = node & 0x7fff
            if ssi >= len(ssect): return -1
            first = ssect[ssi][1]
            if first >= len(segs): return -1
            line_i = segs[first][3]
            side = segs[first][4]
            ld = m['ldefs'][line_i]
            sd = ld['right'] if side == 0 else ld['left']
            if sd < 0 or sd >= len(m['sdefs']): return -1
            return m['sdefs'][sd]['sec']
        nx, ny, ndx, ndy, c0, c1 = nodes[node]
        dx = x - nx; dy = y - ny
        if dx * ndy - dy * ndx > 0:
            node = c0
        else:
            node = c1
    return -1

# ------------------------------------------------------------------ main
def main():
    wadpath = sys.argv[1] if len(sys.argv) > 1 else 'doom1.wad'
    outdir = sys.argv[2] if len(sys.argv) > 2 else 'assets'
    mapa = sys.argv[3] if len(sys.argv) > 3 else 'E1M1'
    wad = Wad(wadpath)
    pal = ler_palette(wad)
    texs = ler_texturas(wad)
    print('WAD:', wadpath, 'lumps:', len(wad.lumps), 'texturas:', len(texs))
    m = ler_map(wad, mapa)
    print('mapa %s: %d verts, %d linedefs, %d sidedefs, %d setores, %d things'
          % (mapa, len(m['verts']), len(m['ldefs']), len(m['sdefs']), len(m['secs']), len(m['things'])))

    # nomes de texturas usados no mapa
    usadas = set()
    for sd in m['sdefs']:
        for k in ('top', 'bot', 'mid'):
            if sd[k] and sd[k] != '-': usadas.add(sd[k].upper())
    flats = set()
    for s in m['secs']:
        for k in ('ft', 'ct'):
            if s[k] and s[k] != '-': flats.add(s[k].upper())
    print('texturas usadas:', len(usadas), 'flats:', len(flats))

    texinfo = {}
    faltando = []
    for nm in sorted(usadas):
        info = salvar_textura(wad, texs, nm, pal, outdir)
        if info: texinfo[nm] = info
        else: faltando.append(nm)
    if faltando: print('texturas faltando:', faltando)
    flatinfo = {}
    for nm in sorted(flats):
        info = salvar_flat(wad, nm, pal, outdir)
        if info: flatinfo[nm] = info
    # ceu
    if 'SKY1' in wad.idx: salvar_flat(wad, 'SKY1', pal, outdir)
    salvar_lump_sprite(wad, 'SKY1', pal, outdir)

    # sprites das coisas: mapeia tipo -> prefixo de sprite
    tipo2spr = {
        1: 'PLAY', 2: 'PLAY', 3: 'PLAY', 4: 'PLAY',
        11: 'PLAY', 12: 'PLAY', 13: 'PLAY', 14: 'PLAY',
        2001: 'SHOT', 2002: 'MGUN', 2003: 'LAUN', 2004: 'PLAS', 2005: 'CSAW', 2006: 'BFUG',
        2007: 'CLIP', 2008: 'SHEL', 2009: 'ROCK', 2010: 'CELL',
        2011: 'STIM', 2012: 'MEDI', 2013: 'SOUL', 2014: 'BON1', 2015: 'BON2',
        2018: 'BON2', 2019: 'ARM1', 2020: 'ARM2', 2022: 'PINV', 2023: 'PSTR', 2024: 'PINS',
        2025: 'SUIT', 2026: 'PMAP', 2028: 'COLU', 2029: 'COLU', 2030: 'COLU',
        2031: 'COLU', 2032: 'COLU', 2033: 'COLU', 2034: 'COLU', 2035: 'BAR1',
        2036: 'BEXP', 2037: 'BEXP', 2038: 'COLU', 2039: 'COLU', 2040: 'COLU',
        2041: 'COLU', 2042: 'COLU', 2043: 'COLU', 2044: 'COLU', 2045: 'COLU',
        2046: 'COLU', 2047: 'COLU', 2048: 'AMMO', 2049: 'BROK', 8: 'BKEY', 6: 'BKEY',
        5: 'BKEY', 40: 'GOR1', 41: 'GOR1', 42: 'GOR1', 43: 'GOR1', 44: 'GOR1',
        45: 'GOR1', 46: 'GOR1', 47: 'GOR1', 48: 'GOR1', 49: 'GOR1',
        50: 'TRE1', 51: 'TRE1', 52: 'TRE1', 53: 'TRE1', 54: 'TRE1',
        55: 'TRE1', 56: 'TRE1', 57: 'TRE1', 58: 'TRE1', 59: 'TRE1',
        3001: 'TROO', 3002: 'SARG', 3003: 'BOSS', 3004: 'POSS', 3005: 'HEAD',
        3006: 'SKUL', 3007: 'SPOS', 3008: 'SPOS', 3009: 'SARG', 3010: 'TROO',
        15: 'PLAY', 24: 'BLUD', 27: 'POL3', 28: 'POL1', 29: 'POL2', 30: 'POL5',
        31: 'POL4', 32: 'POL6', 33: 'POL3', 34: 'CAND', 35: 'CAND', 36: 'CAND',
    }
    sprites = {}
    for t in sorted(set(th['tipo'] for th in m['things'])):
        pref = tipo2spr.get(t)
        if not pref: continue
        # sprites de coisas usam rotacao 1; armas (rotacao 0) nao entram aqui
        for sufixo in ('A1', 'A0'):
            nome = pref + sufixo
            if wad.acha(nome) is not None:
                sprites[pref] = salvar_lump_sprite(wad, nome, pal, outdir)
                break
    print('sprites extraidos:', len(sprites))

    # --- trigonometria pre-computada (4096 direcoes) ---
    import math
    NANG = 4096
    cosseno = [round(math.cos(i * 2 * math.pi / NANG), 6) for i in range(NANG)]
    seno = [round(math.sin(i * 2 * math.pi / NANG), 6) for i in range(NANG)]
    chaves = [str(i) for i in range(1024)]
    # prefixo de cada sprite
    for pref, info in sprites.items():
        if info: info['prefixo'] = pref

    # --- setor de cada coisa + prefixo de sprite ---
    for th in m['things']:
        th['sec'] = setor_do_ponto(th['x'], th['y'], m)
        pref = tipo2spr.get(th['tipo'])
        th['spr'] = pref if pref in sprites else ''
    inicio = next((th for th in m['things'] if th['tipo'] == 1), None)
    if inicio:
        print('inicio:', inicio['x'], inicio['y'], 'ang', inicio['ang'], 'setor', inicio['sec'],
              'spr', inicio['spr'])

    # --- arrays planos para o runtime NG (sem criacao dinamica de listas) ---
    def flatarr(key, src):
        return [x[key] for x in src]
    # cores de piso/teto por setor (a partir da cor media do flat)
    sfr, sfg, sfb, scr, scg, scb, sce = [], [], [], [], [], [], []
    for s in m['secs']:
        f = flatinfo.get(s['ft'].upper())
        c = flatinfo.get(s['ct'].upper())
        fc = f['cor'] if f else [40, 40, 40]
        cc = c['cor'] if c else [40, 40, 40]
        sfr.append(fc[0]); sfg.append(fc[1]); sfb.append(fc[2])
        scr.append(cc[0]); scg.append(cc[1]); scb.append(cc[2])
        sce.append(1 if s['ct'].upper() == 'F_SKY1' else 0)

    # --- grade espacial de linedefs (raycast/colisao) ---
    xs = [v[0] for v in m['verts']]; ys = [v[1] for v in m['verts']]
    xmin, xmax, ymin, ymax = min(xs), max(xs), min(ys), max(ys)
    cel = 128
    gx0 = (xmin // cel) * cel - cel
    gy0 = (ymin // cel) * cel - cel
    gnx = (xmax - gx0) // cel + 2
    gny = (ymax - gy0) // cel + 2
    celulas = [[] for _ in range(gnx * gny)]
    for li, ld in enumerate(m['ldefs']):
        a = m['verts'][ld['v1']]; b = m['verts'][ld['v2']]
        cx0 = int((min(a[0], b[0]) - gx0) // cel)
        cx1 = int((max(a[0], b[0]) - gx0) // cel)
        cy0 = int((min(a[1], b[1]) - gy0) // cel)
        cy1 = int((max(a[1], b[1]) - gy0) // cel)
        cx0 = max(0, min(gnx - 1, cx0)); cx1 = max(0, min(gnx - 1, cx1))
        cy0 = max(0, min(gny - 1, cy0)); cy1 = max(0, min(gny - 1, cy1))
        for cy in range(cy0, cy1 + 1):
            for cx in range(cx0, cx1 + 1):
                celulas[cy * gnx + cx].append(li)
    grade = dict(x0=gx0, y0=gy0, cel=cel, nx=gnx, ny=gny, celulas=celulas)

    # --- grade de setores (64 unidades) para o jogador ---
    scel = 64
    sx0 = (xmin // scel) * scel - scel
    sy0 = (ymin // scel) * scel - scel
    snx = (xmax - sx0) // scel + 2
    sny = (ymax - sy0) // scel + 2
    setgrid = []
    for j in range(sny):
        for i in range(snx):
            px = sx0 + i * scel + scel // 2
            py = sy0 + j * scel + scel // 2
            setgrid.append(setor_do_ponto(px, py, m))
    setores_grade = dict(x0=sx0, y0=sy0, cel=scel, nx=snx, ny=sny, celulas=setgrid)

    # HUD: barra de status, arma, fonte de digitos
    hud = {}
    b = render_patch(wad, 'STBAR', pal)
    if b:
        W, H, img = b
        salvar_png(os.path.join(outdir, 'hud', 'STBAR.png'), W, H, img)
        hud['barra'] = dict(nome='STBAR', w=W, h=H)
    for nm in ('PISGA0', 'PISGB0', 'PISGC0', 'PISGD0', 'PISFA0', 'SHTGA0', 'SHTFA0'):
        p = salvar_lump_sprite(wad, nm, pal, os.path.join(outdir, 'hud'))
        if p: hud[nm] = p
    # fonte STCFN (33..95) -> PNGs
    fonte = {}
    for c in range(33, 96):
        nm = 'STCFN%03d' % c
        p = salvar_lump_sprite(wad, nm, pal, os.path.join(outdir, 'hud'))
        if p: fonte[chr(c)] = p
    hud['fonte'] = fonte
    # titulo
    for nm in ('TITLEPIC', 'HELP2', 'CREDIT'):
        i = wad.acha(nm)
        if i is not None:
            p = render_patch(wad, nm, pal)
            if p:
                W, H, img = p
                salvar_png(os.path.join(outdir, 'hud', nm + '.png'), W, H, img)
                hud[nm] = dict(nome=nm, w=W, h=H)

    # texturas de arma / ceu: tambem exporta SKY1 como textura
    # mapa final
    out = dict(
        nome=mapa,
        verts=m['verts'],
        linedefs=[dict(v1=l['v1'], v2=l['v2'], flags=l['flags'], special=l['special'],
                       tag=l['tag'], right=l['right'], left=l['left']) for l in m['ldefs']],
        sidedefs=m['sdefs'],
        setores=m['secs'],
        things=m['things'],
        texturas=texinfo,
        flats=flatinfo,
        sprites=sprites,
        hud=hud,
        tipo2spr=tipo2spr,
        grade=grade,
        setores_grade=setores_grade,
        inicio=(dict(x=inicio['x'], y=inicio['y'], ang=inicio['ang'], sec=inicio['sec']) if inicio else None),
        bounds=dict(xmin=xmin, xmax=xmax, ymin=ymin, ymax=ymax),
        # listas planas para carregar texturas/sprites
        lista_texturas=sorted(texinfo.values(), key=lambda v: v['nome']),
        lista_flats=sorted(flatinfo.values(), key=lambda v: v['nome']),
        lista_sprites=sorted([v for v in sprites.values() if v], key=lambda v: v['nome']),
        # arrays planos do mapa
        vx=[v[0] for v in m['verts']], vy=[v[1] for v in m['verts']],
        l_v1=flatarr('v1', m['ldefs']), l_v2=flatarr('v2', m['ldefs']),
        l_flags=flatarr('flags', m['ldefs']), l_special=flatarr('special', m['ldefs']),
        l_tag=flatarr('tag', m['ldefs']), l_right=flatarr('right', m['ldefs']),
        l_left=flatarr('left', m['ldefs']),
        l_ax=[m['verts'][l['v1']][0] for l in m['ldefs']],
        l_ay=[m['verts'][l['v1']][1] for l in m['ldefs']],
        l_bx=[m['verts'][l['v2']][0] for l in m['ldefs']],
        l_by=[m['verts'][l['v2']][1] for l in m['ldefs']],
        l_dx=[m['verts'][l['v2']][0] - m['verts'][l['v1']][0] for l in m['ldefs']],
        l_dy=[m['verts'][l['v2']][1] - m['verts'][l['v1']][1] for l in m['ldefs']],
        l_len=[math.hypot(m['verts'][l['v2']][0] - m['verts'][l['v1']][0],
                          m['verts'][l['v2']][1] - m['verts'][l['v1']][1]) for l in m['ldefs']],
        sd_xo=flatarr('xo', m['sdefs']), sd_yo=flatarr('yo', m['sdefs']),
        sd_top=flatarr('top', m['sdefs']), sd_bot=flatarr('bot', m['sdefs']),
        sd_mid=flatarr('mid', m['sdefs']), sd_sec=flatarr('sec', m['sdefs']),
        s_fh=flatarr('fh', m['secs']), s_ch=flatarr('ch', m['secs']),
        s_ft=flatarr('ft', m['secs']), s_ct=flatarr('ct', m['secs']),
        s_light=flatarr('light', m['secs']), s_special=flatarr('special', m['secs']),
        s_tag=flatarr('tag', m['secs']),
        s_fr=sfr, s_fg=sfg, s_fb=sfb, s_cr=scr, s_cg=scg, s_cb=scb, s_ceu=sce,
        n_x=[n[0] for n in m['nodes']], n_y=[n[1] for n in m['nodes']],
        n_dx=[n[2] for n in m['nodes']], n_dy=[n[3] for n in m['nodes']],
        n_c0=[n[4] for n in m['nodes']], n_c1=[n[5] for n in m['nodes']],
        ss_n=[s[0] for s in m['ssect']], ss_first=[s[1] for s in m['ssect']],
        seg_line=[s[3] for s in m['segs']], seg_side=[s[4] for s in m['segs']],
        grade_celulas=grade['celulas'],
        setgrid_celulas=setores_grade['celulas'],
        cosseno=cosseno, seno=seno, chaves=chaves,
        ordem_coisas=list(range(len(m['things']))),
        prof0=[0.0] * 512,
    )
    os.makedirs(outdir, exist_ok=True)
    json.dump(out, open(os.path.join(outdir, 'mapa.json'), 'w'), separators=(',', ':'))
    print('ok ->', os.path.join(outdir, 'mapa.json'))

if __name__ == '__main__':
    main()
