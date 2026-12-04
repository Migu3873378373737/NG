#!/bin/bash
# Testes da CLI: aliases (exe/i), execucao automatica de arquivos, prioridade de
# resolucao (comandos/flags -> arquivos NG -> REPL) e compatibilidade existente.
# Uso: bash testes/test_cli.sh [caminho-do-binario]
set -u

BIN="${1:-bin/ng}"
DIR="$(cd "$(dirname "$0")" && pwd)"
cd "$DIR/.."

# Caminho absoluto: parte dos testes rodam em outro diretorio.
case "$BIN" in
    /*) ;;
    *) BIN="$(cd "$(dirname "$BIN")" 2>/dev/null && pwd)/$(basename "$BIN")" ;;
esac

falhou() { echo "FALHOU: $*"; exit 1; }

echo "== Comandos especiais e flags"
OUT="$("$BIN" versao 2>&1)" || falhou "ng versao (exit $?)"
echo "$OUT" | grep -q "NG Language Engine" || falhou "ng versao (texto)"

OUT="$("$BIN" -v 2>&1)" || falhou "ng -v (exit $?)"
OUT="$("$BIN" --version 2>&1)" || falhou "ng --version (exit $?)"

OUT="$("$BIN" ajuda 2>&1)" || falhou "ng ajuda (exit $?)"
echo "$OUT" | grep -q "Uso: ng \[comando\]" || falhou "ng ajuda (uso)"
echo "$OUT" | grep -q "Ordem de resolucao" || falhou "ng ajuda (prioridade)"
echo "$OUT" | grep -q "exe <arquivo.ng>" || falhou "ng ajuda (alias exe)"
echo "$OUT" | grep -q "i <pacote|URL>" || falhou "ng ajuda (alias i)"
echo "$OUT" | grep -q "<arquivo> " || falhou "ng ajuda (resolucao sem extensao)"

OUT="$("$BIN" --help 2>&1)" || falhou "ng --help (exit $?)"
OUT="$("$BIN" -h 2>&1)" || falhou "ng -h (exit $?)"

echo "== Execucao automatica de arquivos NG"
espera_saida() {
    local desc="$1"; shift
    local out
    out="$("$@" 2>&1)" || falhou "$desc (exit $?)"
    echo "$out" | grep -q "Ola, mundo! Bem-vindo a NG Language." || falhou "$desc (saida esperada)"
}

espera_saida "ng executar <arquivo.ng>"  "$BIN" executar testes/01_ola_mundo.ng
espera_saida "ng exe <arquivo.ng>"        "$BIN" exe testes/01_ola_mundo.ng
espera_saida "ng <arquivo.ng>"            "$BIN" testes/01_ola_mundo.ng
espera_saida "ng <arquivo> (sem .ng)"     "$BIN" testes/01_ola_mundo
espera_saida "ng <arquivo> + flag"        "$BIN" testes/01_ola_mundo --subinterpreter
espera_saida "ng exe <arquivo> + flag"   "$BIN" exe testes/01_ola_mundo --no-subinterpreter

echo "== Comandos existentes preservados"
OUT="$("$BIN" verificar testes/01_ola_mundo.ng 2>&1)" || falhou "ng verificar (exit $?)"
echo "$OUT" | grep -q "verificada com sucesso" || falhou "ng verificar (mensagem)"

OUT="$("$BIN" compilar testes/01_ola_mundo.ng 2>&1)" || falhou "ng compilar (exit $?)"

OUT="$("$BIN" limpar-cache 2>&1)" || falhou "ng limpar-cache (exit $?)"
OUT="$("$BIN" dynamicv status 2>&1)" || falhou "ng dynamicv status (exit $?)"
OUT="$("$BIN" dynamicv cache 2>&1)" || falhou "ng dynamicv cache (exit $?)"
OUT="$("$BIN" des list 2>&1)" || falhou "ng des list (exit $?)"
OUT="$("$BIN" independencia list 2>&1)" || falhou "ng independencia list (exit $?)"

echo "== Erros preservados"
OUT="$("$BIN" executar 2>&1)"; RC=$?
[ "$RC" -eq 1 ] || falhou "ng executar sem arquivo (exit $RC)"
echo "$OUT" | grep -q "nao especificado" || falhou "ng executar sem arquivo (mensagem)"

OUT="$("$BIN" exe 2>&1)"; RC=$?
[ "$RC" -eq 1 ] || falhou "ng exe sem arquivo (exit $RC)"
echo "$OUT" | grep -q "nao especificado" || falhou "ng exe sem arquivo (mensagem)"

# ".ng" inexistente mantem o erro claro de arquivo nao encontrado (sem regressao).
OUT="$("$BIN" nao_existe.ng 2>&1)"; RC=$?
[ "$RC" -eq 1 ] || falhou "ng nao_existe.ng (exit $RC)"
echo "$OUT" | grep -q "Arquivo Nao Encontrado" || falhou "ng nao_existe.ng (mensagem)"

# Nome que nao e comando nem arquivo NG.
OUT="$("$BIN" nao_existe 2>&1)"; RC=$?
[ "$RC" -eq 1 ] || falhou "ng nao_existe (exit $RC)"
echo "$OUT" | grep -q "Comando desconhecido" || falhou "ng nao_existe (mensagem)"
echo "$OUT" | grep -q "nao_existe.ng" || falhou "ng nao_existe (dica do arquivo .ng)"

# Flag desconhecida nao cai no REPL nem em execucao.
OUT="$("$BIN" --flag-inexistente 2>&1)"; RC=$?
[ "$RC" -eq 1 ] || falhou "flag desconhecida (exit $RC)"
echo "$OUT" | grep -q "Flag desconhecida" || falhou "flag desconhecida (mensagem)"

echo "== Prioridade: comandos/flags > arquivos NG"
TMP="$(mktemp -d)" || falhou "diretorio temporario"
trap 'rm -rf "$TMP"' EXIT
printf 'Print "ARQUIVO RODOU"\n' > "$TMP/versao.ng"
printf 'Print "ARQUIVO I RODOU"\n' > "$TMP/i.ng"
mkdir -p "$TMP/dir.ng"

OUT="$(cd "$TMP" && "$BIN" versao 2>&1)"; RC=$?
[ "$RC" -eq 0 ] || falhou "prioridade ng versao (exit $RC)"
echo "$OUT" | grep -q "NG Language Engine" || falhou "prioridade ng versao (comando venceu)"
echo "$OUT" | grep -q "ARQUIVO RODOU" && falhou "prioridade: versao.ng nao deveria rodar"

OUT="$(cd "$TMP" && "$BIN" i 2>&1)"; RC=$?
[ "$RC" -eq 1 ] || falhou "prioridade ng i (exit $RC)"
echo "$OUT" | grep -q "Informe o pacote" || falhou "prioridade ng i (uso do instalador)"
echo "$OUT" | grep -q "ARQUIVO I RODOU" && falhou "prioridade: i.ng nao deveria rodar"

# Diretorio com sufixo .ng nao e tratado como programa.
OUT="$(cd "$TMP" && "$BIN" dir 2>&1)"; RC=$?
[ "$RC" -eq 1 ] || falhou "diretorio dir.ng (exit $RC)"
echo "$OUT" | grep -q "Comando desconhecido" || falhou "diretorio dir.ng (mensagem)"

# O atalho continua encontrando os arquivos existentes.
OUT="$(cd "$TMP" && "$BIN" versao.ng 2>&1)"; RC=$?
[ "$RC" -eq 0 ] || falhou "ng versao.ng (exit $RC)"
echo "$OUT" | grep -q "ARQUIVO RODOU" || falhou "ng versao.ng (saida)"

echo "== Alias 'i' instala pacote local (offline)"
mkdir -p "$TMP/libs/meupacote_cli"
printf '# pacote de teste da CLI\n' > "$TMP/libs/meupacote_cli/index.ng"
OUT="$(cd "$TMP" && "$BIN" i meupacote_cli 2>&1)"; RC=$?
[ "$RC" -eq 0 ] || falhou "ng i meupacote_cli (exit $RC): $OUT"
echo "$OUT" | grep -q "instalado" || falhou "ng i meupacote_cli (mensagem)"
[ -f "$TMP/NG-modulos/meupacote_cli/index.ng" ] || falhou "ng i (pacote copiado)"
[ -f "$TMP/Independência.txt.ng" ] || falhou "ng i (registro gravado)"

OUT="$(cd "$TMP" && "$BIN" des list 2>&1)" || falhou "ng des list apos install (exit $?)"
echo "$OUT" | grep -q "meupacote_cli" || falhou "ng des list (pacote registrado)"

OUT="$(cd "$TMP" && "$BIN" install 2>&1)"; RC=$?
[ "$RC" -eq 1 ] || falhou "ng install sem pacote (exit $RC)"
echo "$OUT" | grep -q "Informe o pacote" || falhou "ng install sem pacote (uso)"

echo "== REPL sem argumentos"
OUT="$(printf 'Print "REPL CLI OK"\nsair\n' | "$BIN" 2>&1)"; RC=$?
[ "$RC" -eq 0 ] || falhou "REPL (exit $RC)"
echo "$OUT" | grep -q "REPL interativo" || falhou "REPL (banner)"
echo "$OUT" | grep -q "REPL CLI OK" || falhou "REPL (execucao)"

echo "Todos os testes de CLI passaram."
