#!/bin/bash
# Signs a Mac app and its DMG with a Developer ID, and notarizes and staples the DMG, for any game or launcher
# built with the kit (README.md, Mac signing). Everything that names a person or a team comes from the
# environment, so none of it is ever in a repo:
#
#   RE_SIGN_IDENTITY    the keychain's "Developer ID Application: ..." identity, by its name or SHA-1
#                       (security find-identity -v -p codesigning). Unset: ad hoc ("-").
#   RE_NOTARY_PROFILE   a notarytool keychain profile (xcrun notarytool store-credentials).
#   RE_ALLOW_UNSIGNED=1 lets a build that will not be notarized go on (development and check builds).
#                       Without it, such a build is refused, so an unnotarized DMG never reaches a release.
#   MW3_SIGN_IDENTITY, MW3_NOTARY_PROFILE and MW3_ALLOW_UNSIGNED are read when the RE_ ones are unset.
#   RE_NOTARY_LIMIT     seconds one notarytool submit or wait may take (default 1800). Past it, notarytool's history
#                       is read: a submission of this file made since is waited for (the same limit), else the file
#                       is submitted once more; a second limit reached fails the build. notarytool's own --timeout
#                       covers only the waiting, not the upload (one upload once hung 2 h with nothing in history).
#   RE_SPCTL_LIMIT      seconds Gatekeeper's verdict (spctl --assess) may take (default 600); past it, the build fails.
#
# Commands:
#   sign_notarize.sh check
#       Before anything is built: prints "notarize" or "unsigned" (allowed, and why, on stderr); exit 1 when
#       refused.
#   sign_notarize.sh app APP [--entitlements FILE] [--entitlements-for PATH FILE]...
#       Every Mach-O in APP (libraries, helper programs), then every bundle inside it (deepest first), then APP.
#       With an identity: the hardened runtime and a secure timestamp, as notarization requires. --entitlements
#       is APP's own; --entitlements-for gives a file inside APP (a path relative to APP) its own. Then
#       codesign --verify --deep --strict.
#   sign_notarize.sh notarize APP
#       When notarizing: APP zipped (ditto), submitted (--wait), refused with Apple's log unless Accepted, its
#       ticket stapled to APP, validated, and Gatekeeper's verdict checked. Run it before any image is made from
#       APP, so every image carries a stapled app. Nothing may start APP before its staple: macOS protects a
#       launched bundle once its code is notarized, and the staple then fails (Error 73). A smoke start runs an
#       unlaunched ditto copy, which has the same code directory hash. Without notarizing, nothing is done.
#   sign_notarize.sh dmg DMG [APP]
#       DMG signed. When notarizing: submitted (--wait), refused with Apple's log unless Accepted, its ticket
#       stapled to DMG and to APP (the same app as inside it, when given), validated, and Gatekeeper's verdict
#       on both checked.
set -euo pipefail

ID="${RE_SIGN_IDENTITY:-${MW3_SIGN_IDENTITY:--}}"
PROFILE="${RE_NOTARY_PROFILE:-${MW3_NOTARY_PROFILE:-}}"
ALLOW="${RE_ALLOW_UNSIGNED:-${MW3_ALLOW_UNSIGNED:-}}"

LIMIT="${RE_NOTARY_LIMIT:-1800}"
SPCTL_LIMIT="${RE_SPCTL_LIMIT:-600}"

usage() { sed -n '/^# Commands:/,/^set -euo/p' "$0" | sed -e '$d' -e 's/^# \{0,1\}//' >&2; exit 2; }

# NOTARIZE=1, or 0 with WHY.
decide() {
  NOTARIZE=0 WHY=""
  if [ "$ID" = "-" ]; then WHY="no RE_SIGN_IDENTITY (ad hoc)"
  elif [ -z "$PROFILE" ]; then WHY="no RE_NOTARY_PROFILE"
  elif ! xcrun notarytool history --keychain-profile "$PROFILE" >/dev/null 2>&1; then
    WHY="no notarytool profile \"$PROFILE\" in the keychain (xcrun notarytool store-credentials)"
  else NOTARIZE=1; fi
  if [ "$NOTARIZE" = 0 ] && [ "$ALLOW" != 1 ]; then
    echo "refused: this DMG would not be notarized: $WHY. Set RE_ALLOW_UNSIGNED=1 for a build not for release." >&2
    exit 1
  fi
}

sign_flags() {
  if [ "$ID" = "-" ]; then SIGN=(--force --sign -); else SIGN=(--force --timestamp --options runtime --sign "$ID"); fi
}

# A bundle's main executable, signed with its bundle rather than on its own.
main_of() {
  local exe
  exe=$(/usr/libexec/PlistBuddy -c 'Print :CFBundleExecutable' "$1/Contents/Info.plist" 2>/dev/null) || return 0
  [ -n "$exe" ] && printf '%s\n' "$1/Contents/MacOS/$exe"
}

cmd_app() {
  local app="${1:?sign_notarize.sh app APP}"; shift
  [ -d "$app/Contents" ] || { echo "not an app: $app" >&2; exit 1; }
  app="${app%/}"
  local own="" ; local -a rel=() ents=()
  while [ $# -gt 0 ]; do
    case "$1" in
      --entitlements) own="${2:?--entitlements FILE}"; shift 2 ;;
      --entitlements-for) rel+=("${2:?--entitlements-for PATH FILE}"); ents+=("${3:?--entitlements-for PATH FILE}"); shift 3 ;;
      *) usage ;;
    esac
  done
  decide
  sign_flags
  [ "$ID" = "-" ] && echo "note: signed ad hoc: macOS asks once before the first open" >&2
  # Inner bundles (.app, .framework, .bundle, .appex, .xpc), deepest first; their main executables.
  local -a bundles=() mains=()
  while IFS= read -r b; do bundles+=("$b"); done < <(find "$app/Contents" -type d \( -name '*.app' -o -name '*.framework' \
      -o -name '*.bundle' -o -name '*.appex' -o -name '*.xpc' \) | awk '{ print gsub("/", "/"), $0 }' | sort -rn | cut -d' ' -f2-)
  for b in "$app" ${bundles[@]+"${bundles[@]}"}; do
    while IFS= read -r m; do mains+=("$m"); done < <(main_of "$b")
  done
  ent_for() {  # the entitlements flag for one path, if any
    local i
    [ "${#rel[@]}" -gt 0 ] || return 0
    for i in "${!rel[@]}"; do
      if [ "$1" = "$app/${rel[$i]}" ]; then printf '%s\n' "--entitlements" "${ents[$i]}"; return; fi
    done
  }
  local f m skip
  while IFS= read -r -d '' f; do
    [[ "$(file -b "$f")" == Mach-O* ]] || continue
    skip=0
    for m in ${mains[@]+"${mains[@]}"}; do [ "$f" = "$m" ] && skip=1; done
    [ "$skip" = 1 ] && continue
    local -a e=(); while IFS= read -r x; do e+=("$x"); done < <(ent_for "$f")
    codesign "${SIGN[@]}" ${e[@]+"${e[@]}"} "$f"
  done < <(find "$app/Contents" -type f -print0)
  for b in ${bundles[@]+"${bundles[@]}"}; do
    local -a e=(); while IFS= read -r x; do e+=("$x"); done < <(ent_for "$b")
    codesign "${SIGN[@]}" ${e[@]+"${e[@]}"} "$b"
  done
  if [ -n "$own" ]; then codesign "${SIGN[@]}" --entitlements "$own" "$app"; else codesign "${SIGN[@]}" "$app"; fi
  codesign --verify --deep --strict --verbose=2 "$app"
}

# limited SECS CMD...: CMD run in a process group of its own; past SECS the group is stopped (TERM, then KILL 5 s on)
# and the exit is 124, as timeout(1)'s. Otherwise CMD's own exit.
limited() {
  perl -MPOSIX=:sys_wait_h -e '
    my $t = shift; my $p = fork; die "fork: $!" unless defined $p;
    if (!$p) { setpgrp(0, 0); exec @ARGV or exit 127; }
    my $stop = sub {  # TERM, up to 5 s to go, then KILL
      kill "TERM", -$p;
      for (1 .. 50) { return if waitpid($p, WNOHANG) > 0; select(undef, undef, undef, 0.1); }
      kill "KILL", -$p; waitpid($p, 0);
    };
    $SIG{ALRM} = sub { $stop->(); exit 124; };
    $SIG{INT} = $SIG{TERM} = $SIG{HUP} = sub { $stop->(); exit 130; };
    alarm $t; waitpid($p, 0); alarm 0;
    exit($? & 127 ? 128 + ($? & 127) : $? >> 8);' "$@"
}
# A notarytool answer (submit --wait, or wait): "status id", or "" when there is none.
status_of() { printf '%s' "$1" | python3 -I -c 'import json,sys; d=json.load(sys.stdin); print(d.get("status",""), d.get("id",""))' 2>/dev/null || true; }
# The id of the latest submission named NAME made at or after SINCE (UTC, ISO 8601), from notarytool's history.
submitted_since() {
  local hist
  hist=$(limited 120 xcrun notarytool history --keychain-profile "$PROFILE" --output-format json 2>/dev/null) || return 0
  printf '%s' "$hist" | python3 -I -c '
import json, sys
name, since = sys.argv[1], sys.argv[2]
rows = [r for r in json.load(sys.stdin).get("history", []) if r.get("name") == name and r.get("createdDate", "")[:19] >= since[:19]]
rows.sort(key=lambda r: r.get("createdDate", ""))
print(rows[-1]["id"] if rows else "")' "$1" "$2" 2>/dev/null || true
}
# FILE notarized, or exit 1 with Apple's log.
submit() {
  local said status try since id rc
  echo "Notarizing $2 (a few minutes)..."
  for try in 1 2; do
    since=$(date -u -v-120S +%Y-%m-%dT%H:%M:%S)  # 2 min early: Apple's clock and ours may differ
    rc=0; said=$(limited "$LIMIT" xcrun notarytool submit "$1" --keychain-profile "$PROFILE" --wait --output-format json) || rc=$?
    status=$(status_of "$said")
    [ "$rc" = 124 ] || break
    echo "notarization: no answer in $LIMIT s (try $try of 2); notarytool's history read" >&2
    id=$(submitted_since "$(basename "$1")" "$since")
    if [ -n "$id" ]; then  # it went up: waited for, never sent twice
      echo "notarization: $id was submitted; waiting for it" >&2
      rc=0; said=$(limited "$LIMIT" xcrun notarytool wait "$id" --keychain-profile "$PROFILE" --output-format json) || rc=$?
      status=$(status_of "$said")
      [ "$rc" = 124 ] && status="" && echo "notarization: $id still unanswered after another $LIMIT s" >&2
      break
    fi
    [ "$try" = 2 ] && { echo "notarization: $2 timed out twice, nothing in notarytool's history" >&2; exit 1; }
    echo "notarization: nothing in notarytool's history since $since: submitted again" >&2
  done
  if [ "${status%% *}" != "Accepted" ]; then
    echo "notarization: ${status:-no answer}" >&2
    [ -n "${status#* }" ] && xcrun notarytool log "${status#* }" --keychain-profile "$PROFILE" >&2 || true
    exit 1
  fi
  echo "notarization: Accepted (${status#* })"
}
# The ticket stapled to PATH, retried while Apple's servers catch up with a fresh notarization.
staple() {
  local i
  for i in 1 2 3 4 5; do
    xcrun stapler staple "$1" && return 0
    [ "$i" = 5 ] || { echo "stapler: try $i of 5 failed, again in 30 s" >&2; sleep 30; }
  done
  echo "stapler: $1 could not be stapled" >&2
  exit 1
}
# Gatekeeper's verdict (spctl --assess ARGS), within RE_SPCTL_LIMIT.
gatekeeper() {
  local rc=0
  limited "$SPCTL_LIMIT" spctl --assess "$@" || rc=$?
  [ "$rc" = 124 ] && { echo "spctl: no verdict in $SPCTL_LIMIT s for ${*: -1}" >&2; exit 1; }
  [ "$rc" = 0 ] || exit "$rc"
}
cmd_notarize() {
  local app="${1:?sign_notarize.sh notarize APP}"
  [ -d "$app/Contents" ] || { echo "not an app: $app" >&2; exit 1; }
  app="${app%/}"
  decide
  [ "$NOTARIZE" = 1 ] || return 0
  local tmp; tmp=$(mktemp -d)
  local zip; zip="$tmp/$(basename "$app" .app).zip"  # its name in notarytool's history
  ditto -c -k --keepParent "$app" "$zip"
  submit "$zip" "$app"
  rm -rf "$tmp"
  staple "$app"
  xcrun stapler validate "$app"
  gatekeeper --type execute --verbose=2 "$app"
}
cmd_dmg() {
  local dmg="${1:?sign_notarize.sh dmg DMG [APP]}" app="${2:-}"
  [ -f "$dmg" ] || { echo "no DMG: $dmg" >&2; exit 1; }
  decide
  if [ "$ID" != "-" ]; then codesign --force --timestamp --sign "$ID" "$dmg"; fi
  [ "$NOTARIZE" = 1 ] || return 0
  submit "$dmg" "$dmg"
  staple "$dmg"
  xcrun stapler validate "$dmg"
  gatekeeper --type open --context context:primary-signature --verbose=2 "$dmg"
  if [ -n "$app" ]; then
    staple "$app"
    gatekeeper --type execute --verbose=2 "$app"
  fi
}

case "${1:-}" in
  check)
    decide
    if [ "$NOTARIZE" = 1 ]; then echo notarize; else echo "note: not notarized: $WHY (RE_ALLOW_UNSIGNED=1)" >&2; echo unsigned; fi ;;
  app) shift; cmd_app "$@" ;;
  notarize) shift; cmd_notarize "$@" ;;
  dmg) shift; cmd_dmg "$@" ;;
  *) usage ;;
esac
