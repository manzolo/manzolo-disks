"""The hand and the eye: a real mouse and a real keyboard on the window (xdotool), and what is
written on it read from outside (AT-SPI). Nothing is ever pressed through AT-SPI."""
import os
import re
import signal
import subprocess
import time

import gi
gi.require_version("Atspi", "2.0")
from gi.repository import Atspi  # noqa: E402

Atspi.set_timeout(1500, 3000)
SHOTS = "/tmp/shots"
PAD, BAR_TOP, BAR_HEIGHT, SEGMENT_MIN = 14, 54, 42, 44.0      # src/diskview.c
FREE_MIN = 2 << 20
checks = failures = 0
scenario = ""


def ok(name):
    global checks
    checks += 1
    print("  ok   " + name)


def bad(name, detail=""):
    global checks, failures
    checks += 1
    failures += 1
    print("  FAIL %s%s" % (name, ": " + str(detail)[:600].replace("\n", " | ") if detail else ""))


def check(name, good, detail=""):
    ok(name) if good else bad(name, detail)
    return bool(good)


def equal(name, got, wanted):
    return check(name, got == wanted, "expected %r, got %r" % (wanted, got))


def until(test, seconds=10, step=0.1):
    end = time.monotonic() + seconds
    while True:
        value = test()
        if value or time.monotonic() > end:
            return value
        time.sleep(step)


def sh(command, root=True):
    """A command, as root; what it writes."""
    r = subprocess.run((["sudo", "-n"] if root else []) + ["bash", "-c", command],
                       stdin=subprocess.DEVNULL, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True)
    return r.stdout.strip()


# where the package puts the command: /usr/local/bin on Debian and Ubuntu, /usr/bin on Fedora and Arch
TOOL = next((p for p in ("/usr/local/bin/manzolo-disk-clone", "/usr/bin/manzolo-disk-clone") if os.path.exists(p)),
            "/usr/local/bin/manzolo-disk-clone")


def tool(script=None):
    """Another tool in the place of the real one ("" for none at all); with nothing, the real one again."""
    sh("[ -e {0}.off ] || mv {0} {0}.off; rm -f {0}".format(TOOL))
    if script is None:
        sh("mv {0}.off {0}".format(TOOL))
    elif script:
        with open("/tmp/tool", "w") as f:
            f.write("#!/bin/bash\n" + script + "\n")
        sh("install -m 755 /tmp/tool " + TOOL)


def lab(command):
    """The same, with the helpers of lib.sh."""
    return sh("cd /lab/guest; . ./lib.sh; " + command)


def xdo(*arguments):
    subprocess.run(["xdotool"] + [str(a) for a in arguments], stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)


def point(x, y):
    xdo("mousemove", int(x), int(y))
    time.sleep(0.05)


def click(x, y, button=1, times=1):
    point(x, y)
    xdo("click", "--repeat", times, "--delay", 60, button)


def key(*names):
    for name in names:
        # by its name xdotool presses Alt with F5, on the keyboard of this display
        xdo("key", "--clearmodifiers", "71" if name == "F5" else name)
        time.sleep(0.05)


def write(text):
    key("ctrl+a")
    xdo("type", "--delay", 15, text)


class Gone(Exception):
    """What was awaited did not come: the scenario ends here."""


class Thing:
    """Something on the screen: role, name, place."""

    def __init__(self, node):
        self.node = node
        try:
            self.role, self.name = node.get_role_name(), node.get_name() or ""
            states = node.get_state_set()
            self.shown = states.contains(Atspi.StateType.SHOWING)
            self.enabled = states.contains(Atspi.StateType.SENSITIVE)
            self.checked = states.contains(Atspi.StateType.CHECKED)
        except Exception:
            self.role = self.name = ""
            self.shown = self.enabled = self.checked = False

    def place(self):
        e = self.node.get_extents(Atspi.CoordType.SCREEN)
        return e.x, e.y, e.width, e.height

    def press(self, button=1, times=1):
        x, y, w, h = self.place()
        click(x + w / 2, y + h / 2, button, times)

    def below(self, found=None):
        found = [] if found is None else found
        try:
            for i in range(self.node.get_child_count()):
                child = self.node.get_child_at_index(i)
                if child is not None:
                    thing = Thing(child)
                    found.append(thing)
                    thing.below(found)
        except Exception:
            pass
        return found

    def text(self):
        return "\n".join(t.name for t in self.below() if t.role == "label" and t.name and t.shown)


class App:
    def __init__(self, size=(1270, 1060), **environment):
        self.errors = open("/tmp/stderr.txt", "w+")
        env = dict(os.environ, MANZOLO_DISKS_LANGUAGE="en", **environment)
        self.process = subprocess.Popen(["manzolo-disks"], env=env, stderr=self.errors, stdout=subprocess.DEVNULL)
        self.known, self.killed = None, False
        if not until(lambda: self.main(), 15):
            raise Gone("the window does not come")
        self.window = until(lambda: self.ids(), 5)
        xdo("windowsize", "--sync", self.window[-1], *size)
        xdo("windowmove", self.window[-1], 2, 2)
        self.idle()

    def ids(self):
        r = subprocess.run(["xdotool", "search", "--onlyvisible", "--pid", str(self.process.pid), "--name", "^Manzolo Disks$"],
                           stdout=subprocess.PIPE, stderr=subprocess.DEVNULL, text=True)
        return r.stdout.split()

    def windows(self):
        desk = Atspi.get_desktop(0)
        for i in range(desk.get_child_count()):
            a = desk.get_child_at_index(i)
            try:
                if a is not None and a.get_process_id() == self.process.pid:
                    return [t for t in (Thing(a.get_child_at_index(n)) for n in range(a.get_child_count())) if t.shown]
            except Exception:
                pass
        return []

    def main(self):
        return next((w for w in self.windows() if w.role == "frame" and w.name == "Manzolo Disks"), None)

    def boxes(self):
        """The windows over the main one. A menu of the right button is a window too, but no box."""
        return [w for w in self.windows() if not (w.role == "frame" and w.name == "Manzolo Disks") and w.role in ("dialog", "alert", "frame", "file chooser")]

    def things(self, role=None, name=None):
        main = self.main()
        return [t for t in (main.below() if main else []) if t.shown and (role is None or t.role == role) and (name is None or re.search(name, t.name))]

    def status(self):
        labels = [t for t in self.things("label") if t.name and not t.name.startswith("■")]
        placed = [(t.place(), t.name) for t in labels]
        return max(placed, key=lambda p: (p[0][1], -p[0][0]))[1] if placed else ""

    def idle(self, seconds=20):
        """The disks are read and nothing is going on."""
        def quiet():
            s = self.status()
            return s and "Reading the disks" not in s and "at work" not in s and "Leggo" not in s and "Lettura" not in s and "…" not in s[-1:]
        return until(quiet, seconds) and (time.sleep(0.15) or until(quiet, seconds))

    def button(self, name):
        found = [t for t in self.things() if t.role in ("button", "toggle button") and re.search(name, t.name)]
        if not found:
            raise Gone("no button %r" % name)
        return found[0]

    def refresh_button(self):
        return next(t for t in self.things("button") if t.name == "")

    # ---- menus
    def popup(self):
        """The entries one can see: of a menu of the bar, or of the right button."""
        found = [t for t in self.things() if t.role in ("button", "radio button") and t.place()[1] > 52]
        for w in self.windows():
            if w.role in ("window", "menu", "popup menu"):
                found += [t for t in w.below() if t.shown and t.role.endswith("menu item") or t.role == "menu item" and t.shown]
        return [t for t in found if t.name]

    def menu(self, menu, entry=None):
        """Opens a menu of the bar, and presses an entry of it."""
        self.button("^%s$" % menu).press()
        if not until(self.popup, 5):
            raise Gone("the menu %s does not open" % menu)
        time.sleep(0.35)          # it slides in
        if entry is not None:
            self.entry(entry)

    def entry(self, entry):
        found = next((t for t in self.popup() if re.search(entry, t.name)), None)
        if found is None:
            raise Gone("no entry %r among %s" % (entry, [t.name for t in self.popup()]))
        if not found.enabled:
            raise Gone("the entry %r is off" % entry)
        found.press()

    # ---- disks
    def listing(self):
        """The disks as they are drawn: when one has just come or gone, as they were before."""
        now, drawn = (self.read() if os.path.exists(TOOL) else [[], {}]), len(self.views())
        if len(now[0]) == drawn or not self.known:
            self.known = now
        return self.known

    def views(self):
        main = self.main()
        return [t for t in (main.below() if main else []) if t.role == "drawing area"]

    def read(self):
        disks, parts = [], {}
        for line in sh("manzolo-disk-clone --list").split("\n"):
            f = line.split("\t")
            if f[0] == "disk":
                disks.append((f[1], int(f[2])))
            elif f[0] == "part":
                parts.setdefault(f[2], []).append((int(f[4]), int(f[5]), f[1]))
        return sorted(disks), parts

    def view(self, disk):
        views = self.views()
        names = [d for d, _ in self.listing()[0]]
        if disk not in names or len(views) != len(names):
            raise Gone("%s is not drawn: %d drawn, %s" % (disk, len(views), names))
        return views[names.index(disk)].place()

    def pieces(self, disk):
        """[(partition or 'free', x of its middle on the screen)], as md_disk_segments and lay_out do."""
        disks, parts = self.listing()
        size, found, at = dict(disks)[disk], [], 0
        mine = sorted(parts.get(disk, []))
        for i, (start, length, name) in enumerate(mine):
            holds = i + 1 < len(mine) and start <= mine[i + 1][0] < start + length
            if start > at and start - at >= FREE_MIN:
                found.append(("free", start - at))
            if holds:
                at = max(at, start)
                continue
            found.append((name, length))
            at = max(at, start + length)
        if size > at and size - at >= FREE_MIN:
            found.append(("free", size - at))
        x, _, width, _ = self.view(disk)
        width -= 2 * PAD
        total = sum(s for _, s in found)
        wide = [max(SEGMENT_MIN, s / total * width) for _, s in found]
        over, spare = sum(wide), sum(w - SEGMENT_MIN for w in wide)
        if over > width and spare > 0:
            take = min(1.0, (over - width) / spare)
            wide = [w - (w - SEGMENT_MIN) * take for w in wide]
        middles, left = [], x + PAD
        for (name, _), w in zip(found, wide):
            middles.append((name, left + w / 2))
            left += w
        return middles

    def spot(self, disk, piece=None):
        """Where to press for a disk (its name), for a partition, or for its last free space."""
        x, y, _, _ = self.view(disk)
        if piece is None:
            return x + 120, y + 24
        found = [m for n, m in self.pieces(disk) if n == piece]
        if not found:
            raise Gone("%s of %s is not drawn: %s" % (piece, disk, self.pieces(disk)))
        return found[-1], y + BAR_TOP + BAR_HEIGHT / 2

    def choose(self, disk, piece=None, button=1):
        click(*self.spot(disk, piece), button)

    # ---- boxes
    def box(self, words="", seconds=20):
        """A box with these words in its title, labels or buttons."""
        def there():
            for b in self.boxes():
                everything = "\n".join([b.name] + [t.name for t in b.below() if t.shown])
                if re.search(words, everything):
                    return b
            return None
        found = until(there, seconds)
        if not found:
            raise Gone("no box with %r; there are: %s; status: %s" % (words, [b.name + ": " + b.text() for b in self.boxes()], self.status()))
        time.sleep(0.25)
        return found

    def press(self, box, name, times=1):
        found = [t for t in box.below() if t.shown and "button" in t.role and re.search(name, t.name)]
        if not found:
            raise Gone("no button %r in the box: %s" % (name, [t.name for t in box.below() if "button" in t.role]))
        found[0].press(times=times)

    def closed(self, seconds=8):
        return until(lambda: not self.boxes(), seconds)

    def work(self, seconds=150):
        """Yes to the questions, up to the last message; its words."""
        end = time.monotonic() + seconds
        while time.monotonic() < end:
            if self.process.poll() is not None:
                raise Gone("the window died")
            for b in self.boxes():
                names = [t for t in b.below() if t.shown and t.role == "button"]
                yes = [t for t in names if re.match("Write on|Delete /|Start", t.name)]
                last = [t for t in names if t.name == "Close"]
                if b.role in ("alert", "dialog") and yes:
                    time.sleep(0.3)
                    yes[0].press()
                    until(lambda: not any(re.match("Write on|Delete /|Start", t.name) for x in self.boxes() for t in x.below() if t.shown), 5)
                elif b.role in ("alert", "dialog") and last:
                    words = b.text()
                    time.sleep(0.2)
                    last[0].press()
                    self.closed()
                    self.idle()
                    return words
            time.sleep(0.2)
        raise Gone("the work does not end in %d s; status: %s; boxes: %s" % (seconds, self.status(), [b.text() for b in self.boxes()]))

    # ---- is it alive?
    def shot(self, name):
        subprocess.run(["import", "-window", "root", "%s/%s.png" % (SHOTS, re.sub("[^a-z0-9]+", "-", name.lower())[:70])], stderr=subprocess.DEVNULL)

    def answers(self, name, disks):
        """Two disks are chosen one after the other, and a menu opens and closes."""
        wrong = ""
        self.idle()
        for off in [t for t in self.things("button") if re.match("Cancel copy|Annulla copia", t.name)]:
            off.press()             # with a copy the line speaks of that, not of what is chosen
            time.sleep(0.2)
        for d in disks:
            self.choose(d)
            if not until(lambda: d in self.status(), 4):
                wrong = "a click on %s: %r" % (d, self.status())
                break
        if not wrong:
            more = next((t for t in self.things("toggle button") if re.match("Disk$|Disco$", t.name)), None)
            if more is None:
                wrong = "no menu in the bar"
            else:
                more.press()
                if not until(self.popup, 4):
                    wrong = "the menu does not open"
                else:
                    time.sleep(0.3)
                    key("Escape")
                    if not until(lambda: not self.popup(), 4):
                        wrong = "the menu does not close"
        if wrong:
            self.shot(name + " frozen")
            print("       " + sh("gdb -p %d -batch -ex 'print (void*)gtk_grab_get_current()' -ex 'bt 12' 2>/dev/null | tail -n 14" % self.process.pid).replace("\n", "\n       "))
        return check(name + ": the window answers", not wrong, wrong)

    def end(self, name, picked=False):
        """Closed with its button; what it wrote on stderr is a fault."""
        if self.process.poll() is None:
            for _ in range(3):
                for b in self.boxes() + self.popup():
                    key("Escape")
                    time.sleep(0.2)
            try:
                self.button("^(Close|Chiudi)$").press()
            except Gone:
                pass
            code = until(lambda: self.process.poll() is not None, 6)
            if not check(name + ": it closes", code):
                self.shot(name + " not closed")
                self.killed = True
                os.kill(self.process.pid, signal.SIGKILL)
        self.process.wait()
        if self.process.returncode != 0 and not self.killed:
            bad(name + ": it ends well", "status %s" % self.process.returncode)
        self.errors.seek(0)
        # GTK 3.24 says gtk_widget_event of its own box that opens a file, when Enter closes it
        faults = [line.strip() for line in self.errors if re.search("CRITICAL|WARNING|Traceback|ERROR", line)
                  and not (picked and "gtk_widget_event: assertion" in line)
                  and not re.search("dconf|ATK_IS_COMPONENT|accessibility bus|recently-used|gail|atk-bridge", line)]
        check(name + ": nothing to complain about on stderr", not faults, " / ".join(sorted({re.sub(r"\S*:\d+\)|\d\d:\d\d:[\d.]+", "", f) for f in faults})[:4]))
