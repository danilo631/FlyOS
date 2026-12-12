# Patches do Fly Kernel

Coloque arquivos `*.patch` neste diretório. O script `kernel/build.sh` aplica todos em ordem
alfabética quando `FLY_KERNEL_PATCHES=1` (padrão), usando `git apply --3way` dentro da árvore
do kernel.

Nenhum patch é necessário para o build padrão. Patches experimentais (por exemplo, BORE) devem
ser ativados por variável de ambiente e nunca commitados como obrigatórios sem validação em CI.

Formato recomendado de nome:

```text
0001-sched-minimal-latency.patch
0002-drivers-add-my-laptop-quirk.patch
```

Regras:

- Um patch por assunto, com `Signed-off-by`.
- Deve aplicar sobre o tarball `linux-6.12` sem conflitos.
- Se um patch falhar, o build falha de propósito — nada de `|| true`.
