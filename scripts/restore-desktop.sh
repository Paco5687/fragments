#!/usr/bin/env bash
# Put the PocketCHIP's start-up back exactly as it was: boot to the desktop,
# no console auto-login, no hook in ~/.profile.  FRAGMENTS stays installed and
# the `fragments` command keeps working.  Takes effect at the next boot.
# sudo asks for the chip password.
#
# The same thing can be done on the device itself, without this server:
#   sudo /opt/fragments/bin/fragments-appliance disable-boot
. "$(dirname "$0")/common.sh"
require_target
exec ssh -t "$FRAGMENTS_HOST" "sudo /opt/fragments/bin/fragments-appliance disable-boot"
