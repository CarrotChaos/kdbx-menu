#!/bin/sh
# Test the production timeout without touching a real desktop clipboard.
set -eu
umask 077
t=$(mktemp -d)
trap 'rm -rf "$t"' EXIT
export PATH="$t:$PATH" TEST_DIR="$t"
cat >"$t/xclip" <<'MOCK'
#!/bin/sh
set -eu
case "${0##*/} $*" in
    'wl-copy --foreground --type text/plain;charset=utf-8'|'xclip -selection clipboard -in -quiet') ;;
    *) exit 2 ;;
esac
value=$(cat)
echo "$value" >"$TEST_DIR/${0##*/}.value"
trap 'date +%s%3N >"$TEST_DIR/$value.end"; exit 0' TERM
while :; do sleep 0.05; done
MOCK
cp "$t/xclip" "$t/wl-copy"
chmod +x "$t/xclip" "$t/wl-copy"
copy_field() {
    start=$(date +%s%3N)
    printf '%s' "$1" | WAYLAND_DISPLAY="$2" ./kdbx-menu --clipboard >"$t/$1.ack"
    test "$(cat "$t/$1.ack")" = +
    elapsed=$(( $(cat "$t/$1.end") - start ))
    echo "$1 clipboard owner released after $elapsed ms"
    test "$elapsed" -ge 14800 && test "$elapsed" -lt 16500
}
copy_field first '' & first=$!
copy_field wayland demo & wayland=$!
sleep 2
copy_field newer '' & newer=$!
wait "$first"
wait "$wayland"
test "$(cat "$t/xclip.value")" = newer
test "$(cat "$t/wl-copy.value")" = wayland
test ! -e "$t/newer.end"
wait "$newer"
echo 'X11 and Wayland timeouts and independent copies passed'
