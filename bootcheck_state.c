/* bootcheck_state.c - Boot Check's per-boot store, good settings and once-per-change state (SRS 4.3). See bootcheck.h.
 *
 * Storage (Task 6): <cache>/boots/NNNNNN-<boot id>.snap, one per start-up (seq zero-padded, taken with O_EXCL; at most
 * BC_HISTORY_MAX kept, the lowest seq removed; ordered by seq, never by time), <data>/good.snap (the good settings),
 * <data>/notified.txt ("v <key> <value>" per item told, "end <boot id>" for the ending told and "end.class <boot id> <class>"
 * for the class that was told), <data>/state.lock (flock).
 * <cache> = $XDG_CACHE_HOME/srs/boot-check, <data> = $XDG_DATA_HOME/srs/boot-check (not the cache, so cleaners keep the
 * good settings). The first complete part of a start-up is the one kept; a stored part is never replaced (but the ending read as the user, by srs-root's: X6). Told once per
 * change: an item is due when it differs from good and from the value last told (by more than its tolerance); a value
 * back to good drops its line (a measured one only within half its tolerance); an unreadable item never touches it.
 *
 * SRS is Copyright (C) 2026 by Eugene Flanagin. Licensed under GPL-3.0-or-later. */
#include "bootcheck.h"
#include "bootcheck_share.h"   /* the helpers shared by the command line, the report item and the page (below) */

#include <ctype.h>
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <math.h>
#include <pthread.h>
#include <pwd.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/file.h>
#include <sys/stat.h>
#include <unistd.h>

/* the short names of the settings, identity and measured items, for "settings changed since that run: FCLK, CO" */
const char *bc_short(const char *key)
{
    static const struct { const char *key, *name; } exact[] = {
        { "mem.fclk", "FCLK" }, { "mem.uclk", "UCLK" }, { "mem.mclk", "MCLK" }, { "mem.mts", "memory speed" },
        { "mem.ratio", "UCLK:MCLK" }, { "mem.expo", "EXPO" }, { "mem.interleave", "interleaving" }, { "mem.dimms", "DIMMs" },
        { "cpu.eclk", "eCLK" }, { "cpu.boost", "boost" }, { "cpu.fmax", "Fmax" }, { "cpu.epp", "EPP" },
        { "cpu.pstate_driver", "CPU driver" }, { "board", "board" }, { "cpu.model", "CPU" },
        { "os.x3d_mode", "X3D switch" },   /* 4.3 Task 28: a software item; named here for any later use of its short name */
    };
    static const struct { const char *prefix, *name; } prefix[] = {   /* "<prefix><something>" */
        { "mem.timing.", "memory timings" }, { "cpu.co.", "CO" }, { "cpu.pbo.", "PBO" }, { "bios.", "BIOS" },
    };
    if (!key) return "";
    for (size_t i = 0; i < sizeof exact / sizeof *exact; i++)
        if (!strcmp(key, exact[i].key)) return exact[i].name;
    for (size_t i = 0; i < sizeof prefix / sizeof *prefix; i++) {
        size_t l = strlen(prefix[i].prefix);
        if (!strncmp(key, prefix[i].prefix, l) && key[l]) return prefix[i].name;
    }
    if (!strncmp(key, "gpu", 3)) {   /* gpu<n>.od.*, gpu<n>.power_cap_w, gpu<n>.vbios */
        const char *dot = strchr(key + 3, '.');
        if (dot) {
            if (!strncmp(dot + 1, "od.", 3) && dot[4]) return "GPU tuning";
            if (!strcmp(dot + 1, "power_cap_w")) return "GPU power limit";
            if (!strcmp(dot + 1, "vbios")) return "VBIOS";
        }
    }
    return key;
}

/* the kernel's boot ID without dashes, lower case; exactly 32 hex digits or -1. Test hook (SRS_TESTING=1 only):
   SRS_TEST_BOOTCHECK_BOOT_ID stands in for /proc/sys/kernel/random/boot_id (same rules) */
int bc_boot_id(char id[33])
{
    const char *t = getenv("SRS_TESTING"), *e = getenv("SRS_TEST_BOOTCHECK_BOOT_ID");
    char raw[128] = "";
    int n = 0;
    if (!id) return -1;
    id[0] = 0;
    if (t && !strcmp(t, "1") && e && *e) snprintf(raw, sizeof raw, "%s", e);
    else {
        FILE *f = fopen("/proc/sys/kernel/random/boot_id", "r");
        if (!f) return -1;
        if (!fgets(raw, sizeof raw, f)) raw[0] = 0;
        fclose(f);
    }
    for (const char *p = raw; *p && *p != '\n'; p++) {
        if (*p == '-') continue;
        if (!isxdigit((unsigned char)*p) || n >= 32) { id[0] = 0; return -1; }
        id[n++] = (char)tolower((unsigned char)*p);
    }
    id[n] = 0;
    if (n != 32) { id[0] = 0; return -1; }
    return 0;
}

/* ---- the folders ------------------------------------------------------------------------------------------------- */
/* $<env>/srs/boot-check, or $HOME/<fallback>/srs/boot-check when the variable is unset, empty or not absolute (XDG rule) */
static int base_dir(const char *env, const char *fallback, char *out, size_t n)
{
    const char *x = getenv(env);
    int r;
    if (x && x[0] == '/') r = snprintf(out, n, "%s/srs", x);
    else {
        const char *h = getenv("HOME");
        if (!h || h[0] != '/') {
            struct passwd *pw = getpwuid(getuid());
            h = pw && pw->pw_dir && pw->pw_dir[0] == '/' ? pw->pw_dir : NULL;
        }
        if (!h) return -1;
        r = snprintf(out, n, "%s/%s/srs", h, fallback);
    }
    return r < 0 || (size_t)r >= n ? -1 : 0;
}

static int mkdirs(const char *path)   /* mkdir -p; folders it makes are 0700 */
{
    char b[PATH_MAX];
    if (snprintf(b, sizeof b, "%s", path) >= (int)sizeof b) return -1;
    for (char *q = b + 1; *q; q++)
        if (*q == '/') { *q = 0; if (mkdir(b, 0700) && errno != EEXIST) return -1; *q = '/'; }
    if (mkdir(b, 0700) && errno != EEXIST) return -1;
    struct stat st;
    return stat(b, &st) == 0 && S_ISDIR(st.st_mode) ? 0 : -1;
}

static int state_dir(const char *env, const char *fallback, char *out, size_t n)   /* <base>/srs/boot-check, made, 0700 */
{
    char b[PATH_MAX];
    if (base_dir(env, fallback, b, sizeof b)) return -1;
    int r = snprintf(out, n, "%s/boot-check", b);
    if (r < 0 || (size_t)r >= n || mkdirs(out)) { if (n) out[0] = 0; return -1; }
    chmod(out, 0700);   /* ours alone, even when an older copy was made wider */
    return 0;
}

int bc_dirs(char *cache, size_t cn, char *data, size_t dn)
{
    if (cache && cn) cache[0] = 0;
    if (data && dn) data[0] = 0;
    if (!cache || !data) return -1;
    if (state_dir("XDG_CACHE_HOME", ".cache", cache, cn) || state_dir("XDG_DATA_HOME", ".local/share", data, dn)) {
        if (cn) cache[0] = 0;
        if (dn) data[0] = 0;
        return -1;
    }
    return 0;
}

static int path_in(char *out, size_t n, const char *dir, const char *name)
{
    int r = snprintf(out, n, "%s/%s", dir, name);
    return r < 0 || (size_t)r >= n ? -1 : 0;
}

/* text through a temp file in the same folder, fsync, rename; 0600 */
static int write_atomic(const char *path, const char *text)
{
    char tmp[PATH_MAX];
    if (snprintf(tmp, sizeof tmp, "%s.XXXXXX", path) >= (int)sizeof tmp) return -1;
    int fd = mkstemp(tmp);
    if (fd < 0) return -1;
    size_t len = strlen(text), off = 0;
    int bad = fchmod(fd, 0600) != 0;
    while (!bad && off < len) {
        ssize_t w = write(fd, text + off, len - off);
        if (w < 0 && errno == EINTR) continue;
        if (w <= 0) bad = 1; else off += (size_t)w;
    }
    if (!bad && fsync(fd)) bad = 1;
    if (close(fd)) bad = 1;
    if (bad || rename(tmp, path)) { unlink(tmp); return -1; }
    return 0;
}

/* <data>/state.lock (flock): held only inside bc_update, bc_mark_notified, bc_keep, bc_accept_all (and bc_due's drop of a
   line that went back to good). The login step's <data>/login.lock is another file, so none of these waits for the settle.
   Never taken twice in one call: the helpers below run with it held. */
static int lock_state(const char *data)
{
    char p[PATH_MAX];
    if (path_in(p, sizeof p, data, "state.lock")) return -1;
    int fd = open(p, O_RDWR | O_CREAT | O_CLOEXEC | O_NOFOLLOW, 0600);
    if (fd < 0) return -1;
    while (flock(fd, LOCK_EX)) {
        if (errno != EINTR) { close(fd); return -1; }
    }
    return fd;
}

static void unlock_state(int fd) { if (fd >= 0) close(fd); }   /* closing drops the flock */

/* ---- the per-boot files: <cache>/boots/NNNNNN-<boot id>.snap --------------------------------------------------------- */
static int is_id(const char *s)   /* 32 lower-case hex */
{
    if (!s || strlen(s) != 32) return 0;
    for (; *s; s++)
        if (!isxdigit((unsigned char)*s) || isupper((unsigned char)*s)) return 0;
    return 1;
}

/* NNNNNN-<32 lower-case hex>.snap and nothing else (a writer's leftover <name>.XXXXXX is not one) */
static int parse_name(const char *nm, int *seq, char id[33])
{
    if (strlen(nm) != 6 + 1 + 32 + 5) return 0;   /* first: the checks below index into the name */
    for (int d = 0; d < 6; d++)
        if (!isdigit((unsigned char)nm[d])) return 0;
    if (nm[6] != '-' || strcmp(nm + 6 + 1 + 32, ".snap")) return 0;
    char x[33];
    memcpy(x, nm + 7, 32);
    x[32] = 0;
    if (!is_id(x)) return 0;
    *seq = atoi(nm);
    if (id) memcpy(id, x, 33);
    return 1;
}

typedef struct { int seq; char id[33]; } bc_ent;

static int ent_desc(const void *a, const void *b)   /* highest seq first */
{
    int x = ((const bc_ent *)a)->seq, y = ((const bc_ent *)b)->seq;
    return x < y ? 1 : x > y ? -1 : 0;
}

/* the stored boots, newest (highest seq) first; *out is malloc'd (free it); -1 = no state folder */
static int list_boots(const char *bdir, bc_ent **out)
{
    *out = NULL;
    DIR *d = opendir(bdir);
    if (!d) return errno == ENOENT ? 0 : -1;
    int n = 0, cap = 0;
    bc_ent *v = NULL;
    struct dirent *e;
    while ((e = readdir(d))) {
        bc_ent x;
        if (!parse_name(e->d_name, &x.seq, x.id)) continue;
        if (n == cap) {
            bc_ent *nv = realloc(v, (size_t)(cap = cap ? cap * 2 : 64) * sizeof *v);
            if (!nv) { free(v); closedir(d); return -1; }
            v = nv;
        }
        v[n++] = x;
    }
    closedir(d);
    if (n > 1) qsort(v, (size_t)n, sizeof *v, ent_desc);
    *out = v;
    return n;
}

static int boots_dir(char *out, size_t n, char *data, size_t dn)   /* <cache>/boots (made); data = <data> */
{
    char cache[PATH_MAX];
    if (bc_dirs(cache, sizeof cache, data, dn)) return -1;
    if (path_in(out, n, cache, "boots") || mkdirs(out)) return -1;
    return 0;
}

/* The readers' paths: the same folders, never made. A missing folder reads as "nothing stored" (a report run as root with
   the user's HOME, or the [bootcheck] item before the first `boot-check`, must not leave folders behind). Only the writers
   (bc_update, bc_accept_all, bc_keep, bc_mark_notified, bc_due's drop, bc_opts_save) and bc_dirs itself make them. */
static int dirs_ro(char *cache, size_t cn, char *data, size_t dn)
{
    char b[PATH_MAX];
    int r;
    if (base_dir("XDG_CACHE_HOME", ".cache", b, sizeof b)) return -1;
    if ((r = snprintf(cache, cn, "%s/boot-check", b)) < 0 || (size_t)r >= cn) return -1;
    if (base_dir("XDG_DATA_HOME", ".local/share", b, sizeof b)) return -1;
    if ((r = snprintf(data, dn, "%s/boot-check", b)) < 0 || (size_t)r >= dn) return -1;
    return 0;
}

static int boots_dir_ro(char *out, size_t n, char *data, size_t dn)   /* <cache>/boots, not made */
{
    char cache[PATH_MAX];
    if (dirs_ro(cache, sizeof cache, data, dn)) return -1;
    return path_in(out, n, cache, "boots");
}

static void boot_file(char *out, size_t n, const char *bdir, int seq, const char *id)
{
    snprintf(out, n, "%s/%06d-%s.snap", bdir, seq, id);
}

/* read one stored boot; the file name's seq is the one used */
static int read_ent(const char *bdir, const bc_ent *e, bc_snap *s)
{
    char p[PATH_MAX];
    boot_file(p, sizeof p, bdir, e->seq, e->id);
    if (bc_snap_read(p, s)) return -1;
    s->seq = e->seq;
    snprintf(s->boot_id, sizeof s->boot_id, "%s", e->id);
    return 0;
}

/* ---- snapshot helpers ---------------------------------------------------------------------------------------------- */
static void snap_del(bc_snap *s, int i)
{
    memmove(&s->it[i], &s->it[i + 1], (size_t)(s->n - i - 1) * sizeof s->it[0]);
    s->n--;
}

static void snap_del_key(bc_snap *s, const char *key)
{
    for (int i = 0; i < s->n; i++)
        if (!strcmp(s->it[i].key, key)) { snap_del(s, i); return; }
}

/* s holds an unread group over key: an ok=0 item whose key is a dot-prefix parent of key (as bootcheck_snap.c) */
static int unread_group(const bc_snap *s, const char *key)
{
    for (int i = 0; i < s->n; i++) {
        const bc_item *p = &s->it[i];
        size_t l = strlen(p->key);
        if (!p->ok && !strncmp(key, p->key, l) && key[l] == '.') return 1;
    }
    return 0;
}

/* key is not readable in s: its item is ok=0, or it is missing while its part was not read or an unread group covers it.
   part = the part the key belongs to (from the other snapshot's item; 0 = not known) */
static int unreadable_in(const bc_snap *s, const char *key, int part)
{
    const bc_item *it = bc_snap_get(s, key);
    if (it) return !it->ok || !(s->parts & it->part);
    if (part && !(s->parts & part)) return 1;
    if (!part && (s->parts & (BC_PART_ROOT | BC_PART_USER)) != (BC_PART_ROOT | BC_PART_USER)) return 1;
    return unread_group(s, key);
}

/* the part of now that is complete enough to store (Task 6): root only with this boot's boot.txt (the collector sets the bit
   only then), the user part when the caller says the settle is over (want), the end unless it is "not known" - whoever
   read it (4.3 final review, B1: srs-root's journal queries can time out at boot, and a later reading may still answer);
   the one "not known" that is stored is "the journal keeps only this start-up", which no later reading changes */
static int complete_parts(const bc_snap *now, int want)
{
    int p = now->parts & want & (BC_PART_ROOT | BC_PART_USER);
    if ((want & BC_PART_END) && (now->parts & BC_PART_END) && (now->end.cls != BE_NOT_KNOWN || !strcmp(now->end.why, BE_WHY_ONLY_THIS)))
        p |= BC_PART_END;
    return p;
}

/* now = what is stored (st), plus the caller's own items of the parts not stored (shown as they are, never compared);
   m = scratch the size of a snapshot */
static void merge_view(const bc_snap *st, bc_snap *now, bc_snap *m)
{
    memcpy(m, st, sizeof *m);
    for (int i = 0; i < now->n; i++)
        if (!(st->parts & now->it[i].part) && !bc_snap_get(m, now->it[i].key))
            bc_snap_set(m, now->it[i].key, now->it[i].part, now->it[i].ok, now->it[i].val);
    if (!(st->parts & BC_PART_END)) m->end = now->end;
    if (!(st->parts & BC_PART_ROOT)) m->t_root = 0;
    if (!(st->parts & BC_PART_USER)) m->t_user = 0;
    memcpy(now, m, sizeof *now);
}

/* ---- bc_update ----------------------------------------------------------------------------------------------------- */
static void say(char *why, size_t wn, const char *s) { if (why && wn) snprintf(why, wn, "%s", s); }

int bc_update(bc_snap *now, int want, char *why, size_t wn)
{
    say(why, wn, "");
    if (!now) { say(why, wn, "no snapshot"); return -1; }
    if (!now->boot_id[0]) {
        char id[33];
        if (bc_boot_id(id)) { say(why, wn, "the boot ID could not be read"); return -1; }
        snprintf(now->boot_id, sizeof now->boot_id, "%s", id);
    }
    if (!is_id(now->boot_id)) { say(why, wn, "not a boot ID"); return -1; }
    char bdir[PATH_MAX], data[PATH_MAX], p[PATH_MAX];
    if (boots_dir(bdir, sizeof bdir, data, sizeof data)) { say(why, wn, "the Boot Check folders could not be made"); return -1; }
    bc_snap *st = calloc(1, sizeof *st), *m = calloc(1, sizeof *m);
    if (!st || !m) { free(st); free(m); say(why, wn, "out of memory"); return -1; }
    int lk = lock_state(data);
    if (lk < 0) { free(st); free(m); say(why, wn, "the Boot Check lock could not be taken"); return -1; }

    bc_ent *v = NULL;
    int n = list_boots(bdir, &v), seq = 0, have = 0, top = 0, dirty = 0;
    if (n < 0) { unlock_state(lk); free(st); free(m); say(why, wn, "the Boot Check folder could not be read"); return -1; }
    for (int i = 0; i < n; i++) {
        if (v[i].seq > top) top = v[i].seq;
        if (!strcmp(v[i].id, now->boot_id)) seq = v[i].seq;   /* list is newest first: the oldest file of the boot wins */
    }
    if (seq) {
        bc_ent e = { seq, "" };
        memcpy(e.id, now->boot_id, 33);
        if (read_ent(bdir, &e, st) == 0) have = 1;
        else dirty = 1;   /* reserved but never written (or damaged): this boot's file all the same, written again below */
    } else {
        /* a new boot: the next seq, the name taken with O_EXCL */
        for (seq = top + 1; seq < 1000000; seq++) {
            boot_file(p, sizeof p, bdir, seq, now->boot_id);
            int fd = open(p, O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC | O_NOFOLLOW, 0600);
            if (fd >= 0) { close(fd); break; }
            if (errno != EEXIST) { seq = 1000000; break; }
        }
        if (seq >= 1000000) { unlock_state(lk); free(v); free(st); free(m); say(why, wn, "the boot's file could not be made"); return -1; }
        dirty = 1;
    }
    if (!have) {
        memset(st, 0, sizeof *st);
        st->format = BC_FORMAT;
        snprintf(st->boot_id, sizeof st->boot_id, "%s", now->boot_id);
    }
    st->seq = seq;

    /* add the complete parts not stored yet; a stored part is never replaced, but for one case (4.3 final review, X6): the
       ending read as the user (the login step cannot wait for srs-root) gives way to srs-root's own, which has more to go on
       (the pstore records, journal lines a user may not read). srs-root's ending is final, and its "not known" replaces
       nothing */
    int full = complete_parts(now, want), add = full & ~st->parts;
    if ((full & st->parts & BC_PART_END) && now->end.from_root && !st->end.from_root && now->end.cls != BE_NOT_KNOWN) {
        st->end = now->end;
        dirty = 1;
    }
    for (int part = BC_PART_ROOT; part <= BC_PART_USER; part <<= 1) {
        if (!(add & part)) continue;
        for (int i = st->n - 1; i >= 0; i--)   /* nothing of that part should be there; never let it mix */
            if (st->it[i].part == part) snap_del(st, i);
        for (int i = 0; i < now->n; i++)
            if (now->it[i].part == part) bc_snap_set(st, now->it[i].key, part, now->it[i].ok, now->it[i].val);
        if (part == BC_PART_ROOT) st->t_root = now->t_root;
        else st->t_user = now->t_user;
    }
    if (add & BC_PART_END) st->end = now->end;
    st->parts |= add;
    if (add) dirty = 1;
    int stored_ok = 1;
    if (dirty) {
        boot_file(p, sizeof p, bdir, seq, now->boot_id);
        if (bc_snap_write(p, st)) stored_ok = 0;
    }

    /* at most BC_HISTORY_MAX boots: the lowest seqs go (never this boot's) */
    if (seq > top) {   /* a new file: list again with it */
        free(v);
        n = list_boots(bdir, &v);
    }
    for (int i = n - 1, kept = n; i >= 0 && kept > BC_HISTORY_MAX; i--) {
        if (!strcmp(v[i].id, now->boot_id)) continue;
        boot_file(p, sizeof p, bdir, v[i].seq, v[i].id);
        if (!unlink(p) || errno == ENOENT) kept--;
    }
    free(v);
    unlock_state(lk);
    if (!stored_ok) { free(st); free(m); say(why, wn, "the boot's file could not be written"); return -1; }

    merge_view(st, now, m);
    free(st);
    free(m);
    if ((want & BC_PART_ROOT) && !(now->parts & BC_PART_ROOT)) say(why, wn, "the root data for this start-up is not there yet");
    else if ((want & BC_PART_USER) && !(now->parts & BC_PART_USER)) say(why, wn, "this start-up's settings were not read yet");
    return now->parts;
}

/* ---- good settings ------------------------------------------------------------------------------------------------- */
static int good_path(char *out, size_t n, char *data, size_t dn, int make)   /* make: the writers only */
{
    char cache[PATH_MAX];
    if (make ? bc_dirs(cache, sizeof cache, data, dn) : dirs_ro(cache, sizeof cache, data, dn)) return -1;
    return path_in(out, n, data, "good.snap");
}

int bc_good(bc_snap *good)
{
    char p[PATH_MAX], data[PATH_MAX];
    if (!good || good_path(p, sizeof p, data, sizeof data, 0)) return -1;
    return bc_snap_read(p, good) ? -1 : 0;
}

/* ---- notified.txt: "v <key> <value>" per item told, "end <boot id>" per ending told --------------------------------- */
/* (4.3 final review, X6: "end.class <boot id> <class key>" after an "end" line = the class that was told, so that an ending
   srs-root later corrects to another class can be told once more; an "end" line without one is told for good) */
typedef struct {
    int n; struct { char key[BC_KEY], val[BC_VAL]; } v[BC_MAX_ITEMS];
    int ne; char end[8][33], cls[8][24];
} bc_told;

static void told_read(const char *data, bc_told *t)
{
    memset(t, 0, sizeof *t);
    char p[PATH_MAX];
    if (path_in(p, sizeof p, data, "notified.txt")) return;
    FILE *f = fopen(p, "r");
    if (!f) return;
    char *buf = NULL;
    size_t cap = 0;
    ssize_t r;
    while ((r = getline(&buf, &cap, f)) > 0) {
        if (memchr(buf, 0, (size_t)r)) continue;
        size_t l = (size_t)r;
        while (l && (buf[l - 1] == '\n' || buf[l - 1] == '\r')) l--;
        buf[l] = 0;
        if (!strncmp(buf, "v ", 2)) {
            char *k = buf + 2, *sp = strchr(k, ' ');
            const char *val = "";
            if (sp) { *sp = 0; val = sp + 1; }
            if (!*k || strlen(k) >= BC_KEY || t->n >= BC_MAX_ITEMS) continue;
            int i;
            for (i = 0; i < t->n && strcmp(t->v[i].key, k); i++) {}
            if (i == t->n) t->n++;
            snprintf(t->v[i].key, sizeof t->v[i].key, "%s", k);
            snprintf(t->v[i].val, sizeof t->v[i].val, "%s", val);
        } else if (!strncmp(buf, "end ", 4) && is_id(buf + 4) && t->ne < 8) {
            snprintf(t->end[t->ne++], 33, "%s", buf + 4);
        } else if (!strncmp(buf, "end.class ", 10) && l > 43 && buf[42] == ' ') {
            buf[42] = 0;
            if (is_id(buf + 10) && be_class_of_key(buf + 43) >= 0)
                for (int i = 0; i < t->ne; i++)
                    if (!strcmp(t->end[i], buf + 10)) snprintf(t->cls[i], sizeof t->cls[i], "%s", buf + 43);
        }
    }
    free(buf);
    fclose(f);
}

static int told_write(const char *data, const bc_told *t)
{
    char p[PATH_MAX];
    if (path_in(p, sizeof p, data, "notified.txt")) return -1;
    size_t cap = 128 + (size_t)t->n * (BC_KEY + BC_VAL + 16) + (size_t)t->ne * 128, o = 0;
    char *b = malloc(cap);
    if (!b) return -1;
    o += (size_t)snprintf(b + o, cap - o, "# SRS Boot Check: what was already told (once per change)\n");
    for (int i = 0; i < t->n; i++) {
        o += (size_t)snprintf(b + o, cap - o, "v %s ", t->v[i].key);
        for (const char *s = t->v[i].val; *s && o + 2 < cap; s++) b[o++] = (unsigned char)*s < ' ' || *s == 0x7f ? ' ' : *s;
        b[o++] = '\n';
        b[o] = 0;
    }
    for (int i = 0; i < t->ne; i++) {
        o += (size_t)snprintf(b + o, cap - o, "end %s\n", t->end[i]);
        if (t->cls[i][0]) o += (size_t)snprintf(b + o, cap - o, "end.class %s %s\n", t->end[i], t->cls[i]);
    }
    int r = write_atomic(p, b);
    free(b);
    return r;
}

static int told_find(const bc_told *t, const char *key)
{
    for (int i = 0; i < t->n; i++)
        if (!strcmp(t->v[i].key, key)) return i;
    return -1;
}

static void told_drop(bc_told *t, int i)
{
    memmove(&t->v[i], &t->v[i + 1], (size_t)(t->n - i - 1) * sizeof t->v[0]);
    t->n--;
}

static int num_of(const char *s, double *v)
{
    char *e;
    errno = 0;
    double x = strtod(s, &e);
    if (e == s || errno || !isfinite(x)) return 0;
    *v = x;
    return 1;
}

/* the value told before and this one are the same change: within the key's tolerance, or the same text */
static int same_told(const char *key, const char *a, const char *b)
{
    double tol = bc_tol_of(key), x, y;
    if (tol > 0 && num_of(a, &x) && num_of(b, &y)) return fabs(x - y) <= tol + 1e-9;
    return !strcmp(a, b);
}

/* now's value of key is back to the good one: both readable and the same (a measured item only within half its
   tolerance, strictly), or missing on both sides with now fully read */
static int back_to_good(const bc_snap *good, const bc_snap *now, const char *key)
{
    const bc_item *g = bc_snap_get(good, key), *n = bc_snap_get(now, key);
    if (n || g) {
        if (!g || !n || !g->ok || !n->ok || !(now->parts & n->part)) return 0;
        if (bc_kind_of(key) == BC_MEASURED) {
            double tol = bc_tol_of(key), x, y;
            if (tol > 0 && num_of(g->val, &x) && num_of(n->val, &y)) return fabs(x - y) < tol / 2 - 1e-9;
        }
        return bc_same(g, n);
    }
    return !unreadable_in(now, key, 0);
}

/* ---- due ----------------------------------------------------------------------------------------------------------- */
int bc_due(const bc_snap *now, const bc_diffs *vs_good, const bc_opts *o, bc_diffs *due)
{
    if (due) memset(due, 0, sizeof *due);
    if (!now || !due) return 0;
    char cache[PATH_MAX], data[PATH_MAX];
    if (bc_dirs(cache, sizeof cache, data, sizeof data)) return 0;
    bc_snap *good = calloc(1, sizeof *good);
    bc_told *t = calloc(1, sizeof *t);
    if (!good || !t) { free(good); free(t); return 0; }
    if (bc_good(good)) { free(good); free(t); return 0; }   /* no good settings yet: nothing is a change */
    told_read(data, t);

    /* values back to good drop their line, so the same bad value later is told again (unreadable ones keep it) */
    int drop = 0;
    for (int i = 0; i < t->n; i++)
        if (back_to_good(good, now, t->v[i].key)) drop = 1;
    if (drop) {
        int lk = lock_state(data);
        if (lk >= 0) {
            told_read(data, t);   /* under the lock: what is there now */
            int changed = 0;
            for (int i = t->n - 1; i >= 0; i--)
                if (back_to_good(good, now, t->v[i].key)) { told_drop(t, i); changed = 1; }
            if (changed) told_write(data, t);
            unlock_state(lk);
        }
    }

    if (vs_good) {
        for (int i = 0; i < vs_good->n && due->n < BC_MAX_ITEMS; i++) {
            const bc_diff *d = &vs_good->d[i];
            int kind = bc_kind_of(d->key);
            if (kind < 0) continue;   /* an unknown key is informational, never told */
            if (kind == BC_SOFTWARE && !(o && o->notify_software)) continue;
            const bc_item *g = bc_snap_get(good, d->key);
            if (d->state != BC_D_ADDED && !g) continue;   /* not a difference from these good settings */
            if (d->state == BC_D_REMOVED ? unreadable_in(now, d->key, g ? g->part : 0)
                                         : (!bc_snap_get(now, d->key) || unreadable_in(now, d->key, 0))) continue;
            int k = told_find(t, d->key);
            if (k >= 0 && same_told(d->key, t->v[k].val, d->now)) continue;   /* told already */
            due->d[due->n++] = *d;
        }
        due->unreadable = vs_good->unreadable;
    }
    free(good);
    free(t);
    return due->n;
}

int bc_end_due(const bc_snap *now, const bc_opts *o)
{
    if (!now || !(now->parts & BC_PART_END) || !is_id(now->boot_id)) return 0;
    if (!be_notifies(&now->end, o ? o->notify_clean : 0)) return 0;
    char cache[PATH_MAX], data[PATH_MAX];
    if (dirs_ro(cache, sizeof cache, data, sizeof data)) return 0;
    bc_told *t = calloc(1, sizeof *t);
    if (!t) return 0;
    told_read(data, t);
    /* once per start-up; again only when the class is no longer the one that was told (X6: srs-root's ending replaced the
       one read as the user) - the same class is never told twice, and a line with no class recorded is told for good */
    int due = 1;
    for (int i = 0; i < t->ne; i++)
        if (!strcmp(t->end[i], now->boot_id)) due = t->cls[i][0] && strcmp(t->cls[i], be_class_key(now->end.cls));
    free(t);
    return due;
}

int bc_mark_notified(const bc_snap *now, const bc_diffs *due, int end)
{
    if (!now) return -1;
    char cache[PATH_MAX], data[PATH_MAX];
    if (bc_dirs(cache, sizeof cache, data, sizeof data)) return -1;
    bc_told *t = calloc(1, sizeof *t);
    if (!t) return -1;
    int lk = lock_state(data);
    if (lk < 0) { free(t); return -1; }
    told_read(data, t);
    for (int i = 0; due && i < due->n; i++) {
        const bc_diff *d = &due->d[i];
        if (unreadable_in(now, d->key, 0) && d->state != BC_D_REMOVED) continue;   /* never for an unreadable item */
        int k = told_find(t, d->key);
        if (k < 0) {
            if (t->n >= BC_MAX_ITEMS) continue;
            k = t->n++;
        }
        /* the value is now's own (the caller may pass keys only, Task 7); a removed item (not in now) records "" */
        const bc_item *it = bc_snap_get(now, d->key);
        snprintf(t->v[k].key, sizeof t->v[k].key, "%s", d->key);
        snprintf(t->v[k].val, sizeof t->v[k].val, "%s", it ? it->val : d->state == BC_D_REMOVED ? "" : d->now);
    }
    if (end && is_id(now->boot_id)) {   /* only this boot's ending is remembered */
        t->ne = 1;
        snprintf(t->end[0], 33, "%s", now->boot_id);
        snprintf(t->cls[0], sizeof t->cls[0], "%s", now->parts & BC_PART_END ? be_class_key(now->end.cls) : "");
    }
    int r = told_write(data, t);
    unlock_state(lk);
    free(t);
    return r;
}

/* ---- "Keep this change" and "These are my good settings" ------------------------------------------------------------ */
int bc_keep(const bc_snap *now, const char *const *keys, int nkeys)
{
    if (!now || (nkeys > 0 && !keys)) return -1;
    char p[PATH_MAX], data[PATH_MAX];
    if (good_path(p, sizeof p, data, sizeof data, 1)) return -1;
    bc_snap *good = calloc(1, sizeof *good);
    bc_told *t = calloc(1, sizeof *t);
    if (!good || !t) { free(good); free(t); return -1; }
    int lk = lock_state(data);
    if (lk < 0) { free(good); free(t); return -1; }
    int r = -1;
    if (bc_snap_read(p, good) == 0) {
        told_read(data, t);
        for (int i = 0; i < nkeys; i++) {
            const char *k = keys[i];
            if (!k) continue;
            const bc_item *n = bc_snap_get(now, k), *g = bc_snap_get(good, k);
            if (n) {
                if (!n->ok || !(now->parts & n->part)) continue;   /* not readable now: nothing to keep */
                bc_snap_set(good, k, n->part, 1, n->val);
                good->parts |= n->part & (BC_PART_ROOT | BC_PART_USER);
            } else if (g) {
                if (unreadable_in(now, k, g->part)) continue;
                snap_del_key(good, k);   /* the item is gone now (a card taken out): gone from good too */
            } else continue;
            int j = told_find(t, k);
            if (j >= 0) told_drop(t, j);
        }
        r = bc_snap_write(p, good) == 0 && told_write(data, t) == 0 ? 0 : -1;
    }
    unlock_state(lk);
    free(good);
    free(t);
    return r;
}

int bc_accept_all(const bc_snap *now)
{
    if (!now) return -1;
    char p[PATH_MAX], data[PATH_MAX];
    if (good_path(p, sizeof p, data, sizeof data, 1)) return -1;
    bc_snap *old = calloc(1, sizeof *old), *g = calloc(1, sizeof *g);
    bc_told *t = calloc(1, sizeof *t);
    if (!old || !g || !t) { free(old); free(g); free(t); return -1; }
    int lk = lock_state(data);
    if (lk < 0) { free(old); free(g); free(t); return -1; }
    int had = bc_snap_read(p, old) == 0;
    told_read(data, t);
    /* good = now (the parts read), but an item not readable now keeps its old good value */
    g->format = BC_FORMAT;
    snprintf(g->boot_id, sizeof g->boot_id, "%s", now->boot_id);
    g->seq = now->seq;
    g->t_root = now->t_root;
    g->t_user = now->t_user;
    g->parts = now->parts & (BC_PART_ROOT | BC_PART_USER);
    for (int i = 0; i < now->n; i++)
        if (now->parts & now->it[i].part) bc_snap_set(g, now->it[i].key, now->it[i].part, now->it[i].ok, now->it[i].val);
    for (int i = 0; had && i < old->n; i++) {
        const bc_item *o = &old->it[i];
        if (!o->ok || !(old->parts & o->part) || !unreadable_in(now, o->key, o->part)) continue;
        bc_snap_set(g, o->key, o->part, 1, o->val);
        g->parts |= o->part & (BC_PART_ROOT | BC_PART_USER);
        if (o->part == BC_PART_ROOT && !(now->parts & BC_PART_ROOT)) g->t_root = old->t_root;
        if (o->part == BC_PART_USER && !(now->parts & BC_PART_USER)) g->t_user = old->t_user;
    }
    /* the notified lines of everything accepted go; an item kept from the old good keeps its line */
    for (int i = t->n - 1; i >= 0; i--) {
        const bc_item *o = had ? bc_snap_get(old, t->v[i].key) : NULL;
        int kept_old = o && o->ok && (old->parts & o->part) && unreadable_in(now, o->key, o->part);
        if (!kept_old) told_drop(t, i);
    }
    int r = bc_snap_write(p, g) == 0 && told_write(data, t) == 0 ? 0 : -1;
    unlock_state(lk);
    free(old);
    free(g);
    free(t);
    return r;
}

/* ---- history ------------------------------------------------------------------------------------------------------- */
int bc_history(bc_snap *out, int max)
{
    if (!out || max <= 0) return 0;
    char bdir[PATH_MAX], data[PATH_MAX];
    if (boots_dir_ro(bdir, sizeof bdir, data, sizeof data)) return 0;
    bc_ent *v = NULL;
    int n = list_boots(bdir, &v), got = 0;
    for (int i = 0; i < n && got < max; i++)
        if (read_ent(bdir, &v[i], &out[got]) == 0) got++;   /* a file that does not read is skipped */
    free(v);
    return got;
}

int bc_prev(const bc_snap *now, bc_snap *prev)
{
    if (!now || !prev) return -1;
    char bdir[PATH_MAX], data[PATH_MAX];
    if (boots_dir_ro(bdir, sizeof bdir, data, sizeof data)) return -1;
    bc_ent *v = NULL;
    int n = list_boots(bdir, &v), below = now->seq;
    if (below <= 0 && is_id(now->boot_id))   /* not stored: its boot's seq, if any */
        for (int i = 0; i < n; i++)
            if (!strcmp(v[i].id, now->boot_id)) below = v[i].seq;
    int r = -1;
    for (int i = 0; i < n && r; i++) {   /* newest first: the first one below now's seq */
        if ((below > 0 && v[i].seq >= below) || !strcmp(v[i].id, now->boot_id)) continue;
        if (read_ent(bdir, &v[i], prev) == 0) r = 0;
    }
    free(v);
    return r;
}

int bc_snap_for_boot(const char *boot_id, bc_snap *out)
{
    if (!out || !is_id(boot_id)) return -1;
    char bdir[PATH_MAX], data[PATH_MAX];
    if (boots_dir_ro(bdir, sizeof bdir, data, sizeof data)) return -1;
    bc_ent *v = NULL;
    int n = list_boots(bdir, &v), r = -1;
    for (int i = n - 1; i >= 0 && r; i--)   /* the oldest file of that boot (the one bc_update uses) */
        if (!strcmp(v[i].id, boot_id) && read_ent(bdir, &v[i], out) == 0) r = 0;
    free(v);
    return r;
}

/* the short names in item-table order (bootcheck_snap.c's rows[]) */
static const char *const short_order[] = {
    "board", "BIOS", "CPU", "DIMMs", "VBIOS", "memory speed", "FCLK", "UCLK", "MCLK", "UCLK:MCLK", "EXPO", "memory timings",
    "interleaving", "CO", "PBO", "boost", "Fmax", "EPP", "CPU driver", "GPU tuning", "GPU power limit", "eCLK",
};
#define NSHORT ((int)(sizeof short_order / sizeof *short_order))

int bc_setting_changes(const bc_snap *then, const bc_snap *now, char *out, size_t n)
{
    if (out && n) out[0] = 0;
    if (!then || !now) return 0;
    bc_diffs *d = calloc(1, sizeof *d);
    if (!d) return 0;
    bc_compare(then, now, d);
    int seen[NSHORT + 1] = { 0 };
    const char *other[BC_MAX_ITEMS];
    int nother = 0;
    for (int i = 0; i < d->n; i++) {
        int kind = bc_kind_of(d->d[i].key);
        if (kind < 0 || kind == BC_SOFTWARE) continue;
        const char *s = bc_short(d->d[i].key);
        int j;
        for (j = 0; j < NSHORT && strcmp(short_order[j], s); j++) {}
        if (j < NSHORT) { seen[j] = 1; continue; }
        int dup = 0;   /* not in the list (a key added to the table later): after the rest, once */
        for (int k = 0; k < nother; k++) if (!strcmp(other[k], s)) dup = 1;
        if (!dup && nother < BC_MAX_ITEMS) other[nother++] = s;
    }
    int cnt = 0;
    size_t o = 0;
    for (int j = 0; j < NSHORT + nother; j++) {
        const char *s = j < NSHORT ? (seen[j] ? short_order[j] : NULL) : other[j - NSHORT];
        if (!s) continue;
        if (out && n && o < n) {
            int w = snprintf(out + o, n - o, "%s%s", cnt ? ", " : "", s);
            if (w > 0) o += (size_t)w;
        }
        cnt++;
    }
    free(d);
    return cnt;
}

/* ---- options: $XDG_CONFIG_HOME/srs/boot-check.conf ------------------------------------------------------------------ */
static int conf_path(char *out, size_t n, int make)
{
    char b[PATH_MAX];
    if (base_dir("XDG_CONFIG_HOME", ".config", b, sizeof b)) return -1;
    if (make && mkdirs(b)) return -1;
    return path_in(out, n, b, "boot-check.conf");
}

int bc_opts_load(bc_opts *o)
{
    if (!o) return -1;
    memset(o, 0, sizeof *o);   /* both off by default */
    char p[PATH_MAX], line[200];
    if (conf_path(p, sizeof p, 0)) return -1;
    FILE *f = fopen(p, "r");
    if (!f) return -1;
    while (fgets(line, sizeof line, f)) {
        int v;
        if (sscanf(line, "notify_clean=%d", &v) == 1) o->notify_clean = v != 0;
        else if (sscanf(line, "notify_software=%d", &v) == 1) o->notify_software = v != 0;
    }
    fclose(f);
    return 0;
}

int bc_opts_save(const bc_opts *o)
{
    if (!o) return -1;
    char p[PATH_MAX], text[300];
    if (conf_path(p, sizeof p, 1)) return -1;
    snprintf(text, sizeof text,
             "# SRS Boot Check options\n"
             "# notify_clean: also tell me after a normal shutdown; notify_software: also tell me about kernel and boot-option changes\n"
             "notify_clean=%d\nnotify_software=%d\n", o->notify_clean ? 1 : 0, o->notify_software ? 1 : 0);
    return write_atomic(p, text);
}

/* ---- shared by cmd_bootcheck (cli.c), the [bootcheck] item (sec_os.c) and the Boot Check page (bootcheck_gui.c) ---------
   One copy of the reading and of the sentences, so the three say the same thing. See bootcheck_share.h. */
void bc_root_cache(char *out, size_t n)
{
    const char *h = getenv("HOME");
    if (h && h[0] == '/') snprintf(out, n, "%s/.cache/srs/root", h);
    else snprintf(out, n, "%s", "");
}

/* matched by the inode (on btrfs the device numbers in /proc/locks and in stat differ); never takes the lock, so a login
   step that starts at the same moment is never turned away */
int bc_login_running(void)
{
    char cache[PATH_MAX], data[PATH_MAX], p[PATH_MAX], line[300];
    struct stat st;
    FILE *f;
    int hit = 0;
    if (dirs_ro(cache, sizeof cache, data, sizeof data) || path_in(p, sizeof p, data, "login.lock")) return 0;
    if (stat(p, &st) || !(f = fopen("/proc/locks", "re"))) return 0;
    while (!hit && fgets(line, sizeof line, f)) {
        char type[16];
        unsigned long ino;
        unsigned ma, mi;
        if (strstr(line, "->")) continue;   /* a waiter */
        if (sscanf(line, "%*d: %15s %*s %*s %*d %x:%x:%lu", type, &ma, &mi, &ino) == 4 && !strcmp(type, "FLOCK") && ino == (unsigned long)st.st_ino)
            hit = 1;
    }
    fclose(f);
    return hit;
}

static pthread_mutex_t read_mx = PTHREAD_MUTEX_INITIALIZER;   /* one reading at a time (the readers are not re-entrant) */

int bc_read_now(bc_snap *now, const char *id, const char *root_cache, int live_end, int wait)
{
    if (!now || !id) return -1;
    if (wait) pthread_mutex_lock(&read_mx);
    else if (pthread_mutex_trylock(&read_mx)) return -1;
    bc_snap *st = calloc(1, sizeof *st);
    int have = st && bc_snap_for_boot(id, st) == 0;
    memset(now, 0, sizeof *now);
    now->format = BC_FORMAT;
    snprintf(now->boot_id, sizeof now->boot_id, "%s", id);
    bc_collect_root(root_cache ? root_cache : "", now);
    if (!have || !(st->parts & BC_PART_USER)) bc_collect_user(now);   /* (a stored part is never replaced: not read again) */
    if (!have || !(st->parts & BC_PART_END)) {
        be_result *e = calloc(1, sizeof *e);
        if (e) {
            if (be_from_root(root_cache ? root_cache : "", e) < 0) {
                if (live_end) be_from_live(e);
                else if (e->cls != BE_NOT_KNOWN) {   /* (B1) a class srs-root could not finish, and the journal is not read here */
                    memset(e, 0, sizeof *e);
                    e->cls = BE_NOT_KNOWN;
                    e->from_root = 1;
                    snprintf(e->why, sizeof e->why, "srs-root could not read all of the last start-up's journal lines");
                }
            }
            now->end = *e;   /* (be_from_root's "not known" with why when it is not there and the journal is not read) */
            now->parts |= BC_PART_END;
            free(e);
        }
    } else if (!st->end.from_root) {   /* (X6) stored as the user read it: srs-root's own, once it is there, takes its place */
        be_result *e = calloc(1, sizeof *e);
        if (e && be_from_root(root_cache ? root_cache : "", e) == 0) {
            now->end = *e;
            now->parts |= BC_PART_END;
        }
        free(e);
    }
    free(st);
    pthread_mutex_unlock(&read_mx);
    return 0;
}

int bc_read_root(bc_snap *now, const char *root_cache)
{
    bc_snap *r, *m;
    int added = 0;
    if (!now) return -1;
    if (now->parts & BC_PART_ROOT) return 0;
    if (!(r = calloc(1, sizeof *r)) || !(m = calloc(1, sizeof *m))) { free(r); return -1; }
    r->format = BC_FORMAT;
    snprintf(r->boot_id, sizeof r->boot_id, "%s", now->boot_id);
    pthread_mutex_lock(&read_mx);
    bc_collect_root(root_cache ? root_cache : "", r);
    pthread_mutex_unlock(&read_mx);
    if (r->parts & BC_PART_ROOT) {   /* srs-root's items first (as bc_read_now reads them), then everything else of now */
        *m = *now;
        m->n = 0;
        for (int i = 0; i < r->n; i++) bc_snap_set(m, r->it[i].key, r->it[i].part, r->it[i].ok, r->it[i].val);
        for (int i = 0; i < now->n; i++)
            if (now->it[i].part != BC_PART_ROOT) bc_snap_set(m, now->it[i].key, now->it[i].part, now->it[i].ok, now->it[i].val);
        m->parts = now->parts | BC_PART_ROOT;
        m->t_root = r->t_root;
        *now = *m;
        added = 1;
    }
    free(r);
    free(m);
    return added;
}

int bc_view(bc_snap *now)
{
    if (!now) return -1;
    bc_snap *st = calloc(1, sizeof *st), *m = calloc(1, sizeof *m);
    if (!st || !m) { free(st); free(m); return -1; }
    if (bc_snap_for_boot(now->boot_id, st)) {   /* nothing stored for it: a snapshot with no parts */
        memset(st, 0, sizeof *st);
        st->format = BC_FORMAT;
        snprintf(st->boot_id, sizeof st->boot_id, "%s", now->boot_id);
    }
    merge_view(st, now, m);
    free(st);
    free(m);
    return now->parts;
}

int bc_accept_say(const bc_snap *now, char *msg, size_t mn)
{
    if (msg && mn) msg[0] = 0;
    if (!now || !(now->parts & (BC_PART_ROOT | BC_PART_USER))) {   /* an ending alone is no settings to mark as good */
        if (msg && mn) snprintf(msg, mn, "%s", BCW_ACCEPT_NONE);
        return 2;
    }
    if (bc_accept_all(now)) {
        if (msg && mn) snprintf(msg, mn, "the good settings could not be saved");
        return -1;
    }
    if (msg && mn) snprintf(msg, mn, "%s", BCW_MARKED);
    return 0;
}

void bc_parts_notes(const bc_snap *now, int user, int accept, const char *again, char *out, size_t n)
{
    size_t l;
    if (!out || !n) return;
    out[0] = 0;
    if (!now) return;
    if (!again) again = "Mark them again";
    if (!(now->parts & BC_PART_USER)) {
        if (accept && !user)
            snprintf(out, n, "The login step is still reading this start-up's desktop settings (CO, PBO, GPU tuning): only the start-up settings "
                             "were marked as good. %s in a few minutes.\n", again);
        else if (!user)
            snprintf(out, n, "The login step is still reading this start-up's desktop settings (CO, PBO, GPU tuning): they are shown as read now "
                             "and stored by it.\n");
        else snprintf(out, n, "This start-up's desktop settings are shown as read now.\n");
    }
    l = strlen(out);
    if (accept && !(now->parts & BC_PART_ROOT) && l < n)
        snprintf(out + l, n - l, "srs-root's data for this start-up is not there yet (BIOS, memory): only the desktop settings were marked as good. "
                                 "%s once it is there (Run as root, or Refresh root data at boot).\n", again);
}

static void say_add(char *msg, size_t mn, const char *lab, const char *what)
{
    size_t l = strlen(msg);
    if (l < mn) snprintf(msg + l, mn - l, "%s: %s\n", lab, what);
}

int bc_keep_say(const bc_snap *now, const bc_snap *good, const char *const *keys, int nkeys, char *msg, size_t mn)
{
    char lab[96], b[BC_VAL + 96];
    const char *take[64];
    int nt = 0;
    bc_diffs *d;
    if (!msg || !mn) return -2;
    msg[0] = 0;
    if (!now || !good || (nkeys > 0 && !keys)) return -2;
    if (!(d = calloc(1, sizeof *d))) return -2;
    bc_compare(good, now, d);
    for (int i = 0; i < nkeys && nt < 64; i++) {
        const char *k = keys[i];
        if (!k) continue;
        const bc_item *it = bc_snap_get(now, k), *g = bc_snap_get(good, k);
        int differs = 0;
        for (int j = 0; j < d->n; j++) if (!strcmp(d->d[j].key, k)) differs = 1;
        bc_item_label(k, lab, sizeof lab);
        if (!differs) {
            const bc_item *grp = NULL;
            for (int j = 0; j < now->n && !it; j++) {   /* an unread group over it ("cpu.co" for "cpu.co.3") */
                size_t l = strlen(now->it[j].key);
                if (!now->it[j].ok && !strncmp(k, now->it[j].key, l) && k[l] == '.') grp = &now->it[j];
            }
            if (it && !it->ok) { snprintf(b, sizeof b, "not readable now (%s); nothing kept.", it->val); say_add(msg, mn, lab, b); }
            else if (grp) { snprintf(b, sizeof b, "not readable now (%s); nothing kept.", grp->val); say_add(msg, mn, lab, b); }
            else if (it || g) say_add(msg, mn, lab, "not different from your good settings; nothing kept.");
            else say_add(msg, mn, lab, "not in this start-up's settings; nothing kept.");
            continue;
        }
        int part = it ? it->part : g ? g->part : 0;
        if (!(good->parts & part)) { say_add(msg, mn, lab, "your good settings do not have that part yet; nothing kept (to include it, mark all of this start-up's settings as good)."); continue; }
        if (!(now->parts & part)) { say_add(msg, mn, lab, "not stored for this start-up yet; nothing kept."); continue; }
        take[nt++] = k;
    }
    free(d);
    if (nt && bc_keep(now, take, nt)) return -1;
    for (int i = 0; i < nt; i++) { bc_item_label(take[i], lab, sizeof lab); say_add(msg, mn, lab, "kept in your good settings."); }
    return 0;
}
