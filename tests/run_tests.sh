#!/bin/sh
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 Breno Rodrigues Alves
# SmallBox test harness: covers every command and alias, pipelines, and
# edge cases (empty files, binary data, very long lines, stdin, errors).
# Host utilities that must not be shadowed by SmallBox aliases are invoked
# through explicit absolute paths (/bin/ln, /usr/bin/grep, ...).

set -u
umask 022

SCRIPT_DIR=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
ROOT=${SMALLBOX_ROOT:-$SCRIPT_DIR/..}
ROOT=$(CDPATH= cd -- "$ROOT" && pwd)

# Re-exec as an unprivileged user when started by root (e.g. in containers),
# when that is possible without touching the read-only checkout.
if [ "$(id -u)" -eq 0 ] && [ -z "${SMALLBOX_TEST_DROPPED:-}" ]; then
    if command -v su >/dev/null 2>&1 && id nobody >/dev/null 2>&1; then
        if su nobody -s /bin/sh -c 'test -x "$1/smallbox" && test -r "$1/tests/run_tests.sh"' sh "$ROOT" >/dev/null 2>&1; then
            exec su nobody -s /bin/sh -c 'SMALLBOX_ROOT="$1" HOME=/tmp SMALLBOX_TEST_DROPPED=1 TRI=1 sh "$1/tests/run_tests.sh"' sh "$ROOT"
        fi
        echo "run_tests.sh: cannot drop to user nobody; continuing as root" >&2
    fi
fi

# Explicit host utilities (never resolved through a SmallBox-shadowed PATH).
pick_host() {
    if [ -x "$2" ]; then
        printf '%s\n' "$2"
    else
        command -v "$1" 2>/dev/null || printf '%s\n' "$1"
    fi
}
HOST_LN=$(pick_host ln /bin/ln)
HOST_GREP=$(pick_host grep /usr/bin/grep)
HOST_CMP=$(pick_host cmp /usr/bin/cmp)
HOST_HEAD=$(pick_host head /usr/bin/head)
HOST_WC=$(pick_host wc /usr/bin/wc)
HOST_AWK=$(pick_host awk /usr/bin/awk)
HOST_STAT=$(pick_host stat /usr/bin/stat)
HOST_ID_CMD=$(pick_host id /usr/bin/id)
HOST_DD=$(pick_host dd /usr/bin/dd)
HOST_MD5SUM=$(pick_host md5sum /usr/bin/md5sum)
HOST_SHA1SUM=$(pick_host sha1sum /usr/bin/sha1sum)
HOST_SHA256SUM=$(pick_host sha256sum /usr/bin/sha256sum)
HOST_UNAME=$(pick_host uname /bin/uname)
HOST_MAKE=$(command -v make 2>/dev/null || printf 'make\n')
HOST_TOUCH=$(pick_host touch /usr/bin/touch)
HOST_SLEEP=$(pick_host sleep /bin/sleep)
[ -x "$HOST_SLEEP" ] || HOST_SLEEP=$(pick_host sleep /usr/bin/sleep)

SB="$ROOT/smallbox"
if [ ! -x "$SB" ]; then
    if [ -x "$HOST_MAKE" ] || command -v "$HOST_MAKE" >/dev/null 2>&1; then
        "$HOST_MAKE" -C "$ROOT" all >/dev/null || {
            echo "run_tests.sh: failed to build smallbox" >&2
            exit 1
        }
    else
        echo "run_tests.sh: $SB not found and make unavailable" >&2
        exit 1
    fi
fi

WORK=$(mktemp -d "${TMPDIR:-/tmp}/smallbox-tests.XXXXXX") || exit 1
trap 'rm -rf "$WORK"' 0 INT TERM HUP
cd "$WORK" || exit 1

ALIAS="$WORK/bin"
mkdir -p "$ALIAS"
ALL_COMMANDS="base64 bottom cat chmod chown clear copy count cp cut df disk du echo encode env find free grep hash head id kill link list ln ls makedir memory mkdir move mv owner perm print printf procs ps range read remove repeat replace rm seq size sleep sort stop sysinfo tail top touch tr uname uniq unique uptime user wait wc whoami yes"
for name in $ALL_COMMANDS; do
    "$HOST_LN" -s "$SB" "$ALIAS/$name" || exit 1
done

PASS=0
FAIL=0
pass() { PASS=$((PASS + 1)); }
fail() {
    FAIL=$((FAIL + 1))
    printf 'FAIL: %s\n' "$1" >&2
    if [ $# -ge 3 ]; then
        printf '  expected: [%s]\n  actual:   [%s]\n' "$2" "$3" >&2
    fi
}
assert_eq() {
    if [ "$2" = "$3" ]; then pass; else fail "$1" "$2" "$3"; fi
}
assert_contains() {
    case "$2" in
    *"$3"*) pass ;;
    *) fail "$1" "string containing: $3" "$2" ;;
    esac
}
assert_not_contains() {
    case "$2" in
    *"$3"*) fail "$1" "string not containing: $3" "$2" ;;
    *) pass ;;
    esac
}
assert_status() {
    if [ "$2" = "$3" ]; then pass; else fail "$1" "exit status $2" "exit status $3"; fi
}
assert_nonzero() {
    if [ "$2" -ne 0 ]; then pass; else fail "$1" "non-zero exit status" "exit status 0"; fi
}
# first_field OUTPUT -> first whitespace-separated field
first_field() {
    printf '%s\n' "$1" | "$HOST_AWK" '{print $1; exit}'
}

VERSION_TEXT="SmallBox 1.0.0 — Copyright (C) 2026 Breno Rodrigues Alves (GPLv3)"

# ---------------------------------------------------------------- version/help
out=$("$SB" --version); assert_status "--version" 0 $?
assert_eq "--version text" "$VERSION_TEXT" "$out"
out=$("$SB" -V); assert_eq "-V text" "$VERSION_TEXT" "$out"
out=$("$ALIAS/ls" --version); assert_status "symlink --version" 0 $?
assert_eq "symlink --version text" "$VERSION_TEXT" "$out"
out=$("$SB" ls --version); assert_eq "smallbox cmd --version" "$VERSION_TEXT" "$out"
out=$("$SB" yes --version); assert_eq "smallbox yes --version" "$VERSION_TEXT" "$out"
out=$("$SB" --help); assert_status "--help" 0 $?
assert_contains "--help usage" "$out" "Usage:"
assert_contains "--help lists commands" "$out" "list"
"$SB" >/dev/null 2>"$WORK/noargs.err"; st=$?
assert_nonzero "no arguments fails" "$st"
assert_contains "no arguments prints usage to stderr" "$(cat "$WORK/noargs.err")" "Usage:"
"$SB" frobnicate >/dev/null 2>"$WORK/unknown.err"; st=$?
assert_nonzero "unknown command fails" "$st"
for name in $ALL_COMMANDS; do
    if [ -x "$ALIAS/$name" ]; then pass; else fail "alias executable: $name"; fi
    out=$("$ALIAS/$name" --version)
    assert_eq "alias --version: $name" "$VERSION_TEXT" "$out"
done

# ---------------------------------------------------------------- fs_ops
mkdir -p fs
cd fs
"$SB" makedir d1; assert_status "makedir" 0 $?
"$SB" makedir -p d2/x/y; assert_status "makedir -p" 0 $?
[ -d d2/x/y ]; assert_status "makedir -p created nested" 0 $?
"$SB" makedir d1 >/dev/null 2>&1; st=$?; assert_nonzero "makedir existing fails" "$st"
"$SB" mkdir -p d1; assert_status "mkdir -p existing ok" 0 $?
"$SB" makedir -v d3 >/dev/null; assert_status "makedir -v" 0 $?
"$SB" makedir -m 750 d750; assert_status "makedir -m" 0 $?
assert_eq "makedir -m mode" "750" "$("$HOST_STAT" -c %a d750)"
"$SB" makedir >/dev/null 2>&1; st=$?; assert_nonzero "makedir no operand" "$st"

printf 'old\n' > touchme.txt
"$HOST_TOUCH" -d @1000000000 touchme.txt
"$SB" touch touchme.txt; assert_status "touch existing" 0 $?
newmtime=$("$HOST_STAT" -c %Y touchme.txt)
if [ "$newmtime" -gt 1000000000 ]; then pass; else fail "touch updates mtime" ">1000000000" "$newmtime"; fi
"$SB" touch brandnew.txt; assert_status "touch creates" 0 $?
[ -f brandnew.txt ]; assert_status "touch created file" 0 $?
"$SB" touch -c notcreated.txt; assert_status "touch -c" 0 $?
[ ! -e notcreated.txt ]; assert_status "touch -c does not create" 0 $?
"$HOST_TOUCH" -d @1000000000 touchme.txt
"$SB" touch -m touchme.txt
assert_eq "touch -m keeps atime" "1000000000" "$("$HOST_STAT" -c %X touchme.txt)"
if [ "$("$HOST_STAT" -c %Y touchme.txt)" -gt 1000000000 ]; then pass; else fail "touch -m updates mtime"; fi
"$SB" touch -d @1200000000 touchme.txt; assert_status "touch -d @epoch" 0 $?
assert_eq "touch -d sets mtime" "1200000000" "$("$HOST_STAT" -c %Y touchme.txt)"
"$SB" touch /nonexistent-dir-xyz/file >/dev/null 2>&1; st=$?; assert_nonzero "touch in missing dir fails" "$st"

mkdir -p listdir/sub
printf 'x\n' > listdir/b.txt
printf 'y\n' > listdir/a.txt
printf 'h\n' > listdir/.hidden
out=$("$SB" list listdir); assert_status "list" 0 $?
assert_eq "list sorted names" "a.txt
b.txt
sub" "$out"
out=$("$SB" ls -a listdir); assert_contains "ls -a shows dotfiles" "$out" ".hidden"
out=$("$SB" list -l listdir/a.txt)
assert_contains "list -l shows mode" "$out" "-"
assert_contains "list -l shows name" "$out" "a.txt"
out=$("$SB" list missing-dir 2>/dev/null); st=$?
assert_nonzero "list missing fails" "$st"
mkdir -p emptydir
out=$("$SB" list emptydir); assert_status "list empty dir" 0 $?
assert_eq "list empty dir output" "" "$out"
out=$("$SB" list a.txt_missing_test listdir 2>/dev/null)
assert_contains "list multiple operands header" "$out" "listdir:"
printf 'one\n' > src1.txt
printf 'two\n' > src2.txt
printf 'a\000b\001c\377d' > srcbin.bin
"$SB" copy src1.txt dst1.txt; assert_status "copy file" 0 $?
assert_eq "copy file contents" "one" "$(cat dst1.txt)"
"$SB" cp srcbin.bin dstbin.bin; assert_status "cp binary" 0 $?
"$HOST_CMP" -s srcbin.bin dstbin.bin; assert_status "cp binary identical" 0 $?
"$SB" copy -v src1.txt dst1v.txt >/dev/null; assert_status "copy -v" 0 $?
"$SB" copy missing.txt dst.txt >/dev/null 2>&1; st=$?; assert_nonzero "copy missing fails" "$st"
mkdir -p srcdir/inner
printf 'deep\n' > srcdir/inner/deep.txt
printf 'top\n' > srcdir/top.txt
"$SB" copy srcdir dstcopy >/dev/null 2>&1; st=$?; assert_nonzero "copy dir without -r fails" "$st"
"$SB" copy -r srcdir newcopy; assert_status "copy -r new dir" 0 $?
assert_eq "copy -r contents" "deep" "$(cat newcopy/inner/deep.txt)"
mkdir -p existingdest
"$SB" copy -R srcdir existingdest; assert_status "copy -R into existing dir" 0 $?
assert_eq "copy -R into dir contents" "top" "$(cat existingdest/srcdir/top.txt)"
"$SB" copy src1.txt src2.txt multi_into 2>/dev/null; st=$?
assert_nonzero "copy multiple to non-dir fails" "$st"
mkdir -p multidest
"$SB" copy src1.txt src2.txt multidest; assert_status "copy multiple to dir" 0 $?
[ -f multidest/src1.txt ] && [ -f multidest/src2.txt ]; assert_status "copy multiple created both" 0 $?

"$SB" move dst1.txt moved1.txt; assert_status "move file" 0 $?
[ ! -e dst1.txt ] && [ -f moved1.txt ]; assert_status "move renamed" 0 $?
"$SB" mv moved1.txt multidest; assert_status "mv into dir" 0 $?
[ -f multidest/moved1.txt ]; assert_status "mv into dir created" 0 $?
"$SB" move missing.txt somewhere >/dev/null 2>&1; st=$?; assert_nonzero "move missing fails" "$st"
"$SB" move srcdir moveddir; assert_status "move directory" 0 $?
[ -f moveddir/top.txt ]; assert_status "move directory contents" 0 $?
"$SB" move moveddir srcdir; assert_status "move directory back" 0 $?
if [ -d /dev/shm ] && [ -w /dev/shm ]; then
    printf 'xdev\n' > xdev_src.txt
    "$SB" move xdev_src.txt "/dev/shm/smallbox-xdev-$$-src.txt"; assert_status "move EXDEV fallback" 0 $?
    [ -f "/dev/shm/smallbox-xdev-$$-src.txt" ] && [ ! -e xdev_src.txt ]; assert_status "move EXDEV result" 0 $?
    "$SB" move "/dev/shm/smallbox-xdev-$$-src.txt" xdev_back.txt; assert_status "move EXDEV back" 0 $?
    rm -f xdev_back.txt
fi

"$SB" remove brandnew.txt; assert_status "remove file" 0 $?
[ ! -e brandnew.txt ]; assert_status "remove deleted" 0 $?
"$SB" rm srcdir >/dev/null 2>&1; st=$?; assert_nonzero "rm dir without -r fails" "$st"
[ -d srcdir ]; assert_status "rm dir without -r kept" 0 $?
"$SB" rm -r srcdir; assert_status "rm -r" 0 $?
[ ! -e srcdir ]; assert_status "rm -r deleted" 0 $?
"$SB" remove -f does-not-exist-xyz; assert_status "remove -f missing ok" 0 $?
"$SB" remove does-not-exist-xyz >/dev/null 2>&1; st=$?; assert_nonzero "remove missing fails" "$st"
out=$("$SB" remove -v dst1v.txt); assert_status "remove -v" 0 $?
assert_contains "remove -v output" "$out" "dst1v.txt"
"$SB" remove >/dev/null 2>&1; st=$?; assert_nonzero "remove no operand" "$st"

printf 'linktarget\n' > orig.txt
"$SB" link orig.txt hard.txt; assert_status "link hard" 0 $?
assert_eq "link hard same inode" "$("$HOST_STAT" -c %i orig.txt)" "$("$HOST_STAT" -c %i hard.txt)"
"$SB" ln -s orig.txt soft.txt; assert_status "ln -s" 0 $?
assert_eq "ln -s target" "orig.txt" "$(readlink soft.txt)"
"$SB" ln -s orig.txt soft.txt >/dev/null 2>&1; st=$?; assert_nonzero "ln existing without -f fails" "$st"
"$SB" ln -s -f orig.txt soft.txt; assert_status "ln -s -f replaces" 0 $?
mkdir -p linkdir
"$SB" ln -s orig.txt linkdir; assert_status "ln into directory" 0 $?
[ -L linkdir/orig.txt ]; assert_status "ln into directory created" 0 $?
"$SB" ln missing-target-xyz newlink-xyz >/dev/null 2>&1; st=$?
assert_nonzero "ln hard link to missing target fails" "$st"
[ ! -e newlink-xyz ]; assert_status "ln hard link missing created nothing" 0 $?
"$SB" ln -s missing-target-xyz newlink2 >/dev/null; assert_status "ln -s dangling ok" 0 $?
"$SB" link >/dev/null 2>&1; st=$?; assert_nonzero "link no operand" "$st"

printf 'permdata\n' > perm.txt
"$SB" perm 640 perm.txt; assert_status "perm octal" 0 $?
assert_eq "perm octal mode" "640" "$("$HOST_STAT" -c %a perm.txt)"
"$SB" chmod u+x perm.txt; assert_status "chmod symbolic u+x" 0 $?
assert_eq "chmod u+x mode" "740" "$("$HOST_STAT" -c %a perm.txt)"
"$SB" perm a=r perm.txt; assert_eq "chmod a=r mode" "444" "$("$HOST_STAT" -c %a perm.txt)"
"$SB" perm 644 perm.txt
mkdir -p permdir/sub
printf 'z\n' > permdir/sub/f.txt
"$SB" perm -R 700 permdir; assert_status "perm -R" 0 $?
assert_eq "perm -R nested mode" "700" "$("$HOST_STAT" -c %a permdir/sub/f.txt)"
"$SB" perm 644 missing-perm.txt >/dev/null 2>&1; st=$?; assert_nonzero "perm missing fails" "$st"
"$SB" perm notamode perm.txt >/dev/null 2>&1; st=$?; assert_nonzero "perm invalid mode fails" "$st"

CURUSER=$("$HOST_ID_CMD" -un)
CURGROUP=$("$HOST_ID_CMD" -gn)
printf 'owned\n' > owned.txt
"$SB" owner "$CURUSER:$CURGROUP" owned.txt; assert_status "owner user:group" 0 $?
"$SB" chown "$CURUSER:$CURGROUP" owned.txt; assert_status "chown alias" 0 $?
"$SB" owner "$(id -u):$(id -g)" owned.txt; assert_status "owner numeric ids" 0 $?
mkdir -p owndir
printf 'o\n' > owndir/f.txt
"$SB" owner -R "$CURUSER:$CURGROUP" owndir; assert_status "owner -R" 0 $?
"$SB" owner no-such-user-xyz-123 owned.txt >/dev/null 2>&1; st=$?; assert_nonzero "owner invalid user fails" "$st"
"$SB" owner "$CURUSER" missing-owned.txt >/dev/null 2>&1; st=$?; assert_nonzero "owner missing file fails" "$st"
cd "$WORK"

# ---------------------------------------------------------------- text_ops
mkdir -p text
cd text
printf 'alpha\nbeta\ngamma\nbeta\n' > lines.txt
printf '' > empty.txt
printf 'only-line-no-newline' > nonl.txt
printf 'a\000b\001c\377d' > binary.bin
long_line=$(printf 'x%.0s' $(seq 1 9000) 2>/dev/null || printf 'x%.0s' $(/usr/bin/seq 1 9000))
assert_eq "long line fixture length" "9000" "${#long_line}"
printf '%s\nzzzzz\n' "$long_line" > long.txt
printf 'one:two:three:four\n' > colon.txt
printf 'a\tb\tc\n' > tab.txt

out=$("$SB" read lines.txt); assert_status "read file" 0 $?
assert_eq "read file contents" "alpha
beta
gamma
beta" "$out"
out=$(printf 'from-stdin\n' | "$SB" cat); assert_eq "cat stdin" "from-stdin" "$out"
out=$("$SB" read - < lines.txt); assert_contains "read dash operand" "$out" "alpha"
out=$("$SB" read lines.txt lines.txt)
lines_out=$(printf '%s\n' "$out" | "$HOST_WC" -l | tr -d ' ')
assert_eq "read multiple files line count" "8" "$lines_out"
out=$("$SB" read -n lines.txt)
assert_contains "read -n numbering" "$out" "1"
assert_contains "read -n content" "$out" "alpha"
"$SB" read binary.bin > binary.out; assert_status "read binary" 0 $?
"$HOST_CMP" -s binary.bin binary.out; assert_status "read binary identical" 0 $?
"$SB" read empty.txt > empty.out; assert_status "read empty file" 0 $?
[ ! -s empty.out ]; assert_status "read empty output empty" 0 $?
"$SB" read long.txt > long.out; assert_status "read long line" 0 $?
"$HOST_CMP" -s long.txt long.out; assert_status "read long line identical" 0 $?
"$SB" read missing.txt >/dev/null 2>"missing.err"; st=$?
assert_nonzero "read missing fails" "$st"
[ -s missing.err ]; assert_status "read missing reports stderr" 0 $?

printf '1\n2\n3\n4\n5\n6\n7\n8\n9\n10\n11\n12\n' > twelve.txt
out=$("$SB" top twelve.txt)
assert_eq "top default 10 lines" "10" "$(printf '%s\n' "$out" | "$HOST_WC" -l | tr -d ' ')"
out=$("$SB" head -n 2 twelve.txt); assert_eq "head -n 2" "1
2" "$out"
out=$("$SB" top -3 twelve.txt); assert_eq "top -3 legacy" "1
2
3" "$out"
out=$("$SB" top -c 5 twelve.txt); assert_eq "top -c 5" "1
2
3" "$out"
out=$(printf 'a\nb\nc\n' | "$SB" top -n 2); assert_eq "top stdin" "a
b" "$out"
"$SB" top empty.txt > topempty.out; assert_status "top empty" 0 $?
[ ! -s topempty.out ]; assert_status "top empty output" 0 $?
out=$("$SB" top -n 1 nonl.txt); assert_eq "top no trailing newline" "only-line-no-newline" "$out"
out=$("$SB" top -n -1 twelve.txt)
assert_eq "top -n -1 all but last" "11" "$(printf '%s\n' "$out" | "$HOST_WC" -l | tr -d ' ')"
"$SB" top missing.txt >/dev/null 2>&1; st=$?; assert_nonzero "top missing fails" "$st"

out=$("$SB" bottom twelve.txt)
assert_eq "bottom default 10 lines" "10" "$(printf '%s\n' "$out" | "$HOST_WC" -l | tr -d ' ')"
out=$("$SB" tail -n 2 twelve.txt); assert_eq "tail -n 2" "11
12" "$out"
out=$("$SB" bottom -2 twelve.txt); assert_eq "bottom -2 legacy" "11
12" "$out"
out=$("$SB" bottom -c 3 twelve.txt); assert_eq "bottom -c 3" "12" "$(printf '%s' "$out" | tr -d '\n')"
out=$(printf 'a\nb\nc\n' | "$SB" bottom -n 1); assert_eq "bottom stdin" "c" "$out"
out=$("$SB" bottom -n +11 twelve.txt); assert_eq "bottom -n +11" "11
12" "$out"
out=$("$SB" bottom -n 0 twelve.txt); assert_eq "bottom -n 0" "" "$out"
"$SB" bottom nonl.txt > tailnonl.out
printf 'only-line-no-newline' > tailnonl.expected
"$HOST_CMP" -s tailnonl.expected tailnonl.out; assert_status "bottom no trailing newline identical" 0 $?
"$SB" bottom empty.txt > botempty.out; assert_status "bottom empty" 0 $?
"$SB" bottom missing.txt >/dev/null 2>&1; st=$?; assert_nonzero "bottom missing fails" "$st"
"$SB" top -n notanumber twelve.txt >/dev/null 2>&1; st=$?; assert_nonzero "top invalid count fails" "$st"

printf 'hello world\nfoo bar baz\n' > words.txt
out=$("$SB" count words.txt); assert_status "count" 0 $?
assert_eq "count default lines" "2" "$(first_field "$out")"
assert_eq "count -l" "2" "$(first_field "$("$SB" wc -l words.txt)")"
assert_eq "count -w" "5" "$(first_field "$("$SB" count -w words.txt)")"
assert_eq "count -c" "24" "$(first_field "$("$SB" count -c words.txt)")"
assert_eq "count -L" "11" "$(first_field "$("$SB" count -L words.txt)")"
out=$(printf 'a b\nc\n' | "$SB" count)
assert_eq "count stdin lines" "2" "$(first_field "$out")"
out=$("$SB" count empty.txt); assert_eq "count empty" "0" "$(first_field "$out")"
out=$("$SB" count -L long.txt); assert_eq "count -L long line" "9000" "$(first_field "$out")"
"$SB" count missing.txt >/dev/null 2>&1; st=$?; assert_nonzero "count missing fails" "$st"

out=$("$SB" find beta lines.txt); assert_status "find/grep match" 0 $?
assert_eq "grep output" "beta
beta" "$out"
out=$("$SB" grep -n beta lines.txt); assert_contains "grep -n" "$out" "2:beta"
out=$("$SB" grep -i ALPHA lines.txt); assert_eq "grep -i" "alpha" "$out"
out=$("$SB" grep -v beta lines.txt); assert_eq "grep -v" "alpha
gamma" "$out"
out=$("$SB" grep -c beta lines.txt); assert_eq "grep -c" "2" "$(first_field "$out")"
out=$("$SB" grep -l beta lines.txt); assert_eq "grep -l" "lines.txt" "$out"
out=$("$SB" grep -E 'b.ta' lines.txt); assert_contains "grep -E" "$out" "beta"
out=$("$SB" grep -F 'a.*' lines.txt); st=$?
assert_status "grep -F literal no match status" 1 "$st"
out=$(printf 'x\ny\nx\n' | "$SB" grep x); assert_eq "grep stdin" "x
x" "$out"
"$SB" grep zzz lines.txt >/dev/null 2>&1; st=$?
assert_status "grep no match exit 1" 1 "$st"
"$SB" grep beta missing.txt >/dev/null 2>&1; st=$?
assert_status "grep missing file exit 2" 2 "$st"
printf -- '-x\ny\n' > dashlines.txt
out=$("$SB" grep -e '-x' dashlines.txt); assert_eq "grep -e dash pattern" "-x" "$out"
"$SB" grep >/dev/null 2>&1; st=$?; assert_nonzero "grep no pattern fails" "$st"

out=$("$SB" cut -d: -f2 colon.txt); assert_eq "cut -f2" "two" "$out"
out=$("$SB" cut -d: -f2-3 colon.txt); assert_eq "cut -f2-3" "two:three" "$out"
out=$("$SB" cut -d: -f3- colon.txt); assert_eq "cut -f3-" "three:four" "$out"
out=$("$SB" cut -d: -f1,4 colon.txt); assert_eq "cut -f1,4" "one:four" "$out"
out=$("$SB" cut -c2-4 colon.txt); assert_eq "cut -c2-4" "ne:" "$out"
out=$("$SB" cut -b1-3 colon.txt); assert_eq "cut -b1-3" "one" "$out"
out=$("$SB" cut --complement -d: -f1 colon.txt); assert_eq "cut --complement" "two:three:four" "$out"
out=$(printf 'no-delims\n' | "$SB" cut -s -d: -f1); assert_eq "cut -s suppresses" "" "$out"
out=$(printf 'a\tb\tc\n' | "$SB" cut -f3); assert_eq "cut default tab delimiter" "c" "$out"
"$SB" cut -d: -f1 missing.txt >/dev/null 2>&1; st=$?; assert_nonzero "cut missing fails" "$st"
"$SB" cut colon.txt >/dev/null 2>&1; st=$?; assert_nonzero "cut without list fails" "$st"

out=$(printf 'abcabc\n' | "$SB" replace a X); assert_eq "replace/tr map" "XbcXbc" "$out"
out=$(printf 'abcabc\n' | "$SB" tr a-c X); assert_eq "tr range map" "XXXXXX" "$out"
out=$(printf 'abcabc\n' | "$SB" replace -d a); assert_eq "replace -d delete" "bcbc" "$out"
out=$(printf 'aaabbb\n' | "$SB" replace -s a); assert_eq "replace -s squeeze" "abbb" "$out"
out=$(printf 'HELLO\n' | "$SB" replace '[:upper:]' '[:lower:]'); assert_eq "tr character classes" "hello" "$out"
out=$(printf 'abca\n' | "$SB" replace -c a X); assert_eq "tr -c complement" "aXXaX" "$out"
out=$(printf 'a\tb\n' | "$SB" replace '\t' ' '); assert_eq "tr tab escape" "a b" "$out"
out=$(printf 'banana\n' | "$SB" replace a X)
assert_eq "replace stdin word" "bXnXnX" "$out"
printf 'banana\n' > banana.txt
out=$("$SB" replace a X banana.txt); assert_eq "replace file operand" "bXnXnX" "$out"
"$SB" replace a X binary.bin > trbin.out
printf 'X\000b\001c\377d' > trbin.expected
"$HOST_CMP" -s trbin.expected trbin.out; assert_status "replace binary identical transform" 0 $?
"$SB" replace a >/dev/null 2>&1; st=$?; assert_nonzero "replace missing set2 fails" "$st"

printf 'banana\napple\ncherry\napple\n' > unsorted.txt
out=$("$SB" sort unsorted.txt); assert_eq "sort" "apple
apple
banana
cherry" "$out"
out=$("$SB" sort -r unsorted.txt)
assert_eq "sort -r first" "cherry" "$(printf '%s\n' "$out" | "$HOST_HEAD" -n 1)"
out=$("$SB" sort -u unsorted.txt); assert_eq "sort -u" "apple
banana
cherry" "$out"
printf '10\n2\n-5\n33\n' > nums.txt
out=$("$SB" sort -n nums.txt); assert_eq "sort -n" "-5
2
10
33" "$out"
out=$(printf 'c\nb\na\n' | "$SB" sort); assert_eq "sort stdin" "a
b
c" "$out"
out=$("$SB" sort -f < /dev/null); assert_status "sort empty stdin" 0 $?
printf 'b\nA\na\nB\n' > case.txt
out=$("$SB" sort -f case.txt)
assert_contains "sort -f folds case" "$out" "A"
"$SB" sort missing.txt >/dev/null 2>&1; st=$?; assert_nonzero "sort missing fails" "$st"
out=$("$SB" sort long.txt); assert_status "sort long line" 0 $?
assert_eq "sort long line length preserved" "9000" "$(printf '%s\n' "$out" | "$HOST_HEAD" -n 1 | "$HOST_WC" -c | tr -d ' ' | awk '{print $1-1}')"
printf 'x:2\ny:10\nz:1\n' > key.txt
out=$("$SB" sort -t: -k2 -n key.txt)
assert_eq "sort -t -k numeric key" "z:1
x:2
y:10" "$out"

printf 'a\nb\nb\na\nb\n' > adj.txt
out=$("$SB" unique adj.txt); assert_eq "unique adjacent only" "a
b
a
b" "$out"
out=$("$SB" uniq -c adj.txt)
assert_eq "unique -c first count" "1" "$(first_field "$out")"
assert_contains "unique -c dup count" "$out" "2 b"
out=$("$SB" unique -d adj.txt); assert_eq "unique -d" "b" "$out"
out=$("$SB" unique -u adj.txt); assert_eq "unique -u" "a
a
b" "$out"
out=$(printf 'x\nx\ny\n' | "$SB" uniq); assert_eq "unique stdin" "x
y" "$out"
"$SB" unique adj.txt uniq.out; assert_status "unique output file" 0 $?
assert_eq "unique output file contents" "a
b
a
b" "$(cat uniq.out)"
"$SB" unique empty.txt > uniqempty.out; assert_status "unique empty" 0 $?
"$SB" unique missing.txt >/dev/null 2>&1; st=$?; assert_nonzero "unique missing fails" "$st"

# ---------------------------------------------------------------- mkdir --parents / --mode
mkdir -p mkdirtest
cd mkdirtest
"$SB" mkdir --parents a/b/c; assert_status "mkdir --parents" 0 $?
[ -d a/b/c ]; assert_status "mkdir --parents created nested" 0 $?
"$SB" mkdir --mode=750 d; assert_status "mkdir --mode" 0 $?
assert_eq "mkdir --mode mode" "750" "$("$HOST_STAT" -c %a d)"
"$SB" mkdir --parents --mode=700 e/f/g; assert_status "mkdir --parents --mode" 0 $?
[ -d e/f/g ]; assert_status "mkdir --parents --mode created nested" 0 $?
assert_eq "mkdir --parents --mode mode" "700" "$("$HOST_STAT" -c %a e/f/g)"
"$SB" makedir -p -m 755 h/i/j; assert_status "makedir -p -m short" 0 $?
assert_eq "makedir -p -m mode" "755" "$("$HOST_STAT" -c %a h/i/j)"
"$SB" mkdir --mode=invalid x 2>/dev/null; st=$?; assert_nonzero "mkdir --mode invalid fails" "$st"
cd "$WORK"

# ---------------------------------------------------------------- find --maxdepth / --perm
mkdir -p findtest/dir1/subdir1 findtest/dir2/subdir2
printf 'content1\n' > findtest/dir1/file1.txt
printf 'content2\n' > findtest/dir1/subdir1/file2.txt
printf 'content3\n' > findtest/dir2/file3.txt
printf 'content4\n' > findtest/dir2/subdir2/file4.txt
chmod 644 findtest/dir1/file1.txt findtest/dir2/file3.txt
chmod 600 findtest/dir1/subdir1/file2.txt findtest/dir2/subdir2/file4.txt
out=$("$SB" find -r 'content' findtest); assert_status "find -r all" 0 $?
assert_eq "find -r all count" "4" "$(printf '%s\n' "$out" | "$HOST_WC" -l | tr -d ' ')"
out=$("$SB" find -r --maxdepth 2 'content' findtest); assert_status "find --maxdepth 2" 0 $?
assert_eq "find --maxdepth 2 count" "2" "$(printf '%s\n' "$out" | "$HOST_WC" -l | tr -d ' ')"
assert_contains "find --maxdepth 2 file1" "$out" "file1.txt"
assert_contains "find --maxdepth 2 file3" "$out" "file3.txt"
assert_not_contains "find --maxdepth 2 no file2" "$out" "file2.txt"
out=$("$SB" find -r --perm 644 'content' findtest); assert_status "find --perm 644" 0 $?
assert_eq "find --perm 644 count" "2" "$(printf '%s\n' "$out" | "$HOST_WC" -l | tr -d ' ')"
assert_contains "find --perm 644 file1" "$out" "file1.txt"
assert_contains "find --perm 644 file3" "$out" "file3.txt"
out=$("$SB" find -r --perm=600 'content' findtest); assert_status "find --perm=600" 0 $?
assert_eq "find --perm=600 count" "2" "$(printf '%s\n' "$out" | "$HOST_WC" -l | tr -d ' ')"
assert_contains "find --perm=600 file2" "$out" "file2.txt"
assert_contains "find --perm=600 file4" "$out" "file4.txt"
out=$("$SB" find -r --maxdepth 2 --perm 600 'content' findtest); st=$?
assert_status "find --maxdepth 2 --perm 600 no match" 1 "$st"
out=$("$SB" find -r --maxdepth 2 --perm 644 'content' findtest); assert_status "find --maxdepth --perm combined" 0 $?
assert_eq "find --maxdepth --perm count" "2" "$(printf '%s\n' "$out" | "$HOST_WC" -l | tr -d ' ')"

# ---------------------------------------------------------------- find single-dash and perm prefixes
mkdir -p findtest2/dir1/subdir1 findtest2/dir2/subdir2
printf 'content1\n' > findtest2/dir1/file1.txt
printf 'content2\n' > findtest2/dir1/subdir1/file2.txt
printf 'content3\n' > findtest2/dir2/file3.txt
printf 'content4\n' > findtest2/dir2/subdir2/file4.txt
chmod 644 findtest2/dir1/file1.txt findtest2/dir2/file3.txt
chmod 600 findtest2/dir1/subdir1/file2.txt findtest2/dir2/subdir2/file4.txt
chmod 602 findtest2/dir2/file3.txt

# single-dash -maxdepth
out=$("$SB" find -r -maxdepth 0 findtest2/dir1); assert_status "find -maxdepth 0 (single dash)" 0 $?
assert_eq "find -maxdepth 0 output" "findtest2/dir1" "$out"
out=$("$SB" find -r -maxdepth 2 'content' findtest2); assert_status "find -maxdepth 2 with pattern" 0 $?
assert_eq "find -maxdepth 2 count" "2" "$(printf '%s\n' "$out" | "$HOST_WC" -l | tr -d ' ')"
assert_not_contains "find -maxdepth 2 no deep files" "$out" "file2.txt"

# single-dash -perm with prefixes
out=$("$SB" find -r -perm -002 findtest2); assert_status "find -perm -002 (all bits)" 0 $?
assert_eq "find -perm -002 count" "1" "$(printf '%s\n' "$out" | "$HOST_WC" -l | tr -d ' ')"
assert_contains "find -perm -002 file3" "$out" "file3.txt"
out=$("$SB" find -r -perm /002 findtest2); assert_status "find -perm /002 (any bit)" 0 $?
assert_eq "find -perm /002 count" "1" "$(printf '%s\n' "$out" | "$HOST_WC" -l | tr -d ' ')"
assert_contains "find -perm /002 file3" "$out" "file3.txt"
out=$("$SB" find -r -perm 602 findtest2); assert_status "find -perm 602 (exact)" 0 $?
assert_eq "find -perm 602 count" "1" "$(printf '%s\n' "$out" | "$HOST_WC" -l | tr -d ' ')"

# double-dash with prefixes
out=$("$SB" find -r --perm=-002 findtest2); assert_status "find --perm=-002" 0 $?
assert_eq "find --perm=-002 count" "1" "$(printf '%s\n' "$out" | "$HOST_WC" -l | tr -d ' ')"
out=$("$SB" find -r --perm=/002 findtest2); assert_status "find --perm=/002" 0 $?
assert_eq "find --perm=/002 count" "1" "$(printf '%s\n' "$out" | "$HOST_WC" -l | tr -d ' ')"

# POSIX style: no pattern required, -maxdepth 0 on /tmp
out=$("$SB" find -r -maxdepth 0 /tmp); assert_status "find POSIX -maxdepth 0 /tmp" 0 $?
assert_contains "find POSIX lists /tmp" "$out" "/tmp"

# Debian style: path BEFORE predicates (find /tmp -maxdepth 0 -perm -002)
out=$("$SB" find /tmp -maxdepth 0 -perm -002); assert_status "find path-before-predicates /tmp" 0 $?
assert_contains "find path-before-predicates lists /tmp" "$out" "/tmp"

# combined single-dash -maxdepth and -perm
out=$("$SB" find -r -maxdepth 1 -perm 644 findtest2); assert_status "find -maxdepth 1 -perm 644" 0 $?
[ -z "$out" ]; assert_status "find -maxdepth 1 -perm 644 empty" 0 $?

# ---------------------------------------------------------------- find -print / -print0 / -prune / -type / ! / -not
mkdir -p findtest3/dir1/subdir findtest3/dir2
printf 'file1\n' > findtest3/dir1/file1.txt
printf 'file2\n' > findtest3/dir1/file2.log
printf 'file3\n' > findtest3/dir2/file3.txt
ln -s dir1 findtest3/link_to_dir
chmod 644 findtest3/dir1/file1.txt findtest3/dir2/file3.txt
chmod 600 findtest3/dir1/file2.log

# -type f
out=$("$SB" find -r -type f findtest3); assert_status "find -type f" 0 $?
assert_eq "find -type f count" "3" "$(printf '%s\n' "$out" | "$HOST_WC" -l | tr -d ' ')"

# -type d
out=$("$SB" find -r -type d findtest3); assert_status "find -type d" 0 $?
assert_eq "find -type d count" "4" "$(printf '%s\n' "$out" | "$HOST_WC" -l | tr -d ' ')"

# -type l
out=$("$SB" find -r -type l findtest3); assert_status "find -type l" 0 $?
assert_eq "find -type l count" "1" "$(printf '%s\n' "$out" | "$HOST_WC" -l | tr -d ' ')"

# ! -type l (negation with !)
out=$("$SB" find -r '!' -type l findtest3); assert_status "find ! -type l" 0 $?
assert_eq "find ! -type l count" "7" "$(printf '%s\n' "$out" | "$HOST_WC" -l | tr -d ' ')"

# -not -type l (negation with -not)
out=$("$SB" find -r -not -type l findtest3); assert_status "find -not -type l" 0 $?
assert_eq "find -not -type l count" "7" "$(printf '%s\n' "$out" | "$HOST_WC" -l | tr -d ' ')"

# -print (default behavior)
out=$("$SB" find -r -type f -print findtest3); assert_status "find -type f -print" 0 $?
assert_eq "find -type f -print count" "3" "$(printf '%s\n' "$out" | "$HOST_WC" -l | tr -d ' ')"

# -print0 (null separator)
out=$("$SB" find -r -type f -print0 findtest3); assert_status "find -type f -print0" 0 $?
assert_contains "find -print0 has null sep" "$(printf '%s' "$out" | od -c | head -1)" "000"

# -prune (don't descend)
out=$("$SB" find -r -type d -prune findtest3); assert_status "find -type d -prune" 0 $?
assert_eq "find -type d -prune count" "1" "$(printf '%s\n' "$out" | "$HOST_WC" -l | tr -d ' ')"
assert_contains "find -type d -prune only root" "$out" "findtest3"

# -maxdepth 0 -print0 on /tmp (Debian bootclean.sh style)
out=$("$SB" find /tmp -maxdepth 0 -print0); assert_status "find /tmp -maxdepth 0 -print0" 0 $?
assert_contains "find /tmp -maxdepth 0 -print0 lists /tmp" "$out" "/tmp"

# ---------------------------------------------------------------- find -printf / -depth / -xdev / -empty / -delete
mkdir -p findtest4/dir1/subdir findtest4/dir2
printf 'file1\n' > findtest4/dir1/file1.txt
printf 'file2\n' > findtest4/dir1/file2.log
touch findtest4/dir1/empty.txt
mkdir findtest4/emptydir
chmod 644 findtest4/dir1/file1.txt findtest4/dir2 2>/dev/null || true

# -printf %p %f %m %u %U %g %G (shell interprets \n literally)
out=$("$SB" find -r -printf '%p %f %m %u %U %g %G\n' findtest4/dir1/file1.txt); assert_status "find -printf all specifiers" 0 $?
assert_contains "find -printf path" "$out" "file1.txt"
assert_contains "find -printf basename" "$out" "file1.txt"
assert_contains "find -printf mode" "$out" "0644"
assert_contains "find -printf uid" "$out" "$(id -u)"
assert_contains "find -printf gid num" "$out" "$(id -g)"

# -printf %f (basename) only
out=$("$SB" find -r -printf '%f\n' findtest4/dir1); assert_status "find -printf %f" 0 $?
assert_contains "find -printf %f file1" "$out" "file1.txt"
assert_contains "find -printf %f file2" "$out" "file2.log"
assert_contains "find -printf %f empty" "$out" "empty.txt"

# -printf with tab (shell interprets \t)
TAB_CHAR=$(printf '\t')
out=$("$SB" find -r -printf "%p${TAB_CHAR}%m\n" findtest4/dir1/file1.txt); assert_status "find -printf tab" 0 $?
assert_contains "find -printf tab sep" "$out" "$TAB_CHAR"

# -depth (post-order: contents before directory)
out=$("$SB" find -r -depth findtest4/dir1); assert_status "find -depth" 0 $?
# In depth-first, directory contents appear before the directory itself
assert_contains "find -depth shows subdir" "$out" "subdir"
assert_contains "find -depth shows dir1 last" "$out" "findtest4/dir1"
last_line=$(printf '%s\n' "$out" | "$HOST_AWK" 'END{print}')
[ "$last_line" = "findtest4/dir1" ]; assert_status "find -depth dir1 is last" 0 $?

# -empty (empty regular files and empty directories)
out=$("$SB" find -r -empty findtest4); assert_status "find -empty" 0 $?
assert_contains "find -empty file" "$out" "empty.txt"
assert_contains "find -empty dir" "$out" "emptydir"

# -delete (implies -depth): remove matching empty files/dirs
out=$("$SB" find -r -empty -delete findtest4/emptydir); assert_status "find -delete empty dir" 0 $?
[ ! -d findtest4/emptydir ]; assert_status "find -delete removed emptydir" 0 $?

# -delete with -type f (remove a specific file by path, no -name needed)
touch findtest4/dir1/deleteme.txt
out=$("$SB" find -r -type f findtest4/dir1/deleteme.txt -delete); assert_status "find -delete -type f" 0 $?
[ ! -f findtest4/dir1/deleteme.txt ]; assert_status "find -delete removed file" 0 $?

# Grouping with \( ... \), -o / -or, ! / -not
out=$("$SB" find -r '(' -type f -o -type d ')' findtest4/dir1); assert_status "find grouping parens" 0 $?
assert_eq "find grouping count" "5" "$(printf '%s\n' "$out" | "$HOST_WC" -l | tr -d ' ')"

# -or operator
out=$("$SB" find -r -type f -or -type d findtest4/dir1); assert_status "find -or operator" 0 $?
assert_eq "find -or count" "5" "$(printf '%s\n' "$out" | "$HOST_WC" -l | tr -d ' ')"

# ---------------------------------------------------------------- find -path / -wholename / -uid / -xtype
mkdir -p findtest5/dir1/subdir findtest5/dir2
printf 'file1\n' > findtest5/dir1/file1.txt
printf 'file2\n' > findtest5/dir1/file2.log
touch findtest5/dir1/empty.txt
ln -s dir1 findtest5/link_to_dir
chmod 644 findtest5/dir1/file1.txt findtest5/dir2 2>/dev/null || true

# -path PATTERN: match full path against glob
out=$("$SB" find -r -path '*/file1.txt' findtest5); assert_status "find -path" 0 $?
assert_contains "find -path matches" "$out" "file1.txt"
assert_not_contains "find -path no file2" "$out" "file2.log"

# -wholename PATTERN (alias for -path)
out=$("$SB" find -r -wholename '*/file2.log' findtest5); assert_status "find -wholename" 0 $?
assert_contains "find -wholename matches" "$out" "file2.log"

# -path with parentheses and -delete
out=$("$SB" find -r '(' -path '*/empty.txt' ')' -delete findtest5); assert_status "find -path -delete" 0 $?
[ ! -f findtest5/dir1/empty.txt ]; assert_status "find -path -delete removed" 0 $?

# -uid N: match files owned by current user
CUR_UID=$(id -u)
out=$("$SB" find -r -uid "$CUR_UID" findtest5); assert_status "find -uid" 0 $?
assert_contains "find -uid matches" "$out" "file1.txt"

# -uid with invalid arg
out=$("$SB" find -r -uid notanumber findtest5 2>&1); st=$?
assert_nonzero "find -uid invalid fails" "$st"

# -xtype f: follows symlinks, broken symlink is type l
ln -s nonexistent_target findtest5/broken_link 2>/dev/null || true
out=$("$SB" find -r -xtype f findtest5); assert_status "find -xtype f" 0 $?
assert_contains "find -xtype f regular files" "$out" "file1.txt"
assert_not_contains "find -xtype f no broken link" "$out" "broken_link"

# -xtype l: broken symlink is type l
out=$("$SB" find -r -xtype l findtest5); assert_status "find -xtype l" 0 $?
assert_contains "find -xtype l broken link" "$out" "broken_link"

# -xtype d: symlink to directory matches type d
out=$("$SB" find -r -xtype d findtest5); assert_status "find -xtype d" 0 $?
assert_contains "find -xtype d symlink to dir" "$out" "link_to_dir"

# Combined: -path and -uid and parentheses
out=$("$SB" find -r '(' -path '*/file1.txt' ')' -uid "$CUR_UID" findtest5); assert_status "find -path -uid combined" 0 $?
assert_contains "find -path -uid matches" "$out" "file1.txt"

cd "$WORK"

# ---------------------------------------------------------------- sys_ops
mkdir -p sys
cd sys
out=$("$SB" procs); assert_status "procs" 0 $?
assert_contains "procs header PID" "$out" "PID"
assert_contains "procs header CMD" "$out" "CMD"
case "$out" in
*$$*) pass ;;
*) fail "procs lists test shell process $$" "pid present" "$out" ;;
esac
out=$("$SB" ps -e); assert_contains "ps -e header" "$out" "PID"
out=$("$SB" procs -f); assert_contains "procs -f PPID" "$out" "PPID"
out=$("$SB" procs -o pid,cmd)
assert_contains "procs -o header" "$out" "PID"
"$SB" procs -p 1 >/dev/null; assert_status "procs -p 1" 0 $?
"$SB" procs -p 999999999 >/dev/null; assert_status "procs -p nonexistent still ok" 0 $?

"$SB" wait 30 & childpid=$!
"$SB" stop "$childpid"; assert_status "stop child" 0 $?
wait "$childpid" 2>/dev/null; st=$?
assert_nonzero "stopped child terminated" "$st"
[ ! -d "/proc/$childpid" ]; assert_status "stopped child gone" 0 $?
"$HOST_SLEEP" 30 & childpid=$!
"$ALIAS/kill" -9 "$childpid"; assert_status "kill -9 alias" 0 $?
wait "$childpid" 2>/dev/null
"$SB" stop -l > siglist.txt; assert_status "stop -l" 0 $?
assert_contains "stop -l lists TERM" "$(cat siglist.txt)" "TERM"
"$SB" stop -l 9 > signame.txt; assert_contains "stop -l 9 is KILL" "$(cat signame.txt)" "KILL"
"$SB" stop -NOSUCHSIG 123 >/dev/null 2>&1; st=$?; assert_nonzero "stop invalid signal fails" "$st"
"$SB" stop 999999999 >/dev/null 2>&1; st=$?; assert_nonzero "stop nonexistent pid fails" "$st"
"$SB" stop >/dev/null 2>&1; st=$?; assert_nonzero "stop no pid fails" "$st"

out=$("$SB" sysinfo); assert_status "sysinfo default" 0 $?
assert_contains "sysinfo kernel name" "$out" "$("$HOST_UNAME" -s)"
out=$("$SB" uname -m); assert_eq "uname -m" "$("$HOST_UNAME" -m)" "$out"
out=$("$SB" sysinfo -r); assert_eq "sysinfo -r" "$("$HOST_UNAME" -r)" "$out"
out=$("$SB" sysinfo -a); assert_contains "sysinfo -a nodename" "$out" "$("$HOST_UNAME" -n)"
"$SB" sysinfo -Z >/dev/null 2>&1; st=$?; assert_nonzero "sysinfo invalid option fails" "$st"

out=$("$SB" uptime); assert_status "uptime" 0 $?
assert_contains "uptime shows up" "$out" "up "
assert_contains "uptime load average" "$out" "load average:"
out=$("$SB" uptime -p); assert_contains "uptime -p" "$out" "up"
out=$("$SB" uptime -s); assert_contains "uptime -s date" "$out" "-"

out=$("$SB" disk .); assert_status "disk dot" 0 $?
assert_contains "disk header" "$out" "Filesystem"
out=$("$SB" df -h .); assert_contains "df -h percent" "$out" "%"
out=$("$SB" disk -i .); assert_contains "disk -i inodes header" "$out" "Inodes"
out=$("$SB" disk -T .); assert_contains "disk -T type header" "$out" "Type"
"$SB" disk /definitely/not/here-smallbox >/dev/null 2>&1; st=$?; assert_nonzero "disk missing path fails" "$st"

mkdir -p dudir/sub
printf 'x%.0s' $(seq 1 100) > dudir/big1.bin
printf 'y%.0s' $(seq 1 200) > dudir/sub/big2.bin
printf 'z\n' > dudir/small.txt
out=$("$SB" size -b dudir/small.txt); assert_status "size -b file" 0 $?
assert_eq "size -b file bytes" "2" "$(first_field "$out")"
out=$("$SB" size -s -b dudir/small.txt); assert_eq "size -s -b file" "2" "$(first_field "$out")"
out=$("$SB" size -s dudir); assert_status "size -s dir" 0 $?
expected_du=$(du -sb dudir 2>/dev/null | "$HOST_AWK" '{print $1}')
if [ -n "$expected_du" ]; then
    out=$("$SB" size -sb dudir)
    assert_eq "size -sb matches host du -sb" "$expected_du" "$(first_field "$out")"
else
    out=$("$SB" size -sb dudir)
    assert_nonzero "size -sb nonzero total" "0"
fi
out=$("$SB" du -h -s dudir/small.txt); assert_contains "du -h summary" "$out" "dudir/small.txt"
out=$("$SB" size -a dudir); assert_contains "size -a lists files" "$out" "big1.bin"
"$SB" size missing-du-path >/dev/null 2>&1; st=$?; assert_nonzero "size missing fails" "$st"

out=$("$SB" memory); assert_status "memory" 0 $?
assert_contains "memory Mem line" "$out" "Mem:"
assert_contains "memory Swap line" "$out" "Swap:"
memtotal_kb=$("$HOST_AWK" '/^MemTotal:/ {print $2}' /proc/meminfo)
memline=$(printf '%s\n' "$out" | "$HOST_GREP" '^Mem:')
total_field=$(printf '%s\n' "$memline" | "$HOST_AWK" '{print $2}')
assert_eq "memory total KiB matches /proc/meminfo" "$memtotal_kb" "$total_field"
out=$("$SB" free -m)
memline=$(printf '%s\n' "$out" | "$HOST_GREP" '^Mem:')
total_m=$(printf '%s\n' "$memline" | "$HOST_AWK" '{print $2}')
expected_m=$("$HOST_AWK" -v kb="$memtotal_kb" 'BEGIN {printf "%d", kb*1024/(1024*1024)}')
assert_eq "memory -m total" "$expected_m" "$total_m"
out=$("$SB" memory -h); assert_contains "memory -h human suffix" "$out" "i"
out=$("$SB" free -t); assert_contains "free -t total line" "$out" "Total:"
"$SB" memory --bogus-option >/dev/null 2>&1; st=$?; assert_nonzero "memory invalid option fails" "$st"

out=$("$SB" env); assert_status "env" 0 $?
assert_contains "env contains PATH" "$out" "PATH="
out=$(printf 'x\n' | "$SB" env SMALLBOX_TEST_VAR=hello123 "$SB" env)
assert_contains "env assignment then command" "$out" "SMALLBOX_TEST_VAR=hello123"
out=$("$SB" env ONLY_THIS_VAR=only-value)
assert_contains "env assignment no command prints env" "$out" "ONLY_THIS_VAR=only-value"
out=$("$SB" env -i "$ALIAS/print" cleared-ok)
assert_eq "env -i runs command" "cleared-ok" "$out"
out=$("$SB" env -u SMALLBOX_TEST_VAR "$SB" env)
assert_not_contains "env -u removes variable" "$out" "SMALLBOX_TEST_VAR="

out=$("$SB" whoami); assert_status "whoami" 0 $?
assert_eq "whoami matches id -un" "$("$HOST_ID_CMD" -un)" "$out"
out=$("$SB" id -u); assert_eq "id -u" "$("$HOST_ID_CMD" -u)" "$out"
out=$("$SB" user -un); assert_eq "user -un" "$("$HOST_ID_CMD" -un)" "$out"
out=$("$ALIAS/id" -gn); assert_eq "id -gn" "$("$HOST_ID_CMD" -gn)" "$out"
out=$("$SB" id); assert_contains "id default uid" "$out" "uid="
assert_contains "id default gid" "$out" "gid="
out=$("$SB" id "$CURUSER"); assert_contains "id operand" "$out" "uid="
out=$("$SB" id -G)
case "$out" in
*"$("$HOST_ID_CMD" -g)"*) pass ;;
*) fail "id -G contains primary gid" "$("$HOST_ID_CMD" -g)" "$out" ;;
esac
"$SB" id no-such-user-xyz-123 >/dev/null 2>&1; st=$?; assert_nonzero "id invalid user fails" "$st"
cd "$WORK"

# ---------------------------------------------------------------- term_ops
mkdir -p term
cd term
"$SB" clear > clear.out; assert_status "clear" 0 $?
printf '\033[H\033[2J\033[3J' > clear.expected
"$HOST_CMP" -s clear.expected clear.out; assert_status "clear exact escape sequence" 0 $?

out=$("$SB" print hello world); assert_status "print/echo" 0 $?
assert_eq "echo joins args" "hello world" "$out"
out=$("$ALIAS/echo" -n hi; printf 'X')
assert_eq "echo -n suppresses newline" "hiX" "$out"
out=$("$SB" print -e 'a\tb\nc')
assert_eq "echo -e escapes" "a	b
c" "$out"
out=$("$SB" print -- -n); assert_eq "echo -- stops options" "-n" "$out"
out=$("$ALIAS/printf" '%s-%d\n' abc 42); assert_eq "printf %s %d" "abc-42" "$out"
out=$("$ALIAS/printf" '%05d' 42); assert_eq "printf width zero pad" "00042" "$out"
out=$("$ALIAS/printf" '%.2f' 3.14159); assert_eq "printf float precision" "3.14" "$out"
out=$("$ALIAS/printf" '%s\n' one two three)
assert_eq "printf reuses format" "one
two
three" "$out"
out=$("$ALIAS/printf" '%c' A); assert_eq "printf %c" "A" "$out"
out=$("$ALIAS/printf" '%x' 255); assert_eq "printf %x" "ff" "$out"
out=$("$ALIAS/printf" 'no-args:%s-end' ); assert_eq "printf missing arg empty" "no-args:-end" "$out"
"$ALIAS/printf" '%d' notanumber >/dev/null 2>&1; st=$?
assert_nonzero "printf invalid number fails" "$st"
"$ALIAS/printf" >/dev/null 2>&1; st=$?; assert_nonzero "printf no format fails" "$st"

out=$("$ALIAS/yes" hello | "$HOST_HEAD" -n 3)
assert_eq "yes repeated lines" "hello
hello
hello" "$out"
out=$("$SB" repeat | "$HOST_HEAD" -n 1); assert_eq "repeat default y" "y" "$out"
out=$("$SB" repeat hello there | "$HOST_HEAD" -n 1); assert_eq "repeat joins args" "hello there" "$out"

before=$(date +%s)
"$SB" wait 1; assert_status "wait 1" 0 $?
after=$(date +%s)
if [ "$((after - before))" -ge 1 ]; then pass; else fail "wait 1 duration" ">=1s" "$((after - before))s"; fi
"$SB" sleep 0; assert_status "sleep 0 alias" 0 $?
"$SB" wait 0.01m; assert_status "wait suffix m parses and returns" 0 $?
"$SB" wait notanumber >/dev/null 2>&1; st=$?; assert_nonzero "wait invalid fails" "$st"
"$SB" wait -1 >/dev/null 2>&1; st=$?; assert_nonzero "wait negative fails" "$st"
"$SB" wait >/dev/null 2>&1; st=$?; assert_nonzero "wait no operand fails" "$st"

out=$("$SB" range 3); assert_eq "seq 3" "1
2
3" "$out"
out=$("$SB" seq 2 2 8); assert_eq "seq first inc last" "2
4
6
8" "$out"
out=$("$SB" range 5 1); assert_eq "seq descending default inc" "5
4
3
2
1" "$out"
out=$("$SB" seq 8 -2 2); assert_eq "seq negative increment" "8
6
4
2" "$out"
out=$("$SB" range -3 2); assert_eq "seq negative first" "-3
-2
-1
0
1
2" "$out"
out=$("$SB" seq -w 8 10); assert_eq "seq -w equal width" "08
09
10" "$out"
out=$("$SB" seq -s , 1 3); assert_eq "seq -s separator" "1,2,3" "$out"
out=$("$SB" seq -f 'x%02d' 1 3); assert_eq "seq -f format" "x01
x02
x03" "$out"
out=$("$SB" range 0 0.5 1.5); assert_eq "seq floats" "0.0
0.5
1.0
1.5" "$out"
"$SB" seq 1 0 5 >/dev/null 2>&1; st=$?; assert_nonzero "seq zero increment fails" "$st"
"$SB" seq >/dev/null 2>&1; st=$?; assert_nonzero "seq no operand fails" "$st"
"$SB" seq a b >/dev/null 2>&1; st=$?; assert_nonzero "seq invalid number fails" "$st"
cd "$WORK"

# ---------------------------------------------------------------- hash_ops
mkdir -p hash
cd hash
printf '' > empty.bin
printf 'abc' > abc.txt
printf 'hello' > hello.txt
printf 'hello\n' > hellonl.txt
printf 'The quick brown fox jumps over the lazy dog' > fox.txt

assert_eq "md5 empty" "d41d8cd98f00b204e9800998ecf8427e" "$(first_field "$("$SB" hash -a md5 empty.bin)")"
assert_eq "sha1 empty" "da39a3ee5e6b4b0d3255bfef95601890afd80709" "$(first_field "$("$SB" hash -a sha1 empty.bin)")"
assert_eq "sha256 empty" "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855" "$(first_field "$("$SB" hash empty.bin)")"
assert_eq "md5 abc" "900150983cd24fb0d6963f7d28e17f72" "$(first_field "$("$SB" hash -a md5 abc.txt)")"
assert_eq "sha1 abc" "a9993e364706816aba3e25717850c26c9cd0d89d" "$(first_field "$("$SB" hash -a sha1 abc.txt)")"
assert_eq "sha256 abc" "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad" "$(first_field "$("$SB" hash -a sha256 abc.txt)")"
assert_eq "sha256 hello stdin" "2cf24dba5fb0a30e26e83b2ac5b9e29e1b161e5c1fa7425e73043362938b9824" "$(first_field "$(printf 'hello' | "$SB" hash)")"
assert_eq "md5 hello stdin" "5d41402abc4b2a76b9719d911017c592" "$(first_field "$(printf 'hello' | "$SB" hash -a md5)")"
out=$("$SB" hash -a sha256 abc.txt hello.txt)
assert_eq "hash multiple files lines" "2" "$(printf '%s\n' "$out" | "$HOST_WC" -l | tr -d ' ')"
assert_contains "hash output filename" "$out" "abc.txt"
out=$("$SB" hash --tag -a md5 abc.txt)
assert_contains "hash --tag format" "$out" "MD5 (abc.txt) = 900150983cd24fb0d6963f7d28e17f72"
out=$("$SB" hash md5 abc.txt)
assert_eq "hash positional algorithm" "900150983cd24fb0d6963f7d28e17f72" "$(first_field "$out")"
"$SB" hash -a bogusalg abc.txt >/dev/null 2>&1; st=$?; assert_nonzero "hash invalid algorithm fails" "$st"
"$SB" hash missing-hash.txt >/dev/null 2>"hashmissing.err"; st=$?
assert_nonzero "hash missing file fails" "$st"
[ -s hashmissing.err ]; assert_status "hash missing reports stderr" 0 $?
"$SB" hash -a md5 abc.txt > md5.sums
out=$("$SB" hash -c md5.sums); assert_status "hash -c ok" 0 $?
assert_contains "hash -c OK" "$out" "OK"
printf 'tampered' > abc.txt
"$SB" hash -c md5.sums >/dev/null 2>&1; st=$?; assert_nonzero "hash -c detects mismatch" "$st"
printf 'abc' > abc.txt

# Binary and long inputs compared with the host tools when available.
: > allbytes.bin
i=0
while [ "$i" -lt 256 ]; do
    printf "\\$(printf '%03o' "$i")" >> allbytes.bin
    i=$((i + 1))
done
printf '%s\n' "$long_line" > "$WORK/hash/longline.txt"
cp "$WORK/hash/longline.txt" ./longline.txt 2>/dev/null || printf '%s\n' "$long_line" > longline.txt
if [ -x "$HOST_MD5SUM" ]; then
    assert_eq "md5 all-bytes binary" "$(first_field "$("$HOST_MD5SUM" allbytes.bin)")" "$(first_field "$("$SB" hash -a md5 allbytes.bin)")"
    assert_eq "md5 long line" "$(first_field "$("$HOST_MD5SUM" longline.txt)")" "$(first_field "$("$SB" hash -a md5 longline.txt)")"
fi
if [ -x "$HOST_SHA1SUM" ]; then
    assert_eq "sha1 all-bytes binary" "$(first_field "$("$HOST_SHA1SUM" allbytes.bin)")" "$(first_field "$("$SB" hash -a sha1 allbytes.bin)")"
fi
if [ -x "$HOST_SHA256SUM" ]; then
    assert_eq "sha256 all-bytes binary" "$(first_field "$("$HOST_SHA256SUM" allbytes.bin)")" "$(first_field "$("$SB" hash -a sha256 allbytes.bin)")"
    assert_eq "sha256 fox sentence" "$(first_field "$("$HOST_SHA256SUM" fox.txt)")" "$(first_field "$("$SB" hash fox.txt)")"
fi
if [ -r /dev/urandom ] && [ -x "$HOST_DD" ]; then
    "$HOST_DD" if=/dev/urandom of=random.bin bs=1024 count=20 >/dev/null 2>&1
    if [ -s random.bin ] && [ -x "$HOST_SHA256SUM" ]; then
        assert_eq "sha256 random binary" "$(first_field "$("$HOST_SHA256SUM" random.bin)")" "$(first_field "$("$SB" hash random.bin)")"
        "$SB" encode random.bin > random.b64; assert_status "encode random binary" 0 $?
        "$SB" encode -d random.b64 > random.roundtrip; assert_status "decode random binary" 0 $?
        "$HOST_CMP" -s random.bin random.roundtrip; assert_status "base64 binary roundtrip identical" 0 $?
    fi
fi

out=$("$SB" encode hello.txt); assert_eq "encode hello" "aGVsbG8=" "$out"
out=$("$ALIAS/base64" hello.txt); assert_eq "base64 alias" "aGVsbG8=" "$out"
"$SB" encode empty.bin > empty.b64; assert_status "encode empty" 0 $?
[ ! -s empty.b64 ]; assert_status "encode empty output empty" 0 $?
out=$(printf 'aGVsbG8=' | "$SB" encode -d); assert_eq "decode stdin" "hello" "$out"
out=$(printf 'hello' | "$SB" encode); assert_eq "encode stdin" "aGVsbG8=" "$out"
"$SB" encode allbytes.bin > allbytes.b64; assert_status "encode all bytes" 0 $?
"$SB" encode -d allbytes.b64 > allbytes.roundtrip; assert_status "decode all bytes" 0 $?
"$HOST_CMP" -s allbytes.bin allbytes.roundtrip; assert_status "all-bytes roundtrip identical" 0 $?
"$SB" encode -w 4 hello.txt > wrapped.b64
maxlen=$("$HOST_AWK" '{ if (length($0) > m) m = length($0) } END { print m+0 }' wrapped.b64)
assert_eq "encode -w 4 wrap width" "4" "$maxlen"
out=$(printf 'aGVs!@#bG8=' | "$SB" encode -d -i); assert_eq "decode -i ignores garbage" "hello" "$out"
printf '!!!not-base64!!!' | "$SB" encode -d >/dev/null 2>&1; st=$?
assert_nonzero "decode invalid input fails" "$st"
printf 'aGVsbG8' | "$SB" encode -d >/dev/null 2>&1; st=$?
assert_nonzero "decode truncated input fails" "$st"
"$SB" encode missing-b64.txt >/dev/null 2>&1; st=$?; assert_nonzero "encode missing fails" "$st"

# Expected host base64 for a known text when the host tool exists.
HOST_B64=$(pick_host base64 /usr/bin/base64)
if [ -x "$HOST_B64" ]; then
    assert_eq "encode matches host base64" "$("$HOST_B64" hello.txt)" "$("$SB" encode hello.txt)"
fi
cd "$WORK"

# ---------------------------------------------------------------- pipelines
mkdir -p pipes
cd pipes
printf 'c\nb\na\nb\n' > pipe.txt
out=$("$SB" read pipe.txt | "$SB" sort | "$SB" unique)
assert_eq "pipeline read|sort|unique" "a
b
c" "$out"
out=$("$SB" range 1 10 | "$SB" find 5)
assert_eq "pipeline range|find" "5" "$out"
out=$("$SB" range 1 100 | "$SB" count -l)
assert_eq "pipeline range|count" "100" "$(first_field "$out")"
out=$(printf 'banana\n' | "$SB" replace a o | "$SB" sort)
assert_eq "pipeline replace|sort" "bonono" "$out"
out=$("$SB" list "$WORK/text" | "$SB" find lines)
assert_contains "pipeline list|find" "$out" "lines.txt"
out=$(printf 'hello' | "$SB" encode | "$SB" encode -d | "$SB" hash -a sha256)
assert_eq "pipeline encode|decode|hash" "2cf24dba5fb0a30e26e83b2ac5b9e29e1b161e5c1fa7425e73043362938b9824" "$(first_field "$out")"
out=$(PATH="$ALIAS:$PATH" seq 3)
assert_eq "PATH-shadowed seq alias works" "1
2
3" "$out"
out=$(PATH="$ALIAS:$PATH" ls "$WORK/text" | "$HOST_HEAD" -n 1 >/dev/null; PATH="$ALIAS:$PATH" print via-path)
assert_eq "PATH-shadowed print alias works" "via-path" "$out"
out=$("$SB" range 3 | "$SB" replace '2' '9')
assert_eq "pipeline range|replace" "1
9
3" "$out"
cd "$WORK"

# ---------------------------------------------------------------- errors
mkdir -p errors
cd errors
for spec in \
    "list missing_path_xyz" \
    "read missing.txt" \
    "top missing.txt" \
    "bottom missing.txt" \
    "count missing.txt" \
    "sort missing.txt" \
    "unique missing.txt" \
    "hash missing.txt" \
    "encode missing.txt" \
    "size missing.txt" \
    "disk /no/such/path/smallbox" \
    "copy missing.txt out.txt" \
    "move missing.txt out.txt" \
    "remove missing.txt" \
    "perm 644 missing.txt" \
    "touch /no/such/dir/file" \
    ; do
    # Intentional word splitting of the fixed table above.
    # shellcheck disable=SC2086
    "$SB" $spec >/dev/null 2>&1; st=$?
    assert_nonzero "error case: smallbox $spec" "$st"
done
"$SB" list --bogus-option >/dev/null 2>&1; st=$?; assert_nonzero "invalid option fails" "$st"
"$SB" grep '[' lines_missing_xyz 2>/dev/null >/dev/null; st=$?; assert_nonzero "grep bad pattern/missing fails" "$st"
printf 'x\n' | "$SB" find '[' >/dev/null 2>&1; st=$?; assert_nonzero "grep invalid regex fails" "$st"
cd "$WORK"

# ---------------------------------------------------------------- fuzzing (light)
mkdir -p fuzz
cd fuzz
printf 'a\nb\nc\na\nb\na\n' > fuzz_adj.txt
printf '1:2:3:4:5\n' > fuzz_colon.txt
printf 'x\ty\tz\n' > fuzz_tab.txt

# chmod symbolic modes: valid, invalid, edge cases
"$SB" perm u+x fuzz_adj.txt >/dev/null 2>&1; assert_status "fuzz perm u+x" 0 $?
"$SB" perm a-w fuzz_adj.txt >/dev/null 2>&1; assert_status "fuzz perm a-w" 0 $?
"$SB" perm ugo+rwx fuzz_adj.txt >/dev/null 2>&1; assert_status "fuzz perm ugo+rwx" 0 $?
"$SB" perm u+x,g-w,o=r fuzz_adj.txt >/dev/null 2>&1; assert_status "fuzz perm composite" 0 $?
"$SB" perm 'u+x' fuzz_adj.txt >/dev/null 2>&1; assert_status "fuzz perm quoted symbolic" 0 $?
"$SB" perm invalid!!! fuzz_adj.txt >/dev/null 2>&1; st=$?; assert_nonzero "fuzz perm invalid mode fails" "$st"
"$SB" perm '' fuzz_adj.txt >/dev/null 2>&1; st=$?; assert_nonzero "fuzz perm empty mode fails" "$st"

# tr / replace: classes, ranges, complements, escapes
out=$(printf 'AbC123\n' | "$SB" replace '[:upper:]' '[:lower:]'); assert_eq "fuzz tr upper->lower" "abc123" "$out"
out=$(printf 'AbC123\n' | "$SB" replace '[:lower:]' '[:upper:]'); assert_eq "fuzz tr lower->upper" "ABC123" "$out"
out=$(printf 'AbC123\n' | "$SB" replace '[:digit:]' '#'); assert_eq "fuzz tr digit->hash" "AbC###" "$out"
out=$(printf 'AbC123\n' | "$SB" replace -c '[:digit:]' '#'); assert_eq "fuzz tr complement digit" "###123#" "$out"
out=$(printf 'aaabbbccc\n' | "$SB" replace -s a); assert_eq "fuzz tr squeeze" "abbbccc" "$out"
out=$(printf 'aaabbbccc\n' | "$SB" replace -d a); assert_eq "fuzz tr delete" "bbbccc" "$out"
out=$(printf 'a\tb\tc\n' | "$SB" replace '\t' '|'); assert_eq "fuzz tr tab escape" "a|b|c" "$out"
out=$(printf 'hello\n' | "$SB" replace -c '[:alpha:]' '-'); assert_eq "fuzz tr complement alpha" "hello-" "$out"
out=$(printf '\n' | "$SB" replace a X); assert_eq "fuzz tr empty input" "" "$out"
"$SB" replace >/dev/null 2>&1; st=$?; assert_nonzero "fuzz tr no operands fails" "$st"
"$SB" replace a >/dev/null 2>&1; st=$?; assert_nonzero "fuzz tr missing set2 fails" "$st"

# cut: ranges, complements, delimiters
out=$(printf '1:2:3:4:5\n' | "$SB" cut -d: -f1,5); assert_eq "fuzz cut f1,5" "1:5" "$out"
out=$(printf '1:2:3:4:5\n' | "$SB" cut -d: -f2-4); assert_eq "fuzz cut f2-4" "2:3:4" "$out"
out=$(printf '1:2:3:4:5\n' | "$SB" cut -d: -f3-); assert_eq "fuzz cut f3-" "3:4:5" "$out"
out=$(printf '1:2:3:4:5\n' | "$SB" cut -d: --complement -f3); assert_eq "fuzz cut complement f3" "1:2:4:5" "$out"
out=$(printf '1:2:3:4:5\n' | "$SB" cut -d: -s -f9); assert_eq "fuzz cut suppress missing" "" "$out"
out=$(printf '12345\n' | "$SB" cut -c2-4); assert_eq "fuzz cut c2-4" "234" "$out"
out=$(printf '12345\n' | "$SB" cut -b1-3); assert_eq "fuzz cut b1-3" "123" "$out"
"$SB" cut >/dev/null 2>&1; st=$?; assert_nonzero "fuzz cut no list fails" "$st"

# sort: numeric, reverse, unique, key
printf 'banana\napple\ncherry\napple\n' > fuzz_sort.txt
out=$("$SB" sort -u fuzz_sort.txt); assert_eq "fuzz sort -u" "apple
banana
cherry" "$out"
out=$("$SB" sort -r fuzz_sort.txt); assert_contains "fuzz sort -r first" "$out" "cherry"
printf '10\n2\n-5\n33\n' > fuzz_nums.txt
out=$("$SB" sort -n fuzz_nums.txt); assert_eq "fuzz sort -n" "-5
2
10
33" "$out"
printf 'x:2\ny:10\nz:1\n' > fuzz_key.txt
out=$("$SB" sort -t: -k2 -n fuzz_key.txt); assert_eq "fuzz sort key numeric" "z:1
x:2
y:10" "$out"

# uniq: count, duplicates, unique, case
printf 'a\nb\nb\na\nb\n' > fuzz_uniq.txt
out=$("$SB" unique -c fuzz_uniq.txt); assert_eq "fuzz uniq -c" "      1 a
      2 b
      1 a
      1 b" "$out"
out=$("$SB" unique -d fuzz_uniq.txt); assert_eq "fuzz uniq -d" "b" "$out"
out=$("$SB" unique -u fuzz_uniq.txt); assert_eq "fuzz uniq -u" "a
a
b" "$out"
out=$("$SB" unique -i fuzz_uniq.txt); assert_status "fuzz uniq -i" 0 $?

# head/tail edge cases
printf '1\n2\n3\n' > fuzz_twelve.txt
out=$("$SB" top -n 0 fuzz_twelve.txt); assert_eq "fuzz top -n 0" "" "$out"
out=$("$SB" bottom -n 0 fuzz_twelve.txt); assert_eq "fuzz bottom -n 0" "" "$out"
out=$("$SB" top -n -1 fuzz_twelve.txt); assert_eq "fuzz top -n -1" "1
2" "$(printf '%s\n' "$out")"
out=$("$SB" bottom -n +2 fuzz_twelve.txt); assert_eq "fuzz bottom -n +2" "2
3" "$(printf '%s\n' "$out")"

cd "$WORK"

# ---------------------------------------------------------------- install/uninstall
if [ -x "$HOST_MAKE" ] || command -v "$HOST_MAKE" >/dev/null 2>&1; then
    INST_PREFIX="$WORK/prefix"
    INST_HOME="$WORK/home"
    mkdir -p "$INST_HOME"
    printf '# user bashrc\n' > "$INST_HOME/.bashrc"
    printf '# user zshrc\n' > "$INST_HOME/.zshrc"
    HOME="$INST_HOME" MAKEFLAGS= "$HOST_MAKE" -C "$ROOT" install PREFIX="$INST_PREFIX" >install.out 2>install.err
    st=$?
    assert_status "make install" 0 "$st"
    if [ "$st" -ne 0 ]; then
        cat install.err >&2
    else
        [ -x "$INST_PREFIX/bin/smallbox" ]; assert_status "installed binary exists" 0 $?
        assert_eq "installed ls symlink is relative" "../../../bin/smallbox" "$(readlink "$INST_PREFIX/lib/smallbox/bin/ls")"
        out=$("$INST_PREFIX/lib/smallbox/bin/print" installed-ok)
        assert_eq "installed alias runs" "installed-ok" "$out"
        out=$(HOME="$INST_HOME" "$INST_PREFIX/lib/smallbox/bin/print" second)
        assert_eq "installed alias runs with temp HOME" "second" "$out"
        if "$HOST_GREP" -qF "$INST_PREFIX/lib/smallbox/bin" "$INST_HOME/.bashrc"; then pass; else fail "install updates .bashrc PATH"; fi
        if "$HOST_GREP" -qF "$INST_PREFIX/lib/smallbox/bin" "$INST_HOME/.zshrc"; then pass; else fail "install updates .zshrc PATH"; fi
        if "$HOST_GREP" -qF "fish_add_path" "$INST_HOME/.config/fish/config.fish"; then pass; else fail "install updates fish config"; fi
        HOME="$INST_HOME" MAKEFLAGS= "$HOST_MAKE" -C "$ROOT" uninstall PREFIX="$INST_PREFIX" >uninstall.out 2>uninstall.err
        st=$?
        assert_status "make uninstall" 0 "$st"
        [ ! -e "$INST_PREFIX/bin/smallbox" ]; assert_status "uninstall removes binary" 0 $?
        [ ! -e "$INST_PREFIX/lib/smallbox/bin/ls" ]; assert_status "uninstall removes symlinks" 0 $?
        [ ! -d "$INST_PREFIX/lib/smallbox" ]; assert_status "uninstall removes empty lib dir" 0 $?
        if "$HOST_GREP" -qF "SmallBox" "$INST_HOME/.bashrc"; then fail "uninstall removes shell config block"; else pass; fi
        if "$HOST_GREP" -qF "user bashrc" "$INST_HOME/.bashrc"; then pass; else fail "uninstall preserves user bashrc content"; fi
    fi
fi

printf 'run_tests.sh: %d passed, %d failed\n' "$PASS" "$FAIL"
if [ "$FAIL" -ne 0 ]; then
    exit 1
fi
exit 0
