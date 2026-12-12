#!/usr/bin/env bash
# Gera um repositório APT assinado (opcional) a partir de .deb.
# Uso: make-apt-repo.sh <saida> <dir-debs> [<dir-debs>...]
set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
# shellcheck source=./common.sh
. "$ROOT/scripts/common.sh"

[ "$#" -ge 2 ] || die "uso: $0 <saida> <dir-debs> [<dir-debs>...]"
OUT="$1"; shift
ALT="${APT_CODENAME:-bookworm}"
SUITE="stable"
COMP="main"
ARCH="amd64"
KEYID="${FLYOS_GPG_KEY_ID:-}"

require_cmd apt-ftparchive
require_cmd dpkg-deb
require_cmd gzip

rm -rf "$OUT"
mkdir -p "$OUT/pool/$COMP" "$OUT/dists/$SUITE/$COMP/binary-$ARCH"

for dir in "$@"; do
    [ -d "$dir" ] || die "diretório de pacotes inexistente: $dir"
    shopt -s nullglob
    for deb in "$dir"/*.deb; do
        cp -f "$deb" "$OUT/pool/$COMP/"
    done
    shopt -u nullglob
done

COUNT="$(find "$OUT/pool/$COMP" -maxdepth 1 -name '*.deb' | wc -l)"
[ "$COUNT" -ge 1 ] || die "nenhum .deb encontrado"
log "$COUNT pacotes no repositório"

cd "$OUT"
OUT_ABS="$PWD"
apt-ftparchive packages "pool/$COMP" > "dists/$SUITE/$COMP/binary-$ARCH/Packages"
gzip -9 -kf "dists/$SUITE/$COMP/binary-$ARCH/Packages"
apt-ftparchive \
    -o APT::FTPArchive::Release::Origin=FlyOS \
    -o APT::FTPArchive::Release::Label=FlyOS \
    -o APT::FTPArchive::Release::Suite="$SUITE" \
    -o APT::FTPArchive::Release::Codename="$ALT" \
    -o APT::FTPArchive::Release::Architectures="$ARCH" \
    -o APT::FTPArchive::Release::Components="$COMP" \
    -o APT::FTPArchive::Release::Description="FlyOS $FLYOS_VERSION APT repository" \
    release "dists/$SUITE" > "dists/$SUITE/Release"

if [ -n "${FLYOS_GPG_PRIVATE_KEY:-}" ]; then
    log "assinando repositório com GPG"
    require_cmd gpg
    GNUPGHOME="$(mktemp -d)"
    export GNUPGHOME
    chmod 700 "$GNUPGHOME"
    printf '%s\n' "$FLYOS_GPG_PRIVATE_KEY" | gpg --batch --import >/dev/null 2>&1
    if [ -z "$KEYID" ]; then
        KEYID="$(gpg --list-secret-keys --with-colons | awk -F: '/^sec:/ {print $5; exit}')"
    fi
    [ -n "$KEYID" ] || die "nenhuma chave GPG encontrada"
    gpg --batch --yes --detach-sign -u "$KEYID" -o "dists/$SUITE/Release.gpg" "dists/$SUITE/Release"
    gpg --batch --yes --clearsign -u "$KEYID" -o "dists/$SUITE/InRelease" "dists/$SUITE/Release"
    gpg --batch --yes --armor --export "$KEYID" > flyos-archive-keyring.asc
    gpg --batch --yes --export "$KEYID" > flyos-archive-keyring.gpg
    rm -rf "$GNUPGHOME"
    unset GNUPGHOME
    log "repositório assinado (key id ${KEYID: -16})"
else
    warn "FLYOS_GPG_PRIVATE_KEY ausente: repositório será publicado SEM assinatura"
fi

cat > index.html <<'EOF'
<!doctype html>
<html lang="pt-BR">
<meta charset="utf-8">
<title>FlyOS APT</title>
<style>
  body { background:#050507; color:#f5f5f7; font:16px/1.6 Inter,system-ui,sans-serif; max-width:760px; margin:8vh auto; padding:0 24px; }
  code, pre { background:#111318; border:1px solid #23262d; border-radius:10px; padding:2px 6px; color:#9be7ff; }
  pre { padding:16px; overflow:auto; }
  a { color:#0a84ff; }
  h1 { font-weight:700; letter-spacing:-.02em; }
</style>
<h1>FlyOS APT</h1>
<p>Repositório oficial de pacotes do FlyOS 0.12 Aquila.</p>
<pre>deb [signed-by=/usr/share/keyrings/flyos-archive-keyring.gpg] \
https://SEU_USUARIO.github.io/FlyOS/ stable main</pre>
<p>Consulte <a href="https://github.com/SEU_USUARIO/FlyOS">o repositório</a> para instruções.</p>
</html>
EOF
sed -i "s/SEU_USUARIO/${GITHUB_REPOSITORY_OWNER:-danilo631}/g" index.html
touch .nojekyll

log "repositório pronto em $OUT_ABS"
find "$OUT_ABS/dists" -maxdepth 2 -type f | sort
