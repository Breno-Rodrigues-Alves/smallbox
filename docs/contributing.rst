Contributing
============

SmallBox is Copyright (C) 2026 Breno Rodrigues Alves and licensed under
GPL-3.0-or-later. Contributions are welcome under the same license.

Style rules
-----------

- Strict C17: the tree must build warning-free with
  ``-std=c17 -Wall -Wextra -Werror -pedantic -D_POSIX_C_SOURCE=200809L``.
  No GNU-only extensions; see ``libc_portability.rst``.
- Every ``.c``, ``.h``, ``.sh``, and the ``Makefile`` must begin with::

      // SPDX-License-Identifier: GPL-3.0-or-later
      // Copyright (C) 2026 Breno Rodrigues Alves

  (``#`` comments in the ``Makefile``.)
- Command handlers have the signature
  ``int cmd_name(int argc, char **argv)``, live in the module matching
  their area (``fs_ops.c``, ``text_ops.c``, ``sys_ops.c``, ``term_ops.c``,
  ``hash_ops.c``), and are declared in ``include/smallbox.h``.
- New command names/aliases must be inserted into the sorted dispatch
  table in ``modules/main.c`` (binary search depends on the ordering),
  added to ``COMMANDS`` in the ``Makefile``, and added to
  ``ALL_COMMANDS`` in ``tests/run_tests.sh``.
- Prefer the shared helpers (``sb_join``, ``sb_base``, ``sb_parse_ll``,
  ``g_buf``, ...) over per-command duplication; keeping the binary small
  is a project goal.
- Do not add comments unless they explain non-obvious behavior.

Testing your change
-------------------

::

    make clean && make all
    make test
    make size

All 563 test assertions must pass, and the build must be warning-free.
If you change behavior that the GNU/BusyBox equivalents define, match
their observable behavior (including exit statuses) unless there is a
documented reason not to.

Documentation
-------------

Update ``README.md`` and the relevant ``docs/*.rst`` file when adding
commands or options. ``docs/commands.rst`` is the canonical option list.
