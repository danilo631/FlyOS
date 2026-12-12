# Benchmarks reproduzíveis

O FlyOS não publica números de desempenho sem um cenário e um hardware
identificados. Este documento define como medir o FlyCore e o que **não** pode
ser concluído a partir de uma única execução.

## O que é medido

`scripts/bench.sh` mede, em um socket temporário:

1. tempo entre iniciar `flycore` e o primeiro `flyctl ping` bem-sucedido;
2. RSS do daemon depois de 1 s;
3. latência média de 50 `flyctl ping` (inclui criação de processo e socket);
4. latência de um `flyctl status` completo.

Não mede boot, ISO, instalação, consumo de bateria ou FPS da barra. Esses
cenários exigem VM ou hardware dedicado e ainda não têm script automatizado.

## Como rodar

```sh
make -C flycore clean all
./scripts/bench.sh 5
```

Requisitos: Debian 12, GNU `date`, `ps` e `awk`. Não precisa de sessão gráfica.
O script imprime ambiente, execuções e uma nota de escopo.

## Como registrar

Anexe ao relatório ou à issue:

- commit (`git rev-parse HEAD`);
- versão de `VERSION` e do kernel (`uname -r`);
- modelo de CPU, memória e tipo de disco;
- saída completa do script, com pelo menos 5 execuções;
- se possível, governor de CPU, perfil de energia e carga do sistema.

## Interpretação

- Compare apenas o mesmo hardware, o mesmo build e o mesmo estado de energia.
- Use a mediana, não o melhor resultado.
- Variação alta entre execuções é um resultado: investigue antes de concluir.
- Não transforme uma medição do FlyCore em afirmação sobre o sistema inteiro.
- O FlyMind não tem benchmark publicado. Medir seu efeito exige uma carga fixa,
  comparação com `auto_apply` ligado e desligado, e registro de consumo e
  temperatura. Sem esse desenho, trate-o como experimental.
