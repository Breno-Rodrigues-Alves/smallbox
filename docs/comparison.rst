Comparison
==========

SmallBox follows the BusyBox/ToyBox philosophy: one multicall binary
instead of dozens of separate executables, with plain-English primary
command names and classic Unix aliases.

Size comparison
---------------

``make size`` reports the stripped SmallBox size and, when installed,
compares it with ToyBox and BusyBox on the same system. On the
development system (Ubuntu 24.04, GCC 13.3, stripped glibc build):

- SmallBox: ~114 KiB (117040 bytes) for the full 34-command/63-name set.
- BusyBox: ~2.0 MiB (2124608 bytes at ``/usr/bin/busybox``).
- ToyBox and GNU coreutils are each far larger still, since coreutils is
  many separate binaries.

SmallBox is therefore roughly 18x smaller than BusyBox while covering the
same everyday command surface. The project target of a strictly
< 45 KB stripped glibc binary (smaller than ToyBox) is **not yet met**:
reaching it with the current full feature set (MD5/SHA-1/SHA-256, full
``printf``, ``grep`` regex support, recursive ``cp``/``rm``/``chmod``,
``ps``/``df``/``du``/``free`` ...) would require removing functionality.
LTO and Clang ``-Oz`` builds were measured and do not materially help
(~114-118 KiB). ``make size`` reports the status honestly and does not
fail the build; closing the remaining gap is future work (more aggressive
helper sharing and per-command dead-code trimming).

Philosophy comparison
---------------------

- **BusyBox** maximizes features and applet count; the binary is large.
- **ToyBox** minimizes size and favors simple, auditable implementations;
  commands not needed for a system build are omitted.
- **GNU coreutils** maximizes per-command completeness (hundreds of
  options, i18n) at the cost of many binaries and a large total footprint.
- **SmallBox** sits between ToyBox and BusyBox: fewer, consolidated
  commands with plain-English names, common options implemented,
  POSIX-compatible behavior for scripting, and a single shared code base
  that builds against either glibc or static musl.
