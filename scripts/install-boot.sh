#!/usr/bin/env bash
# Make the PocketCHIP boot into FRAGMENTS instead of the desktop.
#
# Changes four things on the device, all undone by restore-desktop.sh:
#   - the default boot target becomes multi-user.target (the desktop is not started)
#   - the first console (tty1) logs the chip user in automatically
#   - ~/.profile gains a marked three-line hook that starts FRAGMENTS on tty1,
#     once per boot, never over SSH
#   - a udev rule (/etc/udev/rules.d/71-fragments-power-key.rules) lets the
#     system shut down cleanly when the power button is pressed
# The desktop stays installed and is started with the `desktop` command.
#
# Run this only after `fragments` and `desktop` have both been tried by hand
# (docs/BOOT.md).  It takes effect at the next boot and does not reboot.
. "$(dirname "$0")/common.sh"
require_target
target "test -x /opt/fragments/bin/fragments-appliance" || die "not installed yet: run scripts/deploy.sh first"
say "Current state"
target "systemctl get-default; ls /etc/sudoers.d/fragments >/dev/null 2>&1 && echo 'sudo rule: present' || echo 'sudo rule: MISSING'"
"$REPO_ROOT/scripts/backup.sh" >/dev/null && echo "backup of the current configuration written under backups/"
echo
read -r -p "Change the PocketCHIP to boot into FRAGMENTS? Type yes to continue: " answer
[ "$answer" = yes ] || die "nothing changed"
exec ssh -t "$FRAGMENTS_HOST" "sudo /opt/fragments/bin/fragments-appliance enable-boot"
