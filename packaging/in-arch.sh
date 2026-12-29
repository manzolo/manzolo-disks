#!/bin/sh
# The part of build-linux.sh that runs inside Arch: compiles, runs the tests,
# and has makepkg put the installed files in two .pkg.tar.zst, window and
# tool.
set -eu

pacman -Syu --noconfirm --needed base-devel meson gtk3 librsvg adwaita-icon-theme \
  ttf-dejavu python gptfdisk dosfstools parted util-linux file qemu-img jq dialog >/dev/null
. /src/packaging/in-linux.sh

# makepkg refuses to run as root: it only packs what is laid out already.
useradd -m maker
pkgbuild() {   # NAME FILES-DIR ARCH SUMMARY: the lines every PKGBUILD has
  mkdir -p "/package/$1"
  cat > "/package/$1/PKGBUILD" <<PKGBUILD
pkgname=$1
pkgver=$version
pkgrel=1
pkgdesc='$4'
arch=($3)
url='https://github.com/manzolo/$name'
license=(MIT)
options=(!debug !strip)
package() { cp -a $2/. "\$pkgdir/"; }
PKGBUILD
}
pkgbuild $name /tmp/window x86_64 "$window_summary"
cat >> /package/$name/PKGBUILD <<PKGBUILD
depends=('gtk3' 'librsvg' 'hicolor-icon-theme' 'polkit' '$tool=$version')
optdepends=('udisks2: mount, unmount and eject')
PKGBUILD
# What the tool calls, by the names Arch gives.
pkgbuild $tool /tmp/tool any "$tool_summary"
cat >> /package/$tool/PKGBUILD <<PKGBUILD
depends=('bash' 'dialog' 'partclone' 'qemu-img' 'parted' 'gptfdisk' 'pv' 'device-mapper' 'util-linux' 'e2fsprogs' 'ncurses' 'bc' 'procps-ng' 'diffutils' 'coreutils')
optdepends=('cryptsetup: LUKS' 'lvm2: LVM' 'rsync: partitions copied file by file' 'dosfstools: FAT'
            'exfatprogs: exFAT' 'xfsprogs: XFS' 'btrfs-progs: Btrfs' 'ntfs-3g: NTFS, with ntfsprogs' 'ntfsprogs: NTFS, with ntfs-3g' 'mtools: the identifier of a FAT'
            'python: the marks hidden, system and read only, when a FAT or an exFAT is made again')
PKGBUILD
chown -R maker /package
for one in $tool $name; do
  # -d: the tool is not installed here, and the window asks for it
  su maker -c "cd /package/$one && PACKAGER='Manzolo <manzolo@libero.it>' makepkg -d --noconfirm" >/dev/null
done
cp /package/*/*.pkg.tar.zst /out/
chown "$HOST_UID:$HOST_GID" /out/*.pkg.tar.zst
ls /package/*/*.pkg.tar.zst
