#!/usr/bin/env bash
set -euo pipefail

ROOT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
EXT_UUID="autoscroll-overlay@autoscroll"
EXT_DEST="${HOME}/.local/share/gnome-shell/extensions/${EXT_UUID}"
KEEP_CORE="false"
PASSTHROUGH_ARGS=()

usage() {
    cat <<'USAGE'
Usage: ./uninstall-gnome.sh [--keep-core] [--purge-config]
  --keep-core     Remove GNOME extension only, keep autoscroll daemon installed.
  --purge-config  Forwarded to uninstall.sh (remove ~/.config/autoscroll).
USAGE
}

for arg in "$@"; do
    case "$arg" in
        --keep-core) KEEP_CORE="true" ;;
        -h|--help) usage; exit 0 ;;
        *) PASSTHROUGH_ARGS+=("$arg") ;;
    esac
done

echo "[1/3] Disabling GNOME Shell Extension..."
if command -v gnome-extensions >/dev/null 2>&1; then
    gnome-extensions disable "${EXT_UUID}" >/dev/null 2>&1 || true
fi

echo "[2/3] Removing extension files..."
rm -rf "${EXT_DEST}"

if [ "${KEEP_CORE}" = "true" ]; then
    echo "[3/3] Keeping core autoscroll installation."
else
    echo "[3/3] Uninstalling core autoscroll..."
    "${ROOT_DIR}/uninstall.sh" "${PASSTHROUGH_ARGS[@]}"
fi

echo ""
echo "GNOME uninstall completed."
