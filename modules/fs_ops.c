// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Breno Rodrigues Alves
#define _POSIX_C_SOURCE 200809L
#include "smallbox.h"

#include <ctype.h>
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <grp.h>
#include <pwd.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

static int fs_err(const char *prog, const char *path, const char *what)
{
    fprintf(stderr, "%s: %s '%s': %s\n", prog, what, path ? path : "", strerror(errno));
    return 1;
}

static int cmp_str(const void *a, const void *b_)
{
    const char * const *sa = (const char * const *)a;
    const char * const *sb = (const char * const *)b_;
    return strcmp(*sa, *sb);
}

static int ask_yes(const char *prog, const char *path)
{
    int c;
    fprintf(stderr, "%s: remove '%s'? ", prog, path);
    fflush(stderr);
    c = getchar();
    if (c != EOF) {
        int d;
        while ((d = getchar()) != '\n' && d != EOF)
            ;
        return c == 'y' || c == 'Y';
    }
    return 0;
}

static int remove_recursive(const char *path, int verbose, const char *prog)
{
    struct stat st;
    if (lstat(path, &st) != 0)
        return fs_err(prog, path, "cannot remove");
    if (S_ISDIR(st.st_mode)) {
        DIR *d = opendir(path);
        struct dirent *de;
        int rc = 0;
        if (!d)
            return fs_err(prog, path, "cannot open directory");
        while ((de = readdir(d)) != NULL) {
            char *child;
            if (strcmp(de->d_name, ".") == 0 || strcmp(de->d_name, "..") == 0)
                continue;
            child = sb_join(path, de->d_name);
            if (!child || remove_recursive(child, verbose, prog) != 0)
                rc = 1;
            free(child);
        }
        closedir(d);
        if (rmdir(path) != 0) {
            fs_err(prog, path, "failed to remove directory");
            return 1;
        }
        if (verbose)
            printf("removed directory '%s'\n", path);
        return rc;
    }
    if (unlink(path) != 0)
        return fs_err(prog, path, "cannot remove");
    if (verbose)
        printf("removed '%s'\n", path);
    return 0;
}

static int copy_data(const char *src, const char *dst, const struct stat *st, const char *prog)
{
    FILE *in = fopen(src, "rb");
    FILE *out;
    size_t n;
    int rc = 0;
    if (!in)
        return fs_err(prog, src, "cannot open");
    out = fopen(dst, "wb");
    if (!out) {
        fs_err(prog, dst, "cannot open for writing");
        fclose(in);
        return 1;
    }
    while ((n = fread(g_buf, 1, sizeof(g_buf), in)) > 0) {
        if (fwrite(g_buf, 1, n, out) != n) {
            fs_err(prog, dst, "write error");
            rc = 1;
            break;
        }
    }
    if (ferror(in)) {
        fs_err(prog, src, "read error");
        rc = 1;
    }
    fclose(in);
    if (fclose(out) != 0 && rc == 0) {
        fs_err(prog, dst, "write error");
        rc = 1;
    }
    if (rc == 0 && st)
        (void)chmod(dst, st->st_mode & 07777);
    return rc;
}

struct copy_opts {
    int recursive;
    int force;
    int verbose;
    int noclobber;
    int interactive;
    const char *prog;
};

static int copy_path(const char *src, const char *dst, const struct copy_opts *o);

static int copy_one(const char *src, const char *dst, const struct copy_opts *o, int is_link)
{
    struct stat st_src, st_dst;
    char *target = NULL;
    int rc = 0;
    if (stat(src, &st_src) == 0 && stat(dst, &st_dst) == 0 &&
        st_src.st_dev == st_dst.st_dev && st_src.st_ino == st_dst.st_ino) {
        fprintf(stderr, "%s: '%s' and '%s' are the same file\n", o->prog, src, dst);
        return 1;
    }
    if (lstat(dst, &st_dst) == 0) {
        if (o->noclobber || (o->interactive && !ask_yes(o->prog, dst))) {
            if (o->noclobber)
                fprintf(stderr, "%s: not overwriting '%s'\n", o->prog, dst);
            return 0;
        }
        if (S_ISDIR(st_dst.st_mode) && !S_ISDIR(st_src.st_mode)) {
            /* Handled by caller joining into directories. */
        }
    }
    if (is_link) {
        ssize_t n;
        size_t cap = 256;
        if (lstat(src, &st_src) != 0)
            return fs_err(o->prog, src, "cannot stat");
        for (;;) {
            char *buf = (char *)malloc(cap);
            if (!buf)
                return 1;
            n = readlink(src, buf, cap - 1);
            if (n < 0) {
                free(buf);
                return fs_err(o->prog, src, "cannot readlink");
            }
            if ((size_t)n < cap - 1) {
                buf[n] = '\0';
                target = buf;
                break;
            }
            free(buf);
            cap *= 2;
        }
        if (lstat(dst, &st_dst) == 0) {
            if (S_ISDIR(st_dst.st_mode))
                remove_recursive(dst, 0, o->prog);
            else if (unlink(dst) != 0 && !o->force) {
                fs_err(o->prog, dst, "cannot remove");
                free(target);
                return 1;
            }
        }
        if (symlink(target, dst) != 0)
            rc = fs_err(o->prog, dst, "cannot create symlink");
        free(target);
    } else {
        if (lstat(src, &st_src) != 0)
            return fs_err(o->prog, src, "cannot stat");
        sb_mkdir_parent(dst, 0777);
        rc = copy_data(src, dst, &st_src, o->prog);
    }
    if (rc == 0 && o->verbose)
        printf("'%s' -> '%s'\n", src, dst);
    return rc;
}

static int copy_path(const char *src, const char *dst, const struct copy_opts *o)
{
    struct stat st;
    char *dest = NULL;
    const char *target = dst;
    int rc = 0;
    if (lstat(src, &st) != 0)
        return fs_err(o->prog, src, "cannot stat");
    if (sb_is_dir(dst)) {
        dest = sb_join(dst, sb_base(src));
        if (!dest)
            return 1;
        target = dest;
    }
    if (S_ISLNK(st.st_mode)) {
        rc = copy_one(src, target, o, 1);
    } else if (S_ISDIR(st.st_mode)) {
        DIR *d;
        struct dirent *de;
        if (!o->recursive) {
            fprintf(stderr, "%s: omitting directory '%s'\n", o->prog, src);
            free(dest);
            return 1;
        }
        sb_mkdir_parent(target, 0777);
        (void)mkdir(target, st.st_mode & 07777);
        d = opendir(src);
        if (!d) {
            fs_err(o->prog, src, "cannot open directory");
            free(dest);
            return 1;
        }
        while ((de = readdir(d)) != NULL) {
            char *cs, *cd;
            if (strcmp(de->d_name, ".") == 0 || strcmp(de->d_name, "..") == 0)
                continue;
            cs = sb_join(src, de->d_name);
            cd = sb_join(target, de->d_name);
            if (!cs || !cd || copy_path(cs, cd, o) != 0)
                rc = 1;
            free(cs);
            free(cd);
        }
        closedir(d);
        (void)chmod(target, st.st_mode & 07777);
        if (o->verbose)
            printf("'%s' -> '%s'\n", src, target);
    } else if (S_ISREG(st.st_mode)) {
        rc = copy_one(src, target, o, 0);
    } else {
        fprintf(stderr, "%s: unsupported file type '%s'\n", o->prog, src);
        rc = 1;
    }
    free(dest);
    return rc;
}

int parse_octal_mode(const char *s, mode_t *out)
{
    const char *p;
    long v;
    char *end = NULL;
    if (!s || !*s)
        return -1;
    for (p = s; *p; p++) {
        if (*p < '0' || *p > '7')
            return -1;
    }
    v = strtol(s, &end, 8);
    if (!end || *end != '\0' || v < 0 || v > 07777)
        return -1;
    *out = (mode_t)v;
    return 0;
}

static mode_t apply_symbolic(mode_t cur, const char *spec, int is_dir)
{
    const char *p = spec;
    while (*p) {
        int who_u = 0, who_g = 0, who_o = 0, who_set = 0;
        while (*p && strchr("ugoa", *p)) {
            who_set = 1;
            if (*p == 'u' || *p == 'a')
                who_u = 1;
            if (*p == 'g' || *p == 'a')
                who_g = 1;
            if (*p == 'o' || *p == 'a')
                who_o = 1;
            p++;
        }
        if (!who_set) {
            who_u = who_g = who_o = 1;
        }
        while (*p && strchr("+-=", *p)) {
            char op = *p++;
            int r = 0, w = 0, x = 0, suid = 0, sgid = 0, sticky = 0;
            int any_x = (cur & 0111) != 0;
            mode_t bits = 0;
            /* Copy-class letters are treated as ordinary perm letters ignored. */
            while (*p && strchr("rwxXst", *p)) {
                if (*p == 'r')
                    r = 1;
                else if (*p == 'w')
                    w = 1;
                else if (*p == 'x' || (*p == 'X' && (is_dir || any_x)))
                    x = 1;
                else if (*p == 's') {
                    if (who_u)
                        suid = 1;
                    if (who_g)
                        sgid = 1;
                } else if (*p == 't')
                    sticky = 1;
                p++;
            }
            if (who_u)
                bits |= ((mode_t)((r ? 4 : 0) | (w ? 2 : 0) | (x ? 1 : 0)) << 6) | (suid ? S_ISUID : 0);
            if (who_g)
                bits |= ((mode_t)((r ? 4 : 0) | (w ? 2 : 0) | (x ? 1 : 0)) << 3) | (sgid ? S_ISGID : 0);
            if (who_o)
                bits |= (mode_t)((r ? 4 : 0) | (w ? 2 : 0) | (x ? 1 : 0)) | (sticky ? S_ISVTX : 0);
            if (op == '+') {
                cur |= bits;
            } else if (op == '-') {
                cur &= (mode_t)~bits;
            } else {
                mode_t clear_bits = 0;
                if (who_u)
                    clear_bits |= 0700 | S_ISUID;
                if (who_g)
                    clear_bits |= 0070 | S_ISGID;
                if (who_o)
                    clear_bits |= 0007 | S_ISVTX;
                cur = (mode_t)((cur & (mode_t)~clear_bits) | bits);
            }
        }
        if (*p == ',')
            p++;
        else if (*p)
            break;
    }
    return cur & 07777;
}

struct list_opts {
    int longfmt, all, almost, one, recursive, human, classify, reverse, by_time, by_size, directory;
    const char *prog;
};
static const struct list_opts *g_list_cmp;

static const char *stat_name_for_cmp(const char *path)
{
    (void)path;
    return NULL;
}

static int list_cmp(const void *a, const void *b_)
{
    const char * const *sa = (const char * const *)a;
    const char * const *sb = (const char * const *)b_;
    int c;
    (void)stat_name_for_cmp;
    if (g_list_cmp && (g_list_cmp->by_time || g_list_cmp->by_size)) {
        struct stat sta, stb;
        if (stat(*sa, &sta) == 0 && stat(*sb, &stb) == 0) {
            if (g_list_cmp->by_time) {
                if (sta.st_mtime != stb.st_mtime)
                    c = sta.st_mtime > stb.st_mtime ? -1 : 1;
                else if (sta.st_mtim.tv_nsec != stb.st_mtim.tv_nsec)
                    c = sta.st_mtim.tv_nsec > stb.st_mtim.tv_nsec ? -1 : 1;
                else
                    c = strcmp(*sa, *sb);
            } else {
                if (sta.st_size != stb.st_size)
                    c = sta.st_size > stb.st_size ? -1 : 1;
                else
                    c = strcmp(*sa, *sb);
            }
            return g_list_cmp->reverse ? -c : c;
        }
    }
    c = strcmp(*sa, *sb);
    return (g_list_cmp && g_list_cmp->reverse) ? -c : c;
}

static void print_long_entry(const char *path, const struct list_opts *o)
{
    struct stat st;
    char modebuf[11];
    char timebuf[32];
    char ubuf[96], gbuf[96];
    const char *user = ubuf;
    const char *group = gbuf;
    struct passwd *pw;
    struct group *gr;
    char sizebuf[32];
    if (lstat(path, &st) != 0) {
        fs_err(o->prog, path, "cannot stat");
        return;
    }
    sb_mode_string(st.st_mode, modebuf);
    pw = getpwuid(st.st_uid);
    if (pw && pw->pw_name)
        snprintf(ubuf, sizeof(ubuf), "%s", pw->pw_name);
    else
        snprintf(ubuf, sizeof(ubuf), "%llu", (unsigned long long)st.st_uid);
    gr = getgrgid(st.st_gid);
    if (gr && gr->gr_name)
        snprintf(gbuf, sizeof(gbuf), "%s", gr->gr_name);
    else
        snprintf(gbuf, sizeof(gbuf), "%llu", (unsigned long long)st.st_gid);
    sb_time_string(st.st_mtime, timebuf);
    if (o->human && S_ISREG(st.st_mode)) {
        sb_human((unsigned long long)st.st_size, sizebuf, sizeof(sizebuf));
        printf("%s %llu %-8s %-8s %6s %s %s", modebuf, (unsigned long long)st.st_nlink, user, group, sizebuf, timebuf, path);
    } else {
        printf("%s %llu %-8s %-8s %6lld %s %s", modebuf, (unsigned long long)st.st_nlink, user, group,
               (long long)st.st_size, timebuf, path);
    }
    if (S_ISLNK(st.st_mode)) {
        char target[1024];
        ssize_t n = readlink(path, target, sizeof(target) - 1);
        if (n >= 0) {
            target[n] = '\0';
            printf(" -> %s", target);
        }
    }
    printf("\n");
}

static char classify_char(const char *path)
{
    struct stat st;
    if (lstat(path, &st) != 0)
        return '\0';
    if (S_ISDIR(st.st_mode))
        return '/';
    if (S_ISLNK(st.st_mode))
        return '@';
    if (S_ISFIFO(st.st_mode))
        return '|';
    if (S_ISSOCK(st.st_mode))
        return '=';
    if ((st.st_mode & 0111) && S_ISREG(st.st_mode))
        return '*';
    return '\0';
}

static int list_one_dir(const char *path, const struct list_opts *o, int show_header, int *printed_any);

static int list_entries(char **names, size_t count, const char *dirpath, const struct list_opts *o, int is_dir_list)
{
    size_t i;
    int rc = 0;
    for (i = 0; i < count; i++) {
        char *full = NULL;
        const char *show = names[i];
        const char *statpath = names[i];
        char cls = '\0';
        if (is_dir_list) {
            full = sb_join(dirpath, names[i]);
            if (!full)
                return 1;
            statpath = full;
            show = names[i];
        }
        if (o->longfmt) {
            print_long_entry(statpath, o);
        } else {
            if (o->classify)
                cls = classify_char(statpath);
            /* When listing operand files, show the operand path itself. */
            printf("%s", show);
            if (cls)
                putchar(cls);
            putchar('\n');
        }
        (void)o->one;
        free(full);
    }
    return rc;
}

static int list_one_dir(const char *path, const struct list_opts *o, int show_header, int *printed_any)
{
    DIR *d = opendir(path);
    struct dirent *de;
    char **names = NULL;
    size_t count = 0, cap = 0;
    int rc = 0;
    size_t i;
    if (!d)
        return fs_err(o->prog, path, "cannot open directory");
    if (show_header) {
        if (*printed_any)
            putchar('\n');
        printf("%s:\n", path);
    }
    while ((de = readdir(d)) != NULL) {
        if (!o->all && !o->almost && de->d_name[0] == '.')
            continue;
        if (o->almost && (strcmp(de->d_name, ".") == 0 || strcmp(de->d_name, "..") == 0))
            continue;
        if (count == cap) {
            size_t ncap = cap ? cap * 2 : 32;
            char **nn = (char **)realloc(names, ncap * sizeof(*nn));
            if (!nn) {
                rc = 1;
                break;
            }
            names = nn;
            cap = ncap;
        }
        names[count] = strdup(de->d_name);
        if (!names[count]) {
            rc = 1;
            break;
        }
        count++;
    }
    closedir(d);
    /* Sort by display name: temporarily sort plain names. */
    {
        const struct list_opts *save = g_list_cmp;
        struct list_opts tmp = *o;
        tmp.by_time = 0;
        tmp.by_size = 0;
        g_list_cmp = &tmp;
        /* For directory contents the comparator stats relative names in cwd,
           which is wrong when path != cwd; name order is the default anyway. */
        if (count > 1)
            qsort(names, count, sizeof(*names), cmp_str);
        if (tmp.reverse && count > 1) {
            size_t a = 0, b = count - 1;
            while (a < b) {
                char *t = names[a];
                names[a] = names[b];
                names[b] = t;
                a++;
                b--;
            }
        }
        g_list_cmp = save;
    }
    if (count > 0) {
        const char *save_dir = path;
        /* Entries are displayed bare, stats use joined paths in list_entries. */
        list_entries(names, count, save_dir, o, 1);
        *printed_any = 1;
    }
    if (o->recursive) {
        for (i = 0; i < count; i++) {
            char *child;
            struct stat st;
            if (strcmp(names[i], ".") == 0 || strcmp(names[i], "..") == 0)
                continue;
            child = sb_join(path, names[i]);
            if (!child)
                continue;
            if (lstat(child, &st) == 0 && S_ISDIR(st.st_mode)) {
                if (list_one_dir(child, o, 1, printed_any) != 0)
                    rc = 1;
            }
            free(child);
        }
    }
    for (i = 0; i < count; i++)
        free(names[i]);
    free(names);
    return rc;
}

int cmd_list(int argc, char **argv)
{
    struct list_opts o;
    int i, rc = 0, seen_dashdash = 0;
    int first_op = 1;
    const char *prog = argc > 0 ? argv[0] : "ls";
    memset(&o, 0, sizeof(o));
    o.prog = prog;
    for (i = 1; i < argc; i++) {
        const char *a = argv[i];
        int j;
        if (seen_dashdash)
            break;
        if (strcmp(a, "--") == 0) {
            seen_dashdash = 1;
            break;
        }
        if (a[0] != '-' || a[1] == '\0')
            break;
        if (strcmp(a, "--help") == 0) {
            printf("Usage: %s [options] [file...]\nOptions: -a -A -l -1 -R -d -h -F -r -t -S\n", prog);
            return 0;
        }
        for (j = 1; a[j]; j++) {
            switch (a[j]) {
            case 'a': o.all = 1; break;
            case 'A': o.almost = 1; break;
            case 'l': o.longfmt = 1; break;
            case '1': o.one = 1; break;
            case 'R': o.recursive = 1; break;
            case 'd': o.directory = 1; break;
            case 'h': o.human = 1; o.longfmt = 1; break;
            case 'F': o.classify = 1; break;
            case 'r': o.reverse = 1; break;
            case 't': o.by_time = 1; break;
            case 'S': o.by_size = 1; break;
            case 'C': case 'm': case 'x': case 'w': break;
            default:
                fprintf(stderr, "%s: invalid option -- '%c'\n", prog, a[j]);
                return 1;
            }
        }
    }
    /* Recompute first operand robustly. */
    first_op = 1;
    while (first_op < argc) {
        if (strcmp(argv[first_op], "--") == 0) {
            first_op++;
            break;
        }
        if (argv[first_op][0] != '-' || argv[first_op][1] == '\0')
            break;
        first_op++;
    }

    {
        int nops = argc - first_op;
        char **files = NULL;
        char **dirs = NULL;
        size_t nfiles = 0, ndirs = 0, k;
        int printed_any = 0;
        if (nops == 0) {
            return list_one_dir(".", &o, 0, &printed_any);
        }
        files = (char **)calloc((size_t)nops, sizeof(char *));
        dirs = (char **)calloc((size_t)nops, sizeof(char *));
        if (!files || !dirs) {
            free(files);
            free(dirs);
            return 1;
        }
        for (i = first_op; i < argc; i++) {
            const char *p = argv[i];
            struct stat st;
            if (lstat(p, &st) != 0) {
                fs_err(prog, p, "cannot access");
                rc = 1;
                continue;
            }
            if (S_ISDIR(st.st_mode) && !o.directory) {
                dirs[ndirs++] = argv[i];
            } else if (S_ISLNK(st.st_mode) && !o.directory) {
                struct stat st2;
                if (stat(p, &st2) == 0 && S_ISDIR(st2.st_mode))
                    dirs[ndirs++] = argv[i];
                else
                    files[nfiles++] = argv[i];
            } else {
                files[nfiles++] = argv[i];
            }
        }
        if (nfiles > 0) {
            const struct list_opts *save = g_list_cmp;
            g_list_cmp = &o;
            if (nfiles > 1)
                qsort(files, nfiles, sizeof(*files), list_cmp);
            g_list_cmp = save;
            if (nops > 1 && ndirs > 0) {
                /* GNU ls prints file operands first without a header. */
            }
            list_entries(files, nfiles, NULL, &o, 0);
            printed_any = 1;
        }
        for (k = 0; k < ndirs; k++) {
            if (list_one_dir(dirs[k], &o, nops > 1, &printed_any) != 0)
                rc = 1;
        }
        /* Handle single-operand -R already inside list_one_dir. */
        free(files);
        free(dirs);
    }
    (void)list_cmp;
    return rc;
}

int cmd_copy(int argc, char **argv)
{
    struct copy_opts o;
    int i, first = 1, rc = 0, endopts = 0;
    const char *prog = argc > 0 ? argv[0] : "cp";
    memset(&o, 0, sizeof(o));
    o.prog = prog;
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
            printf("Usage: %s [-r] [-f] [-v] source... dest\n", prog);
            return 0;
        }
        if (a[1] == '-') {
            if (strcmp(a, "--recursive") == 0)
                o.recursive = 1;
            else if (strcmp(a, "--force") == 0)
                o.force = 1;
            else if (strcmp(a, "--verbose") == 0)
                o.verbose = 1;
            else if (strcmp(a, "--no-clobber") == 0)
                o.noclobber = 1;
            else {
                fprintf(stderr, "%s: unrecognized option '%s'\n", prog, a);
                return 1;
            }
            first = i + 1;
            continue;
        }
        for (j = 1; a[j]; j++) {
            switch (a[j]) {
            case 'r': case 'R': case 'a': o.recursive = 1; break;
            case 'f': o.force = 1; break;
            case 'v': o.verbose = 1; break;
            case 'n': o.noclobber = 1; break;
            case 'i': o.interactive = 1; break;
            case 'p': case 'l': case 's': case 'u': break;
            default:
                fprintf(stderr, "%s: invalid option -- '%c'\n", prog, a[j]);
                return 1;
            }
        }
        first = i + 1;
    }
    if (argc - first < 2) {
        fprintf(stderr, "Usage: %s [-r] source... dest\n", prog);
        return 1;
    }
    if (argc - first > 2 && !sb_is_dir(argv[argc - 1])) {
        fprintf(stderr, "%s: target '%s' is not a directory\n", prog, argv[argc - 1]);
        return 1;
    }
    for (i = first; i < argc - 1; i++) {
        if (copy_path(argv[i], argv[argc - 1], &o) != 0)
            rc = 1;
    }
    return rc;
}

int cmd_move(int argc, char **argv)
{
    int force = 0, verbose = 0, interactive = 0;
    int i, first = 1, rc = 0, endopts = 0;
    const char *prog = argc > 0 ? argv[0] : "mv";
    for (i = 1; i < argc; i++) {
        const char *a = argv[i];
        int j;
        if (endopts || a[0] != '-' || a[1] == '\0')
            break;
        if (strcmp(a, "--") == 0) {
            first = i + 1;
            break;
        }
        if (strcmp(a, "--help") == 0) {
            printf("Usage: %s [-f] [-v] source... dest\n", prog);
            return 0;
        }
        for (j = 1; a[j]; j++) {
            switch (a[j]) {
            case 'f': force = 1; break;
            case 'v': verbose = 1; break;
            case 'i': interactive = 1; break;
            case 'n': force = 0; interactive = 0; break;
            default:
                fprintf(stderr, "%s: invalid option -- '%c'\n", prog, a[j]);
                return 1;
            }
        }
        first = i + 1;
    }
    (void)force;
    if (argc - first < 2) {
        fprintf(stderr, "Usage: %s source... dest\n", prog);
        return 1;
    }
    if (argc - first > 2 && !sb_is_dir(argv[argc - 1])) {
        fprintf(stderr, "%s: target '%s' is not a directory\n", prog, argv[argc - 1]);
        return 1;
    }
    for (i = first; i < argc - 1; i++) {
        const char *src = argv[i];
        const char *dst = argv[argc - 1];
        char *joined = NULL;
        struct stat ss, ds;
        if (sb_is_dir(dst)) {
            joined = sb_join(dst, sb_base(src));
            dst = joined;
        }
        if (stat(src, &ss) == 0 && stat(dst, &ds) == 0 &&
            ss.st_dev == ds.st_dev && ss.st_ino == ds.st_ino) {
            fprintf(stderr, "%s: '%s' and '%s' are the same file\n", prog, src, dst);
            rc = 1;
            free(joined);
            continue;
        }
        if (interactive && lstat(dst, &ds) == 0) {
            if (!ask_yes(prog, dst)) {
                free(joined);
                continue;
            }
        }
        sb_mkdir_parent(dst, 0777);
        if (rename(src, dst) != 0) {
            if (errno == EXDEV || errno == EISDIR || errno == ENOTDIR) {
                struct copy_opts co;
                memset(&co, 0, sizeof(co));
                co.recursive = 1;
                co.force = 1;
                co.verbose = verbose;
                co.prog = prog;
                if (copy_path(src, dst, &co) == 0) {
                    if (remove_recursive(src, 0, prog) != 0)
                        rc = 1;
                } else {
                    rc = 1;
                }
            } else {
                fs_err(prog, dst, "cannot move");
                rc = 1;
            }
        } else if (verbose) {
            printf("'%s' -> '%s'\n", src, dst);
        }
        free(joined);
    }
    return rc;
}

int cmd_remove(int argc, char **argv)
{
    int recursive = 0, force = 0, verbose = 0, interactive = 0, rmdir_only = 0;
    int i, first = 1, rc = 0;
    const char *prog = argc > 0 ? argv[0] : "rm";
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
            printf("Usage: %s [-r] [-f] [-v] file...\n", prog);
            return 0;
        }
        if (a[1] == '-') {
            if (strcmp(a, "--recursive") == 0)
                recursive = 1;
            else if (strcmp(a, "--force") == 0)
                force = 1;
            else if (strcmp(a, "--verbose") == 0)
                verbose = 1;
            else if (strcmp(a, "--dir") == 0)
                rmdir_only = 1;
            else {
                fprintf(stderr, "%s: unrecognized option '%s'\n", prog, a);
                return 1;
            }
            first = i + 1;
            continue;
        }
        for (j = 1; a[j]; j++) {
            switch (a[j]) {
            case 'r': case 'R': recursive = 1; break;
            case 'f': force = 1; break;
            case 'v': verbose = 1; break;
            case 'i': interactive = 1; break;
            case 'd': rmdir_only = 1; break;
            default:
                fprintf(stderr, "%s: invalid option -- '%c'\n", prog, a[j]);
                return 1;
            }
        }
        first = i + 1;
    }
    if (first >= argc) {
        if (force)
            return 0;
        fprintf(stderr, "Usage: %s [-r] [-f] file...\n", prog);
        return 1;
    }
    for (i = first; i < argc; i++) {
        const char *p = argv[i];
        struct stat st;
        if (lstat(p, &st) != 0) {
            if (!force) {
                fs_err(prog, p, "cannot remove");
                rc = 1;
            }
            continue;
        }
        if (interactive && !ask_yes(prog, p))
            continue;
        if (S_ISDIR(st.st_mode)) {
            if (rmdir_only) {
                if (rmdir(p) != 0) {
                    fs_err(prog, p, "failed to remove directory");
                    rc = 1;
                } else if (verbose) {
                    printf("removed directory '%s'\n", p);
                }
            } else if (!recursive) {
                fprintf(stderr, "%s: cannot remove '%s': Is a directory\n", prog, p);
                rc = 1;
            } else if (remove_recursive(p, verbose, prog) != 0) {
                rc = 1;
            }
        } else {
            if (rmdir_only) {
                fprintf(stderr, "%s: cannot remove '%s': Not a directory\n", prog, p);
                rc = 1;
            } else if (unlink(p) != 0) {
                fs_err(prog, p, "cannot remove");
                rc = 1;
            } else if (verbose) {
                printf("removed '%s'\n", p);
            }
        }
    }
    return rc;
}

int cmd_makedir(int argc, char **argv)
{
    int parents = 0, verbose = 0;
    mode_t mode = 0777;
    int have_mode = 0;
    int i, first = 1, rc = 0;
    const char *prog = argc > 0 ? argv[0] : "mkdir";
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
            printf("Usage: %s [-p] [-v] [-m mode] [--parents] [--mode=mode] directory...\n", prog);
            return 0;
        }
        if (a[1] == '-') {
            if (strcmp(a, "--parents") == 0) {
                parents = 1;
                first = i + 1;
                continue;
            } else if (strncmp(a, "--mode=", 7) == 0) {
                if (parse_octal_mode(a + 7, &mode) != 0) {
                    fprintf(stderr, "%s: invalid mode '%s'\n", prog, a + 7);
                    return 1;
                }
                have_mode = 1;
                first = i + 1;
                continue;
            } else if (strcmp(a, "--mode") == 0) {
                if (i + 1 >= argc) {
                    fprintf(stderr, "%s: option requires an argument -- 'mode'\n", prog);
                    return 1;
                }
                if (parse_octal_mode(argv[i + 1], &mode) != 0) {
                    fprintf(stderr, "%s: invalid mode '%s'\n", prog, argv[i + 1]);
                    return 1;
                }
                have_mode = 1;
                i++;
                first = i + 1;
                continue;
            } else {
                fprintf(stderr, "%s: unrecognized option '%s'\n", prog, a);
                return 1;
            }
        }
        for (j = 1; a[j]; j++) {
            if (a[j] == 'p')
                parents = 1;
            else if (a[j] == 'v')
                verbose = 1;
            else if (a[j] == 'm') {
                const char *ms = NULL;
                if (a[j + 1])
                    ms = a + j + 1;
                else if (i + 1 < argc)
                    ms = argv[++i];
                if (!ms || parse_octal_mode(ms, &mode) != 0) {
                    fprintf(stderr, "%s: invalid mode '%s'\n", prog, ms ? ms : "");
                    return 1;
                }
                have_mode = 1;
                break;
            } else {
                fprintf(stderr, "%s: invalid option -- '%c'\n", prog, a[j]);
                return 1;
            }
        }
        first = i + 1;
    }
    if (first >= argc) {
        fprintf(stderr, "Usage: %s [-p] [--parents] directory...\n", prog);
        return 1;
    }
    for (i = first; i < argc; i++) {
        const char *p = argv[i];
        if (parents) {
            mode_t m = have_mode ? (mode_t)0777 : mode;
            if (sb_mkdir_p(p, m) != 0) {
                fs_err(prog, p, "cannot create directory");
                rc = 1;
                continue;
            }
            if (have_mode)
                (void)chmod(p, mode);
            if (verbose)
                printf("mkdir: created directory '%s'\n", p);
        } else {
            if (mkdir(p, have_mode ? mode : (mode_t)0777) != 0) {
                fs_err(prog, p, "cannot create directory");
                rc = 1;
            } else if (verbose) {
                printf("mkdir: created directory '%s'\n", p);
            }
        }
    }
    return rc;
}

int cmd_link(int argc, char **argv)
{
    int symbolic = 0, force = 0, verbose = 0;
    int i, first = 1, rc = 0;
    const char *prog = argc > 0 ? argv[0] : "ln";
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
            printf("Usage: %s [-s] [-f] target link_name\n", prog);
            return 0;
        }
        if (a[1] == '-' && strcmp(a, "--symbolic") == 0) {
            symbolic = 1;
            first = i + 1;
            continue;
        }
        if (a[1] == '-' && strcmp(a, "--force") == 0) {
            force = 1;
            first = i + 1;
            continue;
        }
        for (j = 1; a[j]; j++) {
            switch (a[j]) {
            case 's': symbolic = 1; break;
            case 'f': force = 1; break;
            case 'v': verbose = 1; break;
            case 'r': case 'n': case 'b': break;
            default:
                fprintf(stderr, "%s: invalid option -- '%c'\n", prog, a[j]);
                return 1;
            }
        }
        first = i + 1;
    }
    if (argc - first < 1) {
        fprintf(stderr, "Usage: %s [-s] [-f] target link_name\n", prog);
        return 1;
    }
    {
        int n = argc - first;
        const char *dest;
        int src_end;
        char *auto_dest = NULL;
        if (n == 1) {
            const char *t = argv[first];
            size_t len = strlen(t);
            while (len > 1 && t[len - 1] == '/')
                len--;
            auto_dest = (char *)malloc(len + 1);
            if (!auto_dest)
                return 1;
            memcpy(auto_dest, t, len);
            auto_dest[len] = '\0';
            dest = sb_base(auto_dest);
            /* dest points into auto_dest; keep the buffer alive below. */
            {
                struct stat st;
                int r;
                if (lstat(dest, &st) == 0) {
                    if (!force) {
                        fprintf(stderr, "%s: failed to create %s link '%s': File exists\n", prog, symbolic ? "symbolic" : "hard", dest);
                        free(auto_dest);
                        return 1;
                    }
                    remove_recursive(dest, 0, prog);
                }
                r = symbolic ? symlink(argv[first], dest) : link(argv[first], dest);
                if (r != 0) {
                    fs_err(prog, dest, "failed to create link");
                    free(auto_dest);
                    return 1;
                }
                if (verbose)
                    printf("'%s' -> '%s'\n", dest, argv[first]);
                free(auto_dest);
                return 0;
            }
        }
        dest = argv[argc - 1];
        src_end = argc - 1;
        if (n > 2 && !sb_is_dir(dest)) {
            fprintf(stderr, "%s: target '%s' is not a directory\n", prog, dest);
            return 1;
        }
        for (i = first; i < src_end; i++) {
            const char *src = argv[i];
            char *joined = NULL;
            const char *dpath = dest;
            struct stat st;
            int r;
            if (sb_is_dir(dest)) {
                joined = sb_join(dest, sb_base(src));
                dpath = joined;
            }
            if (lstat(dpath, &st) == 0) {
                if (!force) {
                    fprintf(stderr, "%s: failed to create %s link '%s': File exists\n", prog, symbolic ? "symbolic" : "hard", dpath);
                    rc = 1;
                    free(joined);
                    continue;
                }
                if (S_ISDIR(st.st_mode)) {
                    if (remove_recursive(dpath, 0, prog) != 0)
                        rc = 1;
                } else if (unlink(dpath) != 0) {
                    fs_err(prog, dpath, "cannot remove");
                    rc = 1;
                    free(joined);
                    continue;
                }
            }
            r = symbolic ? symlink(src, dpath) : link(src, dpath);
            if (r != 0) {
                fs_err(prog, dpath, "failed to create link");
                rc = 1;
            } else if (verbose) {
                printf("'%s' -> '%s'\n", dpath, src);
            }
            free(joined);
        }
    }
    return rc;
}

static int perm_recursive(const char *path, mode_t mode, int symbolic_mode, const char *spec,
                          int verbose, const char *prog, int top);

static int perm_apply_one(const char *path, mode_t mode, int symbolic_mode, const char *spec,
                          int verbose, const char *prog)
{
    struct stat st;
    mode_t newmode = mode;
    if (stat(path, &st) != 0)
        return fs_err(prog, path, "cannot access");
    if (symbolic_mode)
        newmode = apply_symbolic(st.st_mode & 07777, spec, S_ISDIR(st.st_mode));
    if (chmod(path, newmode) != 0)
        return fs_err(prog, path, "cannot change permissions");
    if (verbose)
        printf("mode of '%s' changed from %04o to %04o\n", path, (unsigned)(st.st_mode & 07777), (unsigned)newmode);
    return 0;
}

static int perm_recursive(const char *path, mode_t mode, int symbolic_mode, const char *spec,
                          int verbose, const char *prog, int top)
{
    struct stat st;
    int rc = 0;
    (void)top;
    if (lstat(path, &st) != 0)
        return fs_err(prog, path, "cannot access");
    if (S_ISLNK(st.st_mode)) {
        return perm_apply_one(path, mode, symbolic_mode, spec, verbose, prog);
    }
    if (S_ISDIR(st.st_mode)) {
        DIR *d = opendir(path);
        struct dirent *de;
        if (!d)
            return fs_err(prog, path, "cannot open directory");
        /* Descend before changing the directory itself, so a mode without
           search permission (e.g. 600) does not block recursion. */
        while ((de = readdir(d)) != NULL) {
            char *child;
            if (strcmp(de->d_name, ".") == 0 || strcmp(de->d_name, "..") == 0)
                continue;
            child = sb_join(path, de->d_name);
            if (!child || perm_recursive(child, mode, symbolic_mode, spec, verbose, prog, 0) != 0)
                rc = 1;
            free(child);
        }
        closedir(d);
        rc |= perm_apply_one(path, mode, symbolic_mode, spec, verbose, prog);
        return rc;
    }
    rc |= perm_apply_one(path, mode, symbolic_mode, spec, verbose, prog);
    return rc;
}

int cmd_perm(int argc, char **argv)
{
    int recursive = 0, verbose = 0;
    int i, first = 1, rc = 0;
    mode_t mode = 0;
    int symbolic_mode = 0;
    const char *ref = NULL;
    const char *prog = argc > 0 ? argv[0] : "chmod";
    for (i = 1; i < argc; i++) {
        const char *a = argv[i];
        if (a[0] != '-' || a[1] == '\0')
            break;
        if (strcmp(a, "--") == 0) {
            first = i + 1;
            break;
        }
        if (strcmp(a, "--help") == 0) {
            printf("Usage: %s [-R] mode file...\n", prog);
            return 0;
        }
        if (strncmp(a, "--reference=", 12) == 0) {
            ref = a + 12;
            first = i + 1;
            continue;
        }
        if (a[1] == '-') {
            if (strcmp(a, "--recursive") == 0)
                recursive = 1;
            else if (strcmp(a, "--verbose") == 0)
                verbose = 1;
            else {
                fprintf(stderr, "%s: unrecognized option '%s'\n", prog, a);
                return 1;
            }
            first = i + 1;
            continue;
        }
        {
            int j;
            for (j = 1; a[j]; j++) {
                switch (a[j]) {
                case 'R': case 'r': recursive = 1; break;
                case 'v': verbose = 1; break;
                case 'c': verbose = 1; break;
                case 'f': break;
                default:
                    fprintf(stderr, "%s: invalid option -- '%c'\n", prog, a[j]);
                    return 1;
                }
            }
        }
        first = i + 1;
    }
    if (argc - first < (ref ? 1 : 2)) {
        fprintf(stderr, "Usage: %s [-R] mode file...\n", prog);
        return 1;
    }
    if (ref) {
        struct stat st;
        if (stat(ref, &st) != 0)
            return fs_err(prog, ref, "cannot stat");
        mode = st.st_mode & 07777;
        symbolic_mode = 0;
        first += 0; /* mode operand absent; files start at first */
        /* files are argv[first..] */
    } else {
        const char *mspec = argv[first++];
        if (parse_octal_mode(mspec, &mode) != 0) {
            /* Validate symbolic spec loosely. */
            const char *p;
            int ok = 1;
            if (!*mspec)
                ok = 0;
            for (p = mspec; *p; p++) {
                if (!strchr("ugoa+-=rwxXst,0123456789", *p)) {
                    ok = 0;
                    break;
                }
            }
            if (!ok) {
                fprintf(stderr, "%s: invalid mode: '%s'\n", prog, mspec);
                return 1;
            }
            symbolic_mode = 1;
        }
    }
    for (i = first; i < argc; i++) {
        if (recursive) {
            if (perm_recursive(argv[i], mode, symbolic_mode, ref ? NULL : argv[first - (ref ? 0 : 1)], verbose, prog, 1) != 0)
                rc = 1;
        } else {
            const char *spec = ref ? NULL : argv[first - 1];
            if (perm_apply_one(argv[i], mode, symbolic_mode, spec, verbose, prog) != 0)
                rc = 1;
            if (recursive)
                (void)perm_recursive;
        }
    }
    /* The symbolic spec passed above relies on argv[first-1]; recompute cleanly
       for the recursive case is already handled because first was advanced. */
    return rc;
}

static int owner_recursive(const char *path, uid_t uid, gid_t gid, int use_lchown, int verbose, const char *prog);

static int owner_apply_one(const char *path, uid_t uid, gid_t gid, int use_lchown, int verbose, const char *prog)
{
    int r = use_lchown ? lchown(path, uid, gid) : chown(path, uid, gid);
    if (r != 0)
        return fs_err(prog, path, "cannot change ownership");
    if (verbose)
        printf("changed ownership of '%s'\n", path);
    return 0;
}

static int owner_recursive(const char *path, uid_t uid, gid_t gid, int use_lchown, int verbose, const char *prog)
{
    struct stat st;
    int rc = 0;
    if (lstat(path, &st) != 0)
        return fs_err(prog, path, "cannot access");
    rc |= owner_apply_one(path, uid, gid, use_lchown, verbose, prog);
    if (S_ISDIR(st.st_mode) && !S_ISLNK(st.st_mode)) {
        DIR *d = opendir(path);
        struct dirent *de;
        if (!d)
            return 1;
        while ((de = readdir(d)) != NULL) {
            char *child;
            if (strcmp(de->d_name, ".") == 0 || strcmp(de->d_name, "..") == 0)
                continue;
            child = sb_join(path, de->d_name);
            if (!child || owner_recursive(child, uid, gid, use_lchown, verbose, prog) != 0)
                rc = 1;
            free(child);
        }
        closedir(d);
    }
    return rc;
}

int cmd_owner(int argc, char **argv)
{
    int recursive = 0, verbose = 0, use_lchown = 0;
    int i, first = 1, rc = 0;
    uid_t uid = (uid_t)-1;
    gid_t gid = (gid_t)-1;
    const char *ref = NULL;
    const char *prog = argc > 0 ? argv[0] : "chown";
    for (i = 1; i < argc; i++) {
        const char *a = argv[i];
        if (a[0] != '-' || a[1] == '\0')
            break;
        if (strcmp(a, "--") == 0) {
            first = i + 1;
            break;
        }
        if (strcmp(a, "--help") == 0) {
            printf("Usage: %s [-R] owner[:group] file...\n", prog);
            return 0;
        }
        if (strncmp(a, "--reference=", 12) == 0) {
            ref = a + 12;
            first = i + 1;
            continue;
        }
        if (a[1] == '-') {
            if (strcmp(a, "--recursive") == 0)
                recursive = 1;
            else if (strcmp(a, "--verbose") == 0)
                verbose = 1;
            else if (strcmp(a, "--no-dereference") == 0)
                use_lchown = 1;
            else {
                fprintf(stderr, "%s: unrecognized option '%s'\n", prog, a);
                return 1;
            }
            first = i + 1;
            continue;
        }
        {
            int j;
            for (j = 1; a[j]; j++) {
                switch (a[j]) {
                case 'R': recursive = 1; break;
                case 'v': verbose = 1; break;
                case 'h': use_lchown = 1; break;
                case 'f': case 'c': break;
                default:
                    if (a[j] == 'c')
                        verbose = 1;
                    else {
                        fprintf(stderr, "%s: invalid option -- '%c'\n", prog, a[j]);
                        return 1;
                    }
                }
            }
        }
        first = i + 1;
    }
    if (argc - first < (ref ? 1 : 2)) {
        fprintf(stderr, "Usage: %s [-R] owner[:group] file...\n", prog);
        return 1;
    }
    if (ref) {
        struct stat st;
        if (stat(ref, &st) != 0)
            return fs_err(prog, ref, "cannot stat");
        uid = st.st_uid;
        gid = st.st_gid;
    } else {
        const char *spec = argv[first++];
        const char *colon = strchr(spec, ':');
        char ubuf[256], gbuf[256];
        const char *userpart = NULL;
        const char *grouppart = NULL;
        size_t ulen, glen;
        if (!colon && strchr(spec, '.') && strcmp(spec, ".") != 0) {
            /* Old-style user.group: only when it does not look like a filename
               owner spec without a group; GNU chown accepts it. */
            colon = strchr(spec, '.');
        }
        if (colon) {
            ulen = (size_t)(colon - spec);
            if (ulen >= sizeof(ubuf))
                ulen = sizeof(ubuf) - 1;
            memcpy(ubuf, spec, ulen);
            ubuf[ulen] = '\0';
            glen = strlen(colon + 1);
            if (glen >= sizeof(gbuf))
                glen = sizeof(gbuf) - 1;
            memcpy(gbuf, colon + 1, glen);
            gbuf[glen] = '\0';
            userpart = ubuf[0] ? ubuf : NULL;
            grouppart = gbuf[0] ? gbuf : NULL;
        } else {
            userpart = spec;
        }
        if (userpart) {
            struct passwd *pw = getpwnam(userpart);
            long long v;
            if (pw)
                uid = pw->pw_uid;
            else if (sb_parse_ll(userpart, &v) == 0 && v >= 0)
                uid = (uid_t)v;
            else {
                fprintf(stderr, "%s: invalid user: '%s'\n", prog, userpart);
                return 1;
            }
        }
        if (grouppart) {
            struct group *gr = getgrnam(grouppart);
            long long v;
            if (gr)
                gid = gr->gr_gid;
            else if (sb_parse_ll(grouppart, &v) == 0 && v >= 0)
                gid = (gid_t)v;
            else {
                fprintf(stderr, "%s: invalid group: '%s'\n", prog, grouppart);
                return 1;
            }
        }
    }
    for (i = first; i < argc; i++) {
        if (recursive) {
            if (owner_recursive(argv[i], uid, gid, use_lchown, verbose, prog) != 0)
                rc = 1;
        } else if (owner_apply_one(argv[i], uid, gid, use_lchown, verbose, prog) != 0) {
            rc = 1;
        }
    }
    return rc;
}

static int parse_touch_date(const char *s, time_t *out)
{
    int y, mo, d, h = 0, mi = 0, sec = 0;
    struct tm tmv;
    long long v;
    if (s[0] == '@' && sb_parse_ll(s + 1, &v) == 0) {
        *out = (time_t)v;
        return 0;
    }
    memset(&tmv, 0, sizeof(tmv));
    if (sscanf(s, "%d-%d-%d %d:%d:%d", &y, &mo, &d, &h, &mi, &sec) >= 3 ||
        sscanf(s, "%d-%d-%dT%d:%d:%d", &y, &mo, &d, &h, &mi, &sec) >= 3 ||
        sscanf(s, "%d-%d-%d %d:%d", &y, &mo, &d, &h, &mi) >= 3 ||
        sscanf(s, "%d-%d-%d", &y, &mo, &d) >= 3) {
        tmv.tm_year = y - 1900;
        tmv.tm_mon = mo - 1;
        tmv.tm_mday = d;
        tmv.tm_hour = h;
        tmv.tm_min = mi;
        tmv.tm_sec = sec;
        tmv.tm_isdst = -1;
        *out = mktime(&tmv);
        return *out == (time_t)-1 ? -1 : 0;
    }
    if (sb_parse_ll(s, &v) == 0) {
        *out = (time_t)v;
        return 0;
    }
    return -1;
}

static int parse_touch_stamp(const char *s, time_t *out)
{
    char buf[32];
    size_t len, j;
    int year = 0, mo, d, h, mi, sec = 0;
    struct tm tmv;
    /* [[CC]YY]MMDDhhmm[.ss] */
    if (strlen(s) >= sizeof(buf))
        return -1;
    j = 0;
    for (len = 0; s[len]; len++) {
        if (s[len] == '.')
            continue;
        if (!isdigit((unsigned char)s[len]))
            return -1;
        buf[j++] = s[len];
    }
    buf[j] = '\0';
    memset(&tmv, 0, sizeof(tmv));
    if (j == 12) {
        year = atoi(buf);
        mo = atoi(buf + 4);
        d = atoi(buf + 6);
        h = atoi(buf + 8);
        mi = atoi(buf + 10);
    } else if (j == 10) {
        int yy = atoi(buf);
        year = yy < 69 ? 2000 + yy : 1900 + yy;
        mo = atoi(buf + 2);
        d = atoi(buf + 4);
        h = atoi(buf + 6);
        mi = atoi(buf + 8);
    } else if (j == 8) {
        struct tm nowtm;
        time_t now = time(NULL);
        if (!localtime_r(&now, &nowtm))
            return -1;
        year = nowtm.tm_year + 1900;
        mo = atoi(buf);
        d = atoi(buf + 2);
        h = atoi(buf + 4);
        mi = atoi(buf + 6);
    } else if (j == 14) {
        year = atoi(buf);
        mo = atoi(buf + 4);
        d = atoi(buf + 6);
        h = atoi(buf + 8);
        mi = atoi(buf + 10);
        sec = atoi(buf + 12);
    } else {
        return -1;
    }
    tmv.tm_year = year - 1900;
    tmv.tm_mon = mo - 1;
    tmv.tm_mday = d;
    tmv.tm_hour = h;
    tmv.tm_min = mi;
    tmv.tm_sec = sec;
    tmv.tm_isdst = -1;
    *out = mktime(&tmv);
    return *out == (time_t)-1 ? -1 : 0;
}

int cmd_touch(int argc, char **argv)
{
    int use_a = 0, use_m = 0, ncreate = 1;
    const char *date_str = NULL;
    const char *stamp_str = NULL;
    const char *ref = NULL;
    int i, first = 1, rc = 0;
    const char *prog = argc > 0 ? argv[0] : "touch";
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
            printf("Usage: %s [-a] [-m] [-c] [-d date] [-t stamp] [-r file] file...\n", prog);
            return 0;
        }
        for (j = 1; a[j]; j++) {
            char c = a[j];
            if (c == 'a')
                use_a = 1;
            else if (c == 'm')
                use_m = 1;
            else if (c == 'c')
                ncreate = 0;
            else if (c == 'd' || c == 't' || c == 'r') {
                const char *val = NULL;
                if (a[j + 1])
                    val = a + j + 1;
                else if (i + 1 < argc)
                    val = argv[++i];
                if (!val) {
                    fprintf(stderr, "%s: option requires an argument -- '%c'\n", prog, c);
                    return 1;
                }
                if (c == 'd')
                    date_str = val;
                else if (c == 't')
                    stamp_str = val;
                else
                    ref = val;
                break;
            } else {
                fprintf(stderr, "%s: invalid option -- '%c'\n", prog, c);
                return 1;
            }
        }
        first = i + 1;
    }
    if (first >= argc) {
        fprintf(stderr, "Usage: %s file...\n", prog);
        return 1;
    }
    if (!use_a && !use_m) {
        use_a = 1;
        use_m = 1;
    }
    for (i = first; i < argc; i++) {
        const char *p = argv[i];
        struct stat st;
        int exists = stat(p, &st) == 0;
        struct timespec times[2];
        time_t atime = 0, mtime = 0;
        int have_time = 0;
        if (!exists) {
            FILE *f;
            if (!ncreate) {
                if (lstat(p, &st) != 0)
                    continue;
                exists = 1;
            } else {
                f = fopen(p, "ab");
                if (!f) {
                    fs_err(prog, p, "cannot touch");
                    rc = 1;
                    continue;
                }
                fclose(f);
                exists = stat(p, &st) == 0;
            }
        }
        times[0].tv_sec = 0;
        times[0].tv_nsec = UTIME_OMIT;
        times[1].tv_sec = 0;
        times[1].tv_nsec = UTIME_OMIT;
        if (ref) {
            struct stat rst;
            if (stat(ref, &rst) != 0) {
                fs_err(prog, ref, "cannot stat");
                rc = 1;
                continue;
            }
            atime = rst.st_atim.tv_sec;
            mtime = rst.st_mtim.tv_sec;
            have_time = 1;
            times[0].tv_nsec = rst.st_atim.tv_nsec;
            times[1].tv_nsec = rst.st_mtim.tv_nsec;
        } else if (date_str) {
            if (parse_touch_date(date_str, &atime) != 0) {
                fprintf(stderr, "%s: invalid date format '%s'\n", prog, date_str);
                return 1;
            }
            mtime = atime;
            have_time = 1;
        } else if (stamp_str) {
            if (parse_touch_stamp(stamp_str, &atime) != 0) {
                fprintf(stderr, "%s: invalid timestamp '%s'\n", prog, stamp_str);
                return 1;
            }
            mtime = atime;
            have_time = 1;
        }
        if (have_time) {
            if (use_a) {
                times[0].tv_sec = atime;
                if (!ref)
                    times[0].tv_nsec = 0;
            }
            if (use_m) {
                times[1].tv_sec = mtime;
                if (!ref)
                    times[1].tv_nsec = 0;
            }
        } else {
            if (use_a) {
                times[0].tv_sec = 0;
                times[0].tv_nsec = UTIME_NOW;
            }
            if (use_m) {
                times[1].tv_sec = 0;
                times[1].tv_nsec = UTIME_NOW;
            }
        }
        if (utimensat(AT_FDCWD, p, times, 0) != 0) {
            fs_err(prog, p, "cannot touch");
            rc = 1;
        }
        (void)exists;
    }
    return rc;
}
