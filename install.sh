#!/usr/bin/env bash
set -euo pipefail

DEFAULT_INSTALL_DIR="$HOME/.local/share/claude-dashboard"
SERVICE_DIR="$HOME/.config/systemd/user"
SERVICE_NAME="claude-dashboard.service"
SCRIPT_NAME="update_display.py"
UV_BIN="$HOME/.local/bin/uv"

REPO_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"

# Let the user choose an install directory
if [[ -n "${1:-}" ]]; then
  INSTALL_DIR="$1"
else
  read -rp "Install directory [$DEFAULT_INSTALL_DIR]: " input
  INSTALL_DIR="${input:-$DEFAULT_INSTALL_DIR}"
fi
INSTALL_DIR="$(eval echo "$INSTALL_DIR")"  # expand ~ if user typed it

echo "Installing Claude Dashboard..."

# Install script
mkdir -p "$INSTALL_DIR"
cp "$REPO_DIR/scripts/$SCRIPT_NAME" "$INSTALL_DIR/$SCRIPT_NAME"
chmod +x "$INSTALL_DIR/$SCRIPT_NAME"
echo "  Script -> $INSTALL_DIR/$SCRIPT_NAME"

# Install service (substitute real paths)
mkdir -p "$SERVICE_DIR"
sed \
  -e "s|__UV_BIN__|$UV_BIN|g" \
  -e "s|__SCRIPT__|$INSTALL_DIR/$SCRIPT_NAME|g" \
  "$REPO_DIR/systemd/$SERVICE_NAME" > "$SERVICE_DIR/$SERVICE_NAME"
echo "  Service -> $SERVICE_DIR/$SERVICE_NAME"

# Enable and start
systemctl --user daemon-reload
systemctl --user enable --now "$SERVICE_NAME"

echo "Done. Service status:"
systemctl --user status "$SERVICE_NAME" --no-pager
