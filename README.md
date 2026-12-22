# NG (Next Generation) Language

> 📘 **Documentação completa da linguagem**: [`DOCUMENTACAO.md`](DOCUMENTACAO.md)
>
> 🎨 **Motor gráfico (Nexus Core)**: [`NG-GRAPHICS.md`](NG-GRAPHICS.md)
>
> 🎬 **Editor 3D da NG**: [`EDITOR.md`](EDITOR.md) · [atalhos](ATALHOS_EDITOR.md)

<p align="center">
  <img src="docs/assets/nexus-core.png" alt="Nexus Core — motor gráfico da NG" width="260">
</p>

Linguagem de programação independente, com identidade sintática própria, interpretador nativo, AST modular e CLI construído em **C puro (padrão ISO C11)**. A versão atual é a **NG 4.3**, que adiciona **JIT ligado por padrão**, **criptografia OpenPGP (X25519+HKDF+AES-GCM + HMAC-SHA256)** e **rasterização 3D no Direct3D 10** ao motor gráfico **Nexus Core**, mantendo tudo da 4.2 (VM de bytecode, Editor 3D, GPU Vulkan/OpenGL ES e retrocompatibilidade).

---

## Novidades da versão 4.3

A versão 4.3 mantém a retrocompatibilidade com a 4.2 e adiciona:

- **JIT ligado por padrão**: o JIT nativo (estratégia W^X:
  `PROT_READ|PROT_WRITE` → `mprotect` → `PROT_READ|PROT_EXEC`) está ativado
  por padrão em plataformas aarch64. Para desativar: `NG_JIT_DISABLE=1`.
  Em Android/Termux, se `mprotect` falhar, o JIT recua para o interpretador
  sem matar o processo. Use `NG_JIT_DEBUG=1` para ver mensagens de status.
- **Criptografia de ponta a ponta no módulo `@cripto`**:
  `Cripto.OpenPGPGerarPar()`, `Cripto.OpenPGPCifrar()`,
  `Cripto.OpenPGPDecifrar()` (X25519 key agreement + HKDF-SHA256 +
  AES-GCM), e `Cripto.HMACAssinar()`/`Cripto.HMACVerificar()`
  (HMAC-SHA256). Sem qualquer dependência externa (tudo puro C11).
- **Rasterização 3D no Direct3D 10**: `src/nexus/ng_nexus_gpu_d3d10.c` com
  loader dinâmico via `LoadLibraryA`/`GetProcAddress` (`d3d10.dll` +
  `d3dcompiler_47.dll`), dispositivo HARDWARE com fallback WARP, shaders HLSL
  SM4.0, VBO por malha, MRT cor+depth e readback para o framebuffer/z-buffer
  CPU. `NG_NEXUS_RENDERIZADOR=d3d10` seleciona o backend; fallback honesto
  para CPU com aviso em `Graphics.Erro()`.
- **Nova biblioteca padrão `libs/d3d10/`**: `D3D10.*` namespace com `Disponivel`,
  `Inicializar`, `Camera`, `Projecao`, `Luz`, `Ambiente`, `Limpar`, `Cubo`,
  `Esfera`, `Cilindro`, `Plano`, `Engrenagem`, `Desenhar`, `Atualizar`, `Fechar`.
- **Correção OpenGL ES 2.0**: exigência de `GL_OES_depth_texture` para
  sincronização de profundidade CPU↔GPU; sem a extensão, a rasterização GPU é
  desativada com aviso honesto e o 3D cai para CPU.
- **Variável de ambiente `NG_NEXUS_GLES_VERSION=2|3`** para forçar a versão do
  contexto EGL/GLES (útil para testes).
- **Versão 4.3** nos headers (`NG_VERSION`, `NG_REPL_VERSION`,
  `NG_NEXUS_VERSAO`), CLI, REPL e `@info`.

---

## Novidades da versão 4.2

A versão 4.2 mantém a retrocompatibilidade com a 4.1 e adiciona:

- **OOP estilo Lua na linguagem**: tabelas `{}`, métodos `obj:metodo()`,
  `Funcao Classe:metodo()`, metatabelas (`setmetatable`, `__index`,
  `__newindex`, `__call`) via `Importar @objeto`; igualdade de tabelas por
  identidade.
- **Materiais estilo Blender no Nexus Core**: tipos `principled`, `difuso`,
  `brilho`, `vidro`, `metal`, `translucido`, `emissivo`, `subsuperficie`,
  `toon`, `sheen`, `clearcoat`, `refracao` e parâmetros (metalico,
  rugosidade, ior, alfa, transmissao, emissao, ...) — nomes antigos
  continuam válidos.
- **Módulo de áudio `@audio`** (`@som`, `@sound`): toca arquivos com o backend
  nativo do sistema (Termux:API no Android; ALSA/PulseAudio no Linux), gera
  WAV, fala texto (TTS) e grava pelo microfone quando disponível.
- **`print` minúsculo** agora é aceito como `Print` (bug do REPL: antes virava
  variável e nada era impresso).
- **Versão 4.2** em CLI, REPL, `@info`, headers e documentação.

A versão 4.1 reúne o trabalho mais recente do projeto. Resumo do que mudou:

- **Bytecode com cobertura ampliada.** Novos opcodes para `Importar`, arrays,
  índices, acesso/campos de tabela, chamadas de método, `Loop`, incremento e
  soma de variáveis. Mais programas executam direto na VM, com a AST ainda como
  **fallback seguro**. Para forçar a AST: `NG_USE_BYTECODE=0`.
- **JIT ligado por padrão.** O JIT nativo (estratégia W^X:
  `PROT_READ|PROT_WRITE` → `mprotect` → `PROT_READ|PROT_EXEC`) está
  ativado por padrão em plataformas aarch64. Para desativar:
  `NG_JIT_DISABLE=1 ng programa.ng`. Em Android/Termux, se `mprotect`
  falhar, o JIT recua para o interpretador sem matar o processo.
- **Strings com refcount e inline caches de variáveis.** Redução de alocações e
  de buscas em escopo. O benchmark completo caiu de ~5,35 s para a faixa de
  ~3,05–3,10 s neste ambiente, sem alterar a semântica.
- **Editor 3D completo em NG** (`editor.ng`): viewport, outliner, inspector,
  gizmo, modo de edição de malha (extrusão, chanfro, loop cut, bridge),
  modificadores, luzes, sombras, física, animação e `cena.json`.
- **Motor gráfico Nexus Core 4.1.** Agora são **84 funções nativas**
  `Graphics.*`: janela, ciclo de frame, primitivas 2D, cores, texto, texturas,
  imagens (PPM/BMP/TGA/PNG), eventos/input, FPS/tempo, câmera, viewport e 3D.
- **Recursos 3D voltados ao editor:** `LuzSol3D`, `Ambiente3D` com intensidade,
  `Sombra3D` com resolução, `Gizmo3D`, `LuzPonto3D`, `LuzSpot3D`,
  `LuzesLimpar3D`, `EstadoSalvar`/`EstadoRestaurar`, `Roda` e botão do meio.
- **Canvas 3D por software.** Rasterizador de triângulos com z-buffer, câmera
  look-at, projeção perspectiva/ortográfica, luz Lambert e malhas prontas
  (cubo, esfera, cilindro, plano, engrenagem), coexistindo com o 2D.
- **GPU Vulkan/OpenGL ES/Direct3D 10.** Seleção explícita por backend
  (`"vulkan"`, `"opengl"`, `"d3d10"`, `"auto"`, `"cpu"`), caminhos offscreen com
  render-to-texture e fallback honesto para CPU (`d3d10` em Windows).
- **Backends de saída:** `null` (headless), `x11`, `win32` e `terminal`
  (ANSI/ASCII), com seleção automática e fallback.
- **Erro oficial** `NG-701` (`NG_ERR_FATAL`, erro fatal) unifica as falhas do
  subsistema gráfico.
- **Versão unificada em 4.1** em CLI, REPL, `@info`, headers e documentação.

---

## 1. Estrutura do Projeto

```
oi/
├── Makefile                # Build automatizado para Linux/Android/Windows
├── editor.ng               # Editor de cenas 3D escrito em NG
├── editor_com_grade.ng     # Variante do editor com grade comentada
├── EDITOR.md               # Documentação do editor 3D
├── ATALHOS_EDITOR.md       # Referência rápida de atalhos
├── include/                # Cabeçalhos da arquitetura C11
│   ├── ng.h
│   ├── ng_lexer.h          # Análise léxica e tokens próprios
│   ├── ng_parser.h         # Análise sintática com blocos [...]
│   ├── ng_ast.h            # Árvore Sintática Abstrata (AST)
│   ├── ng_value.h          # Sistema unificado de tipos e valores
│   ├── ng_runtime.h        # Tabelas de símbolos e escopos
│   ├── ng_interpreter.h    # Avaliador e runtime nativo
│   ├── ng_bytecode.h       # VM de bytecode (opcodes e chunk)
│   ├── ng_nexus.h          # API pública do motor gráfico Nexus Core
│   ├── ng_error.h          # Códigos de erro NG-XXX
│   ├── ng_module.h         # Resolução em NG-modulos/
│   └── ng_n3cache.h        # Cache N3 e integridade
├── src/                    # Implementações em C11
│   ├── main.c              # CLI "ng"
│   ├── lexer.c
│   ├── parser.c
│   ├── ast.c
│   ├── value.c
│   ├── runtime.c
│   ├── interpreter.c
│   ├── ng_bytecode.c       # Compilador AST→bytecode + VM
│   ├── ng_graphics_module.c# Módulo nativo @graphics (84 funções)
│   ├── nexus/              # Nexus Core: render 2D/3D, GPU, imagem, backends
│   ├── repl.c
│   ├── ng_process.c
│   ├── ng_dependency.c
│   └── ng_interop.c
├── docs/assets/            # Marca Nexus Core (PNG/JPEG)
├── NG-modulos/             # Módulos centrais da linguagem
└── testes/                 # Bateria de programas .ng
    ├── 01_ola_mundo.ng
    ├── 02_variaveis.ng
    ├── 03_g_y.ng
    ├── 04_condicoes.ng
    └── 05_funcoes.ng
```

---

## 2. Como Compilar no Termux / Linux

Para compilar o binário `ng`:

```bash
make
```

O `Makefile` usa **clang** por padrão (para sobrescrever: `make CC=gcc`) e inclui
os fontes do motor em `src/nexus/`. Para compilar manualmente:

```bash
clang -Wall -Wextra -std=c11 -O2 -Iinclude \
  $(find src -name '*.c') -o bin/ng -lm -lpthread -lz -ldl
```

---

## 3. Comandos do CLI

```bash
# Iniciar o REPL interativo (sem argumentos)
./bin/ng

# Exibir versão e ajuda
./bin/ng versao
./bin/ng ajuda

# Executar programas NG — sem precisar digitar "executar"
./bin/ng testes/01_ola_mundo.ng
./bin/ng testes/01_ola_mundo        # procura 'testes/01_ola_mundo.ng'
./bin/ng exe testes/01_ola_mundo.ng # execução explícita (alias de 'executar')
./bin/ng executar testes/01_ola_mundo.ng           # forma canônica
./bin/ng executar testes/01_ola_mundo.ng --subinterpreter  # flags preservadas

# Verificar sintaxe sem executar
./bin/ng verificar testes/01_ola_mundo.ng

# Instalar dependência (alias 'i' de 'independencia install')
./bin/ng i meu-pacote

# Executar bateria de testes completa
make test        # testes principais + atalhos da CLI
make test-all    # + loop, sqlite, json, print e CLI (testes/test_cli.sh)
```

A CLI resolve os argumentos nesta ordem: **comandos e flags** (`versao`,
`ajuda`, `executar`, `i`, …) → **arquivos NG** (`ng prog.ng` ou `ng prog`) →
**REPL** (somente quando chamado sem argumentos).

### REPL interativo

Executar `ng` sem argumentos inicia o REPL nativo (equivalente ao `lua` do
Lua). Em mounts `/storage` com `noexec`, use o wrapper do projeto:

```bash
bash ng.sh          # inicia o REPL NG
bash ng.sh executar testes/01_ola_mundo.ng
```

Ou copie o binário para um diretório executável:

```bash
cp bin/ng "$PREFIX/tmp/ng" && chmod +x "$PREFIX/tmp/ng"
"$PREFIX/tmp/ng"
```



- O escopo global é persistente: variáveis e funções definidas continuam
  disponíveis nas linhas seguintes.
- Blocos multilinhas são lidos automaticamente enquanto houver `[` ou `(`
  abertos, usando o prompt secundário `>> `.
- `sair`, `exit` ou `Ctrl+D` encerram a sessão.
- Erros de léxico, sintaxe ou execução são exibidos sem encerrar o REPL.

```text
NG v4.3
REPL interativo. Digite 'sair' ou Ctrl+D para encerrar.
> Nome = "Miguel"
> Funcao Saudacao(N) [
>> Print N
>> ]
> Saudacao(Nome)
Miguel
> sair
```

### Independência — gerenciador de dependências

```bash
# Instalar por nome, URL Git ou URL comum (alias direto: 'ng i')
ng i meu-pacote
ng independência install meu-pacote
ng des i https://github.com/usuario/repositorio.git
ng des i https://exemplo.com/pacote.ng

# Instalação global (PREFIX/lib/ng/modulos) com -g
ng independência install meu-pacote -g

# Remover e listar
ng independência desinstalar meu-pacote
ng des des meu-pacote
ng independência list
ng des list
```

Todas as operações atualizam `Independência.txt.ng` no diretório atual, com
nome, origem, URL, versão, escopo (local/global), status e caminho instalado.
Pacotes globais passam a ser encontrados por `Importar @nome`.

### Interoperabilidade NG ↔ Lua, Python e Go

O módulo nativo `@interop` executa código nas três linguagens e troca valores
usando JSON (`NG_INPUT` → processo → JSON de volta para a NG):

```text
Importar @interop

Print Interop.Python("print('ola do python')")
Print Interop.Lua("print('ola da lua')")

Dobro = Interop.Trocar("python", "import json,os\nv=json.loads(os.environ['NG_INPUT'])\nprint(json.dumps({'valor': v*2}))", 21)
Print Dobro.valor
```

Também existem `Interop.Executar(lang, code)`, `Interop.ParaJSON(valor)`,
`Interop.ParaNG(json)` e o módulo legado `MyLanguage.Go(code)`.

### Loop, listas e Print inteligente

```text
Nomes = ["Carlos", "Renato", "Ângela", "Maria"]

Loop Nome in Nomes [
    Print Nome
]

Print Nomes        # imprime um elemento por linha
Vazia = []         # lista vazia (Loop nao executa o bloco)
```

- `Loop <variavel> in <lista> [ ... ]` percorre automaticamente todos os
  elementos; a variável existe apenas durante o loop e seu valor anterior é
  restaurado ao final (escopo correto, inclusive em loops aninhados).
- Listas aceitam strings, números, UTF-8 e podem ser vazias.
- `Print` de uma lista mostra cada elemento em uma linha; `Print` de uma tabela
  comum mostra `chave = valor` linha a linha.

Testes: `bash testes/test_loop.sh bin/ng` (ou `make test-loop`).

### Banco de dados SQLite real (`@sqlite`)

Usa a biblioteca `sqlite3` de verdade (NÃO é simulação). Suporta `.db`,
`.sqlite`, `.sqlite3` e `:memory:`.

```text
Importar @sqlite
Importar @json

Banco = SQLite("usuarios.db")
Banco.CriarTabela("CREATE TABLE usuarios (id INTEGER PRIMARY KEY, nome TEXT, idade INTEGER)")
Banco.Inserir("usuarios", JSON.Parse("{\"nome\":\"Ana\",\"idade\":30}"))

Usuarios = Banco.Consultar("SELECT * FROM usuarios WHERE idade > ?", [18])
Print Usuarios
Loop U in Usuarios [ Print U.nome ]
```

Operações: `Executar`, `Consultar`, `Inserir`, `Atualizar`, `Excluir`,
`ListarTabelas`, `Estrutura`, `Colunas`, `CriarIndice`, `Iniciar`, `Confirmar`,
`Desfazer`, `Fechar`, `UltimoErro`, `Versao`, `Ajuda`.

Sistema de parâmetros (comandos de biblioteca):

```text
Print Banco.Params("listar")
Print Banco.Params("criar tabela", "CREATE TABLE notas (id INTEGER PRIMARY KEY)")
Print Banco.Params("inserir usuario", "usuarios", JSON.Parse("{\"id\":1}"))
Print Banco.Params("consultar usuarios", "SELECT nome FROM usuarios", [])
Print list("listar")
```

`list(...)` usa a última conexão aberta. Parâmetros desconhecidos retornam
ajuda em vez de falhar silenciosamente. Consultas usam `sqlite3_prepare_v2`
com parâmetros ligados (proteção contra SQL injection). `Excluir` sem `WHERE`
exige confirmação explícita.

SQL suportado é o próprio SQLite: JOIN, LEFT JOIN, GROUP BY, HAVING, ORDER BY,
LIMIT/OFFSET, subconsultas, COUNT/SUM/AVG/MIN/MAX, DISTINCT, LIKE/IN/BETWEEN,
chaves primárias/estrangeiras, índices e transações.

Testes: `bash testes/test_sqlite.sh bin/ng` (ou `make test-sqlite`).

**MySQL:** não implementado. Não há `libmysqlclient` neste ambiente; a
arquitetura já separa drivers por módulo (`@sqlite` ≠ `@mysql`) e o catálogo
`Info.Modulos()` marca `@mysql` como `planejado`.

### JSON completo (`@json`)

`Ler`, `Gravar`, `Validar`, `Parse`, `Stringify`, `Obter`, `Definir`, `Remover`,
`Chaves`, `Tipo`, `Formatar`, `Tamanho`, `Copiar`. Resultados são coleções NG
compatíveis com `Loop` e `Print`.

Testes: `bash testes/test_json.sh bin/ng` (ou `make test-json`).

### Print avançado, Info e diagnósticos

`@format` expõe `Format.Formatar(valor, modo)`, `Format.Imprimir` e
`Format.Modos()`. Existem **64 modos reais**, entre eles: `texto`, `tipo`,
`tamanho`, `numero`, `hex`, `binario`, `json`, `json-indentado`, `csv`,
`markdown`, `xml`, `tabela`, `tabela-compacta`, `tabela-detalhada`,
`tabela-linhas`, `sem-bordas`, `indentado`, `separador`, `prefixo`, `sufixo`,
`titulo`, `cabecalho`, `rodape`, alinhamentos, `largura20`, `quebra`,
`enumerado`, `marcadores`, `progresso`, `status`, `aviso`, `erro`, `sucesso`,
`info`, `debug`, `destaque`, `cores`, `sem-cores`, `resumo`, `estrutura`,
`metadados`, `limite`, `truncado`, `estatisticas`, `tempo` e modos de info.

`@info` fornece `Versao()`, `Linguagem()`, `Runtime()`, `Compilador()`,
`Arquitetura()`, `Sistema()`, `Diretorio()`, `Memoria()`, `Configuracao()`,
`Recursos()`, `Modulos()` e `Tudo()` — todos com dados detectados em runtime.

`@diag` fornece `Condicao()`, `Colecao()`, `Variavel()` e `SQL()`. Com
`NG_DIAG=1`, condições falsas, listas vazias e divisão por zero também emitem
dica automaticamente, sem alterar a lógica do programa.

Testes: `bash testes/test_print.sh bin/ng` (ou `make test-print`).
Suíte completa: `make test-all`.

## 4. Cross-compilação ARM (32 e 64 bits)

```bash
# Requer o pacote Termux ndk-multilib (bionic libc armv7a + aarch64)
apt install ndk-multilib

make -f Makefile.cross
# gera:
#   bin/ng_arm64  -> ELF 64-bit ARM aarch64 (Android)
#   bin/ng_armhf  -> ELF 32-bit ARM EABI5/hard-float (Android)
```

O alvo `arm64` foi executado com sucesso neste ambiente. O binário `armhf`
foi gerado e validado com `file`; não executa neste dispositivo porque o
runtime Android instalado é somente 64-bit (`error: 32-bit instead of 64-bit`).

Nas compilações cruzadas o cliente HTTP libcurl é substituído pelo comando
`curl` externo (`-DNG_NO_CURL`) e o `@sqlite` é marcado como indisponível
(`-DNG_NO_SQLITE`), pois o NDK não fornece libcurl/libsqlite3 para ARM. O build
nativo no Termux (`make`) usa SQLite real e libcurl.

## 5. NG-Graphics / Nexus Core (`@graphics`)

Motor gráfico **nativo C11** integrado ao runtime NG via **Via 3** do Dynamic V,
disponível ao programador através do módulo nativo **`Importar @graphics`** (NG-Graphics).

<p align="center">
  <img src="docs/assets/nexus-core.png" alt="Nexus Core — By grupo kaliax" width="220">
</p>

### O que foi implementado

- **API NG com 84 funções nativas** (`Graphics.*`): janela/configuração, ciclo de
  frames, primitivas (pixel, linha, retângulo, círculo, triângulo, texto), cores,
  texturas/sprites, imagens, eventos/input, FPS/tempo, câmera/viewport e 3D.
- **Renderizador 2D por CPU** (software renderer, blend src-over), fonte bitmap
  embutida gerada por `tools/gerar_fonte.py`, texturas/sprites com escalonamento.
- **Imagens**: leitura PPM/BMP/TGA/PNG e escrita PPM/BMP/TGA/PNG (PNG writer
  próprio). JPEG não é lido pelo motor — converta para PNG antes de carregar.
- **3D por software**: z-buffer, câmera look-at, projeção perspectiva/ortográfica,
  luz Lambert, culling e malhas prontas (cubo, esfera, cilindro, plano, engrenagem).
- **Iluminação e edição 3D**: sol direcional com intensidade, ambiente com
  intensidade, até 16 luzes locais (ponto/spot), mapas de sombra com resolução
  configurável, gizmo de transformação e push/pop de estado de quadro.
- **GPU Vulkan/OpenGL ES**: loader/EGL via `dlopen`, render-to-texture +
  readback, com fallback automático para CPU.
- **Backends**: `null` (headless, sempre presente), `x11` (Linux/Termux), `win32`
  (Windows x64) e `terminal` (ANSI/ASCII); seleção automática, override por
  `NG_NEXUS_BACKEND` e fallback headless.
- **Erro oficial** novo: `NG-701` (`NG_ERR_FATAL`, erro fatal).

### Exemplo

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

### A marca Nexus Core dentro do motor

A imagem oficial do Nexus Core (`docs/assets/nexus-core.png`, derivada de
`202490_edit.jpg`) pode ser carregada como textura e desenhada pelo próprio
motor. Como o carregador lê PNG (e não JPEG), a versão usada pelo engine é o PNG:

```ng
Importar @graphics

Graphics.Configurar(640, 640, "Nexus Core", "auto")
Graphics.Abrir()

Logo = Graphics.TexturaCarregar("docs/assets/nexus-core.png")
Print Graphics.TexturaDimensoes(Logo)   # largura/altura do logo

Graphics.Limpar("preto")
Graphics.Desenhar(Logo, 55, 43)
Graphics.Atualizar()
Graphics.SalvarFrame("nexus-frame.png")
Graphics.Fechar()
```

### Editor 3D (`editor.ng`)

O editor de cenas 3D é um programa NG que usa a API `Graphics.*` e serve como
demonstração completa do Nexus Core 4.2.

```bash
./bin/ng executar editor.ng
```

Recursos principais:

- viewport 3D com câmera orbital, grade e chão;
- outliner, inspector e toolbar responsivos;
- criação de cubo, esfera, cilindro, plano, retângulo e luzes (ponto/sol/spot);
- transformações G/R/S, gizmo de eixos e alças de arrasto;
- modo de edição de malha com vértice/aresta/face, extrusão, chanfro,
  loop cut e bridge de loops;
- modificadores (espelho X/Y/Z, array em X, reset);
- iluminação global, sombras, física simples e animação por keyframes;
- salvamento/carregamento em `cena.json` e desfazer/refazer.

Documentação completa: **[EDITOR.md](EDITOR.md)** · atalhos:
**[ATALHOS_EDITOR.md](ATALHOS_EDITOR.md)**.

### Comandos / testes

```bash
make test-graphics   # bash testes/test_graphics.sh (headless, backend null)
make test-all        # suíte completa
# headless:
NG_NEXUS_BACKEND=null NG_NEXUS_MAX_QUADROS=60 ./bin/ng executar exemplos/graficos_basico.ng
```

Detalhes completos (arquitetura, API, dependências, limitações, fase de evolução):
**[NG-GRAPHICS.md](NG-GRAPHICS.md)**.

## 6. Otimização radical da estrutura original

Nenhuma funcionalidade foi removida. As mudanças foram:

- Build: `-Os -flto`, seções separadas, `--gc-sections`, strip e remoção de
  tabelas de unwind. `CC=clang` é usado explicitamente (o wrapper `cc` deste
  ambiente gerava um binário com comportamento diferente com LTO).
- Lexer: literais numéricos não alocam mais texto (`strtod` direto do source).
- Parser: texto dos tokens é transferido para a AST sem `strdup` e liberado
  após o parse (`ng_parser_cleanup()`), eliminando um vazamento por token.
- Runtime: `ng_env_new()` deixou de alocar um `NGTable` separado só para copiá-lo.
- CLI: registro de módulos nativos é feito apenas quando há execução/REPL,
  acelerando `versao`, `ajuda` e `limpar-cache`.
- Avisos de redefinição de `_GNU_SOURCE` eliminados.

Benchmarks reais neste ambiente (valores variam com carga/thermal):

```text
Tamanho do executável: 194.288 B -> 132.808 B  (-31,6%)
Benchmark 3 execuções (2M iterações): 2,066 s -> 1,792 s  (~-13%)
RSS reportado: ~5.000 KiB -> ~4.780 KiB
```

Comandos:

```bash
make          # build nativo otimizado
make bench    # benchmark longo (2M iterações)
make test-all # suíte completa
```

Para comparar com o build antigo:

```bash
make OPT_LEVEL=-O2 LTO= bench
```

---

## 7. Licença

A NG é distribuída sob a **Licença MIT**. O texto completo está em
[`LICENSE`](LICENSE).

Em resumo: você pode usar, copiar, modificar, publicar, distribuir e vender o
software, desde que mantenha o aviso de copyright e a permissão. O software é
fornecido **“como está”**, sem garantias. O crédito é do criador do projeto:

**Miguel Antonio Olicruvinel (Migu3873378373737)** — Grupo Kaliax.
