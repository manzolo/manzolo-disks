#!/bin/bash
# What udisksctl would answer, for the stick of tests/fake-tool.sh: nothing is
# mounted anywhere. FAKE_STATE is the folder the two share.
set -u
state=${FAKE_STATE:?}
[ "${2:-}" = -b ] || exit 2
case $1 in
  mount)
    [ "$3" = /dev/sdc1 ] || { echo "Error mounting $3: not a filesystem this test knows" >&2; exit 1; }
    echo /media/tester/FOTO > "$state/mounted"; echo "Mounted $3 at /media/tester/FOTO" ;;
  unmount)
    [ -e "$state/mounted" ] || { echo "Error unmounting $3: it is not mounted" >&2; exit 1; }
    rm -f "$state/mounted"; echo "Unmounted $3." ;;
  power-off)
    [ ! -e "$state/mounted" ] || { echo "Error powering off $3: it is in use" >&2; exit 1; }
    : > "$state/gone" ;;
  *) exit 2 ;;
esac
