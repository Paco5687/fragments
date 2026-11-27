#!/usr/bin/env bash
# Collect a read-only hardware/software report from the PocketCHIP.
# Changes nothing on the target.  Usage: scripts/discover-target.sh [> report.txt]
. "$(dirname "$0")/common.sh"
require_target

target 'bash -s' <<'REMOTE'
sec() { printf '\n## %s\n' "$*"; }
sec "Operating system";  . /etc/os-release; echo "$PRETTY_NAME"; uname -srvm; echo "glibc: $(ldd --version | head -1)"
sec "CPU";               grep -E "model name|Hardware|Features" /proc/cpuinfo | sort -u; echo "cores: $(nproc)"
sec "Memory";            free -m; echo "swap devices: $(tail -n +2 /proc/swaps | wc -l)"
sec "Storage";           df -h / | sed 's/^/  /'
sec "Toolchain";         for t in gcc g++ make pkg-config git rsync; do printf '  %-11s %s\n' "$t" "$($t --version 2>/dev/null | head -1)"; done
sec "Libraries";         for l in alsa sndfile; do printf '  %-8s %s\n' "$l" "$(pkg-config --modversion $l 2>&1)"; done
                         dpkg -l | awk '/libsdl|libasound2|libsndfile|xserver-xorg-core|xserver-xorg-video|lightdm /{printf "  %s %s\n",$2,$3}'
sec "User and permissions"; id; echo "rtprio limit: $(ulimit -r)   memlock limit: $(ulimit -l) kB"; sudo -n true 2>/dev/null && echo "sudo: passwordless" || echo "sudo: needs password"
sec "Framebuffer";       ls -l /dev/fb0; for f in virtual_size bits_per_pixel stride modes; do printf '  %-15s %s\n' "$f" "$(cat /sys/class/graphics/fb0/$f 2>/dev/null)"; done
sec "Input devices";     ls -l /dev/input/event*; grep -E '^(N|P|H|B: (EV|ABS))' /proc/bus/input/devices
sec "Audio";             cat /proc/asound/cards; cat /proc/asound/pcm; ls -l /dev/snd/ | tail -n +2
                         aplay -D hw:0,0 --dump-hw-params -d 1 /dev/zero 2>&1 | grep -E '^(FORMAT|CHANNELS|RATE|PERIOD_SIZE|BUFFER_SIZE)' | sed 's/^/  /'
sec "MIDI";              ls /dev/snd/seq 2>/dev/null && echo "  ALSA sequencer device present"; find /lib/modules/$(uname -r) -name 'snd-usb-audio*' -o -name 'snd-usbmidi*' -o -name 'snd-seq*' | sed 's/^/  /'
sec "Display manager / session"; systemctl get-default; systemctl is-active lightdm 2>/dev/null | sed 's/^/  lightdm: /'
                         grep -E '^(autologin|display-setup)' /etc/lightdm/lightdm.conf 2>/dev/null | sed 's/^/  /'
                         echo "  active VT: $(cat /sys/class/tty/tty0/active)"; ps -eo tty,args | awk '/[X]org|\/usr\/bin\/X /{print "  X: " $0}'
                         grep -E 'Driver|Calibration' /etc/X11/xorg.conf 2>/dev/null | sed 's/^ */  /'
sec "FRAGMENTS";         ls -d ~/fragments-dev /opt/fragments ~/.local/share/fragments ~/.config/fragments 2>&1 | sed 's/^/  /'
                         [ -x ~/fragments-dev/build/fragments-proto ] && ~/fragments-dev/build/fragments-proto --info 2>&1 | sed 's/^/  /' || true
REMOTE
