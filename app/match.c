#include "match.h"

#include <string.h>

void match_reset(Match *m)
{
    m->count = 0;
    m->full = 0;
}

void match_keep(Match *m, unsigned count)
{
    if (count < m->count) m->count = count;
}

unsigned match_gear_count(uint8_t gears)
{
    unsigned n = 0;
    for (; gears; gears &= (uint8_t)(gears - 1u)) ++n;
    return n;
}

static MatchSlot *find(Match *m, unsigned ecu, unsigned did)
{
    unsigned i;
    for (i = 0; i < m->count; ++i)
        if (m->slot[i].ecu == ecu && m->slot[i].did == did) return &m->slot[i];
    return 0;
}

static MatchSlot *add(Match *m, unsigned ecu, unsigned did)
{
    MatchSlot *s;
    if (m->count >= MATCH_MAX) return 0;
    s = &m->slot[m->count++];
    memset(s, 0, sizeof *s);
    s->ecu = (uint8_t)ecu;
    s->did = (uint16_t)did;
    return s;
}

int match_add(Match *m, unsigned ecu, unsigned did)
{
    MatchSlot *s = find(m, ecu, did);
    if (!s) s = add(m, ecu, did);
    return s ? (int)(s - m->slot) : -1;
}

void match_sample(Match *m, unsigned ecu, unsigned did, unsigned gear, const uint8_t *data, unsigned size)
{
    MatchSlot *s;
    unsigned i, n, bit;
    if (gear < 1u || gear > MATCH_GEARS || !size) return;
    s = find(m, ecu, did);
    if (!s) s = add(m, ecu, did);
    if (!s) {
        ++m->full;
        return;
    }
    n = size < MATCH_BYTES ? size : MATCH_BYTES;
    if (s->samples && s->size < n) n = s->size;
    s->size = (uint8_t)n;
    bit = 1u << (gear - 1u);
    if (s->samples && s->last_gear != gear && (s->gears & bit) && s->returns < 255u) ++s->returns;
    for (i = 0; i < n; ++i) {
        if (!(s->gears & bit)) s->value[i][gear - 1u] = data[i];
        else if (s->value[i][gear - 1u] != data[i] && s->misses[i] < 0xFFFFu) ++s->misses[i];
    }
    s->gears = (uint8_t)(s->gears | bit);
    s->last_gear = (uint8_t)gear;
    if (s->samples < 0xFFFFu) ++s->samples;
}

static int candidate(const MatchSlot *s, unsigned b)
{
    unsigned g, h;
    if (match_gear_count(s->gears) < MATCH_MIN_GEARS || s->samples < MATCH_MIN_SAMPLES) return 0;
    if ((uint32_t)s->misses[b] * 10u > s->samples) return 0;
    for (g = 0; g < MATCH_GEARS; ++g) {
        if (!(s->gears >> g & 1u)) continue;
        for (h = g + 1u; h < MATCH_GEARS; ++h)
            if (s->gears >> h & 1u && s->value[b][g] == s->value[b][h]) return 0;
    }
    return 1;
}

/* > 0 when a ranks before b. */
static int rank(const MatchCand *a, const MatchCand *b)
{
    unsigned ga = match_gear_count(a->gears), gb = match_gear_count(b->gears);
    uint32_t ma = (uint32_t)a->misses * b->samples, mb = (uint32_t)b->misses * a->samples;
    if (ga != gb) return ga > gb ? 1 : -1;
    if ((a->returns > 0) != (b->returns > 0)) return a->returns > 0 ? 1 : -1;
    if (ma != mb) return ma < mb ? 1 : -1;
    if (a->samples != b->samples) return a->samples > b->samples ? 1 : -1;
    return 0;
}

unsigned match_best(const Match *m, MatchCand *out, unsigned max)
{
    unsigned i, b, n = 0;
    for (i = 0; i < m->count; ++i) {
        const MatchSlot *s = &m->slot[i];
        for (b = 0; b < s->size; ++b) {
            MatchCand c;
            unsigned g, at;
            if (!candidate(s, b)) continue;
            memset(&c, 0, sizeof c);
            c.ecu = s->ecu;
            c.did = s->did;
            c.byte = (uint8_t)b;
            c.gears = s->gears;
            c.returns = s->returns;
            c.samples = s->samples;
            c.misses = s->misses[b];
            for (g = 0; g < MATCH_GEARS; ++g) c.value[g] = s->value[b][g];
            /* Insert in order; equal ranks keep the order of the slots. */
            for (at = n; at > 0 && rank(&c, &out[at - 1u]) > 0; --at) {}
            if (at >= max) continue;
            if (n < max) ++n;
            memmove(&out[at + 1u], &out[at], (n - 1u - at) * sizeof *out);
            out[at] = c;
        }
    }
    return n;
}
