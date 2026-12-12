# FlyOS

[![CI](https://github.com/danilo631/FlyOS/actions/workflows/ci.yml/badge.svg)](https://github.com/danilo631/FlyOS/actions/workflows/ci.yml)
[![Build ISO](https://github.com/danilo631/FlyOS/actions/workflows/build-iso.yml/badge.svg)](https://github.com/danilo631/FlyOS/actions/workflows/build-iso.yml)
[![Fly Kernel](https://github.com/danilo631/FlyOS/actions/workflows/build-kernel.yml/badge.svg)](https://github.com/danilo631/FlyOS/actions/workflows/build-kernel.yml)

**Versão 0.12 "Aquila"** — uma distribuição Linux leve, elegante e rápida, construída sobre Debian.

> Filosofia: menos camadas, estado explícito e controle local.
> Sem telemetria. Sem ruído. Sem dependência de outra distribuição.

FlyOS é uma distribuição Linux para desktop construída **do zero** sobre uma base Debian mínima,
com kernel próprio (**Fly Kernel 6.12.121**), ambiente gráfico próprio (**FlyUI**, Wayland),
daemon de sessão (**FlyCore**), camada de modelo local (**FlyMind**), instalador TUI, imagem ISO
híbrida (UEFI + BIOS) e repositório APT assinado hospedado no GitHub Pages.

## Destaques

| Componente | O que é |
|---|---|
| **Fly Kernel** | Linux 6.12.121 com SHA-256 fixado e configuração para latência baixa, resposta imediata e eficiência energética (PREEMPT, HZ 1000, BBR, ZRAM/ZSTD, squashfs, overlayfs, drivers de laptop). |
| **FlyUI** | Shell Wayland própria em C/GTK3 sobre wlroots/Sway: barra flutuante com vidro fosco, espaços de trabalho, relógio, bateria, volume, rede e menu de energia. |
| **FlyCore** | Daemon de sessão em C: socket Unix, protocolo JSON v1, módulos de monitor, energia, rede, áudio e Sway. Evita `swaymsg`/`pactl` em loop. |
| **FlyMind** | Modelo neural local pequeno, treinado online com dados de `/proc`, que sugere perfil de energia. Experimental, desligado por padrão. |
| **FlyOS Base** | Debian 12 bookworm minimalista, sem snaps, sem telemetria, sem serviços inúteis. |
| **Instalador** | `flyos-installer`: particiona GPT (UEFI e BIOS), copia o sistema, cria usuário, configura GRUB e autologin. |
| **ISO** | Imagem híbrida `FlyOS-0.12.0-amd64.iso`, live + instalação, boot UEFI/BIOS, Plymouth splash. |
| **APT** | Repositório próprio `stable/main` assinado com GPG, publicado no GitHub Pages. |
| **Build** | 100% em containers **Debian 12** no GitHub Actions; o runner apenas hospeda o contêiner. |

## Download

As imagens são geradas pelo workflow **Build ISO** em
[Actions](https://github.com/danilo631/FlyOS/actions/workflows/build-iso.yml). Baixe o artifact
`FlyOS-iso-*` ou a ISO anexada a uma release.

```bash
sha256sum -c FlyOS-0.12.0-amd64.iso.sha256
```

Grave em um pendrive:

```bash
sudo dd if=FlyOS-0.12.0-amd64.iso of=/dev/sdX bs=4M status=progress oflag=sync
```

## Instalação

1. Boot pelo pendrive (UEFI ou BIOS).
2. No FlyUI, abra o terminal (`Super + Enter`).
3. Execute:

```bash
sudo flyos-installer
```

O instalador apaga o disco escolhido, cria ESP + raiz ext4, copia o sistema, instala o GRUB para
UEFI e/ou BIOS, cria seu usuário e configura o autologin.

> ⚠️ Faça backup. O disco escolhido será apagado por completo.

## Repositório APT

```bash
sudo install -d -m 0755 /usr/share/keyrings
curl -fsSL https://danilo631.github.io/FlyOS/flyos-archive-keyring.gpg \
  | sudo tee /usr/share/keyrings/flyos-archive-keyring.gpg >/dev/null

echo "deb [signed-by=/usr/share/keyrings/flyos-archive-keyring.gpg] \
https://danilo631.github.io/FlyOS/ stable main" \
  | sudo tee /etc/apt/sources.list.d/flyos.list

sudo apt update
sudo apt install flycore flyui-session flyos-base
```

O repositório publicado é assinado; não use `[trusted=yes]`. Veja [docs/APT.md](docs/APT.md).

## Build local

Requisitos: Linux com Docker (o host serve apenas para executar o contêiner Debian) e ~20 GB livres.

```bash
make debs        # pacotes FlyOS em dist/debs
make kernel      # Fly Kernel em dist/kernel (demorado)
make iso         # ISO em dist/ (usa kernel pré-compilado)
make test-iso    # smoke test com QEMU (se instalado)
```

Ou tudo em container Debian, sem depender do host:

```bash
make all
```

## Estrutura

```text
.github/workflows/   CI, kernel, ISO e publicação do APT
branding/            logo, wallpaper e tema Plymouth
flycore/             daemon de sessão, protocolo, módulos e testes
flyui/               FlyUI: shell em C, sessão Sway, tema GTK, wofi
iso/                 construção da ISO, instalador, arquivos de rootfs
kernel/              configuração e build do Fly Kernel
packages/            empacotamento .deb
scripts/             utilitários (APT, testes, versão)
apt/                 sources.list, chaveiro e documentação do repositório
docs/                arquitetura, design, build, instalação, kernel, APT, segurança, FlyMind e benchmarks
```

## Desenvolvimento

```bash
git clone https://github.com/danilo631/FlyOS.git
cd FlyOS
make lint
```

Leia [CONTRIBUTING.md](CONTRIBUTING.md) e [docs/ARCHITECTURE.md](docs/ARCHITECTURE.md).

## Licença

GPL-3.0-or-later para o projeto. O Fly Kernel é derivado do Linux e permanece GPL-2.0-only.
Marcas e nomes de terceiros pertencem aos seus donos.
