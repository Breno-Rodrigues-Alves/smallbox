Commands
========

SmallBox is invoked either as ``smallbox <command> [args...]`` or through a
per-command symlink with the same arguments. Primary names are plain
English; classic Unix aliases are preserved. Global options
``--version``/``-V`` and ``--help``/``-h`` work in both forms.

File and directory commands
---------------------------

``list`` (``ls``)
    List directory contents. Supports ``-a`` (all, including dotfiles),
    ``-A`` (almost all), ``-l`` (long format), ``-R`` (recursive), ``-r``
    (reverse), ``-t`` (sort by time), and ``-1`` (one entry per line).

``copy`` (``cp``)
    Copy files. Supports ``-r``/``-R`` (recursive), ``-f`` (force),
    ``-i`` (interactive), ``-n`` (no clobber), and ``-v`` (verbose).
    Multiple sources require a directory destination.

``move`` (``mv``)
    Move/rename files. Supports ``-f``, ``-i``, ``-n``, and ``-v``.

``remove`` (``rm``)
    Remove files. Supports ``-r``/``-R`` (recursive), ``-f``, ``-i``,
    and ``-v``.

``makedir`` (``mkdir``)
    Create directories. Supports ``-p``/``--parents`` (create parents),
    ``-m``/``--mode`` (set mode), and ``-v``.

``link`` (``ln``)
    Create hard links, or symbolic links with ``-s``. ``-f`` unlinks an
    existing destination first; ``-v`` is verbose.

``perm`` (``chmod``)
    Change permissions from octal modes or symbolic specs (``u+x``,
    ``a-w``, ...). Supports ``-R`` (recursive, applied bottom-up so
    restrictive modes cannot block traversal), ``-v``, and
    ``--reference=FILE``.

``owner`` (``chown``)
    Change owner/group (``user``, ``user:group``, ``:group``). Supports
    ``-R`` and ``-v``.

``touch``
    Update access/modification times, creating empty files as needed.
    Supports ``-a``, ``-m``, ``-c`` (no create), and ``-d`` date parsing.

Text and stream commands
------------------------

All text commands read from ``stdin`` when no file (or ``-``) is given and
handle empty inputs, binary data, and lines longer than the internal
8192-byte buffer.

``read`` (``cat``)
    Concatenate and print files. Supports ``-n`` (number lines), ``-b``
    (number non-empty lines), and ``-s`` (squeeze repeated blank lines).

``top`` (``head``)
    Print the first lines (default 10) or bytes (``-c``). Supports
    ``-n``/``-NUM`` and negative counts for "all but the last N".

``bottom`` (``tail``)
    Print the last lines (default 10) or bytes (``-c``). Supports
    ``-f`` (follow), ``-n``/``-NUM``, and ``-q``/``-v`` header control.

``count`` (``wc``)
    Print line, word, and byte counts. Supports ``-l``, ``-w``, ``-c``,
    ``-m``, and ``-L``.

``find`` (``grep``)
    Search lines with POSIX basic/extended regular expressions.
    Supports ``-i``, ``-v``, ``-c``, ``-l``, ``-n``, ``-H``, ``-h``,
    ``-E``, ``-F``, ``-w``, ``-x``, ``-o``, ``--color``, ``-r``/``--recursive``,
    ``-maxdepth N``/``--maxdepth N`` (limit recursion depth; 0 evaluates
    only the target path), and ``-perm MODE``/``--perm MODE`` (match file
    permission mode). ``-perm`` supports prefixes: ``-perm -MODE`` (all
    bits set), ``-perm /MODE`` or ``-perm +MODE`` (any bit set), and
    plain ``-perm MODE`` (exact match). Also supports ``-print`` (default
    action), ``-print0`` (null-separated output), ``-prune`` (do not
    descend into directories), ``-type f|d|l`` (file type filter),
    ``-xtype f|d|l`` (like -type but follows symlinks), ``-path PATTERN``/
    ``-wholename PATTERN`` (match full path against glob), ``-uid N``
    (match owner UID), ``-empty`` (empty files/dirs), ``-depth``
    (post-order traversal), ``-xdev`` (do not cross filesystems),
    ``-delete`` (remove matches, implies -depth), ``-printf FORMAT``
    (with %p %f %m %u %U %g %G and \\n/\\t escapes), negation with ``!``
    or ``-not``, and grouping with \\( ... \\) and ``-o``/``-or``.
    When used with filters and no pattern, works POSIX-style (e.g.
    ``find /tmp -maxdepth 0 -perm -002``) without requiring a pattern
    argument. Predicates may appear before or after paths on the command
    line (Debian bootclean.sh style: ``find /tmp -maxdepth 0 -perm -002``).

``cut``
    Cut fields (``-f`` with ``-d`` delimiter), byte ranges (``-b``), or
    character ranges (``-c``), with ``-s`` suppressing delimiter-free
    lines.

``replace`` (``tr``)
    Translate, squeeze, or delete characters. Supports ranges (``a-z``),
    classes (``[:upper:]`` etc.), ``-d``, ``-s``, and ``-c`` complement.

``sort``
    Sort lines lexicographically, numerically (``-n``), reversed
    (``-r``), or uniquely (``-u``).

``unique`` (``uniq``)
    Filter adjacent duplicate lines. Supports ``-c`` (count runs),
    ``-d``/``-D`` (print only duplicates), and ``-i`` (ignore case).

System and process commands
---------------------------

``procs`` (``ps``)
    List processes from ``/proc`` with PID, TTY, STAT, TIME, and COMMAND
    columns; ``aux``-style full listing scans all processes.

``stop`` (``kill``)
    Send signals by PID or name (``kill -9 PID``, ``kill -l`` lists
    signal names).

``sysinfo`` (``uname``)
    Print kernel/system info. Supports ``-a``, ``-s``, ``-n``, ``-r``,
    ``-v``, ``-m``, and ``-o``.

``uptime``
    Print system uptime, load average, and logged-in user count.

``disk`` (``df``)
    Report filesystem usage. Supports ``-h`` (human readable), ``-i``
    (inodes), and ``-T`` (type). Missing ``/proc`` entries are handled.

``size`` (``du``)
    Estimate directory usage. Supports ``-h``, ``-s`` (summary), ``-b``
    (apparent size, like GNU ``du -b``), ``-a`` (all files), ``-d`` depth,
    and ``-S``/``-L``/``-x``.

``memory`` (``free``)
    Report memory from ``/proc/meminfo``. Supports ``-h``, ``-b``,
    ``-k``/``-m``/``-g`` units, and ``-t`` totals.

``env``
    Print the environment, or run a command with modifications
    (``NAME=value`` assignments, ``-i`` empty environment, ``-u`` unset).

``user`` (``id``, ``whoami``)
    Print user/group identity. ``whoami`` prints the login name; ``id``
    supports ``-u``, ``-g``, ``-G``, and ``-n``.

Terminal and utility commands
-----------------------------

``clear``
    Clear the terminal screen *and* scrollback
    (``\033[H\033[2J\033[3J``).

``print`` (``echo``, ``printf``)
    ``echo`` prints arguments, supporting ``-n`` (no trailing newline)
    and backslash escape interpretation. ``printf`` implements the
    format/argument subset of POSIX ``printf``, including width/precision,
    ``*`` arguments, format reuse, and backslash escapes in the format
    string.

``repeat`` (``yes``)
    Repeatedly print a line (default ``y``) to standard output.

``wait`` (``sleep``)
    Pause for a duration (``5``, ``1.5``, ``2s``, ``1m``, ``1h``).

``range`` (``seq``)
    Print numbers from FIRST to LAST with an optional INCREMENT
    (``range [FIRST [INCREMENT]] LAST``), with ``-s`` separator and
    ``-w`` equal-width padding.

Integrity and encoding commands
-------------------------------

``hash``
    Compute MD5, SHA-1, or SHA-256 digests (RFC-compliant on empty,
    text, and binary inputs): ``hash -a sha256 FILE`` or
    ``hash --tag FILE``. Defaults to SHA-256; ``-`` or no file reads
    ``stdin``.

``encode`` (``base64``)
    Base64-encode input, or decode with ``-d``. Supports ``-w`` line
    wrapping (``-w 0`` for a single line).
