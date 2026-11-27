#!/usr/bin/env bash
# Switch the PocketCHIP back to the previously installed release (running it
# twice returns to where you started).  sudo asks for the chip password.
. "$(dirname "$0")/common.sh"
require_target
exec ssh -t "$FRAGMENTS_HOST" "sudo /opt/fragments/bin/fragments-appliance rollback"
