# Manzolo Disks

Disks drawn as they are, to copy and to make images of. A window in C and
GTK3 in front of [manzolo-disk-clone](tool/README.md), the tool for the
terminal that does the work. The two live here together and have one
version: `src/` is the window, `tool/` the tool, which is also used alone,
with its menus or without them, where there is no desktop.

> **A personal tool, as is.** I wrote it for myself and my own computers. It
> writes on disks: a wrong click, or a fault of mine in the code, can destroy
> what is on them. It is tried on the machines and the cases I have, not on
> yours, and it may well have problems. If you use it, have a backup first
> and read every question before you answer it. MIT license: no warranty of
> any kind, and no liability for what is lost (see [LICENSE](LICENSE)).

![The disks, one copied and the others saying what a paste would do](docs/disks.png)

Every disk is a bar: its partitions by where they are and how large, each
filled for what is in use in it, the space of no partition left empty.
A partition with no filesystem is told for what its table says it is (MSR,
BIOS boot, extended). Every bar is as long as the others: the small gauge at
the right of a disk says how large it is beside the largest one. A double
click on a disk or on a partition, or *Information* in their menus, opens
everything that is known of it: type and name in the table, exact size, where
it begins, what is in use, where it is mounted. (A partition of Linux that
the table calls "Microsoft basic data" is not a mistake of the window: older
programs marked them so, and the window says it.) The disks are shown one by one
as they are read, and the window says which one is being looked at.

- **Copy and paste a disk.** Click on a disk, *Copy*; click on another,
  *Paste*. Before anything is asked, every other disk says what a paste on it
  would do: it fits, it is smaller but the partitions fit, it is too small.
  The box of the paste shows the disk as it will be after.
  - *Partition by partition*: only what is in use is read; names and
    identifiers (UUID) stay the same; the disk may be smaller.
  - *On a disk too small for the partitions as they are*, those with data
    (ext4, NTFS) are made smaller to fit, in proportion to the free space
    each has and never below what it holds; EFI, MSR, recovery and swap
    keep their size. The box shows which ones, from how much to how much,
    and the disk as it will be. The disk that is copied is not touched. If
    it cannot be done the reason is told: a Windows that was not shut down
    for real (fast startup), for one.
  - *Every byte*: the whole disk, compared after.

  A copy is only a choice until it is pasted: *Cancel copy*, or Esc, forgets
  it.

  ![A disk pasted on a smaller one: who gives up space, and the disk as it will be](docs/paste-smaller.png)

- **Copy and paste a partition.** Click on a partition, *Copy*; click on the
  free space of a disk (the same one too), *Paste*; or drag it there. A new
  partition of the same kind and name is made in that space, of the same size
  or as large as the space, and nothing else on the disk is touched. A space
  smaller than the partition will do too, when what it holds fits: the tool
  measures it, and an ext4 or an NTFS is made smaller on the copy, with every
  file, while the original is only read (a swap area is made again). A FAT,
  an exFAT or an XFS that holds data only is made new in the smaller space,
  and its files are copied into it and compared. The other kinds are not made
  smaller, and the box says why. The copy
  gets identifiers of its own, so that the two can stay on one computer; they
  can be kept, for a copy that takes the place of the original.
- **New, deleted, renamed.** A right click on the free space makes a
  partition in it, with a filesystem (ext4, NTFS, FAT32, exFAT, Btrfs, XFS,
  swap) or none, of the size that is told: as a number, or with the mouse,
  dragging the right edge of the new partition in the drawing. A right click on a partition
  deletes it, or changes the label of its filesystem and its name in the GPT;
  what is in it is not touched.
- **Mount, unmount, disconnect.** A right click on a partition mounts it or
  unmounts it; on a disk, *Unmount and disconnect* unmounts all of it and
  switches it off, for it to be unplugged: only a USB disk, not one that is
  inside the computer. When such a disk is chosen the bar has a button for
  it, with the sign of ejecting, at the right beside the one that reads the
  disks again. This is done by udisks, as
  the file manager does. A disk with something mounted is never changed:
  unmount first.
- **Disk to image**: QCOW2, VHD, VMDK, VDI, RAW; only what is in use, or
  every byte.
- **Partition to image**: the image of a small disk with that partition alone,
  its identifiers kept. It opens where the image of a disk does; written back,
  it takes a whole disk, not the free space of one.
- **Image to disk**, a smaller one too if the partitions fit.
- **Image to image**, in another format.

Nothing is written before the question of the tool is shown, with its own
words, and answered: a yes is for that question on those disks, not for
another. The disk of the running system is never written. A work in course
can be stopped.

## Install

The packages are in the [releases](https://github.com/manzolo/manzolo-disks/releases):

| System | How |
|---|---|
| Debian 13, Ubuntu 26.04 and newer | `sudo apt install ./manzolo-disks_3.4.0_amd64.deb ./manzolo-disk-clone_3.4.0_all.deb` |
| Fedora | `sudo dnf install ./manzolo-disks-3.4.0-1.fc45.x86_64.rpm ./manzolo-disk-clone-3.4.0-1.fc45.noarch.rpm` |
| Arch, Manjaro, EndeavourOS | `sudo pacman -U manzolo-disks-3.4.0-1-x86_64.pkg.tar.zst manzolo-disk-clone-3.4.0-1-any.pkg.tar.zst` |

Two packages of the same version: the window asks for the tool of exactly
its version, so the two cannot be out of step. The tool alone, for the
terminal, is the package `manzolo-disk-clone`.

On Debian and Ubuntu it is used every day. On Fedora and Arch it has been
tried in virtual machines: the window with the mouse (the whole battery of
`tests/vm`, on Fedora with SELinux enforcing), the tool on virtual disks
(`tests/lab/other-linux.sh`) and on two real SSDs handed to those machines.
It has not yet started on a computer that runs Fedora or Arch. On Arch the tools of each filesystem are optional dependencies:
`pacman` lists them, and those of the filesystems to copy are to be
installed (`ntfs-3g` and `ntfsprogs`, `xfsprogs`, `btrfs-progs`, `dosfstools`,
`exfatprogs`).

Reading and writing whole disks takes the rights of the administrator: the
program asks for them through `pkexec` (or `sudo`, where it asks nothing, as
on a rescue system).

## Build

```bash
sudo apt install build-essential meson ninja-build pkg-config libgtk-3-dev
make build        # ./build/manzolo-disks
make test         # the tests; the window too, where broadwayd is (libgtk-3-bin)
make deb          # the two packages, built and tested in a Debian 13 container
make deb-check    # installed and started in clean Debian 13 and Ubuntu 26.04
make rpm arch     # the packages of Fedora and of Arch, each in its container, with the same tests
make linux-check  # installed and started in clean Fedora and Arch
```

## Tests

- `tests/test-model.c`, `tests/test-engine.c`: what is read of the tool, what
  is asked to it, a whole run and a stop.
- `tests/gui-snapshot.sh`: the real window on a display nobody sees, driven
  as a person would, a picture saved at every step, in English and Italian.
- All of them talk to `tests/fake-tool.sh` (and, to mount, to
  `tests/fake-udisks.sh`), a tool that only talks, of disks
  that are nowhere: **none of them reads or writes a disk**.
- `tests/vm/`: the battery, with a real mouse, the real tool and disks that are
  written for real, in virtual machines that are thrown away
  ([what it tries](tests/vm/BATTERY.md)): `tests/vm/run.sh` takes the package
  of Debian, of Fedora or of Arch, and runs in a machine of that system.
- `tests/tool/`: the tool with every command that writes replaced: the disk
  of the system is never a target, an operation stops at its first failure,
  the table of partitions is copied as it is.
- `tests/lab/`: the tool for real, every way of copying on disks of every
  kind, in a virtual machine that is thrown away: `tests/lab/run.sh`, about
  a thousand checks. It stands, as the battery does, on the lab of
  [BashCollection](https://github.com/manzolo/BashCollection) (`tests/lab`),
  which other tools share: that checkout is needed beside this one.
  `tests/lab/other-linux.sh fedora|arch` runs the same checks in a machine
  of Fedora or of Arch, with the packages installed there.
  `tests/lab/real-disks.sh fedora|arch SOURCE TARGET` does it on two real
  disks, empty ones, named as in `/dev/disk/by-id`: **both are wiped**.
  The machines are made again from nothing by these same commands (the
  images of Fedora and Arch are downloaded): nothing in `~/.cache` is to
  be kept.
- `tests/gui-drive.c` drives the same window from the command line with the
  real tool: for a virtual machine made for it, with disks to throw away.

## Languages

English, and Italian (`po/it.po`): it is chosen in the menu at the top right,
and remembered. Where none was chosen it is English, or the one that
`MANZOLO_DISKS_LANGUAGE` tells (`it`).
The words of the tool, in its questions and its answers, are English.

## License

MIT, see [LICENSE](LICENSE). The software is provided "as is", without
warranty of any kind: it is a personal project, made for my own use, and
whoever uses it does so at their own risk.
