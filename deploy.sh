#!/usr/bin/env bash
# SPDX-FileCopyrightText: 2026 Anderson Marques <amarqsouza@hotmail.com>
# SPDX-License-Identifier: GPL-3.0-or-later
#
# BrStream — instalação (seção 18 da especificação).
#
#   sudo dist/deploy.sh               dentro da dist/: instala tudo, sem parâmetros
#   ./deploy.sh build                 compila (Release) e deixa tudo pronto em dist/
#   sudo ./deploy.sh install          dependências (apt) + cópia para o prefixo
#   sudo ./deploy.sh uninstall        remove o que o install copiou (pelo manifesto)
#   ./deploy.sh check                 confere dependências e instalação, sem mudar nada
#   ./deploy.sh --version             versão que será instalada
#   opção: --prefix DIR (padrão /usr/local)
#
# Funciona igual num sistema instalado e dentro do chroot do live-build: não usa
# $HOME, $DISPLAY nem D-Bus, não chama systemctl, não pergunta nada e descobre a
# própria pasta. dist/ é autocontida: pode ser copiada inteira para o chroot e o
# deploy.sh de dentro dela instala.
set -euo pipefail

here="$(dirname "$(readlink -f "$0")")"
PREFIX=/usr/local
LOG="${BRSTREAM_DEPLOY_LOG:-/var/log/brstream-deploy.log}"
export DEBIAN_FRONTEND=noninteractive
export LC_ALL=C.UTF-8
# update-desktop-database, gtk-update-icon-cache etc. ficam em sbin, que nem todo PATH tem.
export PATH="$PATH:/usr/local/sbin:/usr/sbin:/sbin"

# ---- mensagens (português / inglês) ----------------------------------------------
log() {
  local line
  line="$(date '+%Y-%m-%d %H:%M:%S') $*"
  if [[ -n "${LOG_READY:-}" ]]; then
    printf '%s\n' "$line" >>"$LOG" 2>/dev/null || true
  fi
}
say() { printf '%s\n   %s\n' "$1" "$2"; log "$1 | $2"; }
warn() { printf 'AVISO: %s\n   WARNING: %s\n' "$1" "$2" >&2; log "AVISO: $1 | $2"; }
die() {
  printf 'ERRO: %s\n   ERROR: %s\n' "$1" "$2" >&2
  log "ERRO: $1 | $2"
  exit 1
}
trap 'rc=$?; if [[ $rc -ne 0 ]]; then log "falhou com código $rc / failed with code $rc"; fi' EXIT

usage() {
  cat <<EOF
BrStream ${VERSION:-} — instalação / installation

Uso / usage: $0 <comando> [--prefix DIR]

  build       compila em Release e prepara dist/ (como usuário comum, não root)
              builds in Release and prepares dist/ (as a regular user, not root)
  install     instala as dependências e o programa (como root)
              installs the dependencies and the program (as root)
  check       confere dependências e instalação, sem mudar nada
              checks dependencies and installation, changing nothing
  uninstall   remove o programa; os dados dos usuários ficam (como root)
              removes the program; user data is kept (as root)
  --version   versão que será instalada / version to be installed

  --prefix DIR   pasta de instalação (padrão /usr/local) / install prefix (default /usr/local)

Dentro da pasta dist/ (gerada pelo build), "sudo ./deploy.sh" sem parâmetros instala tudo.
Inside the dist/ folder (made by build), "sudo ./deploy.sh" with no parameters installs everything.
EOF
}

# A ajuda e o próximo passo provável, pelo estado atual (deploy.sh da raiz sem comando).
next_step() {
  usage
  if [[ -z "${DIST:-}" ]] || dist_outdated; then
    printf '\nPróximo passo / next step: %s build   (sem sudo / without sudo)\n' "$0"
  elif [[ ! -f "$MANIFEST" ]]; then
    printf '\nPróximo passo / next step: sudo %s install\n' "$0"
  else
    printf '\nJá instalado em %s / already installed in %s: %s check\n' "$PREFIX" "$PREFIX" "$0"
  fi
}

# ---- argumentos ------------------------------------------------------------------
cmd=""
while [[ $# -gt 0 ]]; do
  case "$1" in
    install|uninstall|check|build) cmd="$1" ;;
    --version|-v) cmd="version" ;;
    --prefix) shift; [[ $# -gt 0 ]] || die "--prefix precisa de uma pasta" "--prefix needs a directory"; PREFIX="$1" ;;
    --prefix=*) PREFIX="${1#--prefix=}" ;;
    -h|--help) cmd="help" ;;
    *) usage >&2; die "opção desconhecida: $1" "unknown option: $1" ;;
  esac
  shift
done
PREFIX="${PREFIX%/}"
[[ "$PREFIX" == /* ]] || die "o prefixo precisa ser um caminho absoluto: $PREFIX" "the prefix must be an absolute path: $PREFIX"

# ---- onde estão os arquivos ------------------------------------------------------
# Rodando do código-fonte: dist/ ao lado. Rodando de dentro de uma dist/ copiada: aqui mesmo.
if [[ -x "$here/dist/root/bin/brstream" ]]; then
  DIST="$here/dist"
elif [[ -x "$here/root/bin/brstream" ]]; then
  DIST="$here"
else
  DIST=""
fi
find_file() { # primeiro que existir
  local f
  for f in "$@"; do [[ -f "$f" ]] && { printf '%s\n' "$f"; return 0; }; done
  return 1
}
VERSION_FILE="$(find_file "$here/VERSION" "$here/deploy/VERSION" "${DIST:+$DIST/VERSION}" || true)"
DEPS_FILE="$(find_file "$here/deps.list" "$here/deploy/deps.list" "${DIST:+$DIST/deps.list}" || true)"
VERSION="$( [[ -n "$VERSION_FILE" ]] && tr -d ' \n' <"$VERSION_FILE" || echo "?")"
SHARE="$PREFIX/share/brstream"
MANIFEST="$SHARE/install-manifest.txt"
# Sem comando: dentro da dist/ (sem o código-fonte ao lado) instala tudo; na
# pasta do código, mostra a ajuda com o próximo passo.
if [[ -z "$cmd" ]]; then
  if [[ -f "$here/CMakeLists.txt" ]]; then
    cmd="help-next"
  else
    cmd="auto"
  fi
fi

need_root() {
  local again="sudo $0"
  [[ "$cmd" == auto ]] || again+=" $cmd"
  [[ "$(id -u)" -eq 0 ]] || die "rode como root (ou com sudo): $again" "run as root (or with sudo): $again"
  mkdir -p "$(dirname "$LOG")" 2>/dev/null || true
  if touch "$LOG" 2>/dev/null; then LOG_READY=1; else warn "não consegui escrever o log em $LOG" "cannot write the log at $LOG"; fi
  log "=== $cmd $VERSION prefixo=$PREFIX ==="
}

# Lê o deps.list: linhas sem comentário; "a | b" = alternativas.
read_deps() {
  [[ -n "$DEPS_FILE" ]] || die "deps.list não encontrado" "deps.list not found"
  sed -e 's/#.*//' -e 's/^[[:space:]]*//' -e 's/[[:space:]]*$//' "$DEPS_FILE" | grep -v '^$' || true
}
installed() { dpkg-query -W -f='${Status}' "$1" 2>/dev/null | grep -q '^install ok installed$'; }
# Imprime o pacote a instalar para cada dependência que falta.
missing_deps() {
  local line alt ok first
  while IFS= read -r line; do
    ok=0
    first=""
    IFS='|' read -ra alts <<<"$line"
    for alt in "${alts[@]}"; do
      alt="$(echo "$alt" | tr -d '[:space:]')"
      [[ -z "$first" ]] && first="$alt"
      if installed "$alt"; then ok=1; break; fi
    done
    [[ $ok -eq 1 ]] || printf '%s\n' "$first"
  done < <(read_deps)
}

update_caches() {
  if command -v update-desktop-database >/dev/null && [[ -d "$PREFIX/share/applications" ]]; then
    update-desktop-database -q "$PREFIX/share/applications" 2>/dev/null ||
      warn "update-desktop-database falhou" "update-desktop-database failed"
  fi
  if command -v gtk-update-icon-cache >/dev/null && [[ -d "$PREFIX/share/icons/hicolor" ]]; then
    gtk-update-icon-cache -q -f -t "$PREFIX/share/icons/hicolor" 2>/dev/null ||
      warn "gtk-update-icon-cache falhou" "gtk-update-icon-cache failed"
  fi
  if command -v update-mime-database >/dev/null && [[ -d "$PREFIX/share/mime/packages" ]]; then
    update-mime-database "$PREFIX/share/mime" 2>/dev/null || warn "update-mime-database falhou" "update-mime-database failed"
  fi
}

# ---- comandos --------------------------------------------------------------------
do_version() { printf 'BrStream %s\n' "$VERSION"; }

do_build() {
  local src="$here" bdir="$here/build-release"
  [[ "$(id -u)" -ne 0 ]] || die "rode o build como usuário comum (sem sudo): os arquivos de compilação ficariam do root" \
                                 "run build as a regular user (without sudo): the build files would belong to root"
  [[ -f "$src/CMakeLists.txt" ]] || die "build só roda na pasta do código-fonte" "build only runs from the source tree"
  say "== Compilando o BrStream $VERSION (Release)" "== Building BrStream $VERSION (Release)"
  cmake -S "$src" -B "$bdir" -DCMAKE_BUILD_TYPE=Release -DCMAKE_INSTALL_PREFIX="$PREFIX" -DBRS_DEV_LOCALES=OFF >/dev/null
  cmake --build "$bdir" -j"${BRSTREAM_BUILD_JOBS:-$(nproc)}" --target brstream brs_icons
  rm -rf "$here/dist"
  mkdir -p "$here/dist"
  # Só o necessário para rodar: o binário e os arquivos de share/ (sem os testes).
  cmake --install "$bdir" --prefix "$here/dist/root" >/dev/null
  rm -rf "$here/dist/root/include" "$here/dist/root/lib"
  cp "$here/deploy.sh" "$here/dist/deploy.sh"
  cp "$here/deploy/deps.list" "$here/dist/deps.list"
  cp "$here/deploy/VERSION" "$here/dist/VERSION"
  chmod 755 "$here/dist/deploy.sh"
  say "Pronto: $here/dist ($(find "$here/dist/root" -type f | wc -l) arquivos)" \
      "Done: $here/dist ($(find "$here/dist/root" -type f | wc -l) files)"
}

do_install() {
  need_root
  [[ -n "$DIST" ]] || die "não achei o binário pronto em dist/. Rode antes: ./deploy.sh build" \
                         "prebuilt binary not found in dist/. Run first: ./deploy.sh build"
  say "== Instalando o BrStream $VERSION em $PREFIX" "== Installing BrStream $VERSION into $PREFIX"

  # 1. Dependências de execução.
  mapfile -t need < <(missing_deps)
  if [[ ${#need[@]} -gt 0 ]]; then
    say "Instalando dependências: ${need[*]}" "Installing dependencies: ${need[*]}"
    local aptlog=/dev/null
    [[ -n "${LOG_READY:-}" ]] && aptlog="$LOG"
    if ! apt-get install -y --no-install-recommends "${need[@]}" >>"$aptlog" 2>&1; then
      say "Atualizando a lista de pacotes e tentando de novo" "Updating the package lists and trying again"
      apt-get update >>"$aptlog" 2>&1 || true
      apt-get install -y --no-install-recommends "${need[@]}" >>"$aptlog" 2>&1 ||
        die "o apt-get não conseguiu instalar: ${need[*]}" "apt-get could not install: ${need[*]}"
    fi
  else
    say "Dependências já instaladas" "Dependencies already installed"
  fi

  # 2. Cópia dos arquivos, registrando cada destino no manifesto.
  local old_manifest="" tmp rel dst dir
  if [[ -f "$MANIFEST" ]]; then
    old_manifest="$(mktemp)"
    cp "$MANIFEST" "$old_manifest"
  fi
  tmp="$(mktemp)"
  # Pastas criadas por instalações anteriores continuam sendo nossas.
  [[ -n "$old_manifest" ]] && grep '^D ' "$old_manifest" >>"$tmp" || true
  while IFS= read -r rel; do
    dst="$PREFIX/$rel"
    dir="$(dirname "$dst")"
    # Registra as pastas que este install criou (para o uninstall remover se ficarem vazias).
    local d="$dir" created=()
    while [[ "$d" != "$PREFIX" && "$d" != "/" && ! -d "$d" ]]; do
      created+=("$d")
      d="$(dirname "$d")"
    done
    for d in "${created[@]}"; do printf 'D %s\n' "$d" >>"$tmp"; done
    if [[ "$rel" == bin/* ]]; then
      install -D -m 0755 "$DIST/root/$rel" "$dst"
    else
      install -D -m 0644 "$DIST/root/$rel" "$dst"
    fi
    printf 'F %s\n' "$dst" >>"$tmp"
  done < <(cd "$DIST/root" && find . -type f | sed 's#^\./##' | LC_ALL=C sort)
  mkdir -p "$SHARE"
  printf 'F %s\n' "$MANIFEST" >>"$tmp"
  LC_ALL=C sort -u "$tmp" -o "$tmp"

  # 3. Atualização: arquivos da versão anterior que a nova não tem mais saem.
  if [[ -n "$old_manifest" ]]; then
    while IFS= read -r line; do
      [[ "$line" == F\ * ]] || continue
      local f="${line#F }"
      grep -qxF "F $f" "$tmp" || { rm -f "$f"; log "removido (não existe mais): $f"; }
    done <"$old_manifest"
    rm -f "$old_manifest"
  fi
  {
    echo "# BrStream $VERSION — arquivos instalados (F) e pastas criadas (D) / installed files and created directories"
    cat "$tmp"
  } >"$MANIFEST"
  chmod 0644 "$MANIFEST"
  rm -f "$tmp"

  # 4. Caches do desktop (só se as ferramentas existirem; falha vira aviso).
  update_caches
  say "BrStream $VERSION instalado ($(grep -c '^F ' "$MANIFEST") arquivos)" \
      "BrStream $VERSION installed ($(grep -c '^F ' "$MANIFEST") files)"
}

do_uninstall() {
  need_root
  [[ -f "$MANIFEST" ]] || die "o BrStream não está instalado em $PREFIX (sem manifesto)" \
                              "BrStream is not installed in $PREFIX (no manifest)"
  say "== Removendo o BrStream de $PREFIX" "== Removing BrStream from $PREFIX"
  local n=0 line list
  # O manifesto lista a si mesmo: trabalha numa cópia.
  list="$(mktemp)"
  cp "$MANIFEST" "$list"
  while IFS= read -r line; do
    [[ "$line" == F\ * ]] || continue
    rm -f "${line#F }" && n=$((n + 1))
  done <"$list"
  # Pastas que o install criou, das mais fundas para as mais rasas, só se vazias
  # (os caches que as ferramentas do desktop geraram nelas também saem).
  { grep '^D ' "$list" || true; } | sed 's/^D //' | awk '{ print length, $0 }' | sort -rn | cut -d' ' -f2- |
    while IFS= read -r d; do
      rm -f "$d/icon-theme.cache" "$d/mimeinfo.cache"
      rmdir "$d" 2>/dev/null || true
    done
  rm -f "$list"
  rmdir "$SHARE" 2>/dev/null || true
  update_caches
  say "Removidos $n arquivos. Os dados dos usuários e as dependências ficaram." \
      "Removed $n files. User data and dependencies were kept."
}

do_check() {
  local problems=0
  printf 'BrStream %s — prefixo / prefix %s\n' "$VERSION" "$PREFIX"
  mapfile -t need < <(missing_deps)
  if [[ ${#need[@]} -gt 0 ]]; then
    printf 'Faltam dependências / missing dependencies: %s\n' "${need[*]}"
    problems=$((problems + 1))
  else
    printf 'Dependências: ok / dependencies: ok\n'
  fi
  if [[ -f "$MANIFEST" ]]; then
    local miss=0 line
    while IFS= read -r line; do
      [[ "$line" == F\ * ]] || continue
      [[ -e "${line#F }" ]] || { printf 'Falta / missing: %s\n' "${line#F }"; miss=$((miss + 1)); }
    done <"$MANIFEST"
    if [[ $miss -eq 0 ]]; then
      printf 'Instalação: %s arquivos ok / installation: %s files ok\n' "$(grep -c '^F ' "$MANIFEST")" "$(grep -c '^F ' "$MANIFEST")"
      local v
      if v="$("$PREFIX/bin/brstream" --version 2>/dev/null)"; then
        printf 'Executável / executable: %s\n' "$v"
      else
        printf 'O executável não roda / the executable does not run: %s\n' "$PREFIX/bin/brstream"
        problems=$((problems + 1))
      fi
    else
      problems=$((problems + 1))
    fi
  else
    printf 'Não instalado em %s / not installed in %s\n' "$PREFIX" "$PREFIX"
    problems=$((problems + 1))
  fi
  if [[ -z "$DIST" ]]; then
    printf 'Sem dist/ pronta (rode ./deploy.sh build) / no prebuilt dist/ (run ./deploy.sh build)\n'
  fi
  [[ $problems -eq 0 ]]
}

# A dist/ está faltando ou é mais velha que o código (src, traduções, ícones, manual, scripts)?
dist_outdated() {
  [[ -x "$here/dist/root/bin/brstream" ]] || return 0
  [[ -n "$(find "$here/src" "$here/locales" "$here/data" "$here/docs" "$here/scripts" "$here/CMakeLists.txt" \
          "$here/deploy/VERSION" -newer "$here/dist/root/bin/brstream" -type f -print -quit 2>/dev/null)" ]]
}

# dist/deploy.sh sem parâmetros: instala e confere.
do_auto() {
  do_install
  echo
  do_check || warn "a conferência final achou problemas (veja acima)" "the final check found problems (see above)"
}

case "$cmd" in
  auto) do_auto ;;
  help) usage ;;
  help-next) next_step; exit 2 ;;
  version) do_version ;;
  build) do_build ;;
  install) do_install ;;
  uninstall) do_uninstall ;;
  check) do_check ;;
esac
