# BrStream
<<<<<<< HEAD

Automação de rádio para Linux. O BrStream toca a programação em dois players
com fila própria, mistura com crossfade, coloca vinhetas e microfone no ar,
processa o som e transmite para servidores Icecast e SHOUTcast, em vários
formatos ao mesmo tempo. A programação pode ser montada à mão, pelo Auto DJ,
pela agenda de eventos ou por scripts.

*In English: BrStream is a radio automation program for Linux (Qt 6, JACK on
PipeWire). It plays two players with their own queues, mixes with crossfades,
puts jingles and the microphone on air, processes the sound and streams to
Icecast and SHOUTcast servers in several formats at once. The interface comes
in 12 languages; the code comments and the documentation are in Portuguese.*

## Recursos

- **Dois players**, cada um com a sua fila (arrastar e soltar), loop, forma de
  onda com busca por clique e saída própria: placa principal, placa principal
  + streaming, só streaming ou uma placa de monitoramento.
- **Mixer** com fader por fonte, master e crossfader entre os players.
- **Microfone (Voice FX)** com escolha da entrada, ganho, gate e *ducking*:
  a música abaixa enquanto o mic está aberto, com profundidade por fonte.
- **Quadro de vinhetas** com páginas, ícones e cores.
- **Biblioteca** em SQLite, com análise de loudness e corte de silêncio no
  começo e no fim das faixas.
- **Auto DJ** por categorias, com regras de separação, clockwheels e grade
  semanal.
- **Agenda** de eventos: carregar playlists, trocar o clockwheel, ligar e
  desligar encoders, rodar scripts.
- **Scripts PAL** para automatizar a rádio (referência em
  [docs/pal.md](docs/pal.md), exemplos em [scripts/examples](scripts/examples)).
- **Processamento de ar (DSP)**: equalizador, AGC, compressor multibanda e
  limitador.
- **Encoders** MP3 (LAME), AAC e HE-AAC (com o `fdkaac`) para Icecast 2 e
  SHOUTcast v1, vários ao mesmo tempo, com reconexão automática. Também grava
  em arquivo.
- **Interface** em 12 idiomas, trocados sem reiniciar, e layouts prontos
  (Automação, Locutor ao vivo, Compacto) que podem ser salvos.
- **Recuperação após queda**: as filas voltam, e a faixa interrompida pode ser
  retomada de onde parou.

## Requisitos

- Debian 13 (ou derivado) com PipeWire e o `pipewire-jack`. O BrStream usa a API
  do JACK e encontra sozinho a do PipeWire; para usar o `jackd` puro, rode com
  `BRSTREAM_JACK=native`.
- Para compilar: CMake 3.25 ou mais novo, g++ com C++20, Qt 6 (Widgets, SQL,
  SVG, Network), FFmpeg, LAME, libshout e TagLib 2. A lista de pacotes está em
  [deploy/build-deps.list](deploy/build-deps.list) e a de execução em
  [deploy/deps.list](deploy/deps.list).
- Opcional: `fdkaac`, para os encoders HE-AAC.

## Compilar e instalar

Prepare a máquina uma vez (instala as dependências de compilação e as
ferramentas de teste; precisa de root):

```bash
sudo bash tools/dev-setup.sh
```

Compile em Release. O resultado fica em `dist/`, pronto para instalar:

```bash
./deploy.sh build
```

Instale. Sem parâmetros, o `deploy.sh` de dentro da `dist/` instala as
dependências e o programa em `/usr/local` e confere a instalação:

```bash
sudo dist/deploy.sh
```

A pasta `dist/` é autocontida e pode ser copiada para outra máquina ou para o
chroot do live-build ([deploy/README.md](deploy/README.md)). Outros comandos do
`deploy.sh`: `check` confere a instalação sem mudar nada e `uninstall` remove o
programa, mantendo os dados dos usuários.

Para desenvolver, compile direto com o CMake:

```bash
cmake -B build -DCMAKE_BUILD_TYPE=Debug
cmake --build build -j4
build/bin/brstream
```

## Testes

Os testes usam o Qt Test e o CTest, separados por grupo:

```bash
cd build
ctest -L 'unit|integration|ui'
```

| Grupo | O que cobre |
| --- | --- |
| `unit` | Partes isoladas: buffers, curvas, silêncio, playlists, biblioteca, agenda, idiomas, DSP e a linguagem PAL |
| `integration` | O motor de áudio sem placa de som: filas, microfone, envio contínuo, importação, Auto DJ e scripts |
| `ui` | A janela de verdade em modo offscreen, incluindo os 12 idiomas sem texto cortado e as telas de 1366×768 e 1920×1080 |
| `media` | FFmpeg, LAME, libshout, `fdkaac`, um Icecast local e o JACK de verdade (precisa do `icecast2`) |
| `soak` | Longa duração: 24 h aceleradas e 2 h de transmissão contínua |
| `deploy` | Instalação, reinstalação e remoção num prefixo temporário |

Os testes longos rodam sem ligar nada às caixas do estúdio.
[tests/soak.sh](tests/soak.sh) faz o teste de 24 h em tempo real, transmitindo
para um Icecast próprio.

Para testar a transmissão à mão, [tools/icecast-local.sh](tools/icecast-local.sh)
sobe, sem root, um Icecast que só aceita conexões do próprio computador. Ele
mostra o que pôr no encoder do BrStream e o endereço para ouvir no VLC.

## Documentação

- [docs/manual.md](docs/manual.md): manual do usuário. Também fica no menu
  Ajuda do programa.
- [docs/pal.md](docs/pal.md): referência da linguagem de scripts PAL.
- [scripts/examples](scripts/examples): scripts PAL de exemplo.

## Traduções

As traduções são arquivos `.ts` do Qt na pasta [locales](locales), lidos
direto pelo programa, sem compilar. Inglês e português do Brasil são
revisados. Os outros 10 idiomas foram traduzidos com IA e levam um aviso
pedindo revisão por falante nativo: correções são bem-vindas.

Depois de mudar textos no código, atualize todos os idiomas com:

```bash
tools/update-translations.sh
```

Para um idioma novo, copie `locales/brstream_template.ts` para
`locales/brstream_<código>.ts` (por exemplo, `brstream_it.ts`) e traduza no Qt
Linguist ou num editor de texto.

## Estrutura

```
src/
  app/          a estação (núcleo do programa), janela principal, idiomas, log,
                scripts e modo sem interface
  engine/       motor de áudio em tempo real e backends (JACK; nulo, para testes)
  dsp/          processamento de ar, curvas de fade, loudness e silêncio
  decode/       leitura de arquivos (FFmpeg, WAV)
  encode/       MP3 (LAME), AAC, HE-AAC (fdkaac) e WAV
  stream/       envio para Icecast e SHOUTcast, gravação, ouvintes
  library/      biblioteca (SQLite), importação, tags, playlists, forma de onda
  automation/   filas, players, Auto DJ, clockwheels, agenda
  media/        junta decodificação, encoders e áudio num provedor padrão
  pal/          interpretador de scripts PAL
  ui/           painéis e componentes da interface
tests/          testes (Qt Test + CTest)
locales/        traduções (.ts)
docs/           manual e referência PAL
scripts/        scripts PAL de exemplo
data/           ícone, atalho e metadados do programa
deploy/         listas de dependências, versão e hook do live-build
tools/          preparo da máquina, traduções, Icecast local, teste em chroot
deploy.sh       compila, instala, confere e remove
```

## Contribuir

Correções, melhorias e revisões de tradução são bem-vindas. Veja
[CONTRIBUTING.md](CONTRIBUTING.md): toda contribuição precisa do aceite do
[Termo de Licença de Contribuição](CLA.md).

## Licença

Copyright © 2026 Anderson Marques.

O BrStream é software livre, distribuído sob a GNU General Public License,
versão 3 ou posterior (GPL-3.0-or-later). Veja [LICENSE](LICENSE).

O autor também pode licenciar o BrStream sob outros termos, inclusive
comerciais. Para isso, fale com amarqsouza@hotmail.com.
=======
Software de automação de rádio online profissional, porém, amigável a iniciantes.
>>>>>>> refs/remotes/origin/main
