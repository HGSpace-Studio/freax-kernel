#!/usr/bin/env bash
# Strict physical-machine-like QEMU launcher for Freax.
# Uses q35 + OVMF UEFI + KVM host CPU + NVMe + xHCI + e1000e + HDA.
# Optional hardware passthrough:
#   VFIO_PCI=0000:01:00.0 tools/qemu-strict.sh
#   (the device must already be bound to vfio-pci and in a dedicated IOMMU group)
set -euo pipefail
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
FW="${FW:-/usr/share/OVMF/x64/OVMF.4m.fd}"
IMAGE="${IMAGE:-$ROOT/freax.img}"
MEM="${MEM:-4G}"
SMP="${SMP:-4}"
SNAPSHOT="${SNAPSHOT:--snapshot}"

args=(
  -name "Freax 0.3.32 Strict"
  -machine q35
  -enable-kvm -cpu host
  -smp "$SMP" -m "$MEM"
  -bios "$FW"
  -drive "file=$IMAGE,if=none,id=boot,format=raw$SNAPSHOT"
  -device nvme,drive=boot,serial=freaxroot
  -device qemu-xhci
  -device usb-kbd
  -device usb-mouse
  -netdev user,id=n0
  -device e1000e,netdev=n0
  -audiodev "${AUDIODEV:-pa},id=snd0"
  -device ich9-intel-hda
  -device hda-output,audiodev=snd0
  -vga std
  -display "gtk,gl=off,zoom-to-fit=on"
)
if [[ -n "${VFIO_PCI:-}" ]]; then
  for bdf in $VFIO_PCI; do
    if [[ ! -e "/sys/bus/pci/devices/$bdf/driver" ]] ||
       [[ "$(basename "$(readlink -f "/sys/bus/pci/devices/$bdf/driver")")" != "vfio-pci" ]]; then
      echo "qemu-strict: $bdf is not bound to vfio-pci; bind it first (root + IOMMU)" >&2
      exit 2
    fi
    args+=(-device "vfio-pci,host=$bdf")
  done
fi
exec qemu-system-x86_64 "${args[@]}"
