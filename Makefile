PREFIX ?= /usr/local
BINDIR ?= $(PREFIX)/bin
LIBEXECDIR ?= $(PREFIX)/libexec/kdbx-menu
PEER_OTP = $(DESTDIR)$(PREFIX)/libexec/keepass-lite/otp
PKGS = libxml-2.0 libcrypto nettle zlib
CPPFLAGS += -D_GNU_SOURCE -D_FORTIFY_SOURCE=2
ifeq ($(shell pkg-config --atleast-version=3.2 libcrypto && echo yes),)
CPPFLAGS += -DUSE_LIBARGON2
PKGS += libargon2
endif
CFLAGS ?= -Os
CXXFLAGS ?= -Os
WARN = -Wall -Wextra -Wpedantic -Wformat=2
FLAGS = $(WARN) -ffunction-sections -fdata-sections -fPIC -fstack-protector-strong
LINK = -pie -Wl,--gc-sections,-z,relro,-z,now
QTFLAGS = $(patsubst -I%,-isystem%,$(shell pkg-config --cflags Qt6Widgets))
INCS = $(shell pkg-config --cflags $(PKGS))
LIBS = $(shell pkg-config --libs Qt6Widgets $(PKGS))
RELHELP = $(shell realpath -m --relative-to="$(BINDIR)" "$(LIBEXECDIR)")
DEFS = '-DHELPER_PATH="$(RELHELP)"'
OBJ = menu.o cache.o io.o kdbx.o
all: kdbx-menu
kdbx-menu: $(OBJ)
	$(CXX) $(LDFLAGS) $(LINK) -o $@ $^ $(LIBS) $(LDLIBS)
io.o kdbx.o: %.o: %.c vault.h Makefile
	$(CC) $(CPPFLAGS) $(CFLAGS) $(FLAGS) -std=c11 $(INCS) -c $< -o $@
menu.o cache.o: %.o: %.cpp vault.h cache.h Makefile
	$(CXX) $(CPPFLAGS) $(CXXFLAGS) $(FLAGS) -std=c++17 $(QTFLAGS) $(DEFS) $(INCS) -c $< -o $@
MENUS ?= $(shell for m in dmenu rofi; do p=$$(command -v $$m) && test -f "$$p" && test -x "$$p" && echo $$m; done)
install: private launchers := $(addprefix kdbx-,$(filter dmenu rofi,$(MENUS)))
install: kdbx-menu
	@test -n "$(launchers)" || { echo "Install dmenu or rofi first, then rerun make install." >&2; exit 1; }
	install -d "$(DESTDIR)$(BINDIR)" "$(DESTDIR)$(LIBEXECDIR)"
	install -m755 -s kdbx-menu "$(DESTDIR)$(BINDIR)/"
	install -m755 $(launchers) "$(DESTDIR)$(BINDIR)/"
	install -m755 helpers/passprompt-qt "$(DESTDIR)$(LIBEXECDIR)/"
	@set -e; src="$(PEER_OTP)"; dst="$(DESTDIR)$(LIBEXECDIR)/otp"; \
	if test -f "$$src" && test ! -L "$$src" && \
	   test "$$(stat -c '%u:%a' "$$src")" = "$$(id -u):755" && cmp -s helpers/otp "$$src"; then \
		if test ! -L "$$dst" && test "$$src" -ef "$$dst"; then exit 0; fi; \
		if ln -fT "$$src" "$$dst"; then exit 0; fi; \
	fi; \
	install -m755 -T helpers/otp "$$dst"
	@set -e; for f in $(filter-out $(launchers),kdbx-dmenu kdbx-rofi); do \
		old="$(DESTDIR)$(BINDIR)/$$f"; \
		if test -f "$$old" && test ! -L "$$old" && cmp -s "$$f" "$$old"; then rm -f "$$old"; fi; \
	done
uninstall:
	rm -f "$(DESTDIR)$(BINDIR)/kdbx-menu" "$(DESTDIR)$(BINDIR)/kdbx-dmenu" "$(DESTDIR)$(BINDIR)/kdbx-rofi"
	rm -f "$(DESTDIR)$(LIBEXECDIR)/otp" "$(DESTDIR)$(LIBEXECDIR)/passprompt-qt"
	-rmdir "$(DESTDIR)$(LIBEXECDIR)" 2>/dev/null
clean:
	rm -f $(OBJ) kdbx-menu test-menu
.PHONY: all install uninstall clean test

test-menu: menu.cpp cache.cpp vault.h cache.h io.o kdbx.o Makefile
	$(CXX) $(CPPFLAGS) $(CXXFLAGS) $(FLAGS) -std=c++17 $(QTFLAGS) $(INCS) $(DEFS) -DMENU_TEST $(LINK) $(LDFLAGS) -o $@ menu.cpp cache.cpp io.o kdbx.o $(LIBS) $(LDLIBS)
test: test-menu kdbx-menu
	sh tests/install.sh
	sh tests/clipboard.sh
	sh tests/check.sh
