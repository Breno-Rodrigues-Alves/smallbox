// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Breno Rodrigues Alves
#define _POSIX_C_SOURCE 200809L
#include "smallbox.h"

#include <ctype.h>
#include <dirent.h>
#include <errno.h>
#include <grp.h>
#include <pwd.h>
#include <signal.h>
#include <stdarg.h>
#include <stdlib.h>
#include <string.h>
#include <sys/statvfs.h>
#include <sys/types.h>
#include <sys/utsname.h>
#include <time.h>
#include <unistd.h>

extern char **environ;

/* ---------- procs (ps) ---------- */

struct proc_info {
    long pid;
    long ppid;
    long pgrp;
    long session;
    long tty_nr;
    long flags;
    unsigned long long utime, stime, starttime;
    long priority;
    long nice;
    long threads;
    unsigned long long vsize;
    long rss_pages;
    long processor;
    char state;
    char comm[128];
    char cmd[1024];
    uid_t uid;
    gid_t gid;
};

static long g_ticks_per_sec = 100;
static unsigned long long g_btime = 0;
static unsigned long long g_mem_total_kb = 0;

static int read_entire_file(const char *path, char **out, size_t *len_out)
{
    FILE *fp = fopen(path, "rb");
    char *buf = NULL;
    size_t len = 0, cap = 0, n;
    if (!fp)
        return -1;
    while ((n = fread(g_buf, 1, sizeof(g_buf), fp)) > 0) {
        if (len + n + 1 > cap) {
            size_t ncap = cap ? cap : 4096;
            char *nb;
            while (ncap < len + n + 1)
                ncap *= 2;
            nb = (char *)realloc(buf, ncap);
            if (!nb) {
                free(buf);
                fclose(fp);
                return -1;
            }
            buf = nb;
            cap = ncap;
        }
        memcpy(buf + len, g_buf, n);
        len += n;
    }
    fclose(fp);
    if (!buf) {
        buf = (char *)malloc(1);
        if (!buf)
            return -1;
    }
    buf[len] = '\0';
    *out = buf;
    *len_out = len;
    return 0;
}

static void ps_load_globals(void)
{
    long hz = sysconf(_SC_CLK_TCK);
    FILE *fp;
    char *line = NULL;
    size_t cap = 0;
    int len;
    if (hz > 0)
        g_ticks_per_sec = hz;
    fp = fopen("/proc/stat", "rb");
    if (fp) {
        while ((len = sb_read_line(fp, &line, &cap)) >= 0) {
            unsigned long long v;
            if (sscanf(line, "btime %llu", &v) == 1)
                g_btime = v;
        }
        fclose(fp);
    }
    free(line);
    line = NULL;
    cap = 0;
    fp = fopen("/proc/meminfo", "rb");
    if (fp) {
        while ((len = sb_read_line(fp, &line, &cap)) >= 0) {
            unsigned long long v;
            if (sscanf(line, "MemTotal: %llu", &v) == 1)
                g_mem_total_kb = v;
        }
        fclose(fp);
    }
    free(line);
}

static void format_tty(long tty_nr, char *out, size_t n)
{
    long major_id, minor_id;
    if (tty_nr == 0) {
        snprintf(out, n, "?");
        return;
    }
    major_id = (tty_nr >> 8) & 0xfff;
    minor_id = (tty_nr & 0xff) | ((tty_nr >> 12) & 0xfff00);
    if (major_id == 136)
        snprintf(out, n, "pts/%ld", minor_id);
    else if (major_id == 4)
        snprintf(out, n, "tty%ld", minor_id);
    else if (major_id == 5)
        snprintf(out, n, "tty");
    else
        snprintf(out, n, "%ld:%ld", major_id, minor_id);
}

static void format_ticks_time(unsigned long long ticks, char *out, size_t n)
{
    unsigned long long total_sec = ticks / (unsigned long long)g_ticks_per_sec;
    unsigned long long mins = total_sec / 60;
    unsigned long long sec = total_sec % 60;
    if (mins >= 60)
        snprintf(out, n, "%llu:%02llu:%02llu", mins / 60, mins % 60, sec);
    else
        snprintf(out, n, "%llu:%02llu", mins, sec);
}

static void format_start_time(unsigned long long start_ticks, char *out, size_t n)
{
    unsigned long long epoch;
    time_t t;
    struct tm tmv;
    time_t now = time(NULL);
    if (g_btime == 0) {
        snprintf(out, n, "?");
        return;
    }
    epoch = g_btime + start_ticks / (unsigned long long)g_ticks_per_sec;
    t = (time_t)epoch;
    if (!localtime_r(&t, &tmv)) {
        snprintf(out, n, "?");
        return;
    }
    if (now - t < 86400)
        strftime(out, n, "%H:%M:%S", &tmv);
    else
        strftime(out, n, "%b%d", &tmv);
}

static int parse_proc(const char *root, long pid, struct proc_info *pi)
{
    char path[512];
    char *stat_data = NULL, *cmd_data = NULL;
    size_t stat_len = 0, cmd_len = 0;
    char *open_paren, *close_paren;
    char *tokens[64];
    int ntok = 0;
    char *save = NULL;
    char *tok;
    struct stat st;
    memset(pi, 0, sizeof(*pi));
    pi->pid = pid;
    snprintf(path, sizeof(path), "%s/%ld/stat", root, pid);
    if (read_entire_file(path, &stat_data, &stat_len) != 0)
        return -1;
    snprintf(path, sizeof(path), "%s/%ld", root, pid);
    if (stat(path, &st) == 0) {
        pi->uid = st.st_uid;
        pi->gid = st.st_gid;
    }
    open_paren = strchr(stat_data, '(');
    close_paren = strrchr(stat_data, ')');
    if (!open_paren || !close_paren || close_paren < open_paren) {
        free(stat_data);
        return -1;
    }
    {
        size_t clen = (size_t)(close_paren - open_paren - 1);
        if (clen >= sizeof(pi->comm))
            clen = sizeof(pi->comm) - 1;
        memcpy(pi->comm, open_paren + 1, clen);
        pi->comm[clen] = '\0';
    }
    tok = strtok_r(close_paren + 1, " \t\n", &save);
    while (tok && ntok < 64) {
        tokens[ntok++] = tok;
        tok = strtok_r(NULL, " \t\n", &save);
    }
    if (ntok >= 22) {
        pi->state = tokens[0][0];
        pi->ppid = strtol(tokens[1], NULL, 10);
        pi->pgrp = strtol(tokens[2], NULL, 10);
        pi->session = strtol(tokens[3], NULL, 10);
        pi->tty_nr = strtol(tokens[4], NULL, 10);
        pi->flags = strtol(tokens[6], NULL, 10);
        pi->utime = strtoull(tokens[11], NULL, 10);
        pi->stime = strtoull(tokens[12], NULL, 10);
        pi->priority = strtol(tokens[15], NULL, 10);
        pi->nice = strtol(tokens[16], NULL, 10);
        pi->threads = strtol(tokens[17], NULL, 10);
        pi->starttime = strtoull(tokens[19], NULL, 10);
        pi->vsize = strtoull(tokens[20], NULL, 10);
        pi->rss_pages = strtol(tokens[21], NULL, 10);
        if (ntok > 36)
            pi->processor = strtol(tokens[36], NULL, 10);
    }
    free(stat_data);
    snprintf(path, sizeof(path), "%s/%ld/cmdline", root, pid);
    if (read_entire_file(path, &cmd_data, &cmd_len) == 0) {
        size_t i, o = 0;
        for (i = 0; i < cmd_len && o < sizeof(pi->cmd) - 1; i++) {
            char ch = cmd_data[i] == '\0' ? ' ' : cmd_data[i];
            pi->cmd[o++] = ch;
        }
        pi->cmd[o] = '\0';
        while (o > 0 && pi->cmd[o - 1] == ' ')
            pi->cmd[--o] = '\0';
        free(cmd_data);
    }
    if (pi->cmd[0] == '\0')
        snprintf(pi->cmd, sizeof(pi->cmd), "[%s]", pi->comm);
    (void)stat_len;
    return 0;
}

static int proc_cmp(const void *a, const void *b)
{
    const struct proc_info *pa = (const struct proc_info *)a;
    const struct proc_info *pb = (const struct proc_info *)b;
    return pa->pid < pb->pid ? -1 : pa->pid > pb->pid ? 1 : 0;
}

static const char *ps_column_header(const char *tok, char *buf, size_t n)
{
    if (strcmp(tok, "pid") == 0)
        return "PID";
    if (strcmp(tok, "ppid") == 0)
        return "PPID";
    if (strcmp(tok, "pgid") == 0)
        return "PGID";
    if (strcmp(tok, "sid") == 0 || strcmp(tok, "session") == 0)
        return "SID";
    if (strcmp(tok, "tty") == 0)
        return "TTY";
    if (strcmp(tok, "time") == 0)
        return "TIME";
    if (strcmp(tok, "stime") == 0 || strcmp(tok, "lstart") == 0)
        return "STIME";
    if (strcmp(tok, "c") == 0)
        return "C";
    if (strcmp(tok, "pcpu") == 0)
        return "%CPU";
    if (strcmp(tok, "pmem") == 0)
        return "%MEM";
    if (strcmp(tok, "vsz") == 0)
        return "VSZ";
    if (strcmp(tok, "rss") == 0)
        return "RSS";
    if (strcmp(tok, "user") == 0 || strcmp(tok, "uname") == 0 || strcmp(tok, "euser") == 0 || strcmp(tok, "uid") == 0)
        return "USER";
    if (strcmp(tok, "group") == 0 || strcmp(tok, "gname") == 0 || strcmp(tok, "egroup") == 0 || strcmp(tok, "gid") == 0)
        return "GROUP";
    if (strcmp(tok, "comm") == 0)
        return "COMMAND";
    if (strcmp(tok, "cmd") == 0 || strcmp(tok, "args") == 0 || strcmp(tok, "command") == 0)
        return "CMD";
    if (strcmp(tok, "stat") == 0)
        return "STAT";
    if (strcmp(tok, "nlwp") == 0)
        return "NLWP";
    if (strcmp(tok, "pri") == 0)
        return "PRI";
    if (strcmp(tok, "nice") == 0)
        return "NI";
    if (strcmp(tok, "psr") == 0)
        return "PSR";
    snprintf(buf, n, "%s", tok);
    for (char *p = buf; *p; p++)
        *p = (char)toupper((unsigned char)*p);
    return buf;
}

static void ps_column_value(const char *tok, const struct proc_info *pi, char *out, size_t n)
{
    struct passwd *pw;
    struct group *gr;
    long page = sysconf(_SC_PAGESIZE);
    if (page <= 0)
        page = 4096;
    if (strcmp(tok, "pid") == 0)
        snprintf(out, n, "%ld", pi->pid);
    else if (strcmp(tok, "ppid") == 0)
        snprintf(out, n, "%ld", pi->ppid);
    else if (strcmp(tok, "pgid") == 0)
        snprintf(out, n, "%ld", pi->pgrp);
    else if (strcmp(tok, "sid") == 0 || strcmp(tok, "session") == 0)
        snprintf(out, n, "%ld", pi->session);
    else if (strcmp(tok, "tty") == 0) {
        format_tty(pi->tty_nr, out, n);
    } else if (strcmp(tok, "time") == 0) {
        format_ticks_time(pi->utime + pi->stime, out, n);
    } else if (strcmp(tok, "stime") == 0 || strcmp(tok, "lstart") == 0) {
        format_start_time(pi->starttime, out, n);
    } else if (strcmp(tok, "c") == 0) {
        snprintf(out, n, "%ld", pi->processor);
    } else if (strcmp(tok, "pcpu") == 0) {
        double up = 0;
        struct timespec ts;
        double start_sec, elapsed, cpu;
        if (clock_gettime(CLOCK_MONOTONIC, &ts) == 0)
            up = (double)ts.tv_sec + (double)ts.tv_nsec / 1e9;
        start_sec = (double)(pi->starttime / (unsigned long long)g_ticks_per_sec);
        (void)g_btime;
        elapsed = up - start_sec;
        if (elapsed <= 0)
            elapsed = 1;
        cpu = ((double)(pi->utime + pi->stime) / (double)g_ticks_per_sec) / elapsed * 100.0;
        snprintf(out, n, "%.1f", cpu);
    } else if (strcmp(tok, "pmem") == 0) {
        double pm = 0;
        if (g_mem_total_kb > 0)
            pm = ((double)pi->rss_pages * (double)page / 1024.0) / (double)g_mem_total_kb * 100.0;
        snprintf(out, n, "%.1f", pm);
    } else if (strcmp(tok, "vsz") == 0) {
        snprintf(out, n, "%llu", pi->vsize / 1024);
    } else if (strcmp(tok, "rss") == 0) {
        snprintf(out, n, "%ld", pi->rss_pages * (page / 1024));
    } else if (strcmp(tok, "user") == 0 || strcmp(tok, "uname") == 0 || strcmp(tok, "euser") == 0) {
        pw = getpwuid(pi->uid);
        if (pw && pw->pw_name)
            snprintf(out, n, "%s", pw->pw_name);
        else
            snprintf(out, n, "%llu", (unsigned long long)pi->uid);
    } else if (strcmp(tok, "uid") == 0) {
        snprintf(out, n, "%llu", (unsigned long long)pi->uid);
    } else if (strcmp(tok, "group") == 0 || strcmp(tok, "gname") == 0 || strcmp(tok, "egroup") == 0) {
        gr = getgrgid(pi->gid);
        if (gr && gr->gr_name)
            snprintf(out, n, "%s", gr->gr_name);
        else
            snprintf(out, n, "%llu", (unsigned long long)pi->gid);
    } else if (strcmp(tok, "gid") == 0) {
        snprintf(out, n, "%llu", (unsigned long long)pi->gid);
    } else if (strcmp(tok, "comm") == 0) {
        snprintf(out, n, "%s", pi->comm);
    } else if (strcmp(tok, "cmd") == 0 || strcmp(tok, "args") == 0 || strcmp(tok, "command") == 0) {
        snprintf(out, n, "%s", pi->cmd);
    } else if (strcmp(tok, "stat") == 0) {
        snprintf(out, n, "%c", pi->state ? pi->state : '?');
    } else if (strcmp(tok, "nlwp") == 0) {
        snprintf(out, n, "%ld", pi->threads);
    } else if (strcmp(tok, "pri") == 0) {
        snprintf(out, n, "%ld", pi->priority);
    } else if (strcmp(tok, "nice") == 0) {
        snprintf(out, n, "%ld", pi->nice);
    } else if (strcmp(tok, "psr") == 0) {
        snprintf(out, n, "%ld", pi->processor);
    } else if (strcmp(tok, "tname") == 0) {
        format_tty(pi->tty_nr, out, n);
    } else {
        snprintf(out, n, "%s", pi->cmd);
    }
}

int cmd_procs(int argc, char **argv)
{
    const char *prog = argc > 0 ? argv[0] : "ps";
    const char *format = NULL;
    int full = 0;
    long *sel_pids = NULL;
    size_t nsel = 0, selcap = 0;
    int have_uid_filter = 0;
    uid_t uid_filter = 0;
    int i;
    int seen_operand = 0;
    DIR *d;
    struct dirent *de;
    struct proc_info *procs = NULL;
    size_t count = 0, cap = 0, k;
    const char *default_fmt[] = {"pid", "tty", "time", "cmd"};
    const char *full_fmt[] = {"user", "pid", "ppid", "c", "stime", "tty", "time", "cmd"};
    const char **cols;
    int ncols;
    char *fmt_copy = NULL;
    char *fmt_tokens[32];
    int fmt_ntokens = 0;

    for (i = 1; i < argc; i++) {
        const char *a = argv[i];
        const char *p;
        int is_opt = 0;
        if (!seen_operand && a[0] != '-' && a[0] != '\0') {
            /* BSD-style: ps aux / ps ef */
            size_t L = strlen(a);
            size_t q;
            int allopt = L > 0 && L <= 6;
            for (q = 0; a[q]; q++) {
                if (!strchr("auxefjlT", a[q]))
                    allopt = 0;
            }
            if (allopt) {
                is_opt = 1;
                p = a;
            } else {
                seen_operand = 1;
                continue;
            }
        } else if (a[0] == '-' && a[1] != '\0') {
            is_opt = 1;
            p = a + 1;
            if (a[1] == '-') {
                if (strcmp(a, "--help") == 0) {
                    printf("Usage: %s [-e] [-f] [-o format] [-p pid]\n", prog);
                    free(sel_pids);
                    return 0;
                }
                if (strncmp(a, "--format=", 9) == 0) {
                    format = a + 9;
                    continue;
                }
                if (strcmp(a, "--format") == 0 && i + 1 < argc) {
                    format = argv[++i];
                    continue;
                }
                if (strcmp(a, "--all") == 0 || strcmp(a, "--every") == 0) {
                    continue;
                }
                fprintf(stderr, "%s: unrecognized option '%s'\n", prog, a);
                free(sel_pids);
                return 1;
            }
        } else {
            seen_operand = 1;
            continue;
        }
        if (!is_opt)
            continue;
        while (*p) {
            char ch = *p++;
            if (ch == 'f')
                full = 1;
            else if (ch == 'e' || ch == 'a' || ch == 'x' || ch == 'l' || ch == 'j' || ch == 'T' || ch == 'r' || ch == 'N' || ch == 'd' || ch == 's' || ch == 'v' || ch == 'w' || ch == 'y' || ch == 'H' || ch == 'L' || ch == 'm' || ch == 'k' || ch == 'q')
                ;
            else if (ch == 'o') {
                if (*p) {
                    format = p;
                    p += strlen(p);
                } else if (i + 1 < argc)
                    format = argv[++i];
                else {
                    fprintf(stderr, "%s: option requires an argument -- 'o'\n", prog);
                    free(sel_pids);
                    return 1;
                }
                break;
            } else if (ch == 'p') {
                const char *val = NULL;
                if (*p) {
                    val = p;
                    p += strlen(p);
                } else if (i + 1 < argc)
                    val = argv[++i];
                if (val) {
                    char *copy = strdup(val);
                    char *sv = NULL, *tk = strtok_r(copy, ",", &sv);
                    while (tk) {
                        long v = strtol(tk, NULL, 10);
                        if (nsel == selcap) {
                            size_t nc = selcap ? selcap * 2 : 16;
                            long *np = (long *)realloc(sel_pids, nc * sizeof(long));
                            if (!np) {
                                free(copy);
                                free(sel_pids);
                                return 1;
                            }
                            sel_pids = np;
                            selcap = nc;
                        }
                        sel_pids[nsel++] = v;
                        tk = strtok_r(NULL, ",", &sv);
                    }
                    free(copy);
                }
                break;
            } else if (ch == 'u') {
                /* -u user (GNU) or 'u' in BSD aux (followed by x) */
                if (*p && strchr("xef", *p)) {
                    /* BSD aux: ignore u */
                    continue;
                }
                if (*p) {
                    struct passwd *pw = getpwnam(p);
                    if (pw) {
                        have_uid_filter = 1;
                        uid_filter = pw->pw_uid;
                    }
                    p += strlen(p);
                } else if (i + 1 < argc && argv[i + 1][0] != '-') {
                    struct passwd *pw = getpwnam(argv[i + 1]);
                    if (pw) {
                        have_uid_filter = 1;
                        uid_filter = pw->pw_uid;
                    }
                    i++;
                }
                break;
            } else if (ch == 'U') {
                if (*p) {
                    struct passwd *pw = getpwnam(p);
                    if (pw) {
                        have_uid_filter = 1;
                        uid_filter = pw->pw_uid;
                    }
                    p += strlen(p);
                } else if (i + 1 < argc) {
                    struct passwd *pw = getpwnam(argv[++i]);
                    if (pw) {
                        have_uid_filter = 1;
                        uid_filter = pw->pw_uid;
                    }
                }
                break;
            } else if (ch == 'C') {
                if (*p)
                    p += strlen(p);
                else if (i + 1 < argc)
                    i++;
                break;
            } else {
                fprintf(stderr, "%s: invalid option -- '%c'\n", prog, ch);
                free(sel_pids);
                return 1;
            }
        }
    }

    ps_load_globals();
    d = opendir("/proc");
    if (!d) {
        fprintf(stderr, "%s: /proc: %s\n", prog, strerror(errno));
        free(sel_pids);
        return 1;
    }
    while ((de = readdir(d)) != NULL) {
        char *end = NULL;
        long pid;
        struct proc_info pi;
        if (!isdigit((unsigned char)de->d_name[0]))
            continue;
        pid = strtol(de->d_name, &end, 10);
        if (!end || *end != '\0')
            continue;
        if (parse_proc("/proc", pid, &pi) != 0)
            continue;
        if (have_uid_filter && pi.uid != uid_filter)
            continue;
        if (nsel > 0) {
            size_t s;
            int ok = 0;
            for (s = 0; s < nsel; s++) {
                if (sel_pids[s] == pid)
                    ok = 1;
            }
            if (!ok)
                continue;
        }
        if (count == cap) {
            size_t nc = cap ? cap * 2 : 64;
            struct proc_info *np = (struct proc_info *)realloc(procs, nc * sizeof(*np));
            if (!np) {
                closedir(d);
                free(procs);
                free(sel_pids);
                return 1;
            }
            procs = np;
            cap = nc;
        }
        procs[count++] = pi;
    }
    closedir(d);
    if (count > 1)
        qsort(procs, count, sizeof(*procs), proc_cmp);

    if (format) {
        char *sv = NULL, *tk;
        fmt_copy = strdup(format);
        if (!fmt_copy) {
            free(procs);
            free(sel_pids);
            return 1;
        }
        /* support "pid,comm" and "pid comm" */
        for (char *q = fmt_copy; *q; q++) {
            if (*q == ',')
                *q = ' ';
        }
        tk = strtok_r(fmt_copy, " \t", &sv);
        while (tk && fmt_ntokens < 32) {
            fmt_tokens[fmt_ntokens++] = tk;
            tk = strtok_r(NULL, " \t", &sv);
        }
        cols = (const char **)fmt_tokens;
        ncols = fmt_ntokens;
    } else if (full) {
        cols = full_fmt;
        ncols = 8;
    } else {
        cols = default_fmt;
        ncols = 4;
    }
    if (ncols == 0) {
        cols = default_fmt;
        ncols = 4;
    }
    {
        int ci;
        for (ci = 0; ci < ncols; ci++) {
            char hbuf[64];
            const char *h = ps_column_header(cols[ci], hbuf, sizeof(hbuf));
            if (ci > 0)
                putchar(' ');
            printf("%s", h);
        }
        putchar('\n');
    }
    for (k = 0; k < count; k++) {
        int ci;
        for (ci = 0; ci < ncols; ci++) {
            char val[1064];
            ps_column_value(cols[ci], &procs[k], val, sizeof(val));
            if (ci > 0)
                putchar(' ');
            printf("%s", val);
        }
        putchar('\n');
    }
    free(fmt_copy);
    free(procs);
    free(sel_pids);
    return 0;
}

/* ---------- stop (kill) ---------- */

struct sig_entry {
    const char *name;
    int num;
};

static const struct sig_entry sig_table[] = {
#ifdef SIGHUP
    {"HUP", SIGHUP},
#endif
#ifdef SIGINT
    {"INT", SIGINT},
#endif
#ifdef SIGQUIT
    {"QUIT", SIGQUIT},
#endif
#ifdef SIGILL
    {"ILL", SIGILL},
#endif
#ifdef SIGTRAP
    {"TRAP", SIGTRAP},
#endif
#ifdef SIGABRT
    {"ABRT", SIGABRT},
#endif
#ifdef SIGBUS
    {"BUS", SIGBUS},
#endif
#ifdef SIGFPE
    {"FPE", SIGFPE},
#endif
#ifdef SIGKILL
    {"KILL", SIGKILL},
#endif
#ifdef SIGUSR1
    {"USR1", SIGUSR1},
#endif
#ifdef SIGSEGV
    {"SEGV", SIGSEGV},
#endif
#ifdef SIGUSR2
    {"USR2", SIGUSR2},
#endif
#ifdef SIGPIPE
    {"PIPE", SIGPIPE},
#endif
#ifdef SIGALRM
    {"ALRM", SIGALRM},
#endif
#ifdef SIGTERM
    {"TERM", SIGTERM},
#endif
#ifdef SIGSTKFLT
    {"STKFLT", SIGSTKFLT},
#endif
#ifdef SIGCHLD
    {"CHLD", SIGCHLD},
#endif
#ifdef SIGCONT
    {"CONT", SIGCONT},
#endif
#ifdef SIGSTOP
    {"STOP", SIGSTOP},
#endif
#ifdef SIGTSTP
    {"TSTP", SIGTSTP},
#endif
#ifdef SIGTTIN
    {"TTIN", SIGTTIN},
#endif
#ifdef SIGTTOU
    {"TTOU", SIGTTOU},
#endif
#ifdef SIGURG
    {"URG", SIGURG},
#endif
#ifdef SIGXCPU
    {"XCPU", SIGXCPU},
#endif
#ifdef SIGXFSZ
    {"XFSZ", SIGXFSZ},
#endif
#ifdef SIGVTALRM
    {"VTALRM", SIGVTALRM},
#endif
#ifdef SIGPROF
    {"PROF", SIGPROF},
#endif
#ifdef SIGWINCH
    {"WINCH", SIGWINCH},
#endif
#ifdef SIGIO
    {"IO", SIGIO},
#endif
#ifdef SIGPWR
    {"PWR", SIGPWR},
#endif
#ifdef SIGSYS
    {"SYS", SIGSYS},
#endif
};

static int parse_signal(const char *s)
{
    long long v;
    char buf[32];
    size_t i, len;
    if (!s || !*s)
        return -1;
    if (sb_parse_ll(s, &v) == 0) {
        if (v < 0 || v > 64)
            return -1;
        return (int)v;
    }
    len = strlen(s);
    if (len >= sizeof(buf))
        return -1;
    for (i = 0; i < len; i++)
        buf[i] = (char)toupper((unsigned char)s[i]);
    buf[len] = '\0';
    {
        const char *name = buf;
        size_t j;
        if (strncmp(buf, "SIG", 3) == 0)
            name = buf + 3;
        for (j = 0; j < sizeof(sig_table) / sizeof(sig_table[0]); j++) {
            if (strcmp(name, sig_table[j].name) == 0)
                return sig_table[j].num;
        }
    }
    return -1;
}

static const char *signal_name(int num, char *buf, size_t n)
{
    size_t j;
    for (j = 0; j < sizeof(sig_table) / sizeof(sig_table[0]); j++) {
        if (sig_table[j].num == num)
            return sig_table[j].name;
    }
    (void)buf;
    (void)n;
    return NULL;
}

int cmd_stop(int argc, char **argv)
{
    const char *prog = argc > 0 ? argv[0] : "kill";
    int signo = SIGTERM;
    int list_mode = 0;
    int i, first = 1, rc = 0, endopts = 0;
    for (i = 1; i < argc && !endopts; i++) {
        const char *a = argv[i];
        if (a[0] != '-' || a[1] == '\0')
            break;
        if (strcmp(a, "--") == 0) {
            first = i + 1;
            endopts = 1;
            break;
        }
        if (strcmp(a, "--help") == 0) {
            printf("Usage: %s [-signal] pid...\n       %s -l [signal]\n", prog, prog);
            return 0;
        }
        if (strncmp(a, "--signal=", 9) == 0) {
            signo = parse_signal(a + 9);
            if (signo < 0) {
                fprintf(stderr, "%s: invalid signal '%s'\n", prog, a + 9);
                return 1;
            }
            first = i + 1;
            continue;
        }
        if (strcmp(a, "--signal") == 0) {
            if (i + 1 >= argc) {
                fprintf(stderr, "%s: option requires an argument -- 'signal'\n", prog);
                return 1;
            }
            signo = parse_signal(argv[++i]);
            if (signo < 0) {
                fprintf(stderr, "%s: invalid signal\n", prog);
                return 1;
            }
            first = i + 1;
            continue;
        }
        if (strcmp(a, "-l") == 0) {
            list_mode = 1;
            first = i + 1;
            continue;
        }
        if (strcmp(a, "-s") == 0 || strcmp(a, "-n") == 0) {
            if (i + 1 >= argc) {
                fprintf(stderr, "%s: option requires an argument -- '%c'\n", prog, a[1]);
                return 1;
            }
            signo = parse_signal(argv[++i]);
            if (signo < 0) {
                fprintf(stderr, "%s: invalid signal '%s'\n", prog, argv[i]);
                return 1;
            }
            first = i + 1;
            continue;
        }
        if (a[1] == 's' && a[2]) {
            signo = parse_signal(a + 2);
            if (signo < 0) {
                fprintf(stderr, "%s: invalid signal '%s'\n", prog, a + 2);
                return 1;
            }
            first = i + 1;
            continue;
        }
        /* -SIGNAL, -9, -SIGTERM */
        {
            int s = parse_signal(a + 1);
            if (s >= 0) {
                signo = s;
                first = i + 1;
                continue;
            }
        }
        fprintf(stderr, "%s: invalid option '%s'\n", prog, a);
        return 1;
    }
    if (list_mode) {
        if (first >= argc) {
            size_t j;
            for (j = 0; j < sizeof(sig_table) / sizeof(sig_table[0]); j++) {
                printf("%2d) %s%c", sig_table[j].num, sig_table[j].name,
                       (j + 1) % 8 == 0 ? '\n' : ' ');
            }
            putchar('\n');
            return 0;
        }
        for (i = first; i < argc; i++) {
            char buf[32];
            int s = parse_signal(argv[i]);
            const char *nm;
            if (s < 0) {
                fprintf(stderr, "%s: invalid signal '%s'\n", prog, argv[i]);
                rc = 1;
                continue;
            }
            nm = signal_name(s, buf, sizeof(buf));
            printf("%s\n", nm ? nm : buf);
            if (!nm)
                printf("%d\n", s);
        }
        return rc;
    }
    if (first >= argc) {
        fprintf(stderr, "Usage: %s [-signal] pid...\n", prog);
        return 1;
    }
    for (i = first; i < argc; i++) {
        long long pid;
        if (sb_parse_ll(argv[i], &pid) != 0) {
            fprintf(stderr, "%s: invalid pid '%s'\n", prog, argv[i]);
            rc = 1;
            continue;
        }
        if (kill((pid_t)pid, signo) != 0) {
            fprintf(stderr, "%s: (%s) - %s\n", prog, argv[i], strerror(errno));
            rc = 1;
        }
    }
    return rc;
}

/* ---------- sysinfo (uname) ---------- */

int cmd_sysinfo(int argc, char **argv)
{
    int show_s = 0, show_n = 0, show_r = 0, show_v = 0, show_m = 0, show_p = 0, show_i = 0, show_o = 0;
    int any = 0;
    int i, first = 1;
    const char *prog = argc > 0 ? argv[0] : "uname";
    struct utsname un;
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
            printf("Usage: %s [-a] [-s] [-n] [-r] [-v] [-m] [-p] [-i] [-o]\n", prog);
            return 0;
        }
        if (a[1] == '-') {
            if (strcmp(a, "--all") == 0) {
                show_s = show_n = show_r = show_v = show_m = show_p = show_i = show_o = 1;
                any = 1;
            } else if (strcmp(a, "--kernel-name") == 0) {
                show_s = 1; any = 1;
            } else if (strcmp(a, "--nodename") == 0) {
                show_n = 1; any = 1;
            } else if (strcmp(a, "--kernel-release") == 0) {
                show_r = 1; any = 1;
            } else if (strcmp(a, "--kernel-version") == 0) {
                show_v = 1; any = 1;
            } else if (strcmp(a, "--machine") == 0) {
                show_m = 1; any = 1;
            } else if (strcmp(a, "--processor") == 0) {
                show_p = 1; any = 1;
            } else if (strcmp(a, "--hardware-platform") == 0) {
                show_i = 1; any = 1;
            } else if (strcmp(a, "--operating-system") == 0) {
                show_o = 1; any = 1;
            } else {
                fprintf(stderr, "%s: unrecognized option '%s'\n", prog, a);
                return 1;
            }
            first = i + 1;
            continue;
        }
        for (j = 1; a[j]; j++) {
            switch (a[j]) {
            case 'a': show_s = show_n = show_r = show_v = show_m = show_p = show_i = show_o = 1; any = 1; break;
            case 's': show_s = 1; any = 1; break;
            case 'n': show_n = 1; any = 1; break;
            case 'r': show_r = 1; any = 1; break;
            case 'v': show_v = 1; any = 1; break;
            case 'm': show_m = 1; any = 1; break;
            case 'p': show_p = 1; any = 1; break;
            case 'i': show_i = 1; any = 1; break;
            case 'o': show_o = 1; any = 1; break;
            default:
                fprintf(stderr, "%s: invalid option -- '%c'\n", prog, a[j]);
                return 1;
            }
        }
        first = i + 1;
    }
    if (first < argc) {
        fprintf(stderr, "%s: extra operand '%s'\n", prog, argv[first]);
        return 1;
    }
    if (uname(&un) != 0) {
        fprintf(stderr, "%s: %s\n", prog, strerror(errno));
        return 1;
    }
    if (!any)
        show_s = 1;
    {
        int printed = 0;
#define UNAME_PRINT(expr)                                       \
    do {                                                        \
        if (printed)                                            \
            putchar(' ');                                       \
        fputs(expr, stdout);                                    \
        printed = 1;                                            \
    } while (0)
        if (show_s)
            UNAME_PRINT(un.sysname[0] ? un.sysname : "Linux");
        if (show_n)
            UNAME_PRINT(un.nodename);
        if (show_r)
            UNAME_PRINT(un.release);
        if (show_v)
            UNAME_PRINT(un.version);
        if (show_m)
            UNAME_PRINT(un.machine);
        if (show_p)
            UNAME_PRINT(un.machine);
        if (show_i)
            UNAME_PRINT(un.machine);
        if (show_o)
            UNAME_PRINT("GNU/Linux");
#undef UNAME_PRINT
    }
    putchar('\n');
    return 0;
}

/* ---------- uptime ---------- */

static int read_uptime_values(const char *path, double *up_out, double load[3])
{
    FILE *fp;
    char *line = NULL;
    size_t cap = 0;
    int have_up = 0, have_load = 0;
    load[0] = load[1] = load[2] = 0;
    *up_out = 0;
    if (path) {
        fp = fopen(path, "rb");
        if (!fp)
            return -1;
        if (sb_read_line(fp, &line, &cap) >= 0) {
            double v;
            if (sscanf(line, "%lf", &v) == 1) {
                *up_out = v;
                have_up = 1;
            }
        }
        fclose(fp);
        free(line);
        return have_up ? 0 : -1;
    }
    fp = fopen("/proc/uptime", "rb");
    if (fp) {
        if (sb_read_line(fp, &line, &cap) >= 0) {
            double v;
            if (sscanf(line, "%lf", &v) == 1) {
                *up_out = v;
                have_up = 1;
            }
        }
        fclose(fp);
    }
    free(line);
    line = NULL;
    cap = 0;
    fp = fopen("/proc/loadavg", "rb");
    if (fp) {
        if (sb_read_line(fp, &line, &cap) >= 0) {
            if (sscanf(line, "%lf %lf %lf", &load[0], &load[1], &load[2]) == 3)
                have_load = 1;
        }
        fclose(fp);
    }
    free(line);
    if (!have_up) {
        struct timespec ts;
        if (clock_gettime(CLOCK_MONOTONIC, &ts) == 0) {
            *up_out = (double)ts.tv_sec + (double)ts.tv_nsec / 1e9;
            have_up = 1;
        }
    }
    (void)have_load;
    return have_up ? 0 : -1;
}

int cmd_uptime(int argc, char **argv)
{
    int pretty = 0, since = 0;
    int i, first = 1;
    const char *prog = argc > 0 ? argv[0] : "uptime";
    const char *path = NULL;
    double up = 0;
    double load[3];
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
            printf("Usage: %s [-p] [-s] [file]\n", prog);
            return 0;
        }
        if (a[1] == '-') {
            if (strcmp(a, "--pretty") == 0)
                pretty = 1;
            else if (strcmp(a, "--since") == 0)
                since = 1;
            else {
                fprintf(stderr, "%s: unrecognized option '%s'\n", prog, a);
                return 1;
            }
            first = i + 1;
            continue;
        }
        for (j = 1; a[j]; j++) {
            if (a[j] == 'p')
                pretty = 1;
            else if (a[j] == 's')
                since = 1;
            else {
                fprintf(stderr, "%s: invalid option -- '%c'\n", prog, a[j]);
                return 1;
            }
        }
        first = i + 1;
    }
    if (first < argc)
        path = argv[first++];
    if (first < argc) {
        fprintf(stderr, "%s: extra operand '%s'\n", prog, argv[first]);
        return 1;
    }
    if (read_uptime_values(path, &up, load) != 0) {
        fprintf(stderr, "%s: cannot read uptime: %s\n", prog, strerror(errno));
        return 1;
    }
    {
        long long total_sec = (long long)up;
        long long days = total_sec / 86400;
        long long hours = (total_sec % 86400) / 3600;
        long long mins = (total_sec % 3600) / 60;
        if (since) {
            time_t boot = time(NULL) - (time_t)total_sec;
            struct tm tmv;
            char buf[64];
            if (!localtime_r(&boot, &tmv) || !strftime(buf, sizeof(buf), "%Y-%m-%d %H:%M:%S", &tmv))
                snprintf(buf, sizeof(buf), "%lld", total_sec);
            printf("%s\n", buf);
            return 0;
        }
        if (pretty) {
            printf("up");
            if (days > 0)
                printf(" %lld day%s", days, days == 1 ? "" : "s");
            if (hours > 0)
                printf(" %lld hour%s", hours, hours == 1 ? "" : "s");
            if (mins > 0 || (days == 0 && hours == 0))
                printf(" %lld minute%s", mins, mins == 1 ? "" : "s");
            putchar('\n');
            return 0;
        }
        {
            time_t now = time(NULL);
            struct tm tmv;
            char tbuf[32];
            const char *ts = "??:??:??";
            if (localtime_r(&now, &tmv) && strftime(tbuf, sizeof(tbuf), "%H:%M:%S", &tmv))
                ts = tbuf;
            printf(" %s up ", ts);
            if (days > 0)
                printf("%lld day%s, ", days, days == 1 ? "" : "s");
            if (days > 0 || hours > 0)
                printf("%lld:%02lld, ", hours, mins);
            else
                printf("%lld min, ", mins);
            printf("1 user,  load average: %.2f, %.2f, %.2f\n", load[0], load[1], load[2]);
            return 0;
        }
    }
}

/* ---------- disk (df) ---------- */

struct mount_entry {
    char *source;
    char *fstype;
    char *point;
};

static void df_unescape(char *s)
{
    char *r = s, *w = s;
    while (*r) {
        if (r[0] == '\\' && isdigit((unsigned char)r[1]) && isdigit((unsigned char)r[2]) && isdigit((unsigned char)r[3])) {
            int v = (r[1] - '0') * 64 + (r[2] - '0') * 8 + (r[3] - '0');
            *w++ = (char)v;
            r += 4;
        } else {
            *w++ = *r++;
        }
    }
    *w = '\0';
}

static unsigned long long mul_sat(unsigned long long a, unsigned long long b)
{
    if (a != 0 && b > ~0ULL / a)
        return ~0ULL;
    return a * b;
}

static void human_base(unsigned long long v, unsigned long long base, char *out, size_t n)
{
    static const char suffix[] = "KMGTPE";
    double d;
    size_t i = 0;
    if (v < base) {
        snprintf(out, n, "%llu", v);
        return;
    }
    d = (double)v;
    while (d >= (double)base && i < sizeof(suffix) - 1) {
        d /= (double)base;
        i++;
    }
    if (d < 10.0)
        snprintf(out, n, "%.1f%c", d, suffix[i > 0 ? i - 1 : 0]);
    else
        snprintf(out, n, "%.0f%c", d, suffix[i > 0 ? i - 1 : 0]);
}

struct df_opts {
    int human;
    int si;
    int inodes;
    int print_type;
    int posix;
    int total;
    int all;
    int local;
    unsigned long long unit; /* bytes per unit for non-human */
    const char *only_type;
    const char *exclude_type;
    const char *prog;
    unsigned long long tot_total, tot_used, tot_avail;
    unsigned long long tot_itotal, tot_iused, tot_ifree;
};

static void df_print_row(const char *fs, const char *type, const char *point, const struct statvfs *sv, const struct df_opts *o)
{
    unsigned long long fr = sv->f_frsize ? sv->f_frsize : sv->f_bsize;
    unsigned long long total, used, avail;
    unsigned long long pct = 0;
    if (o->inodes) {
        unsigned long long itot = (unsigned long long)sv->f_files;
        unsigned long long iused = itot >= (unsigned long long)sv->f_ffree ? itot - (unsigned long long)sv->f_ffree : 0;
        unsigned long long ifree = (unsigned long long)sv->f_ffree;
        if (iused + ifree > 0)
            pct = (iused * 100 + iused + ifree - 1) / (iused + ifree);
        printf("%s", fs);
        if (o->print_type)
            printf(" %s", type ? type : "-");
        printf(" %llu %llu %llu %llu%% %s\n", itot, iused, ifree, pct, point);
        return;
    }
    total = mul_sat((unsigned long long)sv->f_blocks, fr);
    used = mul_sat((unsigned long long)(sv->f_blocks >= sv->f_bfree ? sv->f_blocks - sv->f_bfree : 0), fr);
    avail = mul_sat((unsigned long long)sv->f_bavail, fr);
    if (used + avail > 0)
        pct = (used * 100 + used + avail - 1) / (used + avail);
    printf("%s", fs);
    if (o->print_type)
        printf(" %s", type ? type : "-");
    if (o->human) {
        char a[32], b[32], c[32];
        human_base(total, o->si ? 1000ULL : 1024ULL, a, sizeof(a));
        human_base(used, o->si ? 1000ULL : 1024ULL, b, sizeof(b));
        human_base(avail, o->si ? 1000ULL : 1024ULL, c, sizeof(c));
        printf(" %s %s %s %llu%% %s\n", a, b, c, pct, point);
    } else {
        unsigned long long u = o->unit ? o->unit : 1024;
        printf(" %llu %llu %llu %llu%% %s\n",
               (total + u - 1) / u, (used + u - 1) / u, (avail + u - 1) / u, pct, point);
    }
}

static int df_load_mounts(struct mount_entry **out, size_t *n_out)
{
    FILE *fp = fopen("/proc/self/mountinfo", "rb");
    char *line = NULL;
    size_t cap = 0;
    int len;
    struct mount_entry *arr = NULL;
    size_t count = 0, mcap = 0;
    if (!fp)
        return -1;
    while ((len = sb_read_line(fp, &line, &cap)) >= 0) {
        char *fields[32];
        int nf = 0;
        int dash = -1;
        char *save = NULL, *tok;
        int i;
        tok = strtok_r(line, " \t\n", &save);
        while (tok && nf < 32) {
            fields[nf++] = tok;
            tok = strtok_r(NULL, " \t\n", &save);
        }
        for (i = 0; i < nf; i++) {
            if (strcmp(fields[i], "-") == 0)
                dash = i;
        }
        if (dash < 5 || dash + 2 >= nf)
            continue;
        if (count == mcap) {
            size_t nc = mcap ? mcap * 2 : 32;
            struct mount_entry *np = (struct mount_entry *)realloc(arr, nc * sizeof(*np));
            if (!np)
                break;
            arr = np;
            mcap = nc;
        }
        df_unescape(fields[4]);
        df_unescape(fields[dash + 1]);
        arr[count].point = strdup(fields[4]);
        arr[count].source = strdup(fields[dash + 1]);
        arr[count].fstype = strdup(fields[dash + 2]);
        if (!arr[count].point || !arr[count].source || !arr[count].fstype) {
            free(arr[count].point);
            free(arr[count].source);
            free(arr[count].fstype);
            continue;
        }
        count++;
    }
    free(line);
    fclose(fp);
    *out = arr;
    *n_out = count;
    return 0;
}

static void df_free_mounts(struct mount_entry *arr, size_t n)
{
    size_t i;
    for (i = 0; i < n; i++) {
        free(arr[i].source);
        free(arr[i].fstype);
        free(arr[i].point);
    }
    free(arr);
}

static int df_type_skipped(const struct df_opts *o, const char *fstype)
{
    if (o->only_type && (!fstype || strcmp(fstype, o->only_type) != 0))
        return 1;
    if (o->exclude_type && fstype && strcmp(fstype, o->exclude_type) == 0)
        return 1;
    if (o->local && fstype) {
        static const char *remote[] = {"nfs", "nfs4", "cifs", "smbfs", "fuse.sshfs", "sshfs", NULL};
        int i;
        for (i = 0; remote[i]; i++) {
            if (strcmp(fstype, remote[i]) == 0)
                return 1;
        }
    }
    return 0;
}

int cmd_disk(int argc, char **argv)
{
    struct df_opts o;
    int i, first = 1, rc = 0;
    struct mount_entry *mounts = NULL;
    size_t nmounts = 0;
    const char *prog = argc > 0 ? argv[0] : "df";
    memset(&o, 0, sizeof(o));
    o.unit = 1024;
    o.prog = prog;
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
            printf("Usage: %s [-h] [-i] [-T] [path...]\n", prog);
            return 0;
        }
        if (a[1] == '-') {
            if (strcmp(a, "--human-readable") == 0)
                o.human = 1;
            else if (strcmp(a, "--si") == 0) {
                o.human = 1;
                o.si = 1;
            } else if (strcmp(a, "--inodes") == 0)
                o.inodes = 1;
            else if (strcmp(a, "--print-type") == 0)
                o.print_type = 1;
            else if (strcmp(a, "--total") == 0)
                o.total = 1;
            else if (strcmp(a, "--all") == 0)
                o.all = 1;
            else if (strcmp(a, "--local") == 0)
                o.local = 1;
            else if (strcmp(a, "--portability") == 0)
                o.posix = 1;
            else if (strncmp(a, "--block-size=", 13) == 0) {
                const char *v = a + 13;
                char *end = NULL;
                unsigned long long n = strtoull(v, &end, 10);
                unsigned long long mult = 1;
                if (end && *end) {
                    if (*end == 'K')
                        mult = 1024ULL;
                    else if (*end == 'M')
                        mult = 1024ULL * 1024ULL;
                    else if (*end == 'G')
                        mult = 1024ULL * 1024ULL * 1024ULL;
                    else if (*end == 'T')
                        mult = 1024ULL * 1024ULL * 1024ULL * 1024ULL;
                    else {
                        fprintf(stderr, "%s: invalid block size '%s'\n", prog, v);
                        return 1;
                    }
                }
                o.unit = n * mult;
                if (o.unit == 0)
                    o.unit = 1;
                o.human = 0;
            } else if (strncmp(a, "--type=", 7) == 0)
                o.only_type = a + 7;
            else if (strncmp(a, "--exclude-type=", 15) == 0)
                o.exclude_type = a + 15;
            else {
                fprintf(stderr, "%s: unrecognized option '%s'\n", prog, a);
                return 1;
            }
            first = i + 1;
            continue;
        }
        for (j = 1; a[j]; j++) {
            char ch = a[j];
            if (ch == 'h')
                o.human = 1;
            else if (ch == 'H') {
                o.human = 1;
                o.si = 1;
            } else if (ch == 'k')
                o.unit = 1024;
            else if (ch == 'm')
                o.unit = 1024ULL * 1024ULL;
            else if (ch == 'g')
                o.unit = 1024ULL * 1024ULL * 1024ULL;
            else if (ch == 'b')
                o.unit = 1;
            else if (ch == 'i')
                o.inodes = 1;
            else if (ch == 'T')
                o.print_type = 1;
            else if (ch == 'P')
                o.posix = 1;
            else if (ch == 'a')
                o.all = 1;
            else if (ch == 'l')
                o.local = 1;
            else if (ch == 't' || ch == 'x') {
                const char *val = NULL;
                if (a[j + 1])
                    val = a + j + 1;
                else if (i + 1 < argc)
                    val = argv[++i];
                if (!val) {
                    fprintf(stderr, "%s: option requires an argument -- '%c'\n", prog, ch);
                    return 1;
                }
                if (ch == 't')
                    o.only_type = val;
                else
                    o.exclude_type = val;
                break;
            } else if (ch == 'B') {
                const char *val = NULL;
                char *end = NULL;
                unsigned long long n, mult = 1;
                if (a[j + 1])
                    val = a + j + 1;
                else if (i + 1 < argc)
                    val = argv[++i];
                if (!val) {
                    fprintf(stderr, "%s: option requires an argument -- 'B'\n", prog);
                    return 1;
                }
                n = strtoull(val, &end, 10);
                if (end && *end == 'K')
                    mult = 1024ULL;
                else if (end && *end == 'M')
                    mult = 1024ULL * 1024ULL;
                else if (end && *end == 'G')
                    mult = 1024ULL * 1024ULL * 1024ULL;
                o.unit = n * mult;
                if (o.unit == 0)
                    o.unit = 1;
                break;
            } else if (ch == 's')
                ;
            else {
                fprintf(stderr, "%s: invalid option -- '%c'\n", prog, ch);
                return 1;
            }
        }
        first = i + 1;
    }
    if (df_load_mounts(&mounts, &nmounts) != 0) {
        /* Fall back to treating the operand (or ".") as a lone filesystem. */
        mounts = NULL;
        nmounts = 0;
    }
    /* Header */
    if (o.inodes) {
        printf("Filesystem");
        if (o.print_type)
            printf(" Type");
        printf(" Inodes IUsed IFree IUse%% Mounted on\n");
    } else if (o.posix) {
        printf("Filesystem");
        if (o.print_type)
            printf(" Type");
        printf(" 1024-blocks Used Available Capacity Mounted on\n");
    } else {
        printf("Filesystem");
        if (o.print_type)
            printf(" Type");
        printf(" Size Used Avail Use%% Mounted on\n");
    }
    if (first < argc) {
        int emitted = 0;
        for (i = first; i < argc; i++) {
            const char *path = argv[i];
            struct statvfs sv;
            struct mount_entry *best = NULL;
            size_t best_len = 0, m;
            char *rp;
            const char *cwd_buf = NULL;
            char cwd[4096];
            if (path[0] != '/') {
                if (getcwd(cwd, sizeof(cwd)))
                    cwd_buf = cwd;
                rp = cwd_buf ? sb_join(cwd_buf, path) : strdup(path);
            } else {
                rp = strdup(path);
            }
            const char *abs_path = rp ? rp : path;
            if (statvfs(path, &sv) != 0) {
                fprintf(stderr, "%s: %s: %s\n", prog, path, strerror(errno));
                rc = 1;
                free(rp);
                continue;
            }
            for (m = 0; m < nmounts; m++) {
                size_t pl = strlen(mounts[m].point);
                int match = 0;
                if (strcmp(mounts[m].point, "/") == 0)
                    match = abs_path[0] == '/';
                else if (strncmp(abs_path, mounts[m].point, pl) == 0 &&
                         (abs_path[pl] == '\0' || abs_path[pl] == '/'))
                    match = 1;
                if (match && pl >= best_len) {
                    best = &mounts[m];
                    best_len = pl;
                }
            }
            if (best && df_type_skipped(&o, best->fstype)) {
                free(rp);
                continue;
            }
            {
                const char *fsname = best ? best->source : path;
                const char *point = best ? best->point : path;
                unsigned long long fr = sv.f_frsize ? sv.f_frsize : sv.f_bsize;
                unsigned long long tot = mul_sat((unsigned long long)sv.f_blocks, fr);
                unsigned long long used = mul_sat((unsigned long long)(sv.f_blocks >= sv.f_bfree ? sv.f_blocks - sv.f_bfree : 0), fr);
                unsigned long long avail = mul_sat((unsigned long long)sv.f_bavail, fr);
                o.tot_total += tot;
                o.tot_used += used;
                o.tot_avail += avail;
                o.tot_itotal += (unsigned long long)sv.f_files;
                o.tot_iused += (unsigned long long)sv.f_files >= (unsigned long long)sv.f_ffree
                                   ? (unsigned long long)sv.f_files - (unsigned long long)sv.f_ffree
                                   : 0;
                o.tot_ifree += (unsigned long long)sv.f_ffree;
                df_print_row(fsname, best ? best->fstype : "-", point, &sv, &o);
                emitted++;
            }
            free(rp);
        }
        (void)emitted;
    } else {
        size_t m;
        int have_mounts = 0;
        for (m = 0; m < nmounts; m++) {
            struct statvfs sv;
            unsigned long long fr, tot, used, avail;
            if (statvfs(mounts[m].point, &sv) != 0)
                continue;
            fr = sv.f_frsize ? sv.f_frsize : sv.f_bsize;
            tot = mul_sat((unsigned long long)sv.f_blocks, fr);
            if (tot == 0 && !o.all)
                continue;
            if (df_type_skipped(&o, mounts[m].fstype))
                continue;
            used = mul_sat((unsigned long long)(sv.f_blocks >= sv.f_bfree ? sv.f_blocks - sv.f_bfree : 0), fr);
            avail = mul_sat((unsigned long long)sv.f_bavail, fr);
            o.tot_total += tot;
            o.tot_used += used;
            o.tot_avail += avail;
            o.tot_itotal += (unsigned long long)sv.f_files;
            o.tot_iused += (unsigned long long)sv.f_files >= (unsigned long long)sv.f_ffree
                               ? (unsigned long long)sv.f_files - (unsigned long long)sv.f_ffree
                               : 0;
            o.tot_ifree += (unsigned long long)sv.f_ffree;
            df_print_row(mounts[m].source, mounts[m].fstype, mounts[m].point, &sv, &o);
            have_mounts = 1;
        }
        if (!have_mounts && nmounts == 0) {
            struct statvfs sv;
            if (statvfs("/", &sv) == 0) {
                df_print_row("/", "-", "/", &sv, &o);
            } else {
                fprintf(stderr, "%s: cannot statvfs /: %s\n", prog, strerror(errno));
                rc = 1;
            }
        }
    }
    if (o.total) {
        unsigned long long pct = 0;
        if (o.inodes) {
            if (o.tot_iused + o.tot_ifree > 0)
                pct = (o.tot_iused * 100 + o.tot_iused + o.tot_ifree - 1) / (o.tot_iused + o.tot_ifree);
            printf("total %llu %llu %llu %llu%%\n", o.tot_itotal, o.tot_iused, o.tot_ifree, pct);
        } else {
            if (o.tot_used + o.tot_avail > 0)
                pct = (o.tot_used * 100 + o.tot_used + o.tot_avail - 1) / (o.tot_used + o.tot_avail);
            if (o.human) {
                char a[32], b[32], c[32];
                human_base(o.tot_total, o.si ? 1000ULL : 1024ULL, a, sizeof(a));
                human_base(o.tot_used, o.si ? 1000ULL : 1024ULL, b, sizeof(b));
                human_base(o.tot_avail, o.si ? 1000ULL : 1024ULL, c, sizeof(c));
                printf("total %s %s %s %llu%%\n", a, b, c, pct);
            } else {
                unsigned long long u = o.unit ? o.unit : 1024;
                printf("total %llu %llu %llu %llu%%\n",
                       (o.tot_total + u - 1) / u, (o.tot_used + u - 1) / u, (o.tot_avail + u - 1) / u, pct);
            }
        }
    }
    df_free_mounts(mounts, nmounts);
    return rc;
}

/* ---------- size (du) ---------- */

struct du_opts {
    int summarize;
    int all_files;
    int apparent;
    int human;
    int total_flag;
    int follow;
    int follow_cmdline;
    unsigned long long unit; /* 0 = apparent bytes when set with -b */
    int have_unit;
    long long max_depth;
    const char *prog;
    int had_error;
};

struct du_seen {
    dev_t dev;
    ino_t ino;
};

static struct du_seen *g_du_seen;
static size_t g_du_nseen, g_du_seen_cap;

static int du_seen_contains(dev_t dev, ino_t ino)
{
    size_t i;
    for (i = 0; i < g_du_nseen; i++) {
        if (g_du_seen[i].dev == dev && g_du_seen[i].ino == ino)
            return 1;
    }
    return 0;
}

static void du_seen_add(dev_t dev, ino_t ino)
{
    if (g_du_nseen == g_du_seen_cap) {
        size_t nc = g_du_seen_cap ? g_du_seen_cap * 2 : 64;
        struct du_seen *np = (struct du_seen *)realloc(g_du_seen, nc * sizeof(*np));
        if (!np)
            return;
        g_du_seen = np;
        g_du_seen_cap = nc;
    }
    g_du_seen[g_du_nseen].dev = dev;
    g_du_seen[g_du_nseen].ino = ino;
    g_du_nseen++;
}

static unsigned long long du_node_size(const struct stat *st, const struct du_opts *o)
{
    if (o->apparent) {
        /* Like GNU du -b, directories contribute no apparent size of their
           own; their apparent total is the sum of their contents. */
        if (S_ISDIR(st->st_mode))
            return 0;
        return (unsigned long long)st->st_size;
    }
    return (unsigned long long)st->st_blocks * 512ULL;
}

static void du_print_value(unsigned long long bytes, const struct du_opts *o, const char *name)
{
    if (o->human) {
        char buf[32];
        sb_human(bytes, buf, sizeof(buf));
        printf("%s\t%s\n", buf, name);
    } else if (o->have_unit) {
        unsigned long long u = o->unit ? o->unit : 1024;
        printf("%llu\t%s\n", (bytes + u - 1) / u, name);
    } else if (o->apparent) {
        printf("%llu\t%s\n", bytes, name);
    } else {
        printf("%llu\t%s\n", (bytes + 1023) / 1024, name);
    }
}

static unsigned long long du_walk(const char *path, const struct du_opts *o, int depth, int is_operand)
{
    struct stat st;
    int use_stat = o->follow || (is_operand && o->follow_cmdline);
    unsigned long long total;
    if (use_stat ? stat(path, &st) != 0 : lstat(path, &st) != 0) {
        fprintf(stderr, "%s: cannot access '%s': %s\n", o->prog, path, strerror(errno));
        ((struct du_opts *)o)->had_error = 1;
        return 0;
    }
    if (S_ISREG(st.st_mode) && st.st_nlink > 1) {
        if (du_seen_contains(st.st_dev, st.st_ino)) {
            if ((o->all_files || is_operand) && !o->summarize)
                du_print_value(0, o, path);
            return 0;
        }
        du_seen_add(st.st_dev, st.st_ino);
    }
    total = du_node_size(&st, o);
    if (S_ISDIR(st.st_mode)) {
        DIR *d = opendir(path);
        struct dirent *de;
        if (!d) {
            fprintf(stderr, "%s: cannot read directory '%s': %s\n", o->prog, path, strerror(errno));
            ((struct du_opts *)o)->had_error = 1;
            return total;
        }
        while ((de = readdir(d)) != NULL) {
            char *child;
            if (strcmp(de->d_name, ".") == 0 || strcmp(de->d_name, "..") == 0)
                continue;
            child = sb_join(path, de->d_name);
            if (!child) {
                ((struct du_opts *)o)->had_error = 1;
                continue;
            }
            total += du_walk(child, o, depth + 1, 0);
            free(child);
        }
        closedir(d);
        if (!o->summarize && (o->max_depth < 0 || depth <= o->max_depth))
            du_print_value(total, o, path);
        else if (!o->summarize && o->max_depth >= 0 && depth == o->max_depth)
            du_print_value(total, o, path);
    } else {
        if (!o->summarize && (is_operand || o->all_files))
            du_print_value(total, o, path);
    }
    return total;
}

int cmd_size(int argc, char **argv)
{
    struct du_opts o;
    int i, first = 1;
    unsigned long long grand = 0;
    int noperands;
    const char *prog = argc > 0 ? argv[0] : "du";
    memset(&o, 0, sizeof(o));
    o.max_depth = -1;
    o.prog = prog;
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
            printf("Usage: %s [-h] [-s] [-a] [-b] [-c] [path...]\n", prog);
            return 0;
        }
        if (a[1] == '-') {
            if (strcmp(a, "--summarize") == 0)
                o.summarize = 1;
            else if (strcmp(a, "--all") == 0)
                o.all_files = 1;
            else if (strcmp(a, "--apparent-size") == 0)
                o.apparent = 1;
            else if (strcmp(a, "--human-readable") == 0)
                o.human = 1;
            else if (strcmp(a, "--total") == 0)
                o.total_flag = 1;
            else if (strcmp(a, "--bytes") == 0) {
                o.apparent = 1;
                o.have_unit = 1;
                o.unit = 1;
            } else if (strcmp(a, "--kilobytes") == 0) {
                o.have_unit = 1;
                o.unit = 1024;
            } else if (strcmp(a, "--megabytes") == 0) {
                o.have_unit = 1;
                o.unit = 1024ULL * 1024ULL;
            } else if (strcmp(a, "--dereference") == 0)
                o.follow = 1;
            else if (strcmp(a, "--dereference-args") == 0)
                o.follow_cmdline = 1;
            else if (strncmp(a, "--max-depth=", 12) == 0) {
                long long v;
                if (sb_parse_ll(a + 12, &v) != 0 || v < 0) {
                    fprintf(stderr, "%s: invalid max depth '%s'\n", prog, a + 12);
                    return 1;
                }
                o.max_depth = v;
                if (v == 0)
                    o.summarize = 1;
            } else if (strncmp(a, "--block-size=", 13) == 0) {
                const char *v = a + 13;
                char *end = NULL;
                unsigned long long n = strtoull(v, &end, 10);
                unsigned long long mult = 1;
                if (end && *end == 'K')
                    mult = 1024;
                else if (end && *end == 'M')
                    mult = 1024ULL * 1024ULL;
                else if (end && *end == 'G')
                    mult = 1024ULL * 1024ULL * 1024ULL;
                o.unit = n * mult;
                o.have_unit = 1;
            } else {
                fprintf(stderr, "%s: unrecognized option '%s'\n", prog, a);
                return 1;
            }
            first = i + 1;
            continue;
        }
        for (j = 1; a[j]; j++) {
            char ch = a[j];
            if (ch == 's')
                o.summarize = 1;
            else if (ch == 'a')
                o.all_files = 1;
            else if (ch == 'b') {
                o.apparent = 1;
                o.have_unit = 1;
                o.unit = 1;
            } else if (ch == 'B') {
                o.apparent = 1;
            }             else if (ch == 'h')
                o.human = 1;
            else if (ch == 'k') {
                o.have_unit = 1;
                o.unit = 1024;
            } else if (ch == 'm') {
                o.have_unit = 1;
                o.unit = 1024ULL * 1024ULL;
            } else if (ch == 'g') {
                o.have_unit = 1;
                o.unit = 1024ULL * 1024ULL * 1024ULL;
            } else if (ch == 'c')
                o.total_flag = 1;
            else if (ch == 'L')
                o.follow = 1;
            else if (ch == 'H')
                o.follow_cmdline = 1;
            else if (ch == 'P') {
                o.follow = 0;
                o.follow_cmdline = 0;
            } else if (ch == 'S' || ch == 'x' || ch == 'd' || ch == 'l' || ch == 'q' || ch == 't' || ch == 'D')
                ;
            else {
                fprintf(stderr, "%s: invalid option -- '%c'\n", prog, ch);
                return 1;
            }
        }
        first = i + 1;
    }
    noperands = argc - first;
    g_du_nseen = 0;
    /* Dedup state persists across operands like GNU du. */
    if (noperands == 0) {
        unsigned long long t = du_walk(".", &o, 0, 1);
        grand += t;
        if (o.summarize)
            du_print_value(t, &o, ".");
    } else {
        for (i = first; i < argc; i++) {
            unsigned long long t = du_walk(argv[i], &o, 0, 1);
            grand += t;
            if (o.summarize)
                du_print_value(t, &o, argv[i]);
        }
    }
    if (o.total_flag && noperands > 1)
        du_print_value(grand, &o, "total");
    free(g_du_seen);
    g_du_seen = NULL;
    g_du_seen_cap = 0;
    g_du_nseen = 0;
    return o.had_error ? 1 : 0;
}

/* ---------- memory (free) ---------- */

static unsigned long long mem_value(const char *line, const char *key)
{
    size_t klen = strlen(key);
    if (strncmp(line, key, klen) == 0) {
        unsigned long long v;
        if (sscanf(line + klen, "%llu", &v) == 1)
            return v;
    }
    return 0;
}

static void free_human(unsigned long long kb, unsigned long long divisor, int human, char *out, size_t n)
{
    static const char *suffix[] = {"Ki", "Mi", "Gi", "Ti", "Pi", "Ei"};
    unsigned long long bytes;
    double d;
    size_t idx = 0;
    if (!human) {
        unsigned long long v = divisor == 1024 ? kb : kb * 1024ULL / divisor;
        if (divisor == 1)
            v = kb * 1024ULL;
        snprintf(out, n, "%llu", v);
        return;
    }
    bytes = kb * 1024ULL;
    d = (double)bytes;
    while (d >= 1024.0 && idx < sizeof(suffix) / sizeof(suffix[0])) {
        d /= 1024.0;
        idx++;
    }
    if (idx == 0) {
        snprintf(out, n, "%lluB", bytes);
        return;
    }
    if (d < 10.0)
        snprintf(out, n, "%.1f%s", d, suffix[idx - 1]);
    else
        snprintf(out, n, "%.0f%s", d, suffix[idx - 1]);
}

int cmd_memory(int argc, char **argv)
{
    int human = 0, show_total = 0;
    unsigned long long divisor = 1024; /* KiB */
    int i;
    const char *prog = argc > 0 ? argv[0] : "free";
    FILE *fp;
    char *line = NULL;
    size_t cap = 0;
    int len;
    unsigned long long mem_total = 0, mem_free = 0, mem_avail = 0, buffers = 0, cached = 0;
    unsigned long long sreclaim = 0, shmem = 0, swap_total = 0, swap_free = 0;
    unsigned long long buffcache, used, swap_used;
    for (i = 1; i < argc; i++) {
        const char *a = argv[i];
        int j;
        if (a[0] != '-' || a[1] == '\0')
            break;
        if (strcmp(a, "--help") == 0) {
            printf("Usage: %s [-h] [-m] [-g] [-k] [-b] [-t]\n", prog);
            return 0;
        }
        if (a[1] == '-') {
            if (strcmp(a, "--human") == 0)
                human = 1;
            else if (strcmp(a, "--mega") == 0)
                divisor = 1024ULL * 1024ULL;
            else if (strcmp(a, "--giga") == 0)
                divisor = 1024ULL * 1024ULL * 1024ULL;
            else if (strcmp(a, "--kibi") == 0)
                divisor = 1024;
            else if (strcmp(a, "--bytes") == 0)
                divisor = 1;
            else if (strcmp(a, "--total") == 0)
                show_total = 1;
            else if (strcmp(a, "--wide") == 0 || strcmp(a, "--lohi") == 0 || strcmp(a, "--si") == 0)
                ;
            else if (strncmp(a, "--seconds", 9) == 0 || strcmp(a, "--count") == 0) {
                if (!strchr(a, '=') && i + 1 < argc)
                    i++;
            } else {
                fprintf(stderr, "%s: unrecognized option '%s'\n", prog, a);
                return 1;
            }
            continue;
        }
        for (j = 1; a[j]; j++) {
            char ch = a[j];
            if (ch == 'h')
                human = 1;
            else if (ch == 'm')
                divisor = 1024ULL * 1024ULL;
            else if (ch == 'g')
                divisor = 1024ULL * 1024ULL * 1024ULL;
            else if (ch == 'k')
                divisor = 1024;
            else if (ch == 'b')
                divisor = 1;
            else if (ch == 't')
                show_total = 1;
            else if (ch == 'w' || ch == 'l' || ch == 'v' || ch == 'c' || ch == 's')
                ;
            else {
                fprintf(stderr, "%s: invalid option -- '%c'\n", prog, ch);
                return 1;
            }
        }
    }
    /* Operands: free takes none (a -s delay may follow as a number). */
    fp = fopen("/proc/meminfo", "rb");
    if (!fp) {
        fprintf(stderr, "%s: /proc/meminfo: %s\n", prog, strerror(errno));
        return 1;
    }
    while ((len = sb_read_line(fp, &line, &cap)) >= 0) {
        mem_total += mem_value(line, "MemTotal:");
        mem_free += mem_value(line, "MemFree:");
        mem_avail += mem_value(line, "MemAvailable:");
        buffers += mem_value(line, "Buffers:");
        cached += mem_value(line, "Cached:");
        sreclaim += mem_value(line, "SReclaimable:");
        shmem += mem_value(line, "Shmem:");
        swap_total += mem_value(line, "SwapTotal:");
        swap_free += mem_value(line, "SwapFree:");
    }
    fclose(fp);
    free(line);
    if (mem_total == 0 && mem_free == 0) {
        fprintf(stderr, "%s: /proc/meminfo: incomplete data\n", prog);
        return 1;
    }
    buffcache = buffers + cached + sreclaim;
    if (buffcache >= shmem)
        buffcache -= shmem;
    else
        buffcache = buffers + cached;
    used = mem_total >= mem_free + buffcache ? mem_total - mem_free - buffcache : 0;
    swap_used = swap_total >= swap_free ? swap_total - swap_free : 0;
    printf("%13s %13s %13s %13s %13s %13s\n", "total", "used", "free", "shared", "buff/cache", "available");
    {
        char a[32], b[32], c[32], d[32], e[32], f[32];
        free_human(mem_total, divisor, human, a, sizeof(a));
        free_human(used, divisor, human, b, sizeof(b));
        free_human(mem_free, divisor, human, c, sizeof(c));
        free_human(shmem, divisor, human, d, sizeof(d));
        free_human(buffcache, divisor, human, e, sizeof(e));
        free_human(mem_avail, divisor, human, f, sizeof(f));
        printf("Mem:%13s %13s %13s %13s %13s %13s\n", a, b, c, d, e, f);
    }
    {
        char a[32], b[32], c[32], d[32], e[32], f[32];
        free_human(swap_total, divisor, human, a, sizeof(a));
        free_human(swap_used, divisor, human, b, sizeof(b));
        free_human(swap_free, divisor, human, c, sizeof(c));
        free_human(0, divisor, human, d, sizeof(d));
        free_human(0, divisor, human, e, sizeof(e));
        free_human(0, divisor, human, f, sizeof(f));
        printf("Swap:%13s %13s %13s %13s %13s %13s\n", a, b, c, d, e, f);
    }
    if (show_total) {
        char a[32], b[32], c[32], d[32], e[32], f[32];
        free_human(mem_total + swap_total, divisor, human, a, sizeof(a));
        free_human(used + swap_used, divisor, human, b, sizeof(b));
        free_human(mem_free + swap_free, divisor, human, c, sizeof(c));
        free_human(shmem, divisor, human, d, sizeof(d));
        free_human(buffcache, divisor, human, e, sizeof(e));
        free_human(mem_avail, divisor, human, f, sizeof(f));
        printf("Total:%12s %13s %13s %13s %13s %13s\n", a, b, c, d, e, f);
    }
    return 0;
}

/* ---------- env ---------- */

int cmd_env(int argc, char **argv)
{
    const char *prog = argc > 0 ? argv[0] : "env";
    int clear_env = 0, null_sep = 0;
    int i, first = 1;
    const char **unset_names = NULL;
    size_t nunset = 0, unset_cap = 0;
    int seen_dashdash = 0;
    for (i = 1; i < argc; i++) {
        const char *a = argv[i];
        if (seen_dashdash)
            break;
        if (strcmp(a, "--") == 0) {
            seen_dashdash = 1;
            first = i + 1;
            continue;
        }
        if (strcmp(a, "--help") == 0) {
            printf("Usage: %s [-i] [-u name] [name=value] [command]\n", prog);
            free(unset_names);
            return 0;
        }
        if (a[0] == '-' && a[1] == '-') {
            if (strcmp(a, "--ignore-environment") == 0)
                clear_env = 1;
            else if (strcmp(a, "--unset") == 0) {
                if (i + 1 >= argc) {
                    fprintf(stderr, "%s: option requires an argument -- 'u'\n", prog);
                    free(unset_names);
                    return 1;
                }
                if (nunset == unset_cap) {
                    size_t nc = unset_cap ? unset_cap * 2 : 8;
                    const char **np = (const char **)realloc(unset_names, nc * sizeof(*np));
                    if (!np) {
                        free(unset_names);
                        return 1;
                    }
                    unset_names = np;
                    unset_cap = nc;
                }
                unset_names[nunset++] = argv[++i];
            } else if (strncmp(a, "--unset=", 8) == 0) {
                if (nunset == unset_cap) {
                    size_t nc = unset_cap ? unset_cap * 2 : 8;
                    const char **np = (const char **)realloc(unset_names, nc * sizeof(*np));
                    if (!np) {
                        free(unset_names);
                        return 1;
                    }
                    unset_names = np;
                    unset_cap = nc;
                }
                unset_names[nunset++] = a + 8;
            } else if (strcmp(a, "--null") == 0)
                null_sep = 1;
            else {
                fprintf(stderr, "%s: unrecognized option '%s'\n", prog, a);
                free(unset_names);
                return 1;
            }
            first = i + 1;
            continue;
        }
        if (a[0] == '-' && a[1] != '\0' && a[1] != '-' && !strchr(a, '=')) {
            int j;
            int consumed = 0;
            for (j = 1; a[j]; j++) {
                char ch = a[j];
                if (ch == 'i')
                    clear_env = 1;
                else if (ch == '0')
                    null_sep = 1;
                else if (ch == 'u') {
                    const char *val = NULL;
                    if (a[j + 1])
                        val = a + j + 1;
                    else if (i + 1 < argc)
                        val = argv[++i];
                    if (!val) {
                        fprintf(stderr, "%s: option requires an argument -- 'u'\n", prog);
                        free(unset_names);
                        return 1;
                    }
                    if (nunset == unset_cap) {
                        size_t nc = unset_cap ? unset_cap * 2 : 8;
                        const char **np = (const char **)realloc(unset_names, nc * sizeof(*np));
                        if (!np) {
                            free(unset_names);
                            return 1;
                        }
                        unset_names = np;
                        unset_cap = nc;
                    }
                    unset_names[nunset++] = val;
                    consumed = 1;
                    break;
                } else if (ch == '-') {
                    seen_dashdash = 1;
                    break;
                } else {
                    fprintf(stderr, "%s: invalid option -- '%c'\n", prog, ch);
                    free(unset_names);
                    return 1;
                }
            }
            (void)consumed;
            first = i + 1;
            continue;
        }
        break;
    }
    if (clear_env) {
        while (environ && environ[0]) {
            const char *eq = strchr(environ[0], '=');
            size_t nlen = eq ? (size_t)(eq - environ[0]) : strlen(environ[0]);
            char *nm = (char *)malloc(nlen + 1);
            if (!nm)
                break;
            memcpy(nm, environ[0], nlen);
            nm[nlen] = '\0';
            unsetenv(nm);
            free(nm);
        }
    }
    {
        size_t u;
        for (u = 0; u < nunset; u++)
            unsetenv(unset_names[u]);
    }
    free(unset_names);
    /* Assignments */
    while (first < argc) {
        const char *a = argv[first];
        const char *eq = strchr(a, '=');
        if (!eq || eq == a)
            break;
        {
            int valid = 1;
            const char *p;
            if (!(isalpha((unsigned char)a[0]) || a[0] == '_'))
                valid = 0;
            for (p = a + 1; p < eq; p++) {
                if (!(isalnum((unsigned char)*p) || *p == '_'))
                    valid = 0;
            }
            if (!valid)
                break;
        }
        {
            char *name = (char *)malloc((size_t)(eq - a) + 1);
            if (!name)
                return 1;
            memcpy(name, a, (size_t)(eq - a));
            name[eq - a] = '\0';
            setenv(name, eq + 1, 1);
            free(name);
        }
        first++;
    }
    if (first >= argc) {
        char **e;
        for (e = environ; e && *e; e++) {
            fputs(*e, stdout);
            putchar(null_sep ? '\0' : '\n');
        }
        return 0;
    }
    fflush(stdout);
    execvp(argv[first], &argv[first]);
    fprintf(stderr, "%s: cannot execute '%s': %s\n", prog, argv[first], strerror(errno));
    return errno == ENOENT ? 127 : 126;
}

/* ---------- user (id / whoami) ---------- */

static void print_id_name(uid_t uid, const char *fallback_name)
{
    struct passwd *pw = getpwuid(uid);
    if (pw && pw->pw_name)
        printf("(%s)", pw->pw_name);
    else if (fallback_name)
        printf("(%s)", fallback_name);
}

static void print_gid_name(gid_t gid)
{
    struct group *gr = getgrgid(gid);
    if (gr && gr->gr_name)
        printf("(%s)", gr->gr_name);
}

static int sb_add_gid(gid_t **arr, size_t *n, size_t *cap, gid_t gid)
{
    size_t i;
    for (i = 0; i < *n; i++) {
        if ((*arr)[i] == gid)
            return 0;
    }
    if (*n == *cap) {
        size_t nc = *cap ? *cap * 2 : 16;
        gid_t *np = (gid_t *)realloc(*arr, nc * sizeof(gid_t));
        if (!np)
            return -1;
        *arr = np;
        *cap = nc;
    }
    (*arr)[(*n)++] = gid;
    return 0;
}

static int sb_user_groups(const char *name, gid_t primary, gid_t **out, int *nout)
{
    gid_t *arr = NULL;
    size_t n = 0, cap = 0;
    FILE *fp;
    char *line = NULL;
    size_t lcap = 0;
    int len;
    if (sb_add_gid(&arr, &n, &cap, primary) != 0)
        return -1;
    if (name && *name) {
        fp = fopen("/etc/group", "rb");
        if (fp) {
            while ((len = sb_read_line(fp, &line, &lcap)) >= 0) {
                char *c1 = strchr(line, ':');
                char *c2, *c3, *members, *endp = NULL;
                long gv;
                int is_member = 0;
                if (!c1)
                    continue;
                c2 = strchr(c1 + 1, ':');
                if (!c2)
                    continue;
                c3 = strchr(c2 + 1, ':');
                if (!c3)
                    continue;
                gv = strtol(c2 + 1, &endp, 10);
                members = c3 + 1;
                {
                    size_t mlen = strlen(members);
                    char *p = members;
                    while (mlen > 0 && (members[mlen - 1] == '\n' || members[mlen - 1] == '\r'))
                        members[--mlen] = '\0';
                    while (*p) {
                        char *comma = strchr(p, ',');
                        size_t tlen = comma ? (size_t)(comma - p) : strlen(p);
                        if (tlen == strlen(name) && memcmp(p, name, tlen) == 0) {
                            is_member = 1;
                            break;
                        }
                        if (!comma)
                            break;
                        p = comma + 1;
                    }
                }
                if (gv == (long)primary || is_member)
                    (void)sb_add_gid(&arr, &n, &cap, (gid_t)gv);
                (void)len;
            }
            fclose(fp);
        }
    }
    free(line);
    *out = arr;
    *nout = (int)n;
    return arr ? 0 : -1;
}

int cmd_user(int argc, char **argv)
{
    const char *prog = argc > 0 ? argv[0] : "id";
    const char *base = sb_base(prog);
    int whoami_mode = strcmp(base, "whoami") == 0;
    int opt_user = 0, opt_group = 0, opt_groups = 0, opt_name = 0, opt_zero = 0, opt_real = 0;
    int i, first = 1, rc = 0;
    const char *operand = NULL;
    struct passwd *pw = NULL;
    uid_t uid;
    gid_t gid;
    char *pw_name_copy = NULL;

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
            printf("Usage: %s [-u] [-g] [-G] [-n] [user]\n", prog);
            return 0;
        }
        if (a[1] == '-') {
            if (strcmp(a, "--user") == 0)
                opt_user = 1;
            else if (strcmp(a, "--group") == 0)
                opt_group = 1;
            else if (strcmp(a, "--groups") == 0)
                opt_groups = 1;
            else if (strcmp(a, "--name") == 0)
                opt_name = 1;
            else if (strcmp(a, "--real") == 0)
                opt_real = 1;
            else if (strcmp(a, "--zero") == 0)
                opt_zero = 1;
            else {
                fprintf(stderr, "%s: unrecognized option '%s'\n", prog, a);
                return 1;
            }
            first = i + 1;
            continue;
        }
        for (j = 1; a[j]; j++) {
            switch (a[j]) {
            case 'u': opt_user = 1; break;
            case 'g': opt_group = 1; break;
            case 'G': opt_groups = 1; break;
            case 'n': opt_name = 1; break;
            case 'r': opt_real = 1; break;
            case 'z': opt_zero = 1; break;
            case 'a': opt_groups = 1; break;
            default:
                fprintf(stderr, "%s: invalid option -- '%c'\n", prog, a[j]);
                return 1;
            }
        }
        first = i + 1;
    }
    if (first < argc)
        operand = argv[first++];

    if (whoami_mode) {
        uid_t u = geteuid();
        struct passwd *p = getpwuid(u);
        if (p && p->pw_name)
            printf("%s%c", p->pw_name, opt_zero ? '\0' : '\n');
        else
            printf("%llu%c", (unsigned long long)u, opt_zero ? '\0' : '\n');
        return rc;
    }

    if (operand) {
        long long v;
        pw = getpwnam(operand);
        if (!pw && sb_parse_ll(operand, &v) == 0 && v >= 0)
            pw = getpwuid((uid_t)v);
        if (!pw) {
            fprintf(stderr, "%s: '%s': no such user\n", prog, operand);
            return 1;
        }
        uid = pw->pw_uid;
        gid = pw->pw_gid;
        pw_name_copy = strdup(pw->pw_name ? pw->pw_name : "");
    } else {
        uid = opt_real ? getuid() : geteuid();
        gid = opt_real ? getgid() : getegid();
        pw = getpwuid(uid);
        pw_name_copy = strdup(pw && pw->pw_name ? pw->pw_name : "");
    }

    if (opt_groups && !opt_user && !opt_group) {
        gid_t *groups = NULL;
        int ngroups = 0;
        int gi;
        if (pw && pw_name_copy && pw_name_copy[0]) {
            if (sb_user_groups(pw_name_copy, gid, &groups, &ngroups) != 0) {
                groups = NULL;
                ngroups = 0;
            }
        }
        if (!groups) {
            ngroups = (int)getgroups(0, NULL);
            if (ngroups < 0)
                ngroups = 0;
            groups = (gid_t *)malloc((size_t)(ngroups > 0 ? ngroups : 1) * sizeof(gid_t));
            if (groups)
                ngroups = (int)getgroups(ngroups, groups);
            if (ngroups < 0)
                ngroups = 0;
        }
        for (gi = 0; gi < ngroups; gi++) {
            if (gi > 0)
                putchar(opt_zero ? '\0' : ' ');
            if (opt_name) {
                struct group *gr = getgrgid(groups[gi]);
                if (gr && gr->gr_name)
                    printf("%s", gr->gr_name);
                else
                    printf("%llu", (unsigned long long)groups[gi]);
            } else {
                printf("%llu", (unsigned long long)groups[gi]);
            }
        }
        putchar(opt_zero ? '\0' : '\n');
        free(groups);
        free(pw_name_copy);
        return 0;
    }

    if (opt_user && !opt_group) {
        if (opt_name && pw_name_copy && pw_name_copy[0])
            printf("%s%c", pw_name_copy, opt_zero ? '\0' : '\n');
        else
            printf("%llu%c", (unsigned long long)uid, opt_zero ? '\0' : '\n');
        free(pw_name_copy);
        return 0;
    }
    if (opt_group && !opt_user) {
        if (opt_name) {
            struct group *gr = getgrgid(gid);
            if (gr && gr->gr_name)
                printf("%s%c", gr->gr_name, opt_zero ? '\0' : '\n');
            else
                printf("%llu%c", (unsigned long long)gid, opt_zero ? '\0' : '\n');
        } else {
            printf("%llu%c", (unsigned long long)gid, opt_zero ? '\0' : '\n');
        }
        free(pw_name_copy);
        return 0;
    }

    /* Default id output */
    printf("uid=%llu", (unsigned long long)uid);
    print_id_name(uid, pw_name_copy && pw_name_copy[0] ? pw_name_copy : NULL);
    printf(" gid=%llu", (unsigned long long)gid);
    print_gid_name(gid);
    {
        gid_t *groups = NULL;
        int ngroups = 0;
        int gi;
        if (pw && pw_name_copy && pw_name_copy[0]) {
            if (sb_user_groups(pw_name_copy, gid, &groups, &ngroups) != 0) {
                groups = NULL;
                ngroups = 0;
            }
        }
        if (!groups) {
            ngroups = (int)getgroups(0, NULL);
            if (ngroups < 0)
                ngroups = 0;
            groups = (gid_t *)malloc((size_t)(ngroups > 0 ? ngroups : 1) * sizeof(gid_t));
            if (groups)
                ngroups = (int)getgroups(ngroups, groups);
            if (ngroups < 0)
                ngroups = 0;
        }
        if (ngroups > 0) {
            printf(" groups=");
            for (gi = 0; gi < ngroups; gi++) {
                if (gi > 0)
                    putchar(',');
                printf("%llu", (unsigned long long)groups[gi]);
                print_gid_name(groups[gi]);
            }
        }
        free(groups);
    }
    putchar(opt_zero ? '\0' : '\n');
    free(pw_name_copy);
    return rc;
}
