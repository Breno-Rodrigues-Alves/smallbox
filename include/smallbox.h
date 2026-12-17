// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Breno Rodrigues Alves
#ifndef SMALLBOX_H
#define SMALLBOX_H

#include <stddef.h>
#include <stdio.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <time.h>

#ifndef S_ISVTX
#define S_ISVTX 01000
#endif

extern char g_buf[8192];

typedef int (*cmd_fn_t)(int argc, char **argv);

const char *sb_base(const char *path);
char *sb_join(const char *a, const char *b);
int sb_mkdir_p(const char *path, mode_t mode);
int sb_mkdir_parent(const char *path, mode_t mode);
void sb_mode_string(mode_t mode, char out[11]);
void sb_time_string(time_t t, char out[32]);
int sb_read_line(FILE *fp, char **buf, size_t *cap);
FILE *sb_open_input(const char *path, const char *prog);
int sb_close_input(FILE *fp);
void sb_human(unsigned long long v, char *out, size_t n);
int sb_parse_ll(const char *s, long long *out);
int sb_is_dir(const char *path);
int parse_octal_mode(const char *s, mode_t *out);

int cmd_list(int argc, char **argv);
int cmd_copy(int argc, char **argv);
int cmd_move(int argc, char **argv);
int cmd_remove(int argc, char **argv);
int cmd_makedir(int argc, char **argv);
int cmd_link(int argc, char **argv);
int cmd_perm(int argc, char **argv);
int cmd_owner(int argc, char **argv);
int cmd_touch(int argc, char **argv);

int cmd_read(int argc, char **argv);
int cmd_top(int argc, char **argv);
int cmd_bottom(int argc, char **argv);
int cmd_count(int argc, char **argv);
int cmd_find(int argc, char **argv);
int cmd_cut(int argc, char **argv);
int cmd_replace(int argc, char **argv);
int cmd_sort(int argc, char **argv);
int cmd_unique(int argc, char **argv);

int cmd_procs(int argc, char **argv);
int cmd_stop(int argc, char **argv);
int cmd_sysinfo(int argc, char **argv);
int cmd_uptime(int argc, char **argv);
int cmd_disk(int argc, char **argv);
int cmd_size(int argc, char **argv);
int cmd_memory(int argc, char **argv);
int cmd_env(int argc, char **argv);
int cmd_user(int argc, char **argv);

int cmd_clear(int argc, char **argv);
int cmd_print(int argc, char **argv);
int cmd_repeat(int argc, char **argv);
int cmd_wait(int argc, char **argv);
int cmd_range(int argc, char **argv);

int cmd_hash(int argc, char **argv);
int cmd_encode(int argc, char **argv);

#endif
