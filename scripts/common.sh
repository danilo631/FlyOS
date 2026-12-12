#!/usr/bin/env bash
# Shared helpers for FlyOS build scripts.
set -euo pipefail

FLYOS_ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
FLYOS_VERSION="$(tr -d '[:space:]' < "$FLYOS_ROOT/VERSION")"
FLYOS_CODENAME="${FLYOS_CODENAME:-Aquila}"
FLYOS_ARCH="${FLYOS_ARCH:-amd64}"
FLYOS_SUITE="${FLYOS_SUITE:-bookworm}"

export FLYOS_ROOT FLYOS_VERSION FLYOS_CODENAME FLYOS_ARCH FLYOS_SUITE

log()  { printf '\033[1;34m==>\033[0m %s\n' "$*"; }
warn() { printf '\033[1;33m[flyos:warn]\033[0m %s\n' "$*" >&2; }
die()  { printf '\033[1;31m[flyos:error]\033[0m %s\n' "$*" >&2; exit 1; }

require_root() {
  [ "$(id -u)" -eq 0 ] || die "execute como root: sudo $0"
}

require_cmd() {
  command -v "$1" >/dev/null 2>&1 || die "comando ausente: $1"
}

# Run a command inside a prepared root filesystem.
chroot_run() {
  local rootfs="$1"; shift
  chroot "$rootfs" /usr/bin/env \
    DEBIAN_FRONTEND=noninteractive \
    LANG=C.UTF-8 \
    LC_ALL=C.UTF-8 \
    HOME=/root \
    PATH=/usr/local/sbin:/usr/local/bin:/usr/sbin:/usr/bin:/sbin:/bin \
    "$@"
}
