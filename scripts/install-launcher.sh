#!/usr/bin/env bash
# Make FRAGMENTS startable on the PocketCHIP itself, without SSH:
#   - a `fragments` command in the device's terminal
#   - a FRAGMENTS icon on the desktop
#
# Touches only the chip user's home directory (no sudo, no boot changes):
#   ~/bin/fragments, ~/Desktop/fragments.desktop, and one marked block in
#   ~/.bashrc that puts ~/bin on the PATH.  `--remove` undoes all three.
. "$(dirname "$0")/common.sh"
require_target

if [ "${1:-}" = "--remove" ]; then
    target 'rm -f ~/bin/fragments ~/Desktop/fragments.desktop; rmdir ~/bin 2>/dev/null
            sed -i "/# >>> FRAGMENTS >>>/,/# <<< FRAGMENTS <<</d" ~/.bashrc; echo "launcher removed"'
    exit 0
fi

target "mkdir -p ~/bin && cat > ~/bin/fragments <<'SH'
#!/bin/sh
# Start FRAGMENTS (installed by scripts/install-launcher.sh)
exec \"\$HOME/$FRAGMENTS_DEV_DIR/target/fragments.sh\" \"\$@\"
SH
chmod +x ~/bin/fragments
cat > ~/Desktop/fragments.desktop <<'DESK'
[Desktop Entry]
Version=1.0
Type=Application
Name=FRAGMENTS
Comment=Experimental musical instrument
Exec=/home/chip/$FRAGMENTS_DEV_DIR/target/fragments.sh
Terminal=true
Icon=multimedia-volume-control
Categories=AudioVideo;
DESK
chmod +x ~/Desktop/fragments.desktop
if ! grep -q '# >>> FRAGMENTS >>>' ~/.bashrc; then
    cp -n ~/.bashrc ~/.bashrc.before-fragments
    cat >> ~/.bashrc <<'RC'
# >>> FRAGMENTS >>>  (added by scripts/install-launcher.sh; safe to delete)
case \":\$PATH:\" in *\":\$HOME/bin:\"*) ;; *) [ -d \"\$HOME/bin\" ] && PATH=\"\$HOME/bin:\$PATH\" ;; esac
# <<< FRAGMENTS <<<
RC
fi
ls -l ~/bin/fragments ~/Desktop/fragments.desktop; tail -3 ~/.bashrc; bash -ic 'command -v fragments' 2>/dev/null"
