Libc Portability
================

SmallBox is written in strict C17 with ``_POSIX_C_SOURCE=200809L`` and no
GNU-only extensions, so the identical sources build against both supported
libcs:

glibc (default)
    Dynamic build: ``make LIBC=glibc`` (or plain ``make``). Produces a
    small stripped binary linked against the system glibc — suitable for
    normal distribution installs.

musl (static)
    Zero-dependency build: ``make LIBC=musl CC=musl-gcc``. The Makefile
    adds ``-static`` so the result runs on any Linux x86_64 system without
    a matching libc — suitable for release tarballs (``make dist``).

Portability rules followed in the code
--------------------------------------

- Only ISO C17 and POSIX.1-2008 APIs are used; feature-test macro
  ``_POSIX_C_SOURCE=200809L`` exposes them without ``_GNU_SOURCE``.
- No ``realpath(path, NULL)``, ``clearenv()``, ``getgrouplist()``, or
  other GNU/BSD extensions. For example, ``df`` builds absolute paths
  manually with ``getcwd``/``sb_join``, ``env`` unsets variables with a
  manual ``unsetenv`` loop, and ``user`` scans ``/etc/group`` instead of
  ``getgrouplist()``.
- Missing optional facilities degrade gracefully: ``ps``/``df``/``du``/
  ``free`` read ``/proc`` and report errors to ``stderr`` with a non-zero
  exit status when entries are absent.
- A fallback ``#define S_ISVTX 01000`` in ``smallbox.h`` covers libcs
  that do not expose the macro under strict POSIX mode.

Verifying both libcs
--------------------

::

    make check-all

runs a clean build, the full test suite, and the size report for glibc,
and repeats for musl when ``musl-gcc`` is available (otherwise it reports
that the musl build was skipped). CI (``.github/workflows/ci.yml``)
exercises both libcs on Ubuntu: it builds and tests glibc (with and
without AddressSanitizer/UBSanitizer) and musl, and produces the source
and static release tarballs via ``make dist``.
