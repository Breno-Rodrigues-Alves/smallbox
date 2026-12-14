# SmallBox

SmallBox is an ultra-minimalist Unix utility suite in strict C17: one small
stripped binary providing the everyday file, text, system, terminal, hash, and
Base64 commands, callable either as `smallbox <command> [args...]` or through
per-command names (`ls`, `cat`, `grep`, ...) via symlinks.

Copyright (C) 2026 Breno Rodrigues Alves. Licensed under the GNU General
Public License v3.0 or later (`GPL-3.0-or-later`). See `LICENSE`.

## Design philosophy

BusyBox and ToyBox proved that a single multicall binary beats hundreds of
separate executables. SmallBox follows the same idea with plain-English
primary names (`list`, `read`, `find`, `copy`, ...) and classic Unix aliases
(`ls`, `cat`, `grep`, `cp`, ...). The design goals:

- **One binary, no duplication.** All commands share helpers and one 8 KiB
  scratch buffer (`g_buf`). Dispatch is a binary search over a sorted table
  keyed by `basename(argv[0])`, or by the first argument when invoked as
  `smallbox <command>`.
- **Portable strict C17.** Built with `-std=c17 -pedantic
  -D_POSIX_C_SOURCE=200809L`; no GNU-only extensions. The same sources build
  against dynamic glibc (`LIBC=glibc`, default) or static musl
  (`LIBC=musl`), giving a zero-dependency static binary.
- **Small footprint.** Size-optimized (`-Os`, function/data sections,
  `--gc-sections`, stripped). The current stripped glibc binary is about
  114 KiB — far smaller than BusyBox (~2 MiB on this system) — while offering
  the full command set below. The aspirational < 45 KB target is not yet met
  for the complete feature set and is tracked in `docs/comparison.rst`.

## Quick start

```sh
make            # build ./smallbox (glibc)
make test       # run the test suite
make size       # report binary size and compare with ToyBox/BusyBox
```

Usage examples:

```sh
./smallbox --version
./smallbox list -la .
./smallbox range 3 | ./smallbox replace 2 9
printf 'hello' | ./smallbox hash -a sha256
printf 'hello' | ./smallbox encode
ln -s "$(pwd)/smallbox" ls        # or use `make install` for all names
./ls
```

`--version` / `-V` prints exactly:

```text
SmallBox 1.0.0 — Copyright (C) 2026 Breno Rodrigues Alves (GPLv3)
```

## Installation

System-wide (default `PREFIX=/usr/local`):

```sh
sudo make install
```

Per-user (no root required):

```sh
make PREFIX="$HOME/.local" install
```

`make install` installs `$(BINDIR)/smallbox`, creates relative symlinks for
every command and alias in `$(PREFIX)/lib/smallbox/bin` (pointing to
`../../../bin/smallbox`), and adds that directory to the real user's `PATH`
in `~/.bashrc` / `~/.zshrc` (`export PATH=...`) and Fish config
(`fish_add_path -g ...`), resolving `SUDO_USER` and restoring ownership when
run via `sudo`. `make uninstall` removes the binary, symlinks, and the shell
configuration block.

## Command mapping

| Area | Primary name | Classic alias(es) |
| --- | --- | --- |
| File & directory | `list` | `ls` |
|  | `copy` | `cp` |
|  | `move` | `mv` |
|  | `remove` | `rm` |
|  | `makedir` | `mkdir` |
|  | `link` | `ln` |
|  | `perm` | `chmod` |
|  | `owner` | `chown` |
|  | `touch` | `touch` |
| Text & stream | `read` | `cat` |
|  | `top` | `head` |
|  | `bottom` | `tail` |
|  | `count` | `wc` |
|  | `find` | `grep` |
|  | `cut` | `cut` |
|  | `replace` | `tr` |
|  | `sort` | `sort` |
|  | `unique` | `uniq` |
| System & process | `procs` | `ps` |
|  | `stop` | `kill` |
|  | `sysinfo` | `uname` |
|  | `uptime` | `uptime` |
|  | `disk` | `df` |
|  | `size` | `du` |
|  | `memory` | `free` |
|  | `env` | `env` |
|  | `user` | `id`, `whoami` |
| Terminal & utility | `clear` | `clear` |
|  | `print` | `echo`, `printf` |
|  | `repeat` | `yes` |
|  | `wait` | `sleep` |
|  | `range` | `seq` |
| Integrity & encoding | `hash` | `hash -a md5\|sha1\|sha256` |
|  | `encode` | `base64` |

Full option details are in `docs/commands.rst`.

## glibc vs musl builds

```sh
make LIBC=glibc                     # dynamic glibc binary (default)
make LIBC=musl CC=musl-gcc          # static, zero-dependency binary
make check-all                      # test both (musl skipped if unavailable)
```

`make deps` auto-detects `apt-get`, `dnf`, `pacman`, `apk`, or `zypper` and
installs the compiler toolchain and musl tools.

## Testing and packaging

```sh
make test        # tests/run_tests.sh — all commands, aliases, pipelines, edge cases
make check-all   # clean build + test + size for glibc (and musl if available)
make dist        # smallbox-1.0.0-src.tar.gz (+ static musl tarball if musl-gcc exists)
make clean
```

The test harness uses explicit host utilities (`/bin/ln`, `/usr/bin/grep`,
`/usr/bin/md5sum`, ...) so SmallBox symlinks on `PATH` cannot shadow the
reference tools, and drops privileges to `nobody` when run as root.

## Documentation

- `docs/index.rst` — documentation index
- `docs/architecture.rst` — internal structure and dispatch
- `docs/commands.rst` — every command and its options
- `docs/installation.rst` — building, installing, uninstalling
- `docs/comparison.rst` — size comparison with ToyBox/BusyBox/coreutils
- `docs/libc_portability.rst` — glibc/musl portability notes
- `docs/testing.rst` — running and extending the tests
- `docs/contributing.rst` — contribution and style guidelines

## License

GPL-3.0-or-later. Copyright (C) 2026 Breno Rodrigues Alves. See `LICENSE`
for the full GNU General Public License version 3 text. Every source file
begins with the standard SPDX header:

```c
// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Breno Rodrigues Alves
```
