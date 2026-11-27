# Shared settings for the FRAGMENTS development scripts.  Source, do not run.
# Override any of these from the environment.
set -eu

: "${FRAGMENTS_HOST:=pocketchip}"                 # SSH host alias (~/.ssh/config)
: "${FRAGMENTS_DEV_DIR:=fragments-dev}"           # build tree on the target, relative to ~chip
: "${FRAGMENTS_PREFIX:=/opt/fragments}"           # production install prefix on the target
: "${FRAGMENTS_DATA_DIR:=.local/share/fragments}" # user data on the target, relative to ~chip
: "${FRAGMENTS_CONFIG_DIR:=.config/fragments}"

REPO_ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
SSH_OPTS=(-o BatchMode=yes -o ConnectTimeout=10)

say()  { printf '\033[1m== %s\033[0m\n' "$*"; }
die()  { printf 'error: %s\n' "$*" >&2; exit 1; }

# Run a command on the target, non-interactively (never prompts for a password).
target() { ssh "${SSH_OPTS[@]}" "$FRAGMENTS_HOST" "$@"; }

require_target() {
    target true 2>/dev/null || die "cannot reach '$FRAGMENTS_HOST' with key authentication.
  Check that the PocketCHIP is on, on the network, and that ~/.ssh/config has the
  'pocketchip' host entry (see docs/DEVELOPMENT.md)."
}

# The commit, plus a fingerprint of uncommitted changes: two different
# uncommitted builds never share an id.  New, untracked source files count as
# uncommitted changes too, and everything is hashed from the repository root,
# so the id does not depend on the directory a script is started from.
build_id() {
    local id
    # the commit alone: a release tag must not change how its build is named
    id=$(git -C "$REPO_ROOT" rev-parse --short HEAD 2>/dev/null) || { echo nogit; return; }
    git -C "$REPO_ROOT" diff --quiet HEAD 2>/dev/null || id="$id-dirty"
    case "$id" in
        *-dirty) ;;
        *) [ -z "$(git -C "$REPO_ROOT" status --porcelain --untracked-files=all 2>/dev/null)" ] || id="$id-dirty" ;;
    esac
    case "$id" in
        *-dirty)
            local h
            h=$(cd "$REPO_ROOT" && { git diff HEAD; git ls-files -o --exclude-standard -z | \
                   xargs -0 -r sha1sum; } 2>/dev/null | sha1sum | cut -c1-6)
            echo "$id-$h" ;;
        *) echo "$id" ;;
    esac
}
