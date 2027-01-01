#!/bin/sh
# All entries, values and the password in demo.kdbx are synthetic.
set -eu
umask 077
t=$(mktemp -d)
export TEST_BIN="$t" PATH="$t:$PATH" XDG_RUNTIME_DIR="$t"
export KDBX_DB="$t/db.kdbx"
unset WAYLAND_DISPLAY DISPLAY
./test-menu --test-totp
cp tests/demo.kdbx "$KDBX_DB"
cp kdbx-dmenu kdbx-rofi "$t/"
cp test-menu "$t/kdbx-menu"
trap 'kdbx-dmenu --lock || :; rm -rf "$t"' EXIT
cat >"$t/passprompt-qt" <<'MOCK'
#!/bin/sh
set -eu
[ "$#" = 2 ] && [ "$1" = "-m" ] || exit 2
echo "$2" >>"$TEST_BIN/prompts"
case "${DEMO_FLOW-normal}" in
  cancel) exit 1 ;;
  retry|stop|empty|fallback)
    n=$(wc -l <"$TEST_BIN/prompts")
    [ "$n" -le 3 ] || exit 2
    if [ "$n" = 1 ]; then echo wrong; exit 0; fi
    case "$DEMO_FLOW" in
      stop) exit 1 ;;
      empty) exit 0 ;;
      fallback) exit 127 ;;
      retry) if [ "$n" = 2 ]; then echo wrong; exit 0; fi ;;
    esac ;;
esac
echo 'menu demo'
MOCK
cat >"$t/otp" <<'MOCK'
#!/bin/sh
set -eu
[ "$1" = "-" ]
read -r secret
[ "$secret" = JBSWY3DPEHPK3PXP ]
echo "$2" >"$TEST_BIN/period"
printf '045678\n'
MOCK
cat >"$t/dmenu" <<'MOCK'
#!/bin/sh
set -eu
cat >"$TEST_BIN/current"
case "$*" in *"-l 15 "*|*"-lines 15 "*) : ;; *) grep -q '^Lock database$' "$TEST_BIN/current" || exit 3;; esac
while [ "$1" != -p ]; do shift; done
[ "$#" = 2 ]
echo "$2" >>"$TEST_BIN/screens"
if grep -q '^Lock database$' "$TEST_BIN/current"; then
  [ "$2" = "Action" ]
  if grep -Eiq '^Copy (field.*[[:space:]])?title$' "$TEST_BIN/current";then exit 3;fi
  cp "$TEST_BIN/current" "$TEST_BIN/fields"
  if [ "${WAIT_OPTIONS-}" ]; then sleep "$WAIT_OPTIONS"; fi
  if [ "$ACTION" = Esc ];then touch "$TEST_BIN/back"; exit 1; fi
  printf '%s\n' "$ACTION"
else
  [ "$2" = "Entry" ]
  cp "$TEST_BIN/current" "$TEST_BIN/entries"
  if [ "${WAIT_LIST-}" ]; then sleep "$WAIT_LIST"; fi
  if [ -e "$TEST_BIN/back" ]; then rm "$TEST_BIN/back"; exit 1; fi
  [ "$ENTRY" != Esc ] || exit 1
  printf '%s\n' "$ENTRY"
fi
MOCK
cp "$t/dmenu" "$t/rofi"
cat >"$t/xssstate" <<'MOCK'
#!/bin/sh
[ "$1" = -i ] || exit 2
printf '%s\n' "${IDLE_MS-90000}"
MOCK
chmod +x "$t/xssstate"
cat >"$t/xclip" <<'MOCK'
#!/bin/sh
cat >"$TEST_BIN/copied"
MOCK
cp "$t/xclip" "$t/wl-copy"
chmod +x "$t/passprompt-qt" "$t/otp" "$t/dmenu" "$t/rofi" "$t/xclip" "$t/wl-copy"
export ENTRY="Gmail/bob@example.test" ACTION="Copy username"
kdbx-dmenu
test "$(cat "$t/copied")" = bob@example.test
printf '%s\n' aLPHA/A Gmail/bob@example.test Same 'Same  [2]' 'two lines' zebra >"$t/expected"
cmp "$t/expected" "$t/entries"
printf '%s\n' 'Copy username' 'Copy password' 'Copy OTP' 'Copy URL' 'Copy notes' 'Copy field  ·  Account ID' >"$t/expected"
echo "Lock database" >>"$t/expected"
cmp "$t/fields" "$t/expected"
rm "$t/entries"
ACTION="Copy password" kdbx-rofi
test ! -f "$t/entries"
test "$(cat "$t/copied")" = " %$ hello ' ! "
ACTION="Copy OTP" kdbx-rofi
test "$(cat "$t/copied")" = 045678
test "$(cat "$t/period")" = 45
ACTION="Copy field  ·  Account ID" kdbx-dmenu
test "$(cat "$t/copied")" = "custom text"
ACTION="Copy notes" WAYLAND_DISPLAY=demo kdbx-rofi
printf 'first\nsecond\n' | cmp - "$t/copied"
test "$(wc -l < "$t/prompts")" -eq 1
echo 'Sorted rows, both launchers, one shared unlock, field order, OTP, multiline and custom fields passed'
sleep 2
ENTRY=zebra ACTION="Copy password" kdbx-dmenu
test -f "$t/entries"
test "$(cat "$t/copied")" = 'no username'
test "$(head -1 "$t/fields")" = 'Copy password'
! grep -Eq '^Copy (username|OTP|URL|notes)$' "$t/fields"
test "$(wc -l < "$t/prompts")" -eq 1
ENTRY='Same  [2]' ACTION="Copy password" kdbx-rofi --list
test "$(cat "$t/copied")" = duplicate2
ENTRY=aLPHA/A ACTION="Copy OTP" kdbx-rofi --list
test "$(cat "$t/period")" = 30
! grep -q '^Copy password$' "$t/fields"
echo 'Entry timeout, absent fields, duplicate titles, raw OTP and --list passed'
rm -f "$t/copied"
: >"$t/screens"
ACTION=Esc kdbx-rofi
printf '%s\n' "Action" "Entry" | cmp - "$t/screens"
: >"$t/screens"
ENTRY=Esc kdbx-dmenu
printf '%s\n' "Entry" | cmp - "$t/screens"
: >"$t/screens"
ACTION=Esc kdbx-dmenu
printf '%s\n' "Entry" "Action" "Entry" | cmp - "$t/screens"
test ! -f "$t/copied"
# Run the shared command with only the rofi stub available.
for tool in cat grep cp; do ln -s "$(command -v "$tool")" "$t/$tool"; done
mv "$t/dmenu" "$t/disabled"
: >"$t/screens"
PATH="$t" ENTRY=Esc kdbx-menu --list
printf '%s\n' Entry | cmp - "$t/screens"
mv "$t/disabled" "$t/dmenu"
echo 'Escape from remembered or new options returns to the list, clears selection and never copies'
sleep 4
WAIT_LIST=3 WAIT_OPTIONS=4 kdbx-rofi
test "$(cat "$t/copied")" = bob@example.test
test "$(wc -l < "$t/prompts")" -eq 1
: >"$t/screens"
ACTION="Copy password" kdbx-dmenu
printf '%s\n' "Action" | cmp - "$t/screens"
test "$(wc -l < "$t/prompts")" -eq 1
echo 'Reopening, changing screens and copying refresh the appropriate timeouts'
rm "$t/copied"
DISPLAY=:test IDLE_MS=500 WAIT_OPTIONS=7 kdbx-rofi
test "$(cat "$t/copied")" = bob@example.test
test "$(wc -l < "$t/prompts")" -eq 1
rm "$t/copied"
DISPLAY=:test IDLE_MS=90000 WAIT_OPTIONS=7 kdbx-dmenu
test ! -f "$t/copied"
kdbx-rofi
test "$(wc -l < "$t/prompts")" -eq 2
echo 'An active search extends a single screen, an abandoned one expires without copying'
sleep 7
kdbx-dmenu
test "$(wc -l < "$t/prompts")" -eq 3
ACTION="Lock database" kdbx-rofi
kdbx-dmenu
test "$(wc -l < "$t/prompts")" -eq 4
kdbx-dmenu --lock
DEMO_FLOW=cancel kdbx-rofi
test "$(wc -l < "$t/prompts")" -eq 5
first="Unlock KDBX database"
retry="Incorrect password. Try again."
for flow in stop empty; do
  : >"$t/prompts"
  rm -f "$t/copied" "$t/entries"
  DEMO_FLOW=$flow kdbx-dmenu
  printf '%s\n' "$first" "$retry" | cmp - "$t/prompts"
  test ! -e "$t/copied"
  test ! -e "$t/entries"
done
: >"$t/prompts"
DEMO_FLOW=retry kdbx-rofi
printf '%s\n' "$first" "$retry" "$retry" | cmp - "$t/prompts"
test "$(cat "$t/copied")" = bob@example.test
ACTION="Copy password" kdbx-dmenu
test "$(wc -l < "$t/prompts")" -eq 3
test "$(cat "$t/copied")" = " %$ hello ' ! "
kdbx-dmenu --lock
: >"$t/prompts"
rm -f "$t/copied"
QT_QPA_PLATFORM=offscreen TEST_QT_DIALOG=yes DEMO_FLOW=fallback kdbx-dmenu
printf '%s\n' "$first" "$retry" | cmp - "$t/prompts"
test "$(cat "$t/copied")" = bob@example.test
echo 'Repeated retries, -m messages, cancellation, empty input, cached success and masked Qt retry passed'
cmp "$KDBX_DB" tests/demo.kdbx
printf '!' >> "$KDBX_DB"
if kdbx-dmenu 2>"$t/error"; then exit 1; fi
test "$(wc -l < "$t/prompts")" -eq 3
printf 'invalid file' >"$KDBX_DB"
if kdbx-rofi 2>"$t/error"; then exit 1; fi
grep -q 'not a KeePass' "$t/error"
test "$(wc -l < "$t/prompts")" -eq 4
echo 'Idle timeout, manual lock, unchanged file, snapshot invalidation and invalid file handling passed'
