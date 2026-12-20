# Instalação do BrStream

O BrStream é instalado pelo `deploy.sh` (não há pacote `.deb`). O mesmo comando
serve num sistema já instalado e dentro do chroot do live-build.

## Na máquina de desenvolvimento

```bash
./deploy.sh build      # compila em Release e deixa tudo em dist/
```

A pasta `dist/` é autocontida (`deploy.sh`, `deps.list`, `VERSION` e `root/`
com o binário e os arquivos). Ela pode ser copiada para qualquer lugar.

## Instalar: a pasta dist/ faz tudo sozinha

Dentro da `dist/` (ou de uma cópia dela em outra máquina ou no chroot):

```bash
sudo ./deploy.sh
```

Sem parâmetros, ele instala as dependências e o programa em `/usr/local` e
confere a instalação. Não compila nada: a `dist/` já traz o binário pronto.

## Na pasta do código: comandos explícitos

O `deploy.sh` da raiz do projeto pede um comando; sem comando, mostra a ajuda
e o próximo passo.

```bash
sudo ./deploy.sh install            # ou: sudo dist/deploy.sh install
sudo ./deploy.sh install --prefix /opt/brstream
./deploy.sh check                   # o que falta, sem mudar nada
sudo ./deploy.sh uninstall          # remove o que foi instalado; os dados dos usuários ficam
```

O log fica em `/var/log/brstream-deploy.log`. O manifesto do que foi instalado
fica em `<prefixo>/share/brstream/install-manifest.txt`. Atualizar é rodar o
`install` da versão nova: os arquivos que saíram da versão são removidos.

## Na ISO do Br OS (live-build)

1. `./deploy.sh build`
2. Copie `dist/` para `config/includes.chroot/opt/brstream-dist/` na árvore do live-build.
3. Copie `deploy/live-build/9500-brstream.hook.chroot` para `config/hooks/normal/`.
4. `lb build`. O hook instala o BrStream no chroot e apaga a cópia da `dist/`
   (o hook pode chamar só `/opt/brstream-dist/deploy.sh`, sem parâmetros).

Para testar o mesmo fluxo sem gerar a ISO: `sudo tools/test-chroot.sh`
(precisa do pacote `debootstrap`).
