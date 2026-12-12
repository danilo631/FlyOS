# FlyCore

O FlyCore é o daemon de sessão do FlyOS. Ele concentra o estado que a barra,
os atalhos e os menus precisam consultar — bateria, rede, áudio, monitor e
workspaces do Sway — em um único processo em C, com uma conexão Unix Domain
Socket e um protocolo JSON pequeno e versionado.

O objetivo não é criar um barramento genérico. É evitar que cada componente da
sessão execute `swaymsg`, `pactl`, `nmcli` ou leituras repetidas de `/proc` em
loops independentes. A FlyUI mantém uma conexão persistente e recebe apenas o
que mudou.

## Componentes

| Arquivo | Responsabilidade |
|---|---|
| `src/main.c` | inicialização, opções, sinais e ciclo de vida |
| `src/server.c` | socket Unix, clientes, respostas e eventos |
| `src/bus.c` | registro de módulos e publicação de snapshots |
| `src/module_monitor.c` | CPU, memória, disco, carga, processos e temperatura |
| `src/module_power.c` | bateria via sysfs e perfis via power-profiles-daemon |
| `src/module_net.c` | interfaces, endereços, rota padrão e conectividade |
| `src/module_audio.c` | volume e mudo pelo protocolo PulseAudio |
| `src/module_sway.c` | IPC i3/Sway persistente, eventos e comandos |
| `src/mind.c` | rede neural local (MLP 3-4-1, treino online) |
| `src/module_mind.c` | previsão de carga e sugestão de perfil |
| `src/flyctl.c` | cliente de linha de comando |

Módulos são opcionais por contrato: se o áudio, o Sway ou o
power-profiles-daemon não estiverem disponíveis, o daemon continua e publica
`"available": false` no módulo afetado.

## Protocolo v1

Socket padrão: `$XDG_RUNTIME_DIR/flycore.sock`.

Precedência: `--socket CAMINHO` > `FLYCORE_SOCKET` > `XDG_RUNTIME_DIR` > `/tmp`.

Cada mensagem é um objeto JSON em uma linha, com no máximo 64 KiB. O servidor
aceita apenas conexões do mesmo UID (ou root), verificado com `SO_PEERCRED`.
O socket é criado com permissão `0600` dentro de um diretório `0700`.

Requisição:

```json
{"v":1,"id":1,"cmd":"ping"}
{"v":1,"id":2,"cmd":"get","target":"state"}
{"v":1,"id":3,"cmd":"get","target":"audio"}
{"v":1,"id":4,"cmd":"subscribe","events":["monitor","power","net","audio","sway","mind"]}
{"v":1,"id":5,"cmd":"audio","action":"toggle-mute"}
{"v":1,"id":6,"cmd":"audio","action":"set-volume","arg":45}
{"v":1,"id":7,"cmd":"power","action":"set-profile","arg":"performance"}
{"v":1,"id":8,"cmd":"sway","action":"workspace","arg":2}
{"v":1,"id":9,"cmd":"mind","action":"enable"}
```

Resposta:

```json
{"v":1,"id":1,"ok":true,"data":{"pong":true,"version":1,"pid":1234}}
{"v":1,"id":9,"ok":false,"error":"módulo desconhecido"}
```

Evento:

```json
{"v":1,"event":"power","data":{"available":true,"battery":true,"percent":82}}
```

Após `subscribe`, o servidor envia um snapshot de cada módulo assinado e depois
eventos apenas quando o estado muda. O campo `v` é tolerado ausente para
clientes antigos; versões diferentes de 1 são recusadas.

## Comandos

```sh
flyctl status
flyctl ping
flyctl get monitor
flyctl watch monitor power net audio sway mind
flyctl sway workspace 2
flyctl sway next
flyctl audio mute
flyctl audio up
flyctl audio volume 40
flyctl power profile balanced
flyctl mind status
flyctl mind enable
```

`flyctl watch` imprime os snapshots iniciais e os eventos até ser interrompido.
`flyctl mind` é experimental e vem desligado; veja [../docs/FLYMIND.md](../docs/FLYMIND.md).

## Build e testes

Dependências Debian 12:

```sh
sudo apt install build-essential pkg-config \
  libglib2.0-dev libjson-c-dev libpulse-dev
make -C flycore
make -C flycore test
sudo bash flycore/tests/integration.sh
```

O teste de integração sobe o daemon com um socket temporário, verifica `ping`,
o snapshot dos seis módulos, recusa de segunda instância e remoção do socket no
encerramento. Ele não precisa de sessão gráfica: módulos sem hardware ou
serviços respondem com estado indisponível.

## Limites conhecidos

- FlyNet é somente leitura. Configurar Wi-Fi ou endereços continua sendo feito
  pelo NetworkManager (`nmtui`, `nm-connection-editor`).
- FlyPower usa `net.hadess.PowerProfiles`; sem o daemon, o perfil é apenas lido
  do firmware e não pode ser alterado.
- FlyAudio depende de PipeWire expondo o servidor PulseAudio.
- FlySway depende do socket IPC do Sway em `$SWAYSOCK` ou em
  `$XDG_RUNTIME_DIR/sway-ipc.<uid>.*.sock`.
- FlyMind é uma MLP pequena e experimental. A sugestão de perfil não considera
  temperatura ou GPU e só é aplicada com `flyctl mind enable`. Não há benchmark
  publicado; não trate a sugestão como ganho garantido de bateria.
- O protocolo é local e não deve ser exposto na rede. Não há autenticação além
  do UID do par, porque o socket já vive no diretório privado da sessão.
