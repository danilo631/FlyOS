# Fly Kernel

O **Fly Kernel** é o kernel do FlyOS: Linux 6.12 LTS com uma configuração orientada a resposta
imediata, baixo consumo e compatibilidade ampla com laptops e desktops.

## O que muda em relação a um kernel genérico

| Área | Decisão | Motivo |
|---|---|---|
| Preempção | `PREEMPT_DYNAMIC` + padrão `PREEMPT` (`preempt=full` na cmdline) | latência baixa em janelas, áudio e entrada |
| Tick | `HZ=1000`, `NO_HZ_IDLE` | resposta uniforme sem desperdiçar energia ociosa |
| I/O | `BFQ` como scheduler padrão, `mq-deadline` disponível | desktop responsivo sob carga de disco |
| Rede | `BBR` + `fq` | throughput alto e bufferbloat baixo |
| Memória | ZRAM/ZSTD, MGLRU, PSI, THP `madvise` | multitarefa fluida em 8 GB ou menos |
| Energia | `schedutil`, Intel P-State, AMD P-State, `power-profiles-daemon` | bateria e silêncio |
| Armazenamento | ext4, btrfs, f2fs, NTFS3, exFAT, NVMe, AHCI, virtio | cobre desktops, laptops e VMs |
| Vídeo | i915, Xe, amdgpu, nouveau, simpledrm | boot gráfico amplo |
| Firmware | carregamento externo (`firmware-linux` no rootfs) | sem firmware embutido no kernel |

A base de configuração é o `linux-config-6.1` do **Debian 12**, aplicada ao Linux 6.12 e
sobreposta pelo fragmento `config/flyos.fragment`. Isso preserva a cobertura de hardware
Debian sem importar configuração de outras distribuições.

## Build

```bash
./kernel/build.sh
```

Variáveis úteis:

| Variável | Padrão | Descrição |
|---|---|---|
| `FLY_KERNEL_VERSION` | `6.12.121` | versão exata (tarball `linux-<versão>.tar.xz`) |
| `FLY_KERNEL_SHA256` | hash publicado do 6.12.121 | checksum obrigatório do tarball |
| `FLY_KERNEL_TARBALL` | baixado do kernel.org | use um tarball local para build offline |
| `WORK` | `work/kernel` | diretório de compilação |
| `DIST` | `dist/kernel` | destino dos `.deb` |
| `JOBS` | `nproc` | paralelismo |
| `FLY_BORE` | `0` | aplica o patch BORE local (experimental) |
| `FLY_BORE_PATCH` | vazio | caminho obrigatório quando `FLY_BORE=1` |

Saída esperada:

```text
dist/kernel/linux-image-6.12.121-flyos_0.12.0-1_amd64.deb
dist/kernel/linux-headers-6.12.121-flyos_0.12.0-1_amd64.deb
dist/kernel/SHA256SUMS
```

## Instalação manual

```bash
sudo apt install ./dist/kernel/linux-image-*.deb ./dist/kernel/linux-headers-*.deb
sudo update-initramfs -u -k all
sudo update-grub
```

## Assinatura e Secure Boot

O kernel **não é assinado** para Secure Boot nesta versão. Para usar FlyOS com Secure Boot,
é necessário registrar uma chave MOK e assinar `vmlinuz` e os módulos com `sbsign`. O roteiro
está em [docs/KERNEL.md](../docs/KERNEL.md#secure-boot).

## Patches

`patches/` existe para customizações futuras. O build aplica, em ordem, todo `*.patch`
presente no diretório quando `FLY_KERNEL_PATCHES=1` (padrão), com verificação de
idempotência: um patch já aplicado é reconhecido em vez de reaplicado. Nenhum patch é
obrigatório.
