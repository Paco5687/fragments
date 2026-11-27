#!/usr/bin/env bash
# Pull a backup of FRAGMENTS user data plus the boot/desktop configuration
# files that later phases may touch.  Read-only on the target.
# Result: backups/<timestamp>/ in the repository (git-ignored).
. "$(dirname "$0")/common.sh"
require_target
dest="$REPO_ROOT/backups/$(date +%Y%m%d-%H%M%S)"
mkdir -p "$dest/user-data" "$dest/system"

say "User data"
rsync -az -e "ssh ${SSH_OPTS[*]}" "$FRAGMENTS_HOST:$FRAGMENTS_DATA_DIR/" "$dest/user-data/data/" 2>/dev/null || echo "  (no data directory yet)"
rsync -az -e "ssh ${SSH_OPTS[*]}" "$FRAGMENTS_HOST:$FRAGMENTS_CONFIG_DIR/" "$dest/user-data/config/" 2>/dev/null || echo "  (no config directory yet)"

say "System configuration (world-readable files only)"
target 'tar -C / -czf - --ignore-failed-read \
    etc/lightdm/lightdm.conf etc/X11/xorg.conf etc/X11/default-display-manager \
    etc/systemd/system etc/inittab etc/apt/sources.list etc/apt/sources.list.d \
    home/chip/.profile home/chip/.bashrc home/chip/.xinitrc home/chip/.Xmodmap home/chip/.asoundrc \
    2>/dev/null' > "$dest/system/config.tar.gz"
target 'systemctl get-default; systemctl list-unit-files --state=enabled --no-legend 2>/dev/null' > "$dest/system/systemd-state.txt"
"$REPO_ROOT/scripts/discover-target.sh" > "$dest/system/discovery.txt"
du -sh "$dest" | sed 's/^/backup written: /'
