/* aod.c - AMD's overclocking interface (AOD) detection (SRS 4.3, stream F3). See aod.h.
 *
 * What it does: looks in <root>/sys/bus/wmi/devices for the WMI device with AMD's GUID (case does not matter, an "-N"
 * suffix is allowed), reads where its `driver` link points, and lists the regular files of the device folder that are not
 * the WMI core's own (guid, instance_count, expensive, object_id, setable, uevent, modalias) by NAME ONLY. An attribute is
 * never opened, because a setting may be write-only; a read could fail, or worse, do something. Nothing is written, no
 * module is loaded, nothing is bound.
 *
 * Guard pattern for a later "apply at the next start-up" option (NOT in 4.3 - there is no write code in this file, and the
 * option waits until the kernel driver is merged and its attribute names are known). When it comes, it must:
 *   1. read each setting's min / max / step fresh from the firmware's own files before every write;
 *   2. refuse the setting when any of those is missing, zero or reversed (min > max);
 *   3. check ALL requested values before writing ANY of them;
 *   4. check that each value lines up with the firmware's step;
 *   5. never read back a value that can only be written.
 * Pattern from x3d-toggle (GPL-3.0-or-later, https://github.com/X3D-Toggle/x3d-toggle-main): src/aod.c's
 * aod_probe_knob_bounds, aod_validate_guarded_knob and aod_apply_limits. Idea and pattern only, no code copied.
 *
 * Calls no so_*, plat_* or bench.c function (the tests that link only $(T43LIB) still resolve); the test root follows
 * plat_test_root's rule with its own copy.
 *
 * SRS is Copyright (C) 2026 by Eugene Flanagin. Licensed under GPL-3.0-or-later. */
#include "aod.h"

#include <dirent.h>
#include <fcntl.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <unistd.h>

/* what to put in front of /sys: "" = this PC (not a test), the made-up root of a test (SRS_TESTING=1 and an absolute
   SRS_TEST_SYSFS_ROOT under 200 characters that is not "/" itself, plat_test_root), NULL = read nothing (SRS_TESTING=1
   without a usable root: a test never reads this PC, as bootcheck_collect.c's sys_root) */
static const char *aod_test_root(void)
{
    const char *t = getenv("SRS_TESTING"), *r = getenv("SRS_TEST_SYSFS_ROOT");
    char rp[PATH_MAX];
    if (!t || strcmp(t, "1")) return "";
    if (!r || r[0] != '/' || !r[1] || strlen(r) >= 200) return NULL;
    if (realpath(r, rp) && !strcmp(rp, "/")) return NULL;   /* "//", "/tmp/..": the real root, not a made-up one */
    return r;
}

/* the files every WMI device folder has (the WMI core's own): never settings. driver_override is the WMI bus's own file in
   every device folder; notify_id stands in place of object_id on an event device (4.3 final review F3) */
static int is_wmi_core_file(const char *n)
{
    static const char *const core[] = { "guid", "instance_count", "expensive", "object_id", "notify_id", "setable", "uevent",
                                        "modalias", "driver_override" };
    for (size_t i = 0; i < sizeof core / sizeof *core; i++)
        if (!strcmp(n, core[i])) return 1;
    return 0;
}

/* the folder name is the GUID, any case, optionally followed by "-" and digits (a second instance) */
static int is_aod_guid(const char *n)
{
    size_t g = strlen(AOD_WMI_GUID);
    if (strncasecmp(n, AOD_WMI_GUID, g)) return 0;
    n += g;
    if (!*n) return 1;
    if (*n++ != '-' || !*n) return 0;
    for (; *n; n++)
        if (*n < '0' || *n > '9') return 0;
    return 1;
}

/* keep the names sorted and at most 32 (the smallest ones); the name is cut to what the field holds */
static void add_attr(aod_info *a, const char *name)
{
    char cut[sizeof a->attr[0]];
    int i, j;
    snprintf(cut, sizeof cut, "%s", name);
    for (i = 0; i < a->nattr && strcmp(a->attr[i], cut) <= 0; i++) {}
    if (i >= 32) { a->more = 1; return; }
    if (a->nattr < 32) a->nattr++;
    else a->more = 1;                              /* the last of the 32 falls out */
    for (j = a->nattr - 1; j > i; j--) memcpy(a->attr[j], a->attr[j - 1], sizeof a->attr[0]);
    memcpy(a->attr[i], cut, sizeof cut);
}

int aod_read(aod_info *a)
{
    char dir[PATH_MAX], dev[PATH_MAX], best[256] = "", link[PATH_MAX];
    const char *root = aod_test_root();
    struct dirent *e;
    ssize_t r;
    DIR *d;
    if (!a) return 0;
    memset(a, 0, sizeof *a);
    if (!root) return 0;   /* a test without a made-up root: nothing read, nothing found */

    snprintf(dir, sizeof dir, "%s/sys/bus/wmi/devices", root);
    if (!(d = opendir(dir))) return 0;
    while ((e = readdir(d)))                       /* the first by name when there are several instances */
        if (is_aod_guid(e->d_name) && (!best[0] || strcmp(e->d_name, best) < 0)) snprintf(best, sizeof best, "%s", e->d_name);
    closedir(d);
    if (!best[0]) return 0;
    a->present = 1;

    snprintf(dev, sizeof dev, "%s/%s", dir, best);
    snprintf(link, sizeof link, "%s/driver", dev);
    {   /* the driver: where the link points, its last part */
        char tgt[PATH_MAX];
        if ((r = readlink(link, tgt, sizeof tgt - 1)) > 0) {
            const char *s;
            tgt[r] = 0;
            while (r > 1 && tgt[r - 1] == '/') tgt[--r] = 0;
            s = strrchr(tgt, '/');
            s = s ? s + 1 : tgt;
            if (*s) { a->driver_bound = 1; snprintf(a->driver, sizeof a->driver, "%s", s); }
        }
    }

    if (!(d = opendir(dev))) return 1;
    {
        int fd = dirfd(d);
        while ((e = readdir(d))) {
            struct stat st;
            if (e->d_name[0] == '.' || is_wmi_core_file(e->d_name)) continue;
            /* lstat: the links (driver, subsystem) and folders (power/) are not settings; the file itself is not opened */
            if (fstatat(fd, e->d_name, &st, AT_SYMLINK_NOFOLLOW) || !S_ISREG(st.st_mode)) continue;
            add_attr(a, e->d_name);
        }
    }
    closedir(d);
    return 1;
}

void aod_line(const aod_info *a, char *out, size_t n)
{
    if (!out || !n) return;
    out[0] = 0;
    if (!a || !a->present) return;
    if (!a->driver_bound)
        snprintf(out, n, "AMD's overclocking interface is present on this board; Linux has no driver for it yet (one was "
                 "proposed upstream in October 2026). When it arrives, SRS can show settings that apply at the next start-up.");
    else
        snprintf(out, n, "AMD's overclocking interface: driver %s loaded: %d%s %s readable", a->driver, a->nattr,
                 a->more ? " or more" : "", a->nattr == 1 && !a->more ? "setting" : "settings");
}
