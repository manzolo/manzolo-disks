#!/bin/sh
# The part of build-linux.sh that runs inside Fedora: compiles, runs the
# tests, and puts the installed files in two .rpm, window and tool.
set -eu

dnf -q -y install gcc meson ninja-build pkgconf-pkg-config gtk3-devel rpm-build \
  /usr/bin/broadwayd librsvg2 adwaita-icon-theme dejavu-sans-fonts python3 \
  gdisk dosfstools parted util-linux file qemu-img jq dialog >/dev/null
. /src/packaging/in-linux.sh

# The libraries the window needs are found by rpm itself. librsvg2 draws the
# icons, all SVG: GTK alone does not ask for it. The tool is a script: what
# it calls is named here, by the names Fedora gives.
spec() {   # NAME FILES-DIR: the lines every spec has
  cat <<SPEC
%global debug_package %{nil}
Name: $1
Version: $version
Release: 1%{?dist}
License: MIT
URL: https://github.com/manzolo/$name
SPEC
}
# the files, and the folders that are of the package alone: removed with it
files() {
  (cd "$1" && find . -type d -name 'manzolo-*' | sed 's/^\./%dir /'
   cd "$1" && find . \( -type f -o -type l \) | sed 's/^\.//')
}

{ spec $name; cat <<SPEC; } > /tmp/window.spec
Summary: $window_summary
Requires: $tool = $version, librsvg2, hicolor-icon-theme, polkit
Recommends: udisks2

%description
A window in C and GTK3 that shows every disk as a bar, its partitions by
where they are and how full: copy a disk and paste it on another, a smaller
one too if the partitions fit; make an image of a disk; write an image back
on a disk. The work is done by manzolo-disk-clone, whose questions are shown
before anything is written.

%install
cp -a /tmp/window/. %{buildroot}/

%files
$(files /tmp/window)
SPEC

{ spec $tool; cat <<SPEC; } > /tmp/tool.spec
Summary: $tool_summary
BuildArch: noarch
Requires: bash >= 4.0, dialog, partclone, qemu-img, parted, gdisk, pv, device-mapper, util-linux, e2fsprogs, ncurses, bc, procps-ng, diffutils, coreutils
Recommends: cryptsetup, lvm2, rsync, dosfstools, exfatprogs, xfsprogs, btrfs-progs, ntfs-3g, ntfsprogs, mtools, python3

%description
A tool for the terminal, with menus or without: a disk to another disk, a
smaller one too if what is in use fits; a disk to an image (QCOW2, VHD,
VMDK, VDI, RAW) and back; one partition into a free space. Only what is in
use is read, identifiers are kept or made new, LUKS and LVM are understood,
and a dry run tells what would be done. Manzolo Disks is its window.

%install
cp -a /tmp/tool/. %{buildroot}/

%files
$(files /tmp/tool)
SPEC

for one in window tool; do
  rpmbuild -bb --define "_rpmdir /tmp/rpms" "/tmp/$one.spec" >/dev/null
done
cp /tmp/rpms/*/*.rpm /out/
chown "$HOST_UID:$HOST_GID" /out/*.rpm
ls /tmp/rpms/*/*.rpm
