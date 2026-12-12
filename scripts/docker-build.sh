#!/usr/bin/env bash
# Build completo em container Debian 12, sem repositórios de outras distribuições.
set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
require_docker() { command -v docker >/dev/null 2>&1 || { echo "Docker não encontrado" >&2; exit 1; }; }
require_docker

docker run --rm -i \
    -v "$ROOT:/src" \
    -w /src \
    -e DEBIAN_FRONTEND=noninteractive \
    debian:bookworm bash -lc '
set -e
apt-get update
apt-get install -y --no-install-recommends \
  build-essential pkg-config libgtk-3-dev libgtk-layer-shell-dev libjson-c-dev \
  libglib2.0-dev libpulse-dev ccache \
  librsvg2-bin dpkg-dev debhelper fakeroot \
  bc bison flex libssl-dev libelf-dev libncurses-dev dwarves cpio kmod \
  git curl wget ca-certificates xz-utils zstd rsync jq \
  debootstrap debian-archive-keyring squashfs-tools xorriso mtools \
  grub-pc-bin grub-efi-amd64-bin dosfstools \
  gpg apt-utils python3 shellcheck
bash ./scripts/lint.sh
bash ./packages/build-debs.sh
bash ./kernel/build.sh
bash ./iso/build-iso.sh
'
