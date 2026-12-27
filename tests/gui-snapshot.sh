#!/bin/sh
# Opens the real window on a Broadway display (GTK's own, drawn in memory:
# nothing appears on screen), drives it as a person would and saves a
# picture of every step. The tool it talks to is tests/fake-tool.sh: no disk
# is read or written.
#
#   tests/gui-snapshot.sh [OUTPUT_DIR]      default: build/snapshots
#
# Needs broadwayd (Debian/Ubuntu: libgtk-3-bin). Exits non-zero if one of
# the checks made along the way fails.
set -eu

root=$(cd "$(dirname "$0")/.." && pwd)
out=${1:-$root/build/snapshots}
display=${GUI_DISPLAY:-:96}

# Without broadwayd there is nothing to run on: skipped (77, for meson).
command -v broadwayd >/dev/null 2>&1 || {
  echo "broadwayd is missing: the window test is skipped" >&2
  exit 77
}
build=${GUI_SNAPSHOT_BUILD:-$root/build}
if [ -z "${GUI_SNAPSHOT_BUILD:-}" ] &&
   ! log=$(meson compile -C "$build" gui-snapshot 2>&1); then
  printf '%s\n' "$log" >&2
  exit 1
fi
mkdir -p "$out/it"

# The settings of the person at the keyboard stay out of it.
config=$(mktemp -d)
server=''
trap 'kill $server 2>/dev/null || true; rm -rf "$config"' EXIT

# A display for every run: broadwayd does not always outlive its client.
run() {   # OUTPUT [LANGUAGE]: a GTK critical is a bug, and stops the run
  broadwayd "$display" >/dev/null 2>&1 &
  server=$!
  sleep 1
  result=0
  rm -rf "$config/state"; mkdir -p "$config/state"
  G_DEBUG=fatal-criticals GDK_BACKEND=broadway BROADWAY_DISPLAY=$display \
    XDG_CONFIG_HOME=$config XDG_DATA_HOME=$config/data \
    MANZOLO_DISKS_UDISKS=$root/tests/fake-udisks.sh FAKE_STATE=$config/state \
    MANZOLO_DISKS_HELPER=$root/tests/fake-tool.sh FAKE_SPEED=${FAKE_SPEED:-0.04} \
    "$build/gui-snapshot" "$@" || result=1
  kill $server 2>/dev/null
  wait $server 2>/dev/null || true
  return $result
}
status=0
run "$out" || status=1
run "$out/it" it || status=1
FAKE_FAIL=list run "$out" || status=1

for picture in 01-disks.png 03-paste-smaller.png 05-progress.png 12-stopped.png \
               it/01-disks.png 20-cannot-read.png; do
  test -s "$out/$picture" || {
    echo "FAILED: missing picture $picture" >&2
    status=1
  }
done
exit $status
