# Fly Kernel

## Base

- Linux **6.12 LTS** (kernel.org).
- Configuração base: `linux-config-6.1` do Debian 12 (ampla cobertura de hardware).
- Fragmento: `kernel/config/flyos.fragment`.
- Patches opcionais: `kernel/patches/*.patch`.

Nada do Ubuntu é usado — nem config, nem patches, nem toolchain.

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
FLY_KERNEL_VERSION=6.12 ./kernel/build.sh
```

O script:

1. baixa/copia o tarball para `work/kernel`;
2. extrai;
3. baixa `linux-config-6.1`, extrai `config.amd64_none_amd64.xz` e usa como `.config`;
4. aplica patches do repositório (`git apply --3way`);
5. mescla o fragmento com `merge_config.sh`;
6. limpa chaves Debian/Ubuntu e desativa BTF/DEBUG_INFO;
7. `make olddefconfig`;
8. `make -j$(nproc) bindeb-pkg`;
9. copia os `.deb` para `dist/kernel`.

Saída:

```text
linux-image-6.12.0-flyos_0.12.0-1_amd64.deb
linux-headers-6.12.0-flyos_0.12.0-1_amd64.deb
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
FLY_BORE=1 ./kernel/build.sh
```

O script procura um patch correspondente à versão em
`github.com/firelzrd/bore-scheduler`. É experimental: valide boot, suspensão e estabilidade antes
de publicar.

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

O kernel é versionado junto com o FlyOS (0.12.x). Atualizações de segurança do kernel podem ser
publicadas no repositório APT como `linux-image-6.12.x-flyos`; o GRUB mantém entradas antigas
para rollback.
