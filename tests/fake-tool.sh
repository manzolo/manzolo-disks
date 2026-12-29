#!/bin/bash
# A tool that only talks: what manzolo-disk-clone writes without its menus,
# for disks that are nowhere. The tests and the pictures of the window run
# on this, so that no disk is ever read or written by them.
#
#   FAKE_SPEED   seconds between two steps of a copy (default 0.02)
#   FAKE_BEFORE_PID  seconds before it says who it is (default 0)
#   FAKE_PARENT  --stop is refused to who is not a child of this process
#   FAKE_STATE   a folder: tests/fake-udisks.sh writes in it where the partition
#                of the stick is mounted ("mounted"), and that the stick was
#                disconnected ("gone")
#   FAKE_FAIL    "list": the disks cannot be read; "copy": a copy fails
#   FAKE_SWAP    the serial number of /dev/sdb: another disk under that name
set -u
G=$((1000 * 1000 * 1000)) M=$((1024 * 1024))
ev() { local IFS=$'\t'; printf '@@\t%s\n' "$*"; }

list() {
  [ "${FAKE_FAIL:-}" = list ] && exit 1
  p() { local IFS=$'\t'; printf '%s\n' "$*"; }
  p disk /dev/nvme0n1 $((500 * G)) 512 gpt yes 0 0 nvme S5XAMPLE0001 "Aurora NVMe 500"
  p part /dev/nvme0n1p1 /dev/nvme0n1 1 $M $((512 * M)) vfat $((34 * M)) /boot/efi "EFI System" -
  p part /dev/nvme0n1p2 /dev/nvme0n1 2 $((513 * M)) $((400 * G)) ext4 $((212 * G)) / "Linux filesystem" system
  p part /dev/nvme0n1p3 /dev/nvme0n1 3 $((513 * M + 400 * G)) $((16 * G)) swap 0 - "Linux swap" -
  p disk /dev/sda $((250 * G)) 512 gpt no 0 0 sata S2EXAMPLE250 "Borea SSD 250"
  p part /dev/sda1 /dev/sda 1 $M $((512 * M)) vfat $((6 * M)) - "EFI System" -
  p part /dev/sda2 /dev/sda 2 $((513 * M)) $((31 * G)) ext4 $((16 * G)) - "Linux filesystem" ROOT "root of Borea"
  # FAKE_SWAP: under the name /dev/sdb there is another disk now
  p disk /dev/sdb $((50 * G)) 512 gpt no 0 0 sata "${FAKE_SWAP:-S3EXAMPLE050}" "Zefiro SSD 50"
  p part /dev/sdb1 /dev/sdb 1 $M $((100 * M)) vfat $((30 * M)) - "EFI System" -
  p part /dev/sdb2 /dev/sdb 2 $((101 * M)) $((16 * M)) - - - "Microsoft reserved" -
  p reading /dev/sdb3 ntfs
  p part /dev/sdb3 /dev/sdb 3 $((117 * M)) $((30 * G)) ntfs $((22 * G)) - "Microsoft basic data" Dati
  if [ ! -e "${FAKE_STATE:-/nowhere}/gone" ]; then
    p disk /dev/sdc $((20 * G)) 512 dos no 1 0 usb S4EXAMPLE020 "Libeccio Stick 20"
    p part /dev/sdc1 /dev/sdc 1 $M $((8 * G)) exfat $((3 * G)) "$(cat "${FAKE_STATE:-/nowhere}/mounted" 2>/dev/null || echo -)" - FOTO
  fi
  p reading /dev/sdd disk
  [ -z "${FAKE_SLOW:-}" ] || sleep "$FAKE_SLOW"
  p disk /dev/sdd $((1000 * G)) 512 - no 0 1 sata S6EXAMPLE1T0 "Maestrale HDD 1000"
}

size_of() { list | awk -F'\t' -v d="$1" '$1 == "disk" && $2 == d { print $3 }'; }
end_of() { list | awk -F'\t' -v d="$1" '$1 == "part" && $3 == d { e = $5 + $6 } END { print e + 0 }'; }

op='' source='' target='' image='' dir='' name='' format=qcow2 keep='' full='' place='' size='' fs=ext4 label='' partname='' approved=() yes=''
while [ $# -gt 0 ]; do
  case $1 in
    --list) list; exit 0 ;;
    --plan) op=plan ;;
    --stop)
      # pkexec serves only a child of who asks: so does this one
      [ -n "${FAKE_PARENT:-}" ] && [ "$PPID" != "$FAKE_PARENT" ] && exit 127
      kill -TERM "$2" 2>/dev/null; exit 0 ;;
    --batch) op=$2; shift ;;
    --source) source=$2; shift ;;
    --target) target=$2; shift ;;
    --image) image=$2; shift ;;
    --dir) dir=$2; shift ;;
    --name) name=$2; shift ;;
    --format) format=$2; shift ;;
    --at) place=$2; shift ;;
    --size) size=$2; shift ;;
    --fs) fs=$2; shift ;;
    --label) label=$2; shift ;;
    --part-name) partname=$2; shift ;;
    --approve) approved+=("$2"); shift ;;
    --keep-ids) keep=1 ;;
    --full) full=1 ;;
    --yes) yes=1 ;;
    *) exit 2 ;;
  esac
  shift
done
[ -n "$op" ] || exit 2
# how a disk would stand on another: the large one on the 250 with its root made smaller, the
# 250 on the stick not even so, the rest as it is
if [ "$op" = plan ]; then
  p() { local IFS=$'\t'; printf '%s\n' "$*"; }
  case "$source $target" in
    "/dev/nvme0n1 /dev/sda")
      p plan fit
      p part 1 $M $((512 * M)) $((512 * M)) kept
      p part 2 $((513 * M)) $((222208 * M)) $((400 * G)) shrunk
      p part 3 $((222721 * M)) $((16 * G)) $((16 * G)) kept ;;
    # one partition into a space smaller than it is: the root of the 250 fits in what is free
    # on the 50 when made smaller, not on the stick
    "/dev/sda2 /dev/sdb")
      p plan shrink $((28728 * M)) $((18955 * M)) $((16786 * M)) $((16 * G)) ;;
    "/dev/sda2 /dev/sdc")
      p plan no "/dev/sda2 cannot be made as small as 10.9GB: it needs 17.6GB at least (16.0GB are in use, and its filesystem needs room to work in)." $((16786 * M)) $((16 * G)) ;;
    /dev/sd?[0-9]*" "*|/dev/nvme*p[0-9]*" "*) p plan no "a filesystem of this kind is not made smaller by this tool." ;;
    "/dev/sda /dev/sdc")
      p plan no "/dev/sdc is too small: with every partition as small as it can be made here, /dev/sda needs 21GB, and the disk has 20GB." ;;
    *) p plan as-it-is ;;
  esac
  exit 0
fi
sleep "${FAKE_BEFORE_PID:-0}"
trap 'echo "Stopped."; ev message "Stopped" "The work was stopped before its end."; exit 1' TERM
ev pid $$

fail() { ev message "$1" "$2"; ev message "Operation not completed" "See the log."; exit 1; }
ask() {   # TITLE TEXT: goes on if the answer was yes, else asks and ends
  local token a
  token=$(printf '%s' "$op$source$target$image$dir$name$format$keep$full$place$size$fs$label$partname$1" | sha256sum | cut -c1-16)
  [ -n "$yes" ] && return 0
  for a in "${approved[@]:-}"; do [ "$a" = "$token" ] && return 0; done
  ev confirm "$token" "$1" "$2"
  exit 3
}
copy() {  # WHAT [back]: with "back" the line is written over as e2image does
  local i form='\r    (%d.00/100%%)'
  [ "${2:-}" = back ] && form='\b\b\b\b\b\b\b\b%d / 100 blocks (%d%%)'
  echo "$1"
  for i in $(seq 4 4 100); do
    # shellcheck disable=SC2059,SC2086
    if [ "${2:-}" = back ]; then printf "$form" "$i" "$i"; else printf "$form" "$i"; fi
    [ "${FAKE_FAIL:-}" = copy ] && [ "$i" -ge 40 ] && { echo; fail "Clone failed" "The copy stopped with an error at 40%: nothing more was written."; }
    sleep "${FAKE_SPEED:-0.02}"
  done
  echo
}

case $op in
  disk-to-disk)
    [ "$target" = /dev/nvme0n1 ] && fail "Disk in use" "The running system is on $target: it is not written."
    if [ -z "$keep" ] && [ "$(size_of "$target")" -lt "$(size_of "$source")" ]; then
      fail "Error" "Target device is too small!"
    fi
    # the pair the plan of this tool lays out again (see "plan") is the one that is made to fit
    [ "$(end_of "$source")" -gt "$(size_of "$target")" ] && [ "$source $target" != "/dev/nvme0n1 /dev/sda" ] &&
      fail "It does not fit" "$target is too small: the partitions of $source do not fit on it."
    ask "Final Confirmation" "EVERYTHING on $target will be destroyed.\n\nSource: $source\nTarget: $target\n\nGo on?"
    copy "Cloning $source to $target..."
    copy "Reading back and comparing..." back
    ev message "Success" "Clone completed.\n\n$source is now on $target, and what was read back is the same."
    ;;
  disk-to-image)
    [ -d "$dir" ] || fail "Error" "No such folder: $dir"
    ask "Confirm" "An image of $source will be made:\n\n$dir/$name ($format${full:+, every byte})\n\nGo on?"
    copy "Converting $source to $format..."
    ev message "Success" "The image is ready:\n\n$dir/$name"
    ;;
  partition-to-image)
    [ -d "$dir" ] || fail "Error" "No such folder: $dir"
    ask "Confirm Cloning" "Clone the device?\n\nSource: $source\nDestination: $dir/$name\nFormat: $format\n\nMode: optimized"
    copy "Cloning $source..."
    ev message "Success" "The image is ready:\n\n$dir/$name"
    ;;
  image-to-disk)
    ask "Final Confirmation" "EVERYTHING on $target will be destroyed.\n\nImage: $image\nTarget: $target\n\nGo on?"
    copy "Writing $image on $target..."
    ev message "Success" "The image is on $target."
    ;;
  image-to-image)
    ask "Confirm" "Another image will be made:\n\n$image\n-> $dir/$name ($format)\n\nGo on?"
    copy "Converting to $format..."
    ev message "Success" "The image is ready:\n\n$dir/$name"
    ;;
  partition)
    [ "$target" = /dev/nvme0n1 ] && fail "Critical Error" "ERROR: $target carries the running system (root, boot or swap)."
    smaller=''; [ "$source $target $size" = "/dev/sda2 /dev/sdb max" ] && smaller="\n\nThe copy is made SMALLER than $source. $source is only read."
    ask "Paste a partition" "Copy $source into the free space of $target?\n\nA new partition${size:+, as large as that space,} is made${place:+ from byte $place}. The other partitions of $target are not touched.${keep:+\n\nThe copy keeps the identifiers of the original.}$smaller\n\nContinue?"
    copy "Pasting $source on $target..." back
    ev message "Success" "PARTITION PASTED!\n\nSource: $source\nCopy: on $target"
    ;;
  new-partition)
    ask "New partition" "Make a new partition on $target?\n\n${size:-all the space}${place:+, from byte $place}, with a new $fs filesystem${label:+ named '$label'}. The other partitions of $target are not touched.\n\nContinue?"
    echo "Making the filesystem..."
    ev message "Success" "PARTITION MADE!\n\non $target: $fs"
    ;;
  delete-partition)
    ask "Delete a partition" "DELETE $source?\n\nEVERYTHING in it is lost. The other partitions are not touched.\n\nContinue?"
    ev message "Success" "PARTITION DELETED!\n\n$source is no longer there: its space is free."
    ;;
  edit-partition)
    ask "Change a partition" "Change $source?\n\nLabel of the filesystem: -> '$label'\n\nName of the partition: -> '$partname'\n\nWhat is in it is not touched.\n\nContinue?"
    ev message "Success" "PARTITION CHANGED!\n\n$source: label '$label', name '$partname'"
    ;;
  *) exit 2 ;;
esac
exit 0
