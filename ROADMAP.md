# Roadmap

## 0.12 — Aquila (atual)

- [x] Base Debian 12, sem Ubuntu
- [x] Fly Kernel 6.12 LTS com config própria
- [x] FlyUI: shell C/GTK3 + Sway + tema
- [x] Instalador TUI UEFI/BIOS
- [x] ISO híbrida live + instalação
- [x] Repositório APT assinado no GitHub Pages
- [x] CI/CD completo em Debian 12
- [x] Autologin, ZRAM, Plymouth, firmware amplo

## 0.13 — Beija-flor

- [ ] Instalador gráfico (GTK4) com o mesmo backend do TUI
- [ ] Criptografia LUKS2 opcional no instalador
- [ ] Dual boot com preservação de partições
- [ ] Atualizações atômicas opcionais (snapper/grub-btrfs)
- [ ] FlyUI Settings (rede, áudio, aparência, atalhos)
- [ ] Ícone de bandeja/StatusNotifier na barra
- [ ] Boot < 15 s em SSD SATA
- [ ] `flyos-doctor` para diagnóstico de hardware

## 0.14 — Condor

- [ ] Secure Boot assinado (MOK + sbsign)
- [ ] `arm64` (Pinebook, Raspberry Pi 5, Asahi)
- [ ] Compositivo próprio baseado em wlroots (substituir Sway)
- [ ] Efeitos de blur/vidro com fallback automático
- [ ] Loja de aplicativos Flatpak com curadoria
- [ ] Perfis de energia por aplicativo

## 1.0 — Albatross

- [ ] Reprodutibilidade bit-a-bit documentada
- [ ] Atualizações delta e rollback automático
- [ ] Suporte empresarial/LTS de 5 anos
- [ ] Documentação de acessibilidade completa
- [ ] Traduções: pt-BR, en, es, fr, de

## Fora de escopo (por princípio)

- Telemetria.
- Anúncios ou apps pré-instalados por contrato.
- Snap.
- Conta online obrigatória.
- Bloqueio de instalação de software pelo usuário.
