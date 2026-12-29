# shellcheck shell=sh
# What in-fedora.sh and in-arch.sh share: the sources copied, compiled and
# tried, and the files of the two packages laid out in /tmp/window and in
# /tmp/tool. On these systems a package stays out of /usr/local: the command
# of the tool is in /usr/bin, and the window is told so.
name=manzolo-disks
tool=manzolo-disk-clone

# A copy to work on: the source is mounted read-only.
mkdir /work
tar -C /src --exclude=./build --exclude=./dist --exclude=./.git -cf - . |
  tar -C /work -xf -
cd /work
version=$(sed -n "s/^  version: '\(.*\)',$/\1/p" meson.build)
[ -n "$version" ] || { echo "no version in meson.build" >&2; exit 1; }
[ "$(sed -n 's/^# PKG_VERSION: //p' tool/$tool.sh)" = "$version" ] ||
  { echo "tool/$tool.sh and meson.build do not say the same version" >&2; exit 1; }

meson setup /tmp/build --prefix=/usr --buildtype=release -Dstrip=true \
  -Dtool=/usr/bin/$tool >/dev/null
meson compile -C /tmp/build
# A package is not made of a program that fails its tests: the window too,
# on a display nobody sees, and the tool with every command that writes
# replaced.
meson test -C /tmp/build --print-errorlogs
for script in tool/$tool.sh tool/$tool/*.sh; do bash -n "$script"; done
for t in safety menu-errors partition-table smaller-disk; do
  bash "tests/tool/$t-test.sh" >"/tmp/$t.log" 2>&1 ||
    { cat "/tmp/$t.log" >&2; echo "tests/tool/$t-test.sh fails" >&2; exit 1; }
  tail -n 1 "/tmp/$t.log"
done

DESTDIR=/tmp/window meson install -C /tmp/build --no-rebuild >/dev/null
install -D -m 644 LICENSE "/tmp/window/usr/share/licenses/$name/LICENSE"
grep -q ">/usr/bin/$tool<" /tmp/window/usr/share/polkit-1/actions/it.manzolo.Disks.policy

mkdir -p /tmp/tool/usr/bin "/tmp/tool/usr/share/$tool/$tool"
install -m 755 "tool/$tool.sh" "/tmp/tool/usr/share/$tool/$tool.sh"
install -m 644 tool/$tool/*.sh "/tmp/tool/usr/share/$tool/$tool/"
printf '#!/bin/bash\nexec /usr/share/%s/%s.sh "$@"\n' "$tool" "$tool" > "/tmp/tool/usr/bin/$tool"
chmod 755 "/tmp/tool/usr/bin/$tool"
install -D -m 644 LICENSE "/tmp/tool/usr/share/licenses/$tool/LICENSE"
install -D -m 644 tool/README.md "/tmp/tool/usr/share/doc/$tool/README.md"

window_summary='Disks drawn as they are, to copy and to make images of'
tool_summary='Copies disks and partitions, to other disks and to images'
