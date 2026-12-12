#!/usr/bin/env bash
# Build all FlyOS .deb packages into dist/debs.
set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
# shellcheck source=../scripts/common.sh
. "$ROOT/scripts/common.sh"

DIST="${DIST:-$ROOT/dist/debs}"
BUILD="${BUILD:-$ROOT/work/packages}"
KDEB_VERSION="${KDEB_VERSION:-${FLYOS_VERSION}-1}"
KERNEL_DEBS="${FLYOS_KERNEL_DEBS:-}"

require_cmd dpkg-deb
require_cmd make

rm -rf "$BUILD"
mkdir -p "$BUILD" "$DIST"
# Evita publicar .deb antigos se um pacote deixar de ser gerado.
for old in flycore flyui-shell flyui-session flyos-branding flyos-installer flyos-base; do
  rm -f "$DIST/${old}_"*.deb
done

write_control() {
  local stage="$1" name="$2" version="$3" arch="$4" depends="$5" desc="$6"
  mkdir -p "$stage/DEBIAN"
  {
    printf 'Package: %s\n' "$name"
    printf 'Version: %s\n' "$version"
    printf 'Architecture: %s\n' "$arch"
    printf 'Maintainer: FlyOS Contributors <flyos@users.noreply.github.com>\n'
    printf 'Section: %s\n' "${SECTION:-misc}"
    printf 'Priority: optional\n'
    [ -n "$depends" ] && printf 'Depends: %s\n' "$depends"
    printf 'Installed-Size: %s\n' "$(du -sk "$stage" | cut -f1)"
    printf 'Description: %s\n' "$desc"
  } > "$stage/DEBIAN/control"
  chmod 0644 "$stage/DEBIAN/control"
}

build_deb() {
  local stage="$1" name="$2" version="$3" arch="$4" depends="$5" desc="$6"
  write_control "$stage" "$name" "$version" "$arch" "$depends" "$desc"
  dpkg-deb --root-owner-group --build "$stage" "$DIST/${name}_${version}_${arch}.deb" >/dev/null
  log "gerado ${name}_${version}_${arch}.deb"
}

# ---------------------------------------------------------------------------
# flycore (daemon de sessão)
# ---------------------------------------------------------------------------
log "compilando flycore"
make -C "$ROOT/flycore" clean all
STAGE="$BUILD/flycore"
mkdir -p "$STAGE/usr/bin" \
         "$STAGE/usr/lib/systemd/user" \
         "$STAGE/usr/share/doc/flycore"
install -m 0755 "$ROOT/flycore/build/flycore" "$STAGE/usr/bin/flycore"
install -m 0755 "$ROOT/flycore/build/flyctl" "$STAGE/usr/bin/flyctl"
install -m 0644 "$ROOT/flycore/flycore.service" \
  "$STAGE/usr/lib/systemd/user/flycore.service"
install -m 0644 "$ROOT/flycore/README.md" "$STAGE/usr/share/doc/flycore/README.md"
build_deb "$STAGE" flycore "$KDEB_VERSION" amd64 \
  "libglib2.0-0 (>= 2.66), libjson-c5, libpulse0, libpulse-mainloop-glib0, systemd" \
  "FlyCore: daemon de sessão e barramento de estado do FlyOS"

# ---------------------------------------------------------------------------
# flyui-shell (C)
# ---------------------------------------------------------------------------
log "compilando flyui-shell"
make -C "$ROOT/flyui" clean all
STAGE="$BUILD/flyui-shell"
mkdir -p "$STAGE/usr/bin" "$STAGE/usr/share/flyui" "$STAGE/usr/share/doc/flyui-shell"
install -m 0755 "$ROOT/flyui/build/flyui-shell" "$STAGE/usr/bin/flyui-shell"
cp "$ROOT/flyui/theme/flyui-shell.css" "$STAGE/usr/share/flyui/flyui-shell.css"
cp "$ROOT/flyui/README.md" "$STAGE/usr/share/doc/flyui-shell/README.md"
build_deb "$STAGE" flyui-shell "$KDEB_VERSION" amd64 \
  "libgtk-3-0 (>= 3.24), libgtk-layer-shell0, libjson-c5" \
  "FlyUI shell: barra Wayland em GTK3 para o FlyOS"

# ---------------------------------------------------------------------------
# flyui-session
# ---------------------------------------------------------------------------
log "empacotando flyui-session"
STAGE="$BUILD/flyui-session"
mkdir -p "$STAGE"/usr/bin \
         "$STAGE"/etc/flyui/sway \
         "$STAGE"/etc/flyui/wofi \
         "$STAGE"/etc/gtk-3.0 \
         "$STAGE"/etc/gtk-4.0 \
         "$STAGE"/etc/skel/.config/gtk-3.0 \
         "$STAGE"/etc/skel/.config/gtk-4.0 \
         "$STAGE"/usr/share/wayland-sessions \
         "$STAGE"/usr/share/doc/flyui-session

install -m 0755 "$ROOT/flyui/session/flyui-session" "$STAGE/usr/bin/flyui-session"
install -m 0755 "$ROOT/flyui/session/flyui-wofi" "$STAGE/usr/bin/flyui-wofi"
install -m 0755 "$ROOT/flyui/session/flyui-power-menu" "$STAGE/usr/bin/flyui-power-menu"
install -m 0755 "$ROOT/flyui/session/flyui-audio" "$STAGE/usr/bin/flyui-audio"
install -m 0755 "$ROOT/flyui/session/flyui-lock" "$STAGE/usr/bin/flyui-lock"
install -m 0755 "$ROOT/flyui/session/flyui-idle" "$STAGE/usr/bin/flyui-idle"
install -m 0644 "$ROOT/flyui/session/sway/config" "$STAGE/etc/flyui/sway/config"
install -m 0644 "$ROOT/flyui/session/wofi/config" "$STAGE/etc/flyui/wofi/config"
install -m 0644 "$ROOT/flyui/session/wofi/style.css" "$STAGE/etc/flyui/wofi/style.css"
install -m 0644 "$ROOT/flyui/session/flyui.desktop" "$STAGE/usr/share/wayland-sessions/flyui.desktop"
install -m 0644 "$ROOT/flyui/theme/gtk-3.0/settings.ini" "$STAGE/etc/gtk-3.0/settings.ini"
install -m 0644 "$ROOT/flyui/theme/gtk-4.0/settings.ini" "$STAGE/etc/gtk-4.0/settings.ini"
install -m 0644 "$ROOT/flyui/theme/gtk-3.0/gtk.css" "$STAGE/etc/skel/.config/gtk-3.0/gtk.css"
install -m 0644 "$ROOT/flyui/theme/gtk-4.0/gtk.css" "$STAGE/etc/skel/.config/gtk-4.0/gtk.css"
cp "$ROOT/flyui/README.md" "$STAGE/usr/share/doc/flyui-session/README.md"
build_deb "$STAGE" flyui-session "$KDEB_VERSION" all \
  "flycore, flyui-shell, dbus, sway (>= 1.7), foot, wofi, mako-notifier, swaybg, swayidle, swaylock, procps, grim, slurp, wl-clipboard, brightnessctl, playerctl, network-manager, pipewire, pipewire-pulse, wireplumber, pulseaudio-utils, xdg-desktop-portal-wlr, xdg-desktop-portal-gtk, mate-polkit, fonts-inter, fonts-jetbrains-mono, fonts-noto-color-emoji, adwaita-icon-theme" \
  "Sessão FlyUI (Sway + FlyCore + FlyUI shell + tema) para o FlyOS"

# ---------------------------------------------------------------------------
# flyos-branding
# ---------------------------------------------------------------------------
log "empacotando flyos-branding"
STAGE="$BUILD/flyos-branding"
mkdir -p "$STAGE"/usr/share/backgrounds/flyos \
         "$STAGE"/usr/share/flyos \
         "$STAGE"/usr/share/plymouth/themes/flyos \
         "$STAGE"/usr/share/doc/flyos-branding

require_cmd rsvg-convert
rsvg-convert -w 3840 -h 2160 "$ROOT/branding/wallpaper.svg" -o "$STAGE/usr/share/backgrounds/flyos/flyos-wallpaper.png"
rsvg-convert -w 512 -h 512 "$ROOT/branding/logo.svg" -o "$STAGE/usr/share/flyos/flyos-logo.png"
install -m 0644 "$ROOT/branding/logo.svg" "$STAGE/usr/share/flyos/flyos-logo.svg"
install -m 0644 "$ROOT/branding/wallpaper.svg" "$STAGE/usr/share/backgrounds/flyos/flyos-wallpaper.svg"
install -m 0644 "$ROOT/branding/plymouth/flyos.plymouth" "$STAGE/usr/share/plymouth/themes/flyos/flyos.plymouth"
install -m 0644 "$ROOT/branding/plymouth/flyos.script" "$STAGE/usr/share/plymouth/themes/flyos/flyos.script"
rsvg-convert -w 320 -h 320 "$ROOT/branding/logo.svg" -o "$STAGE/usr/share/plymouth/themes/flyos/logo.png"
cp "$ROOT/branding/README.md" "$STAGE/usr/share/doc/flyos-branding/README.md"
build_deb "$STAGE" flyos-branding "$KDEB_VERSION" all \
  "fonts-inter, plymouth, plymouth-themes" \
  "Identidade visual do FlyOS: logo, wallpaper e splash Plymouth"

# ---------------------------------------------------------------------------
# flyos-installer
# ---------------------------------------------------------------------------
log "empacotando flyos-installer"
STAGE="$BUILD/flyos-installer"
mkdir -p "$STAGE/usr/bin" "$STAGE/usr/share/applications" "$STAGE/usr/share/doc/flyos-installer"
install -m 0755 "$ROOT/iso/installer/flyos-installer" "$STAGE/usr/bin/flyos-installer"
cat > "$STAGE/usr/share/applications/flyos-installer.desktop" <<'EOF'
[Desktop Entry]
Type=Application
Name=Instalar o FlyOS
Comment=Instala o FlyOS no disco (UEFI ou BIOS)
Exec=foot -e sudo flyos-installer
Icon=drive-harddisk
Terminal=false
Categories=System;
Keywords=flyos;install;instalar;
EOF
cp "$ROOT/docs/INSTALL.md" "$STAGE/usr/share/doc/flyos-installer/INSTALL.md"
build_deb "$STAGE" flyos-installer "$KDEB_VERSION" all \
  "dialog, parted, dosfstools, e2fsprogs, rsync, util-linux, grub2-common, grub-efi-amd64-bin, grub-pc-bin, efibootmgr, os-prober, console-setup, locales, tzdata" \
  "Instalador do FlyOS para UEFI e BIOS"

# ---------------------------------------------------------------------------
# flyos-base (metapackage)
# ---------------------------------------------------------------------------
log "empacotando flyos-base"
STAGE="$BUILD/flyos-base"
mkdir -p "$STAGE/usr/share/doc/flyos-base" "$STAGE/DEBIAN"
cat > "$STAGE/usr/share/doc/flyos-base/README.md" <<'EOF'
# flyos-base

Metapackage que instala o conjunto de aplicativos e serviços padrão do FlyOS 0.12.
EOF
install -m 0644 "$ROOT/apt/flyos.list" "$STAGE/usr/share/doc/flyos-base/flyos.list"
SECTION=metapackages build_deb "$STAGE" flyos-base "$KDEB_VERSION" all \
  "flyui-session, firefox-esr, thunar, mousepad, mpv, imv, file-roller, pavucontrol, gnome-calculator, gnome-text-editor, gnome-disk-utility, network-manager, wireless-regdb, pipewire-audio, alsa-ucm-conf, bluez, flatpak, power-profiles-daemon, upower, curl, wget, htop, less, nano, vim-tiny, sudo, rsync, unzip, zip, p7zip-full, xdg-utils, xdg-user-dirs, systemd-zram-generator, fonts-liberation2" \
  "Conjunto padrão de aplicativos e serviços do FlyOS"

# ---------------------------------------------------------------------------
# Kernel packages (optional)
# ---------------------------------------------------------------------------
if [ -n "$KERNEL_DEBS" ]; then
  [ -d "$KERNEL_DEBS" ] || die "FLYOS_KERNEL_DEBS não é um diretório: $KERNEL_DEBS"
  shopt -s nullglob
  for deb in "$KERNEL_DEBS"/*.deb; do
    cp -f "$deb" "$DIST/"
  done
  shopt -u nullglob
  log "kernel .deb copiados de $KERNEL_DEBS"
fi

sha256sum "$DIST"/*.deb > "$DIST/SHA256SUMS"
log "pacotes prontos em $DIST"
ls -lh "$DIST"
