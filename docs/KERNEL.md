# Fly Kernel

## Base

- Linux **6.12.121** (kernel.org), versão fixada no script.
- SHA-256 do tarball: `7b2d2012e6ec4014dd5c4762100e110bc48ee03852ca687afde8a21e85d62608`.
- Configuração base: `linux-config-6.1` do Debian 12 (ampla cobertura de hardware).
- Fragmento: `kernel/config/flyos.fragment`.
- Patches opcionais: `kernel/patches/*.patch`, aplicados uma única vez por árvore.
- Toolchain e dependências vêm apenas dos repositórios Debian do container de build.

## Por que 6.12

- LTS com suporte até 2026+.
- Melhorias de scheduler, amdgpu, Intel Xe, Wi-Fi 6/7 e NTFS3.
- Boa compatibilidade com o userspace do Debian 12.

## Ajustes principais

| Config | Valor | Efeito |
|---|---|---|
| `CONFIG_PREEMPT_DYNAMIC` | y | permite `preempt=full` na cmdline |
| `CONFIG_HZ` | 1000 | resposta uniforme de input/áudio |
| `CONFIG_LRU_GEN` | y | MGLRU para multitarefa |
| `CONFIG_ZRAM` | m | swap comprimido via systemd-zram-generator |
| `CONFIG_DEFAULT_BFQ` | y | desktop responsivo sob I/O |
| `CONFIG_TCP_CONG_BBR` | y | rede de baixa latência |
| `CONFIG_DEBUG_INFO` | n | binários e build menores |
| `CONFIG_MODULE_SIG` | n | sem assinatura de módulos (ver Secure Boot) |

## Build detalhado

```bash
FLY_KERNEL_VERSION=6.12.121 ./kernel/build.sh
```

O script:

1. baixa/copia o tarball para `work/kernel`;
2. confere o SHA-256 fixado; qualquer divergência aborta o build;
3. extrai;
4. baixa `linux-config-6.1`, extrai `config.amd64_none_amd64.xz` e usa como `.config`;
5. aplica patches do repositório com verificação de idempotência e um selo
   `.flyos-patches.sha256` na árvore;
6. mescla o fragmento com `merge_config.sh`;
7. limpa chaves de confiança e desativa BTF/DEBUG_INFO;
8. `make olddefconfig`;
9. `make -j$(nproc) bindeb-pkg`, com `ccache` quando disponível;
10. copia apenas `linux-image-*`, `linux-headers-*` e `linux-libc-dev_*` para
    `dist/kernel`.

Saída:

```text
linux-image-6.12.121-flyos_0.12.0-1_amd64.deb
linux-headers-6.12.121-flyos_0.12.0-1_amd64.deb
linux-libc-dev_0.12.0-1_amd64.deb (quando gerado)
SHA256SUMS
```

## Instalar no FlyOS

```bash
sudo apt install ./linux-image-*.deb ./linux-headers-*.deb
sudo update-initramfs -u -k all
sudo update-grub
```

O instalador já integra o kernel ao sistema instalado; os `.deb` servem para atualizações.

## BORE (opcional)

```bash
FLY_BORE=1 FLY_BORE_PATCH=/caminho/bore-6.12.patch ./kernel/build.sh
```

O patch não é baixado automaticamente. Informe um arquivo local e revise-o
antes: um patch de scheduler altera o comportamento de todo o sistema. A opção é
experimental; valide boot, suspensão, áudio e estabilidade antes de publicar.

## Secure Boot

O FlyOS 0.12 não assina o kernel. Para habilitar:

1. Gere chaves:

```bash
openssl req -new -x509 -newkey rsa:2048 -nodes -days 3650 \
  -subj "/CN=FlyOS Secure Boot/" -keyout MOK.key -out MOK.crt
openssl x509 -outform DER -in MOK.crt -out MOK.cer
```

2. Assine kernel e módulos com `sbsign`/`sign-file` (pacote `sbsigntool`).
3. Registre a chave:

```bash
sudo mokutil --import MOK.cer
```

4. Reinicie, escolha **Enroll MOK** no menu do firmware e confirme.
5. Instale os módulos assinados e rode `update-initramfs`.

Sem esse processo, mantenha Secure Boot desativado.

## Diagnóstico

```bash
uname -r                          # deve terminar em -flyos
cat /proc/cmdline                 # confira preempt=full
dmesg | grep -iE 'firmware|error|fail'
zramctl                           # zram ativo?
cat /sys/block/zram0/comp_algorithm
sysctl net.ipv4.tcp_congestion_control
```

## Atualizações

O kernel é versionado junto com o FlyOS (0.12.x). Atualizações de segurança do kernel devem ser
publicadas no repositório APT como `linux-image-6.12.121-flyos`; o GRUB mantém entradas antigas
para rollback. Para trocar de versão, altere `KVER` e `KVER_SHA256` em `kernel/build.sh` e valide
o build completo; não aceite um hash diferente do publicado pelo kernel.org.
