#!/usr/bin/env bash
# Smoke test da ISO com QEMU (UEFI quando OVMF está disponível).
set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
ISO="${1:-$(ls -1t "$ROOT"/dist/FlyOS-*.iso 2>/dev/null | head -n1 || true)}"
[ -n "$ISO" ] && [ -f "$ISO" ] || { echo "uso: $0 caminho/FlyOS.iso" >&2; exit 1; }
command -v qemu-system-x86_64 >/dev/null 2>&1 || { echo "qemu-system-x86_64 não instalado" >&2; exit 1; }

ARGS=(-m 4096 -smp 2 -cdrom "$ISO" -boot d -serial mon:stdio)
if [ -w /dev/kvm ]; then ARGS+=(-accel kvm); else ARGS+=(-accel tcg); fi

OVMF=""
for f in /usr/share/OVMF/OVMF_CODE.fd /usr/share/OVMF/OVMF_CODE_4M.fd /usr/share/edk2-ovmf/x64/OVMF_CODE.fd; do
    [ -f "$f" ] && { OVMF="$f"; break; }
done

if [ -n "$OVMF" ]; then
    VARS="$(mktemp --suffix=.fd)"
    cp /usr/share/OVMF/OVMF_VARS.fd "$VARS" 2>/dev/null || cp /usr/share/OVMF/OVMF_VARS_4M.fd "$VARS" 2>/dev/null || true
    ARGS+=(-drive "if=pflash,format=raw,readonly=on,file=$OVMF" -drive "if=pflash,format=raw,file=$VARS")
    echo "Boot UEFI (OVMF): $OVMF"
else
    echo "OVMF não encontrado; boot BIOS"
fi

echo "Iniciando $ISO — feche a janela do QEMU para encerrar."
qemu-system-x86_64 "${ARGS[@]}"
