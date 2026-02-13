#!/usr/bin/env bash
set -euo pipefail

ROOT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
BUILD_DIR="${ROOT_DIR}/build"
BIN_PATH="${BUILD_DIR}/autoscroll"
INSTALL_BIN="/usr/local/bin/autoscroll"
UI_BIN_PATH="${BUILD_DIR}/autoscroll-ui"
INSTALL_UI_BIN="/usr/local/bin/autoscroll-ui"
CONFIG_SRC="${ROOT_DIR}/config/autoscroll.toml"
CONFIG_DIR="${HOME}/.config/autoscroll"
CONFIG_DEST="${CONFIG_DIR}/autoscroll.toml"
SERVICE_SRC="${ROOT_DIR}/config/autoscroll.service"
UI_SERVICE_SRC="${ROOT_DIR}/config/autoscroll-ui.service"
SERVICE_DIR="${HOME}/.config/systemd/user"
SERVICE_DEST="${SERVICE_DIR}/autoscroll.service"
UI_SERVICE_DEST="${SERVICE_DIR}/autoscroll-ui.service"
UDEV_SRC="${ROOT_DIR}/udev/99-autoscroll.rules"
UDEV_DEST="/etc/udev/rules.d/99-autoscroll.rules"

need_cmd() {
    if ! command -v "$1" >/dev/null 2>&1; then
        echo "Error: missing command '$1'."
        exit 1
    fi
}

build_project() {
    local make_args=()
    if [ "${AUTOSCROLL_DISABLE_UI:-0}" = "1" ]; then
        make_args+=(AUTOSCROLL_BUILD_UI=0)
    fi

    if [ -n "${AUTOSCROLL_MAKEFLAGS:-}" ]; then
        # shellcheck disable=SC2206
        local extra_flags=(${AUTOSCROLL_MAKEFLAGS})
        make_args+=("${extra_flags[@]}")
    fi

    make -C "${ROOT_DIR}" "${make_args[@]}"
}

if [ "${EUID}" -eq 0 ]; then
    echo "Error: do not run this script with sudo/root."
    echo "Run as your normal desktop user:"
    echo "  ./install.sh"
    exit 1
fi

detect_conflicts() {
    local conflicts=()
    local proc
    local known_procs=(
        imwheel
        easystroke
        input-remapper-service
        input-remapper-daemon
        keyd
        interceptiond
    )

    for proc in "${known_procs[@]}"; do
        if pgrep -x "${proc}" >/dev/null 2>&1; then
            conflicts+=("running process: ${proc}")
        fi
    done

    if command -v systemctl >/dev/null 2>&1; then
        local user_units=(imwheel.service input-remapper.service)
        local system_units=(keyd.service input-remapper.service)
        local unit

        for unit in "${user_units[@]}"; do
            if systemctl --user --quiet is-active "${unit}" >/dev/null 2>&1; then
                conflicts+=("active user service: ${unit}")
            fi
        done

        for unit in "${system_units[@]}"; do
            if systemctl --quiet is-active "${unit}" >/dev/null 2>&1; then
                conflicts+=("active system service: ${unit}")
            fi
        done
    fi

    if [ "${#conflicts[@]}" -gt 0 ] && [ "${AUTOSCROLL_ALLOW_CONFLICTS:-0}" != "1" ]; then
        echo "Error: detected potential input conflicts:"
        for proc in "${conflicts[@]}"; do
            echo "  - ${proc}"
        done
        echo "Resolve conflicts first, or force install with:"
        echo "  AUTOSCROLL_ALLOW_CONFLICTS=1 ./install.sh"
        exit 1
    fi
}

stop_existing_autoscroll() {
    if command -v systemctl >/dev/null 2>&1; then
        systemctl --user stop autoscroll.service >/dev/null 2>&1 || true
        systemctl --user stop autoscroll-ui.service >/dev/null 2>&1 || true
    fi

    if pgrep -x autoscroll >/dev/null 2>&1; then
        echo "  Found running autoscroll process, stopping..."
        pkill -x autoscroll || true
        sleep 1
    fi

    if pgrep -x autoscroll-ui >/dev/null 2>&1; then
        echo "  Found running autoscroll-ui process, stopping..."
        pkill -x autoscroll-ui || true
        sleep 1
    fi
}

need_cmd make
need_cmd sudo

if ! groups "$USER" | grep -qw input; then
    echo "Error: user '$USER' is not in 'input' group."
    echo "Run:"
    echo "  sudo usermod -aG input $USER"
    echo "Then log out and back in, then rerun ./install.sh."
    exit 1
fi

echo "[1/7] Detecting conflicts..."
detect_conflicts
stop_existing_autoscroll

echo "[2/7] Building..."
build_project

if [ ! -f "${BIN_PATH}" ]; then
    echo "Error: build succeeded but '${BIN_PATH}' was not found."
    exit 1
fi

echo "[3/7] Installing binaries..."
sudo install -m 755 "${BIN_PATH}" "${INSTALL_BIN}"
if [ -f "${UI_BIN_PATH}" ]; then
    sudo install -m 755 "${UI_BIN_PATH}" "${INSTALL_UI_BIN}"
    echo "  Installed UI client: ${INSTALL_UI_BIN}"
else
    echo "  UI client binary not found (x11/xext/xfixes dev packages may be missing), skip."
fi

echo "[4/7] Installing config template..."
mkdir -p "${CONFIG_DIR}"
if [ ! -f "${CONFIG_DEST}" ]; then
    install -m 644 "${CONFIG_SRC}" "${CONFIG_DEST}"
else
    echo "  Config exists at ${CONFIG_DEST}, keeping existing file."
fi

echo "[5/7] Installing udev rules..."
sudo install -m 644 "${UDEV_SRC}" "${UDEV_DEST}"
if command -v udevadm >/dev/null 2>&1; then
    sudo udevadm control --reload-rules
    sudo udevadm trigger
else
    echo "  Warning: udevadm not found, skip udev reload."
fi

echo "[6/7] Installing and enabling user services..."
mkdir -p "${SERVICE_DIR}"
install -m 644 "${SERVICE_SRC}" "${SERVICE_DEST}"
if [ -f "${UI_SERVICE_SRC}" ]; then
    install -m 644 "${UI_SERVICE_SRC}" "${UI_SERVICE_DEST}"
fi

if command -v systemctl >/dev/null 2>&1; then
    if ! systemctl --user daemon-reload; then
        echo "Error: failed to reload user systemd daemon."
        exit 1
    fi

    if ! systemctl --user enable --now autoscroll.service; then
        echo "Error: failed to enable/start autoscroll.service."
        echo "Check:"
        echo "  systemctl --user status autoscroll.service --no-pager"
        echo "  journalctl --user -u autoscroll.service -n 50 --no-pager"
        exit 1
    fi

    if ! systemctl --user --quiet is-active autoscroll.service; then
        echo "Error: autoscroll.service is not active after installation."
        exit 1
    fi
    echo "  autoscroll.service is active."

    if [ -f "${INSTALL_UI_BIN}" ] && [ -f "${UI_SERVICE_DEST}" ]; then
        if [ "${AUTOSCROLL_DISABLE_UI:-0}" = "1" ]; then
            systemctl --user disable --now autoscroll-ui.service >/dev/null 2>&1 || true
            echo "  UI client disabled by AUTOSCROLL_DISABLE_UI=1."
        else
            if systemctl --user enable --now autoscroll-ui.service; then
                echo "  autoscroll-ui.service is active."
            else
                echo "  Warning: failed to enable/start autoscroll-ui.service."
                echo "  Check: systemctl --user status autoscroll-ui.service --no-pager"
            fi
        fi
    else
        echo "  UI service skipped (binary or service file missing)."
    fi
else
    echo "Error: systemctl not found, cannot manage user services."
    exit 1
fi

echo "[7/7] Enabling boot autostart..."
if command -v loginctl >/dev/null 2>&1; then
    if ! sudo loginctl enable-linger "${USER}"; then
        echo "Error: failed to enable linger for ${USER}."
        echo "Run manually:"
        echo "  sudo loginctl enable-linger ${USER}"
        exit 1
    fi
else
    echo "Error: loginctl not found, cannot configure boot autostart."
    exit 1
fi

echo ""
echo "Install completed."
echo "Uninstall with: ./uninstall.sh"
