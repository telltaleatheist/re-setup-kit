#!/bin/sh
# Runs a command (and every program it starts) where a write under /Applications or the real ~/Applications kills it:
# the standard wrapper for kit, setup and --setup test runs on the Mac. Elsewhere it runs the command as it is.
#   tools/macos/test_sandbox.sh <command> [args...]
# Exit 137 with no test failure printed means a write there was attempted: the first test that ran it reached a real
# folder (rekit/test_build.h: link rekit_test_build).
[ $# -gt 0 ] || { echo "usage: $0 <command> [args...]" >&2; exit 2; }
[ "$(uname -s)" = Darwin ] || exec "$@"
here=$(cd "$(dirname "$0")" && pwd)
user_home=$(dscl . -read "/Users/$(id -un)" NFSHomeDirectory 2>/dev/null | sed 's/^NFSHomeDirectory: //')
[ -n "$user_home" ] || user_home=$HOME  # the account's own home, not a test's HOME
sandbox-exec -D USER_APPLICATIONS="$user_home/Applications" -f "$here/test_sandbox.sb" "$@"
code=$?
[ $code -eq 137 ] && echo "test_sandbox: killed (137): a write under /Applications or $user_home/Applications was attempted" >&2
exit $code
