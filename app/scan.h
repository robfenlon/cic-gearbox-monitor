/* The EGS scan. Pure: no CFW or LVGL calls.
 *
 * FIND asks every DID from SCAN_FIRST to SCAN_LAST once, except those the reader asks anyway, and keeps the ones
 * that answer. WATCH then asks those again in turns. A DID that changes on more than half of its reads is muted:
 * it is no gear, and it is not asked again. A DID without an answer is tried once more, then skipped. */
#ifndef GEARBOX_SCAN_H
#define GEARBOX_SCAN_H

#include <stdint.h>

#define SCAN_FIRST 0xDA00u
#define SCAN_LAST 0xDAFFu
#define SCAN_FOUND_MAX 96u
#define SCAN_KEEP 16u            /* data bytes kept of each reply */
#define SCAN_EXCLUDE_MAX 16u
#define SCAN_MUTE_READS 20u

enum { SCAN_IDLE, SCAN_FIND, SCAN_WATCH, SCAN_STOPPED };

/* Result of one read, as passed to scan_result. */
enum { SCAN_ANSWER, SCAN_REFUSED, SCAN_SILENT, SCAN_BAD };

/* What scan_result did, for the log. */
#define SCAN_FOUND   1u
#define SCAN_CHANGED 2u
#define SCAN_MUTED   4u
#define SCAN_RETRY   8u
#define SCAN_SKIPPED 16u
#define SCAN_FULL    32u

typedef struct ScanDid {
    uint16_t did, reads, changes;
    uint8_t size, muted;
    uint8_t data[SCAN_KEEP];
} ScanDid;

typedef struct Scan {
    uint8_t state;
    uint16_t next;               /* FIND: next DID; WATCH: next index of found */
    uint16_t retry;              /* DID without an answer once, 0 none */
    uint16_t rounds;
    uint16_t silent, bad, full;  /* while finding */
    uint16_t nrc[256];           /* refusals while finding, by NRC */
    uint16_t exclude[SCAN_EXCLUDE_MAX];
    unsigned excludes, count;
    ScanDid found[SCAN_FOUND_MAX];
} Scan;

void scan_init(Scan *s);                     /* SCAN_IDLE, nothing excluded */
void scan_exclude(Scan *s, unsigned did);
void scan_start(Scan *s);                    /* FIND from SCAN_FIRST; forgets what was found */
void scan_stop(Scan *s);
int scan_next(Scan *s, unsigned *did);       /* 1: ask did now; 0: nothing to ask */
unsigned scan_result(Scan *s, unsigned did, unsigned result, unsigned nrc, const uint8_t *data, unsigned size);
unsigned scan_watched(const Scan *s);        /* found and not muted */
const ScanDid *scan_find(const Scan *s, unsigned did);

#endif
