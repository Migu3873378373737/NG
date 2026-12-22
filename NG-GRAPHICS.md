# NG-Graphics / Nexus Core

> Motor gráfico nativo para a linguagem **NG**, exposto ao programador como a biblioteca **`@graphics`** (NG-Graphics).
>
> Integração via Via 3 do Dynamic V — subsistema especializado, sem substituir Core 0 / Core 1.
>
> **Versão:** NG **4.3** · Nexus Core **4.3** (`NG_NEXUS_VERSAO`).

<p align="center">
  <img src="docs/assets/nexus-core.png" alt="Nexus Core — By grupo kaliax. Linguagem de Programação NG, motor gráfico." width="260">
</p>

<p align="center"><em>Marca oficial do Nexus Core (`202490_edit.jpg` → `docs/assets/nexus-core.png`).</em></p>

---

## 1. Estado atual (verificado)

| Item | Estado |
|---|---|
| Arquitetura | Integrada (Via 3) |
| API NG | **84 funções nativas** `Graphics.*` (2D + 3D + GPU + imagem) |
| Renderização 2D | **Implementada** (software renderer, blend src-over) |
| Renderização 3D | **Implementada** (rasterizador CPU + rasterização 3D na GPU com shaders em OpenGL ES/Vulkan; fallback CPU honesto) |
| GPU | **Vulkan/OpenGL ES** offscreen (loader/EGL via dlopen) e **Direct3D 10** (loader via `LoadLibraryA`); rasterização 3D na GPU (VBO, shaders, cor+depth, readback); fallback CPU honesto |
| Imagens | Leitura/escrita PPM, BMP, TGA e PNG (JPEG não é lido; converta) |
| Backends | `null`, `x11`, `win32`, `terminal` + fallback headless |
| Testes | `make test-graphics`, `make test-graphics-3d`, `make test-cobrinha` |
| Builds | Nativo Termux/Linux ARM64 ✅, Cross ARM64 ✅, Cross ARM32 ✅, Windows x64 ✅, Android ARM64 ✅ |
| Runtime com janela | X11 (Linux/Termux) e Win32; fallback headless |
| Runtime headless | Backend `null` (sempre presente) |

> Esta versão documenta o estado **real** do código: 2D, 3D, GPU opcional,
> backend de terminal e carregamento de imagens já estão implementados. As
> seções marcadas como "planejamento" em versões anteriores foram atualizadas.

---

## 2. Diagnóstico da arquitetura NG antes da integração

### 2.1 Componentes relevantes (preservados — nada foi removido)

| Componente | Papel | Arquivo |
|---|---|---|
| Runtime principal | Interpretação/execução (via 3 = Core 0) | `src/interpreter.c`, `src/runtime.c`, `src/value.c` |
| Otimização / IR / bytecode | Core 1 + L2 | `src/ng_l2.c`, `src/ng_ir.c`, `src/ng_jit.c`, `src/ng_n3cache.c` |
| Dynamic V status | Relatório das 3 vias | `src/ng_dynamicv.c` |
| Módulos nativos | Registry + loader | `src/ng_native_module.c`, `include/ng_native_module.h` |
| Importação | `Importar @modulo` → nativo ou `libs/<n>/index.ng` | `src/module.c` |
| Erros | Tabela oficial (códigos `NG-xxx`) | `include/ng_error.h` |
| Compatibilidade Windows | pthread/timing/mmap | `compat/windows/*.h` |
| Makefiles | `Makefile` (nativo), `Makefile.cross`, `Makefile.windows` | |

Pontos de integração descobertos na investigação:

- O loader de módulos procura o nome limpo (`@` removido) no registry global
  (`ng_native_module_load` em `src/ng_native_module.c`).
- A assinatura de nativas é `NGValue (*)(NGInterpreter*, NGValue*, size_t)`
  (ver `ng_val_native_func` em `include/ng_value.h`).
- A sintaxe NG não tem literais de objeto/tabela; campos são
  `Nome.campo = v` (TABLE_SET) e `Nome.campo` (TABLE_GET) — portanto a API
  gráfica usa objetos nativos registrados via `ng_table_set` (mesmo padrão do
  `@qr`, `@json`).
- `NG_ERROR` oficial usa `ng_error_print(code, title, file, line, col, desc, suggestion)`.

### 2.2 Design da Via 3 (Nexus Core)

Três vias, cada uma com papel definido:

1. **Core 0** — executa o programa NG (thread do interpretador).
2. **Core 1** — otimiza (Lua worker opcional, C11, L2 barramento).
3. **Via 3 / Nexus Core** — processamento gráfico e multimídia (subprocess gráfico integrado).

O Nexus Core **não** duplica o Core 1 nem compete com o barramento L2: desenha
no framebuffer da própria thread (Core 0).

---

## 3. Arquitetura criada

### 3.1 Mapa de arquivos

| Arquivo | Papel |
|---|---|
| `include/ng_nexus.h` | API pública do Nexus Core (ciclo de vida, render, eventos, texturas, FPS) |
| `src/nexus/ng_nexus_internal.h` | Contexto interno, vtable de backend, mutex, limites |
| `src/nexus/ng_nexus_core.c` | Contexto único, ciclo de vida, config, backend auto/fallback, loop/FPS, cores, erro/status |
| `src/nexus/ng_nexus_render.c` | Software renderer: blend src-over, linha, retângulo, círculo, triângulo, texto |
| `src/nexus/ng_nexus_event.c` | Fila de eventos circular, input (teclas/mouse), codes de teclas |
| `src/nexus/ng_nexus_image.c` | Codecs de imagem (PPM/TGA/BMP/PNG write; PPM/BMP/TGA/PNG load) |
| `src/nexus/ng_nexus_texture.c` | Texturas (handles numéricos), sprites com escala, pixels |
| `src/nexus/ng_nexus_backend.c` | Registro/listagem de backends compilados |
| `src/nexus/ng_nexus_window_null.c` | Backend headless (`null`, sempre presente) |
| `src/nexus/ng_nexus_window_x11.c` | Backend X11 (`NG_HAS_X11`) |
| `src/nexus/ng_nexus_window_win32.c` | Backend Win32/GDI (`_WIN32`) |
| `src/nexus/ng_nexus_font_data.c` | Fonte bitmap gerada (`tools/gerar_fonte.py` → ImageMagick) |
| `src/nexus/ng_nexus_3d.c` | Rasterizador 3D por software: matrizes, câmera, z-buffer, malhas |
| `src/nexus/ng_nexus_gpu_vulkan.c` | GPU Vulkan (`dlopen`): rasterização 3D (pipeline gráfico, VBO, SPIR-V, FBO cor+D32, readback) + passe fullscreen; fallback CPU |
| `src/nexus/ng_nexus_gpu_gles.c` | GPU OpenGL ES 2.0/3.0 via EGL (`dlopen`): rasterização 3D (shaders GLSL ES, VBO, FBO cor+depth, readback) + passe fullscreen; fallback CPU |
| `src/nexus/ng_nexus_gpu_vulkan_spv.h` | SPIR-V embutido (passe fullscreen + rasterização Lambert/Toon/Emissivo) gerado com `glslangValidator` |
| `src/nexus/ng_nexus_window_term.c` | Backend `terminal` (ANSI/ASCII, teclado raw) |
| `src/ng_graphics_module.c` | API NG: **75** nativas `Graphics.*` |
| `include/ng_graphics.h` | Declaração `ng_graphics_module_register` |
| `src/ng_native_module.c` | Registro `ng_native_module_register("graphics", …)` |
| `src/ng_dynamicv.c` | Linha de status Via 3 |
| `include/ng_error.h` | Novo código de erro `NG-701` (erro fatal) |
| `Makefile` / `Makefile.cross` / `Makefile.windows` | Fontes e flags X11 |

### 3.2 Ciclo de vida

```
ng_nexus_init()      -> lazy: cria contexto + trava recursiva + atexit(ng_nexus_shutdown)
ng_nexus_configurar()-> valida dimensoes (16..4096, area <= 16 Mi pixels) e renderer
ng_nexus_abrir()     -> aloca framebuffer, seleciona backend (auto/fallback/headless), abre
ng_nexus_atualizar() -> apresenta (backend), coleta eventos, conta quadros/FPS, fecha se max_quadros
ng_nexus_fechar()    -> encerra backend + libera superfície
ng_nexus_shutdown()  -> idempotente, via atexit
```

- API pública deve ser chamada pela thread que executa o interpretador (Core 0);
  backend X11 exige a thread que criou a janela (mesma thread aqui).
- Mutex **recursivo** do contexto (POSIX `PTHREAD_MUTEX_RECURSIVE`; Windows
  `CRITICAL_SECTION` + dono/depth), portabilidade via `compat/windows`.
- `atexit(ng_nexus_shutdown)` garante limpeza mesmo sem `Graphics.Fechar()`.

### 3.3 Renderização

- Framebuffer `uint32_t` em **0xAARRGGBB** (little-endian: B,G,R,A) — compatível com
  GDI (`BI_RGB`), X11 TrueColor e software renderer.
- Blend **src-over** em aritmética inteira (sem premultiplicação).
- Primitivas: pixel, linha (Bresenham), retângulo (preenchido/contorno), círculo
  (preenchido/ponto-medio), triângulo (preenchido/preenchimento por bordas),
  texto (fonte bitmap 8×16, ASCII 32–126).
- Recorte por **viewport** e transformação **câmera 2D** (`tela = (mundo - cam) * zoom`).
- Texturas/sprites: handles numéricos; cópia com escalonamento (nearest neighbor)
  e blend src-over; recorte por viewport/câmera.

### 3.4 Backend e fallback

- `NG_NEXUS_BACKEND` sobrescreve a seleção (`null`, `x11`, `win32`, `terminal`).
- `NG_NEXUS_RENDERIZADOR` (`auto|cpu|vulkan|opengl|d3d10|dx10|directx10|direct3d10`) tem precedência
  sobre o renderer passado em `Configurar` e é reaplicado em `Abrir()`.
- Auto: backend de janela disponível primeiro, senão headless `null`.
- Pedido de renderer `vulkan`/`opengl` (ou `auto` = Vulkan → OpenGL) → tenta
  o renderer GPU pedido e, se o contexto/loader falhar, o outro GPU e então CPU,
  com aviso em `Status()`/`Erro()`; não se alega GPU inexistente. `d3d10`
  (também `dx10`/`directx10`/`direct3d10`) é aceito e, em Windows, tenta o
  backend Direct3D 10 (d3d10.dll + d3dcompiler_47.dll via LoadLibraryA,
  dispositivo hardware com fallback WARP); se falhar, cai para CPU com aviso
  honesto em `Erro()`. Em builds não-Windows o backend D3D10 é um stub
  indisponível e o pedido cai para CPU.
- Builds sem backend de janela compilam apenas `null` → runtime principal não quebra.
- Redimensionamento: `ConfigureNotify` (X11) e `WM_SIZE` (Win32) viram evento de
  janela; `Atualizar` reaplica superfície, z-buffer, recorte e, se a projeção foi
  criada com aspecto `0`, refaz a perspectiva com o novo aspecto. O `XImage`
  (X11) é recriado no tamanho novo; Win32 usa o client rect atualizado.

### 3.5 Fonte

`tools/gerar_fonte.py` gera `src/nexus/ng_nexus_font_data.c` (glifos ASCII 32–126,
célula 8×16) via ImageMagick a partir de `/system/fonts/DroidSansMono.ttf`.
Fonte committed — sem FreeType no runtime.

### 3.6 Erros

Código oficial novo: **`NG-701`** (`NG_ERR_FATAL`, erro fatal).

---

## 4. API NG-Graphics (`Graphics.*`)

São **84 funções nativas** registradas na tabela `Graphics` (o loader também
aceita `@ng-graphics`, `@nggraphics` e `@nexus`). Assinaturas utilizadas na
implementação:

| Família | Funções |
|---|---|
| Janela | `Configurar(l, a, titulo, renderer) -> bool`, `Abrir() -> bool`, `Fechar() -> bool`, `Aberto() -> bool`, `Titulo([t])`, `Estado() -> str`, `Dimensoes() -> {largura, altura}`, `Erro() -> str`, `Status() -> str`, `Backend() -> str`, `Backends() -> str`, `Renderizador() -> str`, `Versao() -> str`, `SalvarFrame(caminho) -> bool` |
| Render | `Limpar([cor])`, `Atualizar() -> bool`, `Pixel(x,y,cor)`, `Linha(...)`, `Retangulo(x,y,l,a,cor[,preenchido])`, `Circulo(cx,cy,raio,cor[,preenchido])`, `Triangulo(x1,y1,x2,y2,x3,y3,cor[,preenchido])`, `Texto(x,y,txt,cor[,escala])` |
| Cores | `Cores() -> str`, `CorHex(cor) -> str`, `CorRGBA(r,g,b[,a]) -> number` |
| Texturas/sprites | `Textura(l,a) -> id`, `TexturaCarregar(caminho) -> id`, `TexturaSalvar(id,caminho) -> bool`, `TexturaDestruir(id) -> bool`, `TexturaDimensoes(id) -> {largura,altura}`, `TexturaPixel(id,x,y) -> number`, `TexturaPixelDefinir(id,x,y,cor) -> bool`, `TexturaLimpar(id,cor) -> bool`, `Desenhar(id,x,y) -> bool`, `Sprite(id,sx,sy,sw,sh,x,y[,dw,dh]) -> bool` |
| Eventos/input | `Evento() -> tabela|null`, `EventoInjetar(tipo,…) -> bool`, `EventoLimpar() -> bool`, `FecharJanela() -> bool`, `TeclaPressionada(t) -> bool`, `TeclaCodigo(nome) -> number`, `Mouse() -> {x,y,botao,botao_esq,botao_meio}`, `Roda() -> number` |
| Tempo/FPS | `FPS() -> number`, `Tempo() -> number`, `Quadro() -> number`, `Dormir(ms) -> bool`, `LimitarFPS(fps) -> bool`, `MaxQuadros() -> number` |
| Camera | `Camera(x,y[,zoom]) -> bool`, `CameraResetar() -> bool`, `Viewport(x,y,l,a) -> bool`, `ViewportResetar() -> bool`, `EstadoSalvar() -> bool`, `EstadoRestaurar() -> bool` |
| 3D | `Modo3D`, `Modo2D`, `Em3D`, `Camera3D`, `Projecao3D`, `ProjecaoOrto3D`, `Luz3D`, `LuzSol3D`, `Ambiente3D`, `Culling3D`, `Sombra3D`, `LuzPonto3D`, `LuzSpot3D`, `LuzesLimpar3D`, `Gizmo3D`, `Limpar3D`, `LimparProfundidade`, `Malha*`, `Desenhar3D` — ver seção 12 |
| Backend/GPU | `UsarBackend`, `BackendDisponivel`, `GPU`, `Renderizador` — ver seções 13 e 15 |

Exemplo:

```ng
Importar @graphics

Graphics.Configurar(800, 600, "NG Game", "auto")
Graphics.Abrir()

Enquanto Graphics.Aberto() [
    Graphics.Limpar("preto")
    Graphics.Retangulo(100, 100, 200, 100, "azul")
    Graphics.Circulo(400, 300, 50, "vermelho")
    Graphics.Atualizar()
]

Graphics.Fechar()
```

---

## 5. Build e portabilidade

### 5.1 Backends por plataforma

| Plataforma | Backend | Build |
|---|---|---|
| Linux x64 / ARM64 (incl. Termux) | `x11` (auto) + `null` | `Makefile` (`-DNG_HAS_X11 -lX11`) ✅ |
| Android ARM64 / ARM32 | `null` (sem X11 bionic) | `Makefile.cross` (headless) ✅ |
| Windows x64 | `win32` (GDI) | `Makefile.windows` ✅ |
| Headless (CI/testes) | `null` | sempre |

- Windows ARM64: não compilado (GDI/ARM64 via mingw não validado neste ambiente);
  roadmap.
- GPU: **Vulkan e OpenGL ES (2.0/3.0 via EGL)** na 4.2 (seleção via
  `Configurar(..., "vulkan"|"opengl"|"auto"|"d3d10")` ou `NG_NEXUS_RENDERIZADOR`).
  Ambos usam `dlopen` em runtime (loader Vulkan / `libEGL.so`+`libGLESv2.so`,
  sem headers nem link em tempo de build) e fazem **rasterização 3D real na
  GPU**: shaders (MVP+normal+cor; Lambert/Toon/Emissivo), VBO por malha, fila
  de desenhos executada no fim do quadro e readback de cor+profundidade para o
  framebuffer CPU. Em Windows, as camadas Vulkan/OpenGL ES são stubs e o pedido
  cai para CPU com aviso honesto; **Direct3D 10** é implementado na build
  Windows (loader dinâmica, HLSL SM4.0) e também cai para CPU com aviso se
  indisponível.

### 5.2 Verificação

- Build nativo: `make` ✅ (sem erros novos).
- Cross: `make -f Makefile.cross arm64`, `armhf` ✅ (binários NDK gerados).
- Windows: `make -f Makefile.windows` ✅ (PE32+ x64 gerado, símbolos GDI corrigidos com `-lgdi32 -luser32`).
- Não se declarou suporte funcional sem compilação (exceto backend X11 em runtime com
  display ausente, validado por fallback).

---

## 6. Dependências

| Dependência | Tipo | Uso |
|---|---|---|
| `X11/Xlib.h` (+ `xorgproto`) | build-time | Backend X11 (`NG_HAS_X11`) |
| `libX11` | build/link | Backend X11 |
| `libpng16` / `zlib` / `libcurl` / `openssl` / `sqlite3` / `sodium` | build-time | Opcional (demais módulos) |
| `ImageMagick` (`magick`) | build-time (tools) | Geração da fonte bitmap (`tools/gerar_fonte.py`) |
| **Nenhuma** runtime obrigatória | — | Renderizador CPU + PNG writer próprio; PNG load via zlib se disponível |

---

## 7. Testes

```bash
make test              # bateria principal
make test-all              # inclui graphics, 3D, raster GPU, cobrinha e CLI
make test-graphics     # bash testes/test_graphics.sh
make test-graphics-3d  # bash testes/test_graphics_3d.sh
make test-raster           # opengl + vulkan + d3d10 (skip se indisponível)
make test-opengl-raster    # cubo iluminado GPU x CPU (skip se sem EGL/GLES)
make test-vulkan-raster    # cubo iluminado GPU x CPU (skip se sem Vulkan)
make test-d3d10-raster     # cubo iluminado D3D10 (skip fora de Windows/sem dispositivo)
make test-render-harness   # cenas determinísticas CPU/OpenGL/Vulkan/D3D10
make test-cobrinha     # headless, exemplos/jogo_cobrinha.ng
bash testes/test_render_harness.sh bin/ng   # cenas determinísticas CPU/OpenGL/Vulkan/D3D10
bash testes/bench_render.sh bin/ng 640 480 30 cpu
```

`testes/test_render_harness.sh` renderiza cenas determinísticas (primitivas com
e sem culling, profundidade/clipping, luzes + sombra, UI antes/depois do 3D com
mudança de viewport/câmera, e redimensionamento para tamanhos não múltiplos de
4/8) e compara os PPM entre CPU, OpenGL, Vulkan e D3D10 (fora do Windows o
D3D10 cai para a CPU e a comparação permanece trivialmente válida). `NG_RENDER_TOL` (default 0)
define a tolerância por canal e `NG_RENDER_EDGE_PCT` (default 2%) permite uma
pequena fração de pixels de borda divergentes (regra de preenchimento inclusiva
da CPU x top-left da GPU), sem mascarar divergências de iluminação/culling no
interior das faces. `testes/bench_render.sh` mede quadros/s.

`testes/test_[opengl|vulkan|d3d10]_raster.sh` renderizam um cubo iluminado
(`MalhaCubo` + `Luz3D`/`Ambiente3D`) no backend e comparam com a referência CPU
(tolerância de cor `NG_RASTER_TOL`, default 8, e margem de borda
`NG_RASTER_EDGE_PCT`, default 2%). Se o backend não estiver disponível no
ambiente (sem EGL/GLES, sem Vulkan, ou sem dispositivo/driver Direct3D 10), o
teste imprime `skip:` e retorna 0; ele **não** finge aceleração.

`testes/test_graphics.sh` valida: API básica, primitivas, texturas/sprites,
roundtrip PNG/BMP/TGA, câmera/viewport, eventos, loop com `NG_NEXUS_MAX_QUADROS`,
erros `NG-701`, status Via 3.

`testes/test_graphics_3d.sh` valida: 2D + 3D no mesmo framebuffer, câmera,
projeções, luz, malhas (incluindo engrenagem), pixels 3D, backend `terminal`,
seleção de backend e as bibliotecas padrão `@opengl`/`@vulkan`.

Execuções validadas neste ambiente (headless, backend `null`):

- Geração de frames `.png`, `.bmp`, `.tga` — **assinaturas e dimensões OK**.
- Pixels das primitivas conferidos (azul retângulo, vermelho círculo, verde triângulo,
  branco linha, amarelo texto — contagem de pixels bate).
- Texturas: criar/limpar/define pixel/leitura/sprite/save/load roundtrip.
- Eventos: injetar+consumir teclado/mouse; `TeclaPressionada`, `Mouse`.
- Loop: `NG_NEXUS_MAX_QUADROS=3` → 3 iterações, `Quadro()==3`, `Estado()=="fechado"`.

---

## 8. Limitações atuais

1. Fonte: ASCII 32–126 apenas (Unicode/acentos renderizam como `?`).
2. GPU: a rasterização 3D é feita na GPU em OpenGL ES/Vulkan, mas os shaders
   cobrem apenas sol direcional + ambiente + material (Lambert), Toon e
   Emissivo. Luzes locais (ponto/spot), sombras, transparência/alpha<1 e o
   desenho 2D continuam no rasterizador CPU (o desenho não elegível força flush
   da fila GPU e cai para CPU naquele desenho). Toon/Emissivo são shaders
   simples e podem divergir do `shade()` genérico da CPU; a regra de
   preenchimento de borda da GPU (top-left) difere da regra inclusiva da CPU
   em alguns pixels de borda. Em OpenGL ES 3.0 a sincronização de profundidade
   usa textura `GL_DEPTH_COMPONENT32F` + `glReadPixels(GL_FLOAT)`; em contexto
   ES 2.0 é exigido `GL_OES_depth_texture` (`GL_DEPTH_COMPONENT16` +
   `glReadPixels(GL_UNSIGNED_SHORT)`). Se nenhuma das duas estiver disponível,
   a rasterização GPU é **desativada** e o 3D cai para a CPU com aviso em
   `Erro()` — nunca de forma silenciosa/incorreta (`NG_NEXUS_GLES_VERSION=2|3`
   força a versão do contexto para testes). O passe final de
   apresentação (`ng_vk_process`/`ng_gpu_process`) ainda envia o framebuffer
   CPU como textura e faz readback para o framebuffer, pois os backends de
   saída (null/terminal/X11/Win32) consomem o framebuffer CPU. **Direct3D 10**
   é implementado em Windows (loader `LoadLibraryA` de `d3d10.dll` e
   `d3dcompiler_47.dll`; rasterização HLSL SM4.0 com MRT cor+profundidade e
   readback), mas a apresentação final ainda passa pelo framebuffer CPU; em
   hosts não-Windows o backend é um stub e o pedido cai honestamente para CPU
   com aviso em `Erro()`. Em Windows as camadas Vulkan/EGL/GLES são stubs
   (fallback CPU) e `d3d10` é a opção GPU nativa.
3. Wayland: não implementado (backend X11 só); Android sem display nativo.
4. `NG_NEXUS_MAX_QUADROS` fecha a janela após N frames (modo headless/CI).
5. Touch: entrada por injeção/mouse; `WM_TOUCH` não exposto no SDK mingw usado.
6. **JPEG não é lido pelo motor.** Use PNG (recomendado), BMP, TGA ou PPM.
7. Áudio e física ainda não fazem parte do Nexus Core.

---

## 9. Próximos passos

1. Fontes TTF/OTF e atlas de sprites.
2. Apresentação direta na GPU (sem readback para o framebuffer CPU),
   Direct3D 11/12 e Metal.
3. Eventos touch e Wayland.
4. Exportação/aplicação (`ng son compilar`) — ver seção 10.
5. Integração com Áudio (Via 3 estendido) e física.

---

## 10. Investigação: comando futuro `ng son compilar <arquivo.ng> --todas-arquiteturas`

**Conclusão: o comando não existe hoje.** `src/main.c` implementa apenas os subcomandos
de runtime/compilação já existentes (`executar`, `verificar`, `compilar`, `instalar`,
`independencia`, `dynamicv`, `des`, `limpar-cache`, …) — não há comando `son`.

**Investigação executada sobre o estado atual:**

- Pipeline de build existente: `Makefile` (nativo), `Makefile.cross` (NDK arm64/armhf,
  x86_64, i686), `Makefile.windows` (mingw x64) — todos com lista de fontes centralizada.
- Toolchains presentes no ambiente: NDK r29 (arm64 + armhf), mingw `x86_64-w64-mingw32-clang`.
- Nenhum empacotador/Packaging (APK, AppImage, MSIX) presente.
- `Makefile.cross` já usa `-DNG_NO_CURL -DNG_NO_SQLITE -DNG_NO_ZLIB` (evita deps ausentes no NDK).

**Decisão:** **não** implementar exportador falso. A evolução planejada é por etapas:

1. Reusar a lista de `SRC` existente em camadas por alvo (`arm64`, `armhf`, `x86_64`, `x86`, `win32-x64`).
2. Adicionar detecção de toolchains faltantes (NDK, mingw, sysroot) com mensagens claras.
3. Empacotar artefatos por etapa (runtime + assets + `libs/<n>/index.ng`), validando build
   em cada alvo antes de declarar "todas as arquiteturas".

---

## 11. Uso rápido

```bash
# headless (CI / testes)
NG_NEXUS_BACKEND=null NG_NEXUS_MAX_QUADROS=60 ./bin/ng executar exemplos/graficos_basico.ng

# com janela (Linux/X11)
./bin/ng executar exemplos/graficos_basico.ng

# teste automatizado
make test-graphics
```

---

## 12. Base 3D — motor suporta 2D + 3D

O Nexus Core agora é **2D + 3D no mesmo framebuffer**. A API 2D existente
continua intacta; o modo 3D é **aditivo**. O caminho padrão/fallback é o
rasterizador 3D por software (CPU) sobre a mesma superfície, portanto funciona
em qualquer backend (null/terminal/X11/Win32/...). Quando o renderizador GPU
(`opengl` ou `vulkan`) está ativo e o desenho é elegível, os triângulos são
rasterizados na GPU com shaders e o resultado é lido de volta para a mesma
superfície CPU, preservando 2D+3D e todos os backends de saída.

### 12.1 Pipeline 3D

```
modelo (TRS: posicao + rotacao graus XYZ + escala)
   -> view (camera 3D: eye/center/up, "look-at")
   -> projecao (perspectiva ou ortografica)
   -> clip contra o plano "perto" (near)
   -> perspective divide -> NDC -> tela (pixels)
   -> z-test (z-buffer float) + rasterizacao com interpolacao perspectiva-correta
   -> sombreamento Lambert simples (ambiente + luz direcional, fabs(dot))
```

### 12.2 API NG (`@graphics`, prefixo `Graphics.*`)

| Função | Efeito |
|---|---|
| `Graphics.Modo3D(ativo)` | liga/desliga o modo 3D (2D e 3D coexistem) |
| `Graphics.Modo2D()` | volta ao modo 2D |
| `Graphics.Em3D()` | verdadeiro se o modo 3D está ligado |
| `Graphics.Camera3D(px,py,pz, ax,ay,az [,ux,uy,uz])` | posição, alvo e "cima" (padrão 0,1,0) |
| `Graphics.Camera3DResetar()` | câmera (0,0,5)→origem + perspectiva 60° |
| `Graphics.Projecao3D(fov, aspecto, perto, longe)` | perspectiva; `aspecto<=0` usa proporção do framebuffer |
| `Graphics.ProjecaoOrto3D(esq,dir,baixo,cima,perto,longe)` | projeção ortográfica |
| `Graphics.Luz3D(dx,dy,dz [,cor])` | luz direcional (direção para onde a luz vai) + cor |
| `Graphics.LuzSol3D(dx,dy,dz [,cor, intensidade])` | sol direcional com intensidade (padrão 1.0) |
| `Graphics.Ambiente3D(cor [,intensidade])` | luz ambiente (intensidade padrão 1.0) |
| `Graphics.Sombra3D(ativo [,resolucao])` | liga/desliga sombras e define a resolução (padrão 256) |
| `Graphics.LuzPonto3D(x,y,z [,cor, intensidade, alcance])` | luz pontual local (até 16 luzes) |
| `Graphics.LuzSpot3D(x,y,z, dx,dy,dz [,cor, intensidade, alcance, abertura])` | luz spot local com cone em graus |
| `Graphics.LuzesLimpar3D()` | remove todas as luzes locais (reenvie a cada quadro) |
| `Graphics.Gizmo3D("mover"\|"rotacionar"\|"escalar"\|"none" [,x,y,z, tamanho, cor])` | desenha gizmo de transformação |
| `Graphics.Culling3D(ativo)` | descarta faces traseiras (winding CCW = frente) |
| `Graphics.Limpar3D(cor)` | limpa cor **e** profundidade |
| `Graphics.LimparProfundidade()` | limpa só o z-buffer |
| `Graphics.Limpar(cor)` | em modo 3D também limpa a profundidade |
| `Graphics.MalhaCubo(tam [,cor])` | id da malha |
| `Graphics.MalhaEsfera(raio, fatias, pilhas [,cor])` | id da malha |
| `Graphics.MalhaCilindro(raio, altura, fatias [,cor])` | id da malha |
| `Graphics.MalhaPlano(largura, profundidade [,cor])` | id da malha (plano XZ, +y) |
| `Graphics.MalhaEngrenagem(raio_interno, raio_externo, largura, dentes, profundidade_dente [,cor])` | id da malha — **engrenagem** estilo GLUT |
| `Graphics.MalhaCriar(vertices [,indices [,cor]])` | malha customizada; `vertices` = array plano `[x,y,z,...]`, `indices` = array de índices (vazio = sopa de triângulos); normais por face calculadas |
| `Graphics.MalhaDestruir(id)` | libera a malha |
| `Graphics.Desenhar3D(malha, x,y,z [,rx,ry,rz [,escala [,sy,sz]]])` | desenha; rotação em graus; escala uniforme ou `sx,sy,sz` |
| `Graphics.MaterialDefinir(tipo [,cor])` | define o material ativo (estilo Blender); a cor base do objeto vem de `cor` |
| `Graphics.MaterialCor(cor)` | troca só a cor do material ativo (ativa material se necessário) |
| `Graphics.MaterialParametro(nome, valor)` | ajusta um parâmetro do Principled (ver abaixo) |
| `Graphics.MaterialEmissao(cor [,forca])` | cor e força da emissão (padrão 1.0) |
| `Graphics.MaterialInfo()` | tabela com o estado: `tipo`, `ativo`, `cor`, `alfa`, `metalico`, `rugosidade`, `ior`, `transmissao`, `emissao`, `subsuperficie`, `sheen`, `clearcoat`, `especular` |
| `Graphics.MaterialTipos()` | texto com os nomes de material aceitos |
| `Graphics.MaterialLimpar()` | remove o material ativo (volta à cor da malha) |
| `Graphics.MaterialAtivo()` | verdadeiro se há material ativo |
| `Graphics.MaterialTipo()` | nome do material ativo |

**Tipos de material** (inspirados nos shaders do Blender, mapeados ao
rasterizador por software): `principled`/`padrao`, `difuso`, `brilho`
(glossy), `vidro`/`glass`/`copo`, `metal`/`metalico`, `plastico`, `madeira`,
`borracha`, `translucido`, `emissivo`, `subsuperficie`/`sss`, `toon`,
`sheen`/`veludo`, `clearcoat`/`verniz`, `refracao`. Nomes desconhecidos caem no
Principled padrão (compatível com versões anteriores).

**Parâmetros** (`MaterialParametro`): `metalico`, `rugosidade`, `ior` (1..3),
`alfa`, `transmissao`, `emissao` (>= 0), `subsuperficie`, `sheen`,
`clearcoat`, `especular` (0..1). Aceita nomes em português ou inglês.

**Aproximações honestas** (rasterizador simples, sem path tracing): não há
refração real, subsurface scattering real nem volumetria; esses tipos viram
combinações de cor base, especular (Blinn-Phong), emissão, borda de Fresnel e
transparência por alpha (blend src-over sem ordenação de triângulos). O
z-buffer continua sendo gravado por fragmentos transparentes.

**Primitivas 2D** (`Retangulo`, `Circulo`, `Linha`, `Triangulo`, `Texto`...)
continuam funcionando em espaço de tela, **sem z-test**, inclusive por cima de
3D no mesmo quadro. `Graphics.Limpar` aplica à camada de cor; 3D respeita z-buffer.

**Regra de estado**: `Limpar`, `Limpar3D` e `Atualizar` **não** resetam recorte,
câmera, `Modo3D` nem `Culling3D`; 2D e 3D compartilham o mesmo `Viewport`/`Camera`.
Para isolar a UI de uma passada 3D use `EstadoSalvar()` antes e `EstadoRestaurar()`
depois (pilha de 8 níveis), ou `ViewportResetar()`/`CameraResetar()` explicitamente.
`Limpar(cor)` substitui o framebuffer (não faz blend, mesmo com alpha < 255).

**Sombras**: `Sombra3D(true, resolucao)` gera mapas ortográficos por luz; o teste
do sol é feito **por pixel** (posição de mundo interpolada) e o bias acompanha o
ângulo da superfície. Mapas são reconstruídos a cada quadro.

### 12.3 Nível C (API pública, `include/ng_nexus.h`)

`ng_nexus_modo3d`, `ng_nexus_camera3d`, `ng_nexus_projecao3d`,
`ng_nexus_projecao_orto3d`, `ng_nexus_luz3d`, `ng_nexus_ambiente3d`,
`ng_nexus_culling3d`, `ng_nexus_limpar_profundidade`, `ng_nexus_malha_criar`,
`ng_nexus_malha_definir`, `ng_nexus_malha_destruir`, `ng_nexus_malha_cubo`,
`ng_nexus_malha_esfera`, `ng_nexus_malha_cilindro`, `ng_nexus_malha_plano`,
`ng_nexus_malha_engrenagem`, `ng_nexus_desenhar3d`, `ng_nexus_desenhar3d_matriz`,
`ng_nexus_mat4_trs`, `ng_nexus_estado_salvar`, `ng_nexus_estado_restaurar`,
`ng_nexus_luz_sol3d`, `ng_nexus_ambiente3d_intensidade`,
`ng_nexus_sombra3d`, `ng_nexus_sombra3d_qualidade`, `ng_nexus_sombra_frame`,
`ng_nexus_gizmo3d`, `ng_nexus_luz_ponto3d`, `ng_nexus_luz_spot3d`,
`ng_nexus_luzes_limpar3d`, `ng_nexus_mouse_meio`, `ng_nexus_roda_consumir`,
`NGNexusVec3`, `NGNexusMat4`, `NGNexusVertice3D`, `NGNexusGizmoModo`.
Módulo de referência: `src/nexus/ng_nexus_3d.c`.

---

## 13. Backends acelerados: bibliotecas padrão OpenGL **e** Vulkan

O motor foi estruturado para que **uma biblioteca padrão possa registrar um
backend acelerado**. Os renderizadores Vulkan e OpenGL ES já vêm embutidos
no núcleo (`src/nexus/ng_nexus_gpu_vulkan.c`, `src/nexus/ng_nexus_gpu_gles.c`);
quando loader/dispositivo estão indisponíveis, tudo roda no renderizador
**CPU/terminal** (com fallback honesto — não se alega aceleração que não existe).

### 13.1 Contrato público de backend (`include/ng_nexus.h`)

```c
typedef struct NGNexusBackend {
    const char* nome;                                   /* ex.: "vulkan" */
    bool (*disponivel)(void);                           /* NULL = sempre */
    bool (*abrir)(struct NGNexusCtx*, char* erro, size_t cap);
    void (*fechar)(struct NGNexusCtx*);                 /* NULL ok */
    void (*presentar)(struct NGNexusCtx*);              /* apresenta o quadro */
    void (*pump)(struct NGNexusCtx*);                   /* eventos; NULL ok */
    void (*titulo)(struct NGNexusCtx*, const char*);    /* NULL ok */
} NGNexusBackend;

bool ng_nexus_backend_registrar(const NGNexusBackend* backend); /* registra */
bool ng_nexus_backend_registrado(const char* nome);             /* consulta */
bool ng_nexus_backend_definir(const char* nome);                /* força; "" = auto */
```

Framebuffer: `uint32_t` `0xAARRGGBB`, `ctx->fb`, `ctx->fb_l`/`ctx->fb_a`
(`struct NGNexusCtx` interno em `src/nexus/ng_nexus_internal.h`). Um backend
acelerado pode ignorar o framebuffer CPU e renderizar por conta própria,
desde que apresente o resultado. Registre **antes** de `Abrir()`. A seleção é
`NG_NEXUS_BACKEND` (env) > `ng_nexus_backend_definir` > "auto"; "auto" prefere
janela real, e "terminal"/"null" ficam por último. Backend desconhecido →
erro honesto; falha de abertura de backend não-headless cai para `null`.

### 13.2 Biblioteca padrão nativa (ex.: `@vulkan`)

Uma biblioteca padrão nativa em C combina `ng_native_module_register` com
`ng_nexus_backend_registrar`:

```c
#include "ng_native_module.h"
#include "ng_nexus.h"

static NGNexusBackend meu_vulkan = { .nome = "vulkan", /* ... callbacks ... */ };

static void carregar(NGInterpreter* interp) {
    (void)interp;
    ng_nexus_backend_registrar(&meu_vulkan);   /* Vulkan */
}

/* ponto de entrada chamado pelo runtime */
void ng_minha_lib_register(void) { ng_native_module_register("vulkan", carregar); }
```

Depois, em NG: `Importar @vulkan`, `Graphics.UsarBackend("vulkan")`
(ou `NG_NEXUS_BACKEND=vulkan`) e a mesma API 2D+3D roda no backend acelerado.

### 13.3 Bibliotecas padrão NG incluídas (`libs/`)

- `libs/vulkan/index.ng` → `Importar @vulkan`, namespace `Vulkan.*`
  (`Vulkan.Disponivel`, `Vulkan.Inicializar`, `Vulkan.Camera`, `Vulkan.Projecao`,
  `Vulkan.Luz`, `Vulkan.Ambiente`, `Vulkan.Limpar`, `Vulkan.Cubo`, `Vulkan.Esfera`,
  `Vulkan.Cilindro`, `Vulkan.Plano`, `Vulkan.Engrenagem`, `Vulkan.Desenhar`,
  `Vulkan.Atualizar`, `Vulkan.Fechar`). `Inicializar` usa o renderizador Vulkan
  embutido e **cai para CPU** se loader/dispositivo estiverem indisponíveis.
- `libs/opengl/index.ng` → `Importar @opengl`, namespace `OpenGL.*` (mesma API).
  `Inicializar` usa o renderizador OpenGL ES embutido e **cai para CPU** se
  EGL/GLES estiverem indisponíveis.
- `libs/d3d10/index.ng` → `Importar @d3d10`, namespace `D3D10.*` (mesma API).
  `Inicializar` usa o renderizador Direct3D 10 embutido (Windows; loader
  `LoadLibraryA` de `d3d10.dll` + `d3dcompiler_47.dll`) e **cai para CPU** se
  o dispositivo estiver indisponível ou fora do Windows.

`Graphics.BackendDisponivel(nome)` informa se o backend existe;
`Graphics.Backends()` lista os compilados/registrados.

---

## 14. Backend `terminal` — 3D (e 2D) no terminal

`ng_nexus_window_term.c`: backend de terminal sempre disponível.
**Não entra no modo `auto`**; selecione explicitamente:

```ng
Importar @graphics
Graphics.UsarBackend("terminal")      # ou env NG_NEXUS_BACKEND=terminal
Graphics.Configurar(96, 48, "Demo", "cpu")
Graphics.Abrir()
```

- **ANSI 24-bit**: meio-bloco `▀`, dois pixels verticais por célula, `\x1b[H`
  por quadro, cursor oculto/restaurado; reamostra para o tamanho do terminal
  (`ioctl TIOCGWINSZ`; `_WIN32` 80x24); reserva 1 linha.
- **ASCII puro**: rampa ` .:-=+*#%@`, sem cores; em pipe/arquivo sem escape codes (rola); em TTY só `\x1b[H` para redesenhar no lugar.
- Auto: ANSI se `isatty(stdout)`, senão ASCII (ideal para CI/logs).
- Env: `NG_NEXUS_TERM_ASCII=1`, `NG_NEXUS_TERM_ANSI=1`,
  `NG_NEXUS_TERM_LARGURA`/`NG_NEXUS_TERM_ALTURA`, `NG_NEXUS_MAX_QUADROS`.

### Exemplo: engrenagens rodando no terminal

`exemplos/graficos_3d_terminal.ng` — três `MalhaEngrenagem` interligadas
girando + piso 3D + texto 2D por cima, backend terminal:

```bash
./ng executar exemplos/graficos_3d_terminal.ng
NG_NEXUS_TERM_ASCII=1 ./ng executar exemplos/graficos_3d_terminal.ng
NG_NEXUS_MAX_QUADROS=30 ./ng executar exemplos/graficos_3d_terminal.ng   # CI
```

### Teste automatizado

```bash
make test-graphics-3d        # testes/test_graphics_3d.sh
make test-all                # inclui test-graphics + test-graphics-3d
```

---

## 15. Aceleração da GPU (Vulkan/OpenGL ES) + fallback CPU

O renderizador é **ortogonal ao backend de saída**. Pedir `"vulkan"` (ou `"opengl"`):

```ng
Graphics.Configurar(640, 480, "Jogo", "vulkan")  # ou "opengl" / "cpu" / "auto" / "d3d10"
Graphics.Abrir()
Print Graphics.Renderizador()                    # "vulkan", "opengl" ou "cpu"
Print Graphics.GPU()                             # ex.: "Vulkan: llvmpipe ... | API 1.4.x" ("" se CPU)
```

- `NG_NEXUS_RENDERIZADOR=vulkan` → tenta **Vulkan** (`src/nexus/ng_nexus_gpu_vulkan.c`).
  **Sem dependência em tempo de build**: `dlopen`/`dlsym` do loader
  (`libvulkan.so.1`/`libvulkan.so`, Android `/system`, Mesa, ...); **sem headers Vulkan**.
- `NG_NEXUS_RENDERIZADOR=opengl` → tenta **OpenGL ES 2.0/3.0 via EGL**
  (`src/nexus/ng_nexus_gpu_gles.c`, `dlopen` de `libEGL.so`+`libGLESv2.so`).
- `NG_NEXUS_RENDERIZADOR=d3d10` → tenta **Direct3D 10** (`src/nexus/ng_nexus_gpu_d3d10.c`,
  `LoadLibraryA`/`GetProcAddress` de `d3d10.dll` + `d3dcompiler_47.dll`; sem
  dependência de import lib). Em Windows, dispositivo hardware com fallback
  WARP; fora de Windows é um stub indisponível.
  `auto` tenta Vulkan, depois OpenGL e por fim Direct3D 10; `cpu` força o
  rasterizador software. A variável precede o renderer passado em
  `Graphics.Configurar` (e é reaplicada em `Abrir()`); `d3d10`/`dx10`/
  `directx10`/`direct3d10` selecionam o backend Direct3D 10.
- Contexto Vulkan/EGL **offscreen** (sem surface); **nenhuma janela exigida**;
  funciona junto com qualquer backend de saída (`terminal`, `null`, `x11`, `win32`, ...).
- **Rasterização 3D na GPU** (OpenGL ES, Vulkan e Direct3D 10):
  - vertex shader calcula MVP + normal em espaço de mundo + cor base/cor do
    material; fragment shader implementa **Lambert** (sol direcional + ambiente
    + material Principled simplificado, especular Blinn-Phong, rim, emissão,
    tonemap/filme e piso mínimo como na CPU), **Toon** (faixas de luz) e
    **Emissivo**; `toon`/`emissivo`/`emission` escolhem os shaders simples e
    demais materiais usam Lambert;
  - `NGNexusMalha3D` vira VBO (ou VkBuffer) com upload único por malha; ao
    criar/redefinir/destruir a malha o cache é invalidado;
  - `Graphics.Desenhar3D` acumula comandos (matrizes, luz, material, recorte,
    culling) numa fila; no fim do quadro (ou antes de qualquer operação que
    altere/leia o framebuffer CPU: 2D, texto, sprite/textura, `Limpar3D`,
    `SalvarFrame`, resize, fallback CPU de um desenho, `Fechar`...) a fila é
    executada na GPU;
  - OpenGL ES usa FBO cor RGBA8 + textura de profundidade (ES3: D32F com
    upload/readback float; ES2: renderbuffer de profundidade, sem readback de z)
    e `glReadPixels`; Vulkan usa render pass com anexos RGBA8 + `D32_SFLOAT`,
    UBO dinâmico por comando (`set=0, binding=0`) e `vkCmdCopyImageToBuffer`
    para readback de cor e profundidade;
  - o readback atualiza `ctx->fb` e `ctx->zbuf`, então **2D + 3D + GPU coexistem**
    e X11/Win32/terminal/null continuam apresentando o mesmo framebuffer CPU.
- **Fallback por desenho**: luzes locais (`LuzPonto3D`/`LuzSpot3D`), sombras
  (`Sombra3D`) e material com alpha < 1 não são modelados pelos shaders GPU;
  esses desenhos drenam a fila GPU e são rasterizados na CPU na ordem correta
  (sem aviso de erro: é fallback esperado e documentado).
- **Passe fullscreen preservado**: o framebuffer CPU também pode ser enviado
  como imagem/textura para o passe fullscreen de apresentação
  (`ng_vk_process`/`ng_gpu_process`/`ng_d3d10_process`) antes do backend de saída.
- **Fallback honesto**: se o loader/dispositivo/EGL/GLES estiver indisponível,
  se o contexto falhar ou se a criação de shaders/FBO/pipeline falhar, o
  renderizador cai para o próximo GPU e então `"cpu"`; `Graphics.Renderizador()`
  mostra o que está ativo e `Graphics.Erro()` recebe aviso informativo. Se a
  rasterização 3D GPU não iniciar (ex.: sem shaders/FBO), o `Erro()` avisa e o
  3D usa CPU; se um flush GPU falhar no meio da sessão, a fila é descartada, o
  erro é registrado e os desenhos seguintes vão para CPU. Não se alega aceleração
  inexistente. Em `_WIN32`, Vulkan/GLES são stubs e o Direct3D 10 é a opção
  GPU nativa; sem hardware/WARP/driver compatível ele cai para CPU com aviso.
- Limitações honestas: shaders Toon/Emissivo são aproximações simples e não
  reproduzem todo o `shade()` da CPU; a regra de borda da GPU (top-left) difere
  da regra inclusiva da CPU em alguns pixels de borda; em OpenGL ES 2.0 a
  sincronização de profundidade exige `GL_OES_depth_texture` (sem ela a GPU é
  desativada e o 3D cai para CPU); a apresentação ainda passa pelo framebuffer CPU.

Nível C: `ng_nexus_gpu_*`/`ng_d3d10_*` internos; `ng_nexus_gpu_info()` público. Testes:
`make test-opengl-raster`, `make test-vulkan-raster`, `make test-d3d10-raster`
(`skip` honesto quando o backend não está disponível no ambiente).

---

## 16. Jogo da cobrinha (Nokia) — `exemplos/jogo_cobrinha.ng`

Cobrinha estilo Nokia **100% em NG** sobre NG-Graphics, com **aceleração da
GPU** (`Graphics.Configurar(..., "vulkan")`). Lógica em NG puro; corpo da cobra
como lista JSON `[[x,y],...]` (cauda→cabeça); maca pseudo-aleatória (LCG);
pontos; colisão com parede/autocolisão; game over; HUD.

```bash
./ng executar exemplos/jogo_cobrinha.ng                                # janela (X11/Win32), GPU
NG_NEXUS_BACKEND=terminal ./ng executar exemplos/jogo_cobrinha.ng      # terminal + teclado raw + GPU
bash ng.sh executar exemplos/jogo_cobrinha.ng
# teste headless (CI):
NG_NEXUS_BACKEND=null NG_NEXUS_MAX_QUADROS=24 ./ng executar exemplos/jogo_cobrinha.ng
make test-cobrinha
```

**Controles:** setas / **WASD**; **Q** ou **ESC** sai. Backend `terminal`:
modo raw + não-bloqueante, teclas injetadas como `NG_NEXUS_EVT_TECLA`
(setas ANSI `ESC [A/B/C/D`, WASD, ESC; release automático no quadro seguinte,
terminal não tem keyup); stdin restaurado ao fechar. Backends de janela usam o
caminho de eventos nativo. `Graphics.TeclaPressionada`, `Graphics.Evento`,
`Graphics.FecharJanela`, `Graphics.LimitarFPS`, `Graphics.Quadro`.

---

## 17. Tim-tim por tim-tim: o ciclo completo de um frame

Esta seção explica o motor **passo a passo**, do `Importar` até o `Fechar`,
mostrando o que cada camada faz. A referência de código está entre parênteses.

### 17.1 Passo 0 — importar o módulo

```ng
Importar @graphics
```

1. O parser cria um nó `NG_AST_STMT_IMPORT`.
2. O loader de módulos procura `graphics` no registry nativo
   (`src/ng_native_module.c`).
3. `ng_graphics_module_register()` registra os nomes `graphics`, `ng-graphics`,
   `nggraphics` e `nexus` (`src/ng_graphics_module.c`).
4. `load_graphics()` monta uma `NGTable` e registra as **75** funções nativas
   (`Graphics.Configurar`, `Graphics.Abrir`, …) no escopo global.
5. A partir daí, `Graphics.X(...)` é uma chamada de função nativa normal: o
   interpretador valida os argumentos e chama a função C correspondente.

### 17.2 Passo 1 — configurar

```ng
Graphics.Configurar(800, 600, "NG Game", "auto")
```

1. `ng_graphics_module.c` valida tipos (número/string) e faixas.
2. `ng_nexus_init()` é preguiçoso: cria o contexto único, a **mutex recursiva**,
   a câmera 3D padrão e registra `atexit(ng_nexus_shutdown)`.
3. `ng_nexus_configurar()` valida largura/altura (16..4096 e área ≤ 16 Mi
   pixels), guarda título e escolhe o renderizador (`cpu`, `vulkan`, `opengl`,
   `d3d10` ou `auto`); `NG_NEXUS_RENDERIZADOR` tem precedência.
4. O estado passa de `NULO` para `CONFIGURADO`. A janela ainda **não** existe.

### 17.3 Passo 2 — abrir

```ng
Graphics.Abrir()
```

1. Se o estado já é `ABERTO`, retorna `true` (idempotente).
2. Aloca o **framebuffer** `uint32_t[l * a]` no formato `0xAARRGGBB`
   (little-endian: B,G,R,A).
3. `ng_nexus_render_reset()` zera câmera/viewport 2D e contadores.
4. Se o renderizador pedido é `vulkan` (ou `auto`), tenta `ng_vk_init()`:
   carrega o loader Vulkan via `dlopen`, cria device **offscreen**, o pipeline
   de apresentação e (sob demanda) o pipeline de rasterização 3D. Para `opengl`
   tenta `ng_gpu_init()` (EGL/GLES via `dlopen`) com shaders/FBO de 3D. Se a
   rasterização 3D não estiver disponível, registra aviso em `Erro()` e usa
   CPU para 3D; se o backend GPU inteiro falhar, tenta o outro GPU e então
   `cpu` (`d3d10` tenta primeiro o backend Direct3D 10 e cai para `cpu` se falhar).
5. Escolhe o backend de saída (`null`, `x11`, `win32` ou `terminal`) e chama
   `abrir()`; se o backend falhar, cai para `null` (headless).
6. Estado → `ABERTO`. `Graphics.Backend()`, `Graphics.Renderizador()` e
   `Graphics.GPU()` já refletem a escolha real.

### 17.4 Passo 3 — limpar o quadro

```ng
Graphics.Limpar("preto")
```

1. A cor textual (`"preto"`, `"azul"`, `"#ff8800"`, …) é convertida para
   `0xAARRGGBB` pela tabela de cores.
2. O framebuffer inteiro é preenchido com a cor.
3. Se o modo 3D estiver ativo, o **z-buffer** também é limpo.

### 17.5 Passo 4 — desenhar 2D

```ng
Graphics.Retangulo(100, 100, 200, 100, "azul")
Graphics.Circulo(400, 300, 50, "vermelho")
Graphics.Linha(0, 0, 799, 599, "branco")
Graphics.Texto(20, 20, "NG", "amarelo", 2)
```

Cada primitiva passa por:

1. **Validação** de tipos/faixas no módulo NG.
2. **Transformação de câmera 2D**: `tela = (mundo - camera) * zoom`.
3. **Recorte** contra o viewport.
4. **Rasterização** por software no framebuffer:
   - retângulo: preenchimento ou contorno;
   - círculo: ponto médio, preenchido ou contorno;
   - linha: Bresenham;
   - triângulo: preenchimento por bordas;
   - texto: fonte bitmap embutida 8×16 (ASCII 32–126), com escala.
5. **Blend src-over** em aritmética inteira (sem premultiplicação).

### 17.6 Passo 5 — texturas e imagens

```ng
Logo = Graphics.TexturaCarregar("docs/assets/nexus-core.png")
Graphics.Desenhar(Logo, 55, 43)
```

1. `TexturaCarregar(caminho)` detecta o formato pela extensão/conteúdo.
2. `src/nexus/ng_nexus_image.c` decodifica:
   - **PPM** P6/P3, **BMP** 24/32, **TGA** tipo 2/10 (RLE), **PNG** (via zlib
     quando disponível); **JPEG não é suportado**.
3. Os pixels viram `uint32_t` no formato do framebuffer.
4. A textura recebe um **handle numérico** (id) e fica no contexto.
5. `Desenhar`/`Sprite` copiam os pixels para o framebuffer com
   **escalonamento nearest-neighbor** e blend src-over, respeitando
   viewport/câmera.
6. `TexturaSalvar(id, caminho)` grava PPM/BMP/TGA/PNG; `TexturaDestruir(id)`
   libera o handle. `SalvarFrame(caminho)` grava o framebuffer inteiro.

### 17.7 Passo 6 — desenhar 3D (opcional)

```ng
Graphics.Modo3D(true)
Graphics.Camera3D(0, 1.5, 6,  0, 0, 0)
Graphics.Projecao3D(60, 0, 0.1, 100)
Graphics.Luz3D(-0.4, -1, -0.6, "branco")
Peca = Graphics.MalhaEngrenagem(0.6, 1.0, 0.4, 16, 0.25, "laranja")
Graphics.Desenhar3D(Peca, 0, 0, 0, 20, 35, 0)
```

1. `Modo3D(true)` liga o pipeline 3D; o 2D continua disponível por cima.
2. `Malha*` gera vértices/índices e normais por face (cubo, esfera, cilindro,
   plano, engrenagem ou malha customizada).
3. `Desenhar3D` monta a matriz **TRS** (translação × rotação × escala).
4. Pipeline por triângulo:
   - **view** (look-at) → **projeção** (perspectiva/ortográfica);
   - **clip** contra o plano `near`;
   - **perspective divide** → NDC → tela;
   - **culling** opcional de faces traseiras;
   - **z-test** no z-buffer float com interpolação perspectiva-correta;
   - **Lambert** simples: ambiente + luz direcional (`fabs(dot)`).
5. O resultado cai no mesmo framebuffer, então 2D e 3D compartilham a imagem.

### 17.8 Passo 7 — GPU (opcional)

Se `Configurar(..., "vulkan")` e o loader/dispositivo Vulkan existirem
(ou `"opengl"` com EGL/GLES, via `ng_gpu_init()`):

1. `ng_vk_init()`/`ng_gpu_init()` cria a instância/device e o contexto GLES
   offscreen via `dlopen`.
2. `Desenhar3D` elegível (sol direcional+ambiente, material opaco) prepara/
   reutiliza o VBO da malha e enfileira o comando GPU com MVP/modelo/luz/
   material/recorte/culling. Desenhos não elegíveis ou operações 2D/leitura
   drenam a fila antes (`ng_nexus_gpu_flush_pendente`).
3. No flush, o framebuffer+z-buffer CPU são sincronizados para o alvo GPU, os
   triângulos são rasterizados com os shaders (Lambert/Toon/Emissivo) e o
   resultado (cor + profundidade) é lido de volta para `ctx->fb`/`ctx->zbuf`.
4. O passe fullscreen de apresentação (`ng_vk_process`/`ng_gpu_process`) pode
   processar o framebuffer CPU como imagem/textura na GPU e devolvê-lo.
5. O backend de saída (null/terminal/X11/Win32) apresenta o framebuffer CPU.

Sem EGL/GLES/Vulkan (ou em Windows para Vulkan/GLES, ou se o Direct3D 10 não estiver disponível), o
motor usa **CPU** e informa isso em `Graphics.Renderizador()` /
`Graphics.Erro()`.

### 17.9 Passo 8 — apresentar

```ng
Graphics.Atualizar()
```

1. O backend apresenta o framebuffer:
   - `x11`: `XPutImage`;
   - `win32`: `StretchDIBits`;
   - `terminal`: ANSI truecolor/ASCII;
   - `null`: apenas conta o quadro.
2. Eventos pendentes são coletados (teclado/mouse/fechar).
3. `Quadro()` incrementa, `FPS()`/`Tempo()` são atualizados.
4. Se `NG_NEXUS_MAX_QUADROS` estiver definido, fecha sozinho ao atingir o
   limite (modo headless/CI).

### 17.10 Passo 9 — fechar

```ng
Graphics.Fechar()
```

1. `ng_nexus_fechar()` encerra o backend e libera a superfície.
2. Estado → `FECHADO`; uma nova `Configurar`/`Abrir` é permitida.
3. Se o programa esquecer de fechar, `atexit(ng_nexus_shutdown)` limpa tudo de
   forma idempotente.

> **Threads:** toda a API deve ser chamada pela thread do interpretador (Core 0),
> pois X11/Win32 exigem a thread que criou a janela. O contexto usa mutex
> recursiva por segurança.

### 17.11 Exemplo completo comentado

```ng
Importar @graphics

Graphics.Configurar(640, 480, "Tim-tim por tim-tim", "auto")  # valida + guarda config
Graphics.Abrir()                                               # aloca framebuffer + backend

Logo = Graphics.TexturaCarregar("docs/assets/nexus-core.png")  # PNG -> textura
Print Graphics.TexturaDimensoes(Logo)

Enquanto Graphics.Aberto() [
    Graphics.Limpar("preto")            # cor (+ z-buffer se 3D)
    Graphics.Desenhar(Logo, 55, 0)      # blit da textura
    Graphics.Texto(20, 440, "Nexus Core", "branco", 2)
    Graphics.Retangulo(20, 400, 600, 4, "azul")
    Graphics.Atualizar()                # apresenta + eventos + FPS
]

Graphics.Fechar()                       # libera backend/superfície
```

---

## 18. A marca Nexus Core (`202490_edit.jpg`)

<p align="center">
  <img src="docs/assets/nexus-core.png" alt="Nexus Core — By grupo kaliax. Linguagem de Programação NG, motor gráfico." width="300">
</p>

A arte oficial do motor — **“Nexus Core · By grupo kaliax · Linguagem de
Programação NG, motor gráfico”** — faz parte da identidade visual do projeto.
O arquivo original é `202490_edit.jpg` (JPEG 531×554).

Como o carregador do Nexus Core lê **PNG/BMP/TGA/PPM** e **não lê JPEG**, a
versão usada pelo motor é `docs/assets/nexus-core.png`, gerada a partir do
original:

```bash
convert 202490_edit.jpg docs/assets/nexus-core.png   # ImageMagick
# ou: magick 202490_edit.jpg docs/assets/nexus-core.png
```

O PNG mantém as dimensões 531×554 e é carregado como qualquer textura:

```ng
Importar @graphics

Graphics.Configurar(531, 554, "Nexus Core", "auto")
Graphics.Abrir()

Logo = Graphics.TexturaCarregar("docs/assets/nexus-core.png")
Se Logo == 0 [
    Print "Falha ao carregar o logo: " + Graphics.Erro()
] Senao [
    Graphics.Limpar("preto")
    Graphics.Desenhar(Logo, 0, 0)
    Graphics.Atualizar()
    Graphics.SalvarFrame("nexus-core-frame.png")
]

Graphics.Fechar()
```

- `TexturaCarregar` devolve `0` em caso de falha; detalhes em `Graphics.Erro()`.
- `TexturaDimensoes(Logo)` retorna `{largura, altura}` (aqui 531×554).
- `SalvarFrame` grava o quadro atual em PPM/BMP/TGA/PNG.
- Para usar a arte como ícone de janela/asset de jogo, basta referenciar o PNG.

A imagem também aparece no topo deste documento, no `README.md` e na seção 19 da
`DOCUMENTACAO.md`, identificando publicamente o motor gráfico da NG.
