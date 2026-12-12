#!/usr/bin/env bash
# Baixa .deb do kernel anexados a uma release do GitHub para dentro de um diretório.
# Uso: fetch-release-debs.sh [tag] [destino]
set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
# shellcheck source=./common.sh
. "$ROOT/scripts/common.sh"

TAG="${1:-}"
DEST="${2:-$ROOT/dist/release-debs}"
REPO="${GITHUB_REPOSITORY:?GITHUB_REPOSITORY não definido}"
TOKEN="${GH_TOKEN:?GH_TOKEN não definido}"

require_cmd curl
require_cmd jq
mkdir -p "$DEST"

if [ -z "$TAG" ]; then
    API="https://api.github.com/repos/$REPO/releases/latest"
else
    API="https://api.github.com/repos/$REPO/releases/tags/$TAG"
fi

JSON="$(curl -fsSL -H "Authorization: Bearer $TOKEN" -H "Accept: application/vnd.github+json" "$API" || true)"
if [ -z "$JSON" ]; then
    warn "nenhuma release encontrada; seguindo apenas com pacotes locais"
    exit 0
fi

mapfile -t URLS < <(printf '%s' "$JSON" | jq -r '.assets[]? | select(.name | endswith(".deb")) | .browser_download_url')
if [ "${#URLS[@]}" -eq 0 ]; then
    warn "release sem .deb anexados"
    exit 0
fi

for url in "${URLS[@]}"; do
    name="${url##*/}"
    log "baixando $name"
    curl -fsSL -H "Authorization: Bearer $TOKEN" -o "$DEST/$name" "$url"
done
ls -lh "$DEST"
