# Manual do BrStream

O BrStream é um programa de automação de rádio para Linux. Ele toca a
programação em dois players com fila própria, mistura com crossfade, coloca
vinhetas e microfone no ar, processa o som (equalizador, AGC, compressor
multibanda e limitador) e transmite para servidores Icecast e SHOUTcast, em
vários formatos ao mesmo tempo. A programação pode ser montada à mão, pelo
Auto DJ (categorias, clockwheels e grade semanal), pela agenda de eventos ou
por scripts PAL.

Sumário:

1. [Instalação e primeira execução](#1-instalação-e-primeira-execução)
2. [A tela](#2-a-tela)
3. [Biblioteca](#3-biblioteca)
4. [Filas e players](#4-filas-e-players)
5. [Mixer, pré-escuta e monitoramento](#5-mixer-pré-escuta-e-monitoramento)
6. [Microfone (Voice FX)](#6-microfone-voice-fx)
7. [Quadro de vinhetas](#7-quadro-de-vinhetas)
8. [Playlists](#8-playlists)
9. [Auto DJ, categorias e clockwheels](#9-auto-dj-categorias-e-clockwheels)
10. [Agenda](#10-agenda)
11. [Transmissão e gravação](#11-transmissão-e-gravação)
12. [Processamento de ar (DSP)](#12-processamento-de-ar-dsp)
13. [Scripts PAL](#13-scripts-pal)
14. [Histórico e log](#14-histórico-e-log)
15. [Idiomas](#15-idiomas)
16. [Atalhos de teclado](#16-atalhos-de-teclado)
17. [Arquivos, cópia de segurança e recuperação](#17-arquivos-cópia-de-segurança-e-recuperação)
18. [Problemas comuns](#18-problemas-comuns)

---

## 1. Instalação e primeira execução

**Instalação.** Na pasta `dist/` do BrStream (a pasta pronta para instalar),
rode como root, sem parâmetros:

```bash
sudo ./deploy.sh
```

Ele instala as bibliotecas necessárias pelo `apt`, copia o programa para
`/usr/local` e confere a instalação. Quem compila a partir do código usa o
`deploy.sh` da raiz do projeto: `./deploy.sh build` e depois
`sudo ./deploy.sh install`. O `deploy/README.md` explica as outras opções (`check`,
`uninstall`, `--prefix` e a instalação dentro da ISO do Br OS).

**Opcional:** para transmitir em HE-AAC, instale o pacote `fdkaac`. Sem ele, o
MP3 e o AAC-LC funcionam normalmente.

**Áudio.** O BrStream fala com as placas de som pelo JACK. No Debian 13 e no
Br OS, o PipeWire faz esse papel: não é preciso instalar nem configurar o JACK.
Cada placa aparece com o nome amigável (ex.: "Áudio interno Estéreo analógico",
"Fone USB").

**Primeira execução.** O programa cria a pasta de dados do usuário
(`~/.local/share/brstream`) e abre no idioma do sistema, se houver tradução;
senão, em inglês. Escolha em **Ferramentas → Configurações…**:

- a **placa principal** (a que vai para as caixas do estúdio ou para o
  transmissor);
- o **uso da placa principal**: *estúdio* (o processamento de ar só vai para o
  streaming) ou *transmissor FM* (a placa principal também passa pelo
  processamento);
- a pasta da biblioteca e as regras do Auto DJ.

**Só uma janela.** Abrir o BrStream de novo, ou abrir uma música com ele pelo
gerenciador de arquivos, não abre outro programa: a janela que já existe vem
para a frente, e os arquivos entram na fila do Player 1. No Wayland, o sistema
pode só destacar o BrStream na barra de tarefas.

---

## 2. A tela

A janela é um "desktop" de painéis. Cada painel pode ser arrastado, encaixado
em abas, solto como janela flutuante ou fechado (e reaberto pelo menu
**Janelas**). Há três arrumações prontas em **Janelas → Layouts**:

- **Automação**: biblioteca e playlists grandes, mixer e vinhetas ao lado;
- **Locutor ao vivo**: microfone, vinhetas e mixer à mão embaixo dos players;
  biblioteca, playlists e log em abas junto do mixer;
- **Compacto**: só os players e, embaixo, o mixer, as vinhetas e o microfone
  em abas.

Na primeira vez, a janela abre maximizada e os painéis se dividem para que a
fila de cada player apareça bem. Depois, o BrStream abre do tamanho e com a
arrumação que você deixou ao fechar. Em telas pequenas (1366×768), o layout
**Compacto** dá mais espaço às filas. Se um painel não couber, aparece a barra
de rolagem dele.

**Janelas → Layouts → Salvar o layout atual como…** guarda a sua arrumação
com um nome, que passa a aparecer no mesmo menu.

**Cabeçalho.** No topo ficam o **estado da transmissão** em letras grandes e o
relógio:

| Estado | Significado |
| --- | --- |
| NO AR (vermelho) | Pelo menos um encoder conectado e áudio saindo |
| SILÊNCIO NO AR | Conectado, mas o stream está em silêncio há mais do que o limite |
| CONECTANDO | Encoder tentando conectar |
| EM ESPERA | Encoder desconectado de propósito por silêncio prolongado |
| SÓ ESTÚDIO (amarelo) | Tocando nas caixas, sem streaming |
| ERRO | Nenhum encoder consegue conectar há mais de um minuto |
| OFF | Nada tocando e nada transmitindo |

Um clique no estado abre o painel **Encoders**. Ao lado da hora aparece um
aviso discreto se o relógio do sistema não estiver sincronizado (NTP), porque a
agenda depende dele.

**Barra de status.** Mostra o Auto DJ, os encoders no ar com o número de
ouvintes e o uso de CPU do motor de áudio, com underruns e xruns.

---

## 3. Biblioteca

O painel **Biblioteca** guarda as faixas e as categorias.

- **Importar:** arraste arquivos ou pastas para a biblioteca, ou use
  **Biblioteca → Importar pasta…**. A análise (duração, pontos de entrada e saída, volume) roda em
  segundo plano; a lista continua usável.
- **Categorias:** cada faixa pode estar em várias categorias (Músicas,
  Vinhetas, Comerciais…). Uma categoria pode ser marcada como "sem crossfade"
  (vinhetas, por exemplo, entram com corte seco).
- **Gap Killer:** o silêncio do começo e do fim de cada faixa é detectado e
  pulado.
- **Volume por faixa:** o programa mede o loudness de cada faixa e iguala o
  volume entre elas (alvo de −18 LUFS, sem passar de −1 dBFS).
- **Editor de faixa:** duplo clique abre a forma de onda, com os pontos de
  entrada (cue in), fim da introdução, início do fade de saída e saída (cue
  out). Ajuste arrastando os marcadores e ouça com a pré-escuta.
- **Pré-escuta:** botão direito → *Pré-escuta (placa de monitoramento)* toca a
  faixa só no fone, sem ir ao ar.

Arquivos que sumiram do disco aparecem marcados. **Biblioteca → Verificar
biblioteca** confere tudo e, se faltar algum arquivo, pergunta em que pasta
procurar os que foram movidos.

---

## 4. Filas e players

Há dois players iguais, lado a lado, cada um com a **sua fila** logo abaixo.

**Montar a fila.**

- Arraste faixas da biblioteca, de uma playlist ou do gerenciador de arquivos
  para a fila. Uma linha mostra onde elas vão cair.
- **Reordenar:** arraste para cima ou para baixo, com uma ou várias faixas
  selecionadas (Ctrl/Shift + clique). Perto das bordas a lista rola sozinha.
  Pelo teclado: Alt+↑ e Alt+↓ movem uma posição; Alt+Home e Alt+End levam ao
  topo ou ao fim.
- **Entre as filas:** arrastar move; Ctrl+arrastar copia.
- **Desfazer:** Ctrl+Z desfaz a última mudança na fila e Ctrl+Shift+Z refaz.
- **Separadores de hora:** arraste da barra da fila um marcador (ex.: "12:00 —
  Hora certa"). Ele não toca, e mostra se a programação está adiantada ou
  atrasada em relação ao horário marcado.
- **Travar:** um item travado não é removido pela automação.
- A faixa que está tocando não sai do lugar. Durante um crossfade, a próxima
  (já carregada) também fica presa; um cadeado aparece ao passar o mouse.

Cada item mostra a **hora prevista** de início. O rodapé mostra a duração
total e o fim previsto.

**O player.** Mostra a faixa no ar, a forma de onda, o tempo decorrido e
restante, a introdução, a próxima faixa, o fader e o VU. Os botões usam os
símbolos de qualquer player (o nome aparece ao parar o mouse em cima):
▶ Tocar, ❚❚ Pausar, ■ Parar, ⏭ **Próxima** (crossfade imediato), 🔁 loop e
🎧 **Ouvir** (pré-escuta).

- **Pular para outro ponto da faixa:** clique na forma de onda, ou arraste a
  agulha (ela fica amarela e mostra o tempo) e solte onde quiser. Funciona
  tocando ou em pausa, sem estalo.

- **Saída do player** (lista no topo): *Placa principal*, *Placa principal +
  Streaming*, *Apenas Streaming* ou uma placa de monitoramento (*Monitor: …*). A
  faixa de cor indica o destino: NO AR (vermelha), SÓ ESTÚDIO (amarela),
  MONITOR (azul). Mudar para o streaming enquanto toca pede confirmação.
- **Loop:** desligado, a faixa atual ou a fila inteira.
- **Ao terminar a fila:** parar, continuar no outro player, recomeçar ou
  carregar uma playlist.
- **Passagem entre players:** com "ao iniciar, encerrar o outro player com
  fade", dar Play num player tira o outro do ar suavemente. É o jeito de usar
  um BG em loop no Player 2 enquanto se monta e ouve a sequência no Player 1
  pela placa de monitoramento.

---

## 5. Mixer, pré-escuta e monitoramento

O painel **Mixer** tem um fader para cada fonte (Player 1, Player 2,
vinhetas, microfone, linha), o **master** e o **crossfader**.

- A **linha** é uma entrada ao vivo, por exemplo um mixer de mesa ligado na
  entrada da placa. Escolha a entrada em **Entrada da linha**, embaixo dos
  faders. A lista é a mesma do microfone. O padrão é *Nenhuma*: nada é
  ligado até você escolher.
- O **crossfader** vai do Player 1 (esquerda) ao Player 2 (direita). Perto do
  centro ele "gruda" no meio. Ctrl+← e Ctrl+→ movem 10%; Ctrl+↓ centraliza.
- A **curva do crossfader** e a **duração do crossfade automático** ficam nas
  Configurações.
- **Ouvir** (pré-escuta) manda a fonte também para a placa de monitoramento,
  sem mudar o que vai ao ar.

Placas que somem (um fone USB desconectado) ficam marcadas; quando voltam, o
roteamento é refeito sozinho.

---

## 6. Microfone (Voice FX)

O painel **Voice FX** tem o botão do microfone (ou a barra de espaço com o
painel em foco, enquanto pressionada), o ganho de entrada, o fader, a saída,
o VU de entrada, o *gate* (corta o ruído de fundo) e o **ducking**:
enquanto o microfone está aberto, a música abaixa (ataque de 0,3 s,
recuperação de 0,8 s). A profundidade do ducking é escolhida por fonte.

Em **Entrada do mic**, escolha o microfone. A lista mostra só as entradas do
computador (microfone USB, entrada da placa), com o nome que o sistema dá a
elas. Fale e veja o VU de entrada mexer para conferir. Se o microfone for
desconectado, o mic fica mudo e o log avisa; ao conectar de novo, ele volta
sozinho. Quem prefere ligar tudo à mão no qpwgraph escolhe *Nenhuma*.

Em **Saída do mic**, escolha para onde a sua voz vai. A saída padrão é
*Apenas Streaming* quando a placa principal é de estúdio, para não haver
microfonia nas caixas.

---

## 7. Quadro de vinhetas

O painel **Vinhetas** tem páginas de botões. Cada botão toca um arquivo, com
cor, ícone e rótulo próprios.

- **Tocar:** clique no botão ou use as teclas 1–9 e 0 (botões 1 a 10 da página
  ativa). Clicar de novo para a vinheta.
- **Modo de edição:** ligue o modo de edição para trocar o arquivo, o nome, a
  cor e o ícone, ou para arrastar um arquivo para um botão. Cada botão pode ter
  loop, ducking da música e "parar as outras".
- Até quatro vinhetas tocam ao mesmo tempo.

---

## 8. Playlists

O painel **Playlists** lista as playlists salvas. Formatos: `.m3u`, `.m3u8`,
`.pls` e o `.brpl` do BrStream (que guarda também os pontos de cue e os
separadores).

- **Abrir num player:** arraste a playlist para a fila, ou botão direito →
  *Adicionar à fila do Player 1/2*.
- **Salvar a fila:** em `.m3u8` (abre em qualquer player) ou em `.brpl`
  (completo). Os caminhos são gravados relativos à playlist, então dá para
  mover a pasta inteira (playlist + músicas) para outro lugar.
- **Agendar:** botão direito → *Agendar…* abre a agenda já preenchida para
  carregar essa playlist num player num horário.

---

## 9. Auto DJ, categorias e clockwheels

O **Auto DJ** (F8) alimenta um player (o Player 1, por padrão; escolha nas
Configurações). Quando a fila desse player tem menos de 3 faixas, ele completa
a partir do **clockwheel** da hora atual. O outro player fica sempre no
controle manual.

**Seleção por categoria.** Métodos: aleatório, tocada há mais tempo, ponderado
(peso da faixa), em ordem e fila da categoria (todas antes de repetir).
**Regras de separação** (Configurações, ou por slot): o mesmo título no máximo
a cada 180 min, o mesmo artista a cada 60 min e o mesmo álbum a cada 30 min.
Quando nenhuma faixa satisfaz as regras, elas são relaxadas na ordem álbum →
artista → título, e isso fica no log.

**Categoria de emergência.** Com o Auto DJ ligado, se não houver nada para
tocar, entra uma faixa da categoria de emergência, para o ar não ficar mudo.

**Clockwheels** (painel **Clockwheels**). Um clockwheel é uma sequência de
slots que se repete dentro da hora. Cada slot é uma categoria (com método e
regras) ou uma playlist salva (inteira ou as N primeiras faixas).

- Crie, renomeie, duplique e exclua clockwheels à esquerda; arraste os slots
  para reordenar; duplo clique edita o slot.
- **Simular hora** gera a fila que aquele clockwheel produziria numa hora
  escolhida, sem tocar nada, com a hora de início de cada item.
- **Usar como padrão:** o clockwheel das horas sem nada na grade.
- **Usar agora por N minutos:** força um clockwheel por um tempo (ou até ser
  trocado); **Voltar para a grade** desfaz.

**Grade semanal** (aba do mesmo painel): uma tabela de 7 dias × 24 horas.
Selecione as horas, escolha o clockwheel e clique em *Aplicar às horas
selecionadas*. *Limpar* volta as horas para o padrão.

---

## 10. Agenda

O painel **Agenda** lista os eventos na ordem do próximo disparo, com a caixa
que liga e desliga cada um.

**Gatilhos:** todo dia num horário, em certos dias da semana, uma vez numa
data, ou a cada N minutos. A precisão é de ±1 segundo.

**Ações:** carregar uma playlist num player (substituir ou adicionar; tocar já
ou não); inserir uma faixa ou uma faixa de uma categoria no topo da fila;
tocar uma faixa já (com crossfade ou cortando); trocar o clockwheel por um
tempo; ligar ou desligar o Auto DJ; iniciar ou parar um encoder (ou todos);
iniciar ou parar a gravação; executar um script PAL.

**Executar se perdido:** um evento que deveria ter rodado com o programa
fechado só roda ao abrir se esta opção estiver marcada.

*Executar agora* dispara o evento selecionado na hora, para testar.

---

## 11. Transmissão e gravação

**Encoders** (painel **Encoders**, ou **Transmissão → Encoders…**;
**Transmissão → Iniciar todos os encoders** liga todos de uma vez). Cada
encoder tem formato, taxa e servidor:

- **Formatos:** MP3 (32 a 320 kbps), AAC-LC, HE-AAC v1 e v2 (24 a 64 kbps; precisa
  do pacote `fdkaac`).
- **Servidores:** Icecast 2 (com mountpoint, usuário e TLS) ou SHOUTcast v1.
- Nome da estação, gênero, descrição, site e "listar nos diretórios públicos".

*Iniciar todos* liga os encoders marcados com "Iniciar junto com Iniciar
todos". Cada encoder mostra o estado (no ar, conectando, tentando de novo,
em espera), a taxa real e há quanto tempo está conectado. Se a conexão cair,
ele tenta de novo sozinho (2, 5, 10, 30 e 60 s). Se um encoder travar, só
ele é reiniciado; os outros não percebem.

**Metadados:** o título no ar ("Artista - Título") é enviado ao servidor a
cada troca de faixa. O formato fica nas Configurações.

**Silêncio e espera:** se o stream ficar em silêncio por mais que a tolerância
(5 minutos, por padrão; *nunca* também é possível), o encoder desconecta de
forma limpa ("em espera") e volta sozinho quando o som voltar. O cabeçalho
avisa SILÊNCIO NO AR antes disso; um bipe opcional também.

**Ouvintes:** a cada 30 s o programa lê do servidor o número de ouvintes e o
pico (Icecast, SHOUTcast v1 e v2). Aparecem na barra de status, no painel
Encoders e no histórico de cada faixa.

**Gravação:** **Transmissão → Gravar em arquivo** grava o que vai ao ar num arquivo na
pasta escolhida, com a opção de um arquivo por hora.

---

## 12. Processamento de ar (DSP)

O painel **Processamento de ar (DSP)** tem quatro blocos, cada um com bypass:

1. **Equalizador:** prateleira de graves, pico e prateleira de agudos;
2. **AGC:** nivela o volume devagar, rumo a um alvo em LUFS, com ganho máximo;
3. **Compressor multibanda:** 3 a 5 bandas, cada uma com limiar, razão,
   ataque, liberação e ganho de compensação;
4. **Limitador final:** pelo pico real (true peak), com teto em dBTP.

Presets incluídos: **Neutro** (só o limitador), **Música leve** e **Pop
alto**. *Salvar como…* guarda o seu preset. O processamento vale para o
streaming e, no modo *transmissor FM*, também para a placa principal.

---

## 13. Scripts PAL

O painel **Scripts** roda scripts no dialeto PAL: automatizar a hora certa,
blocos comerciais, encoders por horário etc. Cada script tem Iniciar/Parar,
"Iniciar com o programa", editor com realce e números de linha, e um log
próprio. Um erro mostra a linha e a coluna e marca a linha no editor.

A linguagem, os objetos e as diferenças em relação ao PAL clássico estão no
**Guia de scripts PAL** (menu **Ajuda**). Os exemplos instalados ficam em
`/usr/local/share/brstream/scripts/examples/`; use **Abrir…** no painel.

---

## 14. Histórico e log

- **Histórico:** cada faixa que entrou no ar, com hora de início e fim, player,
  origem (Auto DJ, manual, script, arquivo solto) e o número de ouvintes.
- **Log:** os avisos e erros do programa (encoder que caiu, arquivo que não
  abriu, regra relaxada…). Os arquivos de log ficam em
  `~/.local/state/brstream/`.

---

## 15. Idiomas

O menu **Arquivo → Languages** (sempre em inglês, com o nome no idioma atual ao lado,
para quem caiu num idioma que não lê) lista os idiomas encontrados, com o nome
nativo e a porcentagem traduzida. Um clique troca o idioma na hora, sem
reiniciar.

O BrStream vem com 12 idiomas: inglês, português do Brasil (revisados),
chinês simplificado, hindi, espanhol, francês, bengali, russo, indonésio,
alemão, japonês e marathi (estes marcados para revisão por falantes nativos).

**Criar ou corrigir uma tradução.** As traduções são arquivos `.ts` do Qt,
lidos direto, sem compilar:

1. **Arquivo → Languages → Abrir pasta de traduções** abre
   `~/.local/share/brstream/locales/`.
2. Copie para lá `brstream_template.ts` (de
   `/usr/local/share/brstream/locales/`) com o nome `brstream_<código>.ts`
   (ex.: `brstream_it.ts`), ou copie um idioma existente para corrigir.
3. Edite no Qt Linguist ou num editor de texto e salve. Ao abrir o menu
   Languages de novo, o idioma já aparece.

Uma tradução na pasta do usuário vale mais que a do sistema para o mesmo
idioma. Frases sem tradução aparecem em inglês.

---

## 16. Atalhos de teclado

| Tecla | Ação |
| --- | --- |
| F1 / F2 | Tocar/Pausar Player 1 / Player 2 |
| F3 / F4 | Abre a lista de saída do Player 1 / Player 2 |
| F5 / F6 | Próxima (crossfade imediato) no Player 1 / Player 2 |
| F8 | Liga/desliga o Auto DJ |
| Ctrl+← / Ctrl+→ | Crossfader 10% para o Player 1 / Player 2 |
| Ctrl+↓ | Centraliza o crossfader |
| Espaço (painel Voice FX) | Microfone enquanto pressionado |
| 1–9, 0 | Vinhetas 1 a 10 da página ativa |
| Alt+↑ / Alt+↓ | Move os itens selecionados na fila |
| Alt+Home / Alt+End | Leva os itens ao topo / ao fim da fila |
| Ctrl+Z / Ctrl+Shift+Z | Desfaz / refaz a última mudança na fila |
| Del | Remove os itens selecionados da fila |

As teclas não disparam enquanto você digita num campo de texto.

---

## 17. Arquivos, cópia de segurança e recuperação

| Pasta | Conteúdo |
| --- | --- |
| `~/.config/brstream/` | Configurações |
| `~/.local/share/brstream/` | Banco de dados (biblioteca, filas, agenda, encoders), scripts, presets de DSP, playlists e traduções do usuário |
| `~/.local/state/brstream/` | Logs |
| `~/.cache/brstream/` | Formas de onda e análises (pode ser apagado) |
| `/usr/local/share/brstream/` | Traduções, exemplos de scripts e manuais que vêm com o programa |

**Cópia de segurança:** **Arquivo → Exportar configuração e banco…** grava um
`.tar.gz` com as configurações e a pasta de dados inteira (banco, scripts,
presets de DSP e playlists).

**Recuperação após queda:** as filas são salvas continuamente. Se o programa
fechar de forma inesperada (queda de energia, por exemplo), ao abrir de novo as
filas voltam, e o programa pergunta se deve retomar a faixa que estava no ar.

Desinstalar o programa (`sudo ./deploy.sh uninstall`) não apaga nada dessas
pastas de usuário.

---

## 18. Problemas comuns

**Não sai som.**
Confira a placa principal nas Configurações e a saída de cada player (a lista
no topo do player). Se a placa principal foi desconectada, o painel Log avisa,
e o som volta sozinho quando ela for ligada de novo; ele não passa para outra
placa sem você pedir. Com o PipeWire, programas como o `qpwgraph` mostram as
ligações; o BrStream aparece como cliente JACK "brstream".

**Engasgos (xruns) com o computador ocupado.**
O motor de áudio roda em tempo real e não depende da interface. Se os xruns
aparecerem na barra de status, aumente o tamanho do buffer do PipeWire
(`PIPEWIRE_QUANTUM`) ou feche programas pesados.

**O encoder não conecta.**
O painel Encoders mostra o motivo (senha recusada, mountpoint em uso, servidor
fora do ar). Confira o tipo de servidor (Icecast 2 ou SHOUTcast v1): o
SHOUTcast v1 usa a porta informada + 1 para a fonte.

**Tenho duas placas iguais.**
A segunda aparece com um número no nome, como "Fone USB (2)". Se, depois de
reiniciar o computador, elas trocarem de lugar, escolha de novo.

**HE-AAC aparece desabilitado.**
Instale o pacote `fdkaac` (`sudo apt install fdkaac`) e reabra o diálogo do
encoder.

**O relógio mostra um aviso.**
O relógio do sistema não está sincronizado. Ative o NTP do sistema
(`timedatectl set-ntp true`); a agenda e as playlists agendadas dependem da
hora certa.

**Um script travou.**
Scripts em laço não travam o áudio nem a interface. Clique em **Parar** no
painel Scripts; o erro, se houver, aparece no log do script com a linha.
