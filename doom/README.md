# DOOM 1993 em NG

Port do DOOM (shareware, `DOOM1.WAD`, mapa E1M1) escrito na linguagem NG,
usando NG-Graphics para renderizar. O jogo roda direto na sua linguagem: o
motor (BSP, raycast por coluna, texturas, sprites, HUD, portas, tiro) é todo
NG; só a conversão dos dados binários do WAD é feita offline em Python.

## Requisitos

- O interpretador `ng` (`bin/ng`) acessível.
- `DOOM1.WAD` (shareware) em `doom/doom1.wad`.
- Os assets já gerados em `doom/assets/` (veja "Regenerar assets" abaixo).

## Rodar

A partir da raiz do repositório:

```sh
./ng executar doom/doom.ng
```

Com backend de terminal (sem janela):

```sh
NG_NEXUS_BACKEND=terminal ./ng executar doom/doom.ng
```

Modo headless (CI / captura de quadro):

```sh
NG_NEXUS_BACKEND=null NG_NEXUS_MAX_QUADROS=40 ./ng executar doom/doom.ng
```

Em Android o `/storage/emulated` é `noexec`; copie o binário para um caminho
executável antes, por exemplo:

```sh
cp bin/ng /data/data/com.termux/files/usr/tmp/ng && chmod +x /data/data/com.termux/files/usr/tmp/ng
```

## Controles

| Tecla           | Ação                |
|-----------------|---------------------|
| W / Cima        | andar para frente   |
| S / Baixo       | andar para trás     |
| A / D           | deslocar (strafe)   |
| Esquerda/Direita| girar               |
| F / Espaço      | atirar              |
| Shift           | correr              |
| E               | usar (abrir porta)  |
| Q / Esc         | sair                |

## Variáveis de ambiente (úteis para teste)

- `NG_DOOM_ANG=<graus>`: ângulo inicial.
- `NG_DOOM_X=<x>` / `NG_DOOM_Y=<y>`: posição inicial.
- `NG_DOOM_NOSP=1`: não desenha sprites (mede só paredes/piso/teto).
- `NG_DOOM_DEBUG=1`: informações de depuração no console.
- `NG_DOOM_CAPTURA=<arquivo.png>`: salva um quadro PNG.
- `NG_NEXUS_MAX_QUADROS=<n>`: encerra depois de n quadros.

## Regenerar assets

O WAD original fica em `doom/doom1.wad`. Para reconstruir `doom/assets/`:

```sh
python3 doom/ferramentas/wad_extrair.py
```

O script lê o WAD, extrai paleta, texturas, flats, sprites, HUD e o mapa
E1M1 (setores, linedefs, segs, nós BSP, subsectors, grades de colisão e
tabelas de seno/cosseno), gravando tudo em JSON/PNG que o motor NG consome.

## Estrutura

```
doom/
  doom.ng                 motor/jogo em NG
  doom1.wad               IWAD shareware (não versionado)
  ferramentas/wad_extrair.py
  assets/
    mapa.json             mapa, BSP, grades, tabelas
    texturas/*.png        paredes
    flats/*.png           piso/teto
    sprites/*.png         monstros/itens
    hud/                  barra de status, arma, fonte
```

## Limitações conhecidas

- Só o mapa E1M1.
- Inimigos são estáticos (sem IA de combate); itens também não são coletados.
- Sem áudio.
- Sem `sin/cos/atan` nativos do NG: o motor usa tabelas pré-computadas.
- Render interno em 64x34, ampliado 5x pela câmera; alvo de 30 FPS.
