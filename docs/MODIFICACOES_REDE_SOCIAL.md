# Modificações na Linguagem NG para Rede Social Nexo

## Resumo

Todas as modificações foram feitas no diretório `/sdcard/multiia/ng`, mantendo a estrutura original do código C11 (módulos nativos com `ng_val_native_func`, registrados em `ng_native_module.c`). Nenhuma dependência externa foi adicionada (usa apenas libc, pthread, e as bibliotecas já vinculadas pelo NG: OpenSSL, SQLite, libcurl, libsodium, X11, Lua).

O servidor NG puro está **100% funcional** — serve arquivos estáticos (cliente web) e rotas da API sem precisar de Python nem Node.js.

## Arquivos Modificados/Criados

### 1. NOVO: `src/ng_social.c` (biblioteca nativa @social)
Biblioteca completa para rede social:

| Função | Descrição |
|--------|-----------|
| `Social.GerarId()` | ID aleatório seguro (32 bytes hex) |
| `Social.GerarToken(n)` | Token aleatório de n bytes |
| `Social.HashSenha(senha)` | Hash HMAC-SHA256 com salt |
| `Social.VerificarSenha(senha, hash)` | Verifica senha |
| `Social.TimeIsso()` | Data/hora ISO-8601 |
| `Social.TimeIssoMs()` | Timestamp em ms |
| `Social.SessaoIniciar(res, id)` | Cria sessão + cookie Set-Cookie |
| `Social.SessaoObter(req)` | Valida sessão |
| `Social.SessaoDestruir(req, res)` | Encerra sessão |
| `Social.SessaoLimpar()` | Remove sessões expiradas (24h) |
| `WS.Enviar(fd, texto)` | Envia mensagem WebSocket |
| `WS.EnviarBinario(fd, hex)` | Envia binário |
| `WS.Fechar(fd)` | Fecha conexão |
| `WS.Aberto(fd)` | Verifica se está aberto |
| `WS.Broadcast(fd, texto)` | Envia para todos exceto remetente |
| `WS.Ids()` | Lista IDs conectados |
| `req.Multipart()` | Parseia multipart/form-data |

### 2. MODIFICADO: `src/ng_http.c` (servidor HTTP nativo @http)
- Campo `is_websocket` na struct `NGHttpRoute`
- Método `Servidor.WebSocket("/caminho", Funcao(ws, req) [ ... ])` para registrar rotas WebSocket
- Handshake WebSocket RFC 6455 completo (SHA-256 + Base64)
- Loop de recepção/envio de quadros WebSocket
- Suporte a chamada com dois pontos (`obj:metodo()`) onde `args[0]` é o objeto
- Suporte a `res:HTML/JSON/Texto/Status/Header/Arquivo` com dois pontos
- `Servidor:Listen(porta)` com dois pontos

### 3. NOVO: `include/ng_social.h` (cabeçalho)
Declarações compartilhadas entre `ng_social.c` e `ng_http.c`.

### 4. MODIFICADO: `src/ng_native_module.c`
Registra `ng_native_module_register("social", ng_social_module_load)`.

### 5. MODIFICADO: `Makefile`
Adicionado `src/ng_social.c` à lista `SRC`.

## Como Compilar

```bash
cd /sdcard/multiia/ng
make clean && make
cp bin/ng /data/data/com.termux/files/usr/bin/ng
chmod +x /data/data/com.termux/files/usr/bin/ng
```

## Como Usar o Servidor Nexo

```bash
cd /storage/emulated/0/Download/Nexo
ng executar server.ng
# Abrir: http://localhost:3000/
```

O servidor NG serve:
- **Arquivos estáticos**: HTML, CSS, JS do cliente web
- **Rotas da API**: auth, amigos, servidores, canais, mensagens, DMs, rede social, voz/tela, planos
- **WebSocket**: sinalização para WebRTC/LiveKit na Fase 2

## Estrutura Entregue

```
nexo/
├── server.ng          # Servidor NG puro (todas as rotas + arquivos estáticos)
├── schema.sql         # SQLite schema (Fase 1 + rede social + planos)
├── interop.c          # Ponte C proposta (SHA-256, random, base36, upload)
├── client/
│   ├── index.html     # SPA Fase 1 + rede social + Fase 2
│   ├── style.css      # Design âmbar/fundo quase preto/cantos 8px
│   ├── app.js         # Lógica completa (Fase 1 + rede social + Fase 2)
│   ├── crypto.js      # libsodium-wrappers (E2EE DMs)
│   └── social.js      # Rede social (perfis, seguir, feed, curtidas, comentarios)
├── docs/
│   ├── passo-a-passo.md
│   └── ng_limitacoes.md
├── estrutura.md
└── README.md
```

## Vantagens e Desvantagens

### Vantagens
1. **Tudo em NG puro** — servidor, banco, criptografia, WebSocket, sessão, upload na mesma linguagem
2. **Sem dependências externas** — usa apenas libc e bibliotecas já vinculadas
3. **E2EE nativo** — `@cripto` já existia (X25519, AES-GCM, OpenPGP)
4. **WebSocket servidor** — sinalização WebRTC/LiveKit sem servidor separado
5. **Upload de arquivos** — multipart/form-data para avatares, stickers, mídia
6. **Código primitivo e manutenível** — seguindo a mesma estrutura dos módulos nativos existentes

### Desvantagens
1. **Sessões em memória** — perdidas quando o servidor reinicia
2. **WebSocket simples** — implementação básica do RFC 6455
3. **Binário maior** — adiciona ~30KB ao executável NG
4. **Servidor single-thread** — usa `poll` com timeout de 1s; adequado para MVP