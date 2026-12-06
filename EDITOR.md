# 🎬 Editor 3D da NG

> Editor de cenas 3D escrito **na própria linguagem NG**, usando o motor
> gráfico **Nexus Core** (`@graphics`).
>
> **Versão:** NG **4.1** · Editor **4.1** · Nexus Core **4.1**.
>
> Arquivos: [`editor.ng`](editor.ng) (versão principal) e
> [`editor_com_grade.ng`](editor_com_grade.ng) (variante com grade comentada).
>
> Atalhos em resumo: [`ATALHOS_EDITOR.md`](ATALHOS_EDITOR.md).

---

## 📑 Sumário

1. [O que é o editor](#1-o-que-é-o-editor)
2. [Requisitos e execução](#2-requisitos-e-execução)
3. [Visão geral da interface](#3-visão-geral-da-interface)
4. [Câmera e navegação](#4-câmera-e-navegação)
5. [Seleção de objetos](#5-seleção-de-objetos)
6. [Criação de objetos e luzes](#6-criação-de-objetos-e-luzes)
7. [Transformações (G / R / S e gizmo)](#7-transformações-g--r--s-e-gizmo)
8. [Modo de edição de malha](#8-modo-de-edição-de-malha)
9. [Modificadores e menu de contexto](#9-modificadores-e-menu-de-contexto)
10. [Iluminação, ambiente e sombras](#10-iluminação-ambiente-e-sombras)
11. [Física simples](#11-física-simples)
12. [Animação por keyframes](#12-animação-por-keyframes)
13. [Salvar, carregar, desfazer e refazer](#13-salvar-carregar-desfazer-e-refazer)
14. [Referência completa de atalhos](#14-referência-completa-de-atalhos)
15. [Formato do arquivo de cena](#15-formato-do-arquivo-de-cena)
16. [Arquitetura e extensão](#16-arquitetura-e-extensão)
17. [Limitações conhecidas](#17-limitações-conhecidas)

---

## 1. O que é o editor

O **Editor 3D da NG** é um aplicativo de cenas 3D completo o suficiente para
modelar, iluminar, animar e salvar cenas simples, servindo também como
demonstração real da API `Graphics.*` do Nexus Core.

Ele oferece:

- viewport 3D com câmera orbital, grade e chão;
- outliner (lista de objetos) e inspector (propriedades);
- criação de cubo, esfera, cilindro, plano, retângulo e três tipos de luz
  (ponto, sol e spot);
- transformação por mouse (mover/girar/escalar) com gizmo de eixos;
- **modo de edição de malha** com vértices, arestas e faces, incluindo
  extrusão, chanfro, loop cut e bridge de loops;
- modificadores rápidos (espelho nos eixos X/Y/Z, array em X, reset);
- iluminação global (sol + ambiente), sombras configuráveis e luzes locais;
- física simples com gravidade e restituição;
- animação por keyframes com linha do tempo, play/pause e loop;
- desfazer/refazer (histórico de cena);
- salvamento e carregamento em `cena.json`.

O editor é implementado em NG puro (`editor.ng`), sem código C específico: ele
consome o módulo nativo `@graphics` exatamente como qualquer programa NG.

---

## 2. Requisitos e execução

### 2.1 Compilar o engine

```bash
make
```

O binário é gerado em `bin/ng`. Consulte o [README](README.md#2-como-compilar-no-termux--linux)
para Termux/Android, Linux e Windows.

### 2.2 Executar o editor

```bash
./bin/ng executar editor.ng
```

ou, como o CLI aceita execução direta:

```bash
./bin/ng editor.ng
```

A variante com grade explícita pode ser aberta do mesmo modo:

```bash
./bin/ng editor_com_grade.ng
```

### 2.3 Janela e backend

- Resolução inicial: **1280×720**, título `NG Editor 3D`.
- O editor tenta usar o backend **X11** quando `DISPLAY` está definido;
  caso contrário usa o backend automático do motor (incluindo fallback
  headless/terminal quando disponível).
- O renderizador é escolhido com `"auto"` (CPU por software ou GPU
  Vulkan/OpenGL quando compilada e disponível).

---

## 3. Visão geral da interface

```
┌──────────────────────────────────────────────────────────────────────┐
│ NG EDITOR 3D      [MOVER] [ROTAR] [ESCALAR]        modo modal        │
├──────────────┬───────────────────────────────────┬───────────────────┤
│              │                                   │  ESCOLAR          │
│  INSPECTOR   │            VIEWPORT 3D            │  [botões]         │
│  (esquerda)  │      grade + chão + objetos        │  OBJETOS          │
│              │                                   │  0: cubo          │
│  ILUMINAÇÃO  │                                   │  1: esfera        │
│              │                                   │  2: luz           │
├──────────────┴───────────────────────────────────┴───────────────────┤
│ [Play] [+ Keyframe] [Remover] [Loop]   Quadro 0 / 150   30 fps       │
│ 0s        1s        2s        3s        4s        5s                 │
└──────────────────────────────────────────────────────────────────────┘
```

| Região | Conteúdo |
|---|---|
| **Barra superior** | Título `NG EDITOR 3D`, botões de modo (`MOVER/G`, `ROTAR/R`, `ESCALAR/S`) e aviso do modo modal ativo |
| **Inspector (esquerda)** | Objeto selecionado (tipo, posição, rotação, escala), dados da luz e parâmetros globais de iluminação/sombra |
| **Viewport (centro)** | Cena 3D, mira do mouse, cursor 3D no chão, gizmo e overlays do modo edição |
| **Painel direito** | Botões de ação organizados por contexto e lista de objetos (`OBJETOS`) |
| **Timeline (rodapé)** | Play/pause, keyframes, loop, quadro atual e trilho de 0 a 5 s |

- A interface é **responsiva**: largura de painéis, altura da timeline e passo
  dos botões se ajustam ao tamanho da janela.
- A lista de objetos é clicável; clicar com o botão direito nela também abre o
  menu de contexto.
- Quando um modo modal está ativo (`MOVER`, `ROTAR`, `ESCALAR`, `EXTRUDAR`,
  `CHANFRO`), a barra superior mostra a instrução de confirmação/cancelamento.

---

## 4. Câmera e navegação

A câmera é orbital em torno de um alvo, com distância, ângulo vertical,
ângulo horizontal e FOV.

| Ação | Como fazer |
|---|---|
| Orbitar | **botão do meio** arrastando, ou **Alt + botão esquerdo** arrastando |
| Pan (deslocar o alvo) | **Shift + botão do meio** arrastando |
| Zoom | **roda do mouse** ou teclas **+** / **-** |
| Enquadrar seleção | **F** ou **.** |
| Vista frontal | **1** |
| Vista lateral (direita) | **3** |
| Vista superior | **7** |
| Vista traseira | **Ctrl + 1** |
| Vista lateral esquerda | **Ctrl + 3** |
| Vista inferior | **Ctrl + 7** |

Limites aplicados pelo editor:

- distância da câmera entre **1.0** e **200.0**;
- ângulo vertical entre **-89°** e **+89°** (evita “virar” o horizonte);
- zoom da roda altera a distância em passos de `0.4`.

O alvo da câmera fica em torno da origem; o pan move o alvo no plano da câmera.

---

## 5. Seleção de objetos

| Ação | Como fazer |
|---|---|
| Selecionar objeto no viewport | **clique esquerdo** sobre o objeto |
| Selecionar pelo outliner | **clique esquerdo** na linha da lista `OBJETOS` |
| Selecionar próximo/anterior | **E** / **Q** (fora do modo edição) |
| Somar/remover da seleção (modo edição) | **Shift + clique** |
| Desselecionar | clique no vazio do chão |
| Abrir menu de contexto | **botão direito** sobre o objeto ou na lista |

O editor projeta o raio do mouse no plano do chão (`Y = 0`) para escolher
objetos; objetos que não estão sob o raio não são selecionados. O objeto
selecionado fica destacado na lista e no gizmo.

O inspector mostra, para o objeto selecionado:

- **tipo** (`cubo`, `esfera`, `cilindro`, `plano`, `retangulo`, `luz`);
- **posição** `x, y, z`;
- **rotação** `rx, ry, rz` (graus);
- **escala** `sx, sy, sz`;
- para luzes: `luz_tipo`, `intensidade`, `cor`, `raio` e `abertura`.

Quando nada está selecionado, o inspector mostra o total de objetos da cena.

---

## 6. Criação de objetos e luzes

### 6.1 Menu rápido de adição (Ctrl+K)

Pressione **Ctrl+K** e use:

- **1** a **8** para criar diretamente;
- **setas ↑/↓** + **Enter** para escolher no menu;
- **Esc** para cancelar.

| Tecla | Item criado |
|---|---|
| `1` | Cubo |
| `2` | Esfera |
| `3` | Cilindro |
| `4` | Plano |
| `5` | Retângulo |
| `6` | Luz de ponto |
| `7` | Luz do sol |
| `8` | Luz spot |

### 6.2 Botões do painel direito

- **Criar Cubo**
- **Criar Esfera**
- **Criar Luz Ponto**
- **Criar Luz Sol**
- **Criar Luz Spot**

Os objetos novos entram na origem (ou levemente deslocados no X, no caso das
luzes) e já ficam selecionados.

### 6.3 Menu clássico (Ctrl+A)

O menu modal legado oferece criação de cubo, esfera, cilindro, plano, lâmpada
ponto, sol, spot, entrada no modo edição e ações informativas. Navegue com
**↑/↓**, confirme com **Enter** e feche com **Esc**.

Os tipos `plano` e `retangulo` usam malhas de plano; `retangulo` é mais largo
em X. Cubos, esferas, cilindros e planos são editáveis no modo de edição de
malha (faces/arestas/vértices).

---

## 7. Transformações (G / R / S e gizmo)

### 7.1 Modo modal por teclado

| Tecla | Modo | Como interagir |
|---|---|---|
| **G** | Mover | o objeto acompanha a projeção do mouse no chão |
| **R** | Girar | o mouse na horizontal gira em torno de Y |
| **S** | Escalar | a distância do mouse ao centro define o fator uniforme |

Regras dos modos modais:

- a transformação começa a partir do estado atual do objeto;
- **Enter** ou **clique esquerdo** confirma;
- **Esc** cancela e restaura o estado original;
- o histórico é salvo no início; cancelar remove a entrada de histórico.

### 7.2 Gizmo de eixos e alças

Com um objeto selecionado, o viewport desenha três eixos coloridos:

| Eixo | Cor |
|---|---|
| X | vermelho |
| Y | verde |
| Z | azul |

Clique e arraste uma alça para transformar **somente naquele eixo**:

- com `MOVER` (G): desloca na direção do eixo;
- com `ROTAR` (R): gira em torno do eixo;
- com `ESCALAR` (S): escala naquele eixo.

O botão esquerdo do mouse precisa permanecer pressionado durante o arrasto.
A alça sob o cursor é detectada por proximidade (tolerância de 9 px).

### 7.3 Ajustes rápidos pelo teclado

| Tecla | Ação |
|---|---|
| **setas** | move no plano do chão, relativo à câmera |
| **PgUp / PgDn** | sobe/desce `0.1` em Y |
| **Home** | zera rotação (`rx = ry = rz = 0`) |
| **End** | zera escala (`sx = sy = sz = 1`) |
| **Shift + D** | duplica o objeto selecionado |
| **X** ou **Backspace** | remove o objeto selecionado |

---

## 8. Modo de edição de malha

Entre e saia do modo de edição com **Tab**, **Ctrl+M**, **tecla 5** (sem Ctrl)
ou o botão **Modo Edicao**.

O modo edição funciona com **cubo, plano, retângulo e cilindro**. Cada objeto
editável guarda uma malha local própria:

```text
O.em = { v: [x,y,z,...], f: [[i0,i1,i2,...], ...] }
```

em espaço local, com faces em sentido anti-horário (CCW) vistas de fora.

### 8.1 Submodos de seleção

| Ação | Como fazer |
|---|---|
| Selecionar faces | botão **Selecionar Face** ou **V** até o modo face |
| Selecionar vértices | botão **Selecionar Vertice** ou **V** |
| Selecionar arestas | botão **Selecionar Aresta** ou **V** |
| Ciclar vértice → aresta → face | **V** |
| Somar/remover | **Shift + clique** |

O submodo ativo aparece destacado nos botões (face em laranja, vértice/aresta
em roxo). Clicar numa face/vértice/aresta no viewport seleciona o elemento.

### 8.2 Extrudar (E)

1. Selecione uma ou mais **faces**.
2. Pressione **E** (ou o botão **Extrudar**).
3. Mova o mouse ao longo da normal da face.
4. **Enter** ou **clique** confirma; **Esc** cancela.

A extrusão cria novas faces laterais e desloca o topo da seleção.

### 8.3 Chanfro (Ctrl+B)

1. Selecione as **faces** cuja borda será chanfrada.
2. Pressione **Ctrl+B** (ou o botão **Chanfro**).
3. Mova o mouse na **horizontal** para controlar a largura.
4. **Enter** ou **clique** confirma; **Esc** cancela.

### 8.4 Loop cut (Ctrl+R, Ctrl+Z ou Ctrl+R do mouse)

1. Pressione **Ctrl+R** (ou **Ctrl+Z**, ou o botão **Loop Cut**).
2. Passe o mouse sobre uma **aresta** para ver a prévia.
3. Use a **roda do mouse** ou **↑/↓** para alterar o número de cortes.
4. **Clique** confirma; **Esc** ou **botão direito** cancela.

O loop cut atua em malhas de cubo com cortes e desenha o anel de cortes em
amarelo durante a prévia.

### 8.5 Bridge Loops

1. Selecione **2 faces** ou **2 loops de aresta de borda aberta**.
2. Use o botão **Bridge Loops** (ou o item do menu de contexto).
3. O editor liga os dois conjuntos com novas faces.

Em caso de seleção incompatível, uma mensagem explica o que falta.

### 8.6 Observações do modo edição

- As operações salvam o histórico antes de aplicar; cancelar restaura o estado.
- A malha editada é gravada no campo `em` de `cena.json`; ao carregar, ela é
  reconstruída e exibida.
- Fora do modo edição, as teclas `E`, `Q`, `Ctrl+B` etc. mantêm o
  comportamento de seleção/cópia descrito na tabela geral.

---

## 9. Modificadores e menu de contexto

### 9.1 Menu de modificadores (Ctrl+J)

Abre na posição do mouse (setas + Enter ou clique; Esc fecha). Itens:

| Item | Efeito |
|---|---|
| **Espelhar X** | inverte a escala em X (`sx = -sx`) |
| **Espelhar Y** | inverte a escala em Y (`sy = -sy`) |
| **Espelhar Z** | inverte a escala em Z (`sz = -sz`) |
| **Array X (3 cópias)** | duplica o objeto 2 vezes ao longo de X, totalizando 3 |
| **Extrudar** | disponível no modo edição |
| **Chanfro** | disponível no modo edição |
| **Loop cut** | disponível no modo edição |
| **Bridge Loops** | disponível no modo edição |
| **Resetar transformação** | zera rotação e escala (com histórico) |

### 9.2 Menu de contexto (botão direito)

Abre sobre o objeto (ou sobre a lista de objetos):

| Item | Atalho equivalente |
|---|---|
| Mover | G |
| Girar | R |
| Escalar | S |
| Duplicar | Shift+D |
| Copiar | Ctrl+B |
| Colar | Ctrl+N |
| Deletar | X |
| Enquadrar | F |
| Loop cut | Ctrl+R (modo edição) |
| Extrudar | E (modo edição) |
| Chanfro | Ctrl+B (modo edição) |
| Bridge Loops | botão (modo edição) |
| **Modificadores ▸** | submenu com espelhos, array, reset e operações de edição |

O submenu **Modificadores** abre ao lado do menu principal e usa a mesma
navegação por mouse/teclado.

---

## 10. Iluminação, ambiente e sombras

O editor mantém uma iluminação global e luzes locais:

- **Sol (direcional)**: direção `(-0.4, -1.0, -0.3)`, cor `#ffffff`,
  intensidade `2.5`;
- **Ambiente**: cor `#404040`, intensidade `0.6`;
- **Sombras**: ativas por padrão, resolução `512`.

### 10.1 Controles globais

| Tecla | Ação |
|---|---|
| **Shift + Z** | liga/desliga as sombras (`Graphics.Sombra3D`) |
| **P** | liga/desliga a física |

Os valores globais aparecem no inspector em `ILUMINACAO`.

### 10.2 Luzes locais

Cada luz criada tem tipo (`ponto`, `sol`, `spot`), posição, rotação, escala,
intensidade, cor, raio (alcance) e abertura (cone do spot).

Com uma luz selecionada:

| Tecla / botão | Ação |
|---|---|
| **I** | intensidade `+0.1` |
| **Shift + I** | intensidade `-0.1` (mínimo 0) |
| **C** | cicla a cor: branco → âmbar → azul → verde → branco |
| **[** / **]** | raio `-0.5` / `+0.5` |
| **;** / **'** | abertura `-5°` / `+5°` |

O painel direito também oferece botões equivalentes:
`Luz: Intensidade +`, `Luz: Intensidade -`, `Luz: Trocar Cor`,
`Luz: Raio +`, `Luz: Raio -`, `Luz: Abertura +`, `Luz: Abertura -`.

O motor suporta até **16 luzes locais** simultâneas; as luzes do editor são
enviadas a cada quadro (`Graphics.LuzesLimpar3D` + `LuzPonto3D`/`LuzSpot3D`).

---

## 11. Física simples

Pressione **P** para ativar/desativar. Quando ativa, a cada quadro:

```text
vy += -9.81 * dt
pos += velocidade * dt
```

- a gravidade é `-9.81`;
- a restituição (quique) é `0.3`;
- o objeto colide com o plano `Y = 0` (ou `Y = 0.001` para plano/retângulo);
- ao encostar no chão, `vy` inverte com a restituição, e `vx`/`vz` são
  amortecidos em 10%;
- velocidades verticais menores que `0.05` são zeradas.

As luzes não participam da física. As velocidades (`vx`, `vy`, `vz`) não são
gravadas em `cena.json`.

---

## 12. Animação por keyframes

Cada objeto guarda `O.keyframes`, uma lista de poses com tempo:

```text
{ tempo, x, y, z, rx, ry, rz, escala, sx, sy, sz }
```

A interpolação entre keyframes vizinhos é **linear** (Lerp). Antes do primeiro
e depois do último keyframe, a pose é mantida constante.

### 12.1 Controles

| Controle | Ação |
|---|---|
| **Espaço** | Play/Pause |
| **K** | adiciona keyframe na pose atual e no tempo atual (sobrescreve o mesmo tempo) |
| **J** | remove o keyframe do tempo atual |
| **L** | liga/desliga o loop |

Na timeline (rodapé):

- botão **Play (Espaço)** / **Pause (Espaço)**;
- botão **+ Keyframe (K)**;
- botão **Remover (J)**;
- botão **Loop on/off (L)**;
- **arraste/clique** no trilho para mover o cursor de tempo (*scrub*).

### 12.2 Parâmetros

| Parâmetro | Valor |
|---|---|
| Duração | 5.0 s |
| FPS de animação | 30 |
| Loop | ligado por padrão |
| Quadros exibidos | `FrameDe(tempo)`, arredondado para baixo no FPS |

Ao final sem loop, a animação para no último quadro. O tempo é avançado pelo
relógio do motor (`Graphics.Tempo`), com passo máximo de 0,25 s para evitar
saltos.

---

## 13. Salvar, carregar, desfazer e refazer

| Atalho / botão | Ação |
|---|---|
| **Ctrl+S** / botão **Salvar** | grava a cena em `cena.json` |
| **Ctrl+O** / botão **Carregar** | lê `cena.json` e reconstrói a cena |
| **Ctrl+X** | desfazer |
| **Ctrl+C** | refazer |
| **Ctrl+B** | copiar objeto (fora do modo edição) |
| **Ctrl+N** | colar objeto |

- O histórico guarda snapshots da cena em JSON (lista de desfazer e de
  refazer). Qualquer ação destrutiva/transformadora salva antes.
- Carregar uma cena limpa as malhas de edição antigas e reinicializa a
  seleção.
- O arquivo é salvo no diretório de trabalho atual, sempre com o nome
  `cena.json`.
- Uma mensagem no viewport confirma o salvamento/carregamento ou informa erro.

---

## 14. Referência completa de atalhos

### 14.1 Teclado

| Tecla | Ação |
|---|---|
| **Tab** | entra/sai do modo edição |
| **Ctrl+M** | entra/sai do modo edição |
| **5** (sem Ctrl) | entra/sai do modo edição |
| **Ctrl+A** | abre o menu clássico |
| **A** | seleciona todos / alterna seleção de todos |
| **Ctrl+K** | menu rápido de adição (1–8) |
| **Ctrl+J** | menu de modificadores |
| **Ctrl+S** | salvar cena |
| **Ctrl+O** | carregar cena |
| **Ctrl+X** | desfazer |
| **Ctrl+C** | refazer |
| **Ctrl+B** | copiar (fora da edição) / chanfro (na edição) |
| **Ctrl+N** | colar |
| **Ctrl+R** | loop cut |
| **Ctrl+Z** | loop cut (na edição) |
| **G / R / S** | mover / girar / escalar |
| **E** | extrudar (edição) / próximo objeto |
| **Q** | objeto anterior |
| **V** | cicla vértice / aresta / face (edição) |
| **X** | deletar |
| **Backspace** | deletar |
| **Shift+D** | duplicar |
| **F** ou **.** | enquadrar seleção |
| **↑ / ↓ / ← / →** | mover no chão (ou ajustar loop cut) |
| **PgUp / PgDn** | subir/descer |
| **Home** | zerar rotação |
| **End** | zerar escala |
| **1 / 3 / 7** | vistas frontal / lateral / superior |
| **Ctrl+1 / Ctrl+3 / Ctrl+7** | vistas traseira / esquerda / inferior |
| **+ / -** | zoom |
| **Espaço** | play/pause |
| **K** | adicionar keyframe |
| **J** | remover keyframe |
| **L** | ligar/desligar loop |
| **I** | intensidade da luz `+0.1` |
| **Shift+I** | intensidade da luz `-0.1` |
| **C** | ciclar cor da luz |
| **[ / ]** | raio da luz |
| **; / '** | abertura do spot |
| **Shift+Z** | ligar/desligar sombras |
| **P** | ligar/desligar física |
| **Esc** | cancela modal/menus; fecha o editor se nada estiver aberto |
| **Enter** | confirma modal/menu |

### 14.2 Mouse

| Entrada | Ação |
|---|---|
| **botão esquerdo** | selecionar, confirmar modal, arrastar alças, clicar em UI/timeline |
| **Shift + botão esquerdo** | somar/remover da seleção no modo edição |
| **botão do meio** | orbitar a câmera |
| **Shift + botão do meio** | pan da câmera |
| **Alt + botão esquerdo** | orbitar a câmera |
| **botão direito** | abrir menu de contexto (objeto/lista) |
| **roda** | zoom ou ajuste do loop cut |

---

## 15. Formato do arquivo de cena

`cena.json` é uma lista de objetos. Exemplo simplificado:

```json
[
  {
    "tipo": "cubo",
    "x": -1.2,
    "y": 0.5,
    "z": 0,
    "rx": 0,
    "ry": 0,
    "rz": 0,
    "escala": 1,
    "sx": 1,
    "sy": 1,
    "sz": 1,
    "cortes": 0,
    "em": { "v": [0,0,0, 1,0,0, ...], "f": [[0,1,2,3], ...] },
    "keyframes": [
      { "tempo": 0, "x": -1.2, "y": 0.5, "z": 0, "rx": 0, "ry": 0, "rz": 0,
        "escala": 1, "sx": 1, "sy": 1, "sz": 1 }
    ]
  },
  {
    "tipo": "luz",
    "luz_tipo": "sol",
    "x": 2,
    "y": 2,
    "z": 0,
    "rx": 0, "ry": 0, "rz": 0,
    "escala": 0.2, "sx": 0.2, "sy": 0.2, "sz": 0.2,
    "intensidade": 1,
    "cor": "#ffffff",
    "raio": 8,
    "abertura": 45
  }
]
```

Campos opcionais ausentes são preenchidos com padrões ao carregar. O campo
`em` só existe para objetos com malha editada; `keyframes` só existe quando há
animação. O carregamento reconhece `cubo`, `esfera`, `cilindro`, `plano`,
`retangulo` e `luz`.

---

## 16. Arquitetura e extensão

O editor é um único programa NG com seções bem separadas:

| Bloco | Responsabilidade |
|---|---|
| Estado global | cena, câmera, seleção, transformação, histórico, UI |
| Câmera e projeção | `AtualizarCamera`, `BaseCamera`, `TelaDe`, `RaioMouse` |
| Seleção e picking | `ProjetarMouseNoChao`, `SelecionarNoPonto`, `ObjetoSobRaio` |
| Gizmo e alças | `DesenharGizmo`, `AlcaSobCursor`, `IniciarAlca`, `AtualizarAlca` |
| Modais | `ComecarModal`, `AtualizarModal`, `CancelarModal` |
| Malha / modo edição | `Em*` (extrusão, chanfro, loop cut, bridge, reconstrução) |
| Iluminação | `SincronizarMundo`, `SincronizarLuzes`, `NovaLuz`, `AjustarLuz` |
| Física | `FisicaPasso` |
| Animação | `AdicionarKeyframe`, `AmostrarAnimacao`, `AtualizarAnimacao` |
| UI | `AtualizarLayout`, `Desenhar*`, `ConstruirBotoes`, `ExecutarBotao` |
| Persistência | `SalvarCena`, `CarregarCena` |
| Histórico | `SalvarHistorico`, `Desfazer`, `Refazer` |
| Loop principal | leitura de input, atualização, render 3D + UI, `Graphics.Atualizar()` |

Para criar uma nova ferramenta, o padrão é:

1. adicionar um botão em `ConstruirBotoes` e tratá-lo em `ExecutarBotao`;
2. adicionar o item no menu de contexto/modificadores, se aplicável;
3. criar a função de ação usando `SalvarHistorico()` antes de mutar a cena;
4. desenhar overlay no viewport, se a ferramenta precisar de prévia;
5. documentar o atalho e atualizar `ATALHOS_EDITOR.md`.

O editor também documenta, na prática, as APIs novas do Nexus Core 4.1:
`Graphics.LuzSol3D`, `Graphics.Ambiente3D` com intensidade,
`Graphics.Sombra3D`, `Graphics.Gizmo3D`, `Graphics.LuzPonto3D`,
`Graphics.LuzSpot3D`, `Graphics.LuzesLimpar3D`, `Graphics.EstadoSalvar` /
`EstadoRestaurar`, `Graphics.Roda` e `Graphics.Mouse().botao_meio`.

---

## 17. Limitações conhecidas

- A física é **pontual e simplificada**: não há colisão entre objetos nem
  formas compostas; apenas o plano do chão.
- Não há seleção múltipla de objetos no viewport (apenas no modo edição de
  malha com Shift).
- O loop cut foi pensado para malhas de cubo (`cortes`); operações em malhas
  muito complexas podem ser recusadas com mensagem.
- O modo edição cobre cubo, plano, retângulo e cilindro; esferas não são
  editáveis por vértice/aresta/face.
- O espelhamento altera a escala com sinal negativo; o resultado visual é
  correto, mas a escala exibida fica negativa.
- O arquivo de cena é sempre `cena.json` no diretório atual.
- O undo/redo guarda snapshots completos da cena em JSON; cenas muito grandes
  consomem mais memória.

---

*Documentação do editor da **NG 4.1** — fonte: `editor.ng`,
`editor_com_grade.ng`, `include/ng_nexus.h` e `src/ng_graphics_module.c`.*
