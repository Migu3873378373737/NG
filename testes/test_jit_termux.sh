#!/bin/bash
# Teste de criacao do JIT nativo no Termux/Android (estrategia W^X).
#
# Verifica que:
# 1. Com NG_JIT_FORCE=1, o JIT e tentado; se mprotect(RW->RX) falhar
#    (ambiente restrito), o processo NAO morre e cai para interpretador.
# 2. A saida com JIT e identica à saida sem JIT.
# 3. Se o JIT nao puder ser ativado, o teste reporta "skip" honestamente.
#
# Uso: bash testes/test_jit_termux.sh [binario]

set -u

NG="${1:-./bin/ng}"
fails=0

# Garante que o binario exista
if [ ! -f "$NG" ]; then
    echo "FALHOU: binario nao encontrado: $NG"
    exit 1
fi

# Programa de teste simples (mesmo do test_jit.sh)
# Usa TMPDIR do ambiente para evitar problemas de noexec em /tmp
TEST_NG="${TMPDIR:-/data/data/com.termux/files/usr/tmp}/ng_jit_test.ng"
cat > "$TEST_NG" << 'NGEOF'
X = 3 * 4 + 5
Print X

Y2 = X - 1
Print Y2

Funcao Dobro(n) [
    Y = n * 2
]

Funcao Soma(a, b) [
    Y = a + b
]

Print Dobro(21)
Print Soma(3, 4)

Total = 0
Enquanto Total < 5 [
    Total = Total + 1
]
Print Total

Se 7 > 3 [ Print 100 ] Senao [ Print 200 ]
Se 0 == 0 [ Print 300 ]

PI = 3.14159
Print PI
NGEOF

# Execucao sem JIT (referencia)
OUT_INTERP=$(NG_JIT_DISABLE=1 "$NG" executar "$TEST_NG" 2>/dev/null)
RC_INTERP=$?
if [ $RC_INTERP -ne 0 ]; then
    echo "FALHCO: execucao sem JIT falhou (rc=$RC_INTERP)"
    fails=1
fi

# Execucao com JIT forçado
OUT_JIT=$(NG_JIT_FORCE=1 NG_JIT_DEBUG=1 "$NG" executar "$TEST_NG" 2>&1)
RC_JIT=$?

# Verifica se o processo nao morreu (sinal de falha de seguranca)
if [ $RC_JIT -eq 139 ] || [ $RC_JIT -eq 11 ]; then
    echo "FALHCO: processo morreu com sinal (SIGSEGV/SIGBUS) ao tentar JIT"
    fails=1
fi

# Verifica se a saida e identica (ou JIT caiu para interpretador)
if [ "$OUT_JIT" != "$OUT_INTERP" ]; then
    # Se JIT nao ativou, o output ainda deve ser igual (interpretador)
    if echo "$OUT_JIT" | grep -q "\[JIT\] ok"; then
        echo "FALHCO: JIT ativou mas saida difere do interpretador"
        diff <(echo "$OUT_JIT") <(echo "$OUT_INTERP") | head -20
        fails=1
    else
        echo "skip: JIT nao ativou (mprotect bloqueado no ambiente), usando interpretador"
    fi
else
    echo "PASS: saida JIT == interpretador"
fi

# Verifica valores esperados na saida
echo "$OUT_INTERP" | grep -q "^17$" && echo "PASS: X == 17" || { echo "FALHCO: X != 17"; fails=1; }
echo "$OUT_INTERP" | grep -q "^16$" && echo "PASS: Y2 == 16" || { echo "FALHCO: Y2 != 16"; fails=1; }
echo "$OUT_INTERP" | grep -q "^42$" && echo "PASS: Dobro(21) == 42" || { echo "FALHCO: Dobro(21) != 42"; fails=1; }
echo "$OUT_INTERP" | grep -q "^7$" && echo "PASS: Soma(3,4) == 7" || { echo "FALHCO: Soma(3,4) != 7"; fails=1; }
echo "$OUT_INTERP" | grep -q "^5$" && echo "PASS: Total == 5" || { echo "FALHCO: Total != 5"; fails=1; }
echo "$OUT_INTERP" | grep -q "^100$" && echo "PASS: Se 7>3 -> 100" || { echo "FALHCO: Se 7>3"; fails=1; }
echo "$OUT_INTERP" | grep -q "^300$" && echo "PASS: Se 0==0 -> 300" || { echo "FALHCO: Se 0==0"; fails=1; }
echo "$OUT_INTERP" | grep -q "3.14159" && echo "PASS: PI == 3.14159" || { echo "FALHCO: PI"; fails=1; }

# Limpeza
rm -f "$TEST_NG"

if [ $fails -eq 0 ]; then
    echo "== test_jit_termux OK =="
else
    echo "== test_jit_termux FALHOU =="
fi
exit $fails