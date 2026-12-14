// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Breno Rodrigues Alves
#define _POSIX_C_SOURCE 200809L
#include "smallbox.h"

#include <ctype.h>
#include <errno.h>
#include <signal.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <unistd.h>

int cmd_clear(int argc, char **argv)
{
    (void)argc;
    (void)argv;
    fputs("\033[H\033[2J\033[3J", stdout);
    return 0;
}

/* ---------- print (echo / printf) ---------- */

static int echo_escape_char(const char *s, size_t *pos, int *code, int *stop)
{
    /* s[*pos] == '\\'; advance past the escape and return byte, or -1 for \c. */
    char c = s[*pos + 1];
    *stop = 0;
    if (c == '\0') {
        *code = '\\';
        (*pos)++;
        return 0;
    }
    (*pos) += 2;
    switch (c) {
    case 'a': *code = '\a'; return 0;
    case 'b': *code = '\b'; return 0;
    case 'e': case 'E': *code = 033; return 0;
    case 'f': *code = '\f'; return 0;
    case 'n': *code = '\n'; return 0;
    case 'r': *code = '\r'; return 0;
    case 't': *code = '\t'; return 0;
    case 'v': *code = '\v'; return 0;
    case '\\': *code = '\\'; return 0;
    case '\'': *code = '\''; return 0;
    case '"': *code = '"'; return 0;
    case '?': *code = '?'; return 0;
    case 'c': *stop = 1; *code = 0; return 0;
    case 'x': {
        int v = 0, cnt = 0;
        while (cnt < 2 && isxdigit((unsigned char)s[*pos])) {
            char h = s[*pos];
            v = v * 16 + (isdigit((unsigned char)h) ? h - '0' : (tolower((unsigned char)h) - 'a' + 10));
            (*pos)++;
            cnt++;
        }
        if (cnt == 0) {
            *code = 'x';
            return 0;
        }
        *code = v;
        return 0;
    }
    case '0': case '1': case '2': case '3': case '4': case '5': case '6': case '7': {
        int v = c - '0';
        int cnt = 1;
        while (cnt < 3 && s[*pos] >= '0' && s[*pos] <= '7') {
            v = v * 8 + (s[*pos] - '0');
            (*pos)++;
            cnt++;
        }
        *code = v & 0xff;
        return 0;
    }
    default:
        *code = (unsigned char)c;
        return 0;
    }
}

static void echo_write_arg(const char *arg, int interpret, int *stopped)
{
    size_t i = 0;
    if (!interpret) {
        fputs(arg, stdout);
        return;
    }
    while (arg[i] && !*stopped) {
        if (arg[i] == '\\') {
            int code = 0, stop = 0;
            echo_escape_char(arg, &i, &code, &stop);
            if (stop) {
                *stopped = 1;
                break;
            }
            putchar(code);
        } else {
            putchar((unsigned char)arg[i]);
            i++;
        }
    }
}

static int do_echo(int argc, char **argv)
{
    const char *prog = argc > 0 ? argv[0] : "echo";
    int interpret = 0, newline = 1;
    int i = 1;
    int stopped = 0;
    int printed_any = 0;
    while (i < argc) {
        const char *a = argv[i];
        int j;
        int all = 1;
        if (strcmp(a, "--help") == 0 && i == 1) {
            printf("Usage: %s [-n] [-e] [-E] [string ...]\n", prog);
            return 0;
        }
        if (strcmp(a, "--") == 0) {
            i++;
            break;
        }
        if (a[0] != '-' || a[1] == '\0')
            break;
        for (j = 1; a[j]; j++) {
            if (a[j] != 'n' && a[j] != 'e' && a[j] != 'E')
                all = 0;
        }
        if (!all)
            break;
        for (j = 1; a[j]; j++) {
            if (a[j] == 'n')
                newline = 0;
            else if (a[j] == 'e')
                interpret = 1;
            else if (a[j] == 'E')
                interpret = 0;
        }
        i++;
    }
    for (; i < argc && !stopped; i++) {
        if (printed_any)
            putchar(' ');
        echo_write_arg(argv[i], interpret, &stopped);
        printed_any = 1;
    }
    if (newline && !stopped)
        putchar('\n');
    return 0;
}

struct printf_state {
    int argi;
    int argc;
    char **argv;
    const char *prog;
    int rc;
    int stopped;
};

static long long printf_num_arg(struct printf_state *st, const char *s, int is_unsigned, int *consumed)
{
    char *end = NULL;
    long long v;
    unsigned long long uv;
    *consumed = 0;
    if (st->argi >= st->argc || !s) {
        return 0;
    }
    *consumed = 1;
    st->argi++;
    if (s[0] == '\'' || s[0] == '"') {
        if (s[1])
            return (unsigned char)s[1];
        return 0;
    }
    errno = 0;
    if (is_unsigned) {
        /* strtoull accepts a leading '-'; negate like printf does */
        int neg = s[0] == '-';
        uv = strtoull(neg ? s + 1 : s, &end, 0);
        if (neg)
            uv = (unsigned long long)(-(long long)uv);
        if (end == s || (neg && end == s + 1)) {
            fprintf(stderr, "%s: invalid number '%s'\n", st->prog, s);
            st->rc = 1;
            return 0;
        }
        return (long long)uv;
    }
    v = strtoll(s, &end, 0);
    if (end == s) {
        fprintf(stderr, "%s: invalid number '%s'\n", st->prog, s);
        st->rc = 1;
        return 0;
    }
    return v;
}

static double printf_float_arg(struct printf_state *st, const char *s, int *consumed)
{
    char *end = NULL;
    double v;
    *consumed = 0;
    if (st->argi >= st->argc || !s)
        return 0;
    *consumed = 1;
    st->argi++;
    if (s[0] == '\'' || s[0] == '"') {
        if (s[1])
            return (unsigned char)s[1];
        return 0;
    }
    v = strtod(s, &end);
    if (end == s) {
        fprintf(stderr, "%s: invalid number '%s'\n", st->prog, s);
        st->rc = 1;
        return 0;
    }
    return v;
}

static int append_char_dyn(char **buf, size_t *len, size_t *cap, char ch)
{
    if (*len + 1 >= *cap) {
        size_t nc = *cap ? *cap * 2 : 64;
        char *nb = (char *)realloc(*buf, nc);
        if (!nb)
            return -1;
        *buf = nb;
        *cap = nc;
    }
    (*buf)[(*len)++] = ch;
    (*buf)[*len] = '\0';
    return 0;
}

static void printf_output_spec(struct printf_state *st, const char *spec_fmt, int kind, const void *val,
                               char conv_ch)
{
    /* kind: 0=signed ll, 1=unsigned ll, 2=double, 3=string, 4=int(char), 5=pointer */
    int need;
    char *out;
    (void)conv_ch;
    if (kind == 2) {
        double d = *(const double *)val;
        need = snprintf(NULL, 0, spec_fmt, d);
        if (need < 0)
            return;
        out = (char *)malloc((size_t)need + 1);
        if (!out)
            return;
        snprintf(out, (size_t)need + 1, spec_fmt, d);
        fputs(out, stdout);
        free(out);
        return;
    }
    if (kind == 3 || kind == 0) {
        const char *sval;
        char buffer_tmp[64];
        if (kind == 0) {
            snprintf(buffer_tmp, sizeof(buffer_tmp), "%lld", *(const long long *)val);
            sval = buffer_tmp;
        } else {
            sval = (const char *)val;
        }
        /* Build a '%s' version if the incoming fmt is not %s-based: for the
           signed case the caller passes the real format; handle generically. */
        if (kind == 3) {
            need = snprintf(NULL, 0, spec_fmt, sval);
            if (need < 0)
                return;
            out = (char *)malloc((size_t)need + 1);
            if (!out)
                return;
            snprintf(out, (size_t)need + 1, spec_fmt, sval);
            fputs(out, stdout);
            free(out);
            return;
        }
    }
    if (kind == 0) {
        long long v = *(const long long *)val;
        need = snprintf(NULL, 0, spec_fmt, v);
        if (need < 0)
            return;
        out = (char *)malloc((size_t)need + 1);
        if (!out)
            return;
        snprintf(out, (size_t)need + 1, spec_fmt, v);
        fputs(out, stdout);
        free(out);
        return;
    }
    if (kind == 1) {
        unsigned long long v = *(const unsigned long long *)val;
        need = snprintf(NULL, 0, spec_fmt, v);
        if (need < 0)
            return;
        out = (char *)malloc((size_t)need + 1);
        if (!out)
            return;
        snprintf(out, (size_t)need + 1, spec_fmt, v);
        fputs(out, stdout);
        free(out);
        return;
    }
    if (kind == 4) {
        int v = *(const int *)val;
        need = snprintf(NULL, 0, spec_fmt, v);
        if (need < 0)
            return;
        out = (char *)malloc((size_t)need + 2);
        if (!out)
            return;
        snprintf(out, (size_t)need + 1, spec_fmt, v);
        /* %c value 0 must still emit a NUL byte when width allows via padding:
           snprintf already stores it; fwrite the full length except terminator. */
        fwrite(out, 1, (size_t)need, stdout);
        free(out);
        return;
    }
    if (kind == 5) {
        void *ptr = *(void * const *)val;
        need = snprintf(NULL, 0, spec_fmt, ptr);
        if (need < 0)
            return;
        out = (char *)malloc((size_t)need + 1);
        if (!out)
            return;
        snprintf(out, (size_t)need + 1, spec_fmt, ptr);
        fputs(out, stdout);
        free(out);
    }
    (void)st;
}

static int do_printf(int argc, char **argv)
{
    struct printf_state st;
    const char *prog = argc > 0 ? argv[0] : "printf";
    const char *fmt;
    int first_pass = 1;
    if (argc < 2) {
        fprintf(stderr, "Usage: %s format [arguments...]\n", prog);
        return 1;
    }
    fmt = argv[1];
    memset(&st, 0, sizeof(st));
    st.argc = argc;
    st.argv = argv;
    st.argi = 2;
    st.prog = prog;

    for (;;) {
        const char *p = fmt;
        int consumed_this_pass = 0;
        if (st.stopped)
            break;
        while (*p && !st.stopped) {
            if (*p == '\\') {
                /* printf interprets backslash escapes in the format string. */
                size_t pos = (size_t)(p - fmt);
                int code = 0, stop = 0;
                echo_escape_char(fmt, &pos, &code, &stop);
                if (stop) {
                    st.stopped = 1;
                    break;
                }
                putchar(code);
                p = fmt + pos;
                continue;
            }
            if (*p != '%') {
                putchar((unsigned char)*p);
                p++;
                continue;
            }
            {
                const char *spec_start = p;
                const char *flags_start;
                char flags[32];
                char width_buf[24];
                char prec_buf[24];
                int have_width_star = 0;
                int width_val = 0, prec_val = -1;
                char conv;
                char built[80];
                p++; /* skip '%' */
                if (*p == '%') {
                    putchar('%');
                    p++;
                    continue;
                }
                if (*p == '\0') {
                    fprintf(stderr, "%s: missing format character\n", prog);
                    return 1;
                }
                flags_start = p;
                while (*p && strchr("-+ #0'", *p))
                    p++;
                {
                    size_t fl = (size_t)(p - flags_start);
                    if (fl >= sizeof(flags))
                        fl = sizeof(flags) - 1;
                    memcpy(flags, flags_start, fl);
                    flags[fl] = '\0';
                }
                width_buf[0] = '\0';
                prec_buf[0] = '\0';
                if (*p == '*') {
                    int consumed = 0;
                    long long v = printf_num_arg(&st, st.argi < st.argc ? argv[st.argi] : NULL, 0, &consumed);
                    if (consumed)
                        consumed_this_pass = 1;
                    width_val = (int)v;
                    have_width_star = 1;
                    p++;
                } else {
                    size_t wi = 0;
                    while (isdigit((unsigned char)*p) && wi < sizeof(width_buf) - 1)
                        width_buf[wi++] = *p++;
                    width_buf[wi] = '\0';
                }
                if (*p == '.') {
                    p++;
                    if (*p == '*') {
                        int consumed = 0;
                        long long v = printf_num_arg(&st, st.argi < st.argc ? argv[st.argi] : NULL, 0, &consumed);
                        if (consumed)
                            consumed_this_pass = 1;
                        prec_val = (int)v;
                        p++;
                    } else {
                        size_t pi2 = 0;
                        while (isdigit((unsigned char)*p) && pi2 < sizeof(prec_buf) - 1)
                            prec_buf[pi2++] = *p++;
                        prec_buf[pi2] = '\0';
                        if (pi2 > 0)
                            prec_val = atoi(prec_buf);
                        else
                            prec_val = 0;
                    }
                }
                /* length modifiers */
                while (*p && strchr("hljz tL", *p) && *p != ' ')
                    p++;
                if (!(conv = *p)) {
                    fprintf(stderr, "%s: missing format character\n", prog);
                    return 1;
                }
                p++;
                (void)spec_start;

                if (conv == 's' || conv == 'b') {
                    const char *arg = "";
                    int consumed = 0;
                    char *expanded = NULL;
                    size_t elen = 0, ecap = 0;
                    const char *strval;
                    char spec[80];
                    size_t si = 0;
                    if (st.argi < st.argc) {
                        arg = argv[st.argi++];
                        consumed = 1;
                    }
                    if (consumed)
                        consumed_this_pass = 1;
                    if (conv == 'b') {
                        size_t ai = 0;
                        int stop = 0;
                        /* precision truncates the argument before expansion */
                        size_t limit = prec_val >= 0 ? (size_t)prec_val : strlen(arg);
                        expanded = NULL;
                        elen = 0;
                        ecap = 0;
                        while (arg[ai] && ai < limit && !stop) {
                            if (arg[ai] == '\\') {
                                int code = 0;
                                size_t save = ai;
                                echo_escape_char(arg, &ai, &code, &stop);
                                if (stop) {
                                    st.stopped = 1;
                                    break;
                                }
                                if (append_char_dyn(&expanded, &elen, &ecap, (char)code) != 0)
                                    break;
                                (void)save;
                            } else {
                                if (append_char_dyn(&expanded, &elen, &ecap, arg[ai]) != 0)
                                    break;
                                ai++;
                            }
                        }
                        if (!expanded) {
                            expanded = (char *)malloc(1);
                            if (expanded)
                                expanded[0] = '\0';
                            elen = 0;
                        }
                        strval = expanded;
                    } else {
                        strval = arg;
                    }
                    spec[si++] = '%';
                    {
                        size_t fi;
                        for (fi = 0; flags[fi] && si < sizeof(spec) - 8; fi++)
                            spec[si++] = flags[fi];
                    }
                    if (have_width_star) {
                        int wr = width_val;
                        if (wr < 0) {
                            /* negative width means left-justify: inject '-' */
                            if (!strchr(flags, '-')) {
                                memmove(spec + 2, spec + 1, si - 1);
                                spec[1] = '-';
                                si++;
                            }
                            wr = -wr;
                        }
                        si += (size_t)snprintf(spec + si, sizeof(spec) - si, "%d", wr);
                    } else if (width_buf[0]) {
                        size_t wi;
                        for (wi = 0; width_buf[wi] && si < sizeof(spec) - 8; wi++)
                            spec[si++] = width_buf[wi];
                    }
                    if (prec_val >= 0) {
                        if (si < sizeof(spec) - 8)
                            spec[si++] = '.';
                        si += (size_t)snprintf(spec + si, sizeof(spec) - si, "%d", prec_val);
                    }
                    if (si < sizeof(spec) - 2) {
                        spec[si++] = 's';
                        spec[si] = '\0';
                    }
                    {
                        int need = snprintf(NULL, 0, spec, strval);
                        if (need >= 0) {
                            char *out = (char *)malloc((size_t)need + 1);
                            if (out) {
                                snprintf(out, (size_t)need + 1, spec, strval);
                                fwrite(out, 1, (size_t)need, stdout);
                                free(out);
                            }
                        }
                    }
                    free(expanded);
                } else if (conv == 'c') {
                    int consumed = 0;
                    const char *arg = NULL;
                    int chval = 0;
                    char spec[80];
                    size_t si = 0;
                    if (st.argi < st.argc) {
                        arg = argv[st.argi++];
                        consumed = 1;
                    }
                    if (consumed)
                        consumed_this_pass = 1;
                    if (arg && arg[0])
                        chval = (unsigned char)arg[0];
                    spec[si++] = '%';
                    {
                        size_t fi;
                        for (fi = 0; flags[fi] && si < sizeof(spec) - 8; fi++) {
                            if (flags[fi] == '0')
                                continue;
                            spec[si++] = flags[fi];
                        }
                    }
                    if (have_width_star) {
                        int wr = width_val;
                        if (wr < 0) {
                            if (!strchr(flags, '-')) {
                                memmove(spec + 2, spec + 1, si - 1);
                                spec[1] = '-';
                                si++;
                            }
                            wr = -wr;
                        }
                        si += (size_t)snprintf(spec + si, sizeof(spec) - si, "%d", wr);
                    } else if (width_buf[0]) {
                        size_t wi;
                        for (wi = 0; width_buf[wi] && si < sizeof(spec) - 8; wi++)
                            spec[si++] = width_buf[wi];
                    }
                    if (si < sizeof(spec) - 2) {
                        spec[si++] = 'c';
                        spec[si] = '\0';
                    }
                    {
                        int need = snprintf(NULL, 0, spec, chval);
                        if (need >= 0) {
                            char *out = (char *)malloc((size_t)need + 2);
                            if (out) {
                                snprintf(out, (size_t)need + 1, spec, chval);
                                fwrite(out, 1, (size_t)need, stdout);
                                free(out);
                            }
                        }
                    }
                } else if (strchr("diouxX", conv)) {
                    int is_unsigned = strchr("ouxX", conv) != NULL;
                    int consumed = 0;
                    long long sv = 0;
                    unsigned long long uv = 0;
                    char spec[80];
                    size_t si = 0;
                    if (is_unsigned) {
                        long long rv = printf_num_arg(&st, st.argi < st.argc ? argv[st.argi] : NULL, 1, &consumed);
                        uv = (unsigned long long)rv;
                    } else {
                        sv = printf_num_arg(&st, st.argi < st.argc ? argv[st.argi] : NULL, 0, &consumed);
                    }
                    if (consumed)
                        consumed_this_pass = 1;
                    spec[si++] = '%';
                    {
                        size_t fi;
                        for (fi = 0; flags[fi] && si < sizeof(spec) - 10; fi++)
                            spec[si++] = flags[fi];
                    }
                    if (have_width_star) {
                        int wr = width_val;
                        if (wr < 0) {
                            if (!strchr(flags, '-')) {
                                memmove(spec + 2, spec + 1, si - 1 + 1);
                                /* rebuild simply: prepend '-' after '%' */
                                spec[1] = '-';
                                si++;
                            }
                            wr = -wr;
                        }
                        si += (size_t)snprintf(spec + si, sizeof(spec) - si, "%d", wr);
                    } else if (width_buf[0]) {
                        size_t wi;
                        for (wi = 0; width_buf[wi] && si < sizeof(spec) - 10; wi++)
                            spec[si++] = width_buf[wi];
                    }
                    if (prec_val >= 0) {
                        if (si < sizeof(spec) - 10)
                            spec[si++] = '.';
                        si += (size_t)snprintf(spec + si, sizeof(spec) - si, "%d", prec_val);
                    }
                    if (si < sizeof(spec) - 4) {
                        spec[si++] = 'l';
                        spec[si++] = 'l';
                        spec[si++] = conv;
                        spec[si] = '\0';
                    }
                    (void)built;
                    if (is_unsigned)
                        printf_output_spec(&st, spec, 1, &uv, conv);
                    else
                        printf_output_spec(&st, spec, 0, &sv, conv);
                } else if (strchr("fFeEgGaA", conv)) {
                    int consumed = 0;
                    double dv;
                    char spec[80];
                    size_t si = 0;
                    dv = printf_float_arg(&st, st.argi < st.argc ? argv[st.argi] : NULL, &consumed);
                    if (consumed)
                        consumed_this_pass = 1;
                    spec[si++] = '%';
                    {
                        size_t fi;
                        for (fi = 0; flags[fi] && si < sizeof(spec) - 10; fi++)
                            spec[si++] = flags[fi];
                    }
                    if (have_width_star) {
                        int wr = width_val;
                        if (wr < 0) {
                            if (!strchr(flags, '-')) {
                                spec[1] = '-';
                                memmove(spec + 2, spec + 1, si - 1);
                                si++;
                            }
                            wr = -wr;
                        }
                        si += (size_t)snprintf(spec + si, sizeof(spec) - si, "%d", wr);
                    } else if (width_buf[0]) {
                        size_t wi;
                        for (wi = 0; width_buf[wi] && si < sizeof(spec) - 10; wi++)
                            spec[si++] = width_buf[wi];
                    }
                    if (prec_val >= 0) {
                        if (si < sizeof(spec) - 10)
                            spec[si++] = '.';
                        si += (size_t)snprintf(spec + si, sizeof(spec) - si, "%d", prec_val);
                    }
                    if (si < sizeof(spec) - 2) {
                        spec[si++] = conv;
                        spec[si] = '\0';
                    }
                    printf_output_spec(&st, spec, 2, &dv, conv);
                } else if (conv == 'p') {
                    int consumed = 0;
                    long long sv = printf_num_arg(&st, st.argi < st.argc ? argv[st.argi] : NULL, 1, &consumed);
                    void *ptr = (void *)(unsigned long long)sv;
                    char spec[80];
                    size_t si = 0;
                    if (consumed)
                        consumed_this_pass = 1;
                    spec[si++] = '%';
                    (void)width_buf;
                    (void)have_width_star;
                    (void)width_val;
                    if (si < sizeof(spec) - 2) {
                        spec[si++] = 'p';
                        spec[si] = '\0';
                    }
                    printf_output_spec(&st, spec, 5, &ptr, conv);
                } else {
                    fprintf(stderr, "%s: invalid conversion '%c'\n", prog, conv);
                    return 1;
                }
            }
        }
        first_pass = 0;
        (void)first_pass;
        if (st.stopped)
            break;
        if (st.argi < st.argc && consumed_this_pass)
            continue;
        break;
    }
    return st.rc;
}

int cmd_print(int argc, char **argv)
{
    const char *base = argc > 0 ? sb_base(argv[0]) : "echo";
    if (strcmp(base, "printf") == 0)
        return do_printf(argc, argv);
    return do_echo(argc, argv);
}

/* ---------- clear ---------- */

/* cmd_clear is defined at the top of this file. */

/* ---------- repeat (yes) ---------- */

int cmd_repeat(int argc, char **argv)
{
    const char *prog = argc > 0 ? argv[0] : "yes";
    char *msg = NULL;
    size_t msg_len = 0, msg_cap = 0;
    int i;
    (void)signal(SIGPIPE, SIG_DFL);
    if (argc == 2 && strcmp(argv[1], "--help") == 0) {
        printf("Usage: %s [string ...]\n", prog);
        return 0;
    }
    if (argc < 2) {
        fputs("y\n", stdout);
        msg = NULL;
    } else {
        for (i = 1; i < argc; i++) {
            size_t len = strlen(argv[i]);
            if (msg_len + len + 2 > msg_cap) {
                size_t nc = (msg_len + len + 2) * 2 + 64;
                char *nm = (char *)realloc(msg, nc);
                if (!nm) {
                    free(msg);
                    return 1;
                }
                msg = nm;
                msg_cap = nc;
            }
            if (i > 1)
                msg[msg_len++] = ' ';
            memcpy(msg + msg_len, argv[i], len);
            msg_len += len;
            msg[msg_len] = '\0';
        }
    }
    for (;;) {
        if (msg) {
            fwrite(msg, 1, msg_len, stdout);
            putchar('\n');
        } else {
            fputs("y\n", stdout);
        }
        if (ferror(stdout)) {
            free(msg);
            return 1;
        }
    }
}

/* ---------- wait (sleep) ---------- */

int cmd_wait(int argc, char **argv)
{
    const char *prog = argc > 0 ? argv[0] : "sleep";
    double total = 0;
    int have = 0;
    int i;
    int infinite = 0;
    for (i = 1; i < argc; i++) {
        const char *a = argv[i];
        char *end = NULL;
        double v;
        double mult = 1.0;
        size_t len;
        if (argc == 2 && strcmp(a, "--help") == 0) {
            printf("Usage: %s seconds...\n", prog);
            return 0;
        }
        if (strcmp(a, "--") == 0)
            continue;
        len = strlen(a);
        if ((len == 3 && strcasecmp(a, "inf") == 0) || (len == 8 && strcasecmp(a, "infinity") == 0)) {
            infinite = 1;
            have = 1;
            continue;
        }
        v = strtod(a, &end);
        if (end == a) {
            fprintf(stderr, "%s: invalid time interval '%s'\n", prog, a);
            return 1;
        }
        if (v < 0) {
            fprintf(stderr, "%s: invalid time interval '%s'\n", prog, a);
            return 1;
        }
        if (*end) {
            if (end[1] != '\0') {
                fprintf(stderr, "%s: invalid time interval '%s'\n", prog, a);
                return 1;
            }
            switch (*end) {
            case 's': case 'S': mult = 1.0; break;
            case 'm': case 'M': mult = 60.0; break;
            case 'h': case 'H': mult = 3600.0; break;
            case 'd': case 'D': mult = 86400.0; break;
            default:
                fprintf(stderr, "%s: invalid time interval '%s'\n", prog, a);
                return 1;
            }
        }
        total += v * mult;
        have = 1;
    }
    if (!have) {
        fprintf(stderr, "Usage: %s seconds...\n", prog);
        return 1;
    }
    if (infinite) {
        for (;;)
            pause();
    }
    while (total > 0) {
        double chunk = total > 1.0 ? 1.0 : total;
        struct timespec req, rem;
        req.tv_sec = (time_t)chunk;
        req.tv_nsec = (long)((chunk - (double)req.tv_sec) * 1e9);
        if (req.tv_nsec < 0)
            req.tv_nsec = 0;
        if (req.tv_nsec >= 1000000000L) {
            req.tv_sec += 1;
            req.tv_nsec -= 1000000000L;
        }
        while (nanosleep(&req, &rem) != 0) {
            if (errno != EINTR)
                break;
            req = rem;
        }
        total -= chunk;
        if (errno != EINTR && chunk == total)
            break;
    }
    return 0;
}

/* ---------- range (seq) ---------- */

static int seq_is_integer(const char *s)
{
    const char *p = s;
    if (*p == '+' || *p == '-')
        p++;
    if (!*p)
        return 0;
    while (*p) {
        if (!isdigit((unsigned char)*p))
            return 0;
        p++;
    }
    return 1;
}

static int seq_decimals(const char *s)
{
    const char *dot = strchr(s, '.');
    const char *p;
    int n = 0;
    if (!dot)
        return 0;
    for (p = dot + 1; isdigit((unsigned char)*p); p++)
        n++;
    return n;
}

static int seq_format_is_double(const char *fmt)
{
    const char *p;
    if (!fmt)
        return 0;
    for (p = fmt; *p; p++) {
        if (*p == '%') {
            char c;
            p++;
            if (*p == '%')
                continue;
            while (*p && strchr("-+ #0'", *p))
                p++;
            while (*p && (isdigit((unsigned char)*p) || *p == '*'))
                p++;
            if (*p == '.') {
                p++;
                while (*p && (isdigit((unsigned char)*p) || *p == '*'))
                    p++;
            }
            while (*p && strchr("hljz tL", *p) && *p != ' ')
                p++;
            c = *p;
            if (c && strchr("fFeEgGaA", c))
                return 1;
            return 0;
        }
    }
    return 0;
}

static int seq_format_has_conversion(const char *fmt)
{
    const char *p;
    if (!fmt)
        return 0;
    for (p = fmt; *p; p++) {
        if (*p == '%') {
            p++;
            if (*p == '%')
                continue;
            return 1;
        }
    }
    return 0;
}

int cmd_range(int argc, char **argv)
{
    const char *prog = argc > 0 ? argv[0] : "seq";
    const char *sep = "\n";
    const char *format = NULL;
    int equal_width = 0;
    int i, first = 1;
    const char *ops[3];
    int nops = 0;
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
            printf("Usage: %s [-w] [-f format] [-s sep] [first [increment]] last\n", prog);
            return 0;
        }
        /* negative number operand */
        if (seq_is_integer(a) || (a[0] == '-' && isdigit((unsigned char)a[1]))) {
            break;
        }
        if (a[1] == '-') {
            if (strcmp(a, "--equal-width") == 0)
                equal_width = 1;
            else if (strncmp(a, "--separator=", 12) == 0)
                sep = a + 12;
            else if (strcmp(a, "--separator") == 0) {
                if (i + 1 >= argc) {
                    fprintf(stderr, "%s: option requires an argument -- 's'\n", prog);
                    return 1;
                }
                sep = argv[++i];
            } else if (strncmp(a, "--format=", 9) == 0)
                format = a + 9;
            else if (strcmp(a, "--format") == 0) {
                if (i + 1 >= argc) {
                    fprintf(stderr, "%s: option requires an argument -- 'f'\n", prog);
                    return 1;
                }
                format = argv[++i];
            } else {
                fprintf(stderr, "%s: unrecognized option '%s'\n", prog, a);
                return 1;
            }
            first = i + 1;
            continue;
        }
        for (j = 1; a[j]; j++) {
            char ch = a[j];
            const char *val = NULL;
            if (ch == 'w') {
                equal_width = 1;
                continue;
            }
            if (ch == 's' || ch == 'f') {
                if (a[j + 1])
                    val = a + j + 1;
                else if (i + 1 < argc)
                    val = argv[++i];
                if (!val) {
                    fprintf(stderr, "%s: option requires an argument -- '%c'\n", prog, ch);
                    return 1;
                }
                if (ch == 's')
                    sep = val;
                else
                    format = val;
                break;
            }
            fprintf(stderr, "%s: invalid option -- '%c'\n", prog, ch);
            return 1;
        }
        first = i + 1;
    }
    while (first < argc && nops < 3) {
        ops[nops++] = argv[first++];
    }
    if (first < argc) {
        fprintf(stderr, "%s: extra operand '%s'\n", prog, argv[first]);
        return 1;
    }
    if (nops == 0) {
        fprintf(stderr, "Usage: %s [first [increment]] last\n", prog);
        return 1;
    }
    if (format && !seq_format_has_conversion(format)) {
        fprintf(stderr, "%s: format '%s' has no conversion\n", prog, format);
        return 1;
    }
    {
        int all_int = 1;
        int k;
        for (k = 0; k < nops; k++) {
            if (!seq_is_integer(ops[k]))
                all_int = 0;
        }
        if (format && seq_format_is_double(format))
            all_int = 0;
        if (all_int) {
            long long firstv = 1, incv = 1, lastv;
            long long vals[3];
            int printed = 0;
            int width = 0;
            for (k = 0; k < nops; k++) {
                if (sb_parse_ll(ops[k], &vals[k]) != 0) {
                    fprintf(stderr, "%s: invalid number '%s'\n", prog, ops[k]);
                    return 1;
                }
            }
            if (nops == 1) {
                firstv = 1;
                incv = 1;
                lastv = vals[0];
            } else if (nops == 2) {
                firstv = vals[0];
                lastv = vals[1];
                incv = firstv <= lastv ? 1 : -1;
            } else {
                firstv = vals[0];
                incv = vals[1];
                lastv = vals[2];
            }
            if (incv == 0) {
                fprintf(stderr, "%s: increment must not be zero\n", prog);
                return 1;
            }
            if (equal_width && !format) {
                const char *fa = nops == 1 ? ops[0] : ops[0];
                const char *la = ops[nops - 1];
                size_t wa = strlen(fa), wb = strlen(la);
                size_t w = wa > wb ? wa : wb;
                if (nops == 1) {
                    /* seq -w 10 pads to width of 10 itself */
                    w = wb;
                    (void)fa;
                }
                width = (int)w;
            }
            {
                long long v = firstv;
                for (;;) {
                    if (printed)
                        fputs(sep, stdout);
                    if (format) {
                        printf(format, v);
                    } else if (equal_width && width > 0) {
                        printf("%0*lld", width, v);
                    } else {
                        printf("%lld", v);
                    }
                    printed = 1;
                    if (incv > 0) {
                        if (v >= lastv)
                            break;
                        if (v > lastv - incv && incv > 0) {
                            /* next would overflow past last; loop condition handles */
                        }
                        v += incv;
                        if (v < firstv)
                            break;
                    } else {
                        if (v <= lastv)
                            break;
                        v += incv;
                        if (v > firstv)
                            break;
                    }
                }
                if (printed)
                    putchar('\n');
            }
            return 0;
        }
        /* Floating point mode */
        {
            double firstv = 1, incv = 1, lastv;
            double vals[3];
            int decs = 0;
            int printed = 0;
            double v;
            for (k = 0; k < nops; k++) {
                char *end = NULL;
                vals[k] = strtod(ops[k], &end);
                if (end == ops[k] || *end != '\0') {
                    fprintf(stderr, "%s: invalid number '%s'\n", prog, ops[k]);
                    return 1;
                }
                {
                    int dsum = seq_decimals(ops[k]);
                    if (dsum > decs)
                        decs = dsum;
                }
            }
            if (nops == 1) {
                firstv = 1;
                incv = 1;
                lastv = vals[0];
            } else if (nops == 2) {
                firstv = vals[0];
                lastv = vals[1];
                incv = firstv <= lastv ? 1 : -1;
            } else {
                firstv = vals[0];
                incv = vals[1];
                lastv = vals[2];
            }
            if (incv == 0) {
                fprintf(stderr, "%s: increment must not be zero\n", prog);
                return 1;
            }
            v = firstv;
            for (;;) {
                double tol = 1e-9 * (1.0 + (lastv < 0 ? -lastv : lastv) + (v < 0 ? -v : v));
                int in_range = incv > 0 ? v <= lastv + tol : v >= lastv - tol;
                if (!in_range)
                    break;
                if (printed)
                    fputs(sep, stdout);
                if (format) {
                    printf(format, v);
                } else if (equal_width) {
                    char numbuf[64];
                    int len;
                    snprintf(numbuf, sizeof(numbuf), "%.*f", decs, v);
                    len = (int)strlen(numbuf);
                    {
                        const char *fa = ops[0];
                        const char *la = ops[nops - 1];
                        int w = (int)(strlen(fa) > strlen(la) ? strlen(fa) : strlen(la));
                        if (nops == 1)
                            w = (int)strlen(la);
                        if (w > len) {
                            int pad = w - len;
                            if (numbuf[0] == '-') {
                                putchar('-');
                                while (pad-- > 0)
                                    putchar('0');
                                fputs(numbuf + 1, stdout);
                            } else {
                                while (pad-- > 0)
                                    putchar('0');
                                fputs(numbuf, stdout);
                            }
                        } else {
                            fputs(numbuf, stdout);
                        }
                    }
                } else {
                    printf("%.*f", decs, v);
                }
                printed = 1;
                v += incv;
            }
            if (printed)
                putchar('\n');
            return 0;
        }
    }
}
