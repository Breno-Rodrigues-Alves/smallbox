Testing
=======

Running the tests
-----------------

::

    make test
    # or directly:
    sh tests/run_tests.sh
    timeout 180 ./tests/run_tests.sh

``make check-all`` additionally performs clean glibc and (when available)
musl builds plus the size report.

What is covered
---------------

``tests/run_tests.sh`` is a POSIX ``sh`` harness (563 assertions) using a
temporary working directory. It covers:

- every primary command and alias, invoked both as ``smallbox <cmd>`` and
  through per-command symlinks;
- pipelines between SmallBox commands;
- edge cases: empty files, binary/NUL-byte data, lines longer than the
  8192-byte internal buffer, missing files, invalid options, stdin via
  ``-`` and via no operand;
- MD5/SHA-1/SHA-256 and Base64 against the host ``md5sum``/``sha1sum``/
  ``sha256sum`` reference tools;
- light fuzzing of ``perm`` (symbolic modes), ``replace`` (classes,
  ranges, complements, escapes), ``cut`` (fields/ranges/complements),
  ``sort`` (numeric/reverse/unique/key), ``unique`` (count/dup/unique),
  and ``top``/``bottom`` (edge counts);
- ``make install``/``uninstall`` into a temporary ``HOME``/``PREFIX``,
  including shell-config block insertion and removal.

Harness design
--------------

- Reference/host tools are invoked by absolute path (``/bin/ln``,
  ``/usr/bin/grep``, ``/usr/bin/cmp``, ``/usr/bin/stat``, ...) so SmallBox
  symlinks placed on ``PATH`` during install tests cannot shadow them.
- When run as root, the harness re-executes itself as user ``nobody`` so
  permission-sensitive tests (``chmod``, recursive removal) behave
  realistically; ``make test`` does the same.
- The harness exits non-zero and prints ``FAIL:`` lines with expected vs
  actual values when any assertion fails; on success it prints
  ``run_tests.sh: N passed, 0 failed``.

Extending the tests
-------------------

Add cases in the relevant section of ``tests/run_tests.sh`` using the
existing ``assert_eq``, ``assert_status``, ``assert_nonzero``, and
``assert_contains`` helpers. Keep the harness portable POSIX ``sh`` (no
bashisms such as herestrings) and reference host tools by absolute path.
