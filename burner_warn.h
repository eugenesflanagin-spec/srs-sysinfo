/* burner_warn.h - SRS Burner's words before and after a change (design 4.4): the per-change warnings with their typed
 * confirmations and tick boxes, and the service's refusals in plain words. One text for the window's dialogs and the
 * command line's prompts, so both say the same.
 *
 * "Rated limit" (design 4.4): power = the card's factory power limit (power1_cap_default); clock = the suggested cap
 * (+500 MHz); voltage = the undervolt floor. Past a rated limit the user types the new number. Above the factory power
 * limit that is asked EVERY time the new value is above factory, also when it lowers a value that was higher still,
 * because the service refuses such a request without "above_factory_power" (design 7.z item 4). The power limit is never
 * offered above the card's own maximum (power1_cap_max): the window's slider ends there, and the service refuses more.
 *
 * No I/O, no GTK: the warnings are built from the card's values (gpu_tune.h) and a bp_want.
 *
 * SRS is Copyright (C) 2026 by Eugene Flanagin. Licensed under GPL-3.0-or-later. */
#ifndef BURNER_WARN_H
#define BURNER_WARN_H

#include "gpu_tune.h"

#define BW_MAX 5

typedef struct {
    char key[12];                   /* "voltage", "clock", "memory", "power", "factory" */
    char title[200];                /* the question: "Lower the GPU voltage by 120 mV?" */
    char sub[240];                  /* "(voltage offset -120 mV; now -110 mV)" */
    char body[3000];                /* paragraphs, "\n\n" between them; a line that starts with "- " is a point */
    char typed[16];                 /* what the user must type to confirm ("" = nothing) */
    char typed_ask[240];            /* "This is above the factory limit. Type 374 to confirm:" */
    char tick[240];                 /* a box the user must tick ("" = none) */
    char foot[520];                 /* a last line ("This value has not been checked on your card.") */
    int danger;                     /* shown in orange: above a rated limit, or more power */
} bw_item;

typedef struct {
    int n;
    bw_item it[BW_MAX];
    int lact_running;               /* LACT runs: the LACT paragraph and "Test anyway" */
    int lact_allowed;               /* the administrator allows "Test anyway" (allow_lact_override); else nothing can go */
    char lact[700];                 /* that paragraph */
    char apply[80];                 /* the confirm button: "Apply -120 mV", "Apply 374 W", "Apply 3 changes" */
    int past_cap, above_factory;    /* the request must carry these flags once the user typed the numbers */
} bw_list;

/* the warnings for EVERY value w names on card g, also one the card's file shows already: pp_od_clk_voltage shows the
   driver's STAGED table (smu_v14_0_2_ppt.c), so a value it shows may never have been committed, and the service stages
   and commits every value a request names (burner_plan.c). So the typed confirmations and the request's flags
   (past_cap, above_factory) are worked out for every named value. w is not changed. Returns how many there are
   (0 = w names nothing). Call bw_drop_equal_power first: the request may leave out a power limit the card has */
int  bw_build(const gtune_gpu *g, const bp_want *w, int lact_running, bw_list *out);
/* (3.0, "follow the moved floor") the deepest voltage offset a start-up profile may hold, as SRS's GPU service reported it:
   its suggested floor (-110 mV, or the administrator's floor moved deeper), never past its floor; -110 mV without its word */
int  bw_startup_floor(const gtune_gpu *g);
/* 3.1.0: the words about a power limit above the factory limit (heat, cables and connectors, the power supply, warranty,
   your responsibility), one "- " line each: the one text Try a setting's Apply and the efficiency search's typed start
   above factory both show */
const char *bw_above_factory_risk(void);
/* 4.2.1 (drm/amd 5935): after a change that leaves the card with a voltage offset - what reading the value back can and cannot
   prove (the file shows the value SRS wrote; on Linux before 7.3.9 the card could run without it). One sentence, the one text
   the command line and the window show */
const char *bw_undervolt_readback(void);
/* does this item of bw_build keep a value from being a start-up value? A typed confirmation or a tick does - except the
   voltage tick of a value below -110 mV that is not below bw_startup_floor (the administrator moved the floor) */
int  bw_startup_blocks(const gtune_gpu *g, const bp_want *w, const bw_item *it);
/* leave out a power limit equal to the card's present one (power1_cap is the firmware's own value, not a staged one;
   the service would write nothing for it). The only value a client may leave out */
void bw_drop_equal_power(const gtune_gpu *g, bp_want *w);
/* the values come unchanged from a CHECKED profile: the items' last line then says how they were checked (checked_by)
   instead of "This value has not been checked on your card". Call it after bw_build, and only while the values are
   exactly the profile's */
void bw_checked(bw_list *l, const char *checked_by);
/* 3.0 phase 8 triple check: a CHECKED profile whose "checked" does not hold for this apply (the card's other values are
   not those of its search): every item's last line says so plainly, with why - the change counts as not checked */
void bw_unchecked_with(bw_list *l, const char *why);
/* "Go back to factory settings?": one item, no typed confirmation (design 5, row 9: level A) */
int  bw_factory(const gtune_gpu *g, int lact_running, bw_list *out);
/* the same, for a card whose fan LACT (keep_fan 1) or CoolerControl (2) controls: says what is reset and what is not
   (gtune_reset_keeps_fan; 0 = as bw_factory) */
int  bw_factory_fan(const gtune_gpu *g, int lact_running, int keep_fan, bw_list *out);
/* (3.0 RTM, owner F7) the one text about LACT for Try a setting's "Test anyway" (search 0) and a search page's "Test anyway
   while LACT runs" (search 1): allowed = the administrator allows a test while LACT runs; else where to allow it (Limits and
   LACT...). At most 700 bytes */
void bw_lact_words(int allowed, int search, char *out, size_t n);
/* the warnings as plain text for a terminal (the CLI), wrapped at width */
void bw_text(const bw_list *l, char *b, size_t n, int width);
/* does what the user typed match item it (spaces around it ignored; "+650" = "650" for a clock offset)? */
int  bw_typed_ok(const bw_item *it, const char *typed);
/* a refusal or failure code of the service (or SRS's own: no-service, no-agreement-user, timeout) in plain words, with
   what to do; never NULL ("" for an unknown code: then the service's own sentence stands alone) */
const char *bw_refusal_words(const char *code);

/* 3.0: the fan's warnings, one paragraph at a time (i = 0, 1, ...; NULL after the last; *head its bold lead-in). kind
   BW_FAN_CURVE (shown every time, with the typed temperature), BW_FAN_ZERO, BW_FAN_AUTO. The window and the command line
   show the same text */
enum { BW_FAN_CURVE, BW_FAN_ZERO, BW_FAN_AUTO };
const char *bw_fan_par(int kind, int i, const char **head);
#endif
