#!/bin/sh
# The part of build-deb.sh that runs inside the container: compiles, runs
# the tests (the window too, on a display nobody sees, with a tool that only
# talks), and puts the installed files in a .deb under /out.
set -eu

name=manzolo-disks
export DEBIAN_FRONTEND=noninteractive

apt-get update -qq
apt-get install -y -qq --no-install-recommends \
  build-essential meson ninja-build pkg-config libgtk-3-dev libgtk-3-bin \
  librsvg2-common adwaita-icon-theme fonts-dejavu-core python3 dpkg-dev >/dev/null

# A copy to work on: the source is mounted read-only.
mkdir /work
tar -C /src --exclude=./build --exclude=./dist --exclude=./.git -cf - . |
  tar -C /work -xf -
cd /work

version=$(sed -n "s/^  version: '\(.*\)',$/\1/p" meson.build)
arch=$(dpkg --print-architecture)
[ -n "$version" ] || { echo "no version in meson.build" >&2; exit 1; }

meson setup /tmp/build --prefix=/usr --buildtype=release -Dstrip=true >/dev/null
meson compile -C /tmp/build
# A package is not made of a program that fails its tests.
meson test -C /tmp/build --print-errorlogs
mkdir -p /out/snapshots
cp -r /tmp/build/snapshots/. /out/snapshots/
chown -R "$HOST_UID:$HOST_GID" /out/snapshots

pkg=/tmp/pkg
DESTDIR=$pkg meson install -C /tmp/build --no-rebuild >/dev/null
install -D -m 644 LICENSE "$pkg/usr/share/doc/$name/copyright"

mkdir -p /tmp/shlibs/debian
printf 'Source: %s\n\nPackage: %s\nArchitecture: any\n' "$name" "$name" \
  > /tmp/shlibs/debian/control
depends=$(cd /tmp/shlibs && dpkg-shlibdeps -O "$pkg/usr/bin/$name" |
  sed -n 's/^shlibs:Depends=//p')
[ -n "$depends" ] || { echo "no dependencies found" >&2; exit 1; }
# The icons are SVG: GTK draws them only with this loader, which GTK merely
# recommends, and a system installed without recommends lacks.
depends="$depends, librsvg2-common"

mkdir "$pkg/DEBIAN"
cat > "$pkg/DEBIAN/control" <<CONTROL
Package: $name
Version: $version
Architecture: $arch
Maintainer: Manzolo <manzolo@libero.it>
Installed-Size: $(du -sk --exclude=DEBIAN "$pkg" | cut -f1)
Depends: $depends
Recommends: manzolo-disk-clone (>= 2.11.0), pkexec | policykit-1, udisks2
Section: admin
Priority: optional
Description: disks drawn as they are, to copy and to make images of
 A window in C and GTK3 that shows every disk as a bar, its partitions by
 where they are and how full: copy a disk and paste it on another, a
 smaller one too if the partitions fit; make an image of a disk (QCOW2,
 VHD, VMDK, VDI, RAW); write an image back on a disk; make an image of
 another image. The work is done by manzolo-disk-clone, whose questions
 are shown before anything is written.
CONTROL

deb=/out/${name}_${version}_${arch}.deb
dpkg-deb --root-owner-group --build "$pkg" "$deb" >/dev/null
chown "$HOST_UID:$HOST_GID" "$deb"
echo "built $deb"
