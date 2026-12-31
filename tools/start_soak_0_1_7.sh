#!/usr/bin/env bash
set -euo pipefail
ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
OUT="$ROOT/artifacts/soak-0.1.7/$(date -u +%Y%m%dT%H%M%SZ)-$$"
IMG="$ROOT/build/freax-0.1.7-soak.img"
OVMF=/usr/share/OVMF/x64/OVMF.4m.fd
mkdir -p "$OUT"
cp --reflink=auto "$ROOT/freax.img" "$IMG"
SHA=$(sha256sum "$IMG" | cut -d' ' -f1)
TREE=$(python3 "$ROOT/tools/tree_id.py")
nohup qemu-system-x86_64 -enable-kvm -cpu host -smp 4 -m 4G -snapshot \
  -drive file="$IMG",if=none,id=boot,format=raw \
  -device nvme,drive=boot,serial=freaxroot \
  -device qemu-xhci,id=xhci -device usb-kbd,bus=xhci.0,id=usbkbd0 \
  -device usb-mouse,bus=xhci.0,id=usbmouse0 \
  -netdev user,id=n0 -device e1000e,netdev=n0 -vga std \
  -serial file:"$OUT/serial.log" -display none -no-reboot \
  -bios "$OVMF" >"$OUT/qemu.log" 2>&1 &
PID=$!
echo "$PID" >"$OUT/pid"
python3 - "$OUT/meta.json" "$OUT" "$IMG" "$SHA" "$TREE" "$PID" <<'PY'
import json
import sys
from datetime import datetime, timezone
path, out, image, sha, tree, pid = sys.argv[1:]
with open(path, "w") as handle:
    json.dump({
        "gate": "soak-0.1.7-current",
        "status": "RUNNING",
        "duration": 86400,
        "started_utc": datetime.now(timezone.utc).isoformat(),
        "image": image,
        "image_sha256": sha,
        "tree_sha256": tree,
        "pid": int(pid),
        "accel": "kvm",
        "cpu": "host",
        "smp": 4,
        "memory_mb": 4096,
        "profile": "q35+OVMF+NVMe-boot+xHCI+e1000e+2560x1440",
        "evidence": out,
    }, handle, indent=2, sort_keys=True)
    handle.write("\n")
PY
echo "$OUT"
