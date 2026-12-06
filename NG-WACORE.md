# @wacore — WhatsApp Web nativo em NG (C11)

`@wacore` é o módulo nativo da NG para falar com o **WhatsApp Web
multi-dispositivo** sem depender de Node/Baileys em runtime. O transporte usa
`@ws` (WebSocket/TLS), o `@zap` faz o codec binário + Noise XX + GCM, e
`src/ng_wacore.c` cuida de credenciais, QR/pareamento, Signal e mensagens.

```ng
Importar @wacore

Wacore.Iniciar("whatsapp_sessao", false)

Enquanto true [
    Wacore.Atualizar(1000)

    qr = Wacore.QR()
    Se qr.disponivel [ Print "QR: " + qr.texto ]

    Se Wacore.Pronto() [ Print "online: " + Wacore.Me().jid ]

    msgs = Wacore.Mensagens()
    # ... processa msgs ...
]
```

API:

- `Wacore.Iniciar(dir, forcarNovo) -> bool`
- `Wacore.Atualizar(ms) -> bool`
- `Wacore.Mensagens() -> lista`
- `Wacore.QR() -> {disponivel,texto,indice,total,estado}`
- `Wacore.Estado()`, `Wacore.Pronto()`, `Wacore.Erro()`, `Wacore.Me()`
- `Wacore.Enviar(chat, texto)`, `Wacore.EnviarBotoes(chat, texto, [{id,titulo},...])`
- `Wacore.Fechar()`

### Botões (`Wacore.EnviarBotoes`)

`@wacore` **não remove** o envio de botões; `Wacore.EnviarBotoes` continua
registrado. No máximo **3** botões; cada botão é uma tabela com `id` e
`titulo` (`texto` também é aceito). Como NG não tem literais de objeto, monte
a lista com `@json`:

```ng
Importar @wacore
Importar @json

Botoes = JSON.Parse("[{\"id\":\"sim\",\"titulo\":\"Sim\"},{\"id\":\"nao\",\"titulo\":\"Nao\"}]")
Wacore.EnviarBotoes("123@s.whatsapp.net", "Escolha:", Botoes)
```

O `@wacore` emite `interactiveMessage` + `nativeFlowMessage` com
`quick_reply` (`buttonParamsJson = {display_text, id}`), no mesmo formato das
bibliotecas que renderizam botões em contas comuns.

**Se você quer remover os botões / usar só texto**, não chame
`Wacore.EnviarBotoes`; use `Wacore.Enviar(chat, texto)`. **Respostas a
botões** são recebidas em `Wacore.Mensagens()` com `botao_id`
(`buttonsResponseMessage`/`templateButtonReplyMessage`).

Credenciais em `<dir>/creds.json` + `<dir>/signal.bin`. **Não recomendamos
deletar a sessão para resolver 405.**

---

## Erro 405 do WhatsApp Web ("client_too_old") e solução da Baileys

### O que é

O WhatsApp Web responde `<failure reason="405">` quando o **cliente anuncia
uma versão obsoleta** (`userAgent.appVersion`, protobuf `Version { major,
minor, patch }`). Não é problema de IP, internet, sessão ou QR. A própria
Baileys documenta isso como `405` / `client_too_old`, e reconecta após resolver
a versão atual. Antes, `@wacore` usava um patch fixo (`2.3000.1043857760`),
que passou a ser recusado.

### O que a Baileys faz

A Baileys resolve a versão **dinamicamente em cada conexão**:

1. **`fetchLatestWaWebVersion()`** — busca `https://web.whatsapp.com/sw.js`,
   extrai `client_revision` (regex `/\\?"client_revision\\?":\s*(\d+)/`) e
   anuncia `[2, 3000, client_revision]`. É a fonte **viva** que o próprio
   WhatsApp Web usa. Requer `sec-fetch-site: none` + UA de navegador.
2. **`fetchLatestBaileysVersion()`** — fallback: baixa
   `raw.githubusercontent.com/WhiskeySockets/Baileys/master/src/Defaults/index.ts`
   e extrai `const version = [a, b, c]`.
3. **Versão embutida** — última opção. A Baileys atual embute
   `[2, 3000, 1056491763]`.
4. Reconecta em vez de encerrar; não apaga credenciais; no 405 re-resolve.
5. Usa identidade oficial de navegador (ex.: `Browsers.macOS('Chrome')` /
   `Browsers.ubuntu('Chrome')`); `@wacore` usa `PlatformType.WEB` + UA Chrome.

### O que `@wacore` faz agora (desde a 4.0)

- `wc_resolve_wa_web_version()` em cada `Wacore.Iniciar` e cada conexão.
- Ordem:
  1. **Pin manual** (`NG_WACORE_WA_VERSION` ou `NG_WACORE_WA_MAJOR` +
     `NG_WACORE_WA_MINOR` + `NG_WACORE_WA_PATCH`);
  2. **`fetchLatestWaWebVersion`** (live `sw.js` `client_revision`);
  3. **`fetchLatestBaileysVersion`** (raw GitHub);
  4. **embutido** `2.3000.1056491763`.
- Reconstrói o `UserAgent` protobuf e atualiza `appVersion`
  (`wc_rebuild_user_agent()`).
- Reconstrói o `ClientPayload` (`wc_rebuild_payload()`), preservando
  `DevicePairingRegistrationData` (`_dprd` salvo em `creds.json`).
- Sessão pareada usa `login_payload` com `userAgent` reconstruído; não reusa
  `appVersion` antiga salva.
- Em `<failure reason="405">` ou `client_too_old`: marca versão para
  re-resolução, **não** mata o bot, reconecta com backoff. **Não apaga
  `creds.json`.** Pin manual (`NG_WACORE_WA_VERSION`) não é sobrescrito.
- `503`/`504` continuam transitórios; `401`/`411`/`500`/`403`/`440` mantêm seu
  tratamento.

### Variáveis de ambiente

| Variável | Padrão | Função |
|---|---|---|
| `NG_WACORE_WA_VERSION` | (vazio) | Pin `"2.3000.1056491763"`. Se setado, vence a rede. |
| `NG_WACORE_WA_MAJOR` / `NG_WACORE_WA_MINOR` / `NG_WACORE_WA_PATCH` | `2`/`3000`/`1056491763` | Pin por campo. |
| `NG_WACORE_WA_NO_FETCH` | `0` | `1` desliga rede; usa embutido/pin. |
| `NG_WACORE_WA_FETCH_TIMEOUT_MS` | `15000` | Timeout do `sw.js`/Baileys. |
| `NG_WACORE_WA_WEB_URL` | `https://web.whatsapp.com/sw.js` | URL live. |
| `NG_WACORE_BAILEYS_URL` | raw `Baileys/.../Defaults/index.ts` | URL fallback. |
| `NG_WACORE_DEBUG` | `0` | `1` mostra `WA version ...`, `failure reason=405`, etc. |
| `NG_NO_CURL` | (build) | Sem libcurl não há fetch dinâmico; usa embutido. |

### Mapa Baileys → @wacore

| Baileys | @wacore |
|---|---|
| `fetchLatestWaWebVersion()` | `wc_http_get_text(sw.js)` + `wc_parse_client_revision` → `[2,3000,rev]` |
| `fetchLatestBaileysVersion()` | `wc_http_get_text(raw...index.ts)` + `wc_parse_baileys_version` |
| `version` em `makeWASocket` | `appVersion` no `UserAgent` protobuf, reconstruído por conexão |
| `Browsers.macOS('Chrome')` / `Browsers.ubuntu('Chrome')` | `PlatformType.WEB` + UA Chrome + `os`/`device` |
| `DisconnectReason` `405`/`client_too_old` | `<failure reason="405">` → re-resolve + reconecta |
| `initAuthCreds()` / `useMultiFileAuthState` | `<dir>/creds.json` + `signal.bin`, `make_creds()`, `_dprd` |
| `isLatest` check | fallback só aplica se fetch real teve sucesso; embutido como último recurso |

---

*Nota de honestidade:* @wacore implementa o protocolo necessário, mas uma conta
ainda pode ser banida/restrita por violar termos do WhatsApp. Resolver a versão
corrige o **405 obsoleto**; não é garantia de aprovação da Meta.
