# KDBX Menu 1.3

Two small shell launchers and a read-only C11/C++17 helper for Linux. Both launchers read KDBX directly and share the same temporary session for a file. They work independently of KeePass Lite. There is no KeePassXC, Python or Rust dependency.

## Run

Choose one launcher and point it at a local password-only database.

```sh
./kdbx-dmenu "$HOME/Passwords.kdbx"
./kdbx-rofi --db "$HOME/Passwords.kdbx"
```

Without a filename, the menu uses `KDBX_DB` or `$HOME/Passwords.kdbx`. You can set the environment variable in your desktop session and bind either launcher to a window manager shortcut. Run the launcher as your desktop user.

- **Entry** lists 15 rows at a time. Titles sort alphabetically without regard to case. The format is `Title/Username` or `Title` if the username is absent. Identical labels get a numbered suffix. History and the designated recycle bin are skipped.
- **Action** offers **Copy username**, **Copy password**, **Copy OTP**, **Copy URL**, **Copy notes** and any extra string fields. The title identifies the entry in the first menu. The action menu skips titles and empty fields. Copy OTP puts the current code on the clipboard and keeps the seed private.
- Press **Esc** in **Action** to forget that selection and return to **Entry**. Press **Esc** in **Entry** to close. Both steps work when the menu opens directly at a remembered entry.
- For one minute after selecting an entry or copying a field, reopening either launcher goes straight to that entry’s options. Use `--list` to start with the list and clear the selection.
- The unlock expires after five minutes of inactivity. Opening either launcher, navigating, going back and copying restart the countdown. Choose **Lock database** or run `kdbx-menu --lock` to forget the session immediately. Include the database path if you use a non-default file.
- For long searches on X11, install `xssstate` or `xprintidle`. While a menu is open, the helper can check X11’s display-wide idle time near expiry. Activity elsewhere on the same X display can also extend that open menu. Without a working X11 idle counter, the launchers can see menu actions only. Typing without submitting a choice on one screen for five minutes can time out. Leaving the menu open by itself never renews a session.
- Each copied field expires after 15 seconds on X11 and Wayland. The timer releases only the menu’s own clipboard selection. Copying another field starts a fresh timer. Separate clipboard managers may retain a history or restore a value.

## Upgrading

Run `make clean && make && sudo make install` in this version’s extracted directory. Check `kdbx-dmenu --version` or `kdbx-rofi --version`. Version 1.3 prints the exact helper path, normally `/usr/local/bin/kdbx-menu`. Each launcher uses the helper in its own directory. If a shortcut still opens an earlier build, point it to `/usr/local/bin/kdbx-dmenu` or `/usr/local/bin/kdbx-rofi` as appropriate.

## Build and install

The package includes a stripped x86-64 executable built against Qt 6.8 and OpenSSL 3.5. The attached helpers are Linux x86-64 binaries. Keep the helpers directory next to the executable when running from the extracted folder. On other distributions, rebuild the main executable with the local libraries.

You need GNU Make, pkg-config, C11 and C++17 compilers, Qt 6 Widgets, libxml2, zlib, OpenSSL and Nettle development files. OpenSSL releases before 3.2 also need libargon2. Install dmenu or rofi and a clipboard program. X11 uses xclip. Wayland prefers wl-copy from wl-clipboard. On Debian-based systems the example below uses `suckless-tools` for dmenu. Substitute `rofi` for a rofi-only setup, or install both packages.

```sh
sudo apt install build-essential pkg-config qt6-base-dev libxml2-dev libssl-dev nettle-dev zlib1g-dev libargon2-dev suckless-tools xclip wl-clipboard
make clean
make -j2
make test
sudo make install
```

`make install` checks for executable programs in its `PATH`. With only dmenu it installs `kdbx-dmenu`. With only rofi it installs `kdbx-rofi`. With both it installs both launchers. With neither it stops before copying files. The shared `kdbx-menu` command prefers dmenu and falls back to rofi when dmenu is absent.

Rerun `sudo make install` after switching menus. It removes an obsolete launcher only if it matches the bundled script. For staged packaging or a restricted sudo path, you can specify `MENUS=dmenu`, `MENUS=rofi` or `MENUS="dmenu rofi"` on the install command.

Launchers and the helper install under `/usr/local/bin`. The prompt and OTP binaries go in `/usr/local/libexec/kdbx-menu`. Run `sudo make uninstall` to remove them. A prefix override and staged installs work with `PREFIX` and `DESTDIR`. `make clean` removes generated binaries and object files, including the bundled application executable.

KeePass Lite and KDBX Menu each include `helpers/otp` for standalone use. When installed under the same prefix with their standard helper directories, the second installer hard-links the first program’s identical OTP executable. The two paths share one file on disk. Uninstalling one program leaves the other working. If the installed helper differs, has an unexpected owner or mode, or cannot be linked, the installer uses a private copy. Rerun `sudo make install` from either updated package to consolidate two existing matching copies.

The tests use a synthetic database with the password `menu demo`, simulated menus and clipboard owners, a test prompt and OTP program, a simulated idle counter and shortened timers. They check navigation from both fresh and remembered entries, renewal across successive launches, lengthy searches, abandoned screens, manual locking and expiry. The installed executable has no test hooks.

## Compatibility and session handling

Supported files are password-only KDBX 4.0 and 4.1 with AES-256 or ChaCha20, Argon2d, Argon2id or AES-KDF. The reader rejects symlinks, key files, KDBX 3 and unsupported formats. Attachments and reference expansion are outside the menu's scope. There is a 256 MiB limit for the database and decompressed content, and a 1 MiB limit for individual copies.

The supplied `passprompt-qt` is tried first. If the password is rejected, the dialog reopens with “Incorrect password. Try again.” until you unlock the database or cancel. Esc, Cancel and empty input stop the request. An unreadable or unsupported file stops the request too. If the file’s authentication data is damaged, the password may keep being rejected even when correct. Its binary requires Qt 6.11. A masked Qt dialog built into the executable handles loader incompatibilities. The master password never goes on a command line or into a terminal prompt.

The supplied `otp` receives the Base32 secret through standard input and the period as an argument. The menu accepts the otp or TOTP field as a raw Base32 secret or a six-digit SHA-1 otpauth TOTP URI. A raw secret defaults to 30 seconds. If the verified binary cannot return a code, a local OpenSSL calculation is used and a diagnostic is printed. Both private helpers are checked against the supplied hashes. Linux procfs is required.

A short-lived process retains a locked-in-memory derived key and an encrypted-file fingerprint, plus the selected entry UUID for one minute. The master password is never cached. If the file changes, the old unlock cannot be reused. If the cache cannot lock its memory, the menu works for that invocation only. The per-user runtime directory under `XDG_RUNTIME_DIR` (or a private directory in `/tmp`) contains named pipes. Their directory entries may remain after expiry, but the data is carried in kernel memory. A derived key grants access to its matching database. Other software running as the same user may access the live session. Only run on a trusted desktop with trusted executables and PATH. The menu programs see entry labels and field names, and the clipboard utility receives the selected value. Application memory, swap and clipboard history may retain copies.
