#!/bin/sh
# The part of build-deb.sh that runs inside the container: compiles, runs
# the tests (the window too, on a display nobody sees, with a tool that only
# talks), and puts the installed files in a .deb under /out. Then the package
# of the tool, manzolo-disk-clone, which is a script: the two have one
# version, and the window asks for the tool of that same version.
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
Depends: $depends, manzolo-disk-clone (= $version)
Recommends: pkexec | policykit-1, udisks2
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

# The tool. Where its package has always put it: the script and its modules in
# /usr/share/manzolo-disk-clone, the command in /usr/local/bin.
tool=manzolo-disk-clone
[ "$(sed -n 's/^# PKG_VERSION: //p' tool/$tool.sh)" = "$version" ] ||
  { echo "tool/$tool.sh and meson.build do not say the same version" >&2; exit 1; }
for script in tool/$tool.sh tool/$tool/*.sh; do bash -n "$script"; done
pkg=/tmp/pkg-tool
mkdir -p "$pkg/DEBIAN" "$pkg/usr/local/bin" "$pkg/usr/share/$tool/$tool"
install -m 755 tool/$tool.sh "$pkg/usr/share/$tool/$tool.sh"
install -m 644 tool/$tool/*.sh "$pkg/usr/share/$tool/$tool/"
printf '#!/bin/bash\nexec /usr/share/%s/%s.sh "$@"\n' "$tool" "$tool" > "$pkg/usr/local/bin/$tool"
chmod 755 "$pkg/usr/local/bin/$tool"
install -D -m 644 LICENSE "$pkg/usr/share/doc/$tool/copyright"
install -D -m 644 tool/README.md "$pkg/usr/share/doc/$tool/README.md"
field() { sed -n "s/^# PKG_$1: //p" tool/$tool.sh; }
cat > "$pkg/DEBIAN/control" <<CONTROL
Package: $tool
Version: $version
Architecture: all
Maintainer: Manzolo <manzolo@libero.it>
Installed-Size: $(du -sk --exclude=DEBIAN "$pkg" | cut -f1)
Depends: $(field DEPENDS)
Recommends: $(field RECOMMENDS)
Section: admin
Priority: optional
Homepage: $(field HOMEPAGE)
Description: copies disks and partitions, to other disks and to images
 A tool for the terminal, with menus or without: a disk to another disk, a
 smaller one too if what is in use fits; a disk to an image (QCOW2, VHD,
 VMDK, VDI, RAW) and back; one partition into a free space. Only what is
 in use is read, identifiers are kept or made new, LUKS and LVM are
 understood, and a dry run tells what would be done. Manzolo Disks is its
 window.
CONTROL
deb=/out/${tool}_${version}_all.deb
dpkg-deb --root-owner-group --build "$pkg" "$deb" >/dev/null
chown "$HOST_UID:$HOST_GID" "$deb"
echo "built $deb"
