# APT do FlyOS

O FlyOS mantém um repositório APT próprio, **hospedado no GitHub Pages**, com:

- `flycore`, `flyui-shell`, `flyui-session`, `flyos-branding`, `flyos-installer`, `flyos-base`;
- pacotes do Fly Kernel (`linux-image-*`, `linux-headers-*`) publicados nas releases;
- assinatura GPG obrigatória no repositório publicado;
- metadados gerados com `apt-ftparchive`.

## Estrutura publicada

```text
/                         (branch gh-pages)
├── dists/stable/Release
├── dists/stable/InRelease          (se assinado)
├── dists/stable/Release.gpg        (se assinado)
├── dists/stable/main/binary-amd64/Packages(.gz)
├── pool/main/*.deb
├── flyos-archive-keyring.gpg
└── index.html
```

## Habilitar no FlyOS

```bash
sudo install -d -m 0755 /usr/share/keyrings
curl -fsSL https://danilo631.github.io/FlyOS/flyos-archive-keyring.gpg \
  | sudo tee /usr/share/keyrings/flyos-archive-keyring.gpg >/dev/null
sudo cp /usr/share/doc/flyos-base/flyos.list /etc/apt/sources.list.d/ 2>/dev/null || true
echo "deb [signed-by=/usr/share/keyrings/flyos-archive-keyring.gpg] https://danilo631.github.io/FlyOS/ stable main" \
  | sudo tee /etc/apt/sources.list.d/flyos.list
sudo apt update
sudo apt install flyui-session flyos-base
```

## Criar a chave de assinatura

```bash
gpg --full-generate-key            # RSA 4096, uso de assinatura, sem expiração (ou 2 anos)
gpg --armor --export-secret-keys KEYID > flyos-private.asc
gpg --armor --export KEYID > flyos-archive-keyring.asc
gpg --export KEYID > flyos-archive-keyring.gpg

gh secret set FLYOS_GPG_PRIVATE_KEY < flyos-private.asc
gh secret set FLYOS_GPG_KEY_ID --body "KEYID"
```

A chave pública gerada deve ser copiada para `apt/flyos-archive-keyring.gpg` no repositório.
O workflow `Publish APT` importa a chave privada apenas durante o build e assina `Release`.

> Trocar a chave quebra clientes antigos: publique a nova chave com outro nome e atualize
> `Signed-By` antes de revogar a antiga.

## Publicar manualmente

```bash
./packages/build-debs.sh
./scripts/make-apt-repo.sh dist/apt dist/debs
GH_TOKEN=... GITHUB_REPOSITORY=danilo631/FlyOS ./scripts/publish-apt.sh dist/apt
```

Ou dispare **Actions → Publish APT**.

## GitHub Pages

O workflow tenta configurar Pages para o branch `gh-pages` automaticamente. Se a API recusar,
faça uma vez em **Settings → Pages → Source: Deploy from a branch → gh-pages / (root)**.

## Verificação de assinatura

O script `make-apt-repo.sh` recusa publicar sem chave GPG e sem
`FLYOS_GPG_PRIVATE_KEY`. O cliente deve apontar `signed-by` para o chaveiro
instalado em `/usr/share/keyrings/flyos-archive-keyring.gpg`. Não use
`trusted=yes`: ele desliga a verificação e permite que qualquer resposta de
rede altere pacotes instalados como root.
