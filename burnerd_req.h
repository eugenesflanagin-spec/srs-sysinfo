/* burnerd_req.h - srs-burnerd's request reader: one request line (a JSON object) -> a checked request, or a refusal.
 *
 * Strict on purpose (design 2.7): the line must be ONE flat JSON object and nothing else; every field must be one the
 * method knows, with the right type; a field may not appear twice; an unknown field, an unknown method, a nested
 * value, a number where a word belongs or bytes after the object are refused with a plain sentence. So a typo can
 * never be read as "not given". Numbers for the write requests must be plain whole numbers (no fraction, no
 * exponent, no leading zeros) within a plausible range; a missing required field is refused by name.
 *
 * No I/O, no allocation, no globals: the fuzz target (tests/burnerd_fuzz.c) calls bd_parse directly.
 *
 * SRS is Copyright (C) 2026 by Eugene Flanagin. Licensed under GPL-3.0-or-later. */
#ifndef BURNERD_REQ_H
#define BURNERD_REQ_H

#include "burner_plan.h"

#include <stddef.h>

#define BD_MAX_LINE 65536           /* the longest request line, without its newline */

/* the methods of this version. Three only read; six change an AMD card (design 2.10, phase 3). Every other method of
   the design (fan curve, sessions, profiles, reset events, ...) is an unknown method here and is refused like any
   other unknown name */
enum { BDM_NONE, BDM_STATUS, BDM_GPU_CAPABILITIES, BDM_GPU_TELEMETRY,
       BDM_APPLY_VOLTAGE,           /* gpu_apply_voltage_offset   voltage_offset_mv */
       BDM_APPLY_CLOCK,             /* gpu_apply_clock_offsets    sclk_offset_mhz */
       BDM_APPLY_MEMORY,            /* gpu_apply_memory_clock     mclk_max_mhz */
       BDM_APPLY_POWER,             /* gpu_apply_power_limit      power_limit_w */
       BDM_APPLY_SETTINGS,          /* gpu_apply_settings         any of the four, written together in the design's order */
       BDM_RESET_DEFAULTS };        /* gpu_reset_defaults         back to factory settings */
#define BDM_IS_WRITE(m) ((m) >= BDM_APPLY_VOLTAGE)

typedef struct {
    int method;                     /* BDM_* */
    int has_pci;
    char pci[16];                   /* "pci": one card by its PCI address (0000:03:00.0); none = every card */
    int wake;                       /* "wake": true = also read a card the kernel has powered down (this wakes it) */
    /* writes: the card's identity, all four required ("vendor_id": "0x1002", ... as gpu_capabilities gives them) */
    unsigned vendor_id, device_id, sub_vendor, sub_device;
    bp_want want;                   /* the values and the three flags */
} bd_request;

/* 0 = *rq is a request; -1 = refused, err holds the sentence for the answer. line need not be NUL-terminated and may
   hold any bytes; len must not count the newline */
int bd_parse(const char *line, size_t len, bd_request *rq, char *err, size_t errn);
const char *bd_method_name(int method);
/* the settings file's text (changed in place): "allowed_uids = 1000, 1001" (at most max users) and, once accepted,
   "agreement = V". Returns how many users (0 = nobody), or -1 when the file must not be trusted (why says why; file
   names it). *agreement = V, or 0 */
int bd_parse_settings(char *buf, unsigned *uids, int max, int *agreement, const char *file, char *why, size_t n);

#endif
