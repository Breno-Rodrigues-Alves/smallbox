// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Breno Rodrigues Alves
#define _POSIX_C_SOURCE 200809L
#include "smallbox.h"

#include <ctype.h>
#include <dirent.h>
#include <errno.h>
#include <sys/stat.h>
#include <regex.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <pwd.h>
#include <grp.h>
#include <fnmatch.h>

typedef int (*stream_fn_t)(FILE *fp, const char *name, void *ctx);

static int for_each_input(int argc, char **argv, int first, const char *prog, stream_fn_t fn, void *ctx)
{
    int rc = 0;
    int i;
    if (first >= argc)
        return fn(stdin, "-", ctx);
    for (i = first; i < argc; i++) {
        FILE *fp = sb_open_input(argv[i], prog);
        int r;
        if (!fp) {
            rc = 1;
            continue;
        }
        r = fn(fp, argv[i], ctx);
        if (r != 0)
            rc = r;
        sb_close_input(fp);
        if (r == 2)
            break;
    }
    return rc;
}

static int read_all(FILE *fp, char **out, size_t *len_out)
{
    char *buf = NULL;
    size_t len = 0, cap = 0;
    size_t n;
    while ((n = fread(g_buf, 1, sizeof(g_buf), fp)) > 0) {
        if (len + n > cap) {
            size_t ncap = cap ? cap : 8192;
            char *nb;
            while (ncap < len + n)
                ncap *= 2;
            nb = (char *)realloc(buf, ncap);
            if (!nb) {
                free(buf);
                return -1;
            }
            buf = nb;
            cap = ncap;
        }
        memcpy(buf + len, g_buf, n);
        len += n;
    }
    if (ferror(fp)) {
        free(buf);
        return -1;
    }
    *out = buf;
    *len_out = len;
    return 0;
}

static int parse_count_value(const char *s, long long *out, int *plus)
{
    long long v;
    if (plus)
        *plus = 0;
    if (!s || !*s)
        return -1;
    if (s[0] == '+') {
        if (plus)
            *plus = 1;
        s++;
    }
    if (sb_parse_ll(s, &v) != 0)
        return -1;
    *out = v;
    return 0;
}

/* ---------- read (cat) ---------- */

struct read_ctx {
    int number_all;
    int number_blank;
    int show_ctrl;
    int show_tabs;
    int show_ends;
    unsigned long long lineno;
};

static void write_transformed(const unsigned char *p, size_t len, int newline_present, const struct read_ctx *c)
{
    size_t i;
    int show = c->show_ctrl || c->show_tabs || c->show_ends;
    if (!show) {
        if (len)
            fwrite(p, 1, len, stdout);
        if (newline_present)
            putchar('\n');
        return;
    }
    for (i = 0; i < len; i++) {
        unsigned char ch = p[i];
        if (ch == '\t' && c->show_tabs) {
            fputs("^I", stdout);
        } else if (c->show_ctrl && ch < 32) {
            putchar('^');
            putchar((int)ch + 64);
        } else if (c->show_ctrl && ch == 127) {
            fputs("^?", stdout);
        } else if (c->show_ctrl && ch >= 128) {
            unsigned char lo = (unsigned char)(ch - 128);
            fputs("M-", stdout);
            if (lo < 32) {
                putchar('^');
                putchar((int)lo + 64);
            } else if (lo == 127) {
                fputs("^?", stdout);
            } else {
                putchar(lo);
            }
        } else {
            putchar(ch);
        }
    }
    if (newline_present) {
        if (c->show_ends)
            putchar('$');
        putchar('\n');
    }
}

static int read_stream(FILE *fp, const char *name, void *vctx)
{
    struct read_ctx *c = (struct read_ctx *)vctx;
    char *line = NULL;
    size_t cap = 0;
    int len;
    int rc = 0;
    int plain = !c->number_all && !c->number_blank && !c->show_ctrl && !c->show_tabs && !c->show_ends;
    (void)name;
    if (plain) {
        size_t n;
        while ((n = fread(g_buf, 1, sizeof(g_buf), fp)) > 0) {
            if (fwrite(g_buf, 1, n, stdout) != n)
                rc = 1;
        }
        if (ferror(fp))
            rc = 1;
        return rc;
    }
    while ((len = sb_read_line(fp, &line, &cap)) >= 0) {
        int has_nl = len > 0 && line[len - 1] == '\n';
        size_t body = has_nl ? (size_t)len - 1 : (size_t)len;
        int blank = body == 0;
        if (c->number_all || (c->number_blank && !blank)) {
            c->lineno++;
            printf("%6llu\t", c->lineno);
        } else if (c->number_blank && blank) {
            fputs("      \t", stdout);
        }
        /* Correct M-^X ordering is handled in the helper for common cases. */
        write_transformed((const unsigned char *)line, body, has_nl, c);
    }
    if (ferror(fp))
        rc = 1;
    free(line);
    return rc;
}

int cmd_read(int argc, char **argv)
{
    struct read_ctx c;
    int i, first = 1;
    const char *prog = argc > 0 ? argv[0] : "cat";
    memset(&c, 0, sizeof(c));
    for (i = 1; i < argc; i++) {
        const char *a = argv[i];
        int j;
        if (a[0] != '-' || a[1] == '\0')
            break;
        if (strcmp(a, "--") == 0) {
            first = i + 1;
            break;
        }
        if (strcmp(a, "--help") == 0) {
            printf("Usage: %s [-n] [-b] [-v] [-e] [-t] [-A] [file...]\n", prog);
            return 0;
        }
        if (a[1] == '-') {
            if (strcmp(a, "--number") == 0)
                c.number_all = 1;
            else if (strcmp(a, "--number-nonblank") == 0)
                c.number_blank = 1;
            else if (strcmp(a, "--show-ends") == 0) {
                c.show_ctrl = 1;
                c.show_ends = 1;
            } else if (strcmp(a, "--show-tabs") == 0) {
                c.show_ctrl = 1;
                c.show_tabs = 1;
            } else if (strcmp(a, "--show-all") == 0) {
                c.show_ctrl = 1;
                c.show_tabs = 1;
                c.show_ends = 1;
            } else if (strcmp(a, "--show-nonprinting") == 0)
                c.show_ctrl = 1;
            else {
                fprintf(stderr, "%s: unrecognized option '%s'\n", prog, a);
                return 1;
            }
            first = i + 1;
            continue;
        }
        for (j = 1; a[j]; j++) {
            switch (a[j]) {
            case 'n': c.number_all = 1; break;
            case 'b': c.number_blank = 1; break;
            case 'v': c.show_ctrl = 1; break;
            case 'e': c.show_ctrl = 1; c.show_ends = 1; break;
            case 't': c.show_ctrl = 1; c.show_tabs = 1; break;
            case 'A': c.show_ctrl = 1; c.show_tabs = 1; c.show_ends = 1; break;
            case 's': case 'u': break;
            default:
                fprintf(stderr, "%s: invalid option -- '%c'\n", prog, a[j]);
                return 1;
            }
        }
        first = i + 1;
    }
    return for_each_input(argc, argv, first, prog, read_stream, &c) ? 1 : 0;
}

/* ---------- top (head) / bottom (tail) ---------- */

struct head_ctx {
    long long n;
    int use_bytes;
    const char *prog;
    int total;
    int index;
};

static int head_stream(FILE *fp, const char *name, void *vctx)
{
    struct head_ctx *c = (struct head_ctx *)vctx;
    int rc = 0;
    if (c->total > 1) {
        if (c->index > 0)
            putchar('\n');
        printf("==> %s <==\n", name);
    }
    c->index++;
    if (c->n < 0) {
        char *data = NULL;
        size_t len = 0, outlen = len;
        if (read_all(fp, &data, &len) != 0)
            return 1;
        if (c->use_bytes) {
            unsigned long long drop = (unsigned long long)(-c->n);
            outlen = len > drop ? len - (size_t)drop : 0;
            if (outlen)
                fwrite(data, 1, outlen, stdout);
        } else {
            unsigned long long drop = (unsigned long long)(-c->n);
            size_t cut = 0;
            if (len > 0 && drop > 0) {
                size_t end = len;
                size_t p;
                unsigned long long need = drop;
                if (data[end - 1] == '\n')
                    end--;
                p = end;
                while (need > 0 && p > 0) {
                    p--;
                    if (data[p] == '\n') {
                        need--;
                        if (need == 0) {
                            cut = p + 1;
                            break;
                        }
                    }
                }
                if (need > 0)
                    cut = 0;
            }
            if (cut > 0)
                fwrite(data, 1, cut, stdout);
        }
        free(data);
        return rc;
    }
    if (c->n == 0)
        return 0;
    if (c->use_bytes) {
        unsigned long long remaining = (unsigned long long)c->n;
        while (remaining > 0) {
            size_t want = remaining > sizeof(g_buf) ? sizeof(g_buf) : (size_t)remaining;
            size_t n = fread(g_buf, 1, want, fp);
            if (n == 0)
                break;
            fwrite(g_buf, 1, n, stdout);
            remaining -= n;
        }
        return ferror(fp) ? 1 : 0;
    }
    {
        char *line = NULL;
        size_t cap = 0;
        long long done = 0;
        int len;
        while (done < c->n && (len = sb_read_line(fp, &line, &cap)) >= 0) {
            fwrite(line, 1, (size_t)len, stdout);
            done++;
        }
        rc = ferror(fp) ? 1 : 0;
        free(line);
        return rc;
    }
}

static int parse_head_tail_options(int argc, char **argv, long long deflt, long long *n_out, int *use_bytes_out,
                                   int *plus_out, int *follow_out, const char *prog, int is_tail)
{
    long long n = deflt;
    int use_bytes = 0, plus = 0, follow = 0;
    int i;
    int first = 1;
    *n_out = deflt;
    *use_bytes_out = 0;
    if (plus_out)
        *plus_out = 0;
    if (follow_out)
        *follow_out = 0;
    for (i = 1; i < argc; i++) {
        const char *a = argv[i];
        long long v;
        int pl = 0;
        if (strcmp(a, "--") == 0) {
            first = i + 1;
            break;
        }
        if (strcmp(a, "--help") == 0) {
            printf("Usage: %s [options] [file...]\n", prog);
            return -2;
        }
        if (strncmp(a, "--lines=", 8) == 0) {
            if (parse_count_value(a + 8, &v, &pl) != 0)
                return -1;
            n = pl ? v : -v;
            if (is_tail && pl)
                n = v;
            if (!is_tail && pl)
                n = v;
            plus = pl;
            use_bytes = 0;
            first = i + 1;
            continue;
        }
        if (strncmp(a, "--bytes=", 8) == 0) {
            if (parse_count_value(a + 8, &v, &pl) != 0)
                return -1;
            n = pl ? v : -v;
            if (is_tail && !pl)
                n = v;
            if (!is_tail && !pl)
                n = v;
            plus = pl;
            use_bytes = 1;
            first = i + 1;
            continue;
        }
        if (strcmp(a, "--follow") == 0 || (is_tail && strcmp(a, "--retry") == 0)) {
            follow = 1;
            first = i + 1;
            continue;
        }
        if (a[0] == '-' && a[1] && a[1] != '-') {
            const char *p = a + 1;
            int consumed_next = 0;
            if (isdigit((unsigned char)*p)) {
                if (parse_count_value(p, &v, &pl) != 0)
                    return -1;
                /* Legacy head -NUM means the first NUM lines, tail -NUM the last NUM. */
                n = is_tail ? -v : v;
                use_bytes = 0;
                first = i + 1;
                continue;
            }
            while (*p) {
                char ch = *p++;
                if (ch == 'n' || ch == 'c') {
                    const char *valstr;
                    int is_bytes = (ch == 'c');
                    if (*p) {
                        valstr = p;
                        p += strlen(p);
                    } else if (i + 1 < argc) {
                        valstr = argv[++i];
                        consumed_next = 1;
                    } else {
                        fprintf(stderr, "%s: option requires an argument -- '%c'\n", prog, ch);
                        return -1;
                    }
                    if (parse_count_value(valstr, &v, &pl) != 0) {
                        fprintf(stderr, "%s: invalid number '%s'\n", prog, valstr);
                        return -1;
                    }
                    if (pl) {
                        n = v;
                        plus = 1;
                    } else if (is_tail) {
                        n = v;
                        plus = 0;
                    } else {
                        /* head: -n NUM is first NUM lines; bare NUM stored positive.
                           head --lines=-NUM style is handled by negative valstr. */
                        n = v;
                        plus = 0;
                    }
                    use_bytes = is_bytes;
                    break;
                } else if (ch == 'f' && is_tail) {
                    follow = 1;
                } else if (ch == 'F' && is_tail) {
                    follow = 1;
                } else if (ch == 'q' || ch == 'v' || ch == 'z') {
                    /* accepted, quiet/header options ignored for simplicity */
                    if (ch == 'q') {
                        /* suppress headers handled externally if needed */
                    }
                } else {
                    fprintf(stderr, "%s: invalid option -- '%c'\n", prog, ch);
                    return -1;
                }
            }
            (void)consumed_next;
            first = i + 1;
            continue;
        }
        break;
    }
    *n_out = n;
    *use_bytes_out = use_bytes;
    if (plus_out)
        *plus_out = plus;
    if (follow_out)
        *follow_out = follow;
    return first;
}

int cmd_top(int argc, char **argv)
{
    struct head_ctx c;
    long long n = 10;
    int use_bytes = 0;
    int first;
    const char *prog = argc > 0 ? argv[0] : "head";
    memset(&c, 0, sizeof(c));
    first = parse_head_tail_options(argc, argv, 10, &n, &use_bytes, NULL, NULL, prog, 0);
    if (first == -2)
        return 0;
    if (first < 0)
        return 1;
    c.n = n;
    c.use_bytes = use_bytes;
    c.prog = prog;
    c.total = argc - first > 0 ? argc - first : 1;
    c.index = 0;
    return for_each_input(argc, argv, first, prog, head_stream, &c) ? 1 : 0;
}

struct tail_ctx {
    long long n;
    int use_bytes;
    int plus;
    const char *prog;
    int total;
    int index;
};

static int tail_stream(FILE *fp, const char *name, void *vctx)
{
    struct tail_ctx *c = (struct tail_ctx *)vctx;
    char *data = NULL;
    size_t len = 0, start = 0;
    if (c->total > 1) {
        if (c->index > 0)
            putchar('\n');
        printf("==> %s <==\n", name);
    }
    c->index++;
    if (read_all(fp, &data, &len) != 0)
        return 1;
    if (len == 0 || (c->n == 0 && !c->plus)) {
        free(data);
        return 0;
    }
    if (c->use_bytes) {
        if (c->plus) {
            /* start at byte n (1-based) */
            start = c->n > 1 ? (size_t)(c->n - 1) : 0;
            if (start > len)
                start = len;
        } else {
            unsigned long long want = c->n < 0 ? (unsigned long long)(-c->n) : (unsigned long long)c->n;
            start = (unsigned long long)len > want ? len - (size_t)want : 0;
        }
    } else {
        if (c->plus) {
            long long skip = c->n - 1;
            size_t i = 0;
            if (skip <= 0)
                start = 0;
            else {
                while (skip > 0 && i < len) {
                    if (data[i] == '\n')
                        skip--;
                    i++;
                }
                start = i;
            }
        } else {
            unsigned long long want = c->n < 0 ? (unsigned long long)(-c->n) : (unsigned long long)c->n;
            if (want == 0) {
                start = len;
            } else {
                size_t p = len;
                size_t end = len;
                unsigned long long need = want;
                if (end > 0 && data[end - 1] == '\n')
                    end--;
                p = end;
                start = 0;
                while (need > 0 && p > 0) {
                    p--;
                    if (data[p] == '\n') {
                        need--;
                        if (need == 0) {
                            start = p + 1;
                            break;
                        }
                    }
                }
            }
        }
    }
    if (start < len)
        fwrite(data + start, 1, len - start, stdout);
    free(data);
    return 0;
}

int cmd_bottom(int argc, char **argv)
{
    struct tail_ctx c;
    long long n = 10;
    int use_bytes = 0, plus = 0, follow = 0;
    int first;
    const char *prog = argc > 0 ? argv[0] : "tail";
    memset(&c, 0, sizeof(c));
    first = parse_head_tail_options(argc, argv, 10, &n, &use_bytes, &plus, &follow, prog, 1);
    if (first == -2)
        return 0;
    if (first < 0)
        return 1;
    c.n = n;
    c.use_bytes = use_bytes;
    c.plus = plus;
    c.prog = prog;
    c.total = argc - first > 0 ? argc - first : 1;
    c.index = 0;
    {
        int rc = for_each_input(argc, argv, first, prog, tail_stream, &c);
        if (follow && rc == 0 && first < argc && strcmp(argv[first], "-") != 0) {
            struct stat st;
            const char *path = argv[first];
            off_t offset = 0;
            if (stat(path, &st) == 0)
                offset = st.st_size;
            fflush(stdout);
            for (;;) {
                struct timespec ts;
                FILE *fp;
                size_t nb;
                if (stat(path, &st) != 0) {
                    offset = 0;
                } else if (st.st_size < offset) {
                    offset = 0;
                }
                if (stat(path, &st) == 0 && st.st_size > offset) {
                    fp = fopen(path, "rb");
                    if (fp) {
                        if (fseeko(fp, offset, SEEK_SET) == 0) {
                            while ((nb = fread(g_buf, 1, sizeof(g_buf), fp)) > 0) {
                                fwrite(g_buf, 1, nb, stdout);
                                offset += (off_t)nb;
                            }
                            fflush(stdout);
                        }
                        fclose(fp);
                    }
                }
                ts.tv_sec = 0;
                ts.tv_nsec = 200000000L;
                nanosleep(&ts, NULL);
            }
        }
        return rc ? 1 : 0;
    }
}

/* ---------- count (wc) ---------- */

struct wc_counts {
    unsigned long long lines, words, chars, bytes, maxline;
};

struct wc_ctx {
    int show_lines, show_words, show_chars, show_bytes, show_max;
    int any;
    struct wc_counts total;
};

static void wc_print(const struct wc_counts *c, const char *name, const struct wc_ctx *ctx)
{
    int first = 1;
    if (ctx->show_lines) {
        printf("%8llu", c->lines);
        first = 0;
    }
    if (ctx->show_words) {
        printf("%8llu", c->words);
        first = 0;
    }
    if (ctx->show_chars) {
        printf("%8llu", c->chars);
        first = 0;
    }
    if (ctx->show_bytes) {
        printf("%8llu", c->bytes);
        first = 0;
    }
    if (ctx->show_max) {
        printf("%8llu", c->maxline);
        first = 0;
    }
    (void)first;
    if (name)
        printf(" %s", name);
    putchar('\n');
}

static int wc_stream(FILE *fp, const char *name, void *vctx)
{
    struct wc_ctx *ctx = (struct wc_ctx *)vctx;
    struct wc_counts c;
    size_t n, i;
    int in_word = 0;
    unsigned long long curline = 0;
    memset(&c, 0, sizeof(c));
    while ((n = fread(g_buf, 1, sizeof(g_buf), fp)) > 0) {
        for (i = 0; i < n; i++) {
            unsigned char ch = (unsigned char)g_buf[i];
            c.bytes++;
            if ((ch & 0xC0) != 0x80)
                c.chars++;
            if (ch == '\n') {
                c.lines++;
                if (curline > c.maxline)
                    c.maxline = curline;
                curline = 0;
            } else {
                curline++;
            }
            if (isspace(ch)) {
                in_word = 0;
            } else if (!in_word) {
                c.words++;
                in_word = 1;
            }
        }
    }
    if (curline > c.maxline)
        c.maxline = curline;
    /* stdin is printed without a name by wc */
    if (strcmp(name, "-") == 0)
        wc_print(&c, NULL, ctx);
    else
        wc_print(&c, name, ctx);
    ctx->total.lines += c.lines;
    ctx->total.words += c.words;
    ctx->total.chars += c.chars;
    ctx->total.bytes += c.bytes;
    if (c.maxline > ctx->total.maxline)
        ctx->total.maxline = c.maxline;
    ctx->any++;
    return ferror(fp) ? 1 : 0;
}

int cmd_count(int argc, char **argv)
{
    struct wc_ctx ctx;
    int i, first = 1, any_flag = 0;
    const char *prog = argc > 0 ? argv[0] : "wc";
    memset(&ctx, 0, sizeof(ctx));
    for (i = 1; i < argc; i++) {
        const char *a = argv[i];
        int j;
        if (a[0] != '-' || a[1] == '\0')
            break;
        if (strcmp(a, "--") == 0) {
            first = i + 1;
            break;
        }
        if (strcmp(a, "--help") == 0) {
            printf("Usage: %s [-l] [-w] [-c] [-m] [-L] [file...]\n", prog);
            return 0;
        }
        if (a[1] == '-') {
            if (strcmp(a, "--lines") == 0)
                ctx.show_lines = 1;
            else if (strcmp(a, "--words") == 0)
                ctx.show_words = 1;
            else if (strcmp(a, "--bytes") == 0)
                ctx.show_bytes = 1;
            else if (strcmp(a, "--chars") == 0)
                ctx.show_chars = 1;
            else if (strcmp(a, "--max-line-length") == 0)
                ctx.show_max = 1;
            else {
                fprintf(stderr, "%s: unrecognized option '%s'\n", prog, a);
                return 1;
            }
            any_flag = 1;
            first = i + 1;
            continue;
        }
        for (j = 1; a[j]; j++) {
            switch (a[j]) {
            case 'l': ctx.show_lines = 1; any_flag = 1; break;
            case 'w': ctx.show_words = 1; any_flag = 1; break;
            case 'c': ctx.show_bytes = 1; any_flag = 1; break;
            case 'm': ctx.show_chars = 1; any_flag = 1; break;
            case 'L': ctx.show_max = 1; any_flag = 1; break;
            default:
                fprintf(stderr, "%s: invalid option -- '%c'\n", prog, a[j]);
                return 1;
            }
        }
        first = i + 1;
    }
    if (!any_flag) {
        ctx.show_lines = 1;
        ctx.show_words = 1;
        ctx.show_bytes = 1;
    }
    {
        int rc = for_each_input(argc, argv, first, prog, wc_stream, &ctx);
        int inputs = argc - first > 0 ? argc - first : 1;
        if (inputs > 1 && ctx.any > 0)
            wc_print(&ctx.total, "total", &ctx);
        return rc ? 1 : 0;
    }
}

/* ---------- find (grep) ---------- */

struct grep_ctx {
    regex_t preg;
    int have_regex;
    const char *pattern;
    size_t patlen;
    int fixed;
    int ignore_case;
    int invert;
    int line_numbers;
    int count_only;
    int files_with;
    int quiet;
    int show_name;
    int no_filename_flag;
    int recursive;
    int maxdepth;
    mode_t perm_mode;
    int have_perm;
    int perm_any;   /* 0 = exact match, 1 = any bit set (/ or +), 2 = all bits set (-) */
    int list_mode;  /* 1 = list matching files (POSIX find style, no pattern required) */
    int print0;     /* 1 = separate results with \0 instead of \n */
    int do_print;   /* 1 = print matching paths (default true in list mode) */
    int prune;      /* 1 = do not descend into directories */
    int have_type;
    int type_want_dir;
    int type_want_reg;
    int type_want_link;
    int type_negated;
    int negate_next; /* 1 = next predicate is negated (! or -not) */
    int xdev;       /* 1 = do not cross filesystem boundaries */
    int depth_first;/* 1 = process directory contents before directory itself (-depth) */
    int has_action; /* 1 = an explicit action (-print/-print0/-printf/-delete) was given */
    dev_t root_dev; /* device of the starting path (for -xdev) */
    uid_t uid;      /* -uid N value */
    int have_uid;   /* 1 = -uid was specified */
    struct expr *root; /* expression tree root */
    int found;
    int had_error;
    const char *prog;
};

/* ---------- find expression evaluation ---------- */

enum expr_nodetype {
    EXPR_AND,        /* implicit AND between adjacent predicates */
    EXPR_OR,         /* -o / -or */
    EXPR_NOT,        /* ! / -not */
    EXPR_TEST_PERM,  /* -perm MODE */
    EXPR_TEST_TYPE,  /* -type f|d|l */
    EXPR_TEST_EMPTY, /* -empty */
    EXPR_TEST_MAXDEPTH, /* -maxdepth N */
    EXPR_TEST_PATH,  /* -path / -wholename PATTERN */
    EXPR_TEST_UID,   /* -uid N */
    EXPR_TEST_XTYPE, /* -xtype f|d|l */
    EXPR_ACTION_PRINT,   /* -print */
    EXPR_ACTION_PRINT0,  /* -print0 */
    EXPR_ACTION_PRINTF,  /* -printf FORMAT */
    EXPR_ACTION_DELETE,  /* -delete */
    EXPR_ACTION_PRUNE,   /* -prune */
};

struct expr {
    enum expr_nodetype type;
    mode_t perm_mode;
    int perm_any;
    char type_char;
    char xtype_char;
    int maxdepth;
    const char *path_pattern;
    uid_t uid;
    const char *printf_fmt;
    struct expr *left;
    struct expr *right;
    struct expr *child; /* for EXPR_NOT */
};

static struct expr *expr_new(enum expr_nodetype type)
{
    struct expr *e = (struct expr *)calloc(1, sizeof(struct expr));
    if (!e)
        return NULL;
    e->type = type;
    return e;
}

static void expr_free(struct expr *e)
{
    if (!e)
        return;
    expr_free(e->left);
    expr_free(e->right);
    expr_free(e->child);
    if (e->type == EXPR_ACTION_PRINTF && e->printf_fmt)
        free((void *)e->printf_fmt);
    free(e);
}

static struct expr *expr_and(struct expr *left, struct expr *right)
{
    struct expr *e = expr_new(EXPR_AND);
    if (!e)
        return NULL;
    e->left = left;
    e->right = right;
    return e;
}

static struct expr *expr_or(struct expr *left, struct expr *right)
{
    struct expr *e = expr_new(EXPR_OR);
    if (!e)
        return NULL;
    e->left = left;
    e->right = right;
    return e;
}

static struct expr *expr_not(struct expr *child)
{
    struct expr *e = expr_new(EXPR_NOT);
    if (!e)
        return NULL;
    e->child = child;
    return e;
}

static int grep_stream(FILE *fp, const char *name, void *vctx)
{
    struct grep_ctx *c = (struct grep_ctx *)vctx;
    char *line = NULL;
    size_t cap = 0;
    int len;
    unsigned long long lineno = 0;
    unsigned long long matches = 0;
    int printed_name = 0;
    const char *display = name;
    if (strcmp(name, "-") == 0)
        display = "(standard input)";
    while ((len = sb_read_line(fp, &line, &cap)) >= 0) {
        size_t body = (size_t)len;
        int matched;
        lineno++;
        if (body > 0 && line[body - 1] == '\n')
            body--;
        if (c->fixed) {
            size_t i;
            matched = 0;
            if (c->patlen == 0)
                matched = 1;
            else if (body >= c->patlen) {
                for (i = 0; i + c->patlen <= body; i++) {
                    size_t k;
                    int eq = 1;
                    for (k = 0; k < c->patlen; k++) {
                        unsigned char a = (unsigned char)line[i + k];
                        unsigned char b = (unsigned char)c->pattern[k];
                        if (c->ignore_case) {
                            a = (unsigned char)tolower(a);
                            b = (unsigned char)tolower(b);
                        }
                        if (a != b) {
                            eq = 0;
                            break;
                        }
                    }
                    if (eq) {
                        matched = 1;
                        break;
                    }
                }
            }
        } else {
            char *tmp = (char *)malloc(body + 1);
            int r;
            if (!tmp) {
                free(line);
                return 1;
            }
            memcpy(tmp, line, body);
            tmp[body] = '\0';
            r = regexec(&c->preg, tmp, 0, NULL, 0);
            free(tmp);
            matched = (r == 0);
        }
        if (c->invert)
            matched = !matched;
        if (matched) {
            matches++;
            c->found = 1;
            if (c->quiet) {
                free(line);
                return 2;
            }
            if (c->files_with) {
                if (!printed_name) {
                    printf("%s\n", display);
                    printed_name = 1;
                }
            } else if (!c->count_only) {
                if (c->show_name && !c->no_filename_flag)
                    printf("%s:", display);
                if (c->line_numbers)
                    printf("%llu:", lineno);
                fwrite(line, 1, (size_t)len, stdout);
            }
        }
    }
    if (ferror(fp))
        c->had_error = 1;
    free(line);
    if (c->count_only && !c->quiet && !c->files_with) {
        if (c->show_name && !c->no_filename_flag && strcmp(name, "-") != 0)
            printf("%s:", name);
        else if (c->show_name && !c->no_filename_flag && strcmp(name, "-") == 0)
            printf("%s:", display);
        printf("%llu\n", matches);
    }
    return 0;
}

static int grep_path_recursive(const char *path, struct grep_ctx *ctx, int depth,
                               dev_t root_dev);

static int type_matches(mode_t st_mode, struct grep_ctx *ctx)
{
    if (!ctx->have_type)
        return 1;
    int match = 0;
    if (ctx->type_want_dir && S_ISDIR(st_mode)) match = 1;
    if (ctx->type_want_reg && S_ISREG(st_mode)) match = 1;
    if (ctx->type_want_link && S_ISLNK(st_mode)) match = 1;
    if (ctx->type_negated)
        match = !match;
    return match;
}

/* xtype like type but follows symlinks: if path is a symlink, stat the target.
   If the link is broken, treat it as type 'l'. */
static int xtype_matches(const char *path, struct grep_ctx *ctx)
{
    if (!ctx->have_type)
        return 1;
    struct stat st;
    if (lstat(path, &st) != 0)
        return 0;
    int match = 0;
    if (S_ISLNK(st.st_mode)) {
        /* Follow symlink target */
        if (stat(path, &st) == 0) {
            if (ctx->type_want_dir && S_ISDIR(st.st_mode)) match = 1;
            if (ctx->type_want_reg && S_ISREG(st.st_mode)) match = 1;
            if (ctx->type_want_link && S_ISLNK(st.st_mode)) match = 1;
        } else {
            /* Broken symlink: consider type 'l' */
            if (ctx->type_want_link) match = 1;
        }
    } else {
        if (ctx->type_want_dir && S_ISDIR(st.st_mode)) match = 1;
        if (ctx->type_want_reg && S_ISREG(st.st_mode)) match = 1;
        if (ctx->type_want_link && S_ISLNK(st.st_mode)) match = 1;
    }
    if (ctx->type_negated)
        match = !match;
    return match;
}

/* Evaluate an expression tree for a given path. Returns 1 if true. */
static int eval_expr(const char *path, struct expr *e, struct grep_ctx *ctx)
{
    if (!e)
        return 1;
    /* Actions don't need a stat; they always succeed when reached. */
    if (e->type >= EXPR_ACTION_PRINT && e->type <= EXPR_ACTION_PRUNE)
        return 1;
    struct stat st;
    if (lstat(path, &st) != 0)
        return 0;
    switch (e->type) {
    case EXPR_AND:
        return eval_expr(path, e->left, ctx) && eval_expr(path, e->right, ctx);
    case EXPR_OR:
        return eval_expr(path, e->left, ctx) || eval_expr(path, e->right, ctx);
    case EXPR_NOT:
        return !eval_expr(path, e->child, ctx);
    case EXPR_TEST_PERM:
        if (e->perm_any == 0)          /* exact: (st_mode & 07777) == mode */
            return (st.st_mode & 07777) == e->perm_mode;
        if (e->perm_any == 1)          /* any bit: (st_mode & mode) != 0  (/ or +) */
            return (st.st_mode & e->perm_mode) != 0;
        /* perm_any == 2: all bits: (st_mode & mode) == mode  (-) */
        return (st.st_mode & e->perm_mode) == e->perm_mode;
    case EXPR_TEST_TYPE:
        return type_matches(st.st_mode, ctx);
    case EXPR_TEST_PATH:
        if (!ctx->have_type && !e->path_pattern)
            return 1;
        if (e->path_pattern)
            return fnmatch(e->path_pattern, path, 0) == 0;
        return 1;
    case EXPR_TEST_UID:
        return st.st_uid == e->uid;
    case EXPR_TEST_XTYPE:
        return xtype_matches(path, ctx);
    case EXPR_TEST_EMPTY:
        if (S_ISDIR(st.st_mode)) {
            DIR *d = opendir(path);
            if (!d)
                return 0;
            struct dirent *de;
            int empty = 1;
            while ((de = readdir(d)) != NULL) {
                if (strcmp(de->d_name, ".") == 0 || strcmp(de->d_name, "..") == 0)
                    continue;
                empty = 0;
                break;
            }
            closedir(d);
            return empty;
        }
        if (S_ISREG(st.st_mode))
            return st.st_size == 0;
        return 0;
    case EXPR_TEST_MAXDEPTH:
        /* maxdepth is handled during traversal, not per-node evaluation */
        return 1;
    case EXPR_ACTION_PRINT:
    case EXPR_ACTION_PRINT0:
    case EXPR_ACTION_PRINTF:
    case EXPR_ACTION_DELETE:
    case EXPR_ACTION_PRUNE:
        /* Actions always succeed when reached */
        return 1;
    default:
        return 0;
    }
}

static void print_path(const char *path, struct grep_ctx *ctx)
{
    printf("%s%s", path, ctx->print0 ? "\0" : "\n");
    ctx->found = 1;
}

/* Execute actions for a matching file/directory */
static void do_action(const char *path, struct stat *st, struct expr *e,
                      struct grep_ctx *ctx)
{
    if (!e)
        return;
    switch (e->type) {
    case EXPR_AND:
        do_action(path, st, e->left, ctx);
        do_action(path, st, e->right, ctx);
        break;
    case EXPR_OR:
        /* Only execute actions on the side that matched; but since we
           only call do_action when the whole expr is true, execute both. */
        do_action(path, st, e->left, ctx);
        do_action(path, st, e->right, ctx);
        break;
    case EXPR_NOT:
        do_action(path, st, e->child, ctx);
        break;
    case EXPR_ACTION_PRINT:
        print_path(path, ctx);
        break;
    case EXPR_ACTION_PRINT0:
        ctx->print0 = 1;
        print_path(path, ctx);
        break;
    case EXPR_ACTION_PRINTF: {
        const char *f = e->printf_fmt;
        while (*f) {
            if (*f == '\\' && (f[1] == 'n' || f[1] == 't')) {
                putchar(f[1] == 'n' ? '\n' : '\t');
                f += 2;
            } else if (*f == '%') {
                f++;
                switch (*f) {
                case 'p': fputs(path, stdout); break;
                case 'f': {
                    const char *base = sb_base(path);
                    fputs(base, stdout);
                    break;
                }
                case 'm': printf("%04o", (unsigned)(st->st_mode & 07777)); break;
                case 'u': {
                    struct passwd *pw = getpwuid(st->st_uid);
                    fputs(pw && pw->pw_name ? pw->pw_name : "", stdout);
                    break;
                }
                case 'U': printf("%llu", (unsigned long long)st->st_uid); break;
                case 'g': {
                    struct group *gr = getgrgid(st->st_gid);
                    fputs(gr && gr->gr_name ? gr->gr_name : "", stdout);
                    break;
                }
                case 'G': printf("%llu", (unsigned long long)st->st_gid); break;
                default: putchar(*f); break;
                }
                f++;
            } else {
                putchar(*f);
                f++;
            }
        }
        break;
    }
    case EXPR_ACTION_DELETE:
        if (S_ISDIR(st->st_mode)) {
            if (rmdir(path) != 0) {
                fprintf(stderr, "%s: cannot remove directory '%s': %s\n",
                        ctx->prog, path, strerror(errno));
                ctx->had_error = 1;
            } else {
                ctx->found = 1;
            }
        } else {
            if (unlink(path) != 0) {
                fprintf(stderr, "%s: cannot remove '%s': %s\n",
                        ctx->prog, path, strerror(errno));
                ctx->had_error = 1;
            } else {
                ctx->found = 1;
            }
        }
        break;
    case EXPR_ACTION_PRUNE:
        /* Prune is handled during traversal, not here */
        break;
    default:
        break;
    }
}

static int grep_path_recursive(const char *path, struct grep_ctx *ctx, int depth,
                               dev_t root_dev)
{
    struct stat st;
    if (lstat(path, &st) != 0) {
        fprintf(stderr, "%s: %s: %s\n", ctx->prog, path, strerror(errno));
        ctx->had_error = 1;
        return 1;
    }
    /* -xdev: do not cross filesystem boundaries */
    if (ctx->xdev && st.st_dev != root_dev)
        return 0;
    int is_dir = S_ISDIR(st.st_mode);
    int is_reg = S_ISREG(st.st_mode);
    int is_lnk = S_ISLNK(st.st_mode);
    /* Evaluate the expression for this path */
    int matched = eval_expr(path, ctx->root, ctx);
    if (is_dir) {
        /* In -depth mode, process children first */
        if (ctx->depth_first) {
            /* Decide whether to descend */
            int descend = 1;
            if (ctx->prune)
                descend = 0;
            if (ctx->maxdepth >= 0 && depth >= ctx->maxdepth)
                descend = 0;
            if (descend) {
                DIR *d = opendir(path);
                struct dirent *de;
                int rc = 0;
                if (!d) {
                    fprintf(stderr, "%s: %s: %s\n", ctx->prog, path, strerror(errno));
                    ctx->had_error = 1;
                    return 1;
                }
                while ((de = readdir(d)) != NULL) {
                    char *child;
                    if (strcmp(de->d_name, ".") == 0 || strcmp(de->d_name, "..") == 0)
                        continue;
                    if (ctx->maxdepth >= 0 && depth + 1 > ctx->maxdepth)
                        continue;
                    child = sb_join(path, de->d_name);
                    if (!child || grep_path_recursive(child, ctx, depth + 1, root_dev) != 0)
                        rc = 1;
                    free(child);
                    if (ctx->quiet && ctx->found)
                        break;
                }
                closedir(d);
                if (rc != 0 && !ctx->had_error)
                    ctx->had_error = 1;
            }
            /* Then process the directory itself (not in grep mode) */
            if (matched && ctx->do_print && !ctx->have_regex && (!ctx->list_mode || ctx->has_action))
                do_action(path, &st, ctx->root, ctx);
        } else {
            /* Default order: process directory first, then children */
            if (matched && ctx->do_print && !ctx->have_regex && (!ctx->list_mode || ctx->has_action))
                do_action(path, &st, ctx->root, ctx);
            /* Prune: do not descend into this directory */
            if (ctx->prune)
                return 0;
            /* Do not descend past maxdepth */
            if (ctx->maxdepth >= 0 && depth >= ctx->maxdepth)
                return 0;
            DIR *d = opendir(path);
            struct dirent *de;
            int rc = 0;
            if (!d) {
                fprintf(stderr, "%s: %s: %s\n", ctx->prog, path, strerror(errno));
                ctx->had_error = 1;
                return 1;
            }
            while ((de = readdir(d)) != NULL) {
                char *child;
                if (strcmp(de->d_name, ".") == 0 || strcmp(de->d_name, "..") == 0)
                    continue;
                if (ctx->maxdepth >= 0 && depth + 1 > ctx->maxdepth)
                    continue;
                child = sb_join(path, de->d_name);
                if (!child || grep_path_recursive(child, ctx, depth + 1, root_dev) != 0)
                    rc = 1;
                free(child);
                if (ctx->quiet && ctx->found)
                    break;
            }
            closedir(d);
            if (rc != 0 && !ctx->had_error)
                ctx->had_error = 1;
        }
        return 0;
    }
    if (is_reg || is_lnk) {
        if (ctx->have_regex) {
            /* Grep mode: apply find filters first, then search file contents */
            if (!matched)
                return 0;
            FILE *fp = fopen(path, "rb");
            int r;
            if (!fp) {
                fprintf(stderr, "%s: %s: %s\n", ctx->prog, path, strerror(errno));
                ctx->had_error = 1;
                return 1;
            }
            r = grep_stream(fp, path, ctx);
            fclose(fp);
            return r == 2 ? 1 : 0;
        }
        if (!matched)
            return 0;
        if (ctx->list_mode && !ctx->has_action) {
            print_path(path, ctx);
            return 0;
        }
        do_action(path, &st, ctx->root, ctx);
        return 0;
    }
    return 0;
}

/* ---------- find expression parser ---------- */

struct expr_parse_ctx {
    int argc;
    char **argv;
    int pos;
    struct grep_ctx *c;
};

/* Parse a primary: '(' expr ')' | test | action */
static struct expr *parse_primary(struct expr_parse_ctx *pc);

/* Parse NOT: ('!' | '-not') not_expr | primary */
static struct expr *parse_not(struct expr_parse_ctx *pc)
{
    struct expr_parse_ctx *p = pc;
    if (p->pos < p->argc) {
        const char *a = p->argv[p->pos];
        if (strcmp(a, "!") == 0 || strcmp(a, "-not") == 0) {
            p->pos++;
            struct expr *child = parse_not(pc);
            if (!child) {
                /* ! or -not with nothing after: treat as negation of next primary */
                child = parse_primary(pc);
            }
            return expr_not(child);
        }
    }
    return parse_primary(pc);
}

/* Parse AND: implicit AND between adjacent primary expressions */
static struct expr *parse_and(struct expr_parse_ctx *pc)
{
    struct expr_parse_ctx *p = pc;
    struct expr *left = parse_not(pc);
    if (!left)
        return NULL;
    while (p->pos < p->argc) {
        const char *a = p->argv[p->pos];
        /* Stop at OR, closing paren, or non-option */
        if (strcmp(a, ")") == 0 || strcmp(a, "-o") == 0 || strcmp(a, "-or") == 0)
            break;
        if (a[0] != '-' || a[1] == '\0')
            break;
        /* Check if this is a known predicate/action start */
        int is_pred = 0;
        if (strncmp(a, "-maxdepth", 9) == 0) is_pred = 1;
        else if (strncmp(a, "-perm", 5) == 0) is_pred = 1;
        else if (strcmp(a, "-print") == 0) is_pred = 1;
        else if (strcmp(a, "-print0") == 0) is_pred = 1;
        else if (strcmp(a, "-prune") == 0) is_pred = 1;
        else if (strncmp(a, "-type", 5) == 0) is_pred = 1;
        else if (strncmp(a, "-xtype", 6) == 0) is_pred = 1;
        else if (strncmp(a, "-path", 5) == 0) is_pred = 1;
        else if (strncmp(a, "-wholename", 10) == 0) is_pred = 1;
        else if (strncmp(a, "-uid", 4) == 0) is_pred = 1;
        else if (strcmp(a, "-not") == 0 || strcmp(a, "!") == 0) is_pred = 1;
        else if (strcmp(a, "(") == 0) is_pred = 1;
        else if (strncmp(a, "-empty", 6) == 0) is_pred = 1;
        else if (strcmp(a, "-delete") == 0) is_pred = 1;
        else if (strcmp(a, "-depth") == 0) is_pred = 1;
        else if (strcmp(a, "-xdev") == 0) is_pred = 1;
        else if (strncmp(a, "-printf", 7) == 0) is_pred = 1;
        else if (a[1] == '-') {
            if (strncmp(a, "--maxdepth", 10) == 0) is_pred = 1;
            else if (strncmp(a, "--perm", 5) == 0) is_pred = 1;
            else if (strcmp(a, "--print") == 0) is_pred = 1;
            else if (strcmp(a, "--print0") == 0) is_pred = 1;
            else if (strcmp(a, "--prune") == 0) is_pred = 1;
            else if (strncmp(a, "--type", 6) == 0) is_pred = 1;
            else if (strncmp(a, "--xtype", 7) == 0) is_pred = 1;
            else if (strncmp(a, "--path", 6) == 0) is_pred = 1;
            else if (strncmp(a, "--wholename", 11) == 0) is_pred = 1;
            else if (strncmp(a, "--uid", 5) == 0) is_pred = 1;
            else if (strcmp(a, "--not") == 0) is_pred = 1;
            else if (strncmp(a, "--empty", 7) == 0) is_pred = 1;
            else if (strcmp(a, "--delete") == 0) is_pred = 1;
            else if (strcmp(a, "--depth") == 0) is_pred = 1;
            else if (strcmp(a, "--xdev") == 0) is_pred = 1;
            else if (strncmp(a, "--printf", 8) == 0) is_pred = 1;
        }
        if (!is_pred)
            break;
        struct expr *right = parse_not(pc);
        if (!right)
            break;
        left = expr_and(left, right);
        if (!left)
            return NULL;
    }
    return left;
}

/* Parse OR: and_expr (('-o' | '-or') and_expr)* */
static struct expr *parse_or(struct expr_parse_ctx *pc)
{
    struct expr_parse_ctx *p = pc;
    struct expr *left = parse_and(pc);
    if (!left)
        return NULL;
    while (p->pos < p->argc) {
        const char *a = p->argv[p->pos];
        if (strcmp(a, "-o") != 0 && strcmp(a, "-or") != 0)
            break;
        p->pos++;
        struct expr *right = parse_and(pc);
        if (!right)
            break;
        left = expr_or(left, right);
        if (!left)
            return NULL;
    }
    return left;
}

static struct expr *parse_primary(struct expr_parse_ctx *pc)
{
    struct expr_parse_ctx *p = pc;
    if (p->pos >= p->argc)
        return NULL;
    const char *a = p->argv[p->pos];
    if (strcmp(a, "(") == 0) {
        p->pos++;
        struct expr *inner = parse_or(pc);
        if (!inner)
            return NULL;
        if (p->pos < p->argc && strcmp(p->argv[p->pos], ")") == 0)
            p->pos++;
        return inner;
    }
    /* Global options (not part of expression tree) */
    if (strcmp(a, "-depth") == 0 || strcmp(a, "--depth") == 0) {
        p->c->depth_first = 1;
        p->pos++;
        return parse_primary(pc);
    }
    if (strcmp(a, "-xdev") == 0 || strcmp(a, "--xdev") == 0) {
        p->c->xdev = 1;
        p->pos++;
        return parse_primary(pc);
    }
    /* Tests */
    if (strncmp(a, "-maxdepth", 9) == 0 || strncmp(a, "--maxdepth", 10) == 0) {
        long long v;
        const char *val = a + 9;
        if (strncmp(a, "--maxdepth", 10) == 0)
            val = a + 10;
        if (*val == '\0') {
            if (p->pos + 1 >= p->argc) {
                fprintf(stderr, "%s: option requires an argument -- 'maxdepth'\n", p->c->prog);
                return NULL;
            }
            val = p->argv[++p->pos];
        } else if (*val == '=') {
            val++;
        }
        if (sb_parse_ll(val, &v) != 0 || v < 0) {
            fprintf(stderr, "%s: invalid maxdepth '%s'\n", p->c->prog, val);
            return NULL;
        }
        struct expr *e = expr_new(EXPR_TEST_MAXDEPTH);
        if (!e)
            return NULL;
        e->maxdepth = (int)v;
        p->c->maxdepth = (int)v;
        p->pos++;
        return e;
    }
    if (strncmp(a, "-perm", 5) == 0 || strncmp(a, "--perm", 6) == 0) {
        const char *ms = NULL;
        int perm_any = 0;
        int is_long = strncmp(a, "--perm", 6) == 0;
        int prefix_len = is_long ? 6 : 5;
        ms = a + prefix_len;
        if (strchr(a, '=')) {
            ms = strchr(a, '=') + 1;
            if (*ms == '-' || *ms == '/' || *ms == '+') {
                perm_any = (*ms == '-') ? 2 : 1;
                ms++;
            }
        } else {
            if (*ms == '-' || *ms == '/' || *ms == '+') {
                perm_any = (*ms == '-') ? 2 : 1;
                ms++;
            }
            if (*ms == '\0') {
                if (p->pos + 1 >= p->argc) {
                    fprintf(stderr, "%s: option requires an argument -- 'perm'\n", p->c->prog);
                    return NULL;
                }
                ms = p->argv[++p->pos];
                if (*ms == '-' || *ms == '/' || *ms == '+') {
                    perm_any = (*ms == '-') ? 2 : 1;
                    ms++;
                }
            }
        }
        mode_t pm;
        if (parse_octal_mode(ms, &pm) != 0) {
            fprintf(stderr, "%s: invalid perm mode '%s'\n", p->c->prog, ms);
            return NULL;
        }
        struct expr *e = expr_new(EXPR_TEST_PERM);
        if (!e)
            return NULL;
        e->perm_mode = pm;
        e->perm_any = perm_any;
        p->pos++;
        return e;
    }
    if (strcmp(a, "-print") == 0 || strcmp(a, "--print") == 0) {
        p->c->do_print = 1;
        p->c->print0 = 0;
        p->c->has_action = 1;
        p->pos++;
        return expr_new(EXPR_ACTION_PRINT);
    }
    if (strcmp(a, "-print0") == 0 || strcmp(a, "--print0") == 0) {
        p->c->do_print = 1;
        p->c->print0 = 1;
        p->c->has_action = 1;
        p->pos++;
        return expr_new(EXPR_ACTION_PRINT0);
    }
    if (strcmp(a, "-prune") == 0 || strcmp(a, "--prune") == 0) {
        p->c->prune = 1;
        p->pos++;
        return expr_new(EXPR_ACTION_PRUNE);
    }
    if (strncmp(a, "-type", 5) == 0 || strncmp(a, "--type", 6) == 0) {
        const char *t = NULL;
        int is_long = strncmp(a, "--type", 6) == 0;
        int prefix_len = is_long ? 6 : 5;
        t = a + prefix_len;
        if (strchr(a, '=')) {
            t = strchr(a, '=') + 1;
        } else if (*t == '\0') {
            if (p->pos + 1 >= p->argc) {
                fprintf(stderr, "%s: option requires an argument -- 'type'\n", p->c->prog);
                return NULL;
            }
            t = p->argv[++p->pos];
        }
        if (strcmp(t, "f") == 0) {
            p->c->type_want_reg = 1;
        } else if (strcmp(t, "d") == 0) {
            p->c->type_want_dir = 1;
        } else if (strcmp(t, "l") == 0) {
            p->c->type_want_link = 1;
        } else {
            fprintf(stderr, "%s: invalid type '%s'\n", p->c->prog, t);
            return NULL;
        }
        p->c->have_type = 1;
        p->c->type_negated = p->c->negate_next;
        p->c->negate_next = 0;
        struct expr *e = expr_new(EXPR_TEST_TYPE);
        if (!e)
            return NULL;
        e->type_char = t[0];
        p->pos++;
        return e;
    }
    if (strncmp(a, "-path", 5) == 0 || strncmp(a, "--path", 6) == 0 ||
        strncmp(a, "-wholename", 10) == 0 || strncmp(a, "--wholename", 11) == 0) {
        const char *pat = NULL;
        if (strchr(a, '=')) {
            pat = strchr(a, '=') + 1;
        } else if (a[5] == '\0' || (strncmp(a, "--path", 6) == 0 && a[6] == '\0') ||
                   (strncmp(a, "-wholename", 10) == 0 && a[10] == '\0') ||
                   (strncmp(a, "--wholename", 11) == 0 && a[11] == '\0')) {
            if (p->pos + 1 >= p->argc) {
                fprintf(stderr, "%s: option requires an argument -- 'path'\n", p->c->prog);
                return NULL;
            }
            pat = p->argv[++p->pos];
        } else {
            pat = a + 5;
            if (strncmp(a, "--path", 6) == 0)
                pat = a + 6;
            else if (strncmp(a, "-wholename", 10) == 0)
                pat = a + 10;
            else if (strncmp(a, "--wholename", 11) == 0)
                pat = a + 11;
        }
        if (!pat || *pat == '\0') {
            fprintf(stderr, "%s: option requires an argument -- 'path'\n", p->c->prog);
            return NULL;
        }
        struct expr *e = expr_new(EXPR_TEST_PATH);
        if (!e)
            return NULL;
        e->path_pattern = pat;
        p->pos++;
        return e;
    }
    if (strncmp(a, "-uid", 4) == 0 || strncmp(a, "--uid", 5) == 0) {
        const char *num = NULL;
        if (strchr(a, '=')) {
            num = strchr(a, '=') + 1;
        } else if (*(a + 4) == '\0' || (strncmp(a, "--uid", 5) == 0 && a[5] == '\0')) {
            if (p->pos + 1 >= p->argc) {
                fprintf(stderr, "%s: option requires an argument -- 'uid'\n", p->c->prog);
                return NULL;
            }
            num = p->argv[++p->pos];
        } else {
            num = a + 4;
            if (strncmp(a, "--uid", 5) == 0)
                num = a + 5;
        }
        if (!num || *num == '\0') {
            fprintf(stderr, "%s: option requires an argument -- 'uid'\n", p->c->prog);
            return NULL;
        }
        char *endp = NULL;
        unsigned long uid_val = strtoul(num, &endp, 10);
        if (endp == num || *endp != '\0') {
            fprintf(stderr, "%s: invalid uid '%s'\n", p->c->prog, num);
            return NULL;
        }
        struct expr *e = expr_new(EXPR_TEST_UID);
        if (!e)
            return NULL;
        e->uid = (uid_t)uid_val;
        p->c->uid = (uid_t)uid_val;
        p->c->have_uid = 1;
        p->pos++;
        return e;
    }
    if (strncmp(a, "-xtype", 6) == 0 || strncmp(a, "--xtype", 7) == 0) {
        const char *t = NULL;
        int is_long = strncmp(a, "--xtype", 7) == 0;
        int prefix_len = is_long ? 7 : 6;
        t = a + prefix_len;
        if (strchr(a, '=')) {
            t = strchr(a, '=') + 1;
        } else if (*t == '\0') {
            if (p->pos + 1 >= p->argc) {
                fprintf(stderr, "%s: option requires an argument -- 'xtype'\n", p->c->prog);
                return NULL;
            }
            t = p->argv[++p->pos];
        }
        if (strcmp(t, "f") == 0) {
            p->c->type_want_reg = 1;
        } else if (strcmp(t, "d") == 0) {
            p->c->type_want_dir = 1;
        } else if (strcmp(t, "l") == 0) {
            p->c->type_want_link = 1;
        } else {
            fprintf(stderr, "%s: invalid xtype '%s'\n", p->c->prog, t);
            return NULL;
        }
        p->c->have_type = 1;
        p->c->type_negated = p->c->negate_next;
        p->c->negate_next = 0;
        struct expr *e = expr_new(EXPR_TEST_XTYPE);
        if (!e)
            return NULL;
        e->xtype_char = t[0];
        p->pos++;
        return e;
    }
    if (strcmp(a, "-not") == 0 || strcmp(a, "!") == 0 || strcmp(a, "--not") == 0) {
        p->c->negate_next = 1;
        p->pos++;
        return parse_primary(pc);
    }
    if (strcmp(a, "-empty") == 0 || strcmp(a, "--empty") == 0) {
        p->pos++;
        return expr_new(EXPR_TEST_EMPTY);
    }
    if (strcmp(a, "-delete") == 0 || strcmp(a, "--delete") == 0) {
        p->c->depth_first = 1;  /* -delete implies -depth */
        p->c->do_print = 1;
        p->c->has_action = 1;
        p->pos++;
        return expr_new(EXPR_ACTION_DELETE);
    }
    if (strncmp(a, "-printf", 7) == 0 || strncmp(a, "--printf", 8) == 0) {
        const char *fmt = NULL;
        int is_long = strncmp(a, "--printf", 8) == 0;
        int prefix_len = is_long ? 8 : 7;
        fmt = a + prefix_len;
        if (strchr(a, '=')) {
            fmt = strchr(a, '=') + 1;
        } else if (*fmt == '\0') {
            if (p->pos + 1 >= p->argc) {
                fprintf(stderr, "%s: option requires an argument -- 'printf'\n", p->c->prog);
                return NULL;
            }
            fmt = p->argv[++p->pos];
        }
        p->c->do_print = 1;
        p->c->has_action = 1;
        char *fmt_copy = strdup(fmt);
        if (!fmt_copy)
            return NULL;
        struct expr *e = expr_new(EXPR_ACTION_PRINTF);
        if (!e) {
            free(fmt_copy);
            return NULL;
        }
        e->printf_fmt = fmt_copy;
        p->pos++;
        return e;
    }
    /* Not a find predicate/action */
    return NULL;
}

/* Helper: coleta argumentos do find, construindo uma árvore de expressão.
   Retorna o número de argumentos não-opção (caminhos/pattern) encontrados,
   preenchendo paths[] com seus índices em argv. */
static int collect_find_args(int argc, char **argv, struct grep_ctx *c,
                             int *extended, int *paths, int max_paths)
{
    int npaths = 0;
    int seen_dashdash = 0;
    int i;
    struct expr *expr_root = NULL;

    for (i = 1; i < argc; i++) {
        const char *a = argv[i];
        if (seen_dashdash) {
            if (npaths < max_paths)
                paths[npaths++] = i;
            continue;
        }
        if (strcmp(a, "--") == 0) {
            seen_dashdash = 1;
            continue;
        }
        if (strcmp(a, "--help") == 0) {
            printf("Usage: %s [options] [pattern] [file...]\nOptions: -i -v -c -l -n -H -h -E -F -r -R --maxdepth N --perm MODE [-print] [-print0] [-prune] [-type f|d|l] [-xtype f|d|l] [-path PATTERN] [-wholename PATTERN] [-uid N] [-empty] [-depth] [-xdev] [-delete] [-printf FORMAT] [!|-not] [-o|-or] \\( ... \\)\n", c->prog);
            return -1;  /* special: help printed, caller should return 0 */
        }
        /* Negation prefix: '!' or '-not' negates the next predicate. */
        if (strcmp(a, "!") == 0 || strcmp(a, "-not") == 0 || strcmp(a, "--not") == 0) {
            c->negate_next = 1;
            continue;
        }
        /* Grouping: '(' starts a sub-expression */
        if (strcmp(a, "(") == 0) {
            struct expr_parse_ctx pc;
            pc.argc = argc;
            pc.argv = argv;
            pc.pos = i;
            pc.c = c;
            struct expr *e = parse_or(&pc);
            if (e) {
                i = pc.pos - 1;
                if (expr_root)
                    expr_root = expr_and(expr_root, e);
                else
                    expr_root = e;
                continue;
            }
        }
        /* Closing paren ')' is consumed by parse_primary; if we reach it here,
           it is unmatched. Treat as an error. */
        if (strcmp(a, ")") == 0) {
            fprintf(stderr, "%s: syntax error near '%s'\n", c->prog, a);
            return -2;
        }
        if (a[0] == '-' && a[1] != '\0') {
            /* Try to parse as a find predicate/action. */
            struct expr_parse_ctx pc;
            pc.argc = argc;
            pc.argv = argv;
            pc.pos = i;
            pc.c = c;
            struct expr *e = parse_or(&pc);
            if (e) {
                i = pc.pos - 1;  /* for loop will increment */
                if (expr_root)
                    expr_root = expr_and(expr_root, e);
                else
                    expr_root = e;
                continue;
            }
            /* parse_or returned NULL: either not a predicate, or a known
               predicate with invalid argument. Treat known predicates as errors. */
            if (strncmp(a, "-path", 5) == 0 || strncmp(a, "--path", 6) == 0 ||
                strncmp(a, "-wholename", 10) == 0 || strncmp(a, "--wholename", 11) == 0 ||
                strncmp(a, "-uid", 4) == 0 || strncmp(a, "--uid", 5) == 0 ||
                strncmp(a, "-xtype", 6) == 0 || strncmp(a, "--xtype", 7) == 0 ||
                strncmp(a, "-type", 5) == 0 || strncmp(a, "--type", 6) == 0 ||
                strncmp(a, "-perm", 5) == 0 || strncmp(a, "--perm", 6) == 0 ||
                strncmp(a, "-maxdepth", 9) == 0 || strncmp(a, "--maxdepth", 10) == 0 ||
                strncmp(a, "-printf", 7) == 0 || strncmp(a, "--printf", 8) == 0) {
                fprintf(stderr, "%s: invalid argument for predicate '%s'\n", c->prog, a);
                return -2;
            }
            /* Not a find predicate. Check for grep options. */
            if (a[1] == '-') {
                if (strncmp(a, "--ignore-case", 13) == 0)
                    c->ignore_case = 1;
                else if (strncmp(a, "--invert-match", 14) == 0)
                    c->invert = 1;
                else if (strncmp(a, "--line-number", 13) == 0)
                    c->line_numbers = 1;
                else if (strncmp(a, "--count", 7) == 0)
                    c->count_only = 1;
                else if (strncmp(a, "--files-with-matches", 20) == 0)
                    c->files_with = 1;
                else if (strncmp(a, "--quiet", 7) == 0 || strncmp(a, "--silent", 8) == 0)
                    c->quiet = 1;
                else if (strncmp(a, "--extended-regexp", 17) == 0)
                    *extended = 1;
                else if (strncmp(a, "--fixed-strings", 15) == 0)
                    c->fixed = 1;
                else if (strncmp(a, "--recursive", 11) == 0)
                    c->recursive = 1;
                else if (strncmp(a, "--no-filename", 13) == 0)
                    c->no_filename_flag = 1;
                else if (strncmp(a, "--with-filename", 15) == 0)
                    c->show_name = 1;
                else if (strncmp(a, "--color", 7) == 0)
                    ;
                else if (strncmp(a, "--regexp=", 9) == 0) {
                    c->pattern = a + 9;
                } else if (strncmp(a, "--exclude", 9) == 0 || strncmp(a, "--include", 9) == 0) {
                    if (!strchr(a, '=') && i + 1 < argc)
                        i++;
                } else {
                    fprintf(stderr, "%s: unrecognized option '%s'\n", c->prog, a);
                    return -2;
                }
                continue;
            }
            /* Single-char options: -i -v -c -l -n -H -h -E -F -r -R -e -f ... */
            for (int j = 1; a[j]; j++) {
                char ch = a[j];
                if (ch == 'e') {
                    if (a[j + 1]) {
                        c->pattern = a + j + 1;
                        j = (int)strlen(a) - 1;
                    } else if (i + 1 < argc) {
                        c->pattern = argv[++i];
                    } else {
                        fprintf(stderr, "%s: option requires an argument -- 'e'\n", c->prog);
                        return -2;
                    }
                    break;
                } else if (ch == 'f') {
                    if (!a[j + 1] && i + 1 < argc)
                        i++;
                    break;
                } else {
                    switch (ch) {
                    case 'i': c->ignore_case = 1; break;
                    case 'v': c->invert = 1; break;
                    case 'n': c->line_numbers = 1; break;
                    case 'c': c->count_only = 1; break;
                    case 'l': c->files_with = 1; break;
                    case 'q': c->quiet = 1; break;
                    case 'E': *extended = 1; break;
                    case 'F': c->fixed = 1; break;
                    case 'G': *extended = 0; break;
                    case 'r': case 'R': c->recursive = 1; break;
                    case 'h': c->no_filename_flag = 1; break;
                    case 'H': c->show_name = 1; break;
                    case 's': case 'a': case 'u': case 'w': case 'x': case 'o': case 'b': break;
                    case 'm': case 'A': case 'B': case 'C': case 'D': case 'd':
                        if (!a[j + 1] && i + 1 < argc)
                            i++;
                        j = (int)strlen(a) - 1;
                        break;
                    default:
                        fprintf(stderr, "%s: invalid option -- '%c'\n", c->prog, ch);
                        return -2;
                    }
                }
            }
            continue;
        }
        /* Non-option argument: path or pattern. */
        if (npaths < max_paths)
            paths[npaths++] = i;
    }
    c->root = expr_root;
    return npaths;
}

int cmd_find(int argc, char **argv)
{
    struct grep_ctx c;
    int extended = 0;
    const char *prog = argc > 0 ? argv[0] : "grep";
    int *paths = NULL;
    int npaths = 0;
    int pattern_idx = -1;
    int rc = 0;
    dev_t root_dev = 0;

    memset(&c, 0, sizeof(c));
    c.prog = prog;
    c.maxdepth = -1;
    c.perm_any = 0;
    c.do_print = 1;  /* default: print matching paths */
    c.root = NULL;

    paths = (int *)malloc((size_t)argc * sizeof(int));
    if (!paths)
        return 1;

    npaths = collect_find_args(argc, argv, &c, &extended, paths, argc);
    if (npaths < 0) {
        free(paths);
        expr_free(c.root);
        if (npaths == -1)
            return 0;  /* --help was printed */
        return 2;
    }

    /* If no explicit action was given, add an implicit -print action
       so that matching paths are listed by default (POSIX find behavior). */
    if (!c.has_action) {
        struct expr *print_action = expr_new(EXPR_ACTION_PRINT);
        if (!print_action) {
            free(paths);
            expr_free(c.root);
            return 1;
        }
        if (c.root)
            c.root = expr_and(c.root, print_action);
        else
            c.root = print_action;
        c.has_action = 1;
    }

    /* Determine pattern vs paths among the non-option arguments.
       POSIX find style: when filters are present and the first non-option
       is an existing path, treat all non-options as paths (list mode).
       Otherwise, the first non-option is the pattern (grep mode). */
    if (npaths == 0) {
        int has_filter = c.root != NULL || c.recursive ||
                         c.depth_first || c.xdev || c.has_action || c.maxdepth >= 0;
        if (!has_filter && !c.pattern) {
            fprintf(stderr, "Usage: %s [options] [pattern] [file...]\n", prog);
            free(paths);
            expr_free(c.root);
            return 2;
        }
        c.list_mode = 1;
        /* No paths: list mode with no file operand is an error unless reading stdin. */
        free(paths);
        expr_free(c.root);
        if (c.list_mode) {
            fprintf(stderr, "%s: no file operand with list mode\n", prog);
            return 2;
        }
        int r = grep_stream(stdin, "-", &c);
        if (c.have_regex)
            regfree(&c.preg);
        return r ? 1 : 0;
    }

    if (c.pattern) {
        /* Pattern already given via -e/--regexp; remaining are paths. */
        pattern_idx = -1;
    } else {
        /* Check if first non-option is an existing path.
           When filters are present, always treat as path (list mode).
           When no filters, still treat existing path as path (POSIX find style). */
        int has_filter = c.root != NULL || c.recursive ||
                         c.depth_first || c.xdev || c.has_action || c.maxdepth >= 0;
        if (has_filter) {
            struct stat st;
            if (lstat(argv[paths[0]], &st) == 0) {
                c.list_mode = 1;
                root_dev = st.st_dev;
            } else {
                c.pattern = argv[paths[0]];
                pattern_idx = paths[0];
            }
        } else {
            /* No filters: if first non-option is an existing path, use list mode;
               otherwise treat it as a grep pattern. */
            struct stat st;
            if (lstat(argv[paths[0]], &st) == 0) {
                c.list_mode = 1;
                root_dev = st.st_dev;
            } else {
                c.pattern = argv[paths[0]];
                pattern_idx = paths[0];
            }
        }
    }

    if (c.pattern) {
        c.patlen = strlen(c.pattern);
        if (!c.fixed) {
            int flags = REG_NEWLINE;
            int r;
            if (extended)
                flags |= REG_EXTENDED;
            if (c.ignore_case)
                flags |= REG_ICASE;
            r = regcomp(&c.preg, c.pattern, flags);
            if (r != 0) {
                char ebuf[256];
                regerror(r, &c.preg, ebuf, sizeof(ebuf));
                fprintf(stderr, "%s: %s\n", prog, ebuf);
                free(paths);
                expr_free(c.root);
                return 2;
            }
            c.have_regex = 1;
        }
    }

    {
        int inputs = npaths - (pattern_idx >= 0 ? 1 : 0);
        if (inputs > 1 || c.recursive)
            c.show_name = 1;
        if (c.recursive && inputs > 0) {
            int k;
            for (k = 0; k < npaths; k++) {
                if (paths[k] == pattern_idx)
                    continue;
                struct stat st;
                if (lstat(argv[paths[k]], &st) == 0)
                    root_dev = st.st_dev;
                if (grep_path_recursive(argv[paths[k]], &c, 0, root_dev) != 0 && !c.had_error)
                    rc = 1;
                if (c.quiet && c.found)
                    break;
            }
        } else if (inputs == 0) {
            if (c.list_mode) {
                fprintf(stderr, "%s: no file operand with list mode\n", prog);
                free(paths);
                expr_free(c.root);
                if (c.have_regex)
                    regfree(&c.preg);
                return 2;
            }
            int r = grep_stream(stdin, "-", &c);
            free(paths);
            expr_free(c.root);
            if (c.have_regex)
                regfree(&c.preg);
            return r ? 1 : 0;
        } else {
            int k;
            for (k = 0; k < npaths; k++) {
                FILE *fp;
                struct stat st;
                if (paths[k] == pattern_idx)
                    continue;
                if (strcmp(argv[paths[k]], "-") == 0) {
                    fp = stdin;
                    grep_stream(fp, "-", &c);
                    continue;
                }
                if (lstat(argv[paths[k]], &st) == 0 && S_ISDIR(st.st_mode)) {
                    if (c.recursive) {
                        root_dev = st.st_dev;
                        grep_path_recursive(argv[paths[k]], &c, 0, root_dev);
                    } else if (c.list_mode) {
                        if (eval_expr(argv[paths[k]], c.root, &c))
                            do_action(argv[paths[k]], &st, c.root, &c);
                    } else {
                        fprintf(stderr, "%s: %s: Is a directory\n", prog, argv[paths[k]]);
                        c.had_error = 1;
                    }
                    continue;
                }
                if (c.list_mode) {
                    if (eval_expr(argv[paths[k]], c.root, &c))
                        do_action(argv[paths[k]], &st, c.root, &c);
                    continue;
                }
                if (c.root && !eval_expr(argv[paths[k]], c.root, &c))
                    continue;
                fp = fopen(argv[paths[k]], "rb");
                if (!fp) {
                    fprintf(stderr, "%s: %s: %s\n", prog, argv[paths[k]], strerror(errno));
                    c.had_error = 1;
                    continue;
                }
                grep_stream(fp, argv[paths[k]], &c);
                fclose(fp);
                if (c.quiet && c.found)
                    break;
            }
        }
        if (c.have_regex)
            regfree(&c.preg);
        free(paths);
        expr_free(c.root);
        if (c.had_error)
            return 2;
        if (c.list_mode)
            return 0;  /* list mode: success even with zero matches */
        if (rc != 0 && !c.found)
            return 2;
        return c.found ? 0 : 1;
    }
}

/* ---------- cut ---------- */

struct range_list {
    long long *starts;
    long long *ends;
    size_t count;
    int complement;
};

static int parse_range_list(const char *s, struct range_list *out)
{
    size_t cap = 8, count = 0;
    out->starts = (long long *)malloc(cap * sizeof(long long));
    out->ends = (long long *)malloc(cap * sizeof(long long));
    out->count = 0;
    out->complement = 0;
    if (!out->starts || !out->ends)
        return -1;
    {
        const char *p = s;
        if (!*p) {
            free(out->starts);
            free(out->ends);
            return -1;
        }
        for (;;) {
            long long a = -1, b = -1;
            char *end = NULL;
            if (*p == '-') {
                a = 1;
                p++;
                if (!isdigit((unsigned char)*p)) {
                    free(out->starts);
                    free(out->ends);
                    return -1;
                }
                b = strtoll(p, &end, 10);
                p = end;
            } else {
                if (!isdigit((unsigned char)*p)) {
                    free(out->starts);
                    free(out->ends);
                    return -1;
                }
                a = strtoll(p, &end, 10);
                p = end;
                if (*p == '-') {
                    p++;
                    if (isdigit((unsigned char)*p)) {
                        b = strtoll(p, &end, 10);
                        p = end;
                    } else {
                        b = -1;
                    }
                } else {
                    b = a;
                }
            }
            if (a < 1 || (b != -1 && b < a && !(b == -1))) {
                /* b<a is an error in cut; treat single-end case above. */
                if (b != -1 && b < a) {
                    free(out->starts);
                    free(out->ends);
                    return -1;
                }
            }
            if (count == cap) {
                long long *ns, *ne;
                cap *= 2;
                ns = (long long *)realloc(out->starts, cap * sizeof(long long));
                ne = (long long *)realloc(out->ends, cap * sizeof(long long));
                if (!ns || !ne) {
                    free(out->starts);
                    free(out->ends);
                    return -1;
                }
                out->starts = ns;
                out->ends = ne;
            }
            out->starts[count] = a;
            out->ends[count] = b;
            count++;
            if (*p == ',') {
                p++;
                if (!*p)
                    break;
                continue;
            }
            break;
        }
    }
    out->count = count;
    return 0;
}

static int range_selected(const struct range_list *r, long long idx)
{
    size_t i;
    int sel = 0;
    for (i = 0; i < r->count; i++) {
        if (idx >= r->starts[i] && (r->ends[i] == -1 || idx <= r->ends[i])) {
            sel = 1;
            break;
        }
    }
    return r->complement ? !sel : sel;
}

struct cut_ctx {
    unsigned char delim;
    int mode; /* 0 fields, 1 chars/bytes */
    struct range_list ranges;
    int suppress;
    const char *prog;
};

static int cut_stream(FILE *fp, const char *name, void *vctx)
{
    struct cut_ctx *c = (struct cut_ctx *)vctx;
    char *line = NULL;
    size_t cap = 0;
    int len;
    int rc = 0;
    (void)name;
    while ((len = sb_read_line(fp, &line, &cap)) >= 0) {
        size_t body = (size_t)len;
        int has_nl = body > 0 && line[body - 1] == '\n';
        size_t i;
        if (has_nl)
            body--;
        if (c->mode == 1) {
            for (i = 0; i < body; i++) {
                if (range_selected(&c->ranges, (long long)i + 1))
                    putchar((unsigned char)line[i]);
            }
        } else {
            int has_delim = 0;
            long long fieldno = 1;
            size_t field_start = 0;
            int printed = 0;
            long long max_needed = 0;
            size_t k;
            for (k = 0; k < c->ranges.count; k++) {
                if (c->ranges.ends[k] == -1) {
                    /* open-ended: cap at a large bound handled by scanning */
                    max_needed = -1;
                    break;
                }
                if (c->ranges.ends[k] > max_needed)
                    max_needed = c->ranges.ends[k];
            }
            for (i = 0; i < body; i++) {
                if ((unsigned char)line[i] == c->delim)
                    has_delim = 1;
            }
            if (c->suppress && !has_delim && !c->ranges.complement) {
                continue;
            }
            if (c->suppress && !has_delim && c->ranges.complement) {
                /* complement of a single-field line still has the line as field 1 */
            }
            /* fields present = delimiters + 1 (body may be empty -> 1 field) */
            {
                long long total_fields = 1;
                size_t q;
                for (q = 0; q < body; q++)
                    if ((unsigned char)line[q] == c->delim)
                        total_fields++;
                for (i = 0; i <= body; i++) {
                    int at_end = i == body;
                    if (at_end || (unsigned char)line[i] == c->delim) {
                        int selected;
                        /* open-ended range: selected if fieldno >= start of any open range */
                        if (max_needed == -1) {
                            size_t rr;
                            int s2 = 0;
                            for (rr = 0; rr < c->ranges.count; rr++) {
                                long long e = c->ranges.ends[rr];
                                if (fieldno >= c->ranges.starts[rr] && (e == -1 || fieldno <= e))
                                    s2 = 1;
                            }
                            selected = c->ranges.complement ? !s2 : s2;
                        } else {
                            selected = range_selected(&c->ranges, fieldno);
                        }
                        if (selected) {
                            if (printed)
                                putchar(c->delim);
                            if (i > field_start)
                                fwrite(line + field_start, 1, i - field_start, stdout);
                            printed = 1;
                        }
                        fieldno++;
                        field_start = i + 1;
                        if (at_end)
                            break;
                    }
                }
                /* Missing selected trailing fields (e.g. -f1,3 on a:b) */
                if (max_needed > total_fields && !c->ranges.complement) {
                    long long f;
                    for (f = total_fields + 1; f <= max_needed; f++) {
                        if (range_selected(&c->ranges, f)) {
                            if (printed)
                                putchar(c->delim);
                            printed = 1;
                        }
                    }
                }
            }
        }
        if (has_nl)
            putchar('\n');
    }
    if (ferror(fp))
        rc = 1;
    free(line);
    return rc;
}

int cmd_cut(int argc, char **argv)
{
    struct cut_ctx c;
    int i, first = 1;
    const char *prog = argc > 0 ? argv[0] : "cut";
    const char *liststr = NULL;
    memset(&c, 0, sizeof(c));
    c.delim = '\t';
    c.mode = 0;
    for (i = 1; i < argc; i++) {
        const char *a = argv[i];
        int j;
        if (a[0] != '-' || a[1] == '\0')
            break;
        if (strcmp(a, "--") == 0) {
            first = i + 1;
            break;
        }
        if (strcmp(a, "--help") == 0) {
            printf("Usage: %s -d delim -f list [-c list] [file...]\n", prog);
            return 0;
        }
        if (a[1] == '-') {
            if (strcmp(a, "--complement") == 0) {
                /* applied after parsing list below via flag on ctx ranges later */
                c.ranges.complement = 1;
            } else if (strncmp(a, "--delimiter=", 12) == 0) {
                c.delim = (unsigned char)a[12];
            } else if (strncmp(a, "--fields=", 9) == 0)
                liststr = a + 9;
            else if (strncmp(a, "--characters=", 13) == 0) {
                liststr = a + 13;
                c.mode = 1;
            } else if (strncmp(a, "--bytes=", 8) == 0) {
                liststr = a + 8;
                c.mode = 1;
            } else if (strcmp(a, "--only-delimited") == 0)
                c.suppress = 1;
            else if (strcmp(a, "--zero-terminated") == 0)
                ;
            else {
                fprintf(stderr, "%s: unrecognized option '%s'\n", prog, a);
                return 1;
            }
            first = i + 1;
            continue;
        }
        for (j = 1; a[j]; j++) {
            char ch = a[j];
            const char *val = NULL;
            if (ch == 'd' || ch == 'f' || ch == 'c' || ch == 'b') {
                if (a[j + 1])
                    val = a + j + 1;
                else if (i + 1 < argc)
                    val = argv[++i];
                else {
                    fprintf(stderr, "%s: option requires an argument -- '%c'\n", prog, ch);
                    return 1;
                }
                if (ch == 'd')
                    c.delim = (unsigned char)val[0];
                else {
                    liststr = val;
                    c.mode = (ch == 'f') ? 0 : 1;
                }
                break;
            } else if (ch == 's')
                c.suppress = 1;
            else if (ch == 'z')
                ;
            else {
                fprintf(stderr, "%s: invalid option -- '%c'\n", prog, ch);
                return 1;
            }
        }
        first = i + 1;
    }
    if (!liststr) {
        fprintf(stderr, "Usage: %s -d delim -f list [file...]\n", prog);
        return 1;
    }
    {
        int saved_complement = c.ranges.complement;
        struct range_list rl;
        int rc;
        if (parse_range_list(liststr, &rl) != 0) {
            fprintf(stderr, "%s: invalid range list '%s'\n", prog, liststr);
            return 1;
        }
        rl.complement = saved_complement;
        c.ranges = rl;
        rc = for_each_input(argc, argv, first, prog, cut_stream, &c);
        free(rl.starts);
        free(rl.ends);
        return rc ? 1 : 0;
    }
}

/* ---------- replace (tr) ---------- */

struct byte_set {
    unsigned char *data;
    size_t len, cap;
};

static int bs_push(struct byte_set *s, unsigned char b)
{
    if (s->len == s->cap) {
        size_t ncap = s->cap ? s->cap * 2 : 64;
        unsigned char *nd = (unsigned char *)realloc(s->data, ncap);
        if (!nd)
            return -1;
        s->data = nd;
        s->cap = ncap;
    }
    s->data[s->len++] = b;
    return 0;
}

static int parse_tr_char(const char *s, size_t *pos, unsigned char *out)
{
    unsigned char c = (unsigned char)s[*pos];
    if (c == '\\' && s[*pos + 1]) {
        char n = s[*pos + 1];
        size_t k = *pos + 2;
        int v;
        switch (n) {
        case 'n': *out = '\n'; *pos = k; return 0;
        case 't': *out = '\t'; *pos = k; return 0;
        case 'r': *out = '\r'; *pos = k; return 0;
        case 'a': *out = '\a'; *pos = k; return 0;
        case 'b': *out = '\b'; *pos = k; return 0;
        case 'f': *out = '\f'; *pos = k; return 0;
        case 'v': *out = '\v'; *pos = k; return 0;
        case '\\': *out = '\\'; *pos = k; return 0;
        default:
            if (n >= '0' && n <= '7') {
                v = n - '0';
                *pos = k;
                {
                    int cnt = 1;
                    while (cnt < 3 && s[*pos] >= '0' && s[*pos] <= '7') {
                        v = v * 8 + (s[*pos] - '0');
                        (*pos)++;
                        cnt++;
                    }
                }
                *out = (unsigned char)v;
                return 0;
            }
            *out = (unsigned char)n;
            *pos = k;
            return 0;
        }
    }
    *out = c;
    (*pos)++;
    return 0;
}

static int tr_class_bytes(const char *name, size_t nlen, struct byte_set *out)
{
    char buf[32];
    int cc;
    if (nlen >= sizeof(buf))
        return -1;
    memcpy(buf, name, nlen);
    buf[nlen] = '\0';
    if (strcmp(buf, "alpha") == 0) {
        for (cc = 'a'; cc <= 'z'; cc++)
            bs_push(out, (unsigned char)cc);
        for (cc = 'A'; cc <= 'Z'; cc++)
            bs_push(out, (unsigned char)cc);
    } else if (strcmp(buf, "lower") == 0) {
        for (cc = 'a'; cc <= 'z'; cc++)
            bs_push(out, (unsigned char)cc);
    } else if (strcmp(buf, "upper") == 0) {
        for (cc = 'A'; cc <= 'Z'; cc++)
            bs_push(out, (unsigned char)cc);
    } else if (strcmp(buf, "digit") == 0) {
        for (cc = '0'; cc <= '9'; cc++)
            bs_push(out, (unsigned char)cc);
    } else if (strcmp(buf, "alnum") == 0) {
        for (cc = '0'; cc <= '9'; cc++)
            bs_push(out, (unsigned char)cc);
        for (cc = 'a'; cc <= 'z'; cc++)
            bs_push(out, (unsigned char)cc);
        for (cc = 'A'; cc <= 'Z'; cc++)
            bs_push(out, (unsigned char)cc);
    } else if (strcmp(buf, "space") == 0) {
        bs_push(out, '\t');
        bs_push(out, '\n');
        bs_push(out, '\v');
        bs_push(out, '\f');
        bs_push(out, '\r');
        bs_push(out, ' ');
    } else if (strcmp(buf, "blank") == 0) {
        bs_push(out, '\t');
        bs_push(out, ' ');
    } else if (strcmp(buf, "xdigit") == 0) {
        const char *s = "0123456789ABCDEFabcdef";
        const char *p;
        for (p = s; *p; p++)
            bs_push(out, (unsigned char)*p);
    } else if (strcmp(buf, "cntrl") == 0) {
        for (cc = 0; cc < 32; cc++)
            bs_push(out, (unsigned char)cc);
        bs_push(out, 127);
    } else if (strcmp(buf, "graph") == 0) {
        for (cc = 33; cc < 127; cc++)
            bs_push(out, (unsigned char)cc);
    } else if (strcmp(buf, "print") == 0) {
        for (cc = 32; cc < 127; cc++)
            bs_push(out, (unsigned char)cc);
    } else if (strcmp(buf, "punct") == 0) {
        for (cc = 32; cc < 127; cc++) {
            if (!isalnum(cc) && cc != ' ')
                bs_push(out, (unsigned char)cc);
        }
    } else {
        return -1;
    }
    return 0;
}

static int parse_tr_set(const char *s, struct byte_set *out)
{
    size_t i = 0;
    memset(out, 0, sizeof(*out));
    while (s[i]) {
        /* character class [:name:] */
        if (s[i] == '[' && s[i + 1] == ':' && strstr(s + i, ":]")) {
            const char *cl = strstr(s + i, ":]");
            size_t nlen = (size_t)(cl - (s + i + 2));
            if (tr_class_bytes(s + i + 2, nlen, out) == 0) {
                i = (size_t)(cl - s) + 2;
                continue;
            }
        }
        /* repeat [c*n] */
        if (s[i] == '[') {
            size_t save = i;
            unsigned char rc_;
            size_t p = i + 1;
            if (parse_tr_char(s, &p, &rc_) == 0 && s[p] == '*') {
                size_t q = p + 1;
                long cnt = 0;
                int any = 0;
                while (isdigit((unsigned char)s[q])) {
                    cnt = cnt * 10 + (s[q] - '0');
                    q++;
                    any = 1;
                }
                if (any && s[q] == ']' && cnt <= 100000) {
                    long k;
                    for (k = 0; k < cnt; k++)
                        bs_push(out, rc_);
                    i = q + 1;
                    continue;
                }
            }
            i = save;
        }
        {
            unsigned char first;
            size_t pos = i;
            if (parse_tr_char(s, &pos, &first) != 0)
                return -1;
            i = pos;
            /* range a-z, '-' must not be last */
            if (s[i] == '-' && s[i + 1] != '\0') {
                unsigned char last;
                size_t pos2 = i + 1;
                /* Only a range when the '-' is not producing a repeat/class:
                   endpoint is a single char (possibly escaped). */
                if (parse_tr_char(s, &pos2, &last) == 0) {
                    int v;
                    if (first <= last) {
                        for (v = first; v <= last; v++)
                            bs_push(out, (unsigned char)v);
                    } else {
                        for (v = first; v >= last; v--)
                            bs_push(out, (unsigned char)v);
                    }
                    i = pos2;
                    continue;
                }
            }
            bs_push(out, first);
        }
    }
    return 0;
}

struct tr_ctx {
    unsigned char mapv[256];
    unsigned char delset[256];
    unsigned char squeezeset[256];
    int have_map;
    int last_out;
    int have_last;
};

static int tr_stream(FILE *fp, const char *name, void *vctx)
{
    struct tr_ctx *c = (struct tr_ctx *)vctx;
    size_t n;
    int rc = 0;
    (void)name;
    while ((n = fread(g_buf, 1, sizeof(g_buf), fp)) > 0) {
        size_t i, outlen = 0;
        for (i = 0; i < n; i++) {
            unsigned char ch = (unsigned char)g_buf[i];
            unsigned char mapped;
            if (c->delset[ch])
                continue;
            mapped = c->have_map ? c->mapv[ch] : ch;
            if (c->squeezeset[mapped] && c->have_last && c->last_out == mapped)
                continue;
            g_buf[outlen++] = (char)mapped;
            c->last_out = mapped;
            c->have_last = 1;
        }
        if (outlen && fwrite(g_buf, 1, outlen, stdout) != outlen)
            rc = 1;
    }
    if (ferror(fp))
        rc = 1;
    return rc;
}

int cmd_replace(int argc, char **argv)
{
    int del = 0, squeeze = 0, complement = 0, truncate_set1 = 0;
    int i, first = 1, endopts = 0;
    const char *prog = argc > 0 ? argv[0] : "tr";
    struct byte_set set1, set2;
    struct tr_ctx ctx;
    const char *s1 = NULL, *s2 = NULL;
    int nsets;
    int files_start;
    memset(&set1, 0, sizeof(set1));
    memset(&set2, 0, sizeof(set2));
    memset(&ctx, 0, sizeof(ctx));
    ctx.last_out = -1;
    for (i = 1; i < argc; i++) {
        const char *a = argv[i];
        int j;
        if (endopts || a[0] != '-' || a[1] == '\0')
            break;
        if (strcmp(a, "--") == 0) {
            first = i + 1;
            endopts = 1;
            break;
        }
        if (strcmp(a, "--help") == 0) {
            printf("Usage: %s [-d] [-s] [-c] set1 [set2] [file...]\n", prog);
            return 0;
        }
        if (a[1] == '-') {
            if (strcmp(a, "--delete") == 0)
                del = 1;
            else if (strcmp(a, "--squeeze-repeats") == 0)
                squeeze = 1;
            else if (strcmp(a, "--complement") == 0)
                complement = 1;
            else if (strcmp(a, "--truncate-set1") == 0)
                truncate_set1 = 1;
            else {
                fprintf(stderr, "%s: unrecognized option '%s'\n", prog, a);
                return 1;
            }
            first = i + 1;
            continue;
        }
        for (j = 1; a[j]; j++) {
            switch (a[j]) {
            case 'd': del = 1; break;
            case 's': squeeze = 1; break;
            case 'c': case 'C': complement = 1; break;
            case 't': truncate_set1 = 1; break;
            default:
                fprintf(stderr, "%s: invalid option -- '%c'\n", prog, a[j]);
                return 1;
            }
        }
        first = i + 1;
    }
    if (first >= argc) {
        fprintf(stderr, "Usage: %s [-d] [-s] set1 [set2]\n", prog);
        return 1;
    }
    s1 = argv[first];
    nsets = 1;
    files_start = first + 1;
    if (!del && !squeeze) {
        if (first + 1 >= argc) {
            fprintf(stderr, "%s: missing operand after '%s'\n", prog, s1);
            return 1;
        }
        s2 = argv[first + 1];
        nsets = 2;
        files_start = first + 2;
    } else if (del && squeeze) {
        if (first + 1 < argc) {
            s2 = argv[first + 1];
            nsets = 2;
            files_start = first + 2;
        }
    } else if (squeeze && !del) {
        /* One set squeezes; two sets also allowed (map + squeeze set2). */
        if (first + 1 < argc) {
            /* Ambiguous: a second operand could be a file. GNU tr takes no
               files, so a second set is expected when it is not an existing
               file? Heuristic: if the operand is an existing file, treat it
               as a file; otherwise treat it as set2. */
            struct stat st;
            if (stat(argv[first + 1], &st) != 0) {
                s2 = argv[first + 1];
                nsets = 2;
                files_start = first + 2;
            }
        }
    }
    if (parse_tr_set(s1, &set1) != 0) {
        fprintf(stderr, "%s: invalid character class in set\n", prog);
        return 1;
    }
    if (s2 && parse_tr_set(s2, &set2) != 0) {
        fprintf(stderr, "%s: invalid character class in set\n", prog);
        free(set1.data);
        return 1;
    }
    if (complement) {
        unsigned char present[256];
        struct byte_set comp;
        int v;
        memset(present, 0, sizeof(present));
        memset(&comp, 0, sizeof(comp));
        for (i = 0; (size_t)i < set1.len; i++)
            present[set1.data[i]] = 1;
        for (v = 0; v < 256; v++) {
            if (!present[v])
                bs_push(&comp, (unsigned char)v);
        }
        free(set1.data);
        set1 = comp;
    }
    {
        int v;
        for (v = 0; v < 256; v++)
            ctx.mapv[v] = (unsigned char)v;
    }
    if (del) {
        size_t k;
        for (k = 0; k < set1.len; k++)
            ctx.delset[set1.data[k]] = 1;
        if (squeeze && s2) {
            size_t k;
            for (k = 0; k < set2.len; k++)
                ctx.squeezeset[set2.data[k]] = 1;
        }
    } else if (squeeze && !s2) {
        size_t k;
        for (k = 0; k < set1.len; k++)
            ctx.squeezeset[set1.data[k]] = 1;
    } else if (s2) {
        size_t k, lim = set1.len;
        ctx.have_map = 1;
        if (truncate_set1 && set2.len < lim)
            lim = set2.len;
        for (k = 0; k < lim; k++) {
            unsigned char repl;
            if (k < set2.len)
                repl = set2.data[k];
            else
                repl = set2.len ? set2.data[set2.len - 1] : set1.data[k];
            ctx.mapv[set1.data[k]] = repl;
        }
        if (squeeze) {
            for (k = 0; k < set2.len; k++)
                ctx.squeezeset[set2.data[k]] = 1;
        }
    }
    {
        int rc;
        ctx.have_last = 0;
        rc = for_each_input(argc, argv, files_start, prog, tr_stream, &ctx);
        free(set1.data);
        free(set2.data);
        (void)nsets;
        return rc ? 1 : 0;
    }
}

/* ---------- sort ---------- */

struct sort_record {
    char *buf;
    size_t len;
};

struct sort_ctx {
    int reverse;
    int numeric;
    int unique;
    int fold;
    int ignore_leading_blanks;
    int dictionary;
    char sep;
    int have_sep;
    int key_start_field; /* 1-based, 0 = none */
    int key_end_field;   /* 1-based inclusive, 0 = none */
    struct sort_record *recs;
    size_t count, cap;
    FILE *out;
    const char *prog;
};

static size_t field_offset(const char *s, size_t len, int fieldno, int have_sep, char sep, int is_end)
{
    size_t i = 0;
    int field = 1;
    if (fieldno <= 1)
        return 0;
    if (have_sep) {
        if (is_end) {
            while (field < fieldno && i < len) {
                if (s[i] == sep)
                    field++;
                i++;
            }
            /* end offset is start of fieldno+1 minus separator; handled by caller ranges */
            return i;
        }
        while (field < fieldno && i < len) {
            if (s[i] == sep) {
                field++;
                i++;
                if (field == fieldno)
                    return i;
            } else {
                i++;
            }
        }
        return i;
    }
    /* whitespace fields: skip leading blanks, fields are nonblank runs */
    while (i < len && (s[i] == ' ' || s[i] == '\t'))
        i++;
    while (field < fieldno && i < len) {
        while (i < len && s[i] != ' ' && s[i] != '\t')
            i++;
        while (i < len && (s[i] == ' ' || s[i] == '\t'))
            i++;
        field++;
    }
    if (is_end) {
        while (i < len && s[i] != ' ' && s[i] != '\t')
            i++;
        return i;
    }
    return i;
}

static const struct sort_ctx *g_sort_ctx;

static void sort_key_range(const struct sort_record *r, size_t *ks, size_t *ke)
{
    const struct sort_ctx *c = g_sort_ctx;
    if (c->key_start_field > 0) {
        *ks = field_offset(r->buf, r->len, c->key_start_field, c->have_sep, c->sep, 0);
        if (c->key_end_field > 0) {
            if (c->have_sep) {
                /* end of end-field */
                size_t p = field_offset(r->buf, r->len, c->key_end_field, c->have_sep, c->sep, 0);
                size_t q = p;
                while (q < r->len && r->buf[q] != c->sep)
                    q++;
                *ke = q;
            } else {
                *ke = field_offset(r->buf, r->len, c->key_end_field, c->have_sep, c->sep, 1);
            }
        } else {
            *ke = r->len;
        }
    } else {
        *ks = 0;
        *ke = r->len;
    }
}

static int sort_compare_records(const struct sort_record *a, const struct sort_record *b)
{
    const struct sort_ctx *c = g_sort_ctx;
    size_t aks, ake, bks, bke, i, j;
    int result = 0;
    sort_key_range(a, &aks, &ake);
    sort_key_range(b, &bks, &bke);
    if (c->ignore_leading_blanks || c->dictionary) {
        /* leading blanks are skipped at comparison start below */
    }
    if (c->numeric) {
        char *ta = (char *)malloc(ake - aks + 1);
        char *tb = (char *)malloc(bke - bks + 1);
        double da, db;
        if (!ta || !tb) {
            free(ta);
            free(tb);
            return 0;
        }
        memcpy(ta, a->buf + aks, ake - aks);
        ta[ake - aks] = '\0';
        memcpy(tb, b->buf + bks, bke - bks);
        tb[bke - bks] = '\0';
        da = strtod(ta, NULL);
        db = strtod(tb, NULL);
        free(ta);
        free(tb);
        result = da < db ? -1 : da > db ? 1 : 0;
        if (result == 0 && c->unique) {
            /* numeric equality defines uniqueness */
        } else if (result == 0) {
            /* fall through to whole-line comparison for a total order */
        }
        if (result != 0)
            return c->reverse ? -result : result;
        if (c->unique)
            return 0;
        /* otherwise compare as text below */
    }
    i = aks;
    j = bks;
    if (c->ignore_leading_blanks) {
        while (i < ake && (a->buf[i] == ' ' || a->buf[i] == '\t'))
            i++;
        while (j < bke && (b->buf[j] == ' ' || b->buf[j] == '\t'))
            j++;
    }
    while (i < ake && j < bke) {
        unsigned char ca = (unsigned char)a->buf[i];
        unsigned char cb = (unsigned char)b->buf[j];
        if (c->dictionary) {
            while (i < ake && !(isalnum(ca) || ca == ' ' || ca == '\t')) {
                i++;
                ca = i < ake ? (unsigned char)a->buf[i] : 0;
            }
            while (j < bke && !(isalnum(cb) || cb == ' ' || cb == '\t')) {
                j++;
                cb = j < bke ? (unsigned char)b->buf[j] : 0;
            }
            if (i >= ake || j >= bke)
                break;
        }
        if (c->fold) {
            ca = (unsigned char)toupper(ca);
            cb = (unsigned char)toupper(cb);
        }
        if (ca != cb) {
            result = ca < cb ? -1 : 1;
            break;
        }
        i++;
        j++;
    }
    if (result == 0) {
        size_t la = ake - aks, lb = bke - bks;
        if (c->ignore_leading_blanks) {
            /* lengths after leading blanks were skipped differ; use raw remainder */
            la = ake - i;
            lb = bke - j;
        }
        result = la < lb ? -1 : la > lb ? 1 : 0;
    }
    return c->reverse ? -result : result;
}

static int sort_qcmp(const void *a, const void *b)
{
    return sort_compare_records((const struct sort_record *)a, (const struct sort_record *)b);
}

static int sort_stream(FILE *fp, const char *name, void *vctx)
{
    struct sort_ctx *c = (struct sort_ctx *)vctx;
    char *line = NULL;
    size_t cap = 0;
    int len;
    (void)name;
    while ((len = sb_read_line(fp, &line, &cap)) >= 0) {
        size_t body = (size_t)len;
        struct sort_record *nr;
        if (body > 0 && line[body - 1] == '\n')
            body--;
        if (c->count == c->cap) {
            size_t ncap = c->cap ? c->cap * 2 : 64;
            nr = (struct sort_record *)realloc(c->recs, ncap * sizeof(*nr));
            if (!nr) {
                free(line);
                return 1;
            }
            c->recs = nr;
            c->cap = ncap;
        }
        c->recs[c->count].buf = (char *)malloc(body + 1);
        if (!c->recs[c->count].buf) {
            free(line);
            return 1;
        }
        memcpy(c->recs[c->count].buf, line, body);
        c->recs[c->count].buf[body] = '\0';
        c->recs[c->count].len = body;
        c->count++;
    }
    free(line);
    return ferror(fp) ? 1 : 0;
}

int cmd_sort(int argc, char **argv)
{
    struct sort_ctx c;
    int i, first = 1;
    const char *prog = argc > 0 ? argv[0] : "sort";
    const char *outfile = NULL;
    memset(&c, 0, sizeof(c));
    c.out = stdout;
    c.prog = prog;
    for (i = 1; i < argc; i++) {
        const char *a = argv[i];
        int j;
        if (a[0] != '-' || a[1] == '\0')
            break;
        if (strcmp(a, "--") == 0) {
            first = i + 1;
            break;
        }
        if (strcmp(a, "--help") == 0) {
            printf("Usage: %s [-r] [-n] [-u] [-f] [file...]\n", prog);
            return 0;
        }
        if (a[1] == '-') {
            if (strcmp(a, "--reverse") == 0)
                c.reverse = 1;
            else if (strcmp(a, "--numeric-sort") == 0)
                c.numeric = 1;
            else if (strcmp(a, "--unique") == 0)
                c.unique = 1;
            else if (strcmp(a, "--ignore-case") == 0)
                c.fold = 1;
            else if (strcmp(a, "--ignore-leading-blanks") == 0)
                c.ignore_leading_blanks = 1;
            else if (strcmp(a, "--dictionary-order") == 0)
                c.dictionary = 1;
            else if (strncmp(a, "--key=", 6) == 0) {
                int ks = 0, ke = 0;
                if (sscanf(a + 6, "%d,%d", &ks, &ke) >= 1) {
                    c.key_start_field = ks;
                    c.key_end_field = ke;
                }
            } else if (strncmp(a, "--field-separator=", 18) == 0) {
                c.sep = a[18];
                c.have_sep = 1;
            } else if (strncmp(a, "--output=", 9) == 0)
                outfile = a + 9;
            else {
                fprintf(stderr, "%s: unrecognized option '%s'\n", prog, a);
                return 1;
            }
            first = i + 1;
            continue;
        }
        for (j = 1; a[j]; j++) {
            char ch = a[j];
            if (ch == 'r')
                c.reverse = 1;
            else if (ch == 'n')
                c.numeric = 1;
            else if (ch == 'u')
                c.unique = 1;
            else if (ch == 'f')
                c.fold = 1;
            else if (ch == 'b')
                c.ignore_leading_blanks = 1;
            else if (ch == 'd')
                c.dictionary = 1;
            else if (ch == 'g' || ch == 'M' || ch == 'h' || ch == 's' || ch == 'V')
                ;
            else if (ch == 't') {
                const char *val = NULL;
                if (a[j + 1])
                    val = a + j + 1;
                else if (i + 1 < argc)
                    val = argv[++i];
                if (!val) {
                    fprintf(stderr, "%s: option requires an argument -- 't'\n", prog);
                    return 1;
                }
                c.sep = val[0];
                c.have_sep = 1;
                break;
            } else if (ch == 'k') {
                const char *val = NULL;
                int ks = 0, ke = 0;
                if (a[j + 1])
                    val = a + j + 1;
                else if (i + 1 < argc)
                    val = argv[++i];
                if (!val || sscanf(val, "%d,%d", &ks, &ke) < 1) {
                    fprintf(stderr, "%s: invalid key '%s'\n", prog, val ? val : "");
                    return 1;
                }
                c.key_start_field = ks;
                c.key_end_field = ke;
                break;
            } else if (ch == 'o') {
                const char *val = NULL;
                if (a[j + 1])
                    val = a + j + 1;
                else if (i + 1 < argc)
                    val = argv[++i];
                if (!val) {
                    fprintf(stderr, "%s: option requires an argument -- 'o'\n", prog);
                    return 1;
                }
                outfile = val;
                break;
            } else {
                fprintf(stderr, "%s: invalid option -- '%c'\n", prog, ch);
                return 1;
            }
        }
        first = i + 1;
    }
    {
        int rc = for_each_input(argc, argv, first, prog, sort_stream, &c);
        size_t k;
        FILE *out = stdout;
        if (outfile) {
            out = fopen(outfile, "wb");
            if (!out) {
                fprintf(stderr, "%s: cannot open '%s': %s\n", prog, outfile, strerror(errno));
                rc = 1;
            }
        }
        g_sort_ctx = &c;
        if (c.count > 1)
            qsort(c.recs, c.count, sizeof(*c.recs), sort_qcmp);
        g_sort_ctx = NULL;
        if (!rc && out != NULL) {
            for (k = 0; k < c.count; k++) {
                if (k > 0 && c.unique) {
                    /* With a key/numeric comparison, comparator==0 after sort
                       groups equal keys adjacently (qsort is not stable, but
                       equal keys are adjacent in sorted order). */
                    g_sort_ctx = &c;
                    {
                        int cmp = sort_compare_records(&c.recs[k], &c.recs[k - 1]);
                        g_sort_ctx = NULL;
                        if (cmp == 0)
                            continue;
                    }
                    /* For plain lexicographic unique, cmp==0 above also works
                       because the comparator returns 0 for equal lines. */
                }
                if (c.recs[k].len)
                    fwrite(c.recs[k].buf, 1, c.recs[k].len, out);
                fputc('\n', out);
            }
        }
        if (outfile && out && out != stdout)
            fclose(out);
        for (k = 0; k < c.count; k++)
            free(c.recs[k].buf);
        free(c.recs);
        return rc ? 1 : 0;
    }
}

/* ---------- unique (uniq) ---------- */

static size_t skip_fields(const char *s, size_t len, long long nfields)
{
    size_t i = 0;
    long long f;
    if (nfields <= 0)
        return 0;
    for (f = 0; f < nfields; f++) {
        while (i < len && (s[i] == ' ' || s[i] == '\t'))
            i++;
        while (i < len && s[i] != ' ' && s[i] != '\t')
            i++;
    }
    while (i < len && (s[i] == ' ' || s[i] == '\t'))
        i++;
    return i;
}

static int uniq_equal(const char *a, size_t alen, const char *b, size_t blen, long long skipf,
                      long long skipc, long long nchars, int ignore_case)
{
    size_t ao = skip_fields(a, alen, skipf);
    size_t bo = skip_fields(b, blen, skipf);
    size_t la, lb, i;
    if ((long long)ao < skipc)
        ao = (size_t)skipc <= alen ? (size_t)skipc : alen;
    if ((long long)bo < skipc)
        bo = (size_t)skipc <= blen ? (size_t)skipc : blen;
    if (ao > alen)
        ao = alen;
    if (bo > blen)
        bo = blen;
    la = alen - ao;
    lb = blen - bo;
    if (nchars >= 0) {
        if (la > (size_t)nchars)
            la = (size_t)nchars;
        if (lb > (size_t)nchars)
            lb = (size_t)nchars;
    }
    if (la != lb) {
        /* With -w, lengths are capped above, so unequal remainders differ. */
        if (nchars < 0)
            return 0;
        if (la != lb)
            return 0;
    }
    for (i = 0; i < la && i < lb; i++) {
        unsigned char ca = (unsigned char)a[ao + i];
        unsigned char cb = (unsigned char)b[bo + i];
        if (ignore_case) {
            ca = (unsigned char)tolower(ca);
            cb = (unsigned char)tolower(cb);
        }
        if (ca != cb)
            return 0;
    }
    return 1;
}

int cmd_unique(int argc, char **argv)
{
    int show_count = 0, only_dup = 0, only_unique = 0, ignore_case = 0, all_dup = 0;
    long long skip_fields_n = 0, skip_chars = 0, nchars = -1;
    int i, first = 1;
    const char *prog = argc > 0 ? argv[0] : "uniq";
    const char *inname = NULL;
    const char *outname = NULL;
    FILE *in = stdin;
    FILE *out = stdout;
    char *line = NULL, *prev = NULL;
    size_t cap = 0, prevcap = 0, prevlen = 0;
    int prev_has_nl = 0;
    int len;
    unsigned long long group_count = 0;
    int have_prev = 0;
    int rc = 0;
    for (i = 1; i < argc; i++) {
        const char *a = argv[i];
        int j;
        if (a[0] != '-' || a[1] == '\0')
            break;
        if (strcmp(a, "--") == 0) {
            first = i + 1;
            break;
        }
        if (strcmp(a, "--help") == 0) {
            printf("Usage: %s [-c] [-d] [-u] [input [output]]\n", prog);
            return 0;
        }
        if (a[1] == '-') {
            if (strcmp(a, "--count") == 0)
                show_count = 1;
            else if (strcmp(a, "--repeated") == 0)
                only_dup = 1;
            else if (strcmp(a, "--unique") == 0)
                only_unique = 1;
            else if (strcmp(a, "--all-repeated") == 0 || strncmp(a, "--all-repeated=", 15) == 0)
                all_dup = 1;
            else if (strcmp(a, "--ignore-case") == 0)
                ignore_case = 1;
            else {
                fprintf(stderr, "%s: unrecognized option '%s'\n", prog, a);
                return 1;
            }
            first = i + 1;
            continue;
        }
        for (j = 1; a[j]; j++) {
            char ch = a[j];
            if (ch == 'c')
                show_count = 1;
            else if (ch == 'd')
                only_dup = 1;
            else if (ch == 'u')
                only_unique = 1;
            else if (ch == 'i')
                ignore_case = 1;
            else if (ch == 'D')
                all_dup = 1;
            else if (ch == 'f' || ch == 's' || ch == 'w') {
                const char *val = NULL;
                long long v;
                if (a[j + 1])
                    val = a + j + 1;
                else if (i + 1 < argc)
                    val = argv[++i];
                if (!val || sb_parse_ll(val, &v) != 0) {
                    fprintf(stderr, "%s: invalid number '%s'\n", prog, val ? val : "");
                    return 1;
                }
                if (ch == 'f')
                    skip_fields_n = v;
                else if (ch == 's')
                    skip_chars = v;
                else
                    nchars = v;
                break;
            } else {
                fprintf(stderr, "%s: invalid option -- '%c'\n", prog, ch);
                return 1;
            }
        }
        first = i + 1;
    }
    if (first < argc)
        inname = argv[first++];
    if (first < argc)
        outname = argv[first++];
    if (first < argc) {
        fprintf(stderr, "%s: extra operand '%s'\n", prog, argv[first]);
        return 1;
    }
    if (inname && strcmp(inname, "-") != 0) {
        in = fopen(inname, "rb");
        if (!in) {
            fprintf(stderr, "%s: cannot open '%s': %s\n", prog, inname, strerror(errno));
            return 1;
        }
    }
    if (outname && strcmp(outname, "-") != 0) {
        out = fopen(outname, "wb");
        if (!out) {
            fprintf(stderr, "%s: cannot open '%s': %s\n", prog, outname, strerror(errno));
            if (in != stdin)
                fclose(in);
            return 1;
        }
    }
    while ((len = sb_read_line(in, &line, &cap)) >= 0) {
        size_t body = (size_t)len;
        int has_nl = body > 0 && line[body - 1] == '\n';
        size_t cmp_len = has_nl ? body - 1 : body;
        if (have_prev && uniq_equal(prev, prevlen, line, cmp_len, skip_fields_n, skip_chars, nchars, ignore_case)) {
            group_count++;
            if (all_dup) {
                /* print the current duplicate line as well: handled by emitting
                   prev on transition plus each repeated line immediately */
                if (show_count) {
                    /* counts with -D are unusual; fall back to deferred mode */
                } else {
                    /* Print the first of the group now if this is the second line. */
                    if (group_count == 2) {
                        fwrite(prev, 1, prevlen, out);
                        if (prev_has_nl)
                            fputc('\n', out);
                    }
                    fwrite(line, 1, (size_t)len, out);
                }
            }
            continue;
        }
        if (have_prev && !all_dup) {
            int emit = 1;
            if (only_dup && group_count < 2)
                emit = 0;
            if (only_unique && group_count != 1)
                emit = 0;
            if (emit) {
                if (show_count)
                    fprintf(out, "%7llu ", group_count);
                fwrite(prev, 1, prevlen, out);
                if (prev_has_nl || show_count)
                    fputc('\n', out);
            }
        }
        /* start new group: copy current line without its newline */
        {
            size_t need = cmp_len;
            if (need + 1 > prevcap) {
                char *np = (char *)realloc(prev, need + 1);
                if (!np) {
                    rc = 1;
                    break;
                }
                prev = np;
                prevcap = need + 1;
            }
            memcpy(prev, line, need);
            prev[need] = '\0';
            prevlen = need;
            prev_has_nl = has_nl;
            have_prev = 1;
            group_count = 1;
            if (all_dup) {
                /* lone line not printed yet */
            }
        }
    }
    if (ferror(in))
        rc = 1;
    if (have_prev && !all_dup) {
        int emit = 1;
        if (only_dup && group_count < 2)
            emit = 0;
        if (only_unique && group_count != 1)
            emit = 0;
        if (emit) {
            if (show_count)
                fprintf(out, "%7llu ", group_count);
            fwrite(prev, 1, prevlen, out);
            if (prev_has_nl || show_count)
                fputc('\n', out);
        }
    }
    free(line);
    free(prev);
    if (in != stdin)
        fclose(in);
    if (out != stdout && fclose(out) != 0)
        rc = 1;
    return rc;
}
