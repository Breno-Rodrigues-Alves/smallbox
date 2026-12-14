// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Breno Rodrigues Alves
#define _POSIX_C_SOURCE 200809L
#include "smallbox.h"

#include <errno.h>
#include <stdlib.h>
#include <string.h>

char g_buf[8192];

const char *sb_base(const char *path)
{
    const char *slash;
    if (!path || !*path)
        return path ? path : "";
    slash = strrchr(path, '/');
    if (slash && slash[1] != '\0')
        return slash + 1;
    return path;
}

char *sb_join(const char *a, const char *b)
{
    size_t la, lb;
    int need_slash;
    char *out;
    if (!a || !*a)
        return strdup(b ? b : "");
    if (!b)
        return strdup(a);
    la = strlen(a);
    lb = strlen(b);
    need_slash = !(la > 0 && a[la - 1] == '/');
    out = (char *)malloc(la + (size_t)need_slash + lb + 1);
    if (!out)
        return NULL;
    memcpy(out, a, la);
    if (need_slash)
        out[la++] = '/';
    memcpy(out + la, b, lb + 1);
    return out;
}

int sb_mkdir_p(const char *path, mode_t mode)
{
    char *tmp;
    size_t i, len;
    struct stat st;
    if (!path || !*path)
        return -1;
    if (strcmp(path, ".") == 0)
        return 0;
    tmp = strdup(path);
    if (!tmp)
        return -1;
    len = strlen(tmp);
    while (len > 1 && tmp[len - 1] == '/')
        tmp[--len] = '\0';
    for (i = 1; i <= len; i++) {
        if (tmp[i] == '/' || tmp[i] == '\0') {
            char save = tmp[i];
            tmp[i] = '\0';
            if (tmp[0] != '\0' && strcmp(tmp, ".") != 0) {
                if (mkdir(tmp, mode) != 0 && errno != EEXIST) {
                    free(tmp);
                    return -1;
                }
            }
            tmp[i] = save;
        }
    }
    free(tmp);
    if (stat(path, &st) == 0 && S_ISDIR(st.st_mode))
        return 0;
    errno = ENOTDIR;
    return -1;
}

int sb_mkdir_parent(const char *path, mode_t mode)
{
    const char *slash;
    char *dir;
    size_t len;
    int rc;
    if (!path)
        return -1;
    slash = strrchr(path, '/');
    if (!slash || slash == path)
        return 0;
    len = (size_t)(slash - path);
    dir = (char *)malloc(len + 1);
    if (!dir)
        return -1;
    memcpy(dir, path, len);
    dir[len] = '\0';
    if (strcmp(dir, ".") == 0) {
        free(dir);
        return 0;
    }
    rc = sb_mkdir_p(dir, mode);
    free(dir);
    return rc;
}

void sb_mode_string(mode_t mode, char out[11])
{
    if (S_ISDIR(mode))
        out[0] = 'd';
    else if (S_ISLNK(mode))
        out[0] = 'l';
    else if (S_ISFIFO(mode))
        out[0] = 'p';
    else if (S_ISSOCK(mode))
        out[0] = 's';
    else if (S_ISBLK(mode))
        out[0] = 'b';
    else if (S_ISCHR(mode))
        out[0] = 'c';
    else
        out[0] = '-';
    out[1] = (mode & S_IRUSR) ? 'r' : '-';
    out[2] = (mode & S_IWUSR) ? 'w' : '-';
    out[3] = (mode & S_IXUSR) ? ((mode & S_ISUID) ? 's' : 'x') : ((mode & S_ISUID) ? 'S' : '-');
    out[4] = (mode & S_IRGRP) ? 'r' : '-';
    out[5] = (mode & S_IWGRP) ? 'w' : '-';
    out[6] = (mode & S_IXGRP) ? ((mode & S_ISGID) ? 's' : 'x') : ((mode & S_ISGID) ? 'S' : '-');
    out[7] = (mode & S_IROTH) ? 'r' : '-';
    out[8] = (mode & S_IWOTH) ? 'w' : '-';
    out[9] = (mode & S_IXOTH) ? ((mode & S_ISVTX) ? 't' : 'x') : ((mode & S_ISVTX) ? 'T' : '-');
    out[10] = '\0';
}

void sb_time_string(time_t t, char out[32])
{
    struct tm tmv;
    time_t now = time(NULL);
    const char *fmt = "%b %d %H:%M";
    if (!out)
        return;
    out[0] = '\0';
    if (!localtime_r(&t, &tmv))
        return;
    if (now - t > (time_t)15780000 || t > now + (time_t)3600)
        fmt = "%b %d  %Y";
    if (!strftime(out, 32, fmt, &tmv))
        out[0] = '\0';
}

int sb_read_line(FILE *fp, char **buf, size_t *cap)
{
    ssize_t n = getline(buf, cap, fp);
    if (n < 0)
        return -1;
    if (n > 2000000000)
        return 2000000000;
    return (int)n;
}

FILE *sb_open_input(const char *path, const char *prog)
{
    FILE *fp;
    if (!path || strcmp(path, "-") == 0)
        return stdin;
    fp = fopen(path, "rb");
    if (!fp)
        fprintf(stderr, "%s: cannot open '%s': %s\n", prog, path, strerror(errno));
    return fp;
}

int sb_close_input(FILE *fp)
{
    if (fp && fp != stdin)
        return fclose(fp);
    return 0;
}

void sb_human(unsigned long long v, char *out, size_t n)
{
    static const char suffix[] = "KMGTPE";
    double d;
    size_t i = 0;
    if (!out || n == 0)
        return;
    if (v < 1024) {
        snprintf(out, n, "%llu", v);
        return;
    }
    d = (double)v;
    while (d >= 1024.0 && i < sizeof(suffix) - 1) {
        d /= 1024.0;
        i++;
    }
    if (d < 10.0)
        snprintf(out, n, "%.1f%c", d, suffix[i > 0 ? i - 1 : 0]);
    else
        snprintf(out, n, "%.0f%c", d, suffix[i > 0 ? i - 1 : 0]);
}

int sb_parse_ll(const char *s, long long *out)
{
    char *end = NULL;
    long long v;
    if (!s || !*s)
        return -1;
    errno = 0;
    v = strtoll(s, &end, 10);
    if (errno != 0 || !end || *end != '\0')
        return -1;
    if (out)
        *out = v;
    return 0;
}

int sb_is_dir(const char *path)
{
    struct stat st;
    return path && stat(path, &st) == 0 && S_ISDIR(st.st_mode);
}

struct sb_cmd_entry {
    const char *name;
    cmd_fn_t fn;
};

static const struct sb_cmd_entry sb_cmds[] = {
    {"base64", cmd_encode},   {"bottom", cmd_bottom},
    {"cat", cmd_read},        {"chmod", cmd_perm},
    {"chown", cmd_owner},     {"clear", cmd_clear},
    {"copy", cmd_copy},       {"count", cmd_count},
    {"cp", cmd_copy},         {"cut", cmd_cut},
    {"df", cmd_disk},         {"disk", cmd_disk},
    {"du", cmd_size},         {"echo", cmd_print},
    {"encode", cmd_encode},   {"env", cmd_env},
    {"find", cmd_find},       {"free", cmd_memory},
    {"grep", cmd_find},       {"hash", cmd_hash},
    {"head", cmd_top},        {"id", cmd_user},
    {"kill", cmd_stop},       {"link", cmd_link},
    {"list", cmd_list},       {"ln", cmd_link},
    {"ls", cmd_list},         {"makedir", cmd_makedir},
    {"memory", cmd_memory},   {"mkdir", cmd_makedir},
    {"move", cmd_move},       {"mv", cmd_move},
    {"owner", cmd_owner},     {"perm", cmd_perm},
    {"print", cmd_print},     {"printf", cmd_print},
    {"procs", cmd_procs},     {"ps", cmd_procs},
    {"range", cmd_range},     {"read", cmd_read},
    {"remove", cmd_remove},   {"repeat", cmd_repeat},
    {"replace", cmd_replace}, {"rm", cmd_remove},
    {"seq", cmd_range},       {"size", cmd_size},
    {"sleep", cmd_wait},      {"sort", cmd_sort},
    {"stop", cmd_stop},       {"sysinfo", cmd_sysinfo},
    {"tail", cmd_bottom},     {"top", cmd_top},
    {"touch", cmd_touch},     {"tr", cmd_replace},
    {"uname", cmd_sysinfo},   {"uniq", cmd_unique},
    {"unique", cmd_unique},   {"uptime", cmd_uptime},
    {"user", cmd_user},       {"wait", cmd_wait},
    {"wc", cmd_count},        {"whoami", cmd_user},
    {"yes", cmd_repeat},
};

static const struct sb_cmd_entry *sb_lookup(const char *name)
{
    size_t lo = 0;
    size_t hi = sizeof(sb_cmds) / sizeof(sb_cmds[0]);
    if (!name)
        return NULL;
    while (lo < hi) {
        size_t mid = lo + (hi - lo) / 2;
        int c = strcmp(name, sb_cmds[mid].name);
        if (c == 0)
            return &sb_cmds[mid];
        if (c < 0)
            hi = mid;
        else
            lo = mid + 1;
    }
    return NULL;
}

static void sb_print_version(void)
{
    fputs("SmallBox 1.0.0 \xE2\x80\x94 Copyright (C) 2026 Breno Rodrigues Alves (GPLv3)\n", stdout);
}

static void sb_print_usage(FILE *out)
{
    size_t i;
    fputs("Usage: smallbox <command> [args...]\n", out);
    fputs("       <command> [args...]  (via symlink)\n\n", out);
    fputs("Commands:\n", out);
    for (i = 0; i < sizeof(sb_cmds) / sizeof(sb_cmds[0]); i++) {
        fprintf(out, "  %-10s", sb_cmds[i].name);
        if ((i + 1) % 4 == 0)
            fputc('\n', out);
    }
    if (sizeof(sb_cmds) % 4 != 0)
        fputc('\n', out);
    fputs("\nOptions:\n  --version, -V   print version\n  --help, -h      print this help\n", out);
}

int main(int argc, char **argv)
{
    const char *base;
    const struct sb_cmd_entry *entry = NULL;
    int eff_argc = argc;
    char **eff_argv = argv;
    int rc = 1;

    base = (argc > 0 && argv && argv[0]) ? sb_base(argv[0]) : "smallbox";
    if (!base || !*base)
        base = "smallbox";

    entry = sb_lookup(base);
    if (entry) {
        if (argc > 1 && argv[1] &&
            (strcmp(argv[1], "--version") == 0 || strcmp(argv[1], "-V") == 0)) {
            sb_print_version();
            rc = 0;
            goto done;
        }
    } else {
        if (argc < 2) {
            sb_print_usage(stderr);
            rc = 1;
            goto done;
        }
        if (strcmp(argv[1], "--version") == 0 || strcmp(argv[1], "-V") == 0) {
            sb_print_version();
            rc = 0;
            goto done;
        }
        if (strcmp(argv[1], "--help") == 0 || strcmp(argv[1], "-h") == 0 ||
            strcmp(argv[1], "help") == 0) {
            sb_print_usage(stdout);
            rc = 0;
            goto done;
        }
        entry = sb_lookup(argv[1]);
        if (!entry) {
            fprintf(stderr, "%s: unknown command '%s'\n", base, argv[1]);
            rc = 127;
            goto done;
        }
        eff_argv = argv + 1;
        eff_argc = argc - 1;
        if (eff_argc > 1 && eff_argv[1] &&
            (strcmp(eff_argv[1], "--version") == 0 || strcmp(eff_argv[1], "-V") == 0)) {
            sb_print_version();
            rc = 0;
            goto done;
        }
        if (eff_argc > 1 && eff_argv[1] &&
            (strcmp(eff_argv[1], "--help") == 0 || strcmp(eff_argv[1], "-h") == 0) &&
            strcmp(eff_argv[0], "env") != 0) {
            /* Let the command itself handle --help when it supports it;
               otherwise dispatch normally below. */
        }
    }

    rc = entry->fn(eff_argc, eff_argv);

done:
    fflush(stdout);
    return rc;
}
