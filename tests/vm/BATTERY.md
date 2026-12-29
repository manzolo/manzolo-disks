# The battery

`tests/gui-snapshot.c` presses the buttons from inside the program, on a tool that only talks. This is
the other half: a mouse and a keyboard from outside, the package as it is installed, the real
`manzolo-disk-clone`, disks that are written for real, in virtual machines that are thrown away.

It was born from a freeze nobody had seen: the language chosen **with the mouse, from the menu that was
open**. The tests called the action by its name, with the menu closed, and were green.

```
tests/vm/run.sh prepare                                   # once; needs the lab of BashCollection (its checkout beside this one)
tests/vm/run.sh dist/manzolo-disks_X_amd64.deb "language menus" "disks" "parts tables" "images" "answers" "world mounts" "odd"
```

The same on Fedora and on Arch: `tests/vm/run.sh prepare fedora` (or `arch`, after a first
`tests/lab/other-linux.sh` of that system, which makes the machine it starts from), then the `.rpm` or the
`.pkg.tar.zst` in place of the `.deb`. There the tool is in `/usr/bin`, and `pkexec` is tried with only
our action allowed: it works only if the window tells it the right path. With SELinux on, the session
takes the bus systemd keeps for the user: the one of `dbus-run-session` may not start the screen reader.

One machine for each argument, three at a time: about fifteen minutes for everything. `hand.py` is the
hand and the eye (xdotool; AT-SPI only to read), `battery.py` the scenarios.

| section | what is tried | minutes |
|---|---|---|
| `language` | changed ten times from the open menu, with something copied, during a reading, with the keyboard only, with settings that cannot be written, and found again at the next start | 1.5 |
| `menus` | each one closed with Esc, with a click elsewhere and with its button; the right button on a partition, on free space, on a disk, and **while the disks are read again**, well or badly; F5 and a double click with a menu open | 1.5 |
| `disks` | a disk on another by partition, by byte, on a smaller one (ext4 made smaller), dragged with the mouse | 3 |
| `parts` | FAT, ext4 and NTFS in free space, same size and all the space, identifiers kept or new, a disk smaller than the partition (made smaller there), an exFAT into a smaller space (made new, its files copied), no room, same disk | 3 |
| `tables` | a new partition of each of the seven kinds, with labels that are hard to write; label and name changed; one deleted between others | 1.5 |
| `images` | a disk (what is in use, every byte) and a partition (qcow2, VHD, raw) to an image, back on a disk, image to image, a name already taken, a file that is no image; **another disk under the same name** while the box of the files is open; the tool gone under a box | 6 |
| `answers` | Cancel, Esc and Enter to a question write nothing; Alt+F4 during a work; Stop, and again after it; a double click | 3.5 |
| `mounts` | a stick mounted, unmounted, in use (a program in it, a file of it used as a disk: what is said, and what to do), disconnected; a disk inside the computer cannot be | 1 |
| `world` | a disk pulled out while it is copied or at the question, mounted by somebody else meanwhile, the disk of the system, the tool missing, the tool failing | 2.5 |
| `odd` | twenty partitions, MBR with logical ones, LUKS, LVM, swap, a 640x480 window that scrolls | 4.5 |

After each step the window must **answer**: two disks are chosen with a click and a menu opens and
closes. If not, the log has who holds the mouse (`gtk_grab_get_current`) and where the program is, and
`~/.cache/manzolo-disks-vm/run-*/manzolo-disks/screens` a picture. A warning or an error on stderr is a
failure too (but for one of GTK itself, when Enter closes its box of the files). What a work did is judged from outside: checksums, files, identifiers, tables; the disk
that is copied must be byte by byte as before; no process, loop or mount is left.

## What is not covered

- Wayland: the machine has X11. The freeze of the language was tried by hand on labwc too.
- `pkexec` with its password box (the machine has `sudo` without a password, as the rescue system);
- VMDK, and VHD on a real Hyper-V; other folders than the home for an image;
- a drag held while the disks are read again; two disks with the same serial number;
- a disk with sectors of 4096 bytes, disks that give read errors, a RAID.
