# Arquitetura do FlyOS

## Visão em camadas

```text
┌──────────────────────────────────────────────────────────────┐
│ Aplicativos: Firefox, Thunar, Text Editor, MPV, Flatpak       │
├──────────────────────────────────────────────────────────────┤
│ FlyUI: flyui-shell (C/GTK3) · Sway/wlroots · wofi · mako      │
├──────────────────────────────────────────────────────────────┤
│ FlyCore: daemon de sessão (UDS/JSON) · FlyMind (modelo local) │
├──────────────────────────────────────────────────────────────┤
│ FlyOS Base: branding, instalador, metapackage, ajustes        │
├──────────────────────────────────────────────────────────────┤
│ Debian 12 (bookworm): libc, systemd, APT, firmware            │
├──────────────────────────────────────────────────────────────┤
│ Fly Kernel 6.12 LTS: preempt, HZ 1000, BBR, ZRAM, drivers     │
└──────────────────────────────────────────────────────────────┘
```

Cada camada é substituível. O FlyOS **não é um remaster de outra distribuição**: o rootfs
nasce de `debootstrap bookworm`, e somente repositórios Debian são consultados no build.

## Componentes

### Fly Kernel (`kernel/`)

- Tarball oficial do kernel.org (`linux-6.12.121.tar.xz`) com SHA-256 fixado.
- Config base do Debian 12 (`linux-config-6.1`) para cobertura de hardware.
- Fragmento `flyos.fragment` para latência, energia, I/O, memória e filesystems.
- Empacotamento com `make bindeb-pkg`, gerando `linux-image` e `linux-headers`.
- Sem patches obrigatórios; `patches/*.patch` é um ponto de extensão.

### FlyUI (`flyui/`)

- **Compositor:** Sway 1.7 (wlroots, Bookworm). Escolhido por maturidade, baixo consumo e
  suporte a `wlr-layer-shell`, em vez de manter um compositor próprio imaturo.
- **Shell:** `flyui-shell`, binário C/GTK3 com uma janela `wlr-layer-shell` ancorada no topo.
  Não há runtime web, Electron ou extensões dinâmicas.
- **Sessão:** `flyui-session` exporta variáveis Wayland e inicia o Sway com a configuração
  `/etc/flyui/sway/config`.
- **Lançador:** `wofi` com tema escuro e acento azul.
- **Energia:** `flyui-power-menu` (bloquear, suspender, sair, reiniciar, desligar).
- **Tema:** Adwaita-dark + CSS de acento FlyOS; Inter como fonte de UI.
- **Autostart:** `Mako` (notificações), `swaybg` (wallpaper), `flyui-idle` (lock/suspend),
  agente polkit Mate e a barra.

### FlyCore (`flycore/`)

- Daemon de sessão em C/GLib, iniciado por `flyui-session` (unit systemd de usuário ou
  processo filho, com queda para o binário).
- Socket Unix em `$XDG_RUNTIME_DIR/flycore.sock`, JSON por linha, protocolo v1, limite de
  64 KiB, `SO_PEERCRED` e permissões `0700`/`0600`.
- Módulos independentes: monitor, power, net, audio, sway e mind. Falha de um módulo
  opcional não derruba o daemon.
- A FlyUI mantém uma conexão persistente e recebe snapshots/eventos; não executa
  `swaymsg`/`pactl` em loop.
- `flyctl` é o cliente de linha de comando para diagnóstico, atalhos e scripts.

### FlyMind (`flycore/src/mind.c`)

- Rede neural local de 3 entradas, 4 neurônios ocultos e 1 saída, treinada online com
  leituras reais de `/proc/stat` e `/proc/pressure/cpu`.
- Prevê a utilização de CPU do próximo intervalo e sugere `performance`,
  `balanced` ou `power-saver`.
- Não usa pesos pré-treinados, não envia dados e não aplica perfil sem opt-in
  (`flyctl mind enable`). Detalhes e limites em [FLYMIND.md](FLYMIND.md).

### FlyOS Base

- `flyos-base`: metapackage com o conjunto de aplicativos.
- `flyos-branding`: logo, wallpaper e Plymouth.
- `flyos-installer`: instalador TUI.
- Overlays de rootfs em `iso/chroot/`: sysctl, zram, locale, autologin, sudoers live.

### Instalador

O `flyos-installer` é um script Bash com `dialog`:

1. lista discos ≥ 8 GiB não montados, excluindo o disco do live;
2. exige digitar `ERASE`;
3. cria GPT: ESP 512 MiB (UEFI) ou `bios_grub` 2 MiB (BIOS) + raiz ext4;
4. copia o rootfs live com `rsync` (ACLs/xattrs);
5. faz bind de `/dev`, `/proc`, `/sys`, `/run` e entra em `chroot`;
6. cria usuário, senha, locale, teclado, fuso, hostname e fstab por UUID;
7. instala GRUB `x86_64-efi` (com entrada removível) ou `i386-pc`;
8. regenera initramfs, habilita serviços e remove o sudoers do live.

O sistema instalado continua usando o mesmo rootfs do live, incluindo o Fly Kernel e o Fallback
Debian.

### ISO

- Rootfs em `work/iso/rootfs` (Debian 12).
- Kernel e initrd copiados para `/live`.
- Rootfs comprimido com `mksquashfs` (ZSTD).
- `grub-mkrescue` gera ISO híbrida com El Torito BIOS + imagem EFI.
- Menu GRUB: Fly Kernel, compatibilidade (`nomodeset`), kernel Debian de recuperação.

### Repositório APT

- `apt-ftparchive` gera `Packages`, `Release` e assinaturas.
- Publicação no branch `gh-pages` via `git push` com token do Actions.
- Chave GPG privada só existe como secret (`FLYOS_GPG_PRIVATE_KEY`), importada em um
  `GNUPGHOME` temporário por execução.

## Fluxo de build

```text
push/tag
   │
   ├── CI: lint + FlyUI + .deb
   │
   ├── Build ISO:
   │     kernel ──► flyos-kernel (artifact)
   │     packages ─► flyos-debs (artifact)
   │     iso ◄──── ambos ──► FlyOS-0.12.0-amd64.iso
   │     tag ─────────────────► GitHub Release
   │
   └── Publish APT (release):
         debs + kernel da release ──► gh-pages (dists/stable)
```

## Decisões de engenharia

| Decisão | Alternativa descartada | Motivo |
|---|---|---|
| Debian 12 | distribuição genérica | previsibilidade, ciclo longo e ausência de snaps e pacotes de terceiros |
| Sway | GNOME/KDE | menor consumo, controle total, Wayland maduro |
| GTK3 | GTK4 | `gtk-layer-shell` estável no bookworm; binário pequeno |
| Systemd | OpenRC | integração com logind, zram-generator, timers e serviços Debian |
| `debootstrap` | LFS | tempo de build e suporte a hardware; ainda construímos a distro do zero |
| ISO híbrida | apenas UEFI | compatibilidade com máquinas antigas e VMs BIOS |
| APT próprio | Flatpak-only | atualizações do sistema, kernel e drivers |

## Segurança

- Root do live bloqueado; usuário `fly` com sudo **sem senha apenas no live**; a conta
  live não tem senha utilizável e o instalador remove a regra e define a senha escolhida.
- Nenhum serviço de rede habilitado por padrão além do NetworkManager e Bluetooth (quando presente).
- `unattended-upgrades` habilitado para correções Debian.
- Repositório APT assinado; `make-apt-repo.sh` recusa publicar sem chave.
- Secure Boot não suportado nesta versão (ver `docs/KERNEL.md`).
- Sem telemetria, analytics ou coleta de dados; o modelo do FlyMind roda localmente.
- Limites e pendências em [SECURITY.md](SECURITY.md).

## Limites conhecidos (0.12)

- Apenas `amd64`.
- Sem criptografia de disco no instalador (LUKS2 planejado, não disponível).
- Sem Secure Boot assinado.
- FlyMind é experimental e desligado por padrão; não há benchmark publicado.
- FlyUI usa Sway como compositor; um compositor 100% próprio é roadmap, não 0.12.
- O instalador não detecta dual boot com Windows para preservar partições; ele usa o disco inteiro.
