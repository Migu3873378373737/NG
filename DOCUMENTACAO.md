# 📘 Documentação Oficial da Linguagem **NG (Next Generation)**

> **Linguagem de programação independente**, com identidade sintática própria,
> interpretador nativo escrito em **C puro (padrão ISO C11)**, AST modular e CLI
> próprio.

**Versão atual do engine:** `NG Language Engine v4.4 (C11 Native Runtime)`

> 🎬 **Editor 3D**: [`EDITOR.md`](EDITOR.md) · atalhos em
> [`ATALHOS_EDITOR.md`](ATALHOS_EDITOR.md).

---

## 📑 Sumário

1. [O que é a NG?](#1-o-que-é-a-ng)
2. [Instalação](#2-instalação)
   - [2.1 Pré-requisitos comuns](#21-pré-requisitos-comuns)
   - [2.2 Linux](#22-linux)
   - [2.3 Termux (Android)](#23-termux-android)
   - [2.4 Docker](#24-docker)
   - [2.5 Windows (sem PowerShell)](#25-windows-sem-powershell)
3. [Compilação](#3-compilação)
4. [CLI do binário `ng`](#4-cli-do-binário-ng)
5. [Como a NG funciona — instrução por instrução (tim-tim por tim-tim)](#5-como-a-ng-funciona--instrução-por-instrução-tim-tim-por-tim-tim)
6. [Referência de sintaxe](#6-referência-de-sintaxe)
7. [Tipos e valores](#7-tipos-e-valores)
8. [Variáveis, escopos e funções](#8-variáveis-escolos-e-funções)
9. [Módulos nativos](#9-módulos-nativos)
10. [Bibliotecas e superfícies de API](#10-bibliotecas-e-superfícies-de-api)
11. [Códigos de erro](#11-códigos-de-erro)
12. [REPL interativo](#12-repl-interativo)
13. [Dynamic V, N3 Cache, JIT e Backend Lua](#13-dynamic-v-n3-cache-jit-e-backend-lua)
14. [Testes](#14-testes)
15. [Desempenho e otimizações](#15-desempenho-e-otimizações)
16. [Exemplos completos](#16-exemplos-completos)
17. [Perguntas frequentes](#17-perguntas-frequentes)
18. [NG-Graphics (Nexus Core) — motor gráfico](#18-ng-graphics-nexus-core--motor-gráfico)
19. [O que mudou na versão 4.1](#19-o-que-mudou-na-versão-41)
20. [Editor 3D (`editor.ng`)](#20-editor-3d-editorng)
21. [Licença](#21-licença)

---

## 1. O que é a NG?

A **NG** é uma linguagem de programação *full-stack* em construção, com:

- **Identidade sintática própria**: palavras reservadas em português/inglês
  (`Print`, `G`, `Y`, `Se`, `Senao`, `Enquanto`, `Loop`, `Funcao`, `Importar`),
  blocos delimitados por `[ ... ]`, retorno semântico via `Y`, canal de saída
  via `G`.
- **Interpretador nativo em C11** (padrão ISO C11), sem runtime de script
  embutido: lexer, parser, AST, runtime de valores e interpretador escritos em
  C puro. O build usa `clang` com otimização `-Os`, LTO e `--gc-sections`.
- **AST modular**: cada nó da árvore é um tipo próprio (`NG_AST_*`), permitindo
  extensão sem reescrever o interpretador.
- **CLI próprio** (`ng`) com subcomandos: `executar`, `verificar`, `compilar`,
  `limpar-cache`, `dynamicv`, `independencia`, `versao`, `ajuda`.

### 1.1 Conceitos centrais

| Conceito | Significado |
|---|---|
| **`Print <expr>`** | Imprime o valor de `<expr>` (ou o valor inteligente de listas/tabelas). |
| **`Y`** | Registrador semântico especial: guarda o valor de retorno da função corrente. |
| **`G [expr]`** | Imprime `Y` (se não receber argumento) ou o valor de `<expr>`. É o canal de saída. |
| **`[ ... ]`** | Bloco de instruções (substitui `begin/end`). Pode ser fechado por `]` ou por `fim`. |
| **`Se <cond> [ ... ] Senao [ ... ]`** | Condicional com bloco `[ ... ]` ou `fim`. |
| **`Enquanto <cond> [ ... ]`** | Laço `while` com bloco `[ ... ]` ou `fim`. |
| **`Loop <var> in <lista> [ ... ]`** | Iteração sobre lista com `[ ... ]` de corpo. |
| **`Funcao Nome(params) [ ... ]`** | Definição de função; corpo em blocos `[ ... ]` ou `fim`. |
| **`Importar @modulo [como Alias]`** | Carrega módulo nativo ou de código (`libs/<modulo>/index.ng`, `NG-modulos/<modulo>/index.ng` ou pacote global). |

---

## 2. Instalação

### 2.1 Pré-requisitos comuns

Independente do sistema, o build do engine NG precisa de:

- **Compilador C11**: `clang` (recomendado) ou `gcc`;
- **`make`**;
- **Bibliotecas opcionais detectadas automaticamente** (o build degrada com
  `-DNG_NO_CURL`, `-DNG_NO_SQLITE`, `-DNG_NO_SODIUM` quando ausentes):
  - `libcurl` → cliente HTTP nativo (`@http`);
  - `libsqlite3` → módulo `@sqlite` (SQLite real);
  - `openssl` → TLS/HTTPS (`@https`);
  - `libsodium` → XEdDSA / Curve25519 (`@wacore`, `@cripto`);
  - `lua5.4` (+ `liblua5.4-dev`) → Core 1 do Dynamic V / backend Lua.

### 2.2 Linux

```bash
sudo apt update
sudo apt install clang make libcurl4-openssl-dev libsqlite3-dev \
     libssl-dev lua5.4 liblua5.4-dev

git clone <url-do-repositorio> ng
cd ng
make
./bin/ng executar testes/01_ola_mundo.ng
```

### 2.3 Termux (Android)

```bash
pkg update && pkg upgrade
pkg install clang make libcurl libsqlite openssl lua5.4

# dentro do projeto NG:
git clone <url-do-repositorio> ng
cd ng
make

# /storage costuma estar com noexec no Termux: usar o wrapper bash ng.sh
bash ng.sh executar testes/01_ola_mundo.ng
# ou copiar o binario para um diretorio executavel:
cp bin/ng "$PREFIX/tmp/ng" && chmod +x "$PREFIX/tmp/ng"
"$PREFIX/tmp/ng" executar testes/01_ola_mundo.ng
```

O **JIT** está ativado por padrão em todas as plataformas (aarch64). Para
desativar: `NG_JIT_DISABLE=1 ng programa.ng`. Para forçar recuo ao
interpretador: `NG_JIT_BYPASS=1 ng programa.ng`.

O JIT usa a estratégia **W^X** (Write XOR Execute): aloca memória
`PROT_READ|PROT_WRITE`, gera o código de máquina, então chama `mprotect` para
mudar para `PROT_READ|PROT_EXEC` antes de executar. Isso evita problemas de
segurança e incompatibilidade em ambientes onde `mmap` com `PROT_EXEC` simultâneo
é bloqueado (ex.: Android/Termux com SELinux).

Em Android/Termux, se `mprotect(RW→RX)` falhar, o JIT recua automaticamente para
o interpretador sem matar o processo. Use `NG_JIT_DEBUG=1` para ver mensagens de
status do JIT.

O bytecode é o caminho alternativo padrão; use `NG_USE_BYTECODE=0` para forçar a AST.

### 2.4 Docker

**Dockerfile** (na raiz do projeto):

```dockerfile
FROM ubuntu:24.04

RUN apt-get update && apt-get install -y --no-install-recommends \
        clang make \
        libcurl4-openssl-dev libsqlite3-dev \
        libssl-dev lua5.4 liblua5.4-dev

WORKDIR /src
COPY . .
RUN make

ENTRYPOINT ["./bin/ng"]
```

**Build e execução:**

```bash
docker build -t ng .
docker run --rm -v "$PWD":/src -w /src ng executar testes/01_ola_mundo.ng
docker run --rm -i -t ng --backend=lua testes/01_ola_mundo.ng
```

### 2.5 Windows (sem PowerShell)

A NG **não requer PowerShell**: basta usar um terminal baseado em **bash**
(MSYS2 / MSYS2 mingw64 ou Git Bash com toolchain MinGW) e os comandos normais
do `make`.

```bash
# 1. Instale o MSYS2 (https://www.msys2.org) e abra o terminal "MSYS2 mingw64"
pacman -Syu
pacman -S mingw-w64-x86_64-clang mingw-w64-x86_64-make mingw-w64-x86_64-gcc

# 2. Copie/clone o projeto e compile:
cd /c/Users/seu_usuario/ng
make CC=x86_64-w64-mingw32-gcc

# 3. Execute:
./bin/ng executar testes/01_ola_mundo.ng
```

> **Nota:** o Makefile detecta automaticamente OpenSSL/libcurl/SQLite/Lua.
> Nos pacotes do MSYS2 os caminhos podem diferir; se alguma lib não for
> encontrada o build simplesmente usa os *fallbacks* (`-DNG_NO_CURL`,
> `-DNG_NO_SQLITE`, etc.), continuando o build sem elas.

---

## 3. Compilação

### 3.1 Build nativo (Linux / Termux)

```bash
make
# gera: bin/ng
```

### 3.2 Build alternativo manual

```bash
clang -Wall -Wextra -std=c11 -O2 -Iinclude src/*.c -o bin/ng -lm -lpthread -lz
```

### 3.3 Cross-compilação ARM (Termux + NDK)

```bash
apt install ndk-multilib
make -f Makefile.cross
# gera:
#   bin/ng_arm64  -> ELF 64-bit ARM aarch64 (Android)
#   bin/ng_armhf  -> ELF 32-bit ARM EABI5/hard-float (Android)
```

No cross-build o cliente HTTP libcurl é substituído pelo comando `curl`
externo (`-DNG_NO_CURL`) e o `@sqlite` é desativado (`-DNG_NO_SQLITE`).

### 3.4 Flags de otimização

```bash
make OPT_LEVEL=-O2 LTO= bench     # build alternativo de referencia
make bench                        # benchmark longo (2M iteracoes)
```

---

## 4. CLI do binário `ng`

Ordem de resolução dos argumentos: **comandos/flags → arquivos NG → REPL**.

```bash
ng                     # sem argumentos -> REPL interativo
ng versao             # versao do runtime
ng ajuda              # ajuda

# Execução de arquivos: nenhuma palavra-chave é obrigatória
ng arquivo.ng          # executa direto (atalho de 'ng executar arquivo.ng')
ng arquivo             # procura 'arquivo.ng' e executa
ng exe arquivo.ng      # execução explícita (alias de 'executar')
ng executar arquivo.ng # forma canônica
ng executar arquivo.ng --subinterpreter   # flags preservadas
ng executar arquivo.ng --backend=lua      # ou NG_BACKEND=lua

ng verificar arquivo.ng   # valida sintaxe sem executar
ng compilar arquivo.ng    # valida + prepara cache N3
ng limpar-cache
ng dynamicv status
ng dynamicv cache
ng dynamicv limpar
ng dynamicv diagnostico
ng i <pacote|URL> [-g]                 # alias de 'independencia install'
ng independencia install <pacote|URL> [-g]
ng independencia desinstalar <pacote|URL>
ng independencia list
ng des i <pacote>      # alias
ng des des <pacote>    # alias
```

Regras de precedência (todas testadas em `testes/test_cli.sh`):

1. **Comandos e flags** vencem: `ng versao` mostra a versão mesmo que exista um
   `versao.ng` no diretório; `ng --xyz` reporta "flag desconhecida".
2. **Arquivos NG**: `ng prog.ng` executa o arquivo (erro NG-002 se não existir);
   `ng proga` tenta `proga.ng` e, se não houver, informa comando desconhecido.
   Diretórios não são tratados como programas.
3. **REPL** só no chamado sem argumentos (`ng`).

Exemplos:

```bash
ng testes/01_ola_mundo.ng
ng testes/01_ola_mundo
ng exe testes/01_ola_mundo.ng
ng executar testes/01_ola_mundo.ng
ng verificar testes/02_variaveis.ng
ng dynamicv status
```

---

## 5. Como a NG funciona — instrução por instrução (tim-tim por tim-tim)

A documentação pede para explicar **"tim-tim por tim-tim"** como a linguagem
funciona: ou seja, o ciclo completo de vida de **uma única instrução**, do ponto
de vista do usuário, até a execução.

### 5.1 Ciclo de uma instrução em um programa (`.ng`)

Para cada instrução (statement) ou expressão do arquivo:

1. **Leitura da entrada** — o conteúdo do arquivo (`read_file`) ou da linha do
   REPL é lido por completo.
2. **Tokenização (Lexer)** — o source vira tokens:
   - ignora espaços, tabs e comentários (`#` ou `//`);
   - reconhece delimitadores (`[ ] ( ) @ . , + - * / % = == != < <= > >=`);
   - strings com aspas simples/duplas e escapes (`\n \t \r \0 \\ \" \'`);
   - números (int/float convertidos direto via `strtod`, sem alocação extra);
   - identificadores (incluindo UTF-8, a partir de byte `>= 0x80`);
   - **palavras reservadas**: `Print`, `G`, `Y`, `Se`, `Senao`, `Enquanto`,
     `Funcao`, `Importar`, `como`, `true`/`Verdadeiro`, `false`/`Falso`,
     `null`/`Nulo`, `fim`/`Fim`, `Loop`, `in` — com variantes que ignoram
     acentuação/case (ex.: `Funcao`, `Função`, `funcao`, `função`).
   - cada token carrega `line`, `column` e flag `space_before` (necessário para
     o REPL e para `[` usado como índice vs. bloco).
3. **Parsing** — o parser consome a sequência de tokens e constrói a **AST**
   (árvore sintática abstrata), com nós como `NG_AST_STMT_PRINT`,
   `NG_AST_STMT_ASSIGN`, `NG_AST_STMT_IF`, `NG_AST_STMT_WHILE`,
   `NG_AST_STMT_LOOP`, `NG_AST_STMT_FUNC`, `NG_AST_STMT_IMPORT`,
   `NG_AST_EXPR_BINARY`, `NG_AST_EXPR_ARRAY`, etc.
4. **FASE PREPARAÇÃO — Dynamic V (N3)** — antes da execução:
   - checagem do **N3 Cache** (HIT/MISS) com cache persistente em disco
     (escrita atômica) — via `ng_dynamicv_prepare_program`;
   - se **MISS**: Core 1 (worker com **Lua embutido**) gera **IR** e aplica
     otimizações semânticas/algebraicas, com **fallback seguro** para o Core 0;
   - se **HIT**: carrega AST compilada do cache.
5. **FASE EXECUÇÃO** — `ng_interp_run_jit`:
   - tenta o **JIT nativo** (`ng_jit_run_program`) somente se habilitado
     (desligado por padrão; `NG_JIT_FORCE=1` liga);
   - **VM de bytecode** (padrão): a AST é compilada uma única vez para um chunk
     linear de instruções e executada pela VM stack-based, com inline cache de
     variáveis (`src/ng_bytecode.c`);
   - se a AST contiver algo fora do subconjunto do bytecode, a compilação
     retorna `NULL` e o runtime usa a AST silenciosamente (`NG_DIAG=1` mostra o
     aviso);
   - **fallback final** para o executor interpretado em C11
     (`execute_statement` / `eval_expression`).
6. **Execução da instrução** — a AST é percorrida:
   - `Print`: avalia a expressão e imprime (via `ng_val_print`, com **Print
     inteligente**: listas imprimem elemento a elemento, tabelas `chave =
     valor`);
   - `Y = <expr>`: grava no registrador semântico da função corrente;
   - `G [expr]`: imprime `Y` ou o valor passado;
   - atribuições atualizam o escopo existente na cadeia ou criam no escopo atual;
   - `Se`/`Enquanto` avaliam condição e executam blocos;
   - `Loop` itera a lista e restaura o escopo da variável;
   - `Funcao` registra a função no escopo global;
   - `Importar` carrega o módulo (nativo via loader ou `.ng` via parser).

### 5.2 Ciclo de uma instrução no REPL (tim-tim por tim-tim)

No REPL, **cada bloco de instruções** (uma linha completa ou um bloco
multilinha) vira um mini-programa:

1. Aparece o prompt `> ` (ou `>> ` quando há bloco `[`/`(` aberto).
2. O REPL lê a linha (buffer com suporte a linhas longas via `fgets` chunks).
3. Faz **scan de profundidade** de `[`/`(` contando strings e ignorando
   comentários — se ainda houver bloco aberto, aguarda a linha seguinte com
   prompt `>> `.
4. Linhas em branco são ignoradas; `sair`/`exit` encerram.
5. Quando o bloco está fechado, o texto é **tokenizado → parseado → executado**
   como um programa.
6. O escopo **global é persistente** entre entradas (variáveis e funções
   continuam disponíveis).
7. Erros de léxico/sintaxe/execução são exibidos **sem encerrar o REPL**.

---

## 6. Referência de sintaxe

### 6.1 Palavras reservadas

| Token | Significado | Exemplo |
|---|---|---|
| `Print` | Imprime valor | `Print "Ola"` |
| `G` | Imprime `Y` ou expressão | `G Y` / `G Resposta.Status` |
| `Y` | Registrador de retorno / variável | `Y = 42` / `Y` |
| `Se` | Condicional | `Se Idade >= 18 [ ... ] Senao [ ... ]` |
| `Senao` | Contrapartida do `Se` | `Senao [ ... ]` |
| `Enquanto` | Laço `while` | `Enquanto X < 10 [ ... ]` |
| `Loop` | Iteração sobre lista | `Loop Item in Nomes [ ... ]` |
| `in` | Palavra de iteração | `Loop Item in Nomes` |
| `Funcao` | Declaração de função | `Funcao Saudacao(Nome) [ ... ]` |
| `Importar` | Importa módulo | `Importar @json` / `Importar @sqlite` |
| `como` | Alias de módulo | `Importar @json como Json` |
| `fim` | Fecha bloco sem `]` | `Funcao F() [ Print 1 ] fim` |
| `true`/`Verdadeiro` | Booleano verdadeiro | `Se Verdadeiro [ ... ]` |
| `false`/`Falso` | Booleano falso | `Se Falso [ ... ]` |
| `null`/`Nulo` | Nulo | `X = Nulo` |

### 6.2 Delimitadores e blocos

- Blocos: `[ ... ]` ou, no fim, a palavra `fim`:

```ng
Se Idade >= 18 [
    Print "Maior"
] Senao [
    Print "Menor"
]

Enquanto Contador <= 3 [
    Print Contador
    Contador = Contador + 1
]

Funcao Inc() [
    Contador = Contador + 1
]
Inc()
Inc()
```

- `[` também serve de **índice** em valores: `Lista[0]`, `Objeto["campo"]`,
  `Texto[1]`. Em condições (`Se`/`Enquanto`/`Loop`) o parser desativa o modo
  índice automaticamente para não confundir `[` de bloco com índice.

### 6.3 Expressões

- Literais: números (`42`, `5.5`), strings (`"texto"`, `'texto'` com escapes),
  booleanos, `null`.
- Listas: `[1, 2, 3]`, `[]`.
- Acesso: `tabela.campo`, `tabela["campo"]`, `lista[0]`, `texto[1]`.
- Chamadas: `Funcao(args)`, `Modulo.Funcao(args)`, `obj.metodo(args)`.
- Operadores: `+ - * / %`, `== != < <= > >=`, concatenação de strings via `+`.

```ng
Resultado = 21 * 2 + 1          # 43
Texto = "Ola" + " Mundo"         # concatenação
Se Lista[0] == 10 [ Print "ok" ] Senao [ Print "erro" ]
```

### 6.4 Comentários

```ng
# comentario de linha
// comentario de linha (aceito)
Print "Ola"   # comentario
```

---

## 7. Tipos e valores

| Tipo | Valores | Observações |
|---|---|---|
| `null` / `Nulo` | nulo | Falsy. |
| `booleano` | `true`/`false`/`Verdadeiro`/`Falso` | Falsy/Truthy. |
| `numero` | `double` (inteiro ou decimal) | Operações aritméticas. Divisão por zero → `0` (com diagnóstico se `NG_DIAG=1`). |
| `string` | texto UTF-8 | Concatenação com `+`. Índice acessa caractere. |
| `tabela` | registro/objeto | Hash table com contagem; usado para JSON, resultados de módulo, etc. |
| `funcao` | função NG | Corpo em AST. |
| `funcao nativa` | função de módulo | Implementada em C (`loader`). |

**Truthy/Falsy** (usados em `Se`, `Enquanto`, `Loop` condições):

- `null` → falso; `false` → falso; `0` → falso;
- string vazia → falso; tabela vazia (`count == 0`) → falso;
- `true`, número != 0, string não vazia, função → verdadeiro.

---

## 8. Variáveis, escopos e funções

- **Escopos**: a NG mantém uma **cadeia de escopos** (`NGEnv` com tabela hash e
  ponteiro para o pai). O escopo global é a raiz; cada chamada de função cria
  um **novo escopo filho**.
- **Atribuição**: `Nome = <expr>` atualiza a variável na cadeia de escopos onde
  ela existe (ex.: variável global acessada dentro da função); caso não exista,
  cria no escopo atual.
- **Escopo de bloco**: blocos não criam escopo novo; variáveis ficam no escopo
  do bloco atual (global na maioria dos casos).
- **`Loop`**: a variável do loop existe apenas durante a iteração e o valor
  anterior é **restaurado** ao final (inclusive em loops aninhados e com erro).
- **`Y` (retorno semântico)**: o valor de retorno da função é o último gravado em
  `Y`. A cada chamada, `Y` é resetado para `null` (retorno deterministico).
- **Funções sem `Y`**: retornam `null`.

```ng
Contador = 0
Funcao Inc() [
    Contador = Contador + 1
]
Inc()
Inc()
Print Contador   # 2
```

### 8.1 Objetos orientados (estilo Lua)

A NG usa o modelo do Lua: **tabela = objeto**, e a herança de métodos vem de
uma **metatabela**. `Importar @objeto` (aliases `@oop`, `@meta`) disponibiliza
`setmetatable`, `getmetatable`, `rawget`, `rawset` e `type` como globais.

- **Tabela literal**: `{ chave = valor, ["chave"] = valor, posicional, ... }`.
  `{}` vazio; `{1, 2, 3}` vira lista (`_is_array` + `length`, índices 0-based).
- **Métodos**: `Funcao Classe.metodo(self, ...)` (self explícito) ou
  `Funcao Classe:metodo(...)` (self implícito, primeiro parâmetro).
- **Chamada de método**: `obj:metodo(args)` equivale a
  `obj.metodo(obj, args)`; o receptor é avaliado **uma única vez**.
- **Herança**: `Classe.__index = Classe` para métodos em instâncias;
  `setmetatable(Classe, { __index = Base })` herda da classe base.
- **`__newindex`**: `t.campo = v` grava na tabela indicada se a chave não
  existir em `t`. **`__call`**: `t(args)` chama `metatable(t).__call(t, args)`.
- **Igualdade**: `==` entre tabelas compara **identidade** (mesma tabela), como
  no Lua.
- **Limitações**: `__index`/`__newindex` como função não são suportados (só
  tabela); ciclos de referência (`Pessoa.__index = Pessoa`) não são coletados
  porque o runtime usa contagem de referência, não GC.

```ng
Importar @objeto

Pessoa = {}
Pessoa.__index = Pessoa

Funcao Pessoa.novo(nome, idade) [
    self = setmetatable({}, Pessoa)
    self.nome = nome
    self.idade = idade
    Y = self
]

Funcao Pessoa:falar() [
    Print "Oi, eu sou " + self.nome
]

Ana = Pessoa.novo("Ana", 30)
Ana:falar()          # Oi, eu sou Ana
Print type(Ana)      # table
```

---

## 9. Módulos nativos

O loader nativo registra módulos com `@` interno (o `@` é removido para achar o
registro). Módulos registrados incluem:

- **Sistema**: `fs`, `path`, `os`, `env`, `process`, `thread`, `logger`, `sys`,
  `audio`/`som`/`sound`.
- **Dados**: `sqlite`, `sqlite3`, `json`, `csv`, `xml`, `yaml`, `toml`, `ini`,
  `cache`, `collections`.
- **Internet**: `http`, `https`, `websocket`, `dns`, `proxy`, `reverse_proxy`,
  `download`, `url`.
- **Programação / utilitários**: `math`, `crypto`, `hash`, `regex`, `time`,
  `date`, `base64`, `hex`, `zlib`, `zip`, `tar`.
- **Dev / integração**: `format`, `print`, `info`, `diag`, `help`, `debug`,
  `test`, `package`, `systeminfo`, `memory`, `interop`, `qr`, `qrcode`,
  `cripto`, `ws`, `zap`, `wacore`, `MyLanguage`, `N3-cache`.

Catálogo completo com status (`real`, `parcial`, `planejado`) via
`Info.Modulos()` / `Info.Tudo()`.

---

## 10. Bibliotecas e superfícies de API

### 10.1 JSON (`@json`)

```ng
Importar @json
Importar @fs

Dados = JSON.Parse("{\"nome\":\"Miguel\",\"idade\":20}")
Print Dados.nome
Serializado = JSON.Stringify(Dados)

Valido = JSON.Validar("{\"ok\":true}")
Tipo = JSON.Tipo("[1,2,3]")

JSON.Definir(Dados[0], "cidade", "São Paulo")
JSON.Obter(Dados[0], "cidade")
JSON.Chaves(Dados[0])
JSON.Remover(Dados[0], "idade")
JSON.Formatar(Dados)

Gravou = JSON.Gravar("saida.json", Dados)
Reidos = JSON.Ler("saida.json")
Tamanho = JSON.Tamanho(Dados)
JSON.Copiar(Dados)
```

### 10.2 SQLite real (`@sqlite`)

```ng
Importar @sqlite
Importar @json

Banco = SQLite(":memory:")
Banco.CriarTabela("CREATE TABLE usuarios (id INTEGER PRIMARY KEY, nome TEXT, idade INTEGER)")
Banco.Inserir("usuarios", JSON.Parse("{\"nome\":\"Ana\",\"idade\":30}"))
Banco.Consultar("SELECT * FROM usuarios WHERE idade > ?", [18])
Banco.Executar("SELECT COUNT(*) AS total FROM usuarios", [])
Banco.Atualizar("usuarios", JSON.Parse("{\"nome\":\"Ana Maria\"}"), "id = ?", [1])
Banco.Excluir("usuarios", "id = ?", [1])
Banco.ListarTabelas()
Banco.Estrutura("usuarios")
Banco.Colunas("usuarios")
Banco.CriarIndice("CREATE INDEX idx ON tabela(coluna)")
Banco.Iniciar()
Banco.Confirmar()
Banco.Desfazer()
Banco.UltimoErro()
Banco.Versao()
Banco.Fechar()
Banco.Params("listar")                       # comandos de biblioteca
Banco.Params("criar tabela", "CREATE TABLE notas (id INTEGER PRIMARY KEY)")
Banco.Params("inserir usuario", "usuarios", JSON.Parse("{\"id\":1}"))
Banco.Params("consultar usuarios", "SELECT nome FROM usuarios", [])
```

### 10.3 Formatação / impressão avançada (`@format`)

- `Format.Formatar(valor, modo)` — **64 modos reais**: `texto`, `tipo`, `tamanho`,
  `numero`, `inteiro`, `hex`, `binario`, `json`, `json-indentado`, `csv`,
  `markdown`, `xml`, `tabela`, `tabela-compacta`, `tabela-detalhada`,
  `tabela-cabecalho`, `tabela-linhas`, `bordas`, `sem-bordas`, `indentado`,
  `tabulado`, `separador`, `prefixo`, `sufixo`, `titulo`, `cabecalho`,
  `rodape`, alinhamentos, `largura20`, `quebra`, `enumerado`, `marcadores`,
  `progresso`, `status`, `aviso`, `erro`, `sucesso`, `info`, `debug`,
  `destaque`, `cores`, `sem-cores`, `resumo`, `estrutura`, `metadados`,
  `paginado`, `limite`, `truncado`, `estatisticas`, `tempo`, e modos de info.
- `Format.Modos()` — lista de modos disponíveis.
- `Format.Imprimir(valor, modo)`.

### 10.4 Informações e diagnóstico (`@info`, `@diag`, `@help`)

```ng
Importar @info
Importar @diag
Importar @help

Print Info.Versao()
Print Info.Linguagem()
Print Info.Runtime()
Print Info.Compilador()
Print Info.Arquitetura()
Print Info.Sistema()
Print Info.Diretorio()
Print Info.Memoria()
Print Info.Configuracao()
Print Info.Recursos()
Print Info.Modulos()
Print Info.Tudo()

Print Diag.Condicao(false)
Print Diag.Colecao([])
Print Diag.Variavel("variavel_inexistente")
Print Diag.SQL()

Print Ajuda.Ajuda()
```

Com `NG_DIAG=1` a NG emite automaticamente dicas (`[NG-407]`) para condições
falsas, listas vazias e divisão por zero, **sem alterar a lógica**.

### 10.5 HTTP (`@http`)

- **Cliente**: `HTTP.Get(url)`, `HTTP.Post(url, dados)`, `HTTP.Put(...)`,
  `HTTP.Patch(...)`, `HTTP.Delete(...)`, `HTTP.Requisicao(...)` — respostas
  com `.Status`, `.Ok`, `.JSON`, `.HTML`, `.Texto`, etc.
- **Servidor**: `Servidor = HTTP()`, rotas com `Servidor.Get/Post/Put/Patch/
  Delete/Use(...)`, handlers `Função(req, res) [ ... ]`, `Servidor.Listen(porta)`.

```ng
Importar @http

Servidor = HTTP()
Servidor.Get("/", Função(req, res) [
    res.HTML("<h1>NG funcionando!</h1>")
])
Servidor.Post("/usuarios", Função(req, res) [
    Dados = req.JSON()
    res.Status(201).JSON(Dados)
])
Servidor.Listen(8080)
```

### 10.6 Cripto / QR / WS / Zap / WACore / Interop

- `@qr`: `QR.Terminal(texto, tamanho)`, `QR.SalvarPNG(caminho, nome, escala) == true`.
- `@crypto` / `@cripto`: SHA-256, XEdDSA, Curve25519.
- `@ws`: WebSocket.
- `@zap`, `@wacore`: superfícies de WhatsApp / núcleo Wide.
- `@interop`: execução de código em Lua/Python/Go e conversão de valores via JSON:

```ng
Importar @interop

Print Interop.Python("print('ola do python')")
Print Interop.Lua("print('ola da lua')")
Dobro = Interop.Trocar("python", "import json,os\nv=json.loads(os.environ['NG_INPUT'])\nprint(json.dumps({'valor': v*2}))", 21)
Print Dobro.valor
```

---

### 10.7 Áudio (`@audio`, `@som`, `@sound`)

Reproduz som usando o áudio nativo do sistema, sem dependências de build:

- **Linux (desktop)**: ALSA via `aplay`, PulseAudio via `paplay`, PipeWire
  via `paplay`/`pw-play`, ou `ffplay`/`mpv`/`play`/`cvlc`.
- **Termux/Android**: o kernel não expõe `/dev/snd` ao Termux; o caminho
  nativo é o **Termux:API** (`pkg install termux-api` + app Termux:API):
  `termux-media-player`, `termux-tts-speak`, `termux-microphone-record`.

| Função | Efeito |
|---|---|
| `Audio.Disponivel()` | verdadeiro se há algum tocador no sistema |
| `Audio.Backends()` | texto com os comandos encontrados (pode ser vazio) |
| `Audio.Tocar(arquivo)` | toca um arquivo (WAV/MP3/OGG...) em segundo plano |
| `Audio.GerarWav(caminho, freq, ms [,volume])` | gera um WAV (PCM 16-bit mono, 44100 Hz) com um tom senoidal |
| `Audio.Tom(freq, ms [,volume])` | gera um tom temporário e toca |
| `Audio.Falar(texto)` | fala o texto (`termux-tts-speak`, `espeak-ng`, `espeak`) |
| `Audio.Parar()` | para a reprodução do `termux-media-player` |
| `Audio.GravarIniciar(arquivo)` / `Audio.GravarParar()` | gravação via `termux-microphone-record` |
| `Audio.Erro()` | último erro do subsistema de áudio |

```ng
Importar @audio
Print Audio.Disponivel()
Audio.GerarWav("tom.wav", 440, 500, 0.5)
Audio.Tocar("tom.wav")
```

A reprodução não bloqueia o programa (fork duplo em POSIX). No Windows o
módulo carrega, mas as funções de som retornam falso com mensagem em
`Audio.Erro()`.

---

## 11. Códigos de erro

| Código | Erro |
|---|---|
| `NG-001` | Erro desconhecido |
| `NG-002` | Arquivo não encontrado |
| `NG-003` | Permissão |
| `NG-101` | Token inválido |
| `NG-103` | Bloco não fechado |
| `NG-104` | Bloco inesperado |
| `NG-106` | Erro de sintaxe |
| `NG-107` | Variável não definida |
| `NG-108` | Tipo inválido no Loop / mismatch |
| `NG-109` | Função não encontrada |
| `NG-110` | Argumentos inválidos |
| `NG-201` | Cache inválido |
| `NG-301` | Módulo não encontrado |
| `NG-504` | Conflito de módulo |
| `NG-501` | Falha no subinterpretador |
| `NG-401`–`NG-405` | Erros SQLite (conexão, query, parâmetro, vazio, módulo) |
| `NG-406` | Erro JSON |
| `NG-407` | Diagnóstico |
| `NG-701` | Erro fatal (NG-Graphics / Nexus Core) |

Formato padrão:

```text
[NG-106] Erro de Sintaxe

Arquivo: testes/x.ng
Linha: 12
Coluna: 3

Descrição:
...

Sugestão:
...
```

---

## 12. REPL interativo

```text
NG v4.2
REPL interativo. Digite 'sair' ou Ctrl+D para encerrar.
> Nome = "Miguel"
> Funcao Saudacao(N) [
>> Print N
>> ]
> Saudacao(Nome)
Miguel
> sair
```

Comportamento:

- escopo global persistente entre linhas;
- blocos multilinhas com prompt secundário `>> `;
- `sair`/`exit`/`Ctrl+D` encerram;
- erros não encerram o REPL.

---

## 13. Dynamic V, N3 Cache, JIT e Backend Lua

### 13.1 Dynamic V — Dual Core

- **Core 0** (C11): executor / runtime nativo e fallback.
- **Core 1** (Lua embutido): worker de otimização semântica e geração de IR.
- **L2**: barramento com fila de tarefas e sincronização C11.
- **N3 Cache**: cache persistente de unidades compiladas em disco (escrita
  atômica).

Comandos:

```bash
ng dynamicv status
ng dynamicv cache
ng dynamicv limpar
ng dynamicv diagnostico
```

### 13.2 Backends

- `--backend=c` (padrão): fluxo Dynamic V / N3.
- `--backend=lua`: transpila o source NG → Lua em memória e executa no runtime
  Lua (via `ng_transpile_to_lua` + `ng_net_libs_exec_source`).
- Variável de ambiente: `NG_BACKEND=c|lua`.

### 13.3 Subinterpretador

- `ng executar arquivo.ng --subinterpreter` / `--no-subinterpreter` (padrão).

### 13.4 Bytecode e JIT — padrões da versão 4.1

| Recurso | Padrão | Como alternar |
|---|---|---|
| VM de bytecode | **ligada** | `NG_USE_BYTECODE=0` força a AST |
| JIT nativo | **ligado** | `NG_JIT_DISABLE=1` desliga; `NG_JIT_DEBUG=1` mostra status |
| Aviso de fallback da AST | desligado | `NG_DIAG=1` |
| Estratégia W^X (JIT) | **ativa** | `PROT_READ|PROT_WRITE` → `mprotect` → `PROT_READ|PROT_EXEC` |

- Subconjunto do bytecode: `Print`, `Y`, atribuição, `Se/Senao`, `Enquanto`,
  variáveis, literais, aritmética (`+ - * / %`) e comparações
  (`== != < <= > >=`), concatenação de strings, **`Importar`, arrays,
  índices, acesso a campos de tabela, chamadas de método, `Loop`,
  incremento (`x = x + 1`) e soma de variáveis**.
- Ainda caem no **fallback silencioso** para a AST construções fora do
  subconjunto (por exemplo funções definidas pelo usuário e `G`) — nada
  quebra.
- Teste de equivalência: `bash testes/test_bytecode.sh ng` (compara AST ×
  bytecode e confirma que a VM executou de verdade).

---

## 14. Testes

```bash
make test            # bateria principal (+ atalhos da CLI)
make test-all        # suíte completa (inclui a CLI)
make test-loop       # testes de Loop/listas
make test-sqlite     # testes de SQLite
make test-json       # testes de JSON
make test-print      # testes de Print/Info/Diag
make test-cli        # testes da CLI (aliases, atalhos, prioridade, REPL)
make test-graphics   # testes do motor grafico (@graphics / Nexus Core)
make test-jit        # teste do JIT nativo (Válido em desktop Linux)
make test-jit-termux # teste do JIT W^X em Android/Termux (skip honesto se indisponível)
make bench           # benchmark (2M iterações)
```

Scripts auxiliares em `testes/*.sh`.

---

## 15. Desempenho e otimizações

Build otimizado: `-Os -flto`, seções separadas, `--gc-sections`, strip,
remoção de tabelas unwind.

Otimizações de runtime acumuladas até a 4.1:

- **Strings com refcount** no cabeçalho (menos cópias e liberações);
- **inline cache de variáveis** no interpretador de AST e na VM de bytecode
  (hash pré-calculado + epoch de escopo);
- **literais numéricos** convertidos direto do source (`strtod`), sem alocação;
- **tokens** transferidos para a AST sem `strdup` e liberados após o parse.

```text
Tamanho do executável: 194.288 B -> 132.808 B  (-31,6%)
Benchmark (2M iterações): AST ~5,35 s -> ~3,05–3,10 s
RSS reportado: ~5.000 KiB -> ~4.780 KiB
```

Os números variam com carga/thermal do dispositivo. O benchmark completo usa
`Importar @time`, que está fora do subconjunto do bytecode; nesse caso o
runtime cai na AST otimizada, como esperado.

---

## 16. Exemplos completos

### 16.1 Olá mundo

```ng
Print "Ola, mundo! Bem-vindo a NG Language."
```

### 16.2 Variáveis

```ng
Nome = "Miguel"
Idade = 20
Velocidade = 5.5
Print Nome
Print Idade
Print Velocidade
```

### 16.3 Condicionais e laços

```ng
Idade = 20
Se Idade >= 18 [
    Print "Maior de idade"
] Senao [
    Print "Menor de idade"
]

Contador = 1
Enquanto Contador <= 3 [
    Print Contador
    Contador = Contador + 1
]
```

### 16.4 Listas e Loop

```ng
Nomes = ["Carlos", "Renato", "Ângela", "Maria"]
Loop Nome in Nomes [
    Print Nome
]
Print Nomes        # imprime um elemento por linha
Vazia = []
```

### 16.5 Função com retorno via `Y`

```ng
Função Saudacao(Nome) [
    Print "Ola"
    Print Nome
    Y = Nome
]

Saudacao("Miguel")
```

### 16.6 JSON

```ng
Importar @json
Objeto = JSON.Parse("{\"nome\":\"Miguel\",\"idade\":20,\"ativo\":true}")
Print Objeto.nome
Print Objeto.ativo
Serializado = JSON.Stringify(Objeto)
Print Serializado
```

---

## 17. Perguntas frequentes

- **Como executar sem compilar?** Use o REPL: `ng` (sem argumentos).
- **Como executar um arquivo?** `ng arquivo.ng`, `ng arquivo` ou `ng exe arquivo.ng`.
- **Como verificar um programa?** `ng verificar arquivo.ng`.
- **Onde fica o cache?** Diretório N3 (ver `ng dynamicv cache`).
- **Erro de bloco não fechado?** Use `]` ou `fim`.
- **Variável não definida?** Atribua antes de usar (`Nome = "x"`).
- **Como instalar dependência?** `ng i nome -g` (alias de `ng independencia install nome -g`).
- **Como mudar backend?** `ng executar arquivo.ng --backend=lua` ou `NG_BACKEND=lua`.
- **Como usar o motor gráfico?** `Importar @graphics` + `Graphics.Configurar/Abrir/…`;
  ver `NG-GRAPHICS.md` e `make test-graphics`.

---

## 18. NG-Graphics (Nexus Core) — motor gráfico

O subsistema de processamento gráfico da NG (**Nexus Core**), via **Via 3** do
Dynamic V, é exposto ao programador pelo módulo nativo `Graphics` (`Importar @graphics`).

- Implementação: `src/nexus/*.c`, `src/ng_graphics_module.c`, `include/ng_nexus.h`.
- API completa, arquitetura, builds, dependências, testes e limitações:
  **[NG-GRAPHICS.md](NG-GRAPHICS.md)**.

---

## 19. O que mudou na versão 4.1

A versão 4.1 consolida o trabalho recente do projeto. Esta seção serve como
changelog público resumido.

### 19.0 Versão 4.3 (atual)

A 4.3 é retrocompatível com a 4.2 e adiciona:

- **JIT ligado por padrão**: o JIT nativo (estratégia W^X:
  `PROT_READ|PROT_WRITE` → `mprotect` → `PROT_READ|PROT_EXEC`) está ativado
  por padrão em plataformas aarch64. Para desativar: `NG_JIT_DISABLE=1`.
  Em Android/Termux, se `mprotect` falhar, o JIT recua para o interpretador
  sem matar o processo. Use `NG_JIT_DEBUG=1` para ver mensagens de status.
- **Criptografia de ponta a ponta no módulo `@cripto`**: `OpenPGPGerarPar()`,
  `OpenPGPCifrar()`, `OpenPGPDecifrar()` (X25519 key agreement + HKDF-SHA256 +
  AES-GCM), e `HMACAssinar()`/`HMACVerificar()` (HMAC-SHA256). Sem qualquer
  dependência externa (tudo puro C11).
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
- **Novas bibliotecas padrão `libs/d3d10/`** e atualizações em `libs/opengl/`
  e `libs/vulkan/` para refletir o backend Direct3D 10.
- **- **Versão 4.3** nos headers (`NG_VERSION`, `NG_REPL_VERSION`,
  `NG_NEXUS_VERSAO`), CLI, REPL e `@info`.
- O formato do cache N3 foi invalidado automaticamente (o hash inclui a versão);
  nenhuma ação é necessária.

### 19.1 Versão 4.4

A 4.4 é retrocompatível com a 4.3 e adiciona:

- **Módulo nativo `@social` (rede social)**: `src/ng_social.c` com
  `Social.GerarId()`, `Social.GerarToken(n)`, `Social.HashSenha(senha)`,
  `Social.VerificarSenha(senha, hash)`, `Social.TimeIsso()`,
  `Social.TimeIssoMs()`, `Social.SessaoIniciar(res, id_usuario)`,
  `Social.SessaoObter(req)`, `Social.SessaoDestruir(req, res)`,
  `Social.SessaoLimpar()`, `WS.Enviar(fd, texto)`,
  `WS.EnviarBinario(fd, hex)`, `WS.Fechar(fd)`, `WS.Aberto(fd)`,
  `WS.Broadcast(fd_remetente, texto)`, `WS.Ids()` e `req.Multipart()`.
  Registro em `ng_native_module.c` como `"social"`.
- **Servidor HTTP com WebSocket nativo (`@http`)**: `src/ng_http.c` com
  `Servidor.WebSocket("/caminho", Funcao(ws, req) [ ... ])`, handshake
  RFC 6455 (SHA-256 + Base64), loop de recepção/envio de quadros WebSocket,
  suporte a chamada com dois pontos (`obj:metodo()`) onde `args[0]` é o
  objeto receptor, `res:HTML/JSON/Texto/Status/Header/Arquivo` com dois
  pontos e `Servidor:Listen(porta)` com dois pontos.
- **Roteamento com parâmetros (`:nome`)**: `Servidor:Get("/usuario/:id", ...)`
  captura automaticamente parâmetros da URL em `req.Params`.
- **Suporte a chamada com dois pontos no SQLite**: `Banco:Consultar(...)`,
  `Banco:Inserir(...)`, `Banco:Atualizar(...)`, `Banco:Deletar(...)` etc.
  recebem a tabela receptora como `args[0]`.
- **Suporte a chamada com dois pontos nas respostas HTTP**:
  `res:HTML(...)`, `res:JSON(...)`, `res:Texto(...)`, `res:Status(...)`,
  `res:Header(...)`, `res:Arquivo(...)` recebem a tabela receptora.
- **Nova biblioteca padrão `libs/d3d10/`**: `D3D10.*` namespace com `Disponivel`,
  `Inicializar`, `Camera`, `Projecao`, `Luz`, `Ambiente`, `Limpar`, `Cubo`,
  `Esfera`, `Cilindro`, `Plano`, `Engrenagem`, `Desenhar`, `Atualizar`, `Fechar`.
- **Correção OpenGL ES 2.0**: exigência de `GL_OES_depth_texture` para
  sincronização de profundidade CPU↔GPU; sem a extensão, a rasterização GPU é
  desativada com aviso honesto e o 3D cai para CPU.
- **Variável de ambiente `NG_NEXUS_GLES_VERSION=2|3`** para forçar a versão do
  contexto EGL/GLES (útil para testes).
- **Versão 4.4** nos headers (`NG_VERSION`, `NG_REPL_VERSION`,
  `NG_NEXUS_VERSAO`), CLI, REPL e `@info`.
- O formato do cache N3 foi invalidado automaticamente (o hash inclui a versão);
  nenhuma ação é necessária.


### 19.2 Editor 3D### 19.2 Editor 3D

- Novo aplicativo **`editor.ng`**, escrito em NG puro, usando o Nexus Core.
- Viewport 3D, câmera orbital, outliner, inspector, toolbar e timeline.
- Criação de cubo, esfera, cilindro, plano, retângulo e luzes (ponto, sol e
  spot).
- Transformações G/R/S, gizmo de eixos e alças de arrasto.
- Modo de edição de malha: vértices/arestas/faces, extrusão, chanfro, loop cut
  e bridge de loops.
- Modificadores: espelho X/Y/Z, array em X e reset de transformação.
- Iluminação global, sombras, física simples, animação por keyframes,
  desfazer/refazer e persistência em `cena.json`.
- Documentação dedicada: **[EDITOR.md](EDITOR.md)** e
  **[ATALHOS_EDITOR.md](ATALHOS_EDITOR.md)**.

### 19.3 Desempenho

- Strings passaram a usar **refcount no cabeçalho**.
- Interpretador de AST e VM ganharam **inline cache de variáveis** com hash
  pré-calculado e epoch de escopo.
- Benchmark completo: de ~5,35 s para ~3,05–3,10 s neste ambiente.

### 19.4 Motor gráfico Nexus Core 4.1

<p align="center">
  <img src="docs/assets/nexus-core.png" alt="Nexus Core — By grupo kaliax" width="240">
</p>

A marca oficial do motor (`202490_edit.jpg`, convertida para
`docs/assets/nexus-core.png` porque o engine lê PNG e não JPEG) pode ser
carregada como textura:

```ng
Importar @graphics

Graphics.Configurar(640, 640, "Nexus Core", "auto")
Graphics.Abrir()

Logo = Graphics.TexturaCarregar("docs/assets/nexus-core.png")
Print Graphics.TexturaDimensoes(Logo)

Graphics.Limpar("preto")
Graphics.Desenhar(Logo, 55, 43)
Graphics.Atualizar()
Graphics.SalvarFrame("nexus-frame.png")
Graphics.Fechar()
```

Entregas da versão 4.1 no motor:

- **84 funções nativas** `Graphics.*` para janela, frame, primitivas, cores,
  texto, texturas, imagens, eventos, FPS/tempo, câmera, viewport e 3D.
- **Iluminação 3D ampliada**: `LuzSol3D` (intensidade), `Ambiente3D` com
  intensidade, até 16 luzes locais (`LuzPonto3D`, `LuzSpot3D`,
  `LuzesLimpar3D`).
- **Sombras**: `Sombra3D(ativo, resolucao)` com mapas por luz e teste por pixel.
- **Gizmo e estado**: `Gizmo3D`, `EstadoSalvar`/`EstadoRestaurar` (pilha de 8
  níveis) e `Roda`/botão do meio para navegação.
- **Imagens**: leitura PPM/BMP/TGA/PNG; escrita PPM/BMP/TGA/PNG (writer PNG
  próprio, sem libpng obrigatória).
- **3D por software**: z-buffer, câmera look-at, projeção perspectiva/ortográfica,
  luz Lambert, culling e malhas (cubo, esfera, cilindro, plano, engrenagem).
- **GPU Vulkan/OpenGL ES/Direct3D 10** via loader/EGL (dlopen) ou
  `LoadLibraryA` (d3d10) offscreen + fallback CPU, com seleção explícita
  `"vulkan"`/`"opengl"`/`"d3d10"`/`"auto"`/`"cpu"`.
- **Backends** `null`, `x11`, `win32` e `terminal`.
- **Erro oficial** `NG-701` (`NG_ERR_FATAL`, erro fatal), unificando as falhas
  do subsistema gráfico.

O funcionamento passo a passo do motor está em
**[NG-GRAPHICS.md](NG-GRAPHICS.md)**, incluindo o ciclo completo de um frame.

### 19.5 Versão e documentação

- Versão unificada em **4.2** no CLI, REPL, `@info`, headers (`NG_VERSION`,
  `NG_REPL_VERSION`, `NG_NEXUS_VERSAO`) e nesta documentação.
- Documentações dedicadas: **NG-GRAPHICS.md**, **EDITOR.md** e
  **ATALHOS_EDITOR.md**.
- Teste de equivalência AST × bytecode: **`testes/test_bytecode.sh`**.

---

## 20. Editor 3D (`editor.ng`)

O repositório inclui um editor de cenas 3D completo, escrito na própria NG:

```bash
./bin/ng executar editor.ng
```

O editor cobre:

- câmera orbital, viewport 3D, grade e chão;
- criação de primitivas e luzes;
- transformações G/R/S e gizmo de eixos;
- edição de malha (vértices, arestas, faces, extrusão, chanfro, loop cut,
  bridge);
- modificadores, iluminação, sombras e física;
- animação por keyframes com timeline;
- salvamento/carregamento em `cena.json` e histórico de desfazer/refazer.

A documentação completa, com todas as teclas, menus e o formato do arquivo de
cena, está em **[EDITOR.md](EDITOR.md)**. A referência rápida de atalhos está
em **[ATALHOS_EDITOR.md](ATALHOS_EDITOR.md)**.

---

## 21. Licença

A NG é distribuída sob a **Licença MIT**. Veja o arquivo [`LICENSE`](LICENSE).

Copyright (c) 2026 **Miguel Antonio Olicruvinel (Migu3873378373737)** — Grupo Kaliax.

A licença permite usar, copiar, modificar, publicar, distribuir e vender o
software, desde que o aviso de copyright e a permissão sejam mantidos. O
software é fornecido **“como está”**, sem garantias de qualquer tipo.

---

*Docs atualizadas para o engine **NG v4.2** — fonte: `src/`, `include/`,
`testes/`, `editor.ng` e `Makefile` do repositório.*
