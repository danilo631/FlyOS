#!/usr/bin/env bash
# Medições reproduzíveis do FlyCore no hardware atual.
# Uso: ./scripts/bench.sh [repetições]
set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
# shellcheck source=./common.sh
. "$ROOT/scripts/common.sh"

RUNS="${1:-5}"
[[ "$RUNS" =~ ^[1-9][0-9]*$ ]] || die "repetições inválidas: $RUNS"

BIN="$ROOT/flycore/build/flycore"
CTL="$ROOT/flycore/build/flyctl"
[ -x "$BIN" ] || die "compile o FlyCore antes: make -C flycore"
[ -x "$CTL" ] || die "flyctl ausente"

require_cmd ps
require_cmd date
require_cmd awk

now_ns() { date +%s%N; }

echo "== ambiente =="
echo "data: $(date -Is)"
echo "kernel: $(uname -r)"
echo "cpus: $(nproc)"
awk -F: '/model name/ { gsub(/^[ \t]+/, "", $2); print "cpu: " $2; exit }' /proc/cpuinfo || true
awk '/MemTotal/ { print "memória: " $2/1024 " MiB" }' /proc/meminfo
echo

for run in $(seq 1 "$RUNS"); do
    TMP="$(mktemp -d)"
    SOCK="$TMP/flycore.sock"
    LOG="$TMP/flycore.log"
    PID=""
    cleanup() {
        if [ -n "$PID" ] && kill -0 "$PID" 2>/dev/null; then
            kill "$PID" 2>/dev/null || true
            wait "$PID" 2>/dev/null || true
        fi
        rm -rf "$TMP"
    }
    trap cleanup EXIT

    start="$(now_ns)"
    FLYCORE_SOCKET="$SOCK" "$BIN" >"$LOG" 2>&1 &
    PID=$!

    ready=0
    for _ in $(seq 1 100); do
        if FLYCORE_SOCKET="$SOCK" "$CTL" ping >/dev/null 2>&1; then
            ready=1
            break
        fi
        sleep 0.05
    done
    if [ "$ready" -ne 1 ]; then
        echo "falha ao iniciar o FlyCore:" >&2
        cat "$LOG" >&2
        exit 1
    fi
    end="$(now_ns)"
    startup_ms=$(( (end - start) / 1000000 ))

    sleep 1
    rss_kb="$(ps -o rss= -p "$PID" | tr -d ' ')"

    total_us=0
    for _ in $(seq 1 50); do
        t0="$(now_ns)"
        FLYCORE_SOCKET="$SOCK" "$CTL" ping >/dev/null
        t1="$(now_ns)"
        total_us=$(( total_us + (t1 - t0) / 1000 ))
    done
    avg_us=$(( total_us / 50 ))

    t0="$(now_ns)"
    FLYCORE_SOCKET="$SOCK" "$CTL" status >/dev/null
    t1="$(now_ns)"
    status_us=$(( (t1 - t0) / 1000 ))

    echo "run $run: startup ${startup_ms} ms · rss ${rss_kb} KiB · ping médio ${avg_us} µs · status ${status_us} µs"
    kill "$PID"
    wait "$PID" || true
    PID=""
    rm -rf "$TMP"
    trap - EXIT
    sleep 1
done

echo
echo "As medições acima valem para este hardware e este build. Não há comparação"
echo "com outras distribuições nem garantia de ganho. Registre o commit, o kernel"
echo "e o hardware junto do resultado."
