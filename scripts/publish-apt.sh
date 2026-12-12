#!/usr/bin/env bash
# Publica o repositório APT no branch gh-pages do GitHub.
set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
# shellcheck source=./common.sh
. "$ROOT/scripts/common.sh"

REPO_DIR="${1:-$ROOT/dist/apt}"
[ -d "$REPO_DIR" ] || die "repositório APT não encontrado: $REPO_DIR"
[ -n "${GH_TOKEN:-}" ] || die "GH_TOKEN não definido"
[ -n "${GITHUB_REPOSITORY:-}" ] || die "GITHUB_REPOSITORY não definido"

require_cmd git
PAGES="$ROOT/work/gh-pages"
rm -rf "$PAGES"

AUTH_URL="https://x-access-token:${GH_TOKEN}@github.com/${GITHUB_REPOSITORY}.git"
if git clone --depth 1 --branch gh-pages "$AUTH_URL" "$PAGES" >/dev/null 2>&1; then
    log "branch gh-pages existente"
    find "$PAGES" -mindepth 1 -maxdepth 1 ! -name .git -exec rm -rf {} +
else
    log "criando branch gh-pages"
    rm -rf "$PAGES"
    mkdir -p "$PAGES"
    git -C "$PAGES" init -q
    git -C "$PAGES" checkout -q --orphan gh-pages
    git -C "$PAGES" remote add origin "$AUTH_URL"
fi

cp -a "$REPO_DIR"/. "$PAGES"/
git -C "$PAGES" config user.name "FlyOS Bot"
git -C "$PAGES" config user.email "flyos@users.noreply.github.com"
git -C "$PAGES" add -A
if git -C "$PAGES" diff --cached --quiet; then
    log "sem mudanças no repositório APT"
    exit 0
fi
git -C "$PAGES" commit -q -m "apt: publica FlyOS ${FLYOS_VERSION} ($(date -u +%Y-%m-%dT%H:%MZ))"
git -C "$PAGES" push -q origin gh-pages
log "repositório APT publicado em https://${GITHUB_REPOSITORY_OWNER:-danilo631}.github.io/${GITHUB_REPOSITORY#*/}/"

# Garante que o GitHub Pages esteja apontando para gh-pages (409 = já ativo).
if [ -n "${GITHUB_REPOSITORY:-}" ]; then
    pages_body="$(mktemp)"
    pages_code="$(curl -sS -o "$pages_body" -w '%{http_code}' -X POST \
        -H "Authorization: Bearer ${GH_TOKEN}" \
        -H "Accept: application/vnd.github+json" \
        -H "Content-Type: application/json" \
        "https://api.github.com/repos/${GITHUB_REPOSITORY}/pages" \
        -d '{"source":{"branch":"gh-pages","path":"/"}}' || echo 000)"
    case "$pages_code" in
        2??|409)
            log "GitHub Pages configurado (HTTP $pages_code)"
            ;;
        *)
            warn "não foi possível configurar o GitHub Pages (HTTP $pages_code)."
            warn "Ative manualmente em Settings > Pages > Deploy from a branch > gh-pages / (root)."
            ;;
    esac
    rm -f "$pages_body"
fi
