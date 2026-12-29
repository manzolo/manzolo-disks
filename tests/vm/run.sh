#!/bin/bash
# The battery: the window with a real mouse, the real tool and disks to throw away, in virtual
# machines made for it. Nothing on this computer is written, except the cache directory.
#
#   tests/vm/run.sh prepare [fedora|arch]   the machine of the lab with a display and a mouse (once)
#   tests/vm/run.sh PACKAGE [SECTIONS]...   PACKAGE is the window (.deb, .rpm or .pkg.tar.zst: it tells
#                                      the system), the tool is taken from beside it; one machine for
#                                      each argument, side by side:
#                                      run.sh dist/x.deb "language menus" "copy" "image stop"
#
# The machine of Fedora or of Arch is the one tests/lab/other-linux.sh made, which is to be run first.
#
# It stands on the lab of BashCollection (tests/lab, "lab.sh prepare" first): BASHCOLLECTION tells
# where that is. VM_JOBS (3) machines at a time. The logs and the pictures: ~/.cache/manzolo-disks-vm
set -uo pipefail
HERE=$(dirname "$(readlink -f "${BASH_SOURCE[0]}")")
ROOT=$(cd "$HERE/../.." && pwd)
BASH_COLLECTION=${BASHCOLLECTION:-$HOME/Workspaces/BashCollection}
LAB=${LAB_DIR:-$HOME/.cache/bashcollection-lab}
DIR=$HOME/.cache/manzolo-disks-vm
die() { echo "vm: $*" >&2; exit 1; }
[ $# -gt 0 ] || { sed -n '2,/^set/{/^#/p}' "$0" | sed 's/^# \?//'; exit 2; }
# the system: told after "prepare", or by the kind of the package
case ${1##*/} in
    prepare) system=${2:-} ;;
    *.rpm) system=fedora ;;
    *.pkg.tar.zst) system=arch ;;
    *) system= ;;
esac
case $system in
    '') PACKAGES="xvfb openbox xdotool at-spi2-core python3-pyatspi gir1.2-atspi-2.0 python3-gi dbus-x11 dbus-user-session
            udisks2 polkitd pkexec libgtk-3-0t64 librsvg2-common adwaita-icon-theme fonts-dejavu-core imagemagick gdb x11-utils
            exfatprogs dmsetup zenity"
        install="export DEBIAN_FRONTEND=noninteractive; apt-get update -q && apt-get install -qy --no-install-recommends"
        first="$BASH_COLLECTION/tests/lab/lab.sh prepare" ;;
    fedora) PACKAGES="xorg-x11-server-Xvfb openbox xdotool at-spi2-core python3-pyatspi python3-gobject dbus-daemon udisks2 polkit
            gtk3 librsvg2 adwaita-icon-theme dejavu-sans-fonts ImageMagick gdb xprop xwininfo xdpyinfo exfatprogs zenity"
        install="dnf -q -y install"
        LAB=$HOME/.cache/manzolo-disks-lab-fedora DIR=$DIR-fedora first="$ROOT/tests/lab/other-linux.sh fedora simple" ;;
    arch) PACKAGES="xorg-server-xvfb openbox xdotool at-spi2-core python-atspi python-gobject dbus udisks2 polkit
            gtk3 librsvg adwaita-icon-theme ttf-dejavu imagemagick gdb xorg-xprop xorg-xwininfo xorg-xdpyinfo exfatprogs zenity"
        install="pacman -Sy --noconfirm --needed"
        LAB=$HOME/.cache/manzolo-disks-lab-arch DIR=$DIR-arch first="$ROOT/tests/lab/other-linux.sh arch simple" ;;
    *) die "which system? fedora or arch (nothing: Ubuntu)" ;;
esac
[ -f "$LAB/machine.qcow2" ] || die "first: $first"
mkdir -p "$DIR"
for f in key key.pub debian.qcow2 ubuntu.img; do [ -e "$DIR/$f" ] || [ ! -e "$LAB/$f" ] || ln -s "$LAB/$f" "$DIR/$f"; done

prepare() {
    [ ! -f "$DIR/machine.qcow2" ] || { echo "the machine is there: $DIR/machine.qcow2"; return; }
    local disk=$DIR/prepare.qcow2 port=23990 n
    qemu-img create -q -f qcow2 -b "$LAB/machine.qcow2" -F qcow2 "$disk" || exit 1
    qemu-system-x86_64 -machine q35,accel=kvm -cpu host -smp 4 -m 3072 -display none -serial "file:$DIR/prepare.console" \
        -pidfile "$DIR/prepare.pid" -daemonize -drive "file=$disk,if=none,id=sys,cache=unsafe" -device virtio-blk-pci,drive=sys \
        -netdev "user,id=n,hostfwd=tcp:127.0.0.1:$port-:22" -device virtio-net-pci,netdev=n -device virtio-rng-pci || exit 1
    in_it() { ssh -q -i "$DIR/key" -o StrictHostKeyChecking=no -o UserKnownHostsFile=/dev/null -o ConnectTimeout=3 -p $port root@127.0.0.1 "$@"; }
    for ((n = 0; n < 180; n++)); do in_it true && break; sleep 1; done
    # shellcheck disable=SC2086  # words
    in_it "$install $(echo $PACKAGES) && echo INSTALLED; sync; systemctl poweroff" > "$DIR/prepare.log" 2>&1
    for ((n = 0; n < 120; n++)); do kill -0 "$(cat "$DIR/prepare.pid" 2>/dev/null)" 2>/dev/null || break; sleep 1; done
    grep -qx INSTALLED "$DIR/prepare.log" || die "the packages were not installed: $DIR/prepare.log"
    mv "$disk" "$DIR/machine.qcow2"; echo ready
}

if [ "$1" = prepare ]; then prepare; exit; fi
[ -f "$1" ] || die "no package $1"
[ -f "$DIR/machine.qcow2" ] || die "first: $0 prepare"
package=$(readlink -f "$1"); shift
beside=$(dirname "$package") file=$(basename "$package")
case $file in
    *.rpm) ending=rpm; file=${file#manzolo-disks-}; tool=$beside/manzolo-disk-clone-${file%.x86_64.rpm}.noarch.rpm ;;
    *.pkg.tar.zst) ending=pkg.tar.zst; file=${file#manzolo-disks-}; tool=$beside/manzolo-disk-clone-${file%-x86_64.pkg.tar.zst}-any.pkg.tar.zst ;;
    *) ending=deb; tool=$beside/manzolo-disk-clone_$(dpkg-deb -f "$package" Version)_all.deb ;;
esac
[ -f "$tool" ] || die "$tool is not there: the two packages are built together"
[ $# -gt 0 ] || set -- ""

# what goes in the machine, in /src: the two packages, the sources of the window, the suite
stage=$(mktemp -d "$DIR/stage.XXXXXX")
mkdir -p "$stage/lab/guest" "$stage/source/window"
cp "$BASH_COLLECTION/tests/lab/lab.sh" "$stage/lab/"
cp "$BASH_COLLECTION/tests/lab/guest/lib.sh" "$HERE/manzolo-disks.sh" "$HERE"/*.py "$stage/lab/guest/"
cp -r "$ROOT/src" "$stage/source/window/"
cp "$package" "$stage/source/window/manzolo-disks.$ending"; cp "$tool" "$stage/source/window/manzolo-disk-clone.$ending"

slot=0 failed=0
for sections in "$@"; do
    while [ "$(jobs -rp | wc -l)" -ge "${VM_JOBS:-3}" ]; do wait -n || failed=1; done
    slot=$((slot + 1))
    ( LAB_DIR=$DIR LAB_SOURCE=$stage/source LAB_SLOT=${VM_NAME:-w}$slot ONLY=$sections "$stage/lab/lab.sh" run manzolo-disks < /dev/null | sed "s/^/[$sections] /"; exit "${PIPESTATUS[0]}" ) &
done
while [ "$(jobs -rp | wc -l)" -gt 0 ]; do wait -n || failed=1; done
rm -rf "${stage:?}"
exit $failed
