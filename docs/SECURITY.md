# Segurança do FlyOS

Este documento descreve o que o FlyOS 0.12 faz, o que **não** faz e quais
limites são intencionais. Segurança aqui significa reduzir superfície de erro e
de privilégio, não prometer isolamento absoluto.

## Comunique uma falha

Abra um **Security Advisory** privado no GitHub do projeto ou uma issue marcada
como segurança, sem incluir dados pessoais, senhas ou chaves. Não há endereço de
e-mail dedicado nesta versão.

## Repositório APT

- O repositório publicado é assinado com GPG. `make-apt-repo.sh` recusa gerar
  metadados sem `FLYOS_GPG_PRIVATE_KEY` e sem `gpg`.
- O cliente usa `signed-by=/usr/share/keyrings/flyos-archive-keyring.gpg`.
- `trusted=yes` não é suportado nem documentado como alternativa. Ele desliga a
  verificação e permite que uma resposta de rede altere pacotes instalados como
  root.
- A chave privada fica apenas nos secrets do GitHub Actions e no keyring local
  usado para publicar. Trocar a chave exige publicar a nova chave antes de
  revogar a antiga, para não quebrar clientes existentes.

Limite: o APT do FlyOS confia na cadeia do Debian e na chave do FlyOS. Não há
transparência de log (como Rekor) nem assinatura reproducible do conteúdo da ISO.

## FlyCore

- Socket em `$XDG_RUNTIME_DIR/flycore.sock`, diretório `0700` e socket `0600`.
- Aceita apenas conexões do mesmo UID ou de root, verificadas por
  `SO_PEERCRED`.
- Mensagens limitadas a 64 KiB; JSON inválido ou versão desconhecida é recusado.
- Não escuta rede, não usa TCP e não aceita comandos arbitrários de shell.
- Módulos opcionais falham isoladamente; uma falha de áudio ou Sway não derruba o
  daemon.

Limite: o FlyCore é um processo da sessão do usuário. Ele não é uma fronteira de
segurança contra o próprio usuário nem contra root. Um processo do mesmo UID
pode se conectar ao socket e enviar comandos — por isso o socket vive no
diretório privado da sessão.

## FlyMind

O FlyMind não amplia a superfície de rede: lê `/proc/stat` e
`/proc/pressure/cpu`, mantém o modelo apenas em memória e não baixa pesos nem
envia dados. A aplicação automática de perfil é opt-in e usa o módulo FlyPower,
que já exige power-profiles-daemon. O modelo é experimental e não deve ser
tratado como garantia de economia de energia. Ver [FLYMIND.md](FLYMIND.md).

## Ambiente live

- O usuário `fly` entra por autologin no tty1 e tem `sudo` sem senha **somente
  no ambiente live**, para instalar e configurar o sistema.
- A conta `fly` do live é criada com senha bloqueada (`!`). Não existe a
  credencial padrão `fly:fly`.
- O bloqueio de tela é desativado no live (`flyui-lock` verifica `/run/live`):
  sem senha utilizável, bloquear a sessão a tornaria inacessível.
- O instalador remove `/etc/sudoers.d/99-flyos-live` do sistema instalado,
  define a senha escolhida pelo usuário e bloqueia a conta root.
- `openssh-server` não faz parte da lista de pacotes. Não há serviço SSH
  habilitado por padrão.

Limite: o live é um ambiente de instalação, não um sistema para uso diário. Quem
tem acesso físico ao pendrive tem controle total da máquina, como em qualquer
live Linux.

## Instalador

O FlyOS 0.12 apaga o disco escolhido e cria uma raiz ext4. **Não** implementa:

- criptografia LUKS2;
- dual boot ou redimensionamento de partições existentes;
- partição de recuperação separada;
- verificação de integridade do squashfs antes da cópia.

Esses itens estão planejados, não disponíveis. A implementação de LUKS2 precisa
de `cryptsetup`, initramfs com `cryptroot`, GRUB com `cryptodisk`, tratamento de
teclado no estágio inicial e testes de recuperação. Dual boot exige
redimensionamento seguro, detecção de outros sistemas e rollback. Não trate
esses recursos como prontos até existir teste automatizado e documentação de
recuperação.

O instalador valida o caminho do disco, exige confirmação `ERASE`, recusa discos
removíveis/montados, define `noatime` e `errors=remount-ro` na raiz e usa
`umask=0077` no ESP. A senha do usuário precisa ter pelo menos 8 caracteres.

## Kernel e boot

- Linux 6.12.121 com SHA-256 fixado no script de build.
- `mitigations=auto` na cmdline do GRUB; o kernel aplica as mitigações cabíveis.
- Secure Boot não é assinado nesta versão. `CONFIG_MODULE_SIG` está desligado;
  habilitar Secure Boot exige chaves próprias, assinatura do kernel e dos
  módulos e registro MOK. O procedimento está em `docs/KERNEL.md`, mas não é
  testado em toda máquina.
- O watchdog NMI é desligado (`kernel.nmi_watchdog=0`) para reduzir overhead de
  desktop. Isso não é uma recomendação para servidores.
- Não há firewall configurado por padrão nesta versão e nenhum serviço de entrada
  é instalado. Se você instalar SSH, samba ou similar, configure `nftables` ou
  outro firewall antes de expor a máquina.

## Cadeia de build

- O kernel é baixado do kernel.org e verificado contra SHA-256 fixado.
- O CI roda em container Debian 12; a ISO é gerada com `debootstrap` a partir
  dos repositórios Debian.
- A ISO publica SHA-256 ao lado do arquivo.
- O FlyOS **não** afirma builds reprodutíveis bit a bit. O build usa cache e
  pacotes do Debian, e a data do build aparece nos metadados.

## Boas práticas para usuários

1. Verifique o SHA-256 da ISO antes de gravar.
2. Mantenha o APT assinado; não use `trusted=yes`.
3. Use uma senha longa e exclusiva; o usuário está no grupo `sudo`.
4. Ative Secure Boot apenas depois de seguir o procedimento de assinatura.
5. Faça backup antes de instalar: o assistente apaga o disco inteiro.

## Pendências de segurança

- LUKS2 no instalador e recuperação testada.
- Dual boot com redimensionamento e rollback.
- Firewall padrão com perfil desktop.
- Assinatura Secure Boot automatizada e testada em VM.
- Teste de atualização do kernel com rollback.
- Revisão de dependências e permissões de todos os serviços habilitados.
