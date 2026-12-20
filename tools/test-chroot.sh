#!/usr/bin/env bash
# SPDX-FileCopyrightText: 2026 Anderson Marques <amarqsouza@hotmail.com>
# SPDX-License-Identifier: GPL-3.0-or-later
#
# BrStream — aceite do deploy.sh dentro de um chroot (Fase 4, item 2), como o
# live-build faz: um Debian trixie mínimo (debootstrap), a dist/ copiada para
# /opt/brstream-dist e o deploy.sh rodado lá dentro, sem systemd, sem sessão
# gráfica e sem usuário. Roda como root na máquina de desenvolvimento:
#
#   ./deploy.sh build                # como usuário comum, antes
#   sudo tools/test-chroot.sh        # baixa ~150 MB na primeira vez
#
# O chroot fica em /var/tmp/brstream-chroot (reaproveitado nas próximas vezes;
# apague com --clean).
set -euo pipefail

here="$(dirname "$(readlink -f "$0")")"
root="$(dirname "$here")"
dir=/var/tmp/brstream-chroot
mirror=http://deb.debian.org/debian

[[ $EUID -eq 0 ]] || { echo "Rode como root: sudo $0" >&2; exit 2; }
if [[ "${1:-}" == "--clean" ]]; then
  rm -rf "$dir"
  echo "Removido: $dir"
  exit 0
fi
[[ -x "$root/dist/root/bin/brstream" ]] || { echo "Rode antes (como usuário comum): ./deploy.sh build" >&2; exit 2; }
command -v debootstrap >/dev/null || { echo "Falta o debootstrap: apt-get install debootstrap" >&2; exit 2; }

if [[ ! -x "$dir/usr/bin/apt-get" ]]; then
  echo "== Criando o chroot trixie em $dir"
  debootstrap --variant=minbase trixie "$dir" "$mirror"
fi

mounted=()
cleanup() {
  for ((i = ${#mounted[@]} - 1; i >= 0; i--)); do umount -l "${mounted[$i]}" 2>/dev/null || true; done
}
trap cleanup EXIT
for m in proc sys dev dev/pts; do
  mountpoint -q "$dir/$m" || { mount --bind "/$m" "$dir/$m"; mounted+=("$dir/$m"); }
done
cp /etc/resolv.conf "$dir/etc/resolv.conf"

rm -rf "$dir/opt/brstream-dist"
mkdir -p "$dir/opt"
cp -a "$root/dist" "$dir/opt/brstream-dist"
cp "$root/deploy.sh" "$dir/opt/brstream-dist/deploy.sh"
cp "$root/deploy/deps.list" "$root/deploy/VERSION" "$dir/opt/brstream-dist/"

# Dentro do chroot: ambiente vazio, como num hook do live-build.
in_chroot() { chroot "$dir" /usr/bin/env -i PATH=/usr/sbin:/usr/bin:/sbin:/bin LANG=C.UTF-8 "$@"; }
fails=0
step() {
  local name="$1"
  shift
  if "$@"; then echo "ok   $name"; else echo "FALHOU $name"; fails=$((fails + 1)); fi
}
state() { (cd "$dir/usr/local" && find . -printf '%p %m\n' | LC_ALL=C sort; find . -type f -exec md5sum {} + | LC_ALL=C sort); }

in_chroot apt-get update -q >/dev/null
step "install no chroot (sem parâmetros)" in_chroot /opt/brstream-dist/deploy.sh
step "o programa roda no chroot (sem sessão gráfica)" in_chroot /usr/local/bin/brstream --version
step "acha as traduções instaladas" sh -c "chroot '$dir' /usr/bin/env -i PATH=/usr/bin:/bin LANG=C.UTF-8 /usr/local/bin/brstream --list-languages | grep -q '/usr/local/share/brstream/locales/brstream_pt_BR.ts'"
step "check passa" in_chroot /opt/brstream-dist/deploy.sh check
s1="$(state)"
step "install de novo" in_chroot /opt/brstream-dist/deploy.sh install
s2="$(state)"
step "estado idêntico depois do segundo install" test "$s1" == "$s2"
step "log em /var/log" test -s "$dir/var/log/brstream-deploy.log"
step "uninstall" in_chroot /opt/brstream-dist/deploy.sh uninstall
step "nada do BrStream sobrou em /usr/local" sh -c "! find '$dir/usr/local' -name '*brstream*' | grep -q ."
# Deixa instalado no fim, como ficaria na ISO.
step "install final" in_chroot /opt/brstream-dist/deploy.sh

echo
if [[ $fails -eq 0 ]]; then echo "PASSOU (chroot em $dir)"; else echo "FALHOU: $fails"; exit 1; fi
