"""What is tried on the window, section by section: see BATTERY.md. Each scenario has a window of
its own; what a work did is judged from outside of it, on the disks."""
import os
import re
import sys
import time
import traceback

import hand
from hand import App, Gone, bad, check, equal, key, lab, sh, until, write, xdo

SRC, BIG, SML, ODD, NVA, STK = [lab("by " + s) for s in ("SRC", "BIG", "SML", "ODD", "NVA", "STK")]
HOME = "/home/lab"
wanted = os.environ.get("ONLY", "").split()
sections = []


def section(f):
    sections.append(f)
    return f


def scenario(name, body, picked=False, **how):
    """A window, what is done with it, and its end, whatever happens."""
    app, began = None, time.monotonic()
    hand.scenario = name
    try:
        app = App(**how)
        body(app)
    except Gone as e:
        bad(name, e)
        if app:
            app.shot(name + " gone")
    except Exception:
        bad(name, traceback.format_exc()[-500:])
        if app:
            app.shot(name + " error")
    if app:
        app.end(name, picked)
    print("       (%s: %.0f s)" % (name, time.monotonic() - began))


def part(disk, n):
    return "%s%s%d" % (disk, "p" if disk[-1].isdigit() else "", n)


def source():
    """The disk that is copied: FAT, ext4 with awkward names, NTFS, swap, free space."""
    lab("blank %s; sgdisk -n1:0:+64M -t1:ef00 -c1:'EFI System' -n2:0:+2200M -c2:'root & <b>' -n3:0:+200M -t3:0700 -n4:0:+64M -t4:8200 %s; settle %s" % (SRC, SRC, SRC))
    lab("mkfs.vfat -n EFI %s; mkfs.ext4 -qL 'Dati & <b>' %s; mkfs.ntfs -qQL 'Città' %s; mkswap -L scambio %s;"
        "for n in 1 2 3; do m=$(mktemp -d); mount $(part %s $n) $m; seq 1 90000 > $m/numbers; mkdir $m/d; echo $n > $m/d/perché.txt; [ $n = 2 ] && fill $m; umount $m; done; settle %s"
        % (part(SRC, 1), part(SRC, 2), part(SRC, 3), part(SRC, 4), SRC, SRC))


def files(p):
    found = lab("contents_of " + p)
    if not re.fullmatch("[0-9a-f]{64}", found):
        raise Gone("the files of %s cannot be read: %s" % (p, found))
    return found


def ids(p):
    return sh("blkid -p -o value -s UUID %s; blkid -p -o value -s PART_ENTRY_UUID %s" % (p, p))


def probe(p, what):
    return sh("blkid -p -o value -s %s %s" % (what, p))


def size(d):
    return int(sh("blockdev --getsize64 " + d) or 0)


def whole(d):
    return lab("hash " + d)


def left_behind(name):
    """No process, no loop, no mapping, no mount of the tool is left."""
    def rest():
        return sh("pgrep -af '[m]anzolo-disk-clone|[p]artclone|[q]emu-img|[q]emu-nbd'; losetup -a; dmsetup ls 2>/dev/null | grep -v 'No devices'; findmnt -rno TARGET | grep -iE 'clone|manzolo'")
    until(lambda: not rest(), 12)
    check(name + ": nothing is left behind", not rest(), rest())


def paste(app, to, piece=None, choice=None, keep=False):
    app.choose(to, piece)
    app.button("^Paste$").press()
    box = app.box("What is copied", 60)
    if choice:
        app.press(box, choice)
    if keep:
        next(t for t in box.below() if t.role == "check box" and t.shown).press()
    app.press(box, "Continue")


def done(name, words):
    return check(name + ": it says Done", words.startswith("Done"), words)


# ---- the language, from the menu that is open --------------------------------------------------
@section
def language():
    source()
    settings = HOME + "/.config/manzolo-disks/settings.ini"

    def turn(app, menu_entry, sign):
        app.menu("Menu", menu_entry)
        good = until(lambda: app.things("toggle button", "^%s$" % sign), 6)
        app.idle()
        return good

    def ten(app):
        for i in range(10):
            entry, sign = (("Italiano", "Partizione"), ("English", "Partition"))[i % 2]
            if not check("language: change %d" % (i + 1), turn(app, entry, sign)):
                return
            if not app.answers("language: change %d" % (i + 1), (SRC, BIG)):
                return
        turn(app, "Italiano", "Partizione")
    sh("mkdir -p %s; rm -f %s; chown -R lab %s/.config" % (os.path.dirname(settings), settings, HOME))
    scenario("language: ten times", ten)

    def again(app):
        check("language: the one chosen is there at the next start", app.things("toggle button", "Partizione"))
    scenario("language: started again", again)
    sh("rm -f " + settings)

    def copied(app):
        app.choose(SRC, part(SRC, 2))
        app.button("^Copy$").press()
        until(lambda: "is copied" in app.status(), 4)
        turn(app, "Italiano", "Partizione")
        check("language: what was copied stays copied", app.things("button", "Annulla") and "copiat" in app.status(), app.status())
        key("Escape")
        check("language: Esc calls the copy off", until(lambda: not app.things("button", "Annulla"), 4))
        app.answers("language: with a copy", (SRC, BIG))
        hand.tool("[ \"$1\" = --list ] && [ -e /tmp/slow ] && sleep 3\nexec %s.off \"$@\"" % hand.TOOL)
        for i, (entry, sign) in enumerate((("English", "Partition"), ("English", "Partition"), ("Italiano", "Partizione"))):
            app.idle()
            open("/tmp/slow", "w").close()
            key("F5")
            until(lambda: sh("pgrep -af 'manzolo-disk-[c]lone --list'"), 3)
            app.menu("Menu", entry)       # while they are read, for sure
            good = until(lambda: app.things("toggle button", "^%s$" % sign), 2)
            check("language: %s while the disks are read (%d)" % (entry, i + 1), good, app.status())
            check("language: and the menu closes", until(lambda: not app.popup(), 2))
            os.remove("/tmp/slow")
            time.sleep(3.5)
            app.answers("language: during a reading (%d)" % (i + 1), (SRC, BIG))
        hand.tool()
    scenario("language: with a copy, and while reading", copied)
    sh("rm -f " + settings)

    def keyboard(app):
        app.button("^Menu$").press()
        until(app.popup, 4)
        time.sleep(0.4)
        for _ in range(9):
            focused = [t for t in app.popup() if t.name == "Italiano" and t.node.get_state_set().contains(hand.Atspi.StateType.FOCUSED)]
            if focused:
                break
            key("Tab")
            time.sleep(0.15)
        key("space")
        check("language: chosen with the keyboard", until(lambda: app.things("toggle button", "Partizione"), 5))
        app.answers("language: from the keyboard", (SRC, BIG))
    scenario("language: keyboard only", keyboard)
    sh("rm -rf %s; touch %s" % (os.path.dirname(settings), os.path.dirname(settings)))      # it cannot be written

    def unwritten(app):
        app.menu("Menu", "Italiano")
        check("language: it says it is for this time only", until(lambda: "questa volta" in app.status(), 6), app.status())
        app.answers("language: settings that cannot be written", (SRC, BIG))
    scenario("language: settings that cannot be written", unwritten)
    sh("rm -f %s" % os.path.dirname(settings))


# ---- every menu, every way to close it ---------------------------------------------------------
@section
def menus():
    source()

    def bar(app):
        for menu in ("Partition", "Disk", "Menu"):
            for how in ("Escape", "outside", "itself"):
                app.menu(menu)
                time.sleep(0.2)
                if how == "Escape":
                    key("Escape")
                elif how == "outside":
                    hand.click(700, 1035)
                else:
                    app.button("^%s$" % menu).press()
                check("menus: %s closes (%s)" % (menu, how), until(lambda: not app.popup(), 5))
        app.answers("menus: of the bar", (SRC, BIG))
        app.menu("Disk")
        key("F5")
        time.sleep(0.5)
        key("Escape")
        app.answers("menus: F5 with a menu open", (SRC, BIG))
        sh("sgdisk -n9:-20M:0 -c9:late %s; udevadm settle" % SRC)
        before = len(app.pieces(SRC))
        key("F5")
        until(lambda: "Reading" in app.status(), 3)
        app.idle()
        app.choose(SRC, part(SRC, 9))
        check("menus: F5 reads the disks again", until(lambda: os.path.basename(part(SRC, 9)) in app.status(), 4), (before, app.status()))
        sh("sgdisk -d9 %s; udevadm settle" % SRC)
        app.refresh_button().press()
        app.menu("Menu", "^About$")
        box = app.box("Manzolo Disks", 5)
        app.shot("about")
        check("menus: About has a version", re.search(r"\d\.\d", box.text() + box.name), box.text())
        key("Escape")
        check("menus: About closes", app.closed())
    scenario("menus: of the bar", bar)

    def right(app):
        for piece, entry in ((part(SRC, 2), "Copy this partition"), ("free", "New partition here"), (None, "Copy this disk")):
            app.choose(SRC, piece, 3)
            check("menus: right button on %s" % (piece or "the name"), until(lambda: any(entry in t.name for t in app.popup()), 5), [t.name for t in app.popup()])
            key("Escape")
            check("menus: and it closes", until(lambda: not app.popup(), 5))
        app.answers("menus: right button", (SRC, BIG))
        # the disks are drawn again while the menu of one of them is open
        for i in range(4):
            app.idle()
            app.refresh_button().press()
            app.choose(SRC, None, 3) if i % 2 else hand.click(300, 200 + 128 * i, 3)
            time.sleep(1.5)
            if app.popup():
                key("Escape")
            time.sleep(0.3)
            if not app.answers("menus: right button during a reading (%d)" % (i + 1), (SRC, BIG)):
                return
        def reading():
            return sh("pgrep -af 'manzolo-disk-[c]lone --list'")
        # the same, with a tool so slow that the menu is open for sure when it ends, well or not
        for how, last in (("well", "exec %s.off \"$@\"" % hand.TOOL), ("badly", "exit 1")):
            hand.tool("[ \"$1\" = --list ] && [ -e /tmp/slow ] && sleep 2.5\n[ -e /tmp/slow ] || exec %s.off \"$@\"\n%s" % (hand.TOOL, last))
            app.idle()
            spot = app.spot(SRC)
            open("/tmp/slow", "w").close()
            key("F5")
            time.sleep(0.4)
            hand.click(*spot, 3)
            check("menus: a menu is open while a reading ends %s" % how, until(app.popup, 1.5) and reading(), app.status())
            until(lambda: not reading(), 8)
            time.sleep(0.5)
            check("menus: and it is gone with the disks", not app.popup())
            os.remove("/tmp/slow")
            hand.tool()
            app.refresh_button().press()          # with the mouse, and no Esc before
            until(app.views, 8)
            app.answers("menus: a reading that ends %s under a menu" % how, (SRC, BIG))
        app.choose(SRC, part(SRC, 2), 3)
        until(app.popup, 4)
        app.entry("Copy this partition")
        check("menus: copied from the right button", until(lambda: "is copied" in app.status(), 5), app.status())
        app.menu("Disk")
        key("Escape")
        time.sleep(0.4)
        check("menus: Esc closes the menu, not the copy", not app.popup() and app.things("button", "Cancel copy"))
        app.choose(BIG, None, 3)
        until(app.popup, 4)
        app.entry("Cancel the copy")
        check("menus: the copy is called off from there", until(lambda: not app.things("button", "Cancel copy"), 5))
        app.button("^Disk$").press(times=2)
        time.sleep(0.6)
        key("Escape")
        app.answers("menus: double click on a menu", (SRC, BIG))
    scenario("menus: right button", right)


# ---- a disk on another --------------------------------------------------------------------------
@section
def disks():
    source()
    before = whole(SRC)

    def same(name, target, bytes_too=False):
        for n in (1, 2, 3):
            equal("%s: files of partition %d" % (name, n), files(part(target, n)), files(part(SRC, n)))
        equal(name + ": identifiers", [ids(part(target, n)) for n in (1, 2, 3, 4)], [ids(part(SRC, n)) for n in (1, 2, 3, 4)])
        check(name + ": a sound table", "No problems found" in sh("sgdisk -v " + target), sh("sgdisk -v " + target))
        equal(name + ": the source is as before", whole(SRC), before)
        left_behind(name)

    def by_part(app):
        app.choose(SRC)
        key("ctrl+c")
        until(lambda: "is copied" in app.status(), 4)
        paste(app, BIG)
        done("disks: by partition", app.work())
        same("disks: by partition", BIG)
        app.answers("disks: by partition", (SRC, BIG))
        app.choose(SRC)
        app.button("^Copy$").press()
        paste(app, NVA, None, "Every byte")
        done("disks: every byte", app.work())
        equal("disks: every byte: the same bytes", whole(NVA), before)
        left_behind("disks: every byte")
        app.answers("disks: every byte", (SRC, NVA))
    lab("blank %s %s %s" % (BIG, NVA, SML))
    scenario("disks: copies", by_part)

    def smaller(app):
        app.choose(SRC)
        app.button("^Copy$").press()
        paste(app, SML)
        done("disks: a smaller one", app.work())
        same("disks: a smaller one", SML)
        app.answers("disks: a smaller one", (SRC, SML))
        # dragged with the mouse
        x, y = app.spot(SRC)
        a, b = app.spot(BIG)
        hand.point(x, y)
        xdo("mousedown", 1)
        for i in range(1, 16):
            hand.point(x + (a - x) * i / 15, y + (b - y) * i / 15 + 2)
        time.sleep(0.3)
        xdo("mouseup", 1)
        box = app.box("What is copied", 20)
        check("disks: dragged on another", BIG in "\n".join(t.name for t in box.below()), box.text())
        app.press(box, "Cancel")
        app.closed()
        app.answers("disks: after a drag", (SRC, SML))
    scenario("disks: smaller, and dragged", smaller)


# ---- one partition -------------------------------------------------------------------------------
@section
def parts():
    source()
    lab("blank %s %s %s" % (BIG, ODD, SML))
    before = whole(SRC)

    def copies(app):
        for n, how in ((1, "same"), (2, "same"), (3, "same")):
            name = "parts: partition %d" % n
            app.choose(SRC, part(SRC, n))
            app.button("^Copy$").press()
            until(lambda: "is copied" in app.status(), 4)
            paste(app, BIG, "free" if n > 1 else None)
            done(name, app.work())
            equal(name + ": files", files(part(BIG, n)), files(part(SRC, n)))
            equal(name + ": size", size(part(BIG, n)), size(part(SRC, n)))
            check(name + ": an identifier of its own", probe(part(BIG, n), "UUID") not in ("", probe(part(SRC, n), "UUID")), ids(part(BIG, n)))
        app.choose(SRC, part(SRC, 2))
        app.button("^Copy$").press()
        paste(app, ODD, None, "All the free space", keep=True)
        done("parts: all the space", app.work())
        copy = part(ODD, 1)
        equal("parts: all the space: files", files(copy), files(part(SRC, 2)))
        equal("parts: all the space: identifiers kept", ids(copy), ids(part(SRC, 2)))
        check("parts: all the space: it is taken", size(copy) > 3000 << 20, size(copy))
        blocks = sh("dumpe2fs -h %s 2>/dev/null | awk -F: '/^Block count/ {b=$2} /^Block size/ {s=$2} END {print b*s}'" % copy)
        check("parts: all the space: the ext4 too", int(blocks or 0) > size(copy) - (8 << 20), blocks)
        # a disk smaller than the partition: the tool measures it, and it is made smaller there
        app.choose(SRC, part(SRC, 2))
        app.button("^Copy$").press()
        check("parts: smaller: the partition is larger than the disk", size(part(SRC, 2)) > size(SML), "%d %d" % (size(part(SRC, 2)), size(SML)))
        app.choose(SML)
        app.button("^Paste$").press()
        box = app.box("What is copied", 60)
        said = box.text() + "\n".join(t.name for t in box.below())
        check("parts: smaller: the box offers it made smaller, as large as the disk", "Made smaller: all the free space" in said, said)
        app.press(box, "Continue")
        done("parts: smaller", app.work())
        copy = part(SML, 1)
        equal("parts: smaller: files", files(copy), files(part(SRC, 2)))
        check("parts: smaller: it is smaller than the original, and takes the disk", size(SML) - (8 << 20) < size(copy) < size(part(SRC, 2)), size(copy))
        blocks = sh("dumpe2fs -h %s 2>/dev/null | awk -F: '/^Block count/ {b=$2} /^Block size/ {s=$2} END {print b*s}'" % copy)
        check("parts: smaller: the ext4 is as large as its partition, and sound", int(blocks or 0) > size(copy) - (8 << 20) and sh("e2fsck -fn %s >/dev/null 2>&1; echo $?" % copy) == "0", blocks)
        check("parts: smaller: an identifier of its own", probe(copy, "UUID") not in ("", probe(part(SRC, 2), "UUID")), ids(copy))
        left_behind("parts: smaller")
        app.answers("parts: smaller", (SRC, SML))
        # an exFAT is not made smaller: a new one is made in the smaller space, and its files copied
        lab("blank %s %s; sgdisk -n1:0:+400M -t1:0700 %s; sgdisk -n1:0:-150M %s; settle %s; settle %s; mkfs.exfat -q -L Foto %s;"
            "m=$(mktemp -d); mount %s $m; seq 1 90000 > $m/numbers; mkdir $m/d; echo x > $m/d/perché.txt; head -c 30M /dev/urandom > $m/big; umount $m; settle %s"
            % (NVA, SML, NVA, SML, NVA, SML, part(NVA, 1), part(NVA, 1), NVA))
        key("F5")
        time.sleep(1)
        app.idle()
        app.choose(NVA, part(NVA, 1))
        app.button("^Copy$").press()
        until(lambda: "is copied" in app.status(), 4)
        app.choose(SML, "free")
        app.button("^Paste$").press()
        box = app.box("What is copied", 60)
        said = box.text() + "\n".join(t.name for t in box.below())
        check("parts: files: the box offers the exFAT made smaller", "Made smaller: all the free space" in said, said)
        app.press(box, "Continue")
        done("parts: files", app.work())
        copy = part(SML, 2)
        equal("parts: files: every file", files(copy), files(part(NVA, 1)))
        check("parts: files: an exFAT with its label, smaller than the original", probe(copy, "TYPE") == "exfat" and probe(copy, "LABEL") == "Foto" and size(copy) < size(part(NVA, 1)), "%s %s %d" % (probe(copy, "TYPE"), probe(copy, "LABEL"), size(copy)))
        check("parts: files: sound, with an identifier of its own", sh("fsck.exfat -n %s >/dev/null 2>&1; echo $?" % copy) == "0" and probe(copy, "UUID") not in ("", probe(part(NVA, 1), "UUID")), ids(copy))
        left_behind("parts: files")
        app.answers("parts: files", (SRC, SML))
        lab("blank %s" % NVA)
        key("F5")
        time.sleep(1)
        app.idle()
        # no room, on its own disk with the same identifiers
        app.choose(SRC, part(SRC, 2))
        app.button("^Copy$").press()
        lab("blank %s; sgdisk -n1:0:0 %s; settle %s" % (SML, SML, SML))
        key("F5")
        time.sleep(1)
        app.idle()
        app.choose(SML)
        app.button("^Paste$").press()
        check("parts: no room is said", "no room" in app.box("room", 10).text())
        app.press(app.box("room"), "Close")
        app.closed()
        app.choose(SRC, "free")
        app.button("^Paste$").press()
        box = app.box("What is copied", 10)
        keep = next(t for t in box.below() if t.role == "check box" and t.shown)
        check("parts: the same identifiers on the same disk are refused", not keep.enabled)
        app.press(box, "Cancel")
        app.closed()
        equal("parts: the source is as before", whole(SRC), before)
        left_behind("parts: copies")
        app.answers("parts: copies", (SRC, ODD))
    scenario("parts: copies", copies)


@section
def tables():
    """New, changed, deleted."""
    lab("blank %s" % NVA)
    kinds = (("ext4", "ext4", "àè & <i>"), ("NTFS", "ntfs", "Dati 'miei'"), ("FAT32", "vfat", "CHIAVE"), ("exFAT", "exfat", "foto 100%"),
             ("Btrfs", "btrfs", "a_b"), ("XFS", "xfs", "xfs"), ("swap", "swap", "sw"))

    def every(app):
        for i, (kind, fs, label) in enumerate(kinds):
            app.choose(NVA, "free")
            app.menu("Partition", "^New")
            box = app.box("as it will be after", 8)
            if i:
                combo = next(t for t in box.below() if t.role == "combo box" and t.shown)
                combo.press()
                time.sleep(0.4)
                key(*["Down"] * i)
                key("Return")
                time.sleep(0.2)
                check("tables: %s is chosen in the list" % kind, kind in combo.name or any(kind in t.name for t in combo.below()), combo.name)
            text = next(t for t in box.below() if t.role == "text" and t.shown)
            text.press()
            write(label)
            time.sleep(0.3)
            key("Tab")
            write("320" if fs == "xfs" else "250")
            key("Tab")
            time.sleep(0.2)
            app.shot("new-" + fs)
            app.press(box, "Continue")
            if not done("tables: new " + kind, app.work()):
                continue
            new = part(NVA, i + 1)
            equal("tables: new %s: kind and label" % kind, (probe(new, "TYPE"), probe(new, "LABEL")), (fs, label))
        app.answers("tables: new", (SRC, NVA))
        # changed
        app.choose(NVA, part(NVA, 1))
        app.menu("Partition", "^Change")
        box = app.box("Label of the filesystem", 8)
        entries = sorted((t for t in box.below() if t.role == "text" and t.shown), key=lambda t: t.place()[1])
        entries[0].press()
        write("nuova $HOME; `x`")
        entries[1].press()
        write("nome \"è\" 1")
        app.press(box, "Continue")
        done("tables: changed", app.work())
        equal("tables: changed: label and name", (probe(part(NVA, 1), "LABEL"), probe(part(NVA, 1), "PART_ENTRY_NAME") and sh("lsblk -dno PARTLABEL " + part(NVA, 1))),
              ("nuova $HOME; `x`"[:16], "nome \"è\" 1"))
        # deleted, the one in the middle
        table = sh("sfdisk -d %s | grep '^/dev' | grep -v '^%s '" % (NVA, part(NVA, 3)))
        app.choose(NVA, part(NVA, 3))
        app.menu("Partition", "^Delete")
        done("tables: deleted", app.work())
        equal("tables: deleted: the others are as before", sh("sfdisk -d %s | grep '^/dev'" % NVA), table)
        app.answers("tables: deleted", (SRC, NVA))
        left_behind("tables")
    scenario("tables: new, changed, deleted", every)


# ---- images --------------------------------------------------------------------------------------
@section
def images():
    source()
    before = whole(SRC)
    sh("rm -f %s/*.qcow2 %s/*.vhd %s/*.raw %s/*.vdi %s/*.vmdk" % ((HOME,) * 5))
    lab("blank %s %s" % (BIG, NVA))

    def fill_in(app, name, fmt, choice=None):
        box = app.box("Folder", 10)
        if fmt:
            next(t for t in box.below() if t.role == "combo box" and t.shown and "QCOW2" in t.name + "".join(c.name for c in t.below())).press()
            time.sleep(0.4)
            key(*["Down"] * fmt)
            key("Return")
            time.sleep(0.3)
        next(t for t in box.below() if t.role == "text" and t.shown).press()
        write(name)
        if choice:
            app.press(box, choice)
        app.press(box, "Continue")

    def attached(image, what):
        """what, with $L the image as a disk"""
        return lab("modprobe nbd max_part=16; L=/dev/nbd3; qemu-nbd -r -c $L %s || exit; settle $L; sleep 0.5; %s; qemu-nbd -d $L >/dev/null; sleep 0.3" % (image, what))

    def pick(app, path):
        app.box("^Open$|\nOpen\n|Other Locations", 10)
        time.sleep(0.8)
        key("ctrl+l")
        time.sleep(0.3)
        write(path)
        time.sleep(0.8)
        app.shot("pick " + os.path.basename(path))
        for _ in range(3):
            key("Return")
            if until(lambda: not any("Other Locations" in t.name for b in app.boxes() for t in b.below()), 2):
                return
        raise Gone("the file %s is not taken: %s" % (path, [b.text() for b in app.boxes()]))

    def make(app):
        app.choose(SRC)
        app.menu("Disk", "^Make an image")
        fill_in(app, "whole.qcow2", 0)
        done("images: a disk", app.work())
        for n in (1, 2, 3):
            equal("images: a disk: files of partition %d" % n, attached(HOME + "/whole.qcow2", "contents_of ${L}p%d" % n), files(part(SRC, n)))
        app.choose(SRC)
        app.menu("Disk", "^Make an image")
        fill_in(app, "full.raw", 4, "Every byte")
        done("images: every byte", app.work())
        equal("images: every byte: the same bytes", sh("sha256sum < %s/full.raw | cut -d' ' -f1" % HOME), before)
        equal("images: whose they are", sh("stat -c %%U %s/whole.qcow2 %s/full.raw" % (HOME, HOME)), "lab\nlab")
        for n, fmt, name in ((2, 0, "one.qcow2"), (1, 1, "one.vhd"), (3, 4, "one.raw")):
            app.choose(SRC, part(SRC, n))
            app.menu("Partition", "^Make an image")
            fill_in(app, name, fmt)
            done("images: partition %d, %s" % (n, name), app.work())
            equal("images: partition %d, %s: files" % (n, name), attached("%s %s/%s" % ("-f raw" if name.endswith("raw") else "", HOME, name), "contents_of ${L}p1"), files(part(SRC, n)))
        app.answers("images: made", (SRC, BIG))
        equal("images: the source is as before", whole(SRC), before)
        left_behind("images: made")
    scenario("images: made", make)

    def back(app):
        app.choose(BIG)
        app.menu("Disk", "^Write an image")
        pick(app, HOME + "/whole.qcow2")
        done("images: written on a disk", app.work())
        for n in (1, 2, 3):
            equal("images: written: files of partition %d" % n, files(part(BIG, n)), files(part(SRC, n)))
        app.choose(NVA)
        key("ctrl+o")
        pick(app, HOME + "/one.qcow2")
        done("images: of a partition, written on a disk", app.work())
        equal("images: of a partition, written: files", files(part(NVA, 1)), files(part(SRC, 2)))
        app.menu("Menu", "^Image to image")
        pick(app, HOME + "/whole.qcow2")
        fill_in(app, "again.vdi", 3)
        done("images: image to image", app.work())
        equal("images: image to image: files", attached(HOME + "/again.vdi", "contents_of ${L}p2"), files(part(SRC, 2)))
        # a name that is there already
        old = sh("sha256sum %s/one.vhd" % HOME)
        app.choose(SRC)
        app.menu("Disk", "^Make an image")
        fill_in(app, "one.vhd", 1)
        words = app.box("one.vhd|exists|already", 20).text()
        key("Escape")
        app.closed()
        equal("images: one that is there is not written over by itself", sh("sha256sum %s/one.vhd" % HOME), old)
        check("images: and it is said", re.search("exist|already|there|replace", words, re.I), words)
        # a file that is no image
        sh("echo nothing > %s/bad.qcow2" % HOME)
        target = whole(BIG)
        app.choose(BIG)
        app.menu("Disk", "^Write an image")
        pick(app, HOME + "/bad.qcow2")
        words = app.box("Close|Cancel", 30)
        check("images: a file that is no image is refused", "not an image" in words.text(), words.text())
        equal("images: and nothing was written", whole(BIG), target)
        key("Escape")
        app.closed()
        app.answers("images: back", (SRC, BIG))
        left_behind("images: back")
    scenario("images: back", back, picked=True)

    def replaced(app):
        """Another disk comes under the name of the one that was chosen, with the box of the files open."""
        app.choose(BIG)
        app.menu("Disk", "^Write an image")
        app.box("Other Locations", 10)
        target = whole(BIG)
        name = os.path.basename(BIG)
        sh("echo 1 > /sys/block/%s/device/delete; udevadm settle; for h in /sys/class/scsi_host/host*/scan; do echo '- - -' > $h; done; udevadm settle; sleep 1" % name)
        check("images: (a disk is there again as %s)" % name, until(lambda: os.path.exists(BIG), 10))
        pick(app, HOME + "/whole.qcow2")
        words = app.box("Close|Write on", 30).text()
        check("images: a disk replaced under the box is not written", "disks have changed" in words, words)
        app.press(app.box("Close|Cancel"), "Close|Cancel")
        app.closed()
        app.idle()
        equal("images: replaced: nothing was written", whole(BIG), target)
        app.answers("images: replaced", (SRC, BIG))
        app.choose(BIG)
        app.menu("Disk", "^Write an image")
        pick(app, HOME + "/one.qcow2")
        done("images: chosen anew, it is written", app.work())
        # the tool goes away under the box of an image
        app.choose(SRC)
        app.menu("Disk", "^Make an image")
        app.box("Folder", 10)
        hand.tool("")
        try:
            fill_in(app, "never.qcow2", 0)
            app.box("could not be started", 10)
            time.sleep(1.5)
            equal("images: no tool: one box, the one that says it", len(app.boxes()), 1)
            app.shot("no tool under a box")
            app.press(app.box("could not be started"), "Close")
            check("images: no tool: it can be closed", app.closed())
        finally:
            hand.tool()
        key("F5")
        until(app.views, 8)
        app.answers("images: the tool is back", (SRC, BIG))
    scenario("images: replaced", replaced, picked=True)


# ---- questions ----------------------------------------------------------------------------------
@section
def answers():
    source()
    lab("blank %s; sgdisk -n1:0:+300M %s; settle %s; mkfs.ext4 -qL keep %s" % (BIG, BIG, BIG, part(BIG, 1)))
    target = whole(BIG)

    def no(app):
        app.choose(SRC)
        app.button("^Copy$").press()
        for how in ("Cancel", "Escape", "Return"):
            paste(app, BIG)
            box = app.box("Write on", 40)
            app.press(box, "Cancel") if how == "Cancel" else key(how)
            app.closed()
            app.idle()
            equal("answers: %s to the question writes nothing" % how, whole(BIG), target)
            check("answers: %s: it is said" % how, "Nothing was written" in app.status() or "copied" in app.status(), app.status())
        app.choose(BIG, part(BIG, 1))
        app.menu("Partition", "^Delete")
        app.box("Delete /", 20)
        key("Return")
        app.closed()
        app.idle()
        equal("answers: Enter does not delete", whole(BIG), target)
        app.choose(BIG)
        app.button("^Paste$").press()
        app.box("What is copied", 40)
        key("Escape")
        app.closed()
        app.answers("answers: no", (SRC, BIG))
        app.choose(SRC)
        app.button("^Copy$").press()
        app.choose(BIG)
        app.button("^Paste$").press(times=2)      # a double click opens one box only
        app.box("What is copied|Click on", 30)
        time.sleep(0.5)
        equal("answers: a double click opens one box", len(app.boxes()), 1)
        key("Escape")
        app.closed()
        app.answers("answers: double click", (SRC, BIG))
    scenario("answers: no", no)

    def stop(app):
        app.choose(SRC)
        app.button("^Copy$").press()
        paste(app, BIG, None, "Every byte")
        app.press(app.box("Write on", 40), "Write on")
        app.box("Stop", 15)
        xdo("key", "--window", app.window[-1], "alt+F4")
        time.sleep(0.6)
        check("answers: the window is not closed under a work", app.process.poll() is None)
        app.press(app.box("Stop", 5), "Stop")
        words = app.work(60)
        check("answers: Stop: it says so", re.search("[Ss]topped", words), words)
        left_behind("answers: Stop")
        app.answers("answers: Stop", (SRC, BIG))
        app.choose(SRC)
        app.button("^Copy$").press()
        paste(app, BIG)
        done("answers: after a stop it can be done", app.work())
        equal("answers: after a stop: files", files(part(BIG, 2)), files(part(SRC, 2)))
    scenario("answers: stop", stop)


# ---- mounted, unmounted, disconnected --------------------------------------------------------------
@section
def mounts():
    lab("blank %s; sgdisk -n1:0:+300M -n2:0:0 %s; settle %s; mkfs.ext4 -qL 'my stick' %s; mkfs.vfat -n FAT %s; settle %s" % (STK, STK, STK, part(STK, 1), part(STK, 2), STK))

    def usb(app):
        for n in (1, 2):
            p = part(STK, n)
            app.choose(STK, p)
            app.menu("Partition", "^Mount$")
            check("mounts: %s is mounted" % p, until(lambda: sh("findmnt -no TARGET " + p), 10), app.status() + str([b.text() for b in app.boxes()]))
            app.idle()
        app.choose(STK, part(STK, 1))
        app.menu("Partition")
        check("mounts: what is mounted cannot be mounted again", all(not t.enabled for t in app.popup() if t.name == "Mount"))
        app.entry("^Unmount$")
        check("mounts: unmounted", until(lambda: not sh("findmnt -no TARGET " + part(STK, 1)), 10))
        app.idle()
        # one in use is not taken away
        p = part(STK, 2)
        where = sh("findmnt -no TARGET " + p)
        sh("cd '%s' && (setsid sleep 40 >/dev/null 2>&1 &)" % where)
        app.choose(STK, p)
        app.menu("Partition", "^Unmount$")
        said = app.box("is in use", 15).text()
        check("mounts: in use: it says so, and what to do", "A program has one of its files" in said and "Close it, then try again" in said, said)
        check("mounts: in use: the words of the system come after", "What the system said" in said and "busy" in said, said)
        key("Escape")
        app.closed()
        sh("pkill -x sleep")
        app.idle()
        # a file of it used as a disk, as a system started from that disk has: another reason
        sh("truncate -s 8M '%s/inside.img'" % where)
        loop = sh("losetup --find --show '%s/inside.img'" % where)
        app.choose(STK, p)
        app.menu("Partition", "^Unmount$")
        said = app.box("is in use", 15).text()
        check("mounts: something stands on it: it says that, and to shut down", "Something that is running stands on it" in said and "Shut down" in said, said)
        key("Escape")
        app.closed()
        sh("losetup -d %s; rm -f '%s/inside.img'" % (loop, where))
        app.idle()
        app.choose(SRC)
        app.menu("Disk")
        eject = next((t for t in app.popup() if "disconnect" in t.name), None)
        check("mounts: a disk inside cannot be disconnected", eject and not eject.enabled)
        key("Escape")
        time.sleep(0.4)
        app.choose(STK)
        app.menu("Disk", "disconnect")
        check("mounts: the stick is disconnected", until(lambda: not os.path.exists(STK), 15), str([b.text() for b in app.boxes()]))
        app.idle()
        app.answers("mounts: after", (SRC, BIG))
    scenario("mounts: a stick", usb)


# ---- the world changes meanwhile ------------------------------------------------------------------
@section
def world():
    source()
    lab("blank %s %s" % (BIG, SML))

    def pull(disk):
        sh("echo 1 > /sys/block/%s/device/delete; udevadm settle" % os.path.basename(disk))

    def push(disk):
        sh("for h in /sys/class/scsi_host/host*/scan; do echo '- - -' > $h; done; udevadm settle; sleep 1")
        check("world: (%s is back)" % disk, until(lambda: os.path.exists(disk), 10))

    def gone(app):
        app.choose(SML)
        app.button("^Copy$").press()
        pull(SML)
        app.choose(BIG)
        app.button("^Paste$").press()
        box = app.box("", 60)
        words = box.text()
        if any("Continue" in t.name for t in box.below()):
            app.press(box, "Continue")
            words = app.work(60)
        else:
            key("Escape")
        check("world: a source pulled out is refused", not words.startswith("Done"), words)
        app.closed()
        key("F5")
        app.idle()
        check("world: it is not copied any more", not app.things("button", "Cancel copy"), app.status())
        app.answers("world: source pulled out", (SRC, BIG))
        push(SML)
        key("F5")
        app.idle()
        app.choose(SRC)
        app.button("^Copy$").press()
        paste(app, SML)
        app.box("Write on", 40)
        target = whole(SML)
        pull(SML)
        words = app.work(60)
        check("world: a target pulled out at the question", not words.startswith("Done"), words)
        left_behind("world: target pulled out")
        push(SML)
        equal("world: target pulled out: nothing was written", whole(SML), target)
        key("F5")
        app.idle()
        app.answers("world: target pulled out", (SRC, SML))
        # mounted by somebody else between the copy and the paste
        lab("blank %s; mkfs.ext4 -qF %s; mkdir -p /mnt/other; mount -o ro %s /mnt/other" % (BIG, BIG, BIG))
        target = whole(BIG)
        app.choose(SRC)
        app.button("^Copy$").press()
        app.choose(BIG)
        app.button("^Paste$").press()
        box = app.box("", 60)
        words = box.text()
        if any("Continue" in t.name for t in box.below()):
            app.press(box, "Continue")
            words = app.work(60)
        else:
            key("Escape")
        app.closed()
        check("world: a disk mounted meanwhile is refused", not words.startswith("Done") and sh("findmnt -no TARGET " + BIG), words)
        # while it is mounted: the kernel writes some bytes when it is not any more
        equal("world: and nothing was written on it", whole(BIG), target)
        sh("umount /mnt/other")
        key("F5")
        app.idle()
        # the disk of the system
        app.choose("/dev/vda")
        app.button("^Paste$").press()
        check("world: the disk of the system is refused", "running system" in app.box("", 10).text())
        key("Escape")
        app.closed()
        app.answers("world: at the end", (SRC, BIG))
    scenario("world: disks that go", gone)

    def failing(app):
        app.choose(SRC)
        app.button("^Copy$").press()
        sh("mv /usr/local/bin/manzolo-disk-clone /usr/local/bin/mdc.off")
        try:
            key("F5")
            time.sleep(1)
            app.shot("no tool")
            check("world: no tool: it says so", until(lambda: any("not installed" in t.name for t in app.things("label")), 8), app.status())
        finally:
            sh("mv /usr/local/bin/mdc.off /usr/local/bin/manzolo-disk-clone")
        key("F5")
        app.idle()
        app.answers("world: the tool is back", (SRC, BIG))
        sh("mv /usr/local/bin/manzolo-disk-clone /usr/local/bin/mdc.off; printf '#!/bin/sh\\necho broken >&2\\nexit 1\\n' > /usr/local/bin/manzolo-disk-clone; chmod 755 /usr/local/bin/manzolo-disk-clone")
        key("F5")
        check("world: a tool that fails: it says so", until(lambda: "could not be read" in app.status(), 8), app.status())
        sh("mv /usr/local/bin/mdc.off /usr/local/bin/manzolo-disk-clone")
        key("F5")
        app.idle()
        app.answers("world: after a failure", (SRC, BIG))
    scenario("world: the tool", failing)


# ---- odd disks ------------------------------------------------------------------------------------
@section
def odd():
    source()
    lab("blank %s; for i in $(seq 1 20); do sgdisk -n$i:0:+40M -c$i:\"p$i & <u> %%s\" %s >/dev/null; done; settle %s; for i in 1 7 20; do mkfs.ext4 -qL 'x<y>&%%d_é' $(part %s $i); done" % (ODD, ODD, ODD, ODD))
    lab("blank %s; printf 'label: dos\\n,200M,L\\n,,E\\n,200M,L\\n,150M,7\\n' | sfdisk -q %s; settle %s; mkfs.ext4 -q %s; mkfs.ext4 -qL logical %s" % (SML, SML, SML, part(SML, 1), part(SML, 5)))
    lab("blank %s; sgdisk -n1:0:+300M -n2:0:+300M -n3:0:+100M %s; settle %s; echo -n x | cryptsetup luksFormat -q --pbkdf pbkdf2 --pbkdf-force-iterations 1000 %s -; pvcreate -qffy %s; vgcreate -q vg %s; lvcreate -qan -Zn -L 100M -n lv vg; mkswap %s"
        % (BIG, BIG, BIG, part(BIG, 1), part(BIG, 2), part(BIG, 2), part(BIG, 3)))
    lab("blank %s" % NVA)

    def drawn(app):
        for disk in (SRC, ODD, SML, BIG, NVA):
            for piece, _ in app.pieces(disk):
                if piece == "free":
                    continue
                app.choose(disk, piece)
                if not until(lambda: re.match(re.escape(os.path.basename(piece)) + r"\b", app.status()), 3):
                    bad("odd: a click on %s chooses it" % piece, app.status())
                    return
            hand.ok("odd: every partition of %s can be chosen" % disk)
        app.shot("odd-disks")
        app.choose(ODD, part(ODD, 7))
        app.menu("Partition", "^Change")
        shown = [t.node.get_text_iface() and hand.Atspi.Text.get_text(t.node, 0, -1) for t in app.box("Label of the filesystem", 8).below() if t.role == "text" and t.shown]
        equal("odd: label and name are shown as they are", sorted(shown), sorted(["x<y>&%d_é", "p7 & <u> %s"]))
        key("Escape")
        app.closed()
        app.answers("odd: drawn", (ODD, SML, NVA))
        # LUKS and a partition with a logical number, copied
        app.choose(BIG, part(BIG, 1))
        app.button("^Copy$").press()
        paste(app, NVA)
        done("odd: LUKS copied", app.work())
        equal("odd: LUKS: the kind", probe(part(NVA, 1), "TYPE"), "crypto_LUKS")
        app.choose(SML, part(SML, 5))
        app.button("^Copy$").press()
        paste(app, NVA, "free")
        done("odd: a logical one copied", app.work())
        equal("odd: a logical one: files", files(part(NVA, 2)), files(part(SML, 5)))
        app.choose(SML, part(SML, 6))
        app.menu("Partition", "^Delete")
        done("odd: a logical one deleted", app.work())
        check("odd: the other logical one is there", probe(part(SML, 5), "LABEL") == "logical" and not os.path.exists(part(SML, 6)))
        app.answers("odd: at the end", (ODD, SML, NVA))
        left_behind("odd")
    scenario("odd: disks", drawn)

    def small(app):
        x, y, w, h = app.main().place()
        check("odd: a small window is small", w <= 900 and h <= 520, (w, h))
        app.shot("small-window")
        first, second = [d for d, _ in app.listing()[0]][:2]
        app.answers("odd: small window", (first, second))
        hand.point(300, 300)
        xdo("click", "--repeat", 30, "--delay", 20, 5)
        time.sleep(0.5)
        app.choose("/dev/vda")
        check("odd: small window: the last disk, after scrolling", until(lambda: "/dev/vda" in app.status(), 4), app.status())
    scenario("odd: small window", small, size=(640, 480))


for f in sections:
    if not wanted or f.__name__ in wanted:
        print("== " + f.__name__)
        began = time.monotonic()
        try:
            f()
        except Exception:
            bad(f.__name__, traceback.format_exc()[-600:])
        print("       %s: %.0f s" % (f.__name__, time.monotonic() - began))
print("%d checks, %d FAILED" % (hand.checks, hand.failures) if hand.checks else "NOTHING was checked")
sys.exit(1 if hand.failures or not hand.checks else 0)
