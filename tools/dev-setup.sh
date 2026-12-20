#!/usr/bin/env bash
# Prepara a máquina de desenvolvimento do BrStream. Rodar como root.
# Instala as dependências de compilação, o pipewire-jack (execução) e as
# ferramentas de teste (icecast2, fdkaac, qpwgraph).
set -euo pipefail
here="$(dirname "$(readlink -f "$0")")"
root="$(dirname "$here")"
if [[ $EUID -ne 0 ]]; then
  echo "Rode como root / run as root." >&2
  exit 1
fi
export DEBIAN_FRONTEND=noninteractive
mapfile -t pkgs < <(grep -vE '^\s*(#|$)' "$root/deploy/build-deps.list")
apt-get update
apt-get install -y --no-install-recommends "${pkgs[@]}" \
  pipewire-jack icecast2 fdkaac qpwgraph debootstrap appstream desktop-file-utils
# Os testes sobem um Icecast próprio em 127.0.0.1. O serviço do sistema,
# instalado com a senha padrão "hackme" e aberto na rede, fica desligado.
if command -v systemctl >/dev/null 2>&1; then
  systemctl disable --now icecast2 2>/dev/null || true
fi
echo "OK: dependências instaladas."
