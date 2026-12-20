#!/usr/bin/env bash
# SPDX-FileCopyrightText: 2026 Anderson Marques <amarqsouza@hotmail.com>
# SPDX-License-Identifier: GPL-3.0-or-later
#
# Aceite do deploy.sh (seção 18 / Fase 4), sem precisar de root de verdade: o
# script roda num user namespace (unshare -r), onde ele é "root", instalando num
# prefixo temporário, com o ambiente vazio (sem HOME, DISPLAY, XDG_*), um
# apt-get de mentira no PATH e a dist/ copiada para outro lugar (como dentro do
# chroot do live-build). Confere: install, install de novo (idêntico),
# atualização, check, uninstall (sem tocar nos dados do usuário nem no que já
# existia) e as recusas (sem root, sem dist/).
set -euo pipefail

root="$(dirname "$(dirname "$(readlink -f "$0")")")"
dist="$root/dist"
[[ -x "$dist/root/bin/brstream" ]] || { echo "FALHOU: rode ./deploy.sh build antes"; exit 1; }
command -v unshare >/dev/null || { echo "SKIP: sem unshare"; exit 77; }
unshare -r true 2>/dev/null || { echo "SKIP: user namespaces desligados"; exit 77; }

t="$(mktemp -d)"
trap 'rm -rf "$t"' EXIT
fails=0
ok() { printf 'ok   %s\n' "$1"; }
bad() { printf 'FALHOU %s\n' "$1"; fails=$((fails + 1)); }
check() { if eval "$2"; then ok "$1"; else bad "$1"; fi; }

# A dist/ copiada para longe do código (como em /opt dentro do chroot).
cp -a "$dist" "$t/dist"
# Sempre o deploy.sh e as listas atuais (a dist/ pode ser de um build anterior).
cp "$root/deploy.sh" "$t/dist/deploy.sh"
cp "$root/deploy/deps.list" "$root/deploy/VERSION" "$t/dist/"
echo "brstream-pacote-de-teste-inexistente" >>"$t/dist/deps.list"
mkdir -p "$t/bin"
cat >"$t/bin/apt-get" <<EOF
#!/bin/sh
echo "\$@" >>"$t/apt-calls.log"
exit 0
EOF
chmod +x "$t/bin/apt-get"
P="$t/prefix"
# Já existe um outro programa no prefixo: o BrStream não pode mexer nele.
mkdir -p "$P/share/applications" "$P/bin"
echo "[Desktop Entry]" >"$P/share/applications/outro.desktop"
echo "#!/bin/sh" >"$P/bin/outro"
# Dados de um usuário: o uninstall não pode apagar.
mkdir -p "$t/home/.local/share/brstream" "$t/home/.config/brstream"
echo "dados" >"$t/home/.local/share/brstream/brstream.db"
echo "cfg" >"$t/home/.config/brstream/brstream.conf"

# Ambiente vazio: só PATH e idioma.
run_root() { env -i PATH="$t/bin:/usr/sbin:/usr/bin:/sbin:/bin" LANG=C.UTF-8 BRSTREAM_DEPLOY_LOG="$t/deploy.log" unshare -r "$@"; }
state() { (cd "$P" && find . -printf '%p %m\n' | LC_ALL=C sort; find . -type f -exec md5sum {} + | LC_ALL=C sort); }

# ---- 1. install --------------------------------------------------------------------
check "install termina sem erro" "run_root '$t/dist/deploy.sh' install --prefix '$P' >'$t/out1' 2>&1"
check "binário instalado e executável" "[[ -x '$P/bin/brstream' ]]"
check "binário roda sem sessão gráfica" "env -i PATH=/usr/bin:/bin '$P/bin/brstream' --version | grep -q 'brstream 0.1'"
check "acha as traduções do prefixo" "env -i PATH=/usr/bin:/bin '$P/bin/brstream' --list-languages | grep -q '^pt_BR	100	.*$P/share/brstream/locales/'"
check ".desktop válido" "desktop-file-validate '$P/share/applications/brstream.desktop'"
check "ícones de 16 a 512 e SVG" "for s in 16 22 24 32 48 64 128 256 512; do [[ -f '$P/share/icons/hicolor/'\${s}x\${s}'/apps/brstream.png' ]] || exit 1; done; [[ -f '$P/share/icons/hicolor/scalable/apps/brstream.svg' ]]"
check "metainfo sem erros (só os avisos do ID/página)" \
  "! appstreamcli validate --no-net '$P/share/metainfo/brstream.metainfo.xml' 2>&1 | grep -E '^E:' && \
   [[ \$(appstreamcli validate --no-net '$P/share/metainfo/brstream.metainfo.xml' 2>&1 | grep -cE '^W:') -le 2 ]]"
check "manual, exemplos e modelo de tradução" "[[ -f '$P/share/brstream/manual/pal.md' && -f '$P/share/brstream/scripts/examples/hora-certa.pal' && -f '$P/share/brstream/locales/brstream_template.ts' ]]"
check "manifesto gravado" "[[ -f '$P/share/brstream/install-manifest.txt' ]]"
check "apt-get não interativo com a dependência que faltava" "grep -q 'install -y --no-install-recommends brstream-pacote-de-teste-inexistente' '$t/apt-calls.log'"
check "log gravado" "grep -q 'install 0.1' '$t/deploy.log'"
check "não tocou no outro programa" "[[ -f '$P/share/applications/outro.desktop' && -f '$P/bin/outro' ]]"
s1="$(state)"

# ---- 3. install de novo: mesmo estado, nada duplicado ---------------------------------
check "segundo install sem erro" "run_root '$t/dist/deploy.sh' install --prefix '$P' >'$t/out2' 2>&1"
s2="$(state)"
check "segundo install deixa tudo idêntico" "[[ \"\$s1\" == \"\$s2\" ]]"
check "manifesto sem linhas repetidas" "[[ \$(grep -c . '$P/share/brstream/install-manifest.txt') -eq \$(sort -u '$P/share/brstream/install-manifest.txt' | grep -c .) ]]"

# ---- atualização: o que saiu da versão nova é removido ---------------------------------
rm "$t/dist/root/share/brstream/scripts/examples/fila-minima.pal"
echo "WriteLn('novo');" >"$t/dist/root/share/brstream/scripts/examples/novo.pal"
check "install da versão nova" "run_root '$t/dist/deploy.sh' install --prefix '$P' >'$t/out3' 2>&1"
check "arquivo que saiu da versão foi removido" "[[ ! -e '$P/share/brstream/scripts/examples/fila-minima.pal' ]]"
check "arquivo novo instalado" "[[ -f '$P/share/brstream/scripts/examples/novo.pal' ]]"

# ---- check -----------------------------------------------------------------------------
check "check aponta a dependência que falta" "! '$t/dist/deploy.sh' check --prefix '$P' >'$t/out4' 2>&1 && grep -q 'brstream-pacote-de-teste-inexistente' '$t/out4'"
sed -i '/brstream-pacote-de-teste-inexistente/d' "$t/dist/deps.list"
check "check passa com tudo instalado (sem root)" "'$t/dist/deploy.sh' check --prefix '$P' >'$t/out5' 2>&1"
rm "$P/share/brstream/manual/pal.md"
check "check acha arquivo apagado" "! '$t/dist/deploy.sh' check --prefix '$P' >'$t/out6' 2>&1 && grep -q 'pal.md' '$t/out6'"

# ---- 4. uninstall ----------------------------------------------------------------------
check "uninstall sem erro" "run_root '$t/dist/deploy.sh' uninstall --prefix '$P' >'$t/out7' 2>&1"
check "nenhum arquivo do BrStream sobrou" "[[ -z \$(cd '$P' && find . -name '*brstream*') ]]"
check "pastas criadas pelo install sumiram" "[[ ! -d '$P/share/brstream' && ! -d '$P/share/icons' && ! -d '$P/share/metainfo' ]]"
check "o que já existia ficou" "[[ -f '$P/share/applications/outro.desktop' && -f '$P/bin/outro' ]]"
check "dados do usuário intactos" "[[ \$(cat '$t/home/.local/share/brstream/brstream.db') == dados && \$(cat '$t/home/.config/brstream/brstream.conf') == cfg ]]"
check "uninstall sem instalação dá erro" "! run_root '$t/dist/deploy.sh' uninstall --prefix '$P' >/dev/null 2>&1"

# ---- recusas ---------------------------------------------------------------------------
check "sem root: recusa e não instala nada" "! '$t/dist/deploy.sh' install --prefix '$t/p2' >'$t/out8' 2>&1 && grep -q 'rode como root' '$t/out8' && [[ ! -e '$t/p2' ]]"
mkdir -p "$t/sem-dist"
cp "$root/deploy.sh" "$t/sem-dist/"
cp "$root/deploy/deps.list" "$root/deploy/VERSION" "$t/sem-dist/"
check "sem dist/: pede o build" "! run_root '$t/sem-dist/deploy.sh' install --prefix '$t/p3' >'$t/out9' 2>&1 && grep -q 'deploy.sh build' '$t/out9'"
check "build como root é recusado" "! run_root '$root/deploy.sh' build >'$t/out10' 2>&1 && grep -q 'usuário comum' '$t/out10'"
check "sem comando e sem root: pede sudo ./deploy.sh" "! '$t/dist/deploy.sh' >'$t/out11' 2>&1 && grep -q 'sudo .*deploy.sh\$' '$t/out11'"
check "sem comando numa dist copiada: instala tudo e confere" "run_root '$t/dist/deploy.sh' --prefix '$t/p4' >'$t/out12' 2>&1 && [[ -x '$t/p4/bin/brstream' ]] && grep -q 'Executável / executable: brstream' '$t/out12'"
check "sem comando na pasta do código: mostra a ajuda e o próximo passo, sem instalar" "! run_root '$root/deploy.sh' --prefix '$t/p5' >'$t/out13' 2>&1 && grep -q 'Próximo passo' '$t/out13' && [[ ! -e '$t/p5' ]]"
check "--help mostra os comandos" "'$t/dist/deploy.sh' --help | grep -q 'instala tudo'"
check "prefixo relativo é recusado" "! run_root '$t/dist/deploy.sh' install --prefix relativo >/dev/null 2>&1"
check "o script não chama systemctl nem sudo" "! grep -nE '^[^#]*\b(systemctl|sudo [a-z])' '$root/deploy.sh' | grep -v 'say\|die\|printf\|echo\|cat <<'"
check "o script não usa HOME/DISPLAY/XDG" "! grep -vE '^[[:space:]]*#' '$root/deploy.sh' | grep -nE '\\\$(HOME|DISPLAY|XDG_)'"

echo
if [[ $fails -eq 0 ]]; then echo "PASSOU"; else echo "FALHOU: $fails"; exit 1; fi
