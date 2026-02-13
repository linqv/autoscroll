#!/usr/bin/env bash
set -euo pipefail

INSTALL_BIN="/usr/local/bin/autoscroll"
INSTALL_UI_BIN="/usr/local/bin/autoscroll-ui"
CONFIG_DIR="${HOME}/.config/autoscroll"
SERVICE_DIR="${HOME}/.config/systemd/user"
SERVICE_FILE="${SERVICE_DIR}/autoscroll.service"
UI_SERVICE_FILE="${SERVICE_DIR}/autoscroll-ui.service"
UDEV_DEST="/etc/udev/rules.d/99-autoscroll.rules"
PURGE_CONFIG="false"

usage() {
    cat <<'USAGE'
Usage: ./uninstall.sh [--purge-config]
  --purge-config   Also remove ~/.config/autoscroll/
USAGE
}

for arg in "$@"; do
    case "$arg" in
        --purge-config) PURGE_CONFIG="true" ;;
        -h|--help) usage; exit 0 ;;
        *)
            echo "Unknown option: $arg"
            usage
            exit 1
            ;;
    esac
done

echo "[1/4] Stopping and disabling user services..."
if command -v systemctl >/dev/null 2>&1; then
    systemctl --user disable --now autoscroll.service >/dev/null 2>&1 || true
    systemctl --user disable --now autoscroll-ui.service >/dev/null 2>&1 || true
fi
rm -f "${SERVICE_FILE}"
rm -f "${UI_SERVICE_FILE}"
if command -v systemctl >/dev/null 2>&1; then
    systemctl --user daemon-reload >/dev/null 2>&1 || true
fi

echo "[2/4] Removing binaries..."
sudo rm -f "${INSTALL_BIN}"
sudo rm -f "${INSTALL_UI_BIN}"

echo "[3/4] Removing udev rule..."
sudo rm -f "${UDEV_DEST}"
if command -v udevadm >/dev/null 2>&1; then
    sudo udevadm control --reload-rules
    sudo udevadm trigger
fi

echo "[4/4] Cleaning user config..."
if [ "${PURGE_CONFIG}" = "true" ]; then
    rm -rf "${CONFIG_DIR}"
    echo "  Removed ${CONFIG_DIR}"
else
    echo "  Kept ${CONFIG_DIR} (use --purge-config to remove it)."
fi

echo ""
echo "Uninstall completed."
