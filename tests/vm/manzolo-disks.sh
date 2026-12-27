#!/bin/bash
# The window with a real mouse on real disks: tests/vm/BATTERY.md says what is tried and why.
# It runs in a machine that is thrown away (tests/vm/run.sh), never on a computer in use.
#
# disks:
#   SRC scsi 4G
#   BIG scsi 5G
#   SML scsi 1500M
#   ODD scsi 3500M
#   NVA nvme 4G
#   STK usb 1G
#
# shellcheck source=/dev/null
. "$(dirname "$0")/lib.sh"
dpkg -i "$SRC/window/manzolo-disks.deb" > /root/dpkg.log 2>&1 || { bad "the package is installed: $(tail -n 2 /root/dpkg.log)"; finish; }
mkdir -p /usr/share/manzolo-disk-clone && cp -r "$SRC"/disk/disk-cloner/. /usr/share/manzolo-disk-clone/
printf '#!/bin/bash\nexec bash /usr/share/manzolo-disk-clone/manzolo-disk-clone.sh "$@"\n' > /usr/bin/manzolo-disk-clone
chmod 755 /usr/bin/manzolo-disk-clone
# there is nobody to give a password to: mounting is allowed, as it is to who sits at the computer
printf 'polkit.addRule(function(a, s) { if (a.id.indexOf("org.freedesktop.udisks2.") == 0 && s.user == "lab") return polkit.Result.YES; });\n' > /etc/polkit-1/rules.d/00-lab.rules
loginctl enable-linger lab
for _ in {1..50}; do [ -S /run/user/1000/bus ] && break; sleep 0.2; done
Xvfb :9 -screen 0 1280x1100x24 > /dev/null 2>&1 &
for _ in {1..50}; do [ -S /tmp/.X11-unix/X9 ] && break; sleep 0.2; done
install -d -o lab /tmp/shots
runuser -u lab -- env HOME=/home/lab DISPLAY=:9 XDG_RUNTIME_DIR=/run/user/1000 ONLY="${ONLY:-}" GTK_MODULES=gail:atk-bridge \
    PATH="$PATH:/usr/sbin:/sbin" dbus-run-session -- bash -c 'openbox 2>/dev/null & exec python3 -u /lab/guest/battery.py' 2>/root/session.err
status=$?
cp /tmp/shots/*.png "$SCREENS/" 2>/dev/null
[ $status -le 1 ] || tail -n 5 /root/session.err
exit $status
