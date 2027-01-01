#!/bin/sh
# Exercise real install recipes with a controlled PATH and a private DESTDIR.
set -eu
t=$(mktemp -d)
trap 'rm -rf "$t"' EXIT
mkdir "$t/bin"
for tool in make pkg-config install strip cmp rm rmdir stat id ln; do
    ln -s "$(command -v "$tool")" "$t/bin/$tool"
done
stage="$t/stage"
bin="$stage/usr/local/bin"
staged() (
    unset MENUS BINDIR LIBEXECDIR MAKEFLAGS MFLAGS MAKEOVERRIDES
    PATH="$t/bin" make -s -o kdbx-menu PREFIX=/usr/local DESTDIR="$stage" "$@"
)
if staged install >"$t/log" 2>&1; then exit 1; fi
grep -q 'Install dmenu or rofi first' "$t/log"
test ! -e "$stage"
ln -s /bin/true "$t/bin/dmenu"
staged install
test -x "$bin/kdbx-menu"
cmp kdbx-dmenu "$bin/kdbx-dmenu"
test ! -e "$bin/kdbx-rofi"
otp="$stage/usr/local/libexec/kdbx-menu/otp"
peer="$stage/usr/local/libexec/keepass-lite/otp"
mkdir -p "$(dirname "$peer")"
cmp helpers/otp "$otp"
install -m755 helpers/otp "$peer"
staged install
test "$otp" -ef "$peer"
staged install
test "$otp" -ef "$peer"
staged uninstall
cmp helpers/otp "$peer"
chmod 777 "$peer"
staged install
test ! "$otp" -ef "$peer"
cmp helpers/otp "$otp"
chmod 755 "$peer"
echo changed >"$peer"
staged install
test ! "$otp" -ef "$peer"
cmp helpers/otp "$otp"
grep -qx changed "$peer"
rm "$peer"
ln -s /bin/true "$t/bin/rofi"
staged install
cmp kdbx-dmenu "$bin/kdbx-dmenu"
cmp kdbx-rofi "$bin/kdbx-rofi"
for launcher in kdbx-dmenu kdbx-rofi; do
    "$bin/$launcher" --version | grep -Fq "KDBX Menu 1.3  $(realpath "$bin/kdbx-menu")"
done
rm "$t/bin/dmenu"
staged install
test ! -e "$bin/kdbx-dmenu"
cmp kdbx-rofi "$bin/kdbx-rofi"
echo custom >"$bin/kdbx-dmenu"
staged install
grep -qx custom "$bin/kdbx-dmenu"
rm "$bin/kdbx-dmenu" "$t/bin/rofi"
staged uninstall
test -z "$(find "$stage" -type f)"
staged install MENUS=rofi
test -x "$bin/kdbx-rofi"
test ! -e "$bin/kdbx-dmenu"
staged uninstall
echo 'Launcher detection, upgrades, staging and uninstall passed'
