#include "scan.h"

#include <string.h>

void scan_init(Scan *s)
{
    memset(s, 0, sizeof *s);
}

void scan_exclude(Scan *s, unsigned did)
{
    if (s->excludes < SCAN_EXCLUDE_MAX) s->exclude[s->excludes++] = (uint16_t)did;
}

static int excluded(const Scan *s, unsigned did)
{
    unsigned i;
    for (i = 0; i < s->excludes; ++i)
        if (s->exclude[i] == did) return 1;
    return 0;
}

void scan_start(Scan *s)
{
    s->state = SCAN_FIND;
    s->next = SCAN_FIRST;
    s->retry = 0;
    s->rounds = 0;
    s->silent = s->bad = s->full = 0;
    memset(s->nrc, 0, sizeof s->nrc);
    s->count = 0;
}

void scan_stop(Scan *s)
{
    if (s->state != SCAN_IDLE) s->state = SCAN_STOPPED;
}

unsigned scan_watched(const Scan *s)
{
    unsigned i, n = 0;
    for (i = 0; i < s->count; ++i) n += !s->found[i].muted;
    return n;
}

const ScanDid *scan_find(const Scan *s, unsigned did)
{
    unsigned i;
    for (i = 0; i < s->count; ++i)
        if (s->found[i].did == did) return &s->found[i];
    return 0;
}

int scan_next(Scan *s, unsigned *did)
{
    if (s->state == SCAN_FIND) {
        while (s->next <= SCAN_LAST) {
            unsigned d = s->next++;
            if (excluded(s, d)) continue;
            *did = d;
            return 1;
        }
        s->state = s->count ? SCAN_WATCH : SCAN_STOPPED;
        s->next = 0;
        return 0;
    }
    if (s->state != SCAN_WATCH || !scan_watched(s)) return 0;
    for (;;) {
        unsigned i = s->next;
        s->next = (uint16_t)(i + 1u < s->count ? i + 1u : 0u);
        if (!s->next && s->rounds < 0xFFFFu) ++s->rounds;
        if (!s->found[i].muted) {
            *did = s->found[i].did;
            return 1;
        }
    }
}

static void keep(ScanDid *d, const uint8_t *data, unsigned size)
{
    unsigned n = size < SCAN_KEEP ? size : SCAN_KEEP;
    memcpy(d->data, data, n);
    d->size = (uint8_t)n;
}

unsigned scan_result(Scan *s, unsigned did, unsigned result, unsigned nrc, const uint8_t *data, unsigned size)
{
    ScanDid *d;
    unsigned flags = 0, n;
    if (s->state == SCAN_FIND) {
        if (result == SCAN_SILENT) {
            if (s->retry != did) {
                s->retry = (uint16_t)did;
                s->next = (uint16_t)did;
                return SCAN_RETRY;
            }
            s->retry = 0;
            ++s->silent;
            return SCAN_SKIPPED;
        }
        if (s->retry == did) s->retry = 0;
        if (result == SCAN_REFUSED) {
            if (s->nrc[nrc & 0xFFu] < 0xFFFFu) ++s->nrc[nrc & 0xFFu];
            return 0;
        }
        if (result != SCAN_ANSWER) {
            ++s->bad;
            return 0;
        }
        if (s->count >= SCAN_FOUND_MAX) {
            ++s->full;
            return SCAN_FULL;
        }
        d = &s->found[s->count++];
        memset(d, 0, sizeof *d);
        d->did = (uint16_t)did;
        d->reads = 1;
        keep(d, data, size);
        return SCAN_FOUND;
    }
    if (s->state != SCAN_WATCH || result != SCAN_ANSWER) return 0;
    d = (ScanDid *)scan_find(s, did);
    if (!d) return 0;
    if (d->reads < 0xFFFFu) ++d->reads;
    n = size < SCAN_KEEP ? size : SCAN_KEEP;
    if (n != d->size || memcmp(d->data, data, n)) {
        if (d->changes < 0xFFFFu) ++d->changes;
        keep(d, data, size);
        flags |= SCAN_CHANGED;
    }
    if (!d->muted && d->reads >= SCAN_MUTE_READS && (uint32_t)d->changes * 2u > d->reads) {
        d->muted = 1;
        flags |= SCAN_MUTED;
    }
    return flags;
}
