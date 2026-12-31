#!/usr/bin/env bash
set -euo pipefail
ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
ENV="${OSS_ENV_FILE:-$HOME/.config/freax/oss.env}"
PREFIX="freax/stable/x86_64-fx/abi-1/"
REPO="$ROOT/build/repo-0.1.7-200"
if [ ! -f "$ENV" ]; then
    printf 'oss: missing %s (no upload)\n' "$ENV" >&2
    exit 2
fi
if [ ! -d "$REPO" ]; then
    printf 'oss: missing %s\n' "$REPO" >&2
    exit 2
fi
python3 "$ROOT/tools/oss_sync.py" --env "$ENV" --prefix "$PREFIX" \
    --apply "$REPO="
