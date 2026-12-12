#!/usr/bin/env bash
# Build the Fly Kernel (Linux 6.12 LTS) as Debian packages.
set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
# shellcheck source=../scripts/common.sh
. "$ROOT/scripts/common.sh"

KVER="${FLY_KERNEL_VERSION:-6.12}"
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

if [ ! -d "$WORK/linux-${KVER}" ]; then
  log "extraindo kernel"
  tar -C "$WORK" -xf "$TARBALL"
fi

SRC="$WORK/linux-${KVER}"
[ -f "$SRC/Makefile" ] || die "árvore do kernel inválida: $SRC"
cd "$SRC"

log "preparando configuração (base Debian 12 + fragmento FlyOS)"
if [ ! -f .config.flyos-base ]; then
  if apt-get download linux-config-6.1 >/dev/null 2>&1; then
    CFG_DEB="$(ls -1t linux-config-6.1_*.deb | head -n1)"
    dpkg-deb -x "$CFG_DEB" "$WORK/debian-config"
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

if [ "${FLY_KERNEL_PATCHES:-1}" = "1" ]; then
  shopt -s nullglob
  for p in "$ROOT"/kernel/patches/*.patch; do
    log "aplicando $(basename "$p")"
    git apply "$p"
  done
  shopt -u nullglob
fi

if [ "${FLY_BORE:-0}" = "1" ]; then
  log "aplicando BORE scheduler"
  BORE_DIR="$WORK/bore-scheduler"
  if [ ! -d "$BORE_DIR" ]; then
    git clone --depth 1 https://github.com/firelzrd/bore-scheduler.git "$BORE_DIR"
  fi
  bpatch="$(find "$BORE_DIR" -iname "*${KVER}*" -name '*.patch' | sort -V | tail -n1 || true)"
  [ -n "$bpatch" ] || die "patch BORE para $KVER não encontrado"
  git apply "$bpatch"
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

log "compilando com $(nproc) threads"
export KBUILD_BUILD_USER=flyos
export KBUILD_BUILD_HOST=flyos
export KBUILD_BUILD_VERSION=1
export KDEB_PKGVERSION="$PKGVERSION"
make -j"$JOBS" bindeb-pkg

log "coletando pacotes"
find "$WORK" -maxdepth 1 -type f -name 'linux-*.deb' -newer "$SRC/.config" -print -exec cp -f {} "$DIST/" \;
# bindeb-pkg places debs in the parent directory; fall back to a broad match.
if ! compgen -G "$DIST/linux-*.deb" >/dev/null; then
  find "$WORK" -maxdepth 1 -type f -name 'linux-*.deb' -exec cp -f {} "$DIST/" \;
fi
compgen -G "$DIST/linux-*.deb" >/dev/null || die "nenhum .deb do kernel foi gerado"

( cd "$DIST" && sha256sum ./*.deb > SHA256SUMS )
log "Fly Kernel pronto:"
ls -lh "$DIST"
