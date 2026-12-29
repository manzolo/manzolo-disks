#!/bin/sh
# Builds the two packages, window and tool, of another Linux, in a clean
# container of its own:
#
#   packaging/build-linux.sh fedora     two .rpm, for the Fedora of now
#   packaging/build-linux.sh arch       two .pkg.tar.zst, for Arch and its kin
#
# Prints the path of the package of the window; the one of the tool is beside
# it. They go to dist/, the log to stderr. The Debian ones are build-deb.sh.
# Needs docker.
set -eu

root=$(cd "$(dirname "$0")/.." && pwd)
case ${1:-} in
  fedora) image=fedora:latest ending=rpm ;;
  arch)   image=archlinux:latest ending=pkg.tar.zst ;;
  *) echo "usage: $0 fedora|arch" >&2; exit 2 ;;
esac

mkdir -p "$root/dist"
docker run --rm \
  -v "$root:/src:ro" -v "$root/dist:/out" \
  -e HOST_UID="$(id -u)" -e HOST_GID="$(id -g)" \
  "$image" sh "/src/packaging/in-$1.sh" >&2

# The newest package of the window: the one just built.
ls -t "$root"/dist/manzolo-disks-[0-9]*."$ending" | head -n 1
