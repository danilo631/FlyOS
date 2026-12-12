# Repositório APT do FlyOS

O FlyOS distribui atualizações por um repositório APT próprio, gerado no GitHub Actions e
hospedado no GitHub Pages. Não há dependência de Launchpad ou PPA.

## URL

```text
https://danilo631.github.io/FlyOS/
```

Suites: `stable` · Components: `main` · Arquitetura: `amd64`.

## Cliente

```bash
sudo install -d -m 0755 /usr/share/keyrings
curl -fsSL https://danilo631.github.io/FlyOS/flyos-archive-keyring.gpg \
  | sudo tee /usr/share/keyrings/flyos-archive-keyring.gpg >/dev/null

cat <<'EOF' | sudo tee /etc/apt/sources.list.d/flyos.list
deb [signed-by=/usr/share/keyrings/flyos-archive-keyring.gpg] https://danilo631.github.io/FlyOS/ stable main
EOF

sudo apt update
sudo apt install flycore flyui-session flyos-base
```

Formato `.sources` (apt ≥ 2.4):

```text
Types: deb
URIs: https://danilo631.github.io/FlyOS/
Suites: stable
Components: main
Signed-By: /usr/share/keyrings/flyos-archive-keyring.gpg
```

## Pacotes publicados

| Pacote | Conteúdo |
|---|---|
| `flycore` | daemon de sessão, `flyctl`, unit systemd de usuário |
| `flyui-shell` | binário C da barra |
| `flyui-session` | sessão Sway, config, tema, wofi |
| `flyos-branding` | logo, wallpaper, Plymouth |
| `flyos-installer` | instalador |
| `flyos-base` | metapackage de aplicativos |
| `linux-image-*-flyos` | Fly Kernel (quando anexado à release) |
| `linux-headers-*-flyos` | headers do kernel |

## Pipeline de publicação

```text
release published (ou workflow_dispatch)
        │
        ├── build-debs.sh            → dist/debs
        ├── fetch-release-debs.sh    → dist/release-debs (kernel)
        ├── make-apt-repo.sh         → dist/apt (Packages, Release, InRelease)
        └── publish-apt.sh           → branch gh-pages
```

O workflow `Publish APT` roda em `debian:bookworm`, portanto os `.deb` são gerados com a mesma
base do sistema.

## Assinatura GPG

1. Gere a chave fora do CI:

```bash
gpg --full-generate-key
KEYID=$(gpg --list-secret-keys --with-colons | awk -F: '/^sec:/{print $5;exit}')
gpg --armor --export-secret-keys "$KEYID" > flyos-private.asc
gpg --armor --export "$KEYID" > apt/flyos-archive-keyring.asc
gpg --export "$KEYID" > apt/flyos-archive-keyring.gpg
```

2. Grave os secrets:

```bash
gh secret set FLYOS_GPG_PRIVATE_KEY < flyos-private.asc
gh secret set FLYOS_GPG_KEY_ID --body "$KEYID"
rm flyos-private.asc
```

3. Rode **Publish APT**. O workflow importa a chave em um `GNUPGHOME` temporário e assina
   `Release` → `InRelease` + `Release.gpg`.

Sem o secret, o workflow falha em vez de publicar um repositório sem assinatura.
`make-apt-repo.sh` também recusa gerar metadados sem `FLYOS_GPG_PRIVATE_KEY`.
Não use `[trusted=yes]`: ele desliga a verificação de assinatura.

## GitHub Pages

O script tenta configurar Pages automaticamente via API. Se falhar:

**Settings → Pages → Source: Deploy from a branch → `gh-pages` → `/ (root)`**.

Depois do primeiro publish, verifique:

```bash
curl -fsSL https://danilo631.github.io/FlyOS/dists/stable/Release | head
```

## Estrutura do repositório

```text
gh-pages/
├── dists/stable/
│   ├── Release
│   ├── InRelease
│   ├── Release.gpg
│   └── main/binary-amd64/Packages(.gz)
├── pool/main/*.deb
├── flyos-archive-keyring.gpg
├── flyos-archive-keyring.asc
├── .nojekyll
└── index.html
```

## Versionamento

- Versão do projeto em `VERSION` (`0.12.0`).
- Pacotes usam `0.12.0-1` (`KDEB_VERSION`).
- Um rebuild sem mudança de versão substitui o `.deb` no pool; para mudanças de conteúdo,
  incremente a versão (`0.12.0-2`), pois o APT compara versões, não hashes.

## Rollback

O APT mantém apenas a versão atual no pool. Para rollback de kernel, mantenha os `.deb` antigos
nas releases do GitHub e instale manualmente:

```bash
sudo apt install ./linux-image-6.12.121-flyos_0.12.0-1_amd64.deb
```
