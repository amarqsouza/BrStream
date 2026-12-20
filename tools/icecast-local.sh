#!/usr/bin/env bash
# SPDX-FileCopyrightText: 2026 Anderson Marques <amarqsouza@hotmail.com>
# SPDX-License-Identifier: GPL-3.0-or-later
# Icecast só neste computador, para testar a transmissão do BrStream sem root
# e sem ligar o serviço do sistema. Ninguém da rede alcança. Ctrl+C para.
#
#   tools/icecast-local.sh             porta 8000, senha guardada entre as execuções
#   tools/icecast-local.sh -p 8100     outra porta (a seguinte também é usada, pelo SHOUTcast v1)
#   tools/icecast-local.sh -s SENHA    troca a senha guardada
set -euo pipefail

port=8000
newpass=""
usage() { sed -n '3,8p' "$0" | sed -E 's/^# ?//'; }
while getopts "p:s:h" o; do
  case "$o" in
    p) port="$OPTARG" ;;
    s) newpass="$OPTARG" ;;
    h) usage; exit 0 ;;
    *) usage >&2; exit 2 ;;
  esac
done

if [[ $EUID -eq 0 ]]; then
  echo "Rode como usuário comum, não como root (o Icecast se recusa a rodar como root)." >&2
  exit 1
fi
if ! command -v icecast2 >/dev/null; then
  echo "O icecast2 não está instalado: sudo apt install icecast2" >&2
  exit 1
fi
if ! [[ "$port" =~ ^[0-9]+$ ]] || ((port < 1024 || port > 65534)); then
  echo "Porta inválida: $port (use de 1024 a 65534)." >&2
  exit 2
fi
if command -v ss >/dev/null; then
  for p in "$port" $((port + 1)); do
    if ss -Hltn "sport = :$p" | grep -q .; then
      echo "A porta $p já está em uso (outro Icecast rodando?). Escolha outra com -p, ex.: -p 8100" >&2
      exit 1
    fi
  done
fi

# Configuração, senha e registros ficam aqui, só para o seu usuário.
state="${XDG_STATE_HOME:-$HOME/.local/state}/brstream/icecast-local"
umask 077
mkdir -p "$state/log"
passfile="$state/senha"
if [[ -n "$newpass" ]]; then
  if ! [[ "$newpass" =~ ^[A-Za-z0-9._-]+$ ]]; then
    echo "Use só letras, números, ponto, hífen ou sublinhado na senha." >&2
    exit 2
  fi
  printf '%s\n' "$newpass" >"$passfile"
elif [[ ! -s "$passfile" ]]; then
  od -An -N5 -tx1 /dev/urandom | tr -d ' \n' >"$passfile"
  echo >>"$passfile"
fi
pass="$(head -n1 "$passfile")"

# O "localhost" do BrStream pode virar ::1, então escuta também no IPv6 local.
v6=""
if grep -qs '^0\{31\}1 ' /proc/net/if_inet6; then
  v6="<listen-socket><port>$port</port><bind-address>::1</bind-address><shoutcast-mount>/shoutcast</shoutcast-mount></listen-socket>"
fi
cat >"$state/icecast.xml" <<EOF
<icecast>
  <location>Este computador</location><admin>brstream@localhost</admin>
  <limits><clients>20</clients><sources>8</sources><queue-size>524288</queue-size>
    <client-timeout>30</client-timeout><header-timeout>15</header-timeout>
    <source-timeout>10</source-timeout><burst-size>65535</burst-size></limits>
  <authentication><source-password>$pass</source-password><relay-password>$pass</relay-password>
    <admin-user>admin</admin-user><admin-password>$pass</admin-password></authentication>
  <hostname>127.0.0.1</hostname>
  <listen-socket><port>$port</port><bind-address>127.0.0.1</bind-address><shoutcast-mount>/shoutcast</shoutcast-mount></listen-socket>
  $v6
  <fileserve>1</fileserve>
  <paths><basedir>$state</basedir><logdir>$state/log</logdir><webroot>/usr/share/icecast2/web</webroot>
    <adminroot>/usr/share/icecast2/admin</adminroot><pidfile>$state/icecast.pid</pidfile></paths>
  <logging><accesslog>access.log</accesslog><errorlog>error.log</errorlog><loglevel>3</loglevel>
    <logsize>2000</logsize><logarchive>0</logarchive></logging>
  <security><chroot>0</chroot></security>
</icecast>
EOF

ice=""
mon=""
cleanup() {
  trap - EXIT INT TERM
  if [[ -n "$mon" ]]; then kill "$mon" 2>/dev/null || true; fi
  if [[ -n "$ice" ]]; then
    kill "$ice" 2>/dev/null || true
    wait "$ice" 2>/dev/null || true
    echo
    echo "Icecast parado."
  fi
}
trap cleanup EXIT
trap 'exit 0' INT TERM

# Se este script for morto à força (kill -9), o Icecast morre junto.
guard=()
if command -v setpriv >/dev/null; then guard=(setpriv --pdeathsig TERM --); fi
"${guard[@]}" icecast2 -c "$state/icecast.xml" >"$state/log/icecast.out" 2>&1 &
ice=$!
up=0
for _ in $(seq 50); do
  kill -0 "$ice" 2>/dev/null || break
  if (exec 3<>"/dev/tcp/127.0.0.1/$port") 2>/dev/null; then
    up=1
    break
  fi
  sleep 0.1
done
if [[ $up -eq 0 ]]; then
  echo "O Icecast não subiu. Últimas linhas do registro:" >&2
  tail -n 5 "$state/log/error.log" "$state/log/icecast.out" >&2 2>/dev/null || true
  exit 1
fi

cat <<EOF
Icecast no ar só neste computador, na porta $port. Ctrl+C para parar.

No BrStream, painel Encoders → Adicionar…
  Tipo de servidor   Icecast 2
  Servidor           localhost
  Porta              $port
  Mountpoint         /live     (outro encoder ao mesmo tempo: outro nome, ex.: /aac)
  Usuário            source
  Senha              $pass
Depois clique em Iniciar todos (ou selecione o encoder e clique em Iniciar).

Para ouvir:          vlc http://127.0.0.1:$port/live
Página do Icecast:   http://127.0.0.1:$port/status.xsl   (administração em /admin/: usuário admin, a mesma senha)
SHOUTcast v1:        mesmo servidor, porta $port e senha; ouvir em http://127.0.0.1:$port/shoutcast

A senha fica em $passfile (troque com -s).
Registros: $state/log

EOF

# Mostra quando uma transmissão chega ou cai, os ouvintes e a música no ar.
ICECAST_LOCAL_PASS="$pass" python3 -I - "$port" <<'EOF' &
import base64, os, sys, time, urllib.request
import xml.etree.ElementTree as ET

port, pw = sys.argv[1], os.environ["ICECAST_LOCAL_PASS"]
req = urllib.request.Request(f"http://127.0.0.1:{port}/admin/stats",
                             headers={"Authorization": "Basic " + base64.b64encode(f"admin:{pw}".encode()).decode()})
kinds = {"audio/mpeg": "MP3", "audio/aac": "AAC", "audio/aacp": "HE-AAC", "application/ogg": "Ogg"}

def say(msg):
    print(time.strftime("%H:%M:%S"), msg, flush=True)

prev = {}
parent = os.getppid()
while os.getppid() == parent:  # o script saiu: sai também
    time.sleep(2)
    try:
        root = ET.fromstring(urllib.request.urlopen(req, timeout=3).read())
    except Exception:
        continue
    cur = {}
    for s in root.findall("source"):
        get = lambda k: (s.findtext(k) or "").strip()
        rate = get("bitrate") or get("ice-bitrate")
        if not rate:
            for kv in get("audio_info").split(";"):
                if kv.startswith("bitrate="):
                    rate = kv[len("bitrate="):]
        cur[s.get("mount")] = {"listeners": int(get("listeners") or 0), "type": get("server_type"),
                               "rate": rate, "title": get("title")}
    for m, c in cur.items():
        p = prev.get(m)
        if p is None:
            fmt = kinds.get(c["type"], c["type"] or "formato desconhecido")
            say(f"{m}: transmissão chegou ({fmt}{', ' + c['rate'] + ' kbps' if c['rate'] else ''})"
                f" — ouça em http://127.0.0.1:{port}{m}")
        if c["title"] and (p is None or c["title"] != p["title"]):
            say(f"{m}: no ar: {c['title']}")
        if p is not None and c["listeners"] != p["listeners"]:
            n = c["listeners"]
            say(f"{m}: {n} ouvinte{'s' if n != 1 else ''}")
    for m in prev.keys() - cur.keys():
        say(f"{m}: transmissão caiu")
    prev = cur
EOF
mon=$!

set +e
wait "$ice"
rc=$?
set -e
ice=""
echo "O Icecast parou sozinho (código $rc). Últimas linhas do registro:" >&2
tail -n 5 "$state/log/error.log" >&2 || true
exit 1
