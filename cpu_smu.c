/* cpu_smu.c - the CPU's SMU, read only: the family and each core's Curve Optimizer value (see cpu_smu.h).
 *
 * The driver's files are opened with open() / write() / read() (never stdio): one write() of exactly 24 bytes to smu_args
 * and of exactly 4 bytes to rsmu_cmd (the driver takes exactly that many or answers 0 and keeps nothing - drv.c
 * smu_args_store / rsmu_cmd_store), each file opened fresh for every step. No write loop: a short write is an error.
 *
 * SRS is Copyright (C) 2026 by Eugene Flanagin. Licensed under GPL-3.0-or-later. */
#define _GNU_SOURCE
#include "cpu_smu.h"
#include "tjson.h"

#include <ctype.h>
#include <limits.h>
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

/* ryzen_smu's codename numbers (its README table and smu.h enum smu_processor_codename; ZenSMU's Codename matches) */
static const char *const codenames[] = {
    NULL, "Colfax", "Renoir", "Picasso", "Matisse", "Threadripper", "Castle Peak", "Raven Ridge", "Raven Ridge 2",
    "Summit Ridge", "Pinnacle Ridge", "Rembrandt", "Vermeer", "Van Gogh", "Cezanne", "Milan", "Dali", "Lucienne", "Naples",
    "Chagall", "Raphael", "Phoenix", "Strix Point", "Granite Ridge", "Hawk Point", "Storm Peak", "Strix Halo", "Shimada Peak",
};

/* The read message per family (GetDldoPsmMargin, RSMU). Sources, each a fact with its file (no code copied):
     Raphael 0xD5  ZenStates-Core Hardware/Smu/Settings/Zen4Settings.cs (Rsmu.SMU_MSG_GetDldoPsmMargin = 0xD5; also its
                   Dragon Range, which ryzen_smu reports as Raphael: family 19h model 61h, smu.c) and ZenSMU
                   hw/profiles/mod.rs zen4_desktop (get_co_per_core = rsmu 0xD5). The one family SRS reads: checked on a
                   Ryzen 7 7800X3D (Zen 4 Raphael, one CCD) on 2026-12-05 against two real values - all 8 cores read -25
                   while -25 was applied (by a boot-time SMU tool, ZenSMU) and -10 after the BIOS was set to all-core -10;
                   the answer words were 0xFFFFFFE7 / 0xFFFFFFF6 (the CO sign-extended to 32 bits).
     Granite Ridge 0xD5  Zen5Settings.cs inherits Zen4Settings; ZenSMU zen5_desktop = zen4_desktop. Not checked on a real CPU.
     Vermeer 0x7C  ZenStates-Core Zen2Settings.cs ("// Not sure"), inherited by Zen3Settings; ZenSMU zen3_desktop. Not checked.
     Cezanne 0xC3  ZenStates-Core APUSettings1_Cezanne.cs; ZenSMU apu1_base. Argument = the core's number. Not checked.
     Phoenix / Hawk Point 0xE1  ZenStates-Core APUSettings1_Phoenix.cs; ZenSMU apu1_phoenix. Argument = the core's number.
                   Not checked.
   (ZenSMU cites ZenStates-Core for these, so the two are not independent.) Only the family marked verified (Raphael) is read; the others
   are listed so the message names the family and a later SRS can turn one on after a real owner report. */
static const cs_family families[] = {
    { 12, "Vermeer", "Zen 3", 0x7C, CS_ARG_CCD_CORE, 0 },
    { 14, "Cezanne", "Zen 3", 0xC3, CS_ARG_INDEX, 0 },
    { 20, "Raphael", "Zen 4", 0xD5, CS_ARG_CCD_CORE, 1 },
    { 21, "Phoenix", "Zen 4", 0xE1, CS_ARG_INDEX, 0 },
    { 24, "Hawk Point", "Zen 4", 0xE1, CS_ARG_INDEX, 0 },
    { 23, "Granite Ridge", "Zen 5", 0xD5, CS_ARG_CCD_CORE, 0 },
};

const cs_family *cs_family_of(int codename)
{
    size_t i;
    for (i = 0; i < sizeof families / sizeof families[0]; i++)
        if (families[i].codename == codename) return &families[i];
    return NULL;
}

const char *cs_codename_name(int codename)
{
    return codename > 0 && codename < (int)(sizeof codenames / sizeof codenames[0]) ? codenames[codename] : NULL;
}

unsigned cs_core_arg(const cs_family *f, int ccd, int core_in_ccd, int index)
{
    if (f && f->arg == CS_ARG_INDEX) return (unsigned)index;
    return ((unsigned)ccd << 28) | ((unsigned)(core_in_ccd % 8) << 20);
}

int cs_sign_extended(unsigned raw)
{
    return (raw >> 16) == ((raw & 0x8000u) ? 0xFFFFu : 0u);
}

int cs_decode(unsigned raw, int *co)
{
    int v = (int)(int16_t)(uint16_t)(raw & 0xFFFFu);
    /* the real SMU answers the CO sign-extended to 32 bits (0xFFFFFFE7 = -25, 0xFFFFFFF6 = -10 on a Ryzen 7 7800X3D,
       2026-12-05); any other upper half (a mask echoed back, 0x0000FFE7, another program's data) is not a CO. Note: core
       0's mask is 0, so its echo 0x00000000 still passes here as a real CO 0 - an echo is told by the other cores (one_pass
       judges the set) */
    if (!cs_sign_extended(raw)) return -1;
    if (v < CS_CO_MIN || v > CS_CO_MAX) return -1;
    *co = v;
    return 0;
}

int cs_layout(const ct_core *c, int n, int *ccd, int *core_in_ccd)
{
    int key[CT_MAX_CORES], cnt[CT_MAX_CORES], nk = 0, i, j, ok = n > 0;
    for (i = 0; i < n && i < CT_MAX_CORES; i++) {
        /* an unknown L3: its own group per (package, die), never the same as a real L3 id */
        int k = c[i].l3 >= 0 ? c[i].l3 : -1 - (c[i].package * 1024 + c[i].die);
        for (j = 0; j < nk && key[j] != k; j++) ;
        if (j == nk) { key[nk] = k; cnt[nk] = 0; nk++; }
        ccd[i] = j;
        core_in_ccd[i] = (c[i].core_id >= 0 ? c[i].core_id : i) % 8;   /* the core's own position, not its place in the list */
        cnt[j]++;
        if (c[i].l3 < 0 || c[i].package != c[0].package || c[i].core_id != i) ok = 0;
    }
    for (i = 0; i < n && i < CT_MAX_CORES; i++)   /* two cores of one CCD on one position: no mask can tell them apart */
        for (j = 0; j < i; j++)
            if (ccd[i] == ccd[j] && core_in_ccd[i] == core_in_ccd[j]) return -1;
    for (j = 0; j < nk; j++) if (cnt[j] > 8) return -1;
    return ok && nk == 1;
}

/* ------------------------------------------------------------------ files */
static int testing(void)
{
    const char *t = getenv("SRS_TESTING");
    return t && !strcmp(t, "1");
}

static void put_le(unsigned char *b, unsigned v)
{
    b[0] = (unsigned char)v; b[1] = (unsigned char)(v >> 8); b[2] = (unsigned char)(v >> 16); b[3] = (unsigned char)(v >> 24);
}
static unsigned get_le(const unsigned char *b)
{
    return (unsigned)b[0] | (unsigned)b[1] << 8 | (unsigned)b[2] << 16 | (unsigned)b[3] << 24;
}

/* ONE write of exactly len bytes (the driver takes all or nothing). 0 = done, else an errno */
static int wr_exact(const char *path, const void *b, size_t len)
{
    int fd = open(path, O_WRONLY | O_CLOEXEC | O_NOFOLLOW), e;
    ssize_t w;
    if (fd < 0) return errno ? errno : EIO;
    do w = write(fd, b, len); while (w < 0 && errno == EINTR);
    e = w == (ssize_t)len ? 0 : w < 0 ? errno : EIO;
    close(fd);
    return e;
}

/* read exactly len bytes from the start of path. 0 = done, else an errno (EIO = too short) */
static int rd_exact(const char *path, void *b, size_t len)
{
    int fd = open(path, O_RDONLY | O_CLOEXEC | O_NOFOLLOW), e = 0;
    size_t got = 0;
    if (fd < 0) return errno ? errno : EIO;
    while (got < len) {
        ssize_t r = read(fd, (char *)b + got, len - got);
        if (r < 0 && errno == EINTR) continue;
        if (r <= 0) { e = r < 0 ? errno : EIO; break; }
        got += (size_t)r;
    }
    close(fd);
    return e;
}

static const char *err_words(int e)
{
    if (e == EACCES || e == EPERM) return "permission denied - it needs root (SRS reads it through its GPU service)";
    /* (release check S3) the unit makes the two files writable only when the driver is there as the service starts */
    if (e == EROFS) return "read-only here: the ryzen_smu driver was loaded after SRS's GPU service started - restart it once "
                           "(sudo systemctl restart srs-burnerd.service)";
    if (e == ENOENT) return "the file is missing";
    if (e == EIO) return "the driver gave a short answer";
    return strerror(e);
}

/* one command: arguments, message, status, answer. 0 = sent (status / *out filled); -1 = a file error (err says it) */
static int smu_cmd(const char *dir, unsigned msg, unsigned arg, unsigned *out, unsigned *status, char *err, size_t en)
{
    unsigned char a[24], m[4], s[4], r[24];
    char pa[600], pc[600];
    int e;
    memset(a, 0, sizeof a);
    put_le(a, arg);
    put_le(m, msg);
    snprintf(pa, sizeof pa, "%s/smu_args", dir);
    snprintf(pc, sizeof pc, "%s/rsmu_cmd", dir);
    if ((e = wr_exact(pa, a, sizeof a))) { snprintf(err, en, "smu_args could not be written: %s", err_words(e)); return -1; }
    if ((e = wr_exact(pc, m, sizeof m))) { snprintf(err, en, "rsmu_cmd could not be written: %s", err_words(e)); return -1; }
    if ((e = rd_exact(pc, s, sizeof s))) { snprintf(err, en, "rsmu_cmd's status could not be read: %s", err_words(e)); return -1; }
    if ((e = rd_exact(pa, r, sizeof r))) { snprintf(err, en, "smu_args could not be read back: %s", err_words(e)); return -1; }
    *status = get_le(s);
    *out = get_le(r);
    return 0;
}

/* one pass over every core. 0 = every value read; 1 = this pass is not to be believed (why says it; try again);
   -1 = a file error (err says it; stop). raw / *nraw: the answers seen. *allecho = 1 when every core with a non-zero
   argument was refused: its own argument came back, or a word that is not a sign-extended 16-bit value (both mean the
   SMU did not answer this message; an echoed mask is never sign-extended either) */
static int one_pass(const char *dir, const cs_family *f, const ct_core *c, int n, const int *ccd, const int *cin, int *val,
                    unsigned *raw, int *rawcore, int *nraw, int *allecho, char *why, size_t wn)
{
    int i, nonzero = 0, echoes = 0, bad = 0, zero_refused = 0;
    *nraw = 0;
    *allecho = 0;
    for (i = 0; i < n; i++) {
        unsigned arg = cs_core_arg(f, ccd[i], cin[i], c[i].index), r = 0, st = 0;
        if (smu_cmd(dir, f->msg, arg, &r, &st, why, wn)) return -1;
        raw[*nraw] = r;
        rawcore[(*nraw)++] = c[i].index;
        if (st != 1) {
            snprintf(why, wn, "the SMU answered status 0x%02X for core %d (0xFC = busy; another program may have been using it)", st, c[i].index);
            return 1;
        }
        if (arg) nonzero++;
        if (arg && r == arg) {   /* ryzen_smu's "OK" for a refused command: the arguments come back as they were */
            if (!echoes++ && !bad) snprintf(why, wn, "the SMU did not answer the read for core %d (its argument came back unchanged)", c[i].index);
            continue;   /* go on: an echo from EVERY core means the SMU does not know the message */
        }
        if (!cs_sign_extended(r)) {   /* treated like an echo: not an answer to this message */
            if (arg) echoes++; else zero_refused++;   /* (a mask-0 core: the pass fails, but it says nothing about the set) */
            if (echoes + zero_refused + bad == 1) snprintf(why, wn, "core %d's answer 0x%08X is not a sign-extended 16-bit value", c[i].index, r);
            continue;
        }
        if (cs_decode(r, &val[i]) && !bad++ && !echoes) snprintf(why, wn, "core %d gave an impossible value (0x%08X)", c[i].index, r);
    }
    if (echoes && echoes == nonzero && !bad) *allecho = 1;
    return echoes || bad || zero_refused ? 1 : 0;
}

static int read_small(const char *path, char *b, size_t n)
{
    int fd = open(path, O_RDONLY | O_CLOEXEC | O_NOFOLLOW);
    ssize_t r;
    if (fd < 0) return -1;
    do r = read(fd, b, n - 1); while (r < 0 && errno == EINTR);
    close(fd);
    if (r < 0) return -1;
    b[r] = 0;
    return 0;
}

int cs_precheck(const char *root, cs_read *out)
{
    char dir[600], p[700], b[64], *e;
    const cs_family *f;
    const char *nm;
    struct stat sb;
    long v;
    memset(out, 0, sizeof *out);
    out->codename = -1;
    out->state = COS_UNREAD;
    if (!root || (testing() && (root[0] != '/' || !root[1]))) {   /* fail closed: a test never reaches the real driver */
        out->state = COS_NOT_ASKED;
        snprintf(out->why, sizeof out->why, "test mode: the real CPU's SMU is never read");
        return 0;
    }
    if (root[0]) {   /* a made-up root that is really "/" ("//", "/tmp/..", a link to /): refused as well */
        char rp[PATH_MAX];
        if (!realpath(root, rp) || !strcmp(rp, "/")) {
            out->state = COS_NOT_ASKED;
            snprintf(out->why, sizeof out->why, "test mode: the made-up root is the real one (or cannot be resolved); the real CPU's SMU is never read");
            return 0;
        }
    }
    snprintf(dir, sizeof dir, "%s/sys/kernel/ryzen_smu_drv", root);
    if (stat(dir, &sb) || !S_ISDIR(sb.st_mode)) {
        out->state = COS_NO_DRIVER;
        snprintf(out->why, sizeof out->why, "the ryzen_smu driver is not loaded (no /sys/kernel/ryzen_smu_drv)");
        return 0;
    }
    snprintf(p, sizeof p, "%s/codename", dir);
    if (read_small(p, b, sizeof b) || (v = strtol(b, &e, 10), e == b) || v < 0 || v > 1000) {
        out->state = COS_FAILED;
        snprintf(out->why, sizeof out->why, "the ryzen_smu driver's codename file could not be read");
        return 0;
    }
    out->codename = (int)v;
    nm = cs_codename_name((int)v);
    snprintf(out->family, sizeof out->family, "%s", nm ? nm : "");
    f = cs_family_of((int)v);
    if (!f || !f->msg) {
        out->state = COS_NOT_YET;
        if (nm) snprintf(out->why, sizeof out->why, "%s: SRS knows no Curve Optimizer read for this CPU family", nm);
        else snprintf(out->why, sizeof out->why, "this CPU (ryzen_smu codename %ld) is not one SRS knows", v);
        return 0;
    }
    if (!f->verified) {
        out->state = COS_NOT_YET;
        snprintf(out->why, sizeof out->why, "%s (%s): its CO read (SMU message 0x%02X) is known from public sources, but SRS reads "
                 "only Zen 4 Raphael so far", f->name, f->zen, f->msg);
        return 0;
    }
    snprintf(p, sizeof p, "%s/rsmu_cmd", dir);
    if (stat(p, &sb)) {
        out->state = COS_FAILED;
        snprintf(out->why, sizeof out->why, "the ryzen_smu driver has no rsmu_cmd file on this CPU");
        return 0;
    }
    return 1;
}

/* the one SMU lock of this process (4.0: read_mu renamed and exported, contract section 2): one SMU / SMN / PM-table
   access at a time; cs_smu_read holds it for the whole reading, as read_mu did */
static pthread_mutex_t smu_mu = PTHREAD_MUTEX_INITIALIZER;

void cs_smu_lock(void) { pthread_mutex_lock(&smu_mu); }
void cs_smu_unlock(void) { pthread_mutex_unlock(&smu_mu); }

int cs_smu_read(const char *root, cs_read *out)
{
    static ct_core c[CT_MAX_CORES];   /* under smu_mu */
    static int ccd[CT_MAX_CORES], cin[CT_MAX_CORES], a[CT_MAX_CORES], b[CT_MAX_CORES];
    const cs_family *f;
    char dir[600], why[240] = "";
    int n, i, t, ok = 0, rc, allecho = 1;
    if (!cs_precheck(root, out)) return -1;
    f = cs_family_of(out->codename);
    snprintf(dir, sizeof dir, "%s/sys/kernel/ryzen_smu_drv", root);
    pthread_mutex_lock(&smu_mu);
    n = ct_cores_at(root, c, CT_MAX_CORES);
    if (n <= 0) {
        pthread_mutex_unlock(&smu_mu);
        out->state = COS_FAILED;
        snprintf(out->why, sizeof out->why, "the CPU's cores could not be read (/sys/devices/system/cpu)");
        return -1;
    }
    out->layout_ok = cs_layout(c, n, ccd, cin);
    if (out->layout_ok < 0 && f->arg == CS_ARG_CCD_CORE) {
        pthread_mutex_unlock(&smu_mu);
        out->layout_ok = 0;
        out->state = COS_NOT_YET;
        snprintf(out->why, sizeof out->why, "this CPU's layout (more than 8 cores sharing one L3 cache, or two cores on one "
                 "position) is not one SRS reads yet");
        return -1;
    }
    if (out->layout_ok < 0) out->layout_ok = 0;
    for (t = 1; t <= CS_TRIES && !ok; t++) {
        int echo_a = 0, echo_b = 0;
        if (t > 1) { struct timespec ts = { 0, 20 * 1000000L }; nanosleep(&ts, NULL); }   /* let another program's command end */
        out->tries = t;
        rc = one_pass(dir, f, c, n, ccd, cin, a, out->raw, out->raw_core, &out->nraw, &echo_a, why, sizeof why);
        if (!rc) rc = one_pass(dir, f, c, n, ccd, cin, b, out->raw, out->raw_core, &out->nraw, &echo_b, why, sizeof why);
        if (rc < 0) {
            pthread_mutex_unlock(&smu_mu);
            out->state = COS_FAILED;
            snprintf(out->why, sizeof out->why, "%s", why);
            return -1;
        }
        if (!echo_a) allecho = 0;   /* pass A not refused by every core (answered, or mixed): not "the SMU does not know it".
                                       (Pass B runs only after a fully answered pass A, so echo_b never keeps it) */
        if (rc) continue;
        if (memcmp(a, b, (size_t)n * sizeof a[0])) { snprintf(why, sizeof why, "two passes in a row gave different values"); continue; }
        ok = 1;
    }
    if (ok) {
        out->n = n;
        for (i = 0; i < n; i++) { out->core[i] = c[i].index; out->co[i] = a[i]; }
    }
    pthread_mutex_unlock(&smu_mu);
    if (ok) {
        out->state = COS_OK;
        if (!out->layout_ok)
            snprintf(out->why, sizeof out->why, "read, but the core numbering is not verified on this layout (more than one CCD, or "
                     "disabled or offline cores): SRS was checked on a Ryzen 7 7800X3D (Zen 4 Raphael, one CCD, every core enabled)");
        return 0;
    }
    if (allecho) {   /* every try refused by every core with the false OK: the SMU does not know this message here */
        out->state = COS_FAILED;
        snprintf(out->why, sizeof out->why, "the SMU did not answer this read message (0x%02X)", f->msg);
        return -1;
    }
    out->state = COS_UNRELIABLE;
    cs_busy_program(root, out->busy, sizeof out->busy);
    snprintf(out->why, sizeof out->why, "%d tries: %s", CS_TRIES, why);
    return -1;
}

/* programs known to send SMU commands through ryzen_smu (or their own driver), by a word of their command line */
void cs_busy_program(const char *root, char *b, size_t n)
{
    static const struct { const char *word, *name; } known[] = {
        { "zentune", "ZenTune" }, { "zensmu", "ZenSMU" }, { "ryzen_monitor", "ryzen_monitor" }, { "ryzenadj", "RyzenAdj" },
        { "zenstates", "ZenStates" }, { "ryzen-stabilizator", "Ryzen Stabilizator" },   /* not a plain "ryzen_smu" (dkms, cat) */
    };
    char p[600], cl[2048];
    DIR *d;
    struct dirent *e;
    unsigned seen = 0;
    size_t k;
    pid_t me = getpid();
    b[0] = 0;
    if (!root) return;
    snprintf(p, sizeof p, "%s/proc", root);
    if (!(d = opendir(p))) return;
    while ((e = readdir(d))) {
        char *end;
        long pid = strtol(e->d_name, &end, 10);
        ssize_t r;
        int fd;
        if (*end || pid <= 0 || pid == (long)me) continue;
        snprintf(p, sizeof p, "%s/proc/%ld/cmdline", root, pid);
        if ((fd = open(p, O_RDONLY | O_CLOEXEC)) < 0) continue;
        r = read(fd, cl, sizeof cl - 1);
        close(fd);
        if (r <= 0) continue;
        cl[r] = 0;
        for (k = 0; k < (size_t)r; k++) cl[k] = cl[k] ? (char)tolower((unsigned char)cl[k]) : ' ';
        for (k = 0; k < sizeof known / sizeof known[0]; k++)
            if (!(seen & (1u << k)) && strstr(cl, known[k].word)) {
                seen |= 1u << k;
                if (strlen(b) + strlen(known[k].name) + 3 < n) snprintf(b + strlen(b), n - strlen(b), "%s%s", b[0] ? ", " : "", known[k].name);
            }
    }
    closedir(d);
}

/* ------------------------------------------------------------------ the answer and the text */
static const char *const words[] = { "unread", "ok", "no-driver", "no-service", "not-yet", "unreliable", "failed", "not-asked" };

const char *cs_state_word(int state)
{
    return state >= 0 && state < (int)(sizeof words / sizeof words[0]) ? words[state] : "failed";
}

static void j_str(FILE *f, const char *s)
{
    fputc('"', f);
    for (; s && *s; s++) {
        unsigned char ch = (unsigned char)*s;
        if (ch == '"' || ch == '\\') { fputc('\\', f); fputc(ch, f); }
        else if (ch < 0x20 || ch == 0x7f) fprintf(f, "\\u%04x", ch);
        else fputc(ch, f);
    }
    fputc('"', f);
}

char *cs_json(const cs_read *r)
{
    char *buf = NULL;
    size_t len = 0;
    FILE *f = open_memstream(&buf, &len);
    int i;
    if (!f) return NULL;
    fprintf(f, "{\"state\":");
    j_str(f, cs_state_word(r->state));
    if (r->codename >= 0) fprintf(f, ",\"codename\":%d", r->codename); else fprintf(f, ",\"codename\":null");
    fprintf(f, ",\"family\":");
    if (r->family[0]) j_str(f, r->family); else fprintf(f, "null");
    fprintf(f, ",\"layout_verified\":%s,\"tries\":%d,\"busy\":", r->layout_ok ? "true" : "false", r->tries);
    if (r->busy[0]) j_str(f, r->busy); else fprintf(f, "null");
    fprintf(f, ",\"why\":");
    j_str(f, r->why);
    fprintf(f, ",\"cores\":[");
    for (i = 0; r->state == COS_OK && i < r->n; i++) fprintf(f, "%s{\"core\":%d,\"co\":%d}", i ? "," : "", r->core[i], r->co[i]);
    fprintf(f, "],\"raw\":[");   /* the answers of the last pass, as 32-bit words (shown for checks; e.g. 0xFFFFFFE7 = -25) */
    for (i = 0; i < r->nraw && i < CT_MAX_CORES; i++) fprintf(f, "%s{\"core\":%d,\"word\":\"0x%08X\"}", i ? "," : "", r->raw_core[i], r->raw[i]);
    fprintf(f, "]}");
    if (fclose(f) || !buf) { free(buf); return NULL; }
    return buf;
}

int cs_from_json(const char *obj, cs_read *out)
{
    char w[32];
    const char *cores;
    int i, v, s = -1;
    size_t k;
    memset(out, 0, sizeof *out);
    out->codename = -1;
    out->state = COS_FAILED;
    if (!obj || !tj_text(tj_key(obj, "state"), w, sizeof w)) goto bad;
    for (k = 0; k < sizeof words / sizeof words[0]; k++) if (!strcmp(words[k], w)) s = (int)k;
    if (s < 0 || s == COS_UNREAD) goto bad;
    if (tj_num(tj_key(obj, "codename"), &v) && v >= 0 && v <= 1000) out->codename = v;
    tj_text(tj_key(obj, "family"), out->family, sizeof out->family);
    out->layout_ok = tj_true(tj_key(obj, "layout_verified"));
    if (tj_num(tj_key(obj, "tries"), &v) && v >= 0 && v <= CS_TRIES) out->tries = v;
    tj_text(tj_key(obj, "busy"), out->busy, sizeof out->busy);
    tj_text(tj_key(obj, "why"), out->why, sizeof out->why);
    cores = tj_key(obj, "cores");
    for (i = 0; s == COS_OK && i < CT_MAX_CORES; i++) {
        const char *c = tj_at(cores, i);
        int core, co;
        if (!c) break;
        if (!tj_num(tj_key(c, "core"), &core) || !tj_num(tj_key(c, "co"), &co) || core < 0 || core >= CT_MAX_CORES ||
            co < CS_CO_MIN || co > CS_CO_MAX) goto bad;
        out->core[i] = core;
        out->co[i] = co;
    }
    out->n = s == COS_OK ? i : 0;
    if (s == COS_OK && !out->n) goto bad;
    {   /* the raw words (shown, not judged); an older service has none */
        const char *raw = tj_key(obj, "raw");
        for (i = 0; i < CT_MAX_CORES; i++) {
            const char *x = tj_at(raw, i);
            char wd[16], *e;
            int core;
            unsigned long u;
            if (!x || !tj_num(tj_key(x, "core"), &core) || !tj_text(tj_key(x, "word"), wd, sizeof wd)) break;
            u = strtoul(wd, &e, 16);
            if (*e || core < 0 || u > 0xFFFFFFFFul) break;
            out->raw_core[i] = core;
            out->raw[i] = (unsigned)u;
        }
        out->nraw = i;
    }
    out->state = s;
    return 0;
bad:
    memset(out, 0, sizeof *out);
    out->codename = -1;
    out->state = COS_FAILED;
    snprintf(out->why, sizeof out->why, "SRS's GPU service gave an answer SRS does not understand");
    return -1;
}

const char *cs_short(int state)
{
    switch (state) {
    case COS_UNREAD: return "reading...";
    case COS_NO_DRIVER: return "needs the ryzen_smu driver";
    case COS_NO_SERVICE: return "needs the SRS GPU service";
    case COS_NOT_YET: return "not read on this CPU yet";
    case COS_UNRELIABLE: return "could not be read reliably";
    default: return "not read";
    }
}

static void co_str(int v, char *b, size_t n) { snprintf(b, n, v > 0 ? "+%d" : "%d", v); }

void cs_line(const cs_read *r, char *b, size_t n)
{
    switch (r->state) {
    case COS_OK: {
        int i, lo = r->co[0], hi = r->co[0];
        char x[16], y[16];
        for (i = 1; i < r->n; i++) { if (r->co[i] < lo) lo = r->co[i]; if (r->co[i] > hi) hi = r->co[i]; }
        co_str(lo, x, sizeof x);
        co_str(hi, y, sizeof y);
        if (lo == hi) snprintf(b, n, "CO (read from the CPU): all-core %s", x);
        else snprintf(b, n, "CO (read from the CPU): per core, %s to %s", x, y);
        if (!r->layout_ok) snprintf(b + strlen(b), n - strlen(b), " - core numbering not verified on this CPU's layout");
        if (r->busy[0]) snprintf(b + strlen(b), n - strlen(b), " - read while %s runs (it shares the SMU buffer; two passes agreed)", r->busy);
        break;
    }
    case COS_UNREAD: snprintf(b, n, "CO: reading..."); break;
    case COS_NO_DRIVER: snprintf(b, n, "CO: needs the ryzen_smu driver"); break;
    case COS_NO_SERVICE: snprintf(b, n, "CO: needs the SRS GPU service (Setup on the SRS Burner page)"); break;
    case COS_NOT_YET: snprintf(b, n, "CO: not read on this CPU yet"); break;
    case COS_UNRELIABLE:
        if (r->busy[0]) snprintf(b, n, "CO: could not be read reliably (another SMU program is busy: %s)", r->busy);
        else snprintf(b, n, "CO: could not be read reliably (another SMU program may be busy)");
        break;
    default: snprintf(b, n, "CO: not read - %s", r->why[0] ? r->why : "unknown error"); break;
    }
}

void cs_raw_text(const cs_read *r, char *b, size_t n)
{
    int i;
    b[0] = 0;
    for (i = 0; r && i < r->nraw && i < CT_MAX_CORES && strlen(b) + 24 < n; i++)
        snprintf(b + strlen(b), n - strlen(b), "%score %d 0x%08X", i ? ", " : "", r->raw_core[i], r->raw[i]);
}

int cs_co_of(const cs_read *r, int core, int *co)
{
    int i;
    for (i = 0; r && r->state == COS_OK && i < r->n; i++)
        if (r->core[i] == core) { *co = r->co[i]; return 1; }
    return 0;
}
