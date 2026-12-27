#!/bin/sh
# Installs the package in a clean container, as a user would, and starts
# the program there on a display nobody sees.
#
#   packaging/check-deb.sh FILE.deb [IMAGE]       default image: debian:13
#
# It passes if apt installs the package with its dependencies, the files a
# desktop needs are in their place and the program is still running, with a
# window open, after three seconds. manzolo-disk-clone is not there: the
# window says so, and that is all it can do in a container.
set -eu

deb=$(readlink -f "$1")
image=${2:-debian:13}

docker run --rm -i -v "$deb:/tmp/package.deb:ro" "$image" sh -s <<'INSIDE'
set -eu
export DEBIAN_FRONTEND=noninteractive
apt-get update -qq
apt-get install -y -qq --no-install-recommends /tmp/package.deb libgtk-3-bin \
  >/dev/null

test -x /usr/bin/manzolo-disks
dpkg -s librsvg2-common >/dev/null 2>&1 ||
  { echo "librsvg2-common did not come with the package" >&2; exit 1; }
test -f /usr/share/applications/it.manzolo.Disks.desktop
test -f /usr/share/icons/hicolor/scalable/apps/it.manzolo.Disks.svg
test -f /usr/share/polkit-1/actions/it.manzolo.Disks.policy
test -f /usr/share/doc/manzolo-disks/copyright
[ "$(manzolo-disks --version)" = "manzolo-disks $(dpkg-query -W -f='${Version}' manzolo-disks)" ]

broadwayd :5 >/dev/null 2>&1 &
sleep 1
status=0
GDK_BACKEND=broadway BROADWAY_DISPLAY=:5 \
  timeout 3 manzolo-disks 2>/tmp/errors || status=$?
# 124: still running when the time was up.
if [ "$status" -ne 124 ]; then
  echo "the program ended by itself (status $status)" >&2
  cat /tmp/errors >&2
  exit 1
fi
if grep -E 'CRITICAL|cannot open display|error' /tmp/errors >&2; then
  exit 1
fi
. /etc/os-release
echo "ok: manzolo-disks $(dpkg-query -W -f='${Version}' manzolo-disks) installs and starts on $PRETTY_NAME"
INSIDE
