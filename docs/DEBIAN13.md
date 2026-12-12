# Avaliação do Debian 13 (Trixie)

Status: **avaliação, sem migração**. O FlyOS 0.12 continua baseado em Debian 12
(Bookworm). Nenhum build Trixie foi publicado como estável.

## Por que avaliar

O Debian 13 "Trixie" foi lançado em 9 de agosto de 2025. Ele traz kernel 6.12,
toolchain mais nova, Sway/wlroots atualizados e mudanças de comportamento que
afetam um sistema live com Sway, PipeWire, GRUB e instalador próprio. Migrar sem
um probe controlado trocaria uma base conhecida por outra não testada.

## O que muda para o FlyOS

| Área | Bookworm (atual) | Trixie | Impacto |
|---|---|---|---|
| Kernel padrão | 6.1 | 6.12 | o Fly Kernel 6.12.121 já segue essa linha; validar módulos e firmware |
| `/tmp` | diretório no disco | tmpfs | live e instalador precisam caber na RAM; revisar `rsync` e logs |
| `sysctl.conf` | lido | não é mais lido | o FlyOS já usa `/etc/sysctl.d/99-flyos.conf`; manter assim |
| Criptografia | `cryptsetup` clássico | exige `systemd-cryptsetup` para alguns casos | relevante quando LUKS2 for implementado |
| WirePlumber | configuração antiga | novo sistema de configuração | revisar perfis de áudio e o FlyAudio |
| Sway/wlroots | Sway 1.7 | versão mais nova | validar `wlr-layer-shell`, IPC i3 e atalhos |
| `tzdata` | pacote único | `tzdata-legacy` separado | conferir fusos e instalador |
| Rede | nomes de interface estáveis | nomes podem mudar | não hardcodar `wlan0`/`eth0`; o FlyNet já usa o nome real |
| `ping` | setuid | sem privilégio elevado | não depende dele |
| usrmerge | transição | consolidado | revisar caminhos absolutos e empacotamento |

Essas mudanças vêm das notas de lançamento do Debian 13. A versão exata de cada
pacote deve ser registrada pelo probe, não presumida.

## Critérios para migrar

A troca de `FLYOS_SUITE` só acontece quando todos os itens abaixo passarem:

1. `make -C flycore` e os testes unitários/integração em container `debian:trixie`.
2. `make -C flyui` e abertura da barra em Sway Trixie, com `wlr-layer-shell`.
3. Build dos `.deb` com `dpkg-deb`, instalação em rootfs Trixie e `dpkg -V`.
4. ISO live com kernel FlyOS, boot UEFI e BIOS em VM, áudio, rede e suspensão.
5. Instalador completo em disco virtio, incluindo GRUB e primeiro boot.
6. FlyCore: socket, SO_PEERCRED, eventos de Sway, áudio, energia e rede.
7. Repositório APT Trixie separado, assinado, sem misturar com Bookworm.
8. Teste de atualização Bookworm → Trixie documentado e reversível.
9. Nenhum pacote ou caminho exclusivo de Bookworm quebra o build.
10. Relatório de diferenças de versões e riscos revisado.

## Plano de probe

```sh
# Em um container descartável debian:trixie
apt-get update
apt-get install -y build-essential pkg-config \
  libglib2.0-dev libjson-c-dev libpulse-dev \
  libgtk-3-dev libgtk-layer-shell-dev
make -C flycore clean all test
make -C flyui clean all
dpkg-query -W libc6 libglib2.0-0 libgtk-3-0 libjson-c5 libpulse0 sway
```

O resultado deve ser anexado a uma issue de avaliação. O probe não publica
artefatos e não altera a base padrão.

## Riscos conhecidos

- Sway mais novo pode mudar detalhes de IPC ou de layer shell; os testes cobrem
  o protocolo, não todas as versões.
- PipeWire/WirePlumber com configuração nova pode exigir ajuste no perfil de
  áudio; o FlyAudio fala PulseAudio, mas o servidor precisa expor o protocolo.
- O instalador copia o sistema live; diferenças de initramfs e GRUB no Trixie
  precisam de teste em VM, não apenas de build.
- O repositório APT do FlyOS é `bookworm`/`stable`; misturar suítes pode instalar
  dependências incompatíveis. Uma suíte Trixie terá repositório e chave
  separados.
- Não há suporte oficial a atualização in-place no FlyOS 0.12. O caminho seguro
  continua sendo reinstalação com backup.

## Decisão atual

Manter Bookworm como base padrão e o kernel 6.12.121. Trixie permanece uma
avaliação até o probe e os testes de VM serem concluídos. A data e o commit do
probe devem ser registrados no relatório da release.
