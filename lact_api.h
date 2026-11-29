/* SPDX-License-Identifier: GPL-3.0-or-later */
/* lact_api.h - "Apply through LACT" (SRS 3.0, owner's Quick tune request): SRS asks LACT's own daemon (lactd) to take
 * the plan's values, so LACT owns and keeps them - no conflict with LACT and no "Test anyway" needed.
 *
 * LACT's daemon API, as LACT 0.10.1 answers it (a read-only probe on the owner's PC, 2026-11-29) and as its source
 * declares it (tag v0.10.1: lact-schema request.rs, response.rs, config.rs; lact-daemon server.rs, handler.rs): one JSON
 * line per request on its socket /run/lactd.sock and one JSON line back, ended by its newline (an answer without it is
 * cut off: an error). Request is #[serde(tag = "command", content = "args")]: {"command":"system_info"} with no args,
 * {"command":"get_gpu_config","args":{"id":ID}}, and confirm_pending_config, a newtype variant of ConfirmCommand
 * (#[serde(tag = "command")]): {"command":"confirm_pending_config","args":{"command":"confirm"}} (or "revert") - an
 * object, never a bare word, which LACT refuses ("Failed to deserialize"). The answer is {"status":"ok","data":...} or
 * {"status":"error","data":{"description":"...","source":{...} or null}} (serde_error::Error): SRS shows the
 * description and the innermost source's. SRS sends only these: system_info (the version: SRS talks to LACT 0.10.x
 * only), list_devices (LACT's id of the card: VENDOR:DEVICE-SUBVENDOR:SUBDEVICE-PCI address), list_profiles (the profile
 * in force), get_gpu_config (the card's whole settings in that profile), set_gpu_config (the same settings with ONLY the
 * plan's fields changed: voltage_offset, gpu_clock_offsets "0", max_memory_clock, power_cap - the fan block and every
 * other field are passed on byte for byte) and confirm_pending_config (confirm or revert). LACT applies a new setting
 * and puts the old one back by itself after its own timer (apply_settings_timer) unless it is confirmed: SRS confirms
 * ONLY when the user clicks Keep, and reverts on Cancel, on closing the dialog and when the time runs out.
 * set_gpu_config's args are {"id": ID, "config": GpuConfig} and its answer is LACT's apply_settings_timer in seconds
 * (handler.rs edit_gpu_config); LACT then applies its WHOLE block to the card again (all four values, the ones SRS did
 * not change too), so Quick tune shows and checks all four. SRS sends revert only after LACT took SRS's own change
 * ("ok"): after LACT's error answer, no answer or an answer SRS does not understand it sends nothing more and LACT's
 * own timer puts the old values back (see la_set).
 * SRS never writes LACT's settings file, never restarts lactd, never sends a fan setting.
 *
 * Tests: with SRS_TESTING=1 and a made-up root (SRS_TEST_SYSFS_ROOT, as the other test seams) only SRS_TEST_LACTD_SOCKET
 * (an absolute path that is not the real socket) is used; with any test setting in another mix nothing is used; the
 * real socket only without any of them, and only when it is root's. tests/fake-lactd.py is a STRICT stand-in that reads
 * every request as LACT 0.10.1's serde types do and answers as its source does, with made-up values; tests/lact_api_unit.c
 * checks the socket rule, the owner check and the reader without a window.
 *
 * SRS is Copyright (C) 2026 by Eugene Flanagin. Licensed under GPL-3.0-or-later. */
#ifndef LACT_API_H
#define LACT_API_H

#include <stddef.h>

#define LA_SOCKET "/run/lactd.sock"
#define LA_NONE (-2147483647 - 1)   /* not set (the same value as GTN_NONE) */
enum { LA_VO, LA_SCLK, LA_MCLK, LA_POWER, LA_N };   /* the order of gpu_tune.h GTV_* */

typedef struct {
    char version[32];               /* LACT's version ("0.10.1") */
    char id[96];                    /* LACT's id of the card */
    char name[96];                  /* LACT's name of the card */
    char profile[96];               /* the profile in force ("" = LACT's main settings) */
    int auto_switch;                /* LACT switches profiles by itself */
    char *config;                   /* the card's settings (get_gpu_config's data, JSON; malloc) */
    int v[LA_N];                    /* ... the four values SRS knows in it (LA_NONE = not in it) */
} la_card;

/* the socket SRS may talk to (path), or -1 (why): the test socket SRS_TEST_LACTD_SOCKET only with SRS_TESTING=1 and a
   made-up root (never the real socket in any spelling); the real socket only when none of SRS_TESTING,
   SRS_TEST_SYSFS_ROOT and SRS_TEST_LACTD_SOCKET is set; any other mix is refused (third Fable check L6) */
int  la_socket(char *path, size_t n, char *why, size_t wn);
/* the real socket is used only when it is a socket owned by root, as LACT's own is. 1 = fine; 0 = not (why) */
int  la_socket_owner_ok(const char *path, char *why, size_t wn);
/* LACT's id of a card: "1002:7550-1234:5678-0000:0c:00.0" (hex in capitals, as LACT writes it) */
void la_card_id(unsigned vid, unsigned did, unsigned svid, unsigned sdid, const char *pci, char *b, size_t n);
/* read the card from LACT: the version (0.10.x only), the id, the profile, the settings. 0 = read; -1 = not (why: not
   reachable, not allowed, another version, the card not in LACT's list, an answer SRS does not understand) */
int  la_read(const char *id, la_card *c, char *why, size_t n);
void la_free(la_card *c);
/* the settings with the plan's values (v[LA_*], LA_NONE = leave it) put in, every other byte kept: *out (malloc).
   0 = made; -1 = the settings are not a JSON object SRS can change */
int  la_config_with(const char *config, const int v[LA_N], char **out);
/* the four values in a settings object (LA_NONE = not there) */
void la_config_values(const char *config, int v[LA_N]);
/* send the new settings (set_gpu_config). 0 = LACT applied them and waits *timer_s seconds for a confirmation (-1 = it
   did not say; 0 = its timer is off: LACT 0.10.1 then puts them back at once, handler.rs sleep(0)); -1 = LACT refused
   (why: LACT's own words, or "LACT has an unconfirmed change pending from another program ..."): nothing of SRS's waits
   in LACT and nothing more was sent; -2 = no answer, or one SRS does not understand: not known whether LACT took it -
   no revert sent (it could cancel another program's change), LACT's own timer puts it back if it did; -3 = LACT took it
   but its answer is not a timer: SRS sent revert. (Third Fable check L2: revert only after LACT took SRS's change.)
   Each call gives up after 5 s (la_read: 5 s for its four requests) */
int  la_set(const char *id, const char *config, int *timer_s, char *why, size_t n);
/* keep = 1: confirm (LACT keeps them); 0: revert (LACT puts the old ones back). 0 = done (only then did LACT keep them);
   1 = there was nothing pending ("No pending config changes": LACT's timer ran out first, the old values are back);
   -1 = failed (why): the change still waits in LACT until its own timer puts the old values back */
int  la_confirm(int keep, char *why, size_t n);
/* "is LACT 0.10.x": the only versions SRS talks to */
int  la_version_ok(const char *version);
#endif
