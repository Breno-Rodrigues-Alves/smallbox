Architecture
============

Overview
--------

SmallBox is a single multicall binary. Every command is a C function with
the signature ``int cmd_xxx(int argc, char **argv)`` declared in
``include/smallbox.h`` and implemented in one of five modules:

- ``modules/main.c`` — shared helpers, the sorted command table, binary-search
  dispatch, ``--version`` handling, and ``main()``.
- ``modules/fs_ops.c`` — ``list``, ``copy``, ``move``, ``remove``, ``makedir``,
  ``link``, ``perm``, ``owner``, ``touch``.
- ``modules/text_ops.c`` — ``read``, ``top``, ``bottom``, ``count``, ``find``,
  ``cut``, ``replace``, ``sort``, ``unique``.
- ``modules/sys_ops.c`` — ``procs``, ``stop``, ``sysinfo``, ``uptime``,
  ``disk``, ``size``, ``memory``, ``env``, ``user``.
- ``modules/term_ops.c`` — ``clear``, ``print`` (``echo``/``printf``),
  ``repeat``, ``wait``, ``range``.
- ``modules/hash_ops.c`` — internal MD5/SHA-1/SHA-256 implementations for
  ``hash`` and Base64 encode/decode for ``encode``.

Dispatch
--------

``main()`` resolves the command name as follows:

1. If ``argv[0]`` basename is not ``smallbox``, it is looked up directly
   (the per-command symlink case, e.g. ``ls``).
2. If invoked as ``smallbox``, the first argument is the command name and
   ``argv`` is shifted so each handler sees itself as ``argv[0]``.
3. ``--version``/``-V`` (globally, including via symlinks) prints
   ``SmallBox 1.0.0 — Copyright (C) 2026 Breno Rodrigues Alves (GPLv3)``
   and exits ``0``; ``--help``/``-h``/``help`` prints a usage summary.

Lookup is a binary search over a statically sorted table of 63 names
(34 primary commands plus aliases). The table must remain sorted; an
unknown command prints a diagnostic to ``stderr`` and exits with status
``127``. ``main()`` calls ``fflush(stdout)`` before returning.

Shared state and helpers
------------------------

- ``char g_buf[8192]`` is the single shared scratch buffer for line and
  chunk I/O. Handlers handle lines longer than the buffer by processing
  them in chunks without truncation.
- Helpers in ``main.c`` (declared in ``smallbox.h``) include ``sb_base``
  (basename), ``sb_join`` (path joining), ``sb_mkdir_p`` /
  ``sb_mkdir_parent`` (recursive directory creation), ``sb_mode_string`` /
  ``sb_time_string`` (``ls`` formatting), ``sb_read_line``,
  ``sb_open_input`` / ``sb_close_input`` (file-or-stdin handling),
  ``sb_human`` (human-readable sizes), ``sb_parse_ll`` (strict integer
  parsing), and ``sb_is_dir``.

Conventions
-----------

- Strict C17 with ``_POSIX_C_SOURCE=200809L``; no GNU-only extensions, so
  the same sources build on glibc and musl (see ``libc_portability.rst``).
- Exit status ``0`` on success, non-zero on error; diagnostics go to
  ``stderr`` prefixed with the invoked program name.
- Text commands read from ``stdin`` when no file (or ``-``) is given, and
  handle empty files, binary/NUL-byte data, and over-long lines.
- ``clear`` wipes both the visible screen and the scrollback buffer using
  ``\033[H\033[2J\033[3J``.
- Every ``.c``, ``.h``, ``.sh``, and the ``Makefile`` begin with the SPDX
  GPL header::

      // SPDX-License-Identifier: GPL-3.0-or-later
      // Copyright (C) 2026 Breno Rodrigues Alves
