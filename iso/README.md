# ISO do FlyOS

O build da ISO é feito **inteiramente em Debian 12** (container ou máquina Debian).
Ele usa apenas os repositórios Debian, não depende de snaps e não chama scripts de
distribuições derivadas.

## Pipeline

1. `debootstrap` de `bookworm` (main, contrib, non-free, non-free-firmware).
2. Instalação do rootfs mínimo + firmware + Wayland + aplicativos.
3. Instalação dos `.deb` do FlyOS (FlyCore, FlyUI, branding, instalador) e do Fly Kernel.
4. Overlay de configuração: usuário `fly`, autologin, locale pt_BR, zram, sysctl, Plymouth.
5. `update-initramfs` e tema de boot.
6. `mksquashfs` com ZSTD.
7. Menu GRUB com Fly Kernel, modo de compatibilidade e kernel Debian de recuperação.
8. `grub-mkrescue` gera ISO híbrida (UEFI + BIOS).

## Requisitos (Debian 12)

```bash
sudo apt install debootstrap debian-archive-keyring gnupg \
  squashfs-tools xorriso mtools grub-pc-bin grub-efi-amd64-bin \
  dosfstools rsync xz-utils zstd
```

## Executar

```bash
./packages/build-debs.sh
./kernel/build.sh            # demorado; gera dist/kernel
sudo ./iso/build-iso.sh
```

Variáveis:

| Variável | Padrão | Descrição |
|---|---|---|
| `DIST` | `dist` | destino da ISO |
| `DEBIAN_MIRROR` | `http://deb.debian.org/debian` | espelho Debian |
| `FLYOS_DEBS` | `dist/debs` | pacotes FlyOS |
| `FLYOS_KERNEL_DEBS` | `dist/kernel` | pacotes do Fly Kernel |

## Saída

```text
dist/FlyOS-0.12.0-amd64.iso
dist/FlyOS-0.12.0-amd64.iso.sha256
dist/FlyOS-0.12.0-packages.txt
```

## Teste

```bash
./scripts/test-iso.sh dist/FlyOS-0.12.0-amd64.iso
```

O script usa QEMU com UEFI (OVMF) quando disponível. Sem KVM o boot é lento, mas funcional.
