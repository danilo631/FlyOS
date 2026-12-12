# Filosofia de design do FlyOS

> “Simples não é o oposto de complexo. Simples é a remoção do desnecessário.”

O FlyOS nasce de uma insatisfação com dois extremos: sistemas de consumo que decidem tudo pelo
usuário e distribuições Linux que exigem configuração para tarefas básicas. Queremos
**coerência visual e de comportamento** sem abrir mão do **controle do usuário**.

## Princípios

### 1. Imediato

Ligar, entrar e trabalhar. Sem assistente de boas-vindas obrigatório, sem propaganda, sem login
em nuvem, sem telemetria. O autologin é o padrão; a senha existe para `sudo`, não para atrapalhar.

### 2. Uma identidade

Um acento (`#0A84FF`), uma fonte (Inter), um raio de canto, um tom de vidro. A barra, o
lançador, o menu de energia e o instalador compartilham a mesma linguagem visual.

### 3. Deixa o sistema sumir

A barra mostra apps, cinco espaços de trabalho, relógio, rede, volume, bateria e energia.
Nada mais. Status só aparece quando existe hardware correspondente (bateria em desktop some).

### 4. Teclado primeiro

`Super` é o modificador principal da sessão:

| Atalho | Ação |
|---|---|
| `Super + Espaço` | lançador |
| `Super + Enter` | terminal |
| `Super + Q` | fechar |
| `Super + 1..5` | workspace |
| `Super + Shift + E` | energia |

### 5. Movimento discreto

Movimento existe para dar continuidade espacial, não para chamar atenção. No FlyUI, o Sway é
direto e sem efeitos supérfluos; a barra atualiza apenas o que mudou.

### 6. Hardware honesto

Sem blur artificial que derruba GPUs fracas. A translucidez da barra é barata; o sistema prefere
60 fps estáveis a efeitos caros. O modo de compatibilidade (`nomodeset`) está a uma tecla de
distância no GRUB.

### 7. Atualizações previsíveis

Base Debian LTS + repositório FlyOS assinado. Sem canais surpresa, sem “feature update” forçado,
sem reinício no meio do trabalho. O usuário decide quando atualizar.

### 8. Nada de camadas desnecessárias

- Shell em C/GTK3, não Electron.
- APT e `dpkg`, não um runtime extra de pacotes.
- Systemd, não um init próprio.
- Debian como base, sem snaps e sem camadas de terceiros.

### 9. Respeito ao usuário

Sem dark patterns, sem anúncios, sem conta obrigatória, sem coleta. O código é aberto e o build
é documentado e executável a partir de containers Debian; reprodutibilidade bit a bit não é
prometida.

### 10. Fim do “quase pronto”

Uma distro não é um tema aplicado a outra distro. FlyOS constrói kernel, interface, instalador,
ISO e repositório no mesmo pipeline. Se uma peça não está pronta, ela aparece no roadmap — não
escondida atrás de um banner.

## O que recusamos

- Snaps e seus loops de montagem.
- Telemetria “anônima” ligada por padrão.
- Temas que quebram a cada atualização.
- Instaladores que apagam o disco sem confirmação explícita.
- Dependência de serviços de terceiros para o sistema funcionar.
- Complexidade apresentada como recurso.

## Direção de arte

| Elemento | Valor |
|---|---|
| Fundo | `#050507` |
| Superfície | `#0F1013` |
| Vidro da barra | `rgba(12,12,14,0.92)` |
| Acento | `#0A84FF` |
| Texto | `#F5F5F7` |
| Secundário | `#8E8E93` |
| Perigo | `#FF453A` |
| Raio pequeno | 8 px |
| Raio médio | 16 px |
| Fonte UI | Inter 10.5–13 |
| Fonte mono | JetBrains Mono |

## Como medimos sucesso

Metas, não resultados publicados. Cada uma precisa de medição reproduzível em hardware definido
antes de virar afirmação:

1. Boot em menos de 15 s em SSD SATA modesto (meta 0.13).
2. Barra abaixo de 25 MB RSS.
3. Instalação completa em menos de 8 minutos em SSD.
4. ISO abaixo de 2 GB.
5. Nenhum crash de sessão em 24 h de uso contínuo.
6. Nenhuma dependência de repositório de outra distribuição no build.
