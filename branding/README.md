# Identidade visual do FlyOS

- `logo.svg` — marca principal (squircle escuro + asa azul).
- `logo-mark.svg` — marca sem fundo, para ícones e splash.
- `wallpaper.svg` — wallpaper 16:9 em gradiente escuro com fitas de luz.
- `plymouth/` — tema de boot.

Os PNGs são gerados no build com `rsvg-convert` (pacote `librsvg2-bin`), sem arquivos binários
versionados. Resoluções:

| Arquivo | Uso | Tamanho |
|---|---|---|
| `flyos-wallpaper.png` | desktop | 3840×2160 |
| `flyos-logo.png` | Plymouth / about | 512×512 |
| `logo.png` (Plymouth) | splash | 320×320 |

Cores:

| Token | Hex |
|---|---|
| Acento | `#0A84FF` |
| Fundo | `#050507` |
| Superfície | `#0F1013` |
| Texto | `#F5F5F7` |
| Secundário | `#8E8E93` |
| Perigo | `#FF453A` |

A fonte oficial da interface é **Inter**; a monoespaçada é **JetBrains Mono**.
