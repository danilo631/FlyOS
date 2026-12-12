# Contribuindo com o FlyOS

Obrigado pelo interesse. O FlyOS é uma distro pequena e opinativa; contribuições que reforcem a
filosofia (simplicidade, desempenho, respeito ao usuário) são bem-vindas.

## Antes de começar

- Leia [docs/DESIGN.md](docs/DESIGN.md) e [docs/ARCHITECTURE.md](docs/ARCHITECTURE.md).
- Verifique issues abertas e o [ROADMAP.md](ROADMAP.md).
- Para mudanças grandes, abra uma issue de proposta primeiro.

## Ambiente

Use Debian 12 ou o container oficial:

```bash
make lint
make debs
make all      # completo (Docker)
```

Nenhuma dependência de repositório de outra distribuição será aceita nos scripts de build. Se precisar de uma ferramenta,
ela deve existir no Debian 12 ou ser compilada no próprio pipeline.

## Padrões

### Shell

- `#!/usr/bin/env bash` e `set -euo pipefail`.
- `shellcheck -S error` deve passar.
- Funções e variáveis em inglês; mensagens de interface em português.
- Caminhos sempre entre aspas.
- Nada de `curl | sh` em scripts de build.

### C

- C11, sem extensões específicas de compilador além das do GCC/Clang do Debian.
- Avisos novos devem ser resolvidos, não silenciados.
- Sem alocação dinâmica desnecessária; a barra deve ficar abaixo de 25 MB RSS.
- `flyui-shell` precisa continuar funcionando sem `pavucontrol`, `pactl` ou bateria (degradação
  graciosa).

### Kernel

- Um patch por assunto, com `Signed-off-by`.
- Descreva o impacto em latência, energia e hardware.
- Build de CI precisa passar antes do merge.

### Empacotamento

- Versão em `0.12.0-1` (projeto-revisão).
- Dependências explícitas e mínimas.
- Nada de arquivos binários gerados no repositório (logos são SVG; PNG é gerado no build).

## Commits

Formato:

```text
tipo(escopo): resumo no imperativo

Corpo opcional explicando o porquê.
```

Tipos: `feat`, `fix`, `perf`, `docs`, `build`, `ci`, `refactor`, `test`, `chore`.

Exemplos:

```text
feat(flyui): adiciona indicador de bateria
fix(installer): corrige detecção de NVMe
ci(iso): cache do tarball do kernel
```

## Pull requests

- Um assunto por PR.
- Inclua evidências: log do CI, screenshot da barra, saída do QEMU.
- Atualize a documentação afetada.
- Não inclua credenciais, chaves GPG privadas ou tokens.

## Licença

Ao contribuir, você concorda em licenciar sua contribuição sob GPL-3.0-or-later para o projeto.
Código derivado do Linux permanece GPL-2.0-only.
