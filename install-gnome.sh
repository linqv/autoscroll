#!/usr/bin/env bash
set -euo pipefail

ROOT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
EXT_UUID="autoscroll-overlay@autoscroll"
EXT_SRC="${ROOT_DIR}/gnome-extension/${EXT_UUID}"
EXT_DEST="${HOME}/.local/share/gnome-shell/extensions/${EXT_UUID}"

need_cmd() {
    if ! command -v "$1" >/dev/null 2>&1; then
        echo "Error: missing command '$1'."
        exit 1
    fi
}

if [ "${EUID}" -eq 0 ]; then
    echo "Error: do not run this script as root."
    exit 1
fi

need_cmd bash
need_cmd make
need_cmd sudo

if [ ! -d "${EXT_SRC}" ]; then
    echo "Error: GNOME extension source not found: ${EXT_SRC}"
    exit 1
fi

echo "[1/4] Installing core autoscroll daemon (GNOME mode)..."
AUTOSCROLL_DISABLE_UI=1 "${ROOT_DIR}/install.sh"

echo "[2/4] Disabling legacy UI service..."
if command -v systemctl >/dev/null 2>&1; then
    systemctl --user disable --now autoscroll-ui.service >/dev/null 2>&1 || true
fi

echo "[3/4] Installing GNOME Shell Extension..."
mkdir -p "$(dirname "${EXT_DEST}")"
rm -rf "${EXT_DEST}"
cp -a "${EXT_SRC}" "${EXT_DEST}"

echo "[4/4] Enabling GNOME Shell Extension..."
if command -v gnome-extensions >/dev/null 2>&1; then
    gnome-extensions disable "${EXT_UUID}" >/dev/null 2>&1 || true
    if gnome-extensions enable "${EXT_UUID}" >/dev/null 2>&1; then
        echo "  Enabled: ${EXT_UUID}"
    else
        echo "  Warning: failed to enable extension automatically."
        echo "  Run manually: gnome-extensions enable ${EXT_UUID}"
    fi
else
    echo "  Warning: gnome-extensions CLI not found."
    echo "  Enable manually in GNOME Extensions app."
fi

echo ""
echo "GNOME install completed."
echo "Uninstall with: ./uninstall-gnome.sh"
