#!/usr/bin/env bash
# Lint local/CI: sintaxe de shell e shellcheck (erros).
set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
cd "$ROOT"

VERSION="$(tr -d '[:space:]' < VERSION)"
[[ "$VERSION" =~ ^[0-9]+\.[0-9]+\.[0-9]+$ ]] || { echo "VERSION inválido: $VERSION" >&2; exit 1; }

mapfile -t FILES < <(find . -path ./.git -prune -o -type f \
    \( -name '*.sh' -o -name 'flyui-session' -o -name 'flyui-wofi' \
       -o -name 'flyui-power-menu' -o -name 'flyui-audio' -o -name 'flyui-lock' \
       -o -name 'flyui-idle' -o -name 'flyos-installer' \) -print)

for f in "${FILES[@]}"; do
    bash -n "$f" || { echo "sintaxe inválida: $f" >&2; exit 1; }
done
echo "sintaxe OK (${#FILES[@]} scripts)"

if command -v shellcheck >/dev/null 2>&1; then
    shellcheck -x -S error "${FILES[@]}"
    echo "shellcheck OK"
else
    echo "shellcheck não instalado; pulando"
fi

# Sanidade do C: garante que os Makefiles e as fontes existem.
[ -f flyui/Makefile ] && [ -f flyui/shell/src/main.c ] || { echo "FlyUI incompleto" >&2; exit 1; }
[ -f flycore/Makefile ] && [ -f flycore/src/main.c ] || { echo "FlyCore incompleto" >&2; exit 1; }
[ -f kernel/config/flyos.fragment ] || { echo "fragmento do kernel ausente" >&2; exit 1; }
[ -f iso/build-iso.sh ] || { echo "script da ISO ausente" >&2; exit 1; }
echo "estrutura OK"
