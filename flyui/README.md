# FlyUI

O **FlyUI** é o ambiente gráfico do FlyOS. Ele combina:

- **Sway** (wlroots) como compositor Wayland — maduro, leve e sem dependências de GNOME/KDE;
- **flyui-shell**, uma barra superior própria escrita em C/GTK3 sobre `wlr-layer-shell`;
- uma sessão configurada para se comportar como um sistema de consumo: `Super` como tecla de
  comando, gestos de touchpad naturais, janelas com espaçamento, notificações discretas;
- tema escuro com acento azul `#0A84FF`, fonte Inter e vidro fosco na barra.

## Componentes

| Caminho | Função |
|---|---|
| `shell/src/main.c` | barra: apps, workspaces 1–5, relógio, rede, volume, bateria, energia |
| `session/flyui-session` | entrada da sessão: variáveis Wayland + Sway |
| `session/sway/config` | keybindings, input, aparência e autostart |
| `session/flyui-wofi` | lançador com estilo FlyOS |
| `session/flyui-power-menu` | menu de energia (bloquear, suspender, reiniciar, desligar) |
| `theme/gtk-3.0`, `theme/gtk-4.0` | acento e tipografia para apps GTK |
| `theme/flyui-shell.css` | estilo da barra |

## Compilar e testar

```bash
sudo apt install build-essential pkg-config libgtk-3-dev libgtk-layer-shell-dev libjson-c-dev
make -C flyui
FLYUI_CSS=flyui/theme/flyui-shell.css ./flyui/build/flyui-shell
```

A barra só inicia em um compositor com suporte a `wlr-layer-shell` (Sway, Wayfire, labwc,
Hyprland). Em X11 ou GNOME, ela aborta com mensagem clara.

## Atalhos

| Atalho | Ação |
|---|---|
| `Super + Espaço` / `Super + D` | lançador |
| `Super + Enter` | terminal (foot) |
| `Super + Q` | fechar janela |
| `Super + 1..5` | workspace |
| `Super + Shift + E` | menu de energia |
| `Super + Shift + 4` | captura de região |
| `Super + Esc` | bloquear |
| `Super + Setas` | foco |
| `Super + Shift + Setas` | mover janela |

## Filosofia de design

1. **Uma coisa bem feita.** A barra mostra só o essencial; nada de widgets decorativos.
2. **Consistência.** Um acento, uma fonte, um raio de canto, um tom de vidro.
3. **Silêncio.** Sem animações gratuitas, sem popups, sem telemetria.
4. **Teclado primeiro, mouse quando fizer sentido.** `Super` é o modificador principal.
5. **Nada de camadas desnecessárias.** C + GTK3 + wlroots; sem runtime web no shell.
