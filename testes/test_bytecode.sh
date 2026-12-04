#!/usr/bin/env bash
# Compara o interpretador de AST (NG_USE_BYTECODE=0) com a VM de bytecode
# (NG_USE_BYTECODE=1). O bytecode e o padrao, por isso o baseline desliga
# explicitamente.
# Uso: bash testes/test_bytecode.sh [caminho-do-ng]
#
# O bytecode cobre apenas um subconjunto (Print, Y, atribuicao, Se, Enquanto,
# variaveis, aritmetica e comparacoes). Programas fora do subconjunto fazem
# fallback silencioso para a AST, entao a saida deve ser sempre identica.

set -u

NG="${1:-ng}"
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
cd "$ROOT" || exit 1

TMPD="${PREFIX:+$PREFIX/tmp}"
[ -n "$TMPD" ] || TMPD="${TMPDIR:-/tmp}"
mkdir -p "$TMPD" 2>/dev/null

A="$TMPD/ngbc_ast.$$"
B="$TMPD/ngbc_bc.$$"
LOOP="$TMPD/ngbc_loop.$$.ng"
trap 'rm -f "$A" "$B" "$LOOP"' EXIT

# Lista segura (sem servidores HTTP/SQLite que abrem recursos externos).
TESTS="
testes/01_ola_mundo.ng
testes/02_variaveis.ng
testes/03_g_y.ng
testes/04_condicoes.ng
testes/05_funcoes.ng
testes/06_y_repetido.ng
testes/07_y_unico.ng
testes/08_y_string_longa.ng
testes/16_loop_um.ng
testes/17_loop_cinco.ng
testes/18_loop_muitos.ng
testes/19_lista_vazia.ng
testes/20_loop_acentos.ng
testes/21_print_lista.ng
testes/22_loop_aninhado.ng
testes/29_json_basico.ng
testes/30_print_avancado.ng
# 31_info_diag.ng fica de fora: imprime memoria livre/uptime (muda a cada run).
testes/32_correcoes.ng
"

fail=0
pass=0

for t in $TESTS; do
    [ -f "$t" ] || continue

    NG_USE_BYTECODE=0 "$NG" executar "$t" >"$A" 2>/dev/null
    rc_a=$?

    NG_USE_BYTECODE=1 "$NG" executar "$t" >"$B" 2>/dev/null
    rc_b=$?

    if [ "$rc_a" -ne "$rc_b" ] || ! cmp -s "$A" "$B"; then
        echo "FAIL: $t (AST rc=$rc_a, BYTECODE rc=$rc_b)"
        diff -u "$A" "$B" | head -20
        fail=1
    else
        echo "PASS: $t"
        pass=$((pass + 1))
    fi
done

# Exercita de fato a VM (programa 100% dentro do subconjunto suportado).
printf 'Contador = 0\nEnquanto Contador < 2000000 [\n    Contador = Contador + 1\n]\nPrint Contador\n' > "$LOOP"
out_bc="$(NG_USE_BYTECODE=1 "$NG" executar "$LOOP" 2>/dev/null)"
if [ "$out_bc" = "2000000" ]; then
    echo "PASS: vm-loop (bytecode executou de verdade)"
    pass=$((pass + 1))
else
    echo "FAIL: vm-loop (esperado 2000000, obtido '$out_bc')"
    fail=1
fi

# Garante que o programa suportado NAO caiu no fallback.
diag="$(NG_USE_BYTECODE=1 NG_DIAG=1 "$NG" executar testes/04_condicoes.ng 2>&1 >/dev/null)"
case "$diag" in
    *"NG-BYTECODE"*)
        echo "FAIL: fallback inesperado em 04_condicoes.ng"
        fail=1
        ;;
    *)
        echo "PASS: bytecode sem fallback em 04_condicoes.ng"
        pass=$((pass + 1))
        ;;
esac

echo "----------------------------------------"
echo "PASS: $pass | FALHAS: $((fail))"
[ "$fail" -eq 0 ]
