#!/data/data/com.termux/files/usr/bin/sh

PROJ="/storage/emulated/0/multiia/ng"
# Temporario UNICO por processo: varios `ng` em paralelo nao colidem (evita SIGBUS).
RUN="$PREFIX/tmp/ng-run.$$"

mkdir -p "$PREFIX/tmp" || exit 1

if [ ! -f "$PROJ/bin/ng" ]; then
    echo "[NG] Binário não encontrado: $PROJ/bin/ng"
    exit 1
fi

# JIT:
#  - desligado por padrao (execmem restrito em Android/proot/Termux; evita SIGABRT);
#  - NG_JIT_FORCE=1 forca ligar; NG_JIT_DISABLE=1 sempre desliga.
# Bytecode (NG_USE_BYTECODE): ligado por padrao; use NG_USE_BYTECODE=0 para AST.
is_termux=0
case "${PREFIX:-}" in *com.termux*) is_termux=1;; esac
[ -n "${TERMUX_VERSION:-}" ] && is_termux=1
[ -n "${PROOT_TMP_DIR:-}" ] && is_termux=1
[ -n "${PROOT_LOADER:-}" ] && is_termux=1
if [ -n "${NG_JIT_FORCE:-}" ] && [ "${NG_JIT_FORCE}" != "0" ]; then
    export NG_JIT_DISABLE="${NG_JIT_DISABLE:-0}"
elif [ "$is_termux" = 1 ]; then
    export NG_JIT_DISABLE=1
else
    export NG_JIT_DISABLE="${NG_JIT_DISABLE:-1}"
fi

cp "$PROJ/bin/ng" "$RUN" || exit 1
chmod 700 "$RUN" || exit 1

"$RUN" "$@"
rc=$?
rm -f "$RUN"
exit $rc
