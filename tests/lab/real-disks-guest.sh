#!/bin/bash
# real-disks-guest.sh - run by real-disks.sh inside the machine: partitions of every kind crossed
# between the two real disks handed to it, with the tool its package installed. SOURCE_SERIAL and
# TARGET_SERIAL tell which two; both are wiped.
. /lab/guest/lib.sh
TOOL=$(cat /etc/lab-tool); M=1048576; G=$((1024 * M)); T=$'\t'
echo "the tool tried: $(bash "$TOOL" --version) on $(. /etc/os-release; echo "$PRETTY_NAME"), kernel $(uname -r)"
A=; B=
for d in /dev/sd?; do
    case "$(lsblk -dno SERIAL "$d")" in "$SOURCE_SERIAL") A=$d ;; "$TARGET_SERIAL") B=$d ;; esac
done
lsblk -dno NAME,SIZE,MODEL,SERIAL,TRAN
[ -n "$A" ] && [ -n "$B" ] || { bad "the two disks are here"; finish; }
[ "$(lsblk -dno SERIAL "$A")" = $SOURCE_SERIAL ] && [ "$(lsblk -dno SERIAL "$B")" = $TARGET_SERIAL ]; result "the two disks are those meant, by serial number ($A, $B)" $? || true
[ "$(lsblk -dno SERIAL "$A")" = $SOURCE_SERIAL ] && [ "$(lsblk -dno SERIAL "$B")" = $TARGET_SERIAL ] || finish
run() { out=$(env -u TERM bash "$TOOL" --batch "$@" --yes < /dev/null 2>&1); st=$?; }
status() { is "$1" "$st" "$2"; [ "$st" = "$2" ] || tr '\r' '\n' <<< "$out" | grep -v '^ *$' | tail -n 8 | cut -c1-200 | sed 's/^/       | /'; }
size_of() { blockdev --getsize64 "$1"; }
last() { lsblk -lnpo NAME,TYPE "$1" | awk '$2 == "part" { n = $1 } END { print n }'; }

section "the source: seven partitions on the first disk"
wipefs -qaf "$A"* "$B"* 2>/dev/null; sgdisk -Z "$A" >/dev/null 2>&1; sgdisk -Z "$B" >/dev/null 2>&1; sgdisk -o "$B" >/dev/null; settle "$A"; settle "$B"
sgdisk -n1:0:+4G -t1:8300 -c1:linux -n2:0:+3G -t2:0700 -c2:windows -n3:0:+1G -t3:0700 -c3:fat -n4:0:+1G -t4:0700 -c4:exfat \
       -n5:0:+2G -t5:8300 -c5:xfs -n6:0:+3G -t6:8300 -c6:btrfs -n7:0:+512M -t7:8200 -c7:swap "$A" >/dev/null; result "the table is written" $?
settle "$A"
mkfs.ext4 -qFL linux "$(part "$A" 1)"; mkfs.ntfs -Qq -L win "$(part "$A" 2)" >/dev/null; mkfs.vfat -F32 -n FATPART "$(part "$A" 3)" >/dev/null
mkfs.exfat -q -L EXF "$(part "$A" 4)" >/dev/null 2>&1; mkfs.xfs -qf -L xdata "$(part "$A" 5)"; mkfs.btrfs -qf -L bdata "$(part "$A" 6)"; mkswap -L myswap "$(part "$A" 7)" >/dev/null
head -c $((150 * M)) /dev/urandom > /root/blob
m=$(mktemp -d)
for n in 1 2 3 4 5 6; do mount "$(part "$A" $n)" "$m" && { fill "$m"; cp /root/blob "$m/blob"; umount "$m"; } || bad "partition $n is filled"; done
settle "$A"
is "the kinds" "$(for n in 1 2 3 4 5 6 7; do blkid -p -o value -s TYPE "$(part "$A" $n)"; done | tr '\n' ' ')" "ext4 ntfs vfat exfat xfs btrfs swap "
echo "  --   the XFS of this system: $(xfs_db -r -c version "$(part "$A" 5)" | sed 's/.*= //')"
declare -A before files
for n in 1 2 3 4 5 6 7; do before[$n]=$(hash "$(part "$A" $n)"); done
for n in 1 2 3 4 5 6; do files[$n]=$(contents_of "$(part "$A" $n)"); done
is "the sources are read back as they were written" "$(contents_of "$(part "$A" 1)")" "${files[1]}"

section "each into a smaller space on the second disk"
# pasted NUMBER NAME SIZE CHECK...: into the first free space of B, SIZE bytes
pasted() {
    local n=$1 name=$2 size=$3 t; shift 3
    run partition --source "$(part "$A" $n)" --target "$B" --size "$size"; status "$name into $((size / M)) MiB: status 0" 0; settle "$B"
    t=$(last "$B")
    is "$name: as large as it was asked" "$(size_of "$t")" "$size"
    is "$name: the same kind" "$(blkid -p -o value -s TYPE "$t")" "$(blkid -p -o value -s TYPE "$(part "$A" $n)")"
    is "$name: every file" "$(contents_of "$t")" "${files[$n]}"
    "$@" "$t" >/dev/null 2>&1; result "$name: a sound filesystem ($1)" $?
    [ "$(blkid -p -o value -s UUID "$t")" != "$(blkid -p -o value -s UUID "$(part "$A" $n)")" ]; result "$name: an identifier of its own" $?
}
pasted 1 ext4 $((2 * G)) e2fsck -fn
pasted 2 ntfs $((1536 * M)) ntfsresize --check
pasted 3 fat32 $((600 * M)) fsck.fat -n
pasted 4 exfat $((600 * M)) fsck.exfat -n
pasted 5 xfs $((1 * G)) xfs_repair -n
is "xfs: the features of the original" "$(xfs_db -r -c version "$(last "$B")" | sed 's/.*= //')" "$(xfs_db -r -c version "$(part "$A" 5)" | sed 's/.*= //')"
tab=$(sfdisk -d "$B")
run partition --source "$(part "$A" 6)" --target "$B" --size $((2 * G)); status "btrfs into less than it is: refused, status 1" 1
is "and nothing was written" "$(sfdisk -d "$B")" "$tab"
run partition --source "$(part "$A" 6)" --target "$B"; status "btrfs into as much as it is: status 0" 0; settle "$B"; t=$(last "$B")
is "btrfs: every file" "$(contents_of "$t")" "${files[6]}"
btrfs check --readonly "$t" >/dev/null 2>&1; result "btrfs: a sound filesystem" $?
run partition --source "$(part "$A" 7)" --target "$B" --size $((256 * M)); status "swap into 256 MiB: status 0" 0; settle "$B"
is "swap: a swap area" "$(blkid -p -o value -s TYPE "$(last "$B")")" swap
sgdisk -v "$B" | grep -q 'No problems found'; result "the table of the second disk is sound" $?
for n in 1 2 3 4 5 6 7; do is "the source is as before, partition $n, every byte" "$(hash "$(part "$A" $n)")" "${before[$n]}"; done

section "back: the small ext4 into the first disk, larger, with its identifiers"
src=$(part "$B" 1); id=$(blkid -p -o value -s UUID "$src")
run partition --source "$src" --target "$A" --size $((6 * G)) --keep-ids; status "back into 6 GiB, identifiers kept: status 0" 0; settle "$A"; t=$(last "$A")
is "it is 6 GiB" "$(size_of "$t")" $((6 * G))
is "the identifier of the one it came from" "$(blkid -p -o value -s UUID "$t")" "$id"
is "every file" "$(contents_of "$t")" "${files[1]}"
e2fsck -fn "$t" >/dev/null 2>&1; result "a sound filesystem" $?
[ "$(df -B1 --output=size "$t" 2>/dev/null | tail -1)" != "" ]; mount -o ro "$t" "$m" && { [ "$(df -B1 --output=size "$m" | tail -1)" -gt $((5 * G)) ]; result "the filesystem fills its partition" $?; umount "$m"; }
run delete-partition --source "$t"; status "the copy is deleted: status 0" 0; settle "$A"

section "the whole first disk on the second disk, partition by partition, identifiers kept"
run disk-to-disk --source "$A" --target "$B" --keep-ids; status "disk to disk: status 0" 0; settle "$B"
for n in 1 2 3 4 5 6 7; do
    is "partition $n: uuid and label" "$(blkid -p -o value -s UUID -s LABEL -s TYPE "$(part "$B" $n)" | tr '\n' ' ')" "$(blkid -p -o value -s UUID -s LABEL -s TYPE "$(part "$A" $n)" | tr '\n' ' ')"
    is "partition $n: type, name and identifiers in the table" "$(sgdisk -i $n "$B" | sort | sha1sum)" "$(sgdisk -i $n "$A" | sort | sha1sum)"
    [ $n = 7 ] || is "partition $n: every file" "$(contents_of "$(part "$B" $n)")" "${files[$n]}"
done
sgdisk -v "$B" | grep -q 'No problems found'; result "the table is sound, backup included" $?
for n in 1 2 3 4 5 6 7; do is "the source is as before, partition $n, every byte" "$(hash "$(part "$A" $n)")" "${before[$n]}"; done

section "the disks are left empty"
wipefs -qaf "$A"* "$B"* 2>/dev/null; sgdisk -Z "$A" >/dev/null 2>&1; sgdisk -Z "$B" >/dev/null 2>&1; sgdisk -o "$A" >/dev/null; sgdisk -o "$B" >/dev/null; settle "$A"; settle "$B"
is "no partition is left" "$(lsblk -lno TYPE "$A" "$B" | grep -c part)" 0
finish
