#!/usr/bin/env bash
# Monta a ISO híbrida do FlyOS (live + instalador) dentro de um ambiente Debian.
set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
# shellcheck source=../scripts/common.sh
. "$ROOT/scripts/common.sh"

VERSION="$FLYOS_VERSION"
WORK="${WORK:-$ROOT/work/iso}"
ROOTFS="$WORK/rootfs"
MEDIA="$WORK/media"
DIST="${DIST:-$ROOT/dist}"
DEBS="${FLYOS_DEBS:-$DIST/debs}"
KERNEL_DEBS="${FLYOS_KERNEL_DEBS:-$DIST/kernel}"
MIRROR="${DEBIAN_MIRROR:-http://deb.debian.org/debian}"
SECURITY_MIRROR="${DEBIAN_SECURITY_MIRROR:-http://security.debian.org/debian-security}"
ISO="$DIST/FlyOS-${VERSION}-amd64.iso"

require_root
require_cmd debootstrap
require_cmd mksquashfs
require_cmd grub-mkrescue
require_cmd xorriso
require_cmd chroot
require_cmd rsync

[ -d "$DEBS" ] || die "pacotes FlyOS não encontrados em $DEBS (rode packages/build-debs.sh)"
compgen -G "$DEBS/flyui-session_*.deb" >/dev/null || die "flyui-session .deb ausente em $DEBS"
compgen -G "$DEBS/flycore_*.deb" >/dev/null || die "flycore .deb ausente em $DEBS"
[ -d "$KERNEL_DEBS" ] || die "kernel .deb não encontrado em $KERNEL_DEBS (rode kernel/build.sh)"
compgen -G "$KERNEL_DEBS/linux-image-*.deb" >/dev/null || die "linux-image-*.deb ausente em $KERNEL_DEBS"
compgen -G "$KERNEL_DEBS/linux-headers-*.deb" >/dev/null || warn "headers do Fly Kernel ausentes; seguindo sem headers"

mkdir -p "$DIST"
rm -rf "$ROOTFS" "$MEDIA"
mkdir -p "$ROOTFS" "$MEDIA/live" "$MEDIA/boot/grub"

log "debootstrap Debian 12 bookworm (repositórios Debian)"
debootstrap --arch=amd64 --variant=minbase \
    --components=main,contrib,non-free,non-free-firmware \
    --include=ca-certificates,gnupg \
    bookworm "$ROOTFS" "$MIRROR"

cat > "$ROOTFS/etc/apt/sources.list" <<EOF
deb $MIRROR bookworm main contrib non-free non-free-firmware
deb $MIRROR bookworm-updates main contrib non-free non-free-firmware
deb $SECURITY_MIRROR bookworm-security main contrib non-free non-free-firmware
EOF

cp -f /etc/resolv.conf "$ROOTFS/etc/resolv.conf"

# Dentro do chroot não há systemd rodando: impede que postinsts iniciem serviços.
printf '#!/bin/sh\nexit 101\n' > "$ROOTFS/usr/sbin/policy-rc.d"
chmod 0755 "$ROOTFS/usr/sbin/policy-rc.d"

chroot_run "$ROOTFS" apt-get update
chroot_run "$ROOTFS" apt-get install -y --no-install-recommends apt-utils

log "instalando pacotes do sistema (pode levar 10-20 min)"
mapfile -t PKGS < <(grep -vE '^[[:space:]]*(#|$)' "$ROOT/iso/packages.list")

# O postinst dos kernels roda update-grub, que falha em chroot sem /proc.
# Trocamos o script por um stub apenas durante a instalação dos kernels.
GRUB_REAL="$ROOTFS/usr/sbin/update-grub.flyos-real"

grub_disable() {
    [ -f "$ROOTFS/usr/sbin/update-grub" ] || return 0
    [ -f "$GRUB_REAL" ] || mv "$ROOTFS/usr/sbin/update-grub" "$GRUB_REAL"
    printf '#!/bin/sh\nexit 0\n' > "$ROOTFS/usr/sbin/update-grub"
    chmod 0755 "$ROOTFS/usr/sbin/update-grub"
}

grub_restore() {
    [ -f "$GRUB_REAL" ] && mv -f "$GRUB_REAL" "$ROOTFS/usr/sbin/update-grub"
    return 0
}
trap grub_restore EXIT

# Tudo, menos o kernel Debian de recuperação.
mapfile -t PKGS_NOKERNEL < <(printf '%s\n' "${PKGS[@]}" | grep -vx 'linux-image-amd64' || true)
chroot_run "$ROOTFS" apt-get install -y --no-install-recommends "${PKGS_NOKERNEL[@]}"

# Kernel Debian de recuperação, para o caso de o Fly Kernel falhar em algum hardware.
grub_disable
chroot_run "$ROOTFS" apt-get install -y --no-install-recommends linux-image-amd64
grub_restore

log "instalando pacotes FlyOS e Fly Kernel"
tmp_debs=/tmp/flyos-debs
rm -rf "${ROOTFS:?}$tmp_debs"
mkdir -p "$ROOTFS$tmp_debs"
for pkg in flycore flyui-shell flyui-session flyos-branding flyos-installer flyos-base; do
    compgen -G "$DEBS/${pkg}_*.deb" >/dev/null || die "pacote ausente: $pkg"
    cp -f "$DEBS/${pkg}_"*.deb "$ROOTFS$tmp_debs/"
done
cp -f "$KERNEL_DEBS"/linux-image-*.deb "$ROOTFS$tmp_debs/"
if compgen -G "$KERNEL_DEBS/linux-headers-*.deb" >/dev/null; then
    cp -f "$KERNEL_DEBS"/linux-headers-*.deb "$ROOTFS$tmp_debs/"
fi
# linux-libc-dev do kernel não é copiado: substituiria o do Debian.
grub_disable
chroot_run "$ROOTFS" bash -c 'apt-get install -y /tmp/flyos-debs/*.deb'
grub_restore
chroot_run "$ROOTFS" dpkg-query -W flycore flyui-shell flyui-session flyos-branding flyos-installer flyos-base >/dev/null

log "aplicando arquivos do FlyOS"
cp -a "$ROOT/iso/chroot/." "$ROOTFS/"
chmod 0440 "$ROOTFS/etc/sudoers.d/99-flyos-live"
install -Dm644 "$ROOT/apt/flyos-archive-keyring.gpg" \
    "$ROOTFS/usr/share/keyrings/flyos-archive-keyring.gpg"
install -Dm644 "$ROOT/apt/flyos.list" \
    "$ROOTFS/etc/apt/sources.list.d/flyos.list"

# --- Usuário live -----------------------------------------------------------
for g in audio video input render netdev bluetooth plugdev; do
    chroot_run "$ROOTFS" getent group "$g" >/dev/null 2>&1 || \
        chroot_run "$ROOTFS" groupadd -r "$g" || true
done
if ! chroot_run "$ROOTFS" id fly >/dev/null 2>&1; then
    chroot_run "$ROOTFS" useradd -m -c "FlyOS" -s /bin/bash \
        -G audio,video,input,render,netdev,bluetooth,plugdev fly
fi
# O live entra por autologin e usa sudo NOPASSWD apenas no pendrive.
# A conta não tem senha utilizável: nada de credencial padrão "fly:fly".
chroot_run "$ROOTFS" usermod -p '!' fly
chroot_run "$ROOTFS" passwd -l root >/dev/null 2>&1 || true
chroot_run "$ROOTFS" chown -R fly:fly /home/fly
# O usuário criado por useradd -m herda o .bash_profile do skel; garante o live.
cp -f "$ROOT/iso/chroot/etc/skel/.bash_profile" "$ROOTFS/home/fly/.bash_profile"
chroot_run "$ROOTFS" chown fly:fly /home/fly/.bash_profile

# --- Locale / fuso / teclado ------------------------------------------------
cat >> "$ROOTFS/etc/locale.gen" <<'EOF'
pt_BR.UTF-8 UTF-8
en_US.UTF-8 UTF-8
EOF
chroot_run "$ROOTFS" locale-gen
echo 'LANG=pt_BR.UTF-8' > "$ROOTFS/etc/default/locale"
ln -sf /usr/share/zoneinfo/America/Sao_Paulo "$ROOTFS/etc/localtime"
echo 'America/Sao_Paulo' > "$ROOTFS/etc/timezone"
chroot_run "$ROOTFS" setupcon --save-only >/dev/null 2>&1 || true

# --- Serviços e initramfs ---------------------------------------------------
chroot_run "$ROOTFS" systemctl enable NetworkManager bluetooth fstrim.timer systemd-timesyncd getty@tty1 >/dev/null 2>&1 || true
chroot_run "$ROOTFS" plymouth-set-default-theme flyos >/dev/null 2>&1 || warn "tema Plymouth não definido"
chroot_run "$ROOTFS" update-initramfs -u -k all
rm -f "$ROOTFS/usr/sbin/policy-rc.d"

# --- Limpeza ----------------------------------------------------------------
chroot_run "$ROOTFS" apt-get clean
rm -rf "$ROOTFS"/var/lib/apt/lists/* \
       "$ROOTFS"/var/cache/apt/* \
       "$ROOTFS"/tmp/flyos-debs \
       "$ROOTFS"/tmp/* \
       "$ROOTFS"/root/.cache \
       "$ROOTFS"/root/.bash_history
: > "$ROOTFS/etc/machine-id"
: > "$ROOTFS/var/lib/dbus/machine-id" 2>/dev/null || true
rm -f "$ROOTFS"/etc/ssh/ssh_host_* 2>/dev/null || true
find "$ROOTFS/var/log" -type f -exec truncate -s 0 {} \; 2>/dev/null || true

# --- Kernel e initrd --------------------------------------------------------
KERNEL_IMG="$(ls -1 "$ROOTFS"/boot/vmlinuz-*-flyos 2>/dev/null | sort -V | tail -n1 || true)"
if [ -n "$KERNEL_IMG" ]; then
    KREL="${KERNEL_IMG##*/vmlinuz-}"
    log "Fly Kernel: $KREL"
else
    KERNEL_IMG="$(ls -1 "$ROOTFS"/boot/vmlinuz-* 2>/dev/null | sort -V | tail -n1 || true)"
    [ -n "$KERNEL_IMG" ] || die "nenhum kernel encontrado no rootfs"
    KREL="${KERNEL_IMG##*/vmlinuz-}"
    warn "Fly Kernel não instalado; usando kernel Debian $KREL"
fi
INITRD="$ROOTFS/boot/initrd.img-$KREL"
[ -f "$INITRD" ] || die "initrd não encontrado: $INITRD"

cp -f "$KERNEL_IMG" "$MEDIA/live/vmlinuz"
cp -f "$INITRD" "$MEDIA/live/initrd.img"

FALLBACK_IMG=""
shopt -s nullglob
for img in "$ROOTFS"/boot/vmlinuz-*; do
    case "$img" in
        *-flyos) continue ;;
        *) FALLBACK_IMG="$img" ;;
    esac
done
shopt -u nullglob
if [ -n "$FALLBACK_IMG" ]; then
    FKREL="${FALLBACK_IMG##*/vmlinuz-}"
    if [ -f "$ROOTFS/boot/initrd.img-$FKREL" ]; then
        cp -f "$FALLBACK_IMG" "$MEDIA/live/vmlinuz-fallback"
        cp -f "$ROOTFS/boot/initrd.img-$FKREL" "$MEDIA/live/initrd-fallback.img"
        log "kernel de recuperação Debian: $FKREL"
    fi
fi

# --- GRUB / squashfs / ISO --------------------------------------------------
sed "s/FlyOS 0\.12/FlyOS $VERSION/g" "$ROOT/iso/grub/grub.cfg" > "$MEDIA/boot/grub/grub.cfg"

log "criando squashfs (zstd)"
mksquashfs "$ROOTFS" "$MEDIA/live/filesystem.squashfs" \
    -comp zstd -Xcompression-level 15 -b 1M -noappend -no-progress \
    -processors "$(nproc)" \
    -e proc sys dev run tmp var/cache/apt var/lib/apt/lists var/log

log "gerando ISO híbrida (UEFI + BIOS)"
grub-mkrescue -o "$ISO" --volid=FLYOS_012 "$MEDIA" >/dev/null
[ -s "$ISO" ] || die "ISO não foi gerada"

log "manifesto e checksums"
chroot_run "$ROOTFS" dpkg-query -W -f='${Package} ${Version}\n' \
    > "$DIST/FlyOS-${VERSION}-packages.txt" 2>/dev/null || true
( cd "$DIST" && sha256sum "$(basename "$ISO")" > "$(basename "$ISO").sha256" )

log "ISO pronta: $ISO"
ls -lh "$ISO" "$ISO.sha256"
