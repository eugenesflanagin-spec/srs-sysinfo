/* burnerd_api.h - srs-burnerd's answers: a request line in, one answer line out (JSON, ending in a newline).
 *
 * This version answers three READ requests (status, gpu_capabilities, gpu_telemetry). It reads the card's files
 * under ROOT/sys and LACT's socket file and process name, and nothing else; there is no code here that writes.
 *
 * SRS is Copyright (C) 2026 by Eugene Flanagin. Licensed under GPL-3.0-or-later. */
#ifndef BURNERD_API_H
#define BURNERD_API_H

#include <stddef.h>

#define BD_PROTOCOL_MAJOR 1
#define BD_PROTOCOL_MINOR 0
#define BD_MAX_ANSWER (256 * 1024)

/* the limits of design 2.9, as the service reports them (phase 2: the defaults; a limits file comes later) */
#define BD_VOLTAGE_FLOOR_MV (-150)
#define BD_SUGGESTED_FLOOR_MV (-110)
#define BD_SCLK_CEILING_MHZ 1000
#define BD_SCLK_SUGGESTED_CAP_MHZ 500

typedef struct {
    char *b;
    size_t n, cap;
    int full;                       /* the answer outgrew BD_MAX_ANSWER: it is replaced by an error */
} bd_buf;

void bd_buf_free(bd_buf *o);
/* an error answer: {"ok":false,"error":...,"code":...} (code may be NULL) */
void bd_error(bd_buf *o, const char *code, const char *msg);
/* the answer to one request line (len without the newline). root = "" on a real system */
void bd_answer(const char *root, int test_build, const char *line, size_t len, bd_buf *o);

#endif
