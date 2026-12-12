# FlyMind — modelo local de carga

O FlyMind é uma camada pequena de aprendizado de máquina que roda dentro do FlyCore. Ele não é
um assistente de texto e não baixa modelos. É uma rede neural de três entradas, quatro neurônios
ocultos e uma saída, treinada **online** com medições reais do próprio computador.

O objetivo é modesto e verificável: prever a utilização de CPU do próximo intervalo e sugerir um
perfil de energia (`performance`, `balanced` ou `power-saver`). Não há promessa de ganho de
bateria ou de desempenho sem uma medição específica.

## Por que existe

O FlyPower já lê bateria e perfil via sysfs e power-profiles-daemon. O FlyMonitor já mede CPU.
O que faltava era uma decisão que olhasse para a tendência em vez de reagir ao passado. O modelo
aprende o padrão da máquina e publica uma sugestão; o usuário decide se quer aplicá-la.

## Entradas

| Entrada | Origem | Normalização |
|---|---|---|
| CPU atual | delta de `/proc/stat` | 0–1 |
| Tendência | diferença para a amostra anterior | 0,5 + diferença, limitada a 0–1 |
| Pressão de CPU | `some avg10` de `/proc/pressure/cpu` | 0–1 |

O alvo do treinamento é a utilização de CPU medida no passo seguinte. A cada segundo o modelo
recebe o par (entradas anteriores, CPU atual), aprende por descida de gradiente e então prevê o
próximo passo com as entradas atuais. Não há dataset externo, rótulo manual ou pesos embutidos.

## Saída

```json
{
  "available": true,
  "model": "mlp-3-4-1",
  "samples": 42,
  "prediction": 0.71,
  "confidence": 0.63,
  "suggested_profile": "performance",
  "applied_profile": "",
  "auto_apply": false
}
```

- `prediction` é a fração de CPU prevista (0–1).
- `confidence` cresce quando o erro médio recente cai; abaixo de 20 amostras fica em 0.
- `suggested_profile` só sai de `balanced` quando a confiança passa de 0,55.
- `auto_apply` é falso por padrão.

## Comandos

```sh
flyctl get mind          # snapshot
flyctl mind status       # idem
flyctl mind enable       # permite aplicar a sugestão automaticamente
flyctl mind disable      # volta ao modo somente sugestão
flyctl mind apply        # aplica a sugestão atual uma vez
flyctl mind reset        # zera pesos e amostras
```

Com `enable`, a aplicação usa histerese simples: exige 20 amostras, confiança ≥ 0,6, mudança de
perfil e um intervalo mínimo de 15 s entre aplicações. O perfil é enviado ao FlyPower, que fala
com o power-profiles-daemon; se o serviço não existir, a aplicação falha e o FlyMind continua
publicando apenas a sugestão.

## Privacidade e segurança

- Lê apenas `/proc/stat` e `/proc/pressure/cpu`.
- Não abre sockets de rede, não envia dados e não usa telemetria.
- Não executa comandos de shell; a única ação é a chamada interna ao módulo de energia.
- O modelo vive na memória do FlyCore e é perdido ao encerrar a sessão. Não há persistência de
  pesos, justamente para não transformar um experimento em estado opaco.

## Limites

- É uma MLP pequena, não um modelo de linguagem. Não responde perguntas nem gera texto.
- A previsão depende de um segundo de histórico; mudanças bruscas de carga não são antecipadas.
- A confiança é uma estimativa baseada no erro médio, não uma probabilidade calibrada.
- O perfil sugerido não considera temperatura, GPU ou latência de disco; esses sinais podem ser
  adicionados depois, com teste e documentação.
- Não há benchmark publicado. Para medir, use um cenário fixo (mesmo hardware, mesma carga) e
  registre consumo, temperatura e latência antes/depois. Sem isso, trate o FlyMind como
  experimental.

## Testes

```sh
make -C flycore test          # inclui build/test_mind
bash flycore/tests/integration.sh
```

`test_mind` verifica inicialização determinística, aprendizado de uma função simples,
normalização de entradas e reset. O teste de integração confirma que o módulo `mind` aparece no
snapshot do daemon. Nenhum teste simula hardware real de bateria.
