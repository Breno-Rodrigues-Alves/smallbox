# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 Breno Rodrigues Alves
# SmallBox — ultra-minimalist Unix utility suite (POSIX-compatible Makefile)

CC ?= cc
PREFIX ?= /usr/local
LIBC ?= glibc
BINDIR ?= $(PREFIX)/bin
DESTDIR ?=
INSTALL ?= install

SB_CFLAGS = -std=c17 -Wall -Wextra -Werror -pedantic -D_POSIX_C_SOURCE=200809L -Iinclude -Os -ffunction-sections -fdata-sections -fno-unwind-tables -fno-asynchronous-unwind-tables -fomit-frame-pointer
SB_LDFLAGS = -Wl,--gc-sections -s

SRCS = modules/main.c modules/fs_ops.c modules/text_ops.c modules/sys_ops.c modules/term_ops.c modules/hash_ops.c
HDRS = include/smallbox.h

COMMANDS = base64 bottom cat chmod chown clear copy count cp cut df disk du echo encode env find free grep hash head id kill link list ln ls makedir memory mkdir move mv owner perm print printf procs ps range read remove repeat replace rm seq size sleep sort stop sysinfo tail top touch tr uname uniq unique uptime user wait wc whoami yes

VERSION = 1.0.0
SRC_TARBALL = smallbox-$(VERSION)-src.tar.gz
STATIC_TARBALL = smallbox-$(VERSION)-linux-x86_64-static.tar.gz

.PHONY: all deps install uninstall test size check-all dist clean

all: smallbox

smallbox: $(SRCS) $(HDRS) Makefile
	@if [ "$(LIBC)" != glibc ] && [ "$(LIBC)" != musl ]; then echo "Makefile: LIBC must be glibc or musl (got '$(LIBC)')" >&2; exit 1; fi; \
	if [ "$(LIBC)" = musl ]; then \
		compiler="$(CC)"; \
		if [ "$$compiler" = cc ]; then compiler=musl-gcc; fi; \
		echo "$$compiler $(SB_CFLAGS) -static $(SRCS) -o $@ $(SB_LDFLAGS)"; \
		$$compiler $(CFLAGS) $(SB_CFLAGS) $(SRCS) -o $@ -static $(SB_LDFLAGS); \
	else \
		echo "$(CC) $(SB_CFLAGS) $(SRCS) -o $@ $(SB_LDFLAGS)"; \
		$(CC) $(CFLAGS) $(SB_CFLAGS) $(SRCS) -o $@ $(SB_LDFLAGS); \
	fi

deps:
	@set -eu; \
	SUDO=""; \
	if [ "$$(id -u)" -ne 0 ] && command -v sudo >/dev/null 2>&1; then SUDO=sudo; fi; \
	if command -v apt-get >/dev/null 2>&1; then \
		echo "deps: apt-get"; \
		$$SUDO apt-get update; \
		DEBIAN_FRONTEND=noninteractive $$SUDO apt-get install -y gcc make binutils musl-tools; \
	elif command -v dnf >/dev/null 2>&1; then \
		echo "deps: dnf"; \
		$$SUDO dnf install -y gcc make binutils musl-gcc musl-libc; \
	elif command -v pacman >/dev/null 2>&1; then \
		echo "deps: pacman"; \
		$$SUDO pacman -Syu --noconfirm --needed gcc make binutils musl; \
	elif command -v apk >/dev/null 2>&1; then \
		echo "deps: apk"; \
		$$SUDO apk add --no-cache gcc make binutils musl-dev; \
	elif command -v zypper >/dev/null 2>&1; then \
		echo "deps: zypper"; \
		$$SUDO zypper --non-interactive install gcc make binutils musl-gcc; \
	else \
		echo "deps: no supported package manager (apt/dnf/pacman/apk/zypper) found" >&2; \
		exit 1; \
	fi; \
	echo "deps: done"

install: all
	@set -eu; \
	prefix='$(PREFIX)'; \
	bindir='$(DESTDIR)$(BINDIR)'; \
	libbindir='$(DESTDIR)$(PREFIX)/lib/smallbox/bin'; \
	mkdir -p "$$bindir" "$$libbindir"; \
	$(INSTALL) -m 0755 smallbox "$$bindir/smallbox"; \
	for cmd in $(COMMANDS); do ln -sf ../../../bin/smallbox "$$libbindir/$$cmd"; done; \
	echo "installed $$bindir/smallbox and command symlinks in $$libbindir"; \
	if [ -z '$(DESTDIR)' ]; then \
		case $$prefix in /*) ;; *) prefix=$$(pwd)/$$prefix ;; esac; \
		current_user=$$(id -un); \
		target_user=$${SUDO_USER:-$$current_user}; \
		target_home=""; \
		if [ -n "$${SUDO_USER:-}" ] && [ "$$(id -u)" -eq 0 ] && [ "$$target_user" != "$$current_user" ]; then \
			if command -v getent >/dev/null 2>&1; then target_home=$$(getent passwd "$$target_user" 2>/dev/null | cut -d: -f6); fi; \
			if [ -z "$$target_home" ]; then target_home=$$(eval echo "~$$target_user"); fi; \
		else \
			target_home=$$HOME; \
		fi; \
		if { [ -z "$$target_home" ] || [ "$$target_home" = "~$$target_user" ]; } && command -v getent >/dev/null 2>&1; then \
			target_home=$$(getent passwd "$$target_user" 2>/dev/null | cut -d: -f6); \
		fi; \
		if [ -n "$$target_home" ] && [ -d "$$target_home" ]; then \
			libpath="$$prefix/lib/smallbox/bin"; \
			for cfg in "$$target_home/.bashrc" "$$target_home/.zshrc"; do \
				touch "$$cfg"; \
				awk '/^# >>> SmallBox >>>$$/ {skip=1; next} /^# <<< SmallBox <<<$$/ {skip=0; next} !skip' "$$cfg" > "$$cfg.smallbox-tmp"; \
				cat "$$cfg.smallbox-tmp" > "$$cfg"; \
				rm -f "$$cfg.smallbox-tmp"; \
				printf '%s\n' '# >>> SmallBox >>>' "export PATH=\"\$$PATH:$$libpath\"" '# <<< SmallBox <<<' >> "$$cfg"; \
				if [ "$$(id -u)" -eq 0 ] && [ -n "$${SUDO_USER:-}" ] && [ "$$target_user" != "$$current_user" ]; then chown "$$target_user:$$(id -gn "$$target_user")" "$$cfg"; fi; \
			done; \
			mkdir -p "$$target_home/.config/fish"; \
			cfg="$$target_home/.config/fish/config.fish"; \
			touch "$$cfg"; \
			awk '/^# >>> SmallBox >>>$$/ {skip=1; next} /^# <<< SmallBox <<<$$/ {skip=0; next} !skip' "$$cfg" > "$$cfg.smallbox-tmp"; \
			cat "$$cfg.smallbox-tmp" > "$$cfg"; \
			rm -f "$$cfg.smallbox-tmp"; \
			printf '%s\n' '# >>> SmallBox >>>' "fish_add_path -g -a \"$$libpath\"" '# <<< SmallBox <<<' >> "$$cfg"; \
			if [ "$$(id -u)" -eq 0 ] && [ -n "$${SUDO_USER:-}" ] && [ "$$target_user" != "$$current_user" ]; then chown "$$target_user:$$(id -gn "$$target_user")" "$$cfg"; fi; \
			echo "updated shell configuration for $$target_user ($$target_home)"; \
		else \
			echo "install: could not determine home directory for $$target_user; skipping shell configuration" >&2; \
		fi; \
	fi

uninstall:
	@set -eu; \
	bindir='$(DESTDIR)$(BINDIR)'; \
	libdir='$(DESTDIR)$(PREFIX)/lib/smallbox'; \
	rm -f "$$bindir/smallbox"; \
	rm -rf "$$libdir/bin"; \
	rmdir "$$libdir" 2>/dev/null || true; \
	echo "removed $$bindir/smallbox and $$libdir/bin symlinks"; \
	if [ -z '$(DESTDIR)' ]; then \
		current_user=$$(id -un); \
		target_user=$${SUDO_USER:-$$current_user}; \
		target_home=""; \
		if [ -n "$${SUDO_USER:-}" ] && [ "$$(id -u)" -eq 0 ] && [ "$$target_user" != "$$current_user" ]; then \
			if command -v getent >/dev/null 2>&1; then target_home=$$(getent passwd "$$target_user" 2>/dev/null | cut -d: -f6); fi; \
			if [ -z "$$target_home" ]; then target_home=$$(eval echo "~$$target_user"); fi; \
		else \
			target_home=$$HOME; \
		fi; \
		if { [ -z "$$target_home" ] || [ "$$target_home" = "~$$target_user" ]; } && command -v getent >/dev/null 2>&1; then \
			target_home=$$(getent passwd "$$target_user" 2>/dev/null | cut -d: -f6); \
		fi; \
		if [ -n "$$target_home" ] && [ -d "$$target_home" ]; then \
			for cfg in "$$target_home/.bashrc" "$$target_home/.zshrc" "$$target_home/.config/fish/config.fish"; do \
				if [ -f "$$cfg" ]; then \
					awk '/^# >>> SmallBox >>>$$/ {skip=1; next} /^# <<< SmallBox <<<$$/ {skip=0; next} !skip' "$$cfg" > "$$cfg.smallbox-tmp"; \
					cat "$$cfg.smallbox-tmp" > "$$cfg"; \
					rm -f "$$cfg.smallbox-tmp"; \
					if [ "$$(id -u)" -eq 0 ] && [ -n "$${SUDO_USER:-}" ] && [ "$$target_user" != "$$current_user" ]; then chown "$$target_user:$$(id -gn "$$target_user")" "$$cfg"; fi; \
				fi; \
			done; \
			echo "removed SmallBox shell configuration block for $$target_user"; \
		fi; \
	fi

test: all
	@if [ "$$(id -u)" -eq 0 ] && command -v su >/dev/null 2>&1 && id nobody >/dev/null 2>&1; then \
		echo "test: running tests as user 'nobody'"; \
		if su nobody -s /bin/sh -c 'test -x "$(CURDIR)/smallbox" && test -r "$(CURDIR)/tests/run_tests.sh"'; then \
			exec su nobody -s /bin/sh -c 'HOME=/tmp SMALLBOX_TEST_DROPPED=1 sh "$(CURDIR)/tests/run_tests.sh"'; \
		else \
			echo "test: cannot run as 'nobody' (permissions); falling back to current user" >&2; \
		fi; \
	fi; \
	SMALLBOX_ROOT="$(CURDIR)" sh ./tests/run_tests.sh

size: all
	@bytes=$$(wc -c < smallbox); \
	kb=$$(awk -v b="$$bytes" 'BEGIN {printf "%.1f", b/1024}'); \
	printf 'smallbox: %s bytes (%.1f KiB)\n' "$$bytes" "$$kb"; \
	if [ "$$bytes" -lt 45000 ]; then echo "size: smallbox is smaller than 45 KB"; else echo "size: smallbox exceeds the 45 KB target"; fi; \
	for tool in toybox busybox; do \
		if command -v $$tool >/dev/null 2>&1; then \
			p=$$(command -v $$tool); \
			b=$$(wc -c < "$$p"); \
			tkb=$$(awk -v x="$$b" 'BEGIN {printf "%.1f", x/1024}'); \
			printf '%s: %s bytes (%.1f KiB) at %s\n' "$$tool" "$$b" "$$tkb" "$$p"; \
			if [ "$$bytes" -lt "$$b" ]; then echo "size: smallbox is smaller than $$tool"; else echo "size: smallbox is not smaller than $$tool"; fi; \
		fi; \
	done

check-all:
	$(MAKE) clean
	$(MAKE) all LIBC=glibc
	$(MAKE) test LIBC=glibc
	$(MAKE) size LIBC=glibc
	@if command -v musl-gcc >/dev/null 2>&1; then \
		echo "=== LIBC=musl (musl-gcc) ==="; \
		$(MAKE) clean; \
		$(MAKE) all LIBC=musl CC=musl-gcc; \
		$(MAKE) test LIBC=musl CC=musl-gcc; \
		$(MAKE) size LIBC=musl CC=musl-gcc; \
	else \
		echo "check-all: musl-gcc not available; skipping musl build (install musl-tools/musl-dev and re-run make deps)"; \
	fi

dist: all
	@set -eu; \
	rm -f $(SRC_TARBALL) $(STATIC_TARBALL); \
	stage=$$(mktemp -d); \
	trap 'rm -rf "$$stage"' 0 INT TERM; \
	mkdir -p "$$stage/smallbox-$(VERSION)"; \
	cp -R Makefile README.md LICENSE include modules docs tests .github "$$stage/smallbox-$(VERSION)/"; \
	tar -czf $(SRC_TARBALL) -C "$$stage" "smallbox-$(VERSION)"; \
	echo "created $(SRC_TARBALL)"; \
	if command -v musl-gcc >/dev/null 2>&1; then \
		rm -f smallbox; \
		$(MAKE) all LIBC=musl CC=musl-gcc; \
		mkdir -p "$$stage/pkg/bin"; \
		cp smallbox "$$stage/pkg/bin/smallbox"; \
		cp README.md LICENSE "$$stage/pkg/"; \
		tar -czf $(STATIC_TARBALL) -C "$$stage/pkg" .; \
		echo "created $(STATIC_TARBALL)"; \
		rm -f smallbox; \
		$(MAKE) all LIBC=glibc; \
	else \
		echo "dist: musl-gcc not available; skipping static musl tarball"; \
	fi

clean:
	rm -f smallbox
	rm -f *.o modules/*.o include/*.o
	rm -f $(SRC_TARBALL) $(STATIC_TARBALL)
