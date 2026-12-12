# Instalação do FlyOS

## 1. Baixar

Baixe o artifact do workflow **Build ISO** (Actions) ou a ISO anexada a uma release.

```bash
sha256sum -c FlyOS-0.12.0-amd64.iso.sha256
```

## 2. Gravar o pendrive

> O conteúdo do pendrive será apagado.

Linux:

```bash
sudo dd if=FlyOS-0.12.0-amd64.iso of=/dev/sdX bs=4M status=progress oflag=sync
```

Windows: use **Rufus** (modo DD) ou **balenaEtcher**. Não extraia a ISO.

## 3. Iniciar

- UEFI: selecione o pendrive no boot menu; Secure Boot deve estar **desativado** nesta versão.
- BIOS: selecione o USB; a ISO é híbrida.

Menu GRUB:

1. **FlyOS 0.12 Aquila — Fly Kernel** (padrão)
2. **modo de compatibilidade** (`nomodeset`, para GPUs problemáticas)
3. **kernel de recuperação Debian** (se presente)

## 4. Sessão live

- Usuário: `fly`
- Senha: `fly` (usada para `sudo`)
- Autologin no `tty1`; a sessão FlyUI inicia sozinha.

Atalhos: `Super + Enter` terminal · `Super + Espaço` lançador · `Super + Shift + E` energia.

## 5. Instalar

```bash
sudo flyos-installer
```

O instalador:

1. mostra os discos ≥ 8 GiB e não montados (o pendrive do live é excluído);
2. exige digitar `ERASE`;
3. pergunta hostname, usuário, senha, fuso, locale, teclado e autologin;
4. particiona e formata o disco inteiro;
5. copia o sistema, instala o GRUB e configura tudo.

### Layout de partições

UEFI (GPT):

| # | Tamanho | Tipo | Uso |
|---|---|---|---|
| 1 | 512 MiB | EFI System | `/boot/efi` (vfat) |
| 2 | restante | Linux | `/` (ext4) |

BIOS (GPT):

| # | Tamanho | Tipo | Uso |
|---|---|---|---|
| 1 | 2 MiB | BIOS boot | GRUB core |
| 2 | restante | Linux | `/` (ext4) |

Não há partição swap: o FlyOS usa **ZRAM** (zstd, até 8 GiB ou metade da RAM).

## 6. Primeiro boot

- Se o autologin foi escolhido, a sessão abre direto.
- Atualize:

```bash
sudo apt update && sudo apt full-upgrade
```

- Ative o repositório FlyOS (se ainda não estiver):

```bash
sudo install -d -m 0755 /usr/share/keyrings
curl -fsSL https://danilo631.github.io/FlyOS/flyos-archive-keyring.gpg \
  | sudo tee /usr/share/keyrings/flyos-archive-keyring.gpg >/dev/null
echo "deb [signed-by=/usr/share/keyrings/flyos-archive-keyring.gpg] https://danilo631.github.io/FlyOS/ stable main" \
  | sudo tee /etc/apt/sources.list.d/flyos.list
sudo apt update
```

## 7. Pós-instalação

| Tarefa | Comando |
|---|---|
| Wi-Fi | clique no ícone de rede ou `nmtui` |
| Bluetooth | `bluetoothctl` |
| Áudio | `pavucontrol` |
| Energia | `powerprofilesctl set balanced` |
| Timezone | `sudo timedatectl set-timezone America/Sao_Paulo` |
| Teclado | edite `/etc/default/keyboard` e `/etc/flyui/sway/config` |
| Flatpak | `flatpak remote-add --if-not-exists flathub https://flathub.org/repo/flathub.flatpakrepo` |

## 8. Dual boot

O instalador **não** preserva partições de outros sistemas: ele usa o disco inteiro. Para dual
boot, instale o FlyOS em um disco separado ou faça o particionamento manualmente antes e adapte
o instalador (veja `docs/ARCHITECTURE.md`).

## 9. Secure Boot

Desativado nesta versão. Se o firmware exigir Secure Boot, desative-o ou siga o roteiro de
assinatura em `docs/KERNEL.md`.

## 10. Recuperação

- No GRUB, escolha o kernel Debian de recuperação.
- `nomodeset` resolve telas pretas em GPUs antigas.
- Para chroot a partir do live:

```bash
sudo mount /dev/nvme0n1p2 /mnt
sudo mount /dev/nvme0n1p1 /mnt/boot/efi
sudo mount --bind /dev /mnt/dev
sudo mount --bind /proc /mnt/proc
sudo mount --bind /sys /mnt/sys
sudo chroot /mnt
```

## Requisitos

| Item | Mínimo | Recomendado |
|---|---|---|
| CPU | x86-64 dual-core | quad-core |
| RAM | 4 GB | 8 GB+ |
| Disco | 16 GB | 64 GB SSD |
| GPU | qualquer com simpledrm | Intel/AMD recente |
| Firmware | BIOS ou UEFI | UEFI |
