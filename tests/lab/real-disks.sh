#!/bin/bash
# real-disks.sh fedora|arch SOURCE TARGET - the tool on two REAL disks, from a machine of Fedora or of
# Arch with the packages of dist/ installed. SOURCE and TARGET are names in /dev/disk/by-id.
#
# BOTH DISKS ARE WIPED. They are handed to the machine as block devices (the host talks to the USB
# bridge: a bridge passed as a USB device hung the start of the machine, and came back to the host
# not seeing its disk until it was unplugged). Needs sudo, to let this user write on the two disks
# for as long as the machine lives, and the machine that tests/lab/other-linux.sh makes.
set -u
[ $# = 3 ] || { sed -n '2,8p' "$0"; exit 2; }
sys=$1; here=$(cd "$(dirname "$0")" && pwd); R=$(cd "$here/../.." && pwd)
D=${LAB_DIR:-$HOME/.cache/manzolo-disks-lab-$sys}; W=$D/real; LAB=${LAB_SOURCE:-$R/../../BashCollection}
V=$(sed -n "s/^  version: '\(.*\)',$/\1/p" "$R/meson.build")
case $sys in
    fedora) P=22993; pk=("$R"/dist/manzolo-disks-$V-1.fc*.x86_64.rpm "$R"/dist/manzolo-disk-clone-$V-1.fc*.noarch.rpm); inst='dnf -q -y install /root/p/*.rpm' ;;
    arch) P=22994; pk=("$R"/dist/manzolo-disks-$V-1-x86_64.pkg.tar.zst "$R"/dist/manzolo-disk-clone-$V-1-any.pkg.tar.zst); inst='pacman -U --noconfirm /root/p/*.zst' ;;
    *) exit 2 ;;
esac
[ -f "$D/machine.qcow2" ] || { echo "first: tests/lab/other-linux.sh $sys simple"; exit 1; }
on() { ssh -q -i "$D/key" -o StrictHostKeyChecking=no -o UserKnownHostsFile=/dev/null -o ConnectTimeout=3 -o ServerAliveInterval=15 -p $P root@127.0.0.1 "$@"; }
mkdir -p "$W"
drives=(-device virtio-scsi-pci,id=s); serials=(); devs=()
for id in "$2" "$3"; do
    dev=$(readlink -f "/dev/disk/by-id/$id"); [ -b "$dev" ] || { echo "no disk $id"; exit 1; }
    serial=$(lsblk -dno SERIAL "$dev"); [ -n "$serial" ] || { echo "$dev has no serial number"; exit 1; }
    [ "$(lsblk -dno TYPE "$dev")" = disk ] || { echo "$dev is not a whole disk"; exit 1; }
    [ -z "$(lsblk -no MOUNTPOINTS "$dev" | tr -d ' \n')" ] || { echo "$id is mounted"; exit 1; }
    [ "$(lsblk -lno TYPE "$dev" | grep -c part)" = 0 ] || { echo "$id has partitions: only an empty disk is taken"; exit 1; }
    sudo -n setfacl -m "u:$USER:rw" "$dev" || exit 1
    drives+=(-drive "file=$dev,if=none,id=d${#devs[@]},format=raw,cache=none,aio=native,discard=unmap" -device "scsi-hd,drive=d${#devs[@]},serial=$serial")
    serials+=("$serial"); devs+=("$dev"); echo "$id: $dev"
done
[ "${serials[0]}" != "${serials[1]}" ] || { echo "the same disk twice"; exit 1; }
trap 'kill "$(cat "$W/pid" 2>/dev/null)" 2>/dev/null; sudo -n setfacl -x "u:$USER" "${devs[@]}"' EXIT
qemu-img create -q -f qcow2 -b "$D/machine.qcow2" -F qcow2 "$W/disk.qcow2"
qemu-system-x86_64 -name "real-$sys" -machine q35,accel=kvm -cpu host -smp 4 -m 4096 -display none -serial "file:$W/console.log" -pidfile "$W/pid" -daemonize \
    -drive "file=$W/disk.qcow2,if=none,id=sys,cache=unsafe" -device virtio-blk-pci,drive=sys,bootindex=0 \
    -netdev "user,id=n,hostfwd=tcp:127.0.0.1:$P-:22" -device virtio-net-pci,netdev=n -device virtio-rng-pci "${drives[@]}" || exit 1
for ((n = 0; n < 180; n++)); do on true 2>/dev/null && break; sleep 1; done
on 'mkdir -p /root/p /lab /src' || { echo "the machine did not start: $W/console.log"; exit 1; }
scp -q -i "$D/key" -o StrictHostKeyChecking=no -o UserKnownHostsFile=/dev/null -P $P "${pk[@]}" root@127.0.0.1:/root/p/
tar -C "$LAB/tests/lab" -cf - guest | on 'tar -C /lab -xf -'
tar -C "$R" -cf - README.md | on 'tar -C /src -xf -'
on 'cat > /lab/guest/real.sh' < "$here/real-disks-guest.sh"
on "$inst > /root/inst.log 2>&1 || echo 'the packages did NOT install'; cd /lab/guest && SOURCE_SERIAL=${serials[0]} TARGET_SERIAL=${serials[1]} timeout 5400 bash real.sh" | tee "$W/log"
status=${PIPESTATUS[0]}
on 'sync; systemctl poweroff' 2>/dev/null
for ((n = 0; n < 60; n++)); do kill -0 "$(cat "$W/pid" 2>/dev/null)" 2>/dev/null || break; sleep 1; done
exit "$status"
