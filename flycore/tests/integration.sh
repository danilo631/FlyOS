#!/usr/bin/env bash
# Teste de integração do FlyCore: sobe o daemon e conversa pelo socket real.
set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)"
BIN="$ROOT/flycore/build/flycore"
CTL="$ROOT/flycore/build/flyctl"

[ -x "$BIN" ] || { echo "compile o FlyCore antes: make -C flycore" >&2; exit 1; }
[ -x "$CTL" ] || { echo "flyctl ausente" >&2; exit 1; }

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

FLYCORE_SOCKET="$SOCK" "$BIN" >"$LOG" 2>&1 &
PID=$!

for _ in $(seq 1 50); do
    [ -S "$SOCK" ] && break
    sleep 0.1
done
if [ ! -S "$SOCK" ]; then
    echo "socket não foi criado" >&2
    cat "$LOG" >&2
    exit 1
fi

out="$(FLYCORE_SOCKET="$SOCK" "$CTL" ping)"
echo "$out" | grep -Eq '"pong"[[:space:]]*:[[:space:]]*true'
echo "$out" | grep -Eq '"version"[[:space:]]*:[[:space:]]*1'

status="$(FLYCORE_SOCKET="$SOCK" "$CTL" status)"
for module in monitor power net audio sway mind; do
    echo "$status" | grep -q "\"$module\""
done

# Um segundo daemon no mesmo socket deve recusar em vez de derrubar o atual.
if FLYCORE_SOCKET="$SOCK" "$BIN" >>"$LOG" 2>&1; then
    echo "segunda instância deveria falhar" >&2
    exit 1
fi

FLYCORE_SOCKET="$SOCK" "$CTL" get monitor |
    grep -Eq '"available"[[:space:]]*:[[:space:]]*true'

kill "$PID"
wait "$PID" || true
PID=""

[ ! -S "$SOCK" ] || { echo "socket não foi removido no encerramento" >&2; exit 1; }
echo "test_flycore: OK"
