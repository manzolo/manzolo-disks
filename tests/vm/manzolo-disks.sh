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
# the two packages as they are published: the window asks for the tool of its version
# (those of the system of this machine: .deb, .rpm or .pkg.tar.zst)
if ls "$SRC"/window/*.rpm >/dev/null 2>&1; then
    dnf -q -y install "$SRC"/window/*.rpm > /root/dpkg.log 2>&1 && rpm -q manzolo-disks manzolo-disk-clone >> /root/dpkg.log 2>&1
elif ls "$SRC"/window/*.pkg.tar.zst >/dev/null 2>&1; then
    pacman -U --noconfirm "$SRC"/window/*.pkg.tar.zst > /root/dpkg.log 2>&1
else
    dpkg -i "$SRC/window/manzolo-disk-clone.deb" "$SRC/window/manzolo-disks.deb" > /root/dpkg.log 2>&1
fi || { bad "the packages are installed: $(tail -n 2 /root/dpkg.log)"; finish; }
echo "the window tried: $(manzolo-disks --version 2>&1) with $(manzolo-disk-clone --version 2>&1) on $(. /etc/os-release; echo "$PRETTY_NAME")"
# there is nobody to give a password to: mounting is allowed, as it is to who sits at the computer
printf 'polkit.addRule(function(a, s) { if (a.id.indexOf("org.freedesktop.udisks2.") == 0 && s.user == "lab") return polkit.Result.YES; });\n' > /etc/polkit-1/rules.d/00-lab.rules
# the window asks for the rights with pkexec where sudo wants a password: pkexec must be told the path the
# tool really has, or the words and the yes of our action are not those it uses. With that action allowed
# to lab, and no other, the tool starts through pkexec only if the path is the right one.
printf 'polkit.addRule(function(a, s) { if (a.id == "it.manzolo.Disks.clone" && s.user == "lab") return polkit.Result.YES; });\n' > /etc/polkit-1/rules.d/01-lab-disks.rules
sleep 1
told=$(sed -n 's/.*exec.path">\(.*\)<.*/\1/p' /usr/share/polkit-1/actions/it.manzolo.Disks.policy)
[ -x "$told" ]; result "pkexec is told a path where the tool is ($told)" $?
runuser -u lab -- pkexec "$told" --list > /root/pkexec.out 2>&1 < /dev/null; result "through pkexec, with only our action allowed, the tool reads the disks" $? "$(tail -n 2 /root/pkexec.out)"
grep -q "^disk$(printf '\t')" /root/pkexec.out; result "and lists them" $?
rm -f /etc/polkit-1/rules.d/01-lab-disks.rules
LAB_UID=$(id -u lab)
loginctl enable-linger lab
for _ in {1..50}; do [ -S "/run/user/$LAB_UID/bus" ] && break; sleep 0.2; done
Xvfb :9 -screen 0 1280x1100x24 > /dev/null 2>&1 &
for _ in {1..50}; do [ -S /tmp/.X11-unix/X9 ] && break; sleep 0.2; done
install -d -o lab /tmp/shots
# a bus for the session. Where SELinux is on (Fedora) one made here may not start the services that read
# the window: the bus systemd keeps for the user is taken, as a desktop does.
SESSION="dbus-run-session --"
if command -v selinuxenabled >/dev/null 2>&1 && selinuxenabled; then SESSION="env DBUS_SESSION_BUS_ADDRESS=unix:path=/run/user/$LAB_UID/bus"; fi
runuser -u lab -- env HOME=/home/lab DISPLAY=:9 XDG_RUNTIME_DIR=/run/user/$LAB_UID ONLY="${ONLY:-}" GTK_MODULES=gail:atk-bridge \
    PATH="$PATH:/usr/sbin:/sbin" $SESSION bash -c 'openbox 2>/dev/null & exec python3 -u /lab/guest/battery.py' 2>/root/session.err
status=$?
cp /tmp/shots/*.png "$SCREENS/" 2>/dev/null
[ $status -le 1 ] || tail -n 5 /root/session.err
exit $status
