# Como contribuir com o BrStream

Obrigado pelo interesse! Correções, melhorias e traduções são bem-vindas.

## Licença e termo de contribuição

O BrStream é distribuído sob a GPL-3.0-or-later, e o autor, Anderson Marques,
também pode distribuí-lo sob licença comercial. Por isso, **toda contribuição
precisa do aceite do [Termo de Licença de Contribuição (CLA)](CLA.md)**. Você
continua dono do que escreveu e a sua contribuição continua aberta no
repositório público; o termo só permite que ela entre também nas versões
comerciais.

Para aceitar, inclua na descrição do pull request:

> Li e aceito o Termo de Licença de Contribuição do BrStream, versão 1.0.

Sem o aceite, o pull request não pode ser incorporado.

## Relatar um problema

Abra uma issue com:

- a versão (menu **Ajuda → Sobre o BrStream**) e a distribuição Linux;
- o que você fez, o que esperava e o que aconteceu;
- o trecho do log do momento do problema, em
  `~/.local/state/brstream/brstream.log`.

## Enviar código

1. Prepare a máquina e compile (veja o [README](README.md)):

   ```bash
   cmake -B build -DCMAKE_BUILD_TYPE=Debug
   cmake --build build -j4
   ```

2. Rode os testes antes de enviar. Eles precisam passar:

   ```bash
   cd build
   ctest -L 'unit|integration|ui'
   ```

   Se a mudança mexe em transmissão, encoders ou áudio, rode também
   `ctest -L media`. Correções de bug devem vir com um teste que falhava antes.

3. Siga o estilo dos arquivos vizinhos: C++20 e Qt 6, comentários em português.
   Todo arquivo novo leva no topo as linhas `SPDX-FileCopyrightText` (com o seu
   nome, se o arquivo for seu) e `SPDX-License-Identifier: GPL-3.0-or-later`,
   como os demais.

4. Mensagens de commit em português, curtas, dizendo o que muda e por quê.

## Textos e traduções

- Os textos da interface ficam em inglês no código, dentro de `tr()`. O
  português do Brasil é preenchido por `tools/translations_pt_BR.py`.
- Depois de mudar textos, atualize todos os idiomas com
  `tools/update-translations.sh`.
- Os idiomas além do inglês e do português foram traduzidos com IA e precisam
  de revisão por falantes nativos. Correções nos arquivos `locales/*.ts` são
  muito bem-vindas.

---

## Contributing (English summary)

Contributions are welcome. BrStream is licensed under the GPL-3.0-or-later and
its author, Anderson Marques, may also distribute it under a commercial license,
so **every contribution requires accepting the [CLA](CLA.md)**: add the
sentence *"I have read and accept the BrStream Contributor License Agreement,
version 1.0."* to your pull request description. Build with CMake, make sure
`ctest -L 'unit|integration|ui'` passes, follow the style of the surrounding
code, and add the SPDX header lines to new files. Native speakers are very
welcome to review the AI-made translations in `locales/`.
