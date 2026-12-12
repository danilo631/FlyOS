#!/usr/bin/env bash
# Build the Fly Kernel (Linux 6.12 LTS) as Debian packages.
set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
# shellcheck source=../scripts/common.sh
. "$ROOT/scripts/common.sh"

KVER="${FLY_KERNEL_VERSION:-6.12.121}"
KVER_SHA256="${FLY_KERNEL_SHA256:-7b2d2012e6ec4014dd5c4762100e110bc48ee03852ca687afde8a21e85d62608}"
WORK="${WORK:-$ROOT/work/kernel}"
DIST="${DIST:-$ROOT/dist/kernel}"
JOBS="${JOBS:-$(nproc)}"
PKGVERSION="${KDEB_PKGVERSION:-${FLYOS_VERSION}-1}"
TARBALL_URL="https://cdn.kernel.org/pub/linux/kernel/v6.x/linux-${KVER}.tar.xz"

require_cmd make
require_cmd dpkg-deb
require_cmd tar
require_cmd xz
require_cmd git
require_cmd curl
require_cmd sha256sum

mkdir -p "$WORK" "$DIST"

echo "==> Fly Kernel ${KVER} (FlyOS ${FLYOS_VERSION})"

if [ -n "${FLY_KERNEL_TARBALL:-}" ]; then
  TARBALL="$FLY_KERNEL_TARBALL"
elif [ -f "$WORK/linux-${KVER}.tar.xz" ]; then
  TARBALL="$WORK/linux-${KVER}.tar.xz"
else
  TARBALL="$WORK/linux-${KVER}.tar.xz"
  log "baixando $TARBALL_URL"
  curl -fL --retry 3 -o "$TARBALL.part" "$TARBALL_URL"
  mv "$TARBALL.part" "$TARBALL"
fi
[ -s "$TARBALL" ] || die "tarball do kernel não encontrado: $TARBALL"

log "verificando SHA-256 de linux-${KVER}.tar.xz"
ACTUAL_SHA256="$(sha256sum "$TARBALL" | awk '{print $1}')"
[ "$ACTUAL_SHA256" = "$KVER_SHA256" ] || \
  die "checksum do kernel não confere: esperado $KVER_SHA256, obtido $ACTUAL_SHA256"

if [ ! -d "$WORK/linux-${KVER}" ]; then
  log "extraindo kernel"
  tar -C "$WORK" -xf "$TARBALL"
fi

SRC="$WORK/linux-${KVER}"
[ -f "$SRC/Makefile" ] || die "árvore do kernel inválida: $SRC"
cd "$SRC"

log "preparando configuração (base Debian 12 + fragmento FlyOS)"
if [ ! -f .config.flyos-base ]; then
  if (cd "$WORK" && apt-get download linux-config-6.1 >/dev/null 2>&1); then
    CFG_DEB="$(ls -1t "$WORK"/linux-config-6.1_*.deb | head -n1)"
    dpkg-deb -x "$CFG_DEB" "$WORK/debian-config"
    rm -f "$CFG_DEB"
    BASE_CFG="$(find "$WORK/debian-config/usr/src" -name 'config.amd64_none_amd64*' | head -n1)"
    if [ -n "$BASE_CFG" ]; then
      case "$BASE_CFG" in
        *.xz) xz -dc "$BASE_CFG" > .config.flyos-base ;;
        *.gz) gzip -dc "$BASE_CFG" > .config.flyos-base ;;
        *) cp "$BASE_CFG" .config.flyos-base ;;
      esac
      echo "base: $BASE_CFG"
    else
      warn "config Debian não encontrado; usando defconfig"
      make -s defconfig
      cp .config .config.flyos-base
    fi
  else
    warn "não foi possível baixar linux-config-6.1; usando defconfig"
    make -s defconfig
    cp .config .config.flyos-base
  fi
fi
cp .config.flyos-base .config

PATCH_STAMP="$SRC/.flyos-patches.sha256"
apply_patch_idempotent() {
  local patch="$1"
  if git apply --check "$patch" >/dev/null 2>&1; then
    log "aplicando $(basename "$patch")"
    git apply "$patch"
  elif git apply --reverse --check "$patch" >/dev/null 2>&1; then
    log "patch já aplicado: $(basename "$patch")"
  else
    die "patch não aplica nem está aplicado: $patch"
  fi
}

if [ "${FLY_KERNEL_PATCHES:-1}" = "1" ]; then
  shopt -s nullglob
  PATCHES=("$ROOT"/kernel/patches/*.patch)
  shopt -u nullglob
  PATCH_HASH="$({ for p in "${PATCHES[@]}"; do sha256sum "$p"; done; } |
    sha256sum | awk '{print $1}')"
  if [ -f "$PATCH_STAMP" ] && [ "$(cat "$PATCH_STAMP")" = "$PATCH_HASH" ]; then
    log "patches do FlyOS já aplicados (hash ${PATCH_HASH:0:12})"
  else
    for p in "${PATCHES[@]}"; do
      apply_patch_idempotent "$p"
    done
    printf '%s\n' "$PATCH_HASH" > "$PATCH_STAMP"
  fi
fi

if [ "${FLY_BORE:-0}" = "1" ]; then
  [ -n "${FLY_BORE_PATCH:-}" ] || \
    die "FLY_BORE=1 exige FLY_BORE_PATCH=/caminho/para/patch (não baixamos patches sem checksum)"
  [ -f "$FLY_BORE_PATCH" ] || die "patch BORE não encontrado: $FLY_BORE_PATCH"
  apply_patch_idempotent "$FLY_BORE_PATCH"
fi

log "mesclando flyos.fragment"
chmod +x scripts/kconfig/merge_config.sh
scripts/kconfig/merge_config.sh -m -O "$SRC" .config "$ROOT/kernel/config/flyos.fragment" >/dev/null

# Deterministic Fly identity and safe package keys.
scripts/config --set-str LOCALVERSION "-flyos"
scripts/config --set-str LOCALVERSION_AUTO "n"
scripts/config --set-str SYSTEM_TRUSTED_KEYS ""
scripts/config --set-str SYSTEM_REVOCATION_KEYS ""
scripts/config --disable MODULE_SIG
scripts/config --disable DEBUG_INFO
scripts/config --enable DEBUG_INFO_NONE
scripts/config --disable DEBUG_INFO_BTF
scripts/config --disable DEBUG_INFO_DWARF5
scripts/config --disable WERROR

make -s olddefconfig

grep -q 'CONFIG_LOCALVERSION="-flyos"' .config || die "LOCALVERSION não aplicado"
grep -q 'CONFIG_HZ=1000' .config || warn "HZ 1000 não aplicado (config base pode ter sobrescrito)"

log "compilando com ${JOBS} threads"
export KBUILD_BUILD_USER=flyos
export KBUILD_BUILD_HOST=flyos
export KBUILD_BUILD_VERSION=1
export KDEB_PKGVERSION="$PKGVERSION"
if command -v ccache >/dev/null 2>&1; then
  export CCACHE_DIR="${CCACHE_DIR:-$WORK/.ccache}"
  export CCACHE_MAXSIZE="${CCACHE_MAXSIZE:-5G}"
  export CC="ccache ${CC:-gcc}"
  log "ccache habilitado em $CCACHE_DIR"
fi
make -j"$JOBS" bindeb-pkg

log "coletando pacotes"
collect_debs() {
  find "$WORK" -maxdepth 1 -type f \
    \( -name 'linux-image-*.deb' -o -name 'linux-headers-*.deb' \
       -o -name 'linux-libc-dev_*.deb' \) "$@"
}
collect_debs -newer "$SRC/.config" -exec cp -f {} "$DIST/" \;
# bindeb-pkg places debs in the parent directory; fall back to a broad match.
if ! compgen -G "$DIST/linux-image-*.deb" >/dev/null; then
  collect_debs -exec cp -f {} "$DIST/" \;
fi
compgen -G "$DIST/linux-image-*.deb" >/dev/null || die "nenhum .deb do kernel foi gerado"

( cd "$DIST" && sha256sum ./*.deb > SHA256SUMS )
log "Fly Kernel pronto:"
ls -lh "$DIST"
