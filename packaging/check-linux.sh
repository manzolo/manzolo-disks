#!/bin/sh
# Installs the two packages, .rpm or .pkg.tar.zst, in a clean container, as
# a user would, and starts the program there on a display nobody sees.
#
#   packaging/check-linux.sh FILE      the package of the window
#
# The one of the tool, of the same version, is taken from beside it. It
# passes if the two install with their dependencies, the window is refused
# without the tool, the files a desktop needs are in their place, the tool
# answers, and the program is still running, with a window open, after three
# seconds. The Debian one is check-deb.sh.
set -eu

file=$(readlink -f "$1")
dir=$(dirname "$file")
case $file in
  *.rpm) image=fedora:latest
    tool=$(ls "$dir"/manzolo-disk-clone-"$(basename "$file" | sed 's/^manzolo-disks-\(.*\)\.[^.]*\.rpm$/\1/')".noarch.rpm)
    install='dnf -q -y --setopt=install_weak_deps=False install /pkg/window.rpm /pkg/tool.rpm /usr/bin/broadwayd'
    alone='dnf -q -y --setopt=install_weak_deps=False install /pkg/window.rpm'
    version='rpm -q --qf %{VERSION}' end=rpm ;;
  *.pkg.tar.zst) image=archlinux:latest
    tool=$(ls "$dir"/manzolo-disk-clone-"$(basename "$file" | sed 's/^manzolo-disks-\(.*\)-x86_64\.pkg\.tar\.zst$/\1/')"-any.pkg.tar.zst)
    install='pacman -Sy >/dev/null && pacman -U --noconfirm /pkg/window.pkg.tar.zst /pkg/tool.pkg.tar.zst'
    alone='pacman -Sy >/dev/null && pacman -U --noconfirm /pkg/window.pkg.tar.zst'
    version='pacman -Q' end=pkg.tar.zst ;;
  *) echo "$0: not an .rpm or a .pkg.tar.zst: $file" >&2; exit 2 ;;
esac

docker run --rm -i -v "$file:/pkg/window.$end:ro" -v "$tool:/pkg/tool.$end:ro" \
  -e INSTALL="$install" -e ALONE="$alone" -e VERSION="$version" "$image" sh -s <<'INSIDE'
set -eu
trap '[ $? = 0 ] || echo "check-linux.sh: a check did not pass (sh -x tells which)" >&2' EXIT
# the window alone is refused: it asks for the tool of its version
if sh -c "$ALONE" >/tmp/alone.log 2>&1; then
  echo "the window installs without the tool" >&2; exit 1
fi
grep -q 'manzolo-disk-clone' /tmp/alone.log ||
  { echo "the window alone is refused, but not for the tool:" >&2; tail -n 5 /tmp/alone.log >&2; exit 1; }
sh -c "$INSTALL" >/tmp/install.log 2>&1 || { tail -n 20 /tmp/install.log >&2; exit 1; }

window=$($VERSION manzolo-disks | sed 's/^manzolo-disks //; s/-[0-9]*$//')
[ "$($VERSION manzolo-disk-clone | sed 's/^manzolo-disk-clone //; s/-[0-9]*$//')" = "$window" ]
test -x /usr/bin/manzolo-disk-clone
[ "$(manzolo-disk-clone --version)" = "manzolo-disk-clone $window" ] ||
  { echo "manzolo-disk-clone --version: $(manzolo-disk-clone --version 2>&1)" >&2; exit 1; }
manzolo-disk-clone --list >/dev/null ||
  { echo "manzolo-disk-clone --list does not answer" >&2; exit 1; }

test -x /usr/bin/manzolo-disks
[ "$(manzolo-disks --version)" = "manzolo-disks $window" ]
test -f /usr/share/applications/it.manzolo.Disks.desktop
test -f /usr/share/icons/hicolor/scalable/apps/it.manzolo.Disks.svg
test -f /usr/share/licenses/manzolo-disks/LICENSE
test -f /usr/share/licenses/manzolo-disk-clone/LICENSE
# pkexec is told the path the tool really has
grep -q '>/usr/bin/manzolo-disk-clone<' /usr/share/polkit-1/actions/it.manzolo.Disks.policy
if find /usr/local -type f | grep -q .; then
  echo "something was put in /usr/local:" >&2; find /usr/local -type f >&2; exit 1
fi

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
echo "ok: manzolo-disks and manzolo-disk-clone $window install and start on $PRETTY_NAME"
INSIDE
