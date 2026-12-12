# Build do FlyOS

## Princípio

O build inteiro ocorre em **Debian 12 (bookworm)**. Os workflows usam `container: debian:bookworm`;
o runner do GitHub apenas hospeda o contêiner. Nenhum repositório ou pacote de outra
distribuição é usado.

## Pré-requisitos

### Container (recomendado)

- Docker
- ~30 GB livres
- 8 GB RAM (16 GB para o kernel confortável)

```bash
make all
```

Isso executa lint, pacotes, kernel e ISO dentro de `debian:bookworm`.

### Máquina Debian 12

```bash
sudo apt update
sudo apt install -y \
  build-essential pkg-config libgtk-3-dev libgtk-layer-shell-dev libjson-c-dev \
  libglib2.0-dev libpulse-dev ccache \
  librsvg2-bin dpkg-dev debhelper fakeroot \
  bc bison flex libssl-dev libelf-dev libncurses-dev dwarves cpio kmod \
  git curl wget ca-certificates xz-utils zstd rsync jq \
  debootstrap debian-archive-keyring squashfs-tools xorriso mtools \
  grub-pc-bin grub-efi-amd64-bin dosfstools \
  gpg apt-utils python3 shellcheck
```

## Etapas

### 1. Pacotes

```bash
./packages/build-debs.sh
```

Saída em `dist/debs`:

```text
flycore_0.12.0-1_amd64.deb
flyui-shell_0.12.0-1_amd64.deb
flyui-session_0.12.0-1_all.deb
flyos-branding_0.12.0-1_all.deb
flyos-installer_0.12.0-1_all.deb
flyos-base_0.12.0-1_all.deb
SHA256SUMS
```

Para incluir o kernel no mesmo diretório:

```bash
FLYOS_KERNEL_DEBS=dist/kernel ./packages/build-debs.sh
```

### 2. Fly Kernel

```bash
./kernel/build.sh
```

- Baixa `linux-6.12.121.tar.xz` (cache em `work/kernel`) e confere o SHA-256 fixado.
- Baixa `linux-config-6.1` do Debian e converte para 6.12.
- Aplica patches de forma idempotente e mescla `kernel/config/flyos.fragment`.
- Compila com `ccache` quando disponível e gera `.deb` em `dist/kernel`.

Tempo típico: 25–60 min, dependendo de CPU e disco. Use `JOBS=N` para limitar.

### 3. ISO

```bash
sudo ./iso/build-iso.sh
```

Saída:

```text
dist/FlyOS-0.12.0-amd64.iso
dist/FlyOS-0.12.0-amd64.iso.sha256
dist/FlyOS-0.12.0-packages.txt
```

### 4. Teste

```bash
./scripts/test-iso.sh
```

QEMU com 4 GB RAM, UEFI (OVMF) quando disponível. Se `/dev/kvm` existir, usa aceleração.

## Variáveis de ambiente

| Variável | Usada em | Efeito |
|---|---|---|
| `WORK` | kernel/ISO | diretório de trabalho |
| `DIST` | kernel/ISO/pacotes | diretório de saída |
| `JOBS` | kernel | paralelismo |
| `DEBIAN_MIRROR` | ISO | espelho Debian |
| `FLYOS_KERNEL_DEBS` | pacotes | copia kernel para `dist/debs` |
| `FLYOS_DEBS` | ISO | diretório dos pacotes FlyOS |
| `KDEB_PKGVERSION` | kernel | versão dos .deb |
| `FLY_KERNEL_VERSION` | kernel | versão exata (padrão `6.12.121`) |
| `FLY_KERNEL_SHA256` | kernel | checksum obrigatório do tarball |
| `FLY_BORE` | kernel | `1` aplica patch BORE local |
| `FLY_BORE_PATCH` | kernel | caminho do patch quando `FLY_BORE=1` |
| `FLY_KERNEL_PATCHES` | kernel | `0` ignora `kernel/patches` |

## CI

| Workflow | Quando | Resultado |
|---|---|---|
| `CI` | push/PR | lint, FlyCore (testes), FlyUI, pacotes |
| `Fly Kernel` | manual/chamado | `.deb` do kernel (artifact) |
| `Build ISO` | manual/tag `v*` | ISO (artifact e release) |
| `Publish APT` | release/manual | `gh-pages` com repositório assinado |

## Problemas comuns

### `debootstrap` falha por rede

Use um espelho próximo:

```bash
DEBIAN_MIRROR=https://mirror.ufscar.br/debian sudo ./iso/build-iso.sh
```

### `grub-mkrescue: command not found`

Instale `grub-pc-bin grub-efi-amd64-bin xorriso mtools`.

### Kernel demora demais

Reduza a configuração? Não recomendado. Use cache de tarball e de `ccache` no CI. O gargalo
continua sendo compilar milhares de módulos; em máquina local, `JOBS=$(nproc)` e SSD ajudam.
O `ccache` é usado quando instalado (`CCACHE_DIR` em `work/kernel/.ccache`).

### ISO não inicia em UEFI

Verifique se `grub-efi-amd64-bin` está instalado no host de build. O log do `grub-mkrescue`
lista as plataformas embutidas.

### Barra não aparece

```bash
journalctl --user -b | grep -i flyui
FLYUI_CSS=/usr/share/flyui/flyui-shell.css flyui-shell
```

Verifique se o compositor expõe `wlr-layer-shell` (Sway sim; GNOME não).

## Reprodutibilidade

- Versões de pacotes Debian são as do snapshot corrente do bookworm; para builds estritamente
  reproduzíveis, fixe um snapshot em `DEBIAN_MIRROR` (ex.: `snapshot.debian.org`).
- O kernel usa um tarball versionado (`6.12.121`), checksum fixado e configuração determinística.
- `SOURCE_DATE_EPOCH` não é forçado no rootfs; a ISO herda timestamps do build.
