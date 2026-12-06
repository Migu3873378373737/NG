# Editor 3D — atalhos (NG 4.1)

> Documentação completa do editor: [`EDITOR.md`](EDITOR.md).

## Modo edição

Entre no modo edicao com Tab / Ctrl+M / botao "Modo Edicao" (cubo, plano, retangulo e cilindro).

| Atalho / botao | Acao |
|---|---|
| Ctrl+J (ou botao "Modificadores") | Abre o menu de modificadores na posicao do mouse. Setas + Enter, ou clique. Esc fecha |
| Botao "Selecionar Face" | Ativa selecao de face (entra no modo edicao se preciso). Clique numa face para seleciona-la; Shift+clique soma/remove |
| Botoes "Selecionar Vertice/Aresta" ou tecla V | Alterna vertice / aresta / face |
| E | Extrudar as faces selecionadas (mova o mouse; Enter ou clique confirma, Esc cancela) |
| Ctrl+B | Chanfro da borda das faces selecionadas (mova o mouse na horizontal) |
| Ctrl+R | Loop cut: mouse sobre uma aresta mostra a previa, roda do mouse ou setas = numero de cortes, clique confirma, Esc/botao direito cancela |
| Botao "Bridge Loops" | Seleciona 2 faces (ou 2 loops de aresta de borda aberta) e liga os dois loops com novas faces |

Fora do modo edicao nada muda: E / Q trocam a selecao, Ctrl+B copia, Ctrl+N cola.
Ctrl+Z tambem inicia o loop cut. A malha editada e salva em cena.json (campo "em").
