#!/bin/bash
# The same thousand checks of run.sh, on another Linux: a machine made of the cloud image of Fedora
# or of Arch, with the two packages of dist/ installed as a user would, and the tool they install
# is the one tried.
#
#   tests/lab/other-linux.sh fedora|arch [SECTION...]     default: all the sections
#   tests/lab/other-linux.sh fedora|arch shell            the machine with its disks, and a shell in it
#
# The packages are those of packaging/build-linux.sh; the machine is made again when they are newer.
# It stands on the lab of BashCollection as run.sh does (its "prepare" first: the key and the Debian
# image are taken from there). The machines are kept in ~/.cache/manzolo-disks-lab-SYSTEM.
# LAB_SLOT=a: a run beside another.
set -uo pipefail
HERE=$(dirname "$(readlink -f "${BASH_SOURCE[0]}")")
REPO=$(cd "$HERE/../.." && pwd)
LAB=${BASHCOLLECTION:-$HOME/Workspaces/BashCollection}/tests/lab/lab.sh
FROM=${LAB_DIR:-$HOME/.cache/bashcollection-lab}
die() { echo "other-linux: $*" >&2; exit 1; }
[ -f "$LAB" ] || die "the lab of BashCollection is not at $LAB: set BASHCOLLECTION"
[ -f "$FROM/key" ] && [ -f "$FROM/debian.qcow2" ] || die "first: $LAB prepare"

system=${1:-}; shift || true
case $system in
    fedora)
        release=45 build=1.4
        url=https://download.fedoraproject.org/pub/fedora/linux/releases/$release/Cloud/x86_64/images
        image=Fedora-Cloud-Base-Generic-$release-$build.x86_64.qcow2 sums=$url/Fedora-Cloud-$release-$build-x86_64-CHECKSUM
        ending=rpm tool_ending=.noarch.rpm
        # what the suite itself uses, and a kernel with every filesystem: nothing the tool calls
        extras="tmux jq python3 attr tar file psmisc lsof bc qemu-system-x86-core edk2-ovmf cloud-utils-growpart kernel kernel-modules kernel-modules-extra"
        get_extras="dnf -q -y upgrade && dnf -q -y install $extras"
        # with the weak dependencies, as dnf does when nobody tells it otherwise
        get_packages='dnf -q -y install /root/packages/*.rpm'
        firmware='ln -sf /usr/share/edk2/ovmf/OVMF_CODE.fd /usr/share/OVMF/OVMF_CODE_4M.fd; ln -sf /usr/share/edk2/ovmf/OVMF_VARS.fd /usr/share/OVMF/OVMF_VARS_4M.fd'
        installed='rpm -q manzolo-disks manzolo-disk-clone' ;;
    arch)
        url=https://geo.mirror.pkgbuild.com/images/latest
        image=Arch-Linux-x86_64-cloudimg.qcow2 sums=$url/$image.SHA256
        ending=pkg.tar.zst tool_ending=-any.pkg.tar.zst
        extras="tmux jq python attr tar file psmisc lsof bc qemu-system-x86 edk2-ovmf cloud-guest-utils"
        get_extras="pacman -Syu --noconfirm --needed $extras"
        # the optional dependencies are not installed by pacman: here they are, one by one, as who
        # has those filesystems would
        get_packages='pacman -U --noconfirm /root/packages/*.pkg.tar.zst && pacman -S --noconfirm --needed cryptsetup lvm2 rsync dosfstools exfatprogs xfsprogs btrfs-progs ntfs-3g ntfsprogs mtools polkit udisks2'
        firmware='ln -sf /usr/share/edk2/x64/OVMF_CODE.4m.fd /usr/share/OVMF/OVMF_CODE_4M.fd; ln -sf /usr/share/edk2/x64/OVMF_VARS.4m.fd /usr/share/OVMF/OVMF_VARS_4M.fd'
        installed='pacman -Q manzolo-disks manzolo-disk-clone' ;;
    *) sed -n '2,/^set/{/^#/p}' "$0" | sed 's/^# \?//'; exit 2 ;;
esac
DIR=$HOME/.cache/manzolo-disks-lab-$system
WORK=$DIR/prepare
mkdir -p "$WORK"
[ -f "$DIR/key" ] || cp "$FROM/key" "$FROM/key.pub" "$DIR/"
ln -sf "$FROM/debian.qcow2" "$DIR/debian.qcow2"
[ -f "$FROM/debian-plain.qcow2" ] && ln -sf "$FROM/debian-plain.qcow2" "$DIR/debian-plain.qcow2"

window=$(ls -t "$REPO"/dist/manzolo-disks-[0-9]*."$ending" 2>/dev/null | head -n 1)
[ -n "$window" ] || die "no package in dist/: packaging/build-linux.sh $system"
tool=$(ls -t "$REPO"/dist/manzolo-disk-clone-[0-9]*"$tool_ending" 2>/dev/null | head -n 1)
[ -n "$tool" ] || die "the package of the tool is not beside $window"

PORT=$((22900 + $(cksum <<< "$system" | cut -d' ' -f1) % 90))
on() { ssh -q -i "$DIR/key" -o StrictHostKeyChecking=no -o UserKnownHostsFile=/dev/null -o ConnectTimeout=3 -o ServerAliveInterval=15 -p "$PORT" root@127.0.0.1 "$@"; }
halt() { [ -s "$WORK/pid" ] && kill "$(cat "$WORK/pid")" 2>/dev/null; rm -f "$WORK/pid"; }
# boot DISK [QEMU ARGUMENTS...]: starts it in the background and waits for ssh
boot() {
    local disk=$1 n; shift
    qemu-system-x86_64 -name "lab-prepare-$system" -machine q35,accel=kvm -cpu host -smp 4 -m 3072 \
        -display none -serial "file:$WORK/console.log" -pidfile "$WORK/pid" -daemonize \
        -drive "file=$disk,if=none,id=sys,discard=unmap,cache=unsafe" -device virtio-blk-pci,drive=sys,bootindex=0 \
        -netdev "user,id=n,hostfwd=tcp:127.0.0.1:$PORT-:22" -device virtio-net-pci,netdev=n \
        -object rng-random,id=r,filename=/dev/urandom -device virtio-rng-pci,rng=r "$@" || return 1
    for ((n = 0; n < 180; n++)); do on true 2>/dev/null && return 0; sleep 1; done
    echo "other-linux: the machine does not answer: $WORK/console.log" >&2; return 1
}
# off: it was told to switch off, and does
off() { local n; for ((n = 0; n < 120; n++)); do kill -0 "$(cat "$WORK/pid" 2>/dev/null)" 2>/dev/null || break; sleep 1; done; halt; }

# The system as published, brought up to date, with what the suite uses: made once.
if [ ! -f "$DIR/base.qcow2" ]; then
    if [ ! -f "$DIR/$image" ]; then
        echo "downloading $image"
        curl -fsSL -o "$DIR/$image.part" "$url/$image" || die "cannot download $url/$image"
        want=$(curl -fsSL "$sums" | grep -F "$image" | grep -oE '\b[0-9a-f]{64}\b' | head -n 1)
        [ -n "$want" ] && [ "$(sha256sum "$DIR/$image.part" | cut -d' ' -f1)" = "$want" ] || die "$image is not what the publisher signed for"
        mv "$DIR/$image.part" "$DIR/$image"
    fi
    echo "building the system ($system)"
    cat > "$WORK/user-data" <<DATA
#cloud-config
disable_root: false
ssh_authorized_keys: ["$(cat "$DIR/key.pub")"]
users: [{name: root, ssh_authorized_keys: ["$(cat "$DIR/key.pub")"]}]
DATA
    cloud-localds "$WORK/seed.img" "$WORK/user-data"
    qemu-img convert -O qcow2 "$DIR/$image" "$WORK/disk.qcow2" && qemu-img resize -q "$WORK/disk.qcow2" 24G
    boot "$WORK/disk.qcow2" -drive "file=$WORK/seed.img,if=virtio,format=raw,readonly=on" || { halt; exit 1; }
    on "cloud-init status --wait >/dev/null; $get_extras && echo EXTRAS-INSTALLED
        useradd -m -s /bin/bash lab; mkdir -p /etc/sudoers.d /usr/share/OVMF; echo 'lab ALL=(ALL) NOPASSWD:ALL' > /etc/sudoers.d/lab
        $firmware
        touch /etc/cloud/cloud-init.disabled; sync; systemctl poweroff" > "$WORK/base.log" 2>&1
    off
    grep -q EXTRAS-INSTALLED "$WORK/base.log" || die "the system was not made: $WORK/base.log"
    mv "$WORK/disk.qcow2" "$DIR/base.qcow2"
fi

# The machine of the lab: that system, with the two packages. Made again when they are newer.
if [ ! -f "$DIR/machine.qcow2" ] || [ "$window" -nt "$DIR/machine.qcow2" ] || [ "$tool" -nt "$DIR/machine.qcow2" ]; then
    echo "installing $(basename "$window") and $(basename "$tool")"
    rm -f "$DIR/machine.qcow2"; cp "$DIR/base.qcow2" "$WORK/disk.qcow2"
    boot "$WORK/disk.qcow2" || { halt; exit 1; }
    on 'mkdir -p /root/packages' && scp -q -i "$DIR/key" -o StrictHostKeyChecking=no -o UserKnownHostsFile=/dev/null -P "$PORT" "$window" "$tool" root@127.0.0.1:/root/packages/
    on "$get_packages && $installed && test -x /usr/bin/manzolo-disk-clone && echo /usr/share/manzolo-disk-clone/manzolo-disk-clone.sh > /etc/lab-tool && echo PACKAGES-INSTALLED
        uname -r; sync; systemctl poweroff" > "$WORK/packages.log" 2>&1
    off
    grep -q PACKAGES-INSTALLED "$WORK/packages.log" || die "the packages were not installed: $WORK/packages.log"
    mv "$WORK/disk.qcow2" "$DIR/machine.qcow2"
    grep -E '^manzolo-|^[0-9]+\.[0-9]+' "$WORK/packages.log"
fi

export LAB_DIR=$DIR LAB_SUITES=$HERE LAB_SOURCE=$REPO
if [ "${1:-}" = shell ]; then exec "$LAB" shell disk-clone; fi
ONLY="$*" exec "$LAB" run disk-clone
