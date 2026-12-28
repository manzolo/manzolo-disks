#!/bin/sh
# Installs the package in a clean container, as a user would, and starts
# the program there on a display nobody sees.
#
#   packaging/check-deb.sh FILE.deb [IMAGE]       default image: debian:13
#
# FILE.deb is the package of the window; the one of the tool, of the same
# version, is taken from beside it. It passes if apt installs the two with
# their dependencies, the files a desktop needs are in their place, the tool
# answers, and the program is still running, with a window open, after three
# seconds. OLD=DIR: the packages in DIR (an older window and tool) are
# installed first, and the new ones over them, as an update does.
set -eu

deb=$(readlink -f "$1")
image=${2:-debian:13}

version=$(dpkg-deb -f "$deb" Version)
tool=$(dirname "$deb")/manzolo-disk-clone_${version}_all.deb
[ -f "$tool" ] || { echo "$tool is not there: make deb builds the two" >&2; exit 1; }
old=${OLD:+$(readlink -f "$OLD")}

docker run --rm -i -v "$deb:/tmp/new/manzolo-disks.deb:ro" -v "$tool:/tmp/new/manzolo-disk-clone.deb:ro" \
  ${old:+-v "$old:/tmp/old:ro"} "$image" sh -s <<'INSIDE'
set -eu
export DEBIAN_FRONTEND=noninteractive
apt-get update -qq
if [ -d /tmp/old ]; then
  apt-get install -y -qq --no-install-recommends /tmp/old/*.deb >/dev/null
  was="from $(dpkg-query -W -f='${Version}' manzolo-disks) and $(dpkg-query -W -f='${Version}' manzolo-disk-clone), "
fi
apt-get install -y -qq --no-install-recommends /tmp/new/manzolo-disks.deb \
  /tmp/new/manzolo-disk-clone.deb libgtk-3-bin >/dev/null

[ "$(dpkg-query -W -f='${Version}' manzolo-disk-clone)" = "$(dpkg-query -W -f='${Version}' manzolo-disks)" ]
command -v manzolo-disk-clone >/dev/null
# the window alone is refused: it asks for the tool of its version
if apt-get install -y -qq --no-install-recommends --allow-downgrades -s manzolo-disk-clone- 2>/dev/null |
  grep -q '^Remv manzolo-disks'; then :; else
  echo "the tool can be removed and the window stays" >&2; exit 1
fi
manzolo-disk-clone --list >/dev/null ||
  { echo "manzolo-disk-clone --list does not answer" >&2; exit 1; }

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
echo "ok: ${was:-}manzolo-disks and manzolo-disk-clone $(dpkg-query -W -f='${Version}' manzolo-disks) install and start on $PRETTY_NAME"
INSIDE
