#!/bin/sh
# Runs a command (and every program it starts) where a write under /Applications, the real ~/Applications or the real
# user's settings folders of our games kills it (test_sandbox.sb): the standard wrapper for test runs on the Mac.
# Elsewhere it runs the command as it is.
#   tools/macos/test_sandbox.sh <command> [args...]
#   tools/macos/test_sandbox.sh --check   (each guarded folder: a write there is killed, nothing made)
# Exit 137 with no test failure printed means a write there was attempted: the first test that ran it reached a real
# folder (rekit/test_build.h: link rekit_test_build).
[ $# -gt 0 ] || { echo "usage: $0 <command> [args...]" >&2; exit 2; }
[ "$(uname -s)" = Darwin ] || exec "$@"
here=$(cd "$(dirname "$0")" && pwd)
user_home=$(dscl . -read "/Users/$(id -un)" NFSHomeDirectory 2>/dev/null | sed 's/^NFSHomeDirectory: //')
[ -n "$user_home" ] || user_home=$HOME  # the account's own home, not a test's HOME
support="$user_home/Library/Application Support"
guarded() {
  sandbox-exec -D USER_APPLICATIONS="$user_home/Applications" -D USER_BATTLETECH="$support/BattleTech" \
    -D USER_MICROPROSE="$support/MicroProse" -D USER_REVENGE="$support/Crescent Hawks Revenge" \
    -f "$here/test_sandbox.sb" "$@"
}
if [ "$1" = --check ]; then
  bad=0
  for d in /Applications "$user_home/Applications" "$support/BattleTech" "$support/MicroProse" "$support/Crescent Hawks Revenge"; do
    [ -d "$d" ] || { echo "test_sandbox: --check: $d: not there, skipped"; continue; }
    probe="$d/.rekit-sandbox-check-$$"
    guarded /usr/bin/touch "$probe" 2>/dev/null
    code=$?
    if [ -e "$probe" ]; then rm -f "$probe"; echo "test_sandbox: --check: $d: NOT guarded (a file was made, removed again)"; bad=1
    elif [ $code -ne 137 ]; then echo "test_sandbox: --check: $d: not killed (exit $code)"; bad=1
    else echo "test_sandbox: --check: $d: killed, nothing made"; fi
  done
  exit $bad
fi
guarded "$@"
code=$?
[ $code -eq 137 ] && echo "test_sandbox: killed (137): a write under /Applications, $user_home/Applications or a real settings folder ($support/BattleTech, MicroProse, Crescent Hawks Revenge) was attempted" >&2
exit $code
