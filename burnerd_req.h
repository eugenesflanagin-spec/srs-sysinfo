/* burnerd_req.h - srs-burnerd's request reader: one request line (a JSON object) -> a checked request, or a refusal.
 *
 * Strict on purpose (design 2.7): the line must be ONE flat JSON object and nothing else; every field must be one the
 * method knows, with the right type; a field may not appear twice; an unknown field, an unknown method, a nested
 * value, a number where a word belongs or bytes after the object are refused with a plain sentence. So a typo can
 * never be read as "not given".
 *
 * No I/O, no allocation, no globals: the fuzz target (tests/burnerd_fuzz.c) calls bd_parse directly.
 *
 * SRS is Copyright (C) 2026 by Eugene Flanagin. Licensed under GPL-3.0-or-later. */
#ifndef BURNERD_REQ_H
#define BURNERD_REQ_H

#include <stddef.h>

#define BD_MAX_LINE 65536           /* the longest request line, without its newline */

/* the methods of this version: all of them only READ. A write method of a later SRS (design 2.10) is an unknown
   method here and is refused like any other unknown name */
enum { BDM_NONE, BDM_STATUS, BDM_GPU_CAPABILITIES, BDM_GPU_TELEMETRY };

typedef struct {
    int method;                     /* BDM_* */
    int has_pci;
    char pci[16];                   /* "pci": one card by its PCI address (0000:03:00.0); none = every card */
    int wake;                       /* "wake": true = also read a card the kernel has powered down (this wakes it) */
} bd_request;

/* 0 = *rq is a request; -1 = refused, err holds the sentence for the answer. line need not be NUL-terminated and may
   hold any bytes; len must not count the newline */
int bd_parse(const char *line, size_t len, bd_request *rq, char *err, size_t errn);
const char *bd_method_name(int method);

#endif
