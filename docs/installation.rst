Installation
============

Prerequisites
-------------

A C17 compiler (``gcc`` or ``clang``), ``make``, and binutils. For static
musl builds, ``musl-gcc`` (``musl-tools`` on Debian/Ubuntu, ``musl-dev``
on Alpine, ``musl`` on Arch, ``musl-gcc`` on Fedora/RHEL/SUSE) is needed.

Install build dependencies with::

    make deps

``deps`` auto-detects ``apt-get``, ``dnf``, ``pacman``, ``apk``, or
``zypper`` and installs the toolchain, using ``sudo`` only when not
already root.

Building
--------

::

    make                    # dynamic glibc build (default, LIBC=glibc)
    make LIBC=musl CC=musl-gcc   # static musl build
    ./smallbox --version

Compiler flags are size-oriented: ``-std=c17 -Wall -Wextra -Werror
-pedantic -D_POSIX_C_SOURCE=200809L -Iinclude -Os -ffunction-sections
-fdata-sections -fno-unwind-tables -fno-asynchronous-unwind-tables
-fomit-frame-pointer`` and linker flags ``-Wl,--gc-sections -s`` (plus
``-static`` for musl).

Installing system-wide
----------------------

::

    sudo make install       # PREFIX=/usr/local, BINDIR=$(PREFIX)/bin

This installs ``smallbox`` to ``$(BINDIR)`` and creates relative symlinks
for every command and alias in ``$(PREFIX)/lib/smallbox/bin`` (each
pointing to ``../../../bin/smallbox``). It also adds that directory to the
real user's ``PATH`` by appending a marked block to ``~/.bashrc`` and
``~/.zshrc`` (``export PATH=...``) and to the Fish config
(``fish_add_path -g ...``). When run via ``sudo``, ``SUDO_USER`` is
resolved to the invoking user's home directory and config file ownership
is restored afterwards.

Installing per-user (no root)
-----------------------------

::

    make PREFIX="$HOME/.local" install

Symlinks land in ``$HOME/.local/lib/smallbox/bin`` and the shell config
block points ``PATH`` there. A staged install honoring ``DESTDIR`` (for
packagers) skips shell-config edits::

    make DESTDIR=/tmp/stage PREFIX=/usr/local install

Uninstalling
------------

::

    sudo make uninstall     # or: make PREFIX="$HOME/.local" uninstall

Removes the binary, the symlink directory, the now-empty
``$(PREFIX)/lib/smallbox`` directory, and the SmallBox block from the
shell configuration files.

Verifying the installation
--------------------------

::

    smallbox --version      # SmallBox 1.0.0 — Copyright (C) 2026 Breno Rodrigues Alves (GPLv3)
    ls --help               # via symlink
    make size               # binary size report
