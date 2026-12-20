#!/usr/bin/env bash
# SPDX-FileCopyrightText: 2026 Anderson Marques <amarqsouza@hotmail.com>
# SPDX-License-Identifier: GPL-3.0-or-later
#
# BrStream — teste de longa duração (seção 17) / long-running soak test.
#
# Roda o programa de verdade (--headless) por N horas, tocando uma pasta de
# 200 músicas com crossfade, transmitindo para um Icecast próprio em 127.0.0.1,
# com um ouvinte conectado. No meio do teste o Icecast é reiniciado. No fim,
# confere: nenhum underrun, nenhum silêncio no ar, memória estável (< 50 MB) e
# reconexão depois de reiniciar o Icecast (aceite da Fase 0).
# Com -e, transmite com 3 encoders ao mesmo tempo (MP3 128, AAC-LC 96 e
# HE-AAC 48 — este se o fdkaac estiver instalado), cada um com seu ouvinte, e
# confere cada encoder (aceite da Fase 2).
#
# Uso: tests/soak.sh [-H horas] [-m pasta_de_musicas] [-a jack|null] [-b binário] [-e]
set -euo pipefail

HOURS=24
MUSIC=""
AUDIO=jack
MULTI=0
here="$(dirname "$(readlink -f "$0")")"
root="$(dirname "$here")"
BIN="$root/build/bin/brstream"

while getopts "H:m:a:b:e" opt; do
  case "$opt" in
    H) HOURS="$OPTARG" ;;
    m) MUSIC="$OPTARG" ;;
    a) AUDIO="$OPTARG" ;;
    b) BIN="$OPTARG" ;;
    e) MULTI=1 ;;
    *) echo "uso: $0 [-H horas] [-m pasta] [-a jack|null] [-b binário] [-e]" >&2; exit 2 ;;
  esac
done

if [[ $EUID -eq 0 ]]; then
  echo "Rode como usuário comum, não como root (o Icecast se recusa a rodar como root)." >&2
  exit 2
fi
missing=()
for cmd in icecast2 ffmpeg curl python3; do
  command -v "$cmd" >/dev/null || missing+=("$cmd")
done
if (( ${#missing[@]} )); then
  echo "Falta: ${missing[*]}" >&2
  echo "Instale as dependências antes, como root: bash $root/tools/dev-setup.sh" >&2
  exit 2
fi
if [[ ! -x "$BIN" ]]; then
  echo "Binário não encontrado: $BIN" >&2
  echo "Compile antes: cmake -S $root -B $root/build && cmake --build $root/build -j" >&2
  exit 2
fi

duration=$(python3 -c "print(int(float('$HOURS') * 3600))")
work="$(mktemp -d -t brstream-soak.XXXXXX)"
echo "== soak de $HOURS h em $work"

# --- 1. Músicas de teste (cache em build/testdata) ----------------------------
if [[ -z "$MUSIC" ]]; then
  MUSIC="$root/build/testdata/soak-music"
  if [[ $(find "$MUSIC" -name '*.mp3' 2>/dev/null | wc -l) -lt 200 ]]; then
    echo "== gerando 200 faixas de teste em $MUSIC (uma vez só)"
    mkdir -p "$MUSIC"
    for i in $(seq -w 1 200); do
      n=$((10#$i))
      dur=$((150 + (n * 37) % 150))           # 2,5 a 5 min
      head=$(( (n * 13) % 15 ))                # 0 a 1,4 s de silêncio no início
      tail=$(( (n * 7) % 30 ))                 # 0 a 2,9 s no fim
      f1=$((110 + (n * 53) % 700)); f2=$((f1 * 3 / 2))
      ffmpeg -hide_banner -loglevel error -y -f lavfi -i \
        "aevalsrc='if(between(t,${head}/10,${dur}-${tail}/10),0.3*sin(2*PI*${f1}*t)+0.15*sin(2*PI*${f2}*t)*sin(2*PI*0.2*t),0)':s=44100:d=${dur}" \
        -ac 2 -c:a libmp3lame -b:a 160k -metadata title="Faixa $i" -metadata artist="Soak" "$MUSIC/faixa-$i.mp3"
    done
  fi
fi

# --- 2. Icecast próprio ----------------------------------------------------------
port=$(python3 -c 'import socket; s=socket.socket(); s.bind(("127.0.0.1",0)); print(s.getsockname()[1])')
pass="soak-$RANDOM$RANDOM"
mkdir -p "$work/log"
cat > "$work/icecast.xml" <<EOF
<icecast>
  <location>soak</location><admin>soak@localhost</admin>
  <limits><clients>10</clients><sources>8</sources><queue-size>524288</queue-size>
    <client-timeout>30</client-timeout><header-timeout>15</header-timeout>
    <source-timeout>10</source-timeout><burst-size>65535</burst-size></limits>
  <authentication><source-password>$pass</source-password><relay-password>$pass</relay-password>
    <admin-user>admin</admin-user><admin-password>$pass</admin-password></authentication>
  <hostname>127.0.0.1</hostname>
  <listen-socket><port>$port</port><bind-address>127.0.0.1</bind-address></listen-socket>
  <paths><basedir>$work</basedir><logdir>$work/log</logdir><webroot>/usr/share/icecast2/web</webroot>
    <adminroot>/usr/share/icecast2/admin</adminroot><pidfile>$work/icecast.pid</pidfile></paths>
  <logging><accesslog>access.log</accesslog><errorlog>error.log</errorlog><loglevel>3</loglevel></logging>
  <security><chroot>0</chroot></security>
</icecast>
EOF
start_icecast() { icecast2 -c "$work/icecast.xml" >>"$work/icecast.out" 2>&1 & echo $! > "$work/icecast.pid.sh"; sleep 1; }
stop_icecast() { kill "$(cat "$work/icecast.pid.sh")" 2>/dev/null || true; sleep 1; }
start_icecast

cleanup() {
  [[ -n "${bs_pid:-}" ]] && kill "$bs_pid" 2>/dev/null || true
  [[ -n "${listener_pid:-}" ]] && kill $listener_pid 2>/dev/null || true
  stop_icecast
}
trap cleanup EXIT

# --- 3. BrStream -------------------------------------------------------------------
# --no-connect: com o JACK de verdade, mas sem tocar nas caixas do estúdio.
mounts=(/soak)
extra=()
if [[ $MULTI -eq 1 ]]; then
  extra+=(--encoder "aac:96:icecast://source:$pass@127.0.0.1:$port/soak-aac")
  mounts+=(/soak-aac)
  if command -v fdkaac >/dev/null; then
    extra+=(--encoder "heaac:48:icecast://source:$pass@127.0.0.1:$port/soak-he")
    mounts+=(/soak-he)
  else
    echo "aviso: fdkaac não instalado; o HE-AAC fica de fora" >&2
  fi
fi
"$BIN" --headless --no-connect --data-dir "$work/brstream" --audio "$AUDIO" -f "$MUSIC" \
  --stream "icecast://source:$pass@127.0.0.1:$port/soak" "${extra[@]}" --standby -1 \
  --report "$work/report.json" --duration "$duration" >"$work/brstream.log" 2>&1 &
bs_pid=$!
sleep 5

# --- 4. Ouvinte -----------------------------------------------------------------------
listener_pids=()
for m in "${mounts[@]}"; do
  ( while kill -0 "$bs_pid" 2>/dev/null; do
      curl -s -o /dev/null "http://127.0.0.1:$port$m" || true
      echo "$(date -Is) ouvinte de $m reconectou" >> "$work/listener.log"
      sleep 1
    done ) &
  listener_pids+=($!)
done
listener_pid="${listener_pids[*]}"

# --- 5. Reinicia o Icecast no meio -------------------------------------------------
half=$(( duration / 2 ))
restart_at=$(( half < 600 ? half : 600 ))
sleep "$restart_at"
echo "== reiniciando o Icecast ($(date -Is))"
stop_icecast
sleep 3
start_icecast

wait "$bs_pid" || true
bs_pid=""

# --- 6. Avaliação ------------------------------------------------------------------------
echo "== relatório: $work/report.json"
cat "$work/report.json"
python3 - "$work/report.json" "$HOURS" "${#mounts[@]}" <<'PY'
import json, sys
r = json.load(open(sys.argv[1]))
hours = float(sys.argv[2])
expected = int(sys.argv[3])
fails = []
if r["uptime_s"] < hours * 3600 * 0.99: fails.append("não rodou o tempo todo")
if r["underruns"] > 0: fails.append(f"underruns: {r['underruns']}")
if r["max_stream_silent_s"] > 1.0: fails.append(f"silêncio no ar de {r['max_stream_silent_s']:.1f} s")
if r["rss_start_mb"] > 0 and r["rss_max_mb"] - r["rss_start_mb"] > 50: fails.append(f"memória cresceu {r['rss_max_mb'] - r['rss_start_mb']:.1f} MB")
encs = r.get("encoders") or [r["stream"]]
if len(encs) < expected: fails.append(f"só {len(encs)} de {expected} encoders no fim")
for e in encs:
    name = e.get("target", "encoder")
    if e["connects"] < 2: fails.append(f"{name}: não reconectou depois de reiniciar o Icecast")
    if e["state"] != "connected": fails.append(f"{name}: terminou em {e['state']}")
    print(f"{name}: {e['bytes'] / 1048576:.1f} MB, {e['kbps']:.0f} kbps, conexões {e['connects']}, reinícios do encoder {e.get('encoder_restarts', 0)}")
# Faixas de ~3 min: só exige a troca de faixa em testes de 10 min ou mais.
if hours * 3600 >= 600 and r["tracks_played"] < 2: fails.append("tocou menos de 2 faixas")
if r.get("startup_silence_s", 0) > 10: fails.append(f"demorou {r['startup_silence_s']:.1f} s para começar a tocar")
print("faixas tocadas:", r["tracks_played"], "| xruns:", r["xruns"], "| watchdog:", r["watchdog_restarts"])
if fails:
    print("FALHOU:", "; ".join(fails)); sys.exit(1)
print("PASSOU")
PY
